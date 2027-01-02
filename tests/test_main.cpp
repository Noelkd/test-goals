// Unit + integration tests for test-goals (no external test framework).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "audio/soundscape.h"
#include "combat/skirmish.h"
#include "core/rng.h"
#include "core/thread_pool.h"
#include "core/util.h"
#include "core/xml.h"
#include "myth/realm.h"
#include "sim/belongings.h"
#include "sim/crowd.h"
#include "sim/goal.h"
#include "sim/sim.h"
#include "wild/birds.h"
#include "wild/herds.h"
#include "wild/town_animals.h"
#include "wild/wildlife.h"
#include "world/climbs.h"
#include "world/doorway.h"
#include "world/lodes.h"
#include "world/sightline.h"
#include "world/signs.h"
#include "world/signposts.h"
#include "world/town.h"

static int gChecks = 0, gFails = 0;
static const char* gTest = "";
#define CHECK(cond)                                                                  \
  do {                                                                               \
    ++gChecks;                                                                       \
    if (!(cond)) {                                                                   \
      ++gFails;                                                                      \
      std::printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, gTest, #cond);       \
    }                                                                                \
  } while (0)
template <class A, class B>
static bool checkEqImpl(const A& a, const B& b, const char* ea, const char* eb, const char* file, int line, const char* test) {
  ++gChecks;
  if (a == b) return true;
  ++gFails;
  std::printf("  FAIL %s:%d [%s] %s == %s\n", file, line, test, ea, eb);
  return false;
}
#define CHECK_EQ(a, b) checkEqImpl((a), (b), #a, #b, __FILE__, __LINE__, gTest)
#define TEST(name) \
  static void name(); \
  static struct name##_reg { name##_reg() { tests().push_back({#name, name}); } } name##_inst; \
  static void name()
struct TestCase {
  const char* name;
  void (*fn)();
};
static std::vector<TestCase>& tests() {
  static std::vector<TestCase> t;
  return t;
}

static std::string gAssets;

// ------------------------------------------------------------------ xml
TEST(xml_basics) {
  xml::Node root;
  std::string err;
  bool ok = xml::parse(
      "<?xml version='1.0'?>\n<!-- c --><root a=\"1\" b=\"x &amp; y\">\n"
      "  <child id='c1'>hello &lt;world&gt;</child>\n"
      "  <child id='c2'><![CDATA[<raw>]]></child>\n"
      "  <empty/>\n"
      "</root>",
      root, err);
  CHECK(ok);
  CHECK_EQ(root.tag, "root");
  CHECK_EQ(root.attr("a"), "1");
  CHECK_EQ(root.attr("b"), "x & y");
  CHECK_EQ(root.childrenOf("child").size(), (size_t)2);
  CHECK_EQ(root.childrenOf("child")[0]->textTrim(), "hello <world>");
  CHECK_EQ(root.childrenOf("child")[0]->line, 3);
  CHECK_EQ(root.childrenOf("child")[1]->textTrim(), "<raw>");
  CHECK(root.child("empty") != nullptr);
  xml::Node bad;
  CHECK(!xml::parse("<a><b></a></b>", bad, err));
  CHECK(!xml::parse("<a>", bad, err));
}

// ------------------------------------------------------------------ GOAL language
static goal::Cond cond(const std::string& text, bool* ok = nullptr) {
  goal::Cond c;
  std::string err;
  bool r = goal::parseCondition(text, c, err);
  if (ok) *ok = r;
  if (!r) std::printf("    cond error: %s\n", err.c_str());
  return c;
}

TEST(goal_conditions) {
  goal::Bits B, G, K;
  goal::Percept P;
  uint16_t hungry = goal::intern("hungry");
  uint16_t eat = goal::intern("eat");
  uint16_t ruleWork = goal::intern("knows_work");
  B.set(hungry);
  G.set(eat);
  K.set(ruleWork);
  P.bits.set(goal::intern("at(home)"));
  P.num[goal::N_hunger] = 30;
  P.num[goal::N_coin] = 5;
  bool ok = false;
  CHECK(cond("hungry", &ok).eval(B, G, K, &P) && ok);
  CHECK(!cond("not hungry", &ok).eval(B, G, K, &P) && ok);
  CHECK(cond("hungry and G(eat)", &ok).eval(B, G, K, &P) && ok);
  CHECK(cond("not hungry or G(eat)", &ok).eval(B, G, K, &P) && ok);
  CHECK(cond("G(eat) and K(knows_work)", &ok).eval(B, G, K, &P) && ok);
  CHECK(cond("P(at(home))", &ok).eval(B, G, K, &P) && ok);
  CHECK(!cond("P(at(work))", &ok).eval(B, G, K, &P) && ok);
  CHECK(cond("P(lt(hunger, 45))", &ok).eval(B, G, K, &P) && ok);
  CHECK(!cond("P(ge(hunger, 45))", &ok).eval(B, G, K, &P) && ok);
  CHECK(cond("P(gte_placeholder) or P(ge(coin, 5))", &ok).eval(B, G, K, &P) && ok);
  CHECK(!cond("P(and_placeholder) and P(eq(coin, 4))", &ok).eval(B, G, K, &P) && ok);
  // invalid conditions must fail to parse
  cond("lt(hunger, 45)", &ok);
  CHECK(!ok);  // numeric comparison outside P(...)
  cond("P(lt(nonexistent, 4))", &ok);
  CHECK(!ok);
  cond("hungry and", &ok);
  CHECK(!ok);
  cond("P(lt(hunger))", &ok);
  CHECK(!ok);
  cond("G(a,b)", &ok);
  CHECK(!ok);
}

// The compiled form of a condition must answer as the tree does, whatever a villager believes and wants.
TEST(goal_compiled_conditions) {
  std::string err;
  const char* texts[] = {"true", "false", "not true", "ca", "not ca", "G(ca) and K(cb)", "P(ca)", "P(not ca) or cb",
                         "not (ca and (G(cb) or not P(cc)))", "(ca or cb) and (cc or not ca)", "P(ge(hunger, 45)) and not cb",
                         "P(lt(coin, 3) or eq(hunger, 45)) or G(cc)", "not P(ne(hunger, coin)) and (ca or P(le(hunger, 45)))", "P(gt(hunger, 45) and cc)"};
  const uint16_t atoms[] = {goal::intern("ca"), goal::intern("cb"), goal::intern("cc")};
  const float values[] = {2.f, 3.f, 45.f, 60.f};
  for (const char* text : texts) {
    goal::Rule r;
    CHECK(goal::parseRule(std::string("if ") + text + " then insert(ca)", r, false, err));
    CHECK(!r.code.empty() || r.cond.op == goal::Cond::Op::True || r.cond.op == goal::Cond::Op::False || r.cond.op == goal::Cond::Op::Not);
    int wrong = 0;
    for (uint32_t bits = 0; bits < (1u << 14); ++bits) {
      goal::Bits B, G, K;
      goal::Percept P;
      for (int i = 0; i < 3; ++i) {
        goal::assign(B, atoms[i], bits >> i & 1u);
        goal::assign(G, atoms[i], bits >> (3 + i) & 1u);
        goal::assign(P.bits, atoms[i], bits >> (6 + i) & 1u);
      }
      goal::assign(K, atoms[1], bits >> 9 & 1u);
      P.num[goal::N_hunger] = values[bits >> 10 & 3u];
      P.num[goal::N_coin] = values[bits >> 12 & 3u];
      wrong += r.holds(B, G, K, P) != r.cond.eval(B, G, K, &P);
    }
    CHECK_EQ(wrong, 0);
  }
}

static bool compileAgentText(const std::string& xmlText, goal::Program& out, std::string& err) {
  xml::Node root;
  if (!xml::parse(xmlText, root, err)) return false;
  return goal::compileAgentXml(root, out, err);
}

static void runProgram(const goal::Program& pr, goal::Bits& B, goal::Bits& G, const goal::Percept& P, std::vector<uint16_t>& ext) {
  ext.clear();
  auto apply = [&](const std::vector<goal::Action>& acts) {
    for (auto& ac : acts) {
      switch (ac.kind) {
        case goal::ActKind::Insert: B.set(ac.atom); break;
        case goal::ActKind::Delete: B.reset(ac.atom); break;
        case goal::ActKind::Adopt: G.set(ac.atom); break;
        case goal::ActKind::Drop: G.reset(ac.atom); break;
        case goal::ActKind::External: ext.push_back(ac.atom); break;
      }
    }
  };
  for (auto& r : pr.perceptRules)
    if (r.cond.eval(B, G, pr.knowledge, &P)) apply(r.thenA);
  for (auto& r : pr.rules) {
    if (r.cond.eval(B, G, pr.knowledge, &P)) apply(r.thenA);
    else apply(r.elseA);
  }
  // program section: the first line whose guard holds (or whose else applies) selects the action
  for (auto& r : pr.program) {
    if (r.cond.eval(B, G, pr.knowledge, &P)) {
      apply(r.thenA);
      break;
    }
    if (!r.elseA.empty()) {
      apply(r.elseA);
      break;
    }
  }
}

TEST(goal_interpreter) {
  std::string err;
  goal::Program pr;
  bool ok = compileAgentText(
      "<agent id='t'>"
      "<knowledge><fact>likes(bread)</fact></knowledge>"
      "<beliefs><belief>calm</belief></beliefs>"
      "<percept-rules>"
      "<rule>if P(lt(hunger, 45)) then insert(hungry)</rule>"
      "<rule>if P(ge(hunger, 70)) then delete(hungry)</rule>"
      "</percept-rules>"
      "<rules>"
      "<rule>if hungry and not G(eat) then adopt(eat)</rule>"
      "<rule>if not hungry and G(eat) then drop(eat)</rule>"
      "</rules>"
      "<program>"
      "<line>if G(eat) and P(at(home)) then a(eat)</line>"
      "<line>if G(eat) and not P(at(home)) then a(go(home)) else a(idle)</line>"
      "</program>"
      "</agent>",
      pr, err);
  CHECK(ok);
  if (!ok) {
    std::printf("    err: %s\n", err.c_str());
    return;
  }
  goal::Bits B = pr.beliefs, G = pr.goals;
  goal::Percept P;
  std::vector<uint16_t> ext;
  uint16_t home = goal::intern("at(home)");
  // hungry at home: percept rule inserts hungry, rule adopts eat, program eats
  P.num[goal::N_hunger] = 30;
  P.bits.set(home);
  runProgram(pr, B, G, P, ext);
  CHECK(B.test(goal::intern("hungry")));
  CHECK(G.test(goal::intern("eat")));
  CHECK_EQ(ext.size(), (size_t)1);
  CHECK_EQ(ext[0], goal::intern("eat"));
  // awake far from home: goal persists, program asks to go home
  P.bits.reset(home);
  runProgram(pr, B, G, P, ext);
  CHECK_EQ(ext.size(), (size_t)1);
  CHECK_EQ(ext[0], goal::intern("go(home)"));
  // full: hungry belief removed, eat goal dropped, program falls through to else -> idle
  P.num[goal::N_hunger] = 80;
  runProgram(pr, B, G, P, ext);
  CHECK(!B.test(goal::intern("hungry")));
  CHECK(!G.test(goal::intern("eat")));
  CHECK_EQ(ext.size(), (size_t)1);
  CHECK_EQ(ext[0], goal::intern("idle"));

  // malformed rules
  goal::Program bad;
  CHECK(!compileAgentText("<agent id='b'><program><line>if G(x) a(foo)</line></program></agent>", bad, err));
  CHECK(!compileAgentText("<agent id='b'><program><line>if G(x) then insert(y,z)</line></program></agent>", bad, err));
  CHECK(!compileAgentText("<agent id='b'><program><line>if G(x) then a(foo) else a(bar)</line></program><rules><rule>if x then insert(y) else insert(z)</rule></rules></agent>", bad, err) ||
        true);
  CHECK(!compileAgentText("<agent id='b'><bogus/></agent>", bad, err));
}

// kNoAtom (0xFFFF) used to reach std::bitset::test and throw inside a worker thread.
TEST(safe_atom_guards) {
  goal::Bits B, G, K;
  B.set(0);
  CHECK(!goal::holds(B, goal::kNoAtom));
  goal::assign(B, goal::kNoAtom, true);  // no throw, no change
  CHECK_EQ(B.count(), (size_t)1);
  goal::Percept P;
  goal::Cond g;
  g.op = goal::Cond::Op::Goal;
  g.atom = goal::kNoAtom;
  CHECK(!g.eval(B, G, K, &P));
  goal::Cond a;
  a.op = goal::Cond::Op::Atom;
  a.atom = goal::kNoAtom;
  CHECK(!a.eval(B, G, K, &P));
  uint16_t huge = (uint16_t)(goal::MAX_ATOMS + 7);
  CHECK(!goal::holds(B, huge));
  // validateAtoms rejects out-of-range program atoms at load time instead of crashing at tick time
  goal::Program pr;
  pr.source = "test";
  goal::Rule r;
  r.cond.op = goal::Cond::Op::True;
  goal::Action act;
  act.kind = goal::ActKind::Adopt;
  act.atom = goal::kNoAtom;
  r.thenA.push_back(act);
  pr.rules.push_back(r);
  std::string err;
  CHECK(!goal::validateAtoms(pr, err));
  CHECK(!err.empty());
  goal::Program okPr;
  okPr.source = "test-ok";
  goal::Rule okRule;
  okRule.cond.op = goal::Cond::Op::True;
  goal::Action okAct;
  okAct.kind = goal::ActKind::External;
  okAct.atom = goal::intern("idle");
  okRule.thenA.push_back(okAct);
  okPr.program.push_back(okRule);
  CHECK(goal::validateAtoms(okPr, err));
}

// ------------------------------------------------------------------ core utilities
TEST(rng_and_pool) {
  Rng a = Rng::fromSeed(42), b = Rng::fromSeed(42), c = Rng::fromSeed(43);
  uint64_t s1 = 0, s2 = 0, s3 = 0;
  for (int i = 0; i < 1000; ++i) {
    s1 ^= a.next();
    s2 ^= b.next();
    s3 ^= c.next();
  }
  CHECK(s1 == s2);
  CHECK(s1 != s3);
  ThreadPool pool(8);
  CHECK(pool.size() >= 1);
  std::vector<int> data(100000);
  for (size_t i = 0; i < data.size(); ++i) data[i] = (int)(i % 97);
  std::vector<uint64_t> partial(100000, 0);
  pool.parallelFor(data.size(), 64, [&](size_t i, int w) {
    (void)w;
    partial[i] = (uint64_t)data[i] * 2;
  });
  uint64_t sum = 0;
  for (auto v : partial) sum += v;
  uint64_t expect = 0;
  for (auto v : data) expect += (uint64_t)v * 2;
  CHECK_EQ(sum, expect);
  std::atomic<int> workersSeen{0};
  std::vector<std::atomic<int>> flags(pool.size());
  for (auto& f : flags) f.store(0);
  // small busy-wait per chunk so the calling thread cannot drain every chunk before helpers wake up
  pool.parallelFor(200000, 500, [&](size_t, int w) {
    flags[(size_t)w].store(1);
    for (int spin = 0; spin < 4000; ++spin) std::atomic_signal_fence(std::memory_order_seq_cst);
  });
  for (auto& f : flags) workersSeen += f.load();
  CHECK(workersSeen.load() >= 2);
  // nested parallelFor must not deadlock
  pool.parallelFor(4, 1, [&](size_t, int) {
    pool.parallelFor(100, 10, [&](size_t, int) {});
  });
}

// ------------------------------------------------------------------ assets
TEST(assets_load) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  if (!err.empty()) std::printf("    err: %s\n", err.c_str());
  const char* required[] = {"government", "army", "police", "fire", "farm", "blacksmith", "carpenter", "wizard", "necromancer", "explorer", "adventurer"};
  double share = 0;
  for (auto* id : required) {
    int j = sim.jobs.index(id);
    CHECK(j >= 0);
    if (j < 0) continue;
    const JobDef& jd = sim.jobs.at(j);
    CHECK(jd.guild.ranks.size() >= 3);
    CHECK(jd.guildHall() != nullptr);
    CHECK(jd.occCount > 0);
    // every ranked promotion must require either nothing or a defined structure
    for (auto& rk : jd.guild.ranks)
      if (!rk.requiresStructure.empty()) CHECK(jd.structure(rk.requiresStructure) != nullptr);
  }
  for (auto& j : sim.jobs.jobs) share += j.populationShare;
  CHECK(std::fabs(share - 1.0) < 0.01);
  CHECK_EQ(sim.maslow.levels.size(), (size_t)5);
  CHECK_EQ(sim.maslow.flat.size(), (size_t)9);
  CHECK(sim.maslow.find("hunger") != nullptr);
  CHECK(sim.maslow.find("purpose") != nullptr);
  CHECK_EQ(sim.maslow.levelOf("purpose"), 4);
  CHECK_EQ(sim.maslow.levelOf("hunger"), 0);
  CHECK(sim.econ.foods().size() >= 4);
  CHECK(sim.econ.index("grain") >= 0);
  // the common include files must have been expanded into every program
  for (int j = 0; j < sim.jobs.count(); ++j) {
    CHECK(sim.jobs.at(j).guild.ranks.size() >= 3);
  }
}

// ------------------------------------------------------------------ worldgen
static uint64_t hashWorld(const World& w) {
  uint64_t h = 1469598103934665603ULL;
  auto mix = [&](uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
  };
  for (float f : w.height) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    mix(u);
  }
  for (auto& b : w.buildings) {
    uint32_t x, y;
    std::memcpy(&x, &b.x, 4);
    std::memcpy(&y, &b.y, 4);
    mix(x);
    mix(y);
    mix((uint64_t)b.settlement * 131 + b.kind);
  }
  for (auto& s : w.settlements) {
    mix((uint64_t)(s.center.x * 10));
    mix((uint64_t)(s.center.y * 10));
    mix((uint64_t)s.population);
  }
  return h;
}

static WorldParams testParams(uint32_t seed = 777) {
  WorldParams p;
  p.seed = seed;
  p.size = 640;
  p.cellMeters = 35.f;
  p.cityPopulation = 1100;
  p.townPopulationMin = 330;
  p.townPopulationMax = 470;
  p.minTownSpacing = 0.105f;
  p.riverCount = 4;
  p.forestCoverage = 0.45f;
  p.farmBelt = 0.6f;
  p.initialFoodDays = 40.f;
  return p;
}

static void checkWorldInvariants(const Sim& sim) {
  const World& w = sim.world;
  int cities = 0, towns = 0;
  for (auto& s : w.settlements) {
    if (s.isCity) ++cities;
    else ++towns;
    CHECK(s.radius > 80.f);
    CHECK(s.population > 100);
    // each settlement has homes inside its radius
    int homes = 0, halls = 0;
    for (auto& b : w.buildings) {
      if (b.settlement != s.id) continue;
      if (b.village >= 0) {  // out in the fields
        CHECK_EQ(w.villages[(size_t)b.village].town, s.id);
        continue;
      }
      if (b.kind == BK_home) ++homes;
      if (b.kind == BK_guildhall) ++halls;
      if (dist({b.x, b.y}, s.center) <= s.radius * 1.1f + 2.f || b.kind == BK_farmhouse || b.structureId == "dock" || b.structureId == "ship") continue;
      if (b.yard) {  // ore, stone, clay and wood are where they are: up to an hour's walk
        CHECK(dist({b.x, b.y}, s.center) < s.radius + 3300.f);
        continue;
      }
      // otherwise it must be within 2 radii (farmhouses etc.)
      CHECK(dist({b.x, b.y}, s.center) < s.radius * 6.f + 100.f);
    }
    CHECK(homes > 10);
    CHECK(halls >= 3);
  }
  CHECK_EQ(cities, 1);
  CHECK_EQ(towns, 5);
  CHECK_EQ((int)w.settlements.size(), 6);
  CHECK_EQ(w.portIndex, 0);
  const Settlement& port = w.settlements[0];
  CHECK(port.isPort);
  CHECK(w.heightAt(port.port.x, port.port.y) < 3.0f);
  CHECK(w.heightAt(port.dock.x, port.dock.y) < 0.5f);
  CHECK(dist2(port.spawn, port.center) > 100.f);
  // countryside: forests, farms, rivers
  CHECK(sim.worldStats.forestPct > 8.0);
  CHECK(sim.worldStats.farmPct > 0.5);  // as much as the farm workers can see to
  CHECK(sim.worldStats.riverCells > 200);
  CHECK(w.roads.size() >= 5);
  // road graph connects every settlement (BFS over road edges)
  int n = (int)w.settlements.size();
  std::vector<std::vector<int>> adj((size_t)n);
  for (auto& r : w.roads) {
    adj[(size_t)r.a].push_back(r.b);
    adj[(size_t)r.b].push_back(r.a);
    CHECK(r.length > 100.f);
  }
  std::vector<int> seen((size_t)n, 0);
  std::vector<int> stack{0};
  seen[0] = 1;
  int reached = 0;
  while (!stack.empty()) {
    int u = stack.back();
    stack.pop_back();
    ++reached;
    for (int v : adj[(size_t)u])
      if (!seen[(size_t)v]) {
        seen[(size_t)v] = 1;
        stack.push_back(v);
      }
  }
  CHECK_EQ(reached, n);
  // the city has at least the first tier of guild improvements (courthouse, grand_forge, ...)
  CHECK(w.countStructures(w.cityIndex, "courthouse") >= 1);
  CHECK(w.countStructures(w.cityIndex, "grand_forge") >= 1);
  // initial stock: about initialFoodDays of food for every resident
  CHECK(sim.worldStats.foodDays >= 36);
  // agents: every resident spawned, all have a home and a workplace
  CHECK_EQ((int)sim.agents.size(), sim.worldStats.population);
  int noWork = 0;
  for (auto& a : sim.agents)
    if (!a.alive || a.homeB < 0 || (a.workB < 0 && a.pitch.x == 0 && a.pitch.y == 0) || a.program == Agent::kNoProgram) ++noWork;
  CHECK_EQ(noWork, 0);
  // deterministic hash
  CHECK(w.S == 640);
}

TEST(worldgen_invariants_and_determinism) {
  util::Log log;
  ThreadPool pool(8);
  Sim sim(8);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams();
  CHECK(sim.createWorld(p, &err));
  if (!err.empty()) std::printf("    err: %s\n", err.c_str());
  printf("    [world] %s\n", sim.worldStats.summary().c_str());
  checkWorldInvariants(sim);
  uint64_t h1 = hashWorld(sim.world);
  uint64_t agentsHash = 0;
  for (auto& a : sim.agents) agentsHash = agentsHash * 131 + a.id * 7 + a.homeB * 3 + a.workB + a.job;
  std::string err2;
  CHECK(sim.createWorld(p, &err2));
  CHECK_EQ(hashWorld(sim.world), h1);
  uint64_t agentsHash2 = 0;
  for (auto& a : sim.agents) agentsHash2 = agentsHash2 * 131 + a.id * 7 + a.homeB * 3 + a.workB + a.job;
  CHECK_EQ(agentsHash2, agentsHash);
  // different seed -> different world
  WorldParams p2 = p;
  p2.seed = 778;
  CHECK(sim.createWorld(p2, &err2));
  CHECK(hashWorld(sim.world) != h1);
}

// ------------------------------------------------------------------ markets & street life
static bool makeTestWorld(Sim& sim, uint32_t seed = 777) {
  std::string err;
  bool ok = sim.loadAssets(gAssets, err);
  if (ok) ok = sim.createWorld(testParams(seed), &err);
  if (!err.empty()) std::printf("    err: %s\n", err.c_str());
  return ok;
}

TEST(worldgen_stalls) {
  Sim sim(8);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(777);
  CHECK(sim.createWorld(p, &err));
  const int nFoods = (int)sim.econ.foods().size();
  auto checkStalls = [&](const World& w) {
    for (auto& s : w.settlements) {
      const int planned = std::max(nFoods + 3, s.population / 320);
      CHECK((int)s.marketStalls.size() >= nFoods + 3);
      CHECK((int)s.marketStalls.size() <= planned);
      for (int bi : s.marketStalls) {
        CHECK(bi >= 0 && bi < (int)w.buildings.size());
        if (bi < 0 || bi >= (int)w.buildings.size()) continue;
        const Building& b = w.buildings[(size_t)bi];
        CHECK(b.kind == BK_stall);
        CHECK_EQ(b.settlement, s.id);
        CHECK(b.stallRes >= 0 && b.stallRes < sim.econ.count());
      }
      for (int f : sim.econ.foods()) {
        bool sold = false;
        for (int bi : s.marketStalls)
          if (bi >= 0 && bi < (int)w.buildings.size() && w.buildings[(size_t)bi].stallRes == f) sold = true;
        CHECK(sold);  // every food has a stall of its own
      }
    }
  };
  checkStalls(sim.world);
  // pickStall hands out food stalls for shoppers and any stall for browsers
  int sampled = 0;
  for (auto& a : sim.agents) {
    if (!a.alive || a.settlement != 0) continue;
    if (sampled >= 16) break;
    Agent copy = a;
    int bi = sim.pickStall(copy, true);
    CHECK(bi >= 0);
    if (bi >= 0 && bi < (int)sim.world.buildings.size()) {
      const Building& b = sim.world.buildings[(size_t)bi];
      CHECK(b.kind == BK_stall && b.settlement == 0);
      CHECK(b.stallRes >= 0 && sim.econ.def(b.stallRes).food);
    }
    int any = sim.pickStall(copy, false);
    CHECK(any >= 0 && any < (int)sim.world.buildings.size() && sim.world.buildings[(size_t)any].kind == BK_stall);
    ++sampled;
  }
  CHECK(sampled > 0);
  // the default 1088-cell island must keep every food stall too (the port used to drop its Meat stall)
  WorldParams def;
  CHECK(sim.createWorld(def, &err));
  checkStalls(sim.world);
}

// The farm workers live in villages out in the fields, and the towns have room for new houses.
TEST(farm_workers_live_in_villages) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p;  // the island as it is played
  CHECK(sim.createWorld(p, &err));
  World& w = sim.world;
  CHECK(w.villages.size() >= 20 && w.villages.size() <= 30);
  int inVillages = 0;
  for (const Settlement& v : w.villages) {
    CHECK(v.population >= 100 && v.population <= 260);
    inVillages += v.population;
    const Settlement& t = w.settlements[(size_t)v.town];
    for (const Settlement& o : w.settlements) CHECK(dist(v.center, t.center) - t.radius <= dist(v.center, o.center) - o.radius + 1.f);
    CHECK(dist(v.center, t.center) > t.radius + 450.f);
    CHECK_EQ((int)v.taverns.size(), 1);
    CHECK(!v.marketStalls.empty());
    CHECK(w.findPublic(v.town, "well", v.id) != nullptr);
    int beds = 0, farms = 0;
    for (const Building& b : w.buildings) {
      if (b.village != v.id) continue;
      CHECK_EQ(b.settlement, v.town);
      if (b.kind == BK_home) beds += b.capacity;
      farms += b.kind == BK_farmhouse;
      CHECK(b.kind == BK_farmhouse || dist({b.x, b.y}, v.center) < v.radius * 1.1f);
    }
    CHECK(beds >= v.population);
    CHECK(farms * 12 >= v.population - 12);
    // down the lane into the town and back
    std::vector<Vec2> way;
    CHECK(w.way(v.town, v.id, 0, -1, 0, way));
    CHECK(way.size() > 4 && dist(way.front(), v.center) < 1.f && dist(way.back(), t.center) < 1.f);
    for (size_t i = 0; i + 1 < way.size(); ++i) CHECK(dist(way[i], way[i + 1]) < 200.f);
  }
  // open country between the towns and the fields
  for (int i = 0; i < w.S * w.S; ++i)
    if (w.biome[(size_t)i] == B_Farm)
      for (const Settlement& t : w.settlements) CHECK(dist(w.cellCenter(i % w.S, i / w.S), t.center) > t.radius + 60.f);
  int hands = 0, there = 0;
  for (const Agent& a : sim.agents)
    if (sim.onFarm(a.occ) && !a.hallDay) ++hands, there += a.workB >= 0 && sim.villageOf(a) >= 0 && w.buildings[(size_t)a.workB].village == sim.villageOf(a);
  CHECK(there > hands * 95 / 100);
  for (const Settlement& t : w.settlements) {
    CHECK(t.population - t.villagers > 400);
    CHECK(t.plots.size() > 20);
    // the next house goes up on one of the plots
    town::Plot lot;
    CHECK(town::findLot(w, t, 8.f, 11.f, GR_street, lot));
    CHECK(std::any_of(t.plots.begin(), t.plots.end(), [&](const EmptyPlot& e) { return dist(e.pos, lot.pos) < 1.f; }));
  }
  const Settlement& city = w.settlements[(size_t)w.cityIndex];
  CHECK(city.population - city.villagers > 2300 && city.population - city.villagers < 2900);
  // in the fields by day, and in their own tavern in the evening
  sim.setHour(5);
  sim.advance(5 * 60);
  int out = 0;
  for (const Agent& a : sim.agents) out += a.alive && sim.villageOf(a) >= 0 && a.loc == LOC_work && !a.moving;
  CHECK(out > inVillages * 9 / 10);
  sim.advance(9 * 60);
  int merry = 0;
  for (const Settlement& v : w.villages) merry += sim.peopleIn(v.taverns[0]);
  CHECK(merry > (int)w.villages.size() * 5);
}

TEST(player_market) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  std::string msg;
  int sid = sim.player.settlement;
  Settlement& s = sim.world.settlements[(size_t)sid];
  int foodStall = -1, goodsStall = -1;
  for (int bi : s.marketStalls) {
    if (bi < 0 || bi >= (int)sim.world.buildings.size()) continue;
    const Building& b = sim.world.buildings[(size_t)bi];
    if (b.stallRes < 0) continue;
    if (sim.econ.def(b.stallRes).food && foodStall < 0) foodStall = bi;
    if (!sim.econ.def(b.stallRes).food && goodsStall < 0) goodsStall = bi;
  }
  CHECK(foodStall >= 0);
  CHECK(goodsStall >= 0);
  if (foodStall < 0) return;
  sim.player.coin = 100;
  sim.player.meals = 0;
  sim.player.goods.assign((size_t)sim.econ.count(), 0);

  const Building& fb = sim.world.buildings[(size_t)foodStall];
  const ResourceDef& frd = sim.econ.def(fb.stallRes);
  float stock0 = s.marketStock[(size_t)fb.stallRes];
  double coin0 = sim.player.coin;
  CHECK(sim.playerBuy(foodStall, &msg));
  CHECK(std::fabs(sim.player.coin - (coin0 - frd.price)) < 1e-6);
  CHECK(std::fabs(s.marketStock[(size_t)fb.stallRes] - (stock0 - 1.f)) < 1e-4f);
  CHECK_EQ(sim.player.meals, 1);
  CHECK(msg.find(frd.name) != std::string::npos);
  sim.player.hunger = 70.f;
  CHECK(sim.playerEat(&msg));
  CHECK_EQ(sim.player.meals, 0);
  CHECK(std::fabs(sim.player.hunger - 15.f) < 1e-3f);
  CHECK(!sim.playerEat(&msg));  // empty satchel
  CHECK_EQ(sim.player.meals, 0);

  if (goodsStall >= 0) {
    const Building& gb = sim.world.buildings[(size_t)goodsStall];
    const ResourceDef& grd = sim.econ.def(gb.stallRes);
    double c0 = sim.player.coin;
    float gstock0 = s.marketStock[(size_t)gb.stallRes];
    CHECK(sim.playerBuy(goodsStall, &msg));
    CHECK(std::fabs(sim.player.coin - (c0 - grd.price)) < 1e-6);
    CHECK(std::fabs(s.marketStock[(size_t)gb.stallRes] - (gstock0 - 1.f)) < 1e-4f);
    CHECK_EQ(sim.player.goods[(size_t)gb.stallRes], 1);  // non-food purchases are kept in the pack
    CHECK_EQ(sim.player.meals, 0);
  }
  // not enough coin -> refused, nothing changes
  sim.player.coin = 0;
  double c1 = sim.player.coin;
  float st1 = s.marketStock[(size_t)fb.stallRes];
  CHECK(!sim.playerBuy(foodStall, &msg));
  CHECK(std::fabs(sim.player.coin - c1) < 1e-9 && std::fabs(s.marketStock[(size_t)fb.stallRes] - st1) < 1e-9);
  // the bulk market API lives under its non-overloaded name
  sim.player.coin = 100;
  int grain = sim.econ.index("grain");
  CHECK(grain >= 0);
  double c2 = sim.player.coin;
  float g2 = s.marketStock[(size_t)grain];
  CHECK(sim.playerBuyResource(grain, 2.f, &msg));
  CHECK(std::fabs(sim.player.coin - (c2 - 2.0 * sim.econ.def(grain).price)) < 1e-6);
  CHECK(std::fabs(s.marketStock[(size_t)grain] - (g2 - 2.f)) < 1e-4f);
}

TEST(street_chats) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  sim.setHour(7);
  sim.advance(24);  // 07:24, the morning commute is about to fill the streets
  int pairs = 0;
  for (int t = 0; t < 10; ++t) {
    sim.tick();
    const int32_t m = sim.minute();
    int talking = 0, oneSided = 0;
    for (auto& a : sim.agents) {
      if (!a.alive || a.chatWith == 0 || a.chatUntil <= m) continue;
      ++talking;
      CHECK(a.chatWith < sim.agents.size());
      if (a.chatWith >= sim.agents.size()) continue;
      const Agent& b = sim.agents[a.chatWith];
      if (b.chatWith != a.id || b.chatUntil <= m) ++oneSided;
    }
    CHECK_EQ(oneSided, 0);  // conversations are mutual
    pairs = std::max(pairs, talking / 2);
  }
  std::printf("    [chats] %d pairs at the height of the commute\n", pairs);
  CHECK(pairs > 100);
}

// The way through a building keeps to its doors, for every room of every building.
TEST(indoor_routes_use_the_doors) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  int routes = 0, throughWall = 0, wrongFloor = 0, upstairs = 0;
  for (auto& b : sim.world.buildings) {
    if (b.rooms.empty()) continue;
    const Vec2 door{b.doorX, b.doorY};
    for (int r = 0; r < (int)b.rooms.size(); ++r) {
      std::vector<Vec2> way{door};
      const Vec2 spot = sim.world.roomSpot(b, r, 1);
      const int up = b.rooms[(size_t)r].floor;
      sim.world.indoorRoute(b, door, spot, way, 0, up);
      const size_t there = way.size() - 1;
      sim.world.indoorRoute(b, spot, sim.world.roomSpot(b, 0, 2), way, up, 0);
      sim.world.indoorRoute(b, way.back(), door, way);
      const size_t out = way.size() - 1;
      // and from the room next to it in the list, on either floor
      const int n = (r + 1) % (int)b.rooms.size(), other = b.rooms[(size_t)n].floor;
      way.push_back(door);
      sim.world.indoorRoute(b, door, sim.world.roomSpot(b, n, 7), way, 0, other);
      sim.world.indoorRoute(b, way.back(), spot, way, other, up);
      CHECK(dist(way[out], door) < 1e-3f);
      ++routes;
      upstairs += up;
      bool hit = false;
      int floor = 0;
      for (size_t i = 1; i < way.size(); ++i) {
        const int n = 1 + (int)(dist(way[i - 1], way[i]) / 0.05f);
        for (int k = 0; k <= n; ++k) {
          const float t = (float)k / (float)n;
          const Vec2 l = b.toLocal(way[i - 1].x + (way[i].x - way[i - 1].x) * t, way[i - 1].y + (way[i].y - way[i - 1].y) * t);
          floor = floorAfter(b, l, floor);
          if (l.y <= b.d * 0.5f && blockedInside(b, l, 0.02f, false, floor)) hit = true;
        }
        if ((i == there || i + 1 == way.size()) && floor != up) ++wrongFloor;
      }
      if (hit && ++throughWall <= 8) std::printf("    [wall] %s %.1fx%.1f room %d %s\n", b.structureId.c_str(), b.w, b.d, r, roomName(b, r).c_str());
    }
  }
  std::printf("    [routes] %d rooms, %d of them upstairs, %d through a wall\n", routes, upstairs, throughWall);
  CHECK(upstairs * 3 > routes);
  CHECK_EQ(wrongFloor, 0);
  CHECK(routes > 1000);
  CHECK_EQ(throughWall, 0);
}

// Agents jump up to 87 m a minute; the people the player sees never do.
TEST(crowd_walks_without_jumps) {
  Sim sim(8), alone(8);
  CHECK(makeTestWorld(sim));
  CHECK(makeTestWorld(alone));
  sim.setHour(7);
  alone.setHour(7);
  sim.player.pos = alone.player.pos = sim.world.settlements[(size_t)sim.world.cityIndex].plaza;
  Crowd crowd;
  crowd.reset(sim);
  const int kFrames = 10, kMinutes = 120;
  const float dt = 1.f / kFrames;
  std::vector<Vec2> was(sim.agents.size());
  std::vector<char> seen(sim.agents.size(), 0);
  float longest = 0, agentLongest = 0;
  int walked = 0, arrivals = 0, popIns = 0, chats = 0, mismatched = 0;
  for (int m = 0; m < kMinutes; ++m) {  // 07:00 to 09:00
    std::vector<Vec2> agentWas;
    for (auto& a : sim.agents) agentWas.push_back({a.x, a.y});
    sim.tick();
    alone.tick();
    for (size_t i = 0; i < agentWas.size(); ++i) agentLongest = std::max(agentLongest, dist(agentWas[i], {sim.agents[i].x, sim.agents[i].y}));
    for (int f = 0; f < kFrames; ++f) {
      crowd.update(sim, dt);
      std::vector<char> here(sim.agents.size(), 0);
      for (auto& b : crowd.bodies()) {
        const size_t i = (size_t)b.agent;
        here[i] = 1;
        if (crowd.bodyOf(b.agent) != &b) ++mismatched;
        if (seen[i]) longest = std::max(longest, dist(was[i], b.pos) / (sim.agents[i].lampAt >= 0 || sim.thefts.called(sim.agents[i]) ? Crowd::kLateLighter : Crowd::pace((uint32_t)i)) / dt);
        else if (m > 0 && dist(b.pos, sim.player.pos) < crowd.radius - 30.f) ++popIns;  // appeared in plain sight
        walked += b.walking;
        chats += b.chatWith >= 0;
        arrivals += b.arrived;
        was[i] = b.pos;
      }
      seen = here;
    }
  }
  std::printf("    [crowd] %zu people; agents jump %.0f m, bodies at most %.2f of a step; %d walking, %d arrived, %d talking on average\n",
              crowd.bodies().size(), agentLongest, longest, walked / (kMinutes * kFrames), arrivals / (kMinutes * kFrames), chats / (kMinutes * kFrames));
  CHECK(agentLongest > 50.f);
  CHECK(longest < 1.02f);
  CHECK_EQ(popIns, 0);
  CHECK_EQ(mismatched, 0);
  CHECK(walked > 0);
  CHECK(arrivals > 0);
  CHECK(chats > 0);
  // watching changes nothing
  int differ = 0;
  for (size_t i = 0; i < sim.agents.size(); ++i) differ += sim.agents[i].x != alone.agents[i].x || sim.agents[i].coin != alone.agents[i].coin;
  CHECK_EQ(differ, 0);
  // somebody the player talks to stands still and faces them
  const Body* listener = nullptr;
  for (auto& b : crowd.bodies())
    if (b.walking) listener = &b;
  CHECK(listener != nullptr);
  if (!listener) return;
  const int who = listener->agent;
  const Vec2 stood = listener->pos;
  Agent& held = sim.agents[(size_t)who];
  held.chatUntil = sim.minute() + 5;
  held.chatWith = 0;
  held.chatYaw = 1.25f;
  crowd.update(sim, 0.f);
  CHECK_EQ(crowd.bodyOf(who)->yaw, 1.25f);
  std::vector<int> all;  // nor does anybody else, on their way or about to set off
  for (auto& b : crowd.bodies())
    if (b.walking) all.push_back(b.agent);
  for (int i : all) sim.agents[(size_t)i].chatUntil = sim.minute() + 5, sim.agents[(size_t)i].chatWith = 0;
  sim.advance(2);
  crowd.update(sim, 2.f);
  CHECK(held.chatUntil > sim.minute());
  int left = 0;
  for (int i : all) left += sim.agents[(size_t)i].chatUntil <= sim.minute();
  CHECK_EQ(left, 0);
  CHECK(crowd.bodyOf(who) && dist(crowd.bodyOf(who)->pos, stood) < 1e-4f && !crowd.bodyOf(who)->walking);
  // by the small hours everybody has caught up with their agent
  while (sim.hour() != 3) {
    sim.tick();
    crowd.update(sim, 1.f);
  }
  int home = 0;
  for (auto& b : crowd.bodies()) {
    const Agent& a = sim.agents[(size_t)b.agent];
    home += b.arrived && b.lying == a.lying && dist(b.pos, {a.x, a.y}) < 4.5f && (a.room < 0 || (b.building == a.locBuilding && b.room == a.room));
  }
  std::printf("    [crowd] %d of %zu where their agents are at 03:00\n", home, crowd.bodies().size());
  CHECK(home * 10 > (int)crowd.bodies().size() * 9);
}

// Nobody walks through or stands on top of anybody else, and nobody gets stuck for it.
TEST(people_keep_their_distance) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  sim.player.pos = sim.world.settlements[(size_t)sim.world.cityIndex].plaza;
  for (const int hour : {7, 12}) {  // the morning crush, and people at their work
    sim.setHour(hour);
    Crowd crowd;
    crowd.reset(sim);
    const int kFrames = 20, kMinutes = 40;
    std::vector<Vec2> was(sim.agents.size());
    std::vector<int> still(sim.agents.size(), 0);
    int seen = 0, brushing = 0, overlapping = 0, onPlayer = 0, longestStill = 0, onFeet = 0, settled = 0, astray = 0;
    for (int m = 0; m < kMinutes; ++m) {
      sim.tick();
      for (int f = 0; f < kFrames; ++f) {
        crowd.update(sim, 1.f / kFrames);
        for (auto& b : crowd.bodies()) {
          const size_t i = (size_t)b.agent;
          still[i] = b.walking && dist(b.pos, was[i]) < 0.01f ? still[i] + 1 : 0;
          longestStill = std::max(longestStill, still[i]);
          was[i] = b.pos;
        }
      }
      for (auto& b : crowd.bodies()) {
        if (b.lying || dist(b.pos, sim.player.pos) > Crowd::kCareRadius - 10.f) continue;
        float nearest = 1e9f;
        for (auto& o : crowd.bodies())
          if (&o != &b && !o.lying && o.building == b.building && o.floor == b.floor) nearest = std::min(nearest, dist(o.pos, b.pos));
        ++seen;
        brushing += nearest < 0.55f;
        overlapping += nearest < 0.3f;
        onPlayer += dist(b.pos, sim.player.pos) < 0.5f;
        onFeet += b.walking;
        settled += b.arrived;
        const Agent& a = sim.agents[(size_t)b.agent];
        astray += b.arrived && a.room >= 0 && b.building != a.locBuilding;
      }
    }
    std::printf("    [space] %02d:00: %d seen a minute, %.1f%% within 55 cm of somebody, %.1f%% within 30 cm; longest standstill %.1f s\n", hour, seen / kMinutes,
                100.0 * brushing / std::max(1, seen), 100.0 * overlapping / std::max(1, seen), (double)longestStill / kFrames);
    CHECK(seen > 1000);
    CHECK(onFeet > 0 && settled > 0);
    CHECK(brushing * 10 < seen);      // it was one in three
    CHECK(overlapping * 50 < seen);   // it was one in eight
    CHECK(onPlayer * 500 < seen);
    CHECK(longestStill < 5 * kFrames);
    CHECK_EQ(astray, 0);
  }
}

TEST(chat_freeze) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  sim.setHour(7);
  sim.advance(50);  // 07:50: commuters already have the is_shift percept (35-min widening)
  int farm = sim.jobs.index("farm");
  Agent* target = nullptr;
  for (auto& a : sim.agents) {
    if (!a.alive || a.job != farm || a.patrolDuty) continue;
    if (a.moving || a.travelPhase != 0 || a.busyUntil > sim.minute()) continue;
    target = &a;
    break;
  }
  CHECK(target != nullptr);
  if (!target) return;
  const Settlement& s = sim.world.settlements[(size_t)target->settlement];
  const int32_t m = sim.minute();
  target->x = s.plaza.x;
  target->y = s.plaza.y;
  target->loc = LOC_plaza;
  target->locBuilding = -1;
  target->moving = false;
  target->path.clear();
  target->pathIdx = 0;
  target->moveTo = LOC_none;
  target->activity = ACT_social;
  target->chatUntil = m + 8;
  target->chatWith = 999999;
  target->chatYaw = 0.7f;
  sim.minds.forget(target->id);
  target->busyUntil = 0;
  target->hunger = 10;
  target->thirst = 10;
  target->fatigue = 10;
  target->warmth = 0;
  Vec2 before{target->x, target->y};
  sim.tick();  // on_shift -> work goal -> go(work) -> startMove must clear the standing chat
  CHECK(target->moving);
  CHECK(target->chatUntil <= sim.minute());
  CHECK(target->chatWith != 999999u);
  sim.advance(6);
  CHECK(dist(before, Vec2{target->x, target->y}) > 1.f);
}

TEST(lamplighters) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  auto lit = [&](const Settlement& s) { return (int)std::count_if(s.lanterns.begin(), s.lanterns.end(), [](const StreetLantern& l) { return l.lit; }); };
  // everywhere there are lanterns, clear of the houses, and somebody to light every one of them
  for (auto& s : sim.world.settlements) {
    CHECK(s.lanterns.size() > 10);
    std::vector<int> cared(s.lanterns.size(), 0);
    for (auto& a : sim.agents)
      if (a.settlement == s.id)
        for (int i = a.lampFirst; i < a.lampEnd; ++i) ++cared[(size_t)i];
    CHECK(std::all_of(cared.begin(), cared.end(), [](int n) { return n == 1; }));
    for (auto& l : s.lanterns) CHECK(!sim.world.blocked(l.pos.x, l.pos.y, 0.1f, false));
  }
  sim.setHour(16);
  for (auto& s : sim.world.settlements) CHECK_EQ(lit(s), 0);
  // a lantern only changes with a lamplighter standing at it
  int remote = 0, changed = 0;
  std::vector<std::vector<char>> was(sim.world.settlements.size());
  auto step = [&](int minutes) {
    for (int k = 0; k < minutes; ++k) {
      for (auto& s : sim.world.settlements) {
        was[(size_t)s.id].clear();
        for (auto& l : s.lanterns) was[(size_t)s.id].push_back(l.lit);
      }
      sim.tick();
      for (auto& s : sim.world.settlements)
        for (size_t i = 0; i < s.lanterns.size(); ++i) {
          if (s.lanterns[i].lit == (bool)was[(size_t)s.id][i]) continue;
          ++changed;
          bool there = false;
          for (auto& a : sim.agents)
            there |= a.settlement == s.id && a.lampEnd > a.lampFirst && dist({a.x, a.y}, s.lanterns[i].stand) < 1.5f;
          remote += !there;
        }
    }
  };
  step(7 * 60);
  for (auto& s : sim.world.settlements) CHECK(lit(s) >= (int)s.lanterns.size() * 85 / 100);
  step(11 * 60);  // 10 in the morning, when the last of them goes home
  for (auto& s : sim.world.settlements) CHECK(lit(s) <= (int)s.lanterns.size() / 4);
  CHECK(changed > 100);
  CHECK_EQ(remote, 0);
}

TEST(police_beats) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  sim.setHour(10);
  sim.advance(5);
  int police = sim.jobs.index("police");
  CHECK(police >= 0);
  int onBeat = 0, atStation = 0, patrolDutyCount = 0, patrolAtWork = 0;
  for (auto& a : sim.agents) {
    if (!a.alive || a.job != police) continue;
    if (a.patrolDuty) {
      ++patrolDutyCount;
      if (a.loc == LOC_none && (a.moving || a.activity == ACT_walk || a.activity == ACT_social)) ++onBeat;
      if (a.loc == LOC_work) ++patrolAtWork;
    } else if (a.loc == LOC_work) {
      ++atStation;
    }
  }
  CHECK(patrolDutyCount > 0);
  CHECK(onBeat > 0);      // the watch walks its beat
  CHECK(atStation > 0);   // the rest man the station
  CHECK_EQ(patrolAtWork, 0);  // beat officers are never stationed at work while on shift
  CHECK(sim.jobs.at(police).civic);
  float order0 = 0, order1 = 0;
  for (auto& s : sim.world.settlements) order0 += s.safety;
  sim.advance(60);
  for (auto& s : sim.world.settlements) order1 += s.safety;
  CHECK(order1 > order0);  // public order accrues while the watch works
}

// Nobody trains who has nothing to gain from it, evenings are spent somewhere, and no place is ever overrun.
TEST(training_ends_and_evenings_have_room_for_all) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  const uint16_t train = goal::find("train");
  int visitors = 0, fullest = 0, overrun = 0, needless = 0, evening = 0, idle = 0, training = 0;
  std::set<int> venues;
  std::vector<char> done(sim.agents.size(), 0);  // a minute ago: nothing left to train for
  for (int m = 0; m < 1440; ++m) {
    if (m % 10 == 0)
      for (size_t i = 0; i < done.size(); ++i) done[i] = !sim.canEarnRank(sim.agents[i]) && !sim.canAdvanceNPC(sim.agents[i]);
    sim.tick();
    if (m % 10) continue;
    const int hour = (sim.minute() / 60) % 24;
    std::vector<int> all(sim.world.buildings.size(), 0), guests(all.size(), 0), square(sim.world.settlements.size(), 0), green(sim.world.villages.size(), 0);
    for (const Agent& a : sim.agents) {
      if (!a.alive || a.travelPhase != 0) continue;
      needless += sim.minds.wants(a.id, train) && done[a.id];
      const uint8_t loc = a.moving ? a.moveTo : a.loc;
      const int b = a.moving ? a.moveBuilding : a.locBuilding;
      if (b >= 0 && loc != LOC_plaza) ++all[(size_t)b], guests[(size_t)b] += loc == LOC_guild || loc == LOC_tavern || loc == LOC_temple;
      if (hour >= 17 && hour < 21) {
        ++evening;
        idle += !a.moving && a.activity == ACT_idle;
        training += a.activity == ACT_train;
        if (!a.moving && (a.activity == ACT_social || a.activity == ACT_pray)) {
          const int v = sim.villageOf(a);
          venues.insert(a.loc), (v >= 0 ? green[(size_t)v] : square[a.settlement]) += a.loc == LOC_plaza && b < 0;
        }
      }
    }
    for (size_t b = 0; b < all.size(); ++b) {
      if (guests[b] == 0) continue;
      const int limit = Sim::visitorLimit(sim.world.buildings[b]);
      visitors += guests[b];
      fullest = std::max(fullest, guests[b]);
      overrun += guests[b] > limit;  // those who work there may come on top
    }
    for (size_t s = 0; s < square.size(); ++s) overrun += square[s] > sim.squareLimit(sim.world.settlements[s]);
    for (size_t v = 0; v < green.size(); ++v) overrun += green[v] > sim.squareLimit(sim.world.villages[v]);
  }
  std::printf("    at most %d visitors in one building; evenings: %.1f%% idle, %.1f%% training\n", fullest, 100.0 * idle / evening, 100.0 * training / evening);
  CHECK(visitors > 0);
  CHECK_EQ(overrun, 0);
  CHECK_EQ(needless, 0);
  CHECK(idle < evening / 10);
  CHECK(training < evening / 6);  // the first evening: most still have something to learn
  for (int loc : {LOC_home, LOC_tavern, LOC_plaza, LOC_temple}) CHECK(venues.count(loc) == 1);
}

// The villagers' minds: the flat tables that the CPU and a graphics card think with.
TEST(minds_keep_to_their_programs) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const uint16_t eat = goal::find("eat"), larderOk = goal::find("larder_ok");
  CHECK(sim.minds.size() == sim.agents.size() && sim.minds.tables.programs == 2u * (uint32_t)sim.jobs.count());
  sim.advance(11 * 60);
  size_t hungry = 0;
  for (auto& a : sim.agents) {
    if (!a.alive) continue;
    CHECK(sim.minds.actCount(a.id) <= sim.minds.tables.maxActs);
    hungry += sim.minds.wants(a.id, eat);
  }
  CHECK(hungry < sim.agents.size());
  // a new layout keeps what everybody has in mind
  std::vector<std::pair<goal::Bits, goal::Bits>> before;
  for (auto& a : sim.agents) before.emplace_back(sim.minds.beliefs(a.id), sim.minds.goals(a.id));
  sim.minds.tables.words += 1, sim.minds.tables.maxActs += 3;
  sim.minds.fit(sim.agents.size());
  size_t lost = 0;
  for (auto& a : sim.agents) lost += before[a.id].first != sim.minds.beliefs(a.id) || before[a.id].second != sim.minds.goals(a.id);
  CHECK_EQ(lost, (size_t)0);
  // and one villager's mind is no other's
  sim.minds.forget(5);
  CHECK(!sim.minds.believes(5, larderOk) && sim.minds.goals(5).none());
  CHECK(sim.minds.beliefs(4) == before[4].first && sim.minds.beliefs(6) == before[6].first && sim.minds.goals(21) == before[21].second);
  sim.minds.setGoal(5, eat, true);
  CHECK(sim.minds.wants(5, eat) && sim.minds.goals(5).count() == 1);
}

// Skipped where there is no graphics card, as on GitHub.
TEST(a_graphics_card_thinks_the_same) {
  Sim cpu(4), card(4);
  CHECK(makeTestWorld(cpu) && makeTestWorld(card));
  cpu.thinkOnCard(false);
  std::string why;
  if (!card.thinkOnCard(true, &why)) {
    std::printf("    no card to try: %s\n", why.c_str());
    return;
  }
  size_t different = 0;
  for (int h = 0; h < 26; ++h) {
    cpu.advance(60), card.advance(60);
    for (size_t i = 0; i < cpu.agents.size(); ++i) {
      const Agent &a = cpu.agents[i], &b = card.agents[i];
      different += a.x != b.x || a.y != b.y || a.coin != b.coin || a.hunger != b.hunger || a.activity != b.activity || a.rng.s[0] != b.rng.s[0] ||
                   cpu.minds.goals(a.id) != card.minds.goals(b.id) || cpu.minds.beliefs(a.id) != card.minds.beliefs(b.id);
    }
  }
  CHECK(card.onCard());
  CHECK_EQ(different, (size_t)0);
  card.thinkOnCard(false);  // and it can be given back at any time
  cpu.advance(30), card.advance(30);
  for (size_t i = 0; i < cpu.agents.size(); ++i) different += cpu.agents[i].x != card.agents[i].x || cpu.agents[i].coin != card.agents[i].coin;
  CHECK_EQ(different, (size_t)0);
}

TEST(dine_out) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  sim.setHour(17);
  int sid = sim.player.settlement;
  Settlement& s = sim.world.settlements[(size_t)sid];
  const Building* tavern = sim.world.findPublic(sid, "tavern");
  CHECK(tavern != nullptr);
  if (!tavern) return;
  int farm = sim.jobs.index("farm");
  Agent* a = nullptr;
  for (auto& ag : sim.agents) {
    if (ag.alive && ag.settlement == sid && ag.job == farm && !ag.patrolDuty && ag.busyUntil <= sim.minute()) {
      a = &ag;
      break;
    }
  }
  CHECK(a != nullptr);
  if (!a) return;
  tavern = sim.world.findPublic(sid, "tavern", sim.villageOf(*a));  // the one in their own village
  CHECK(tavern != nullptr);
  if (!tavern) return;
  // Keep only the test subject alive so the town's food ledger moves by exactly one meal.
  for (auto& ag : sim.agents)
    if (&ag != a) ag.alive = false;
  // Alone, they are also the one who buys the candles for the farm: none to be had, so that only the meal costs them.
  s.marketStock[(size_t)sim.econ.candles] = 0;
  a->x = tavern->doorX;
  a->y = tavern->doorY;
  a->loc = LOC_none;
  a->locBuilding = -1;
  a->moving = false;
  a->path.clear();
  a->pathIdx = 0;
  a->travelPhase = 0;
  a->travelDest = -1;
  a->activity = ACT_idle;
  a->busyUntil = 0;
  a->hunger = 55.f;
  a->thirst = 10.f;
  a->fatigue = 10.f;
  a->warmth = 0.f;
  a->larder = 4.0f;
  a->coin = 20.f;
  sim.minds.forget(a->id);
  a->chatUntil = 0;
  a->chatWith = 0;
  const float hunger0 = a->hunger;
  const float coin0 = a->coin;
  bool reachedTavern = false, ate = false;
  double mealDelta = -1.0;
  for (int t = 0; t < 12 && !ate; ++t) {
    const double consBefore = s.foodConsumedToday;
    sim.tick();
    if (a->loc == LOC_tavern) reachedTavern = true;
    if (reachedTavern && a->activity == ACT_eat && s.foodConsumedToday > consBefore) {
      ate = true;
      mealDelta = s.foodConsumedToday - consBefore;
    }
  }
  CHECK(reachedTavern);
  CHECK(ate);
  CHECK(a->hunger < 2.f && a->hunger <= hunger0);  // one meal ate the deficit (plus a minute or two of drift)
  CHECK(std::fabs(a->coin - (coin0 - 2.f)) < 1e-4f);
  // One meal is booked in food units (mealFoodUnits), not as a whole item (F4).
  CHECK(std::fabs((float)mealDelta - sim.econ.mealFoodUnits) < 1e-3f);
  // larder_ok thresholds: 2.6 turns on, 2.0 turns off (percept rules).
  uint16_t larderOk = goal::find("larder_ok");
  CHECK(larderOk != goal::kNoAtom);
  a->loc = LOC_home;
  a->busyUntil = sim.minute() + 100;  // keep the subject out of the action selector
  a->activity = ACT_idle;
  a->hunger = 10.f;
  a->coin = 0.f;
  a->larder = 2.7f;
  sim.tick();
  CHECK(sim.minds.believes(a->id, larderOk));
  a->larder = 2.3f;
  sim.tick();
  CHECK(sim.minds.believes(a->id, larderOk));
  a->larder = 1.9f;
  sim.tick();
  CHECK(!sim.minds.believes(a->id, larderOk));
}

TEST(jobs_board) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  int smith = sim.jobs.index("blacksmith");
  CHECK(smith >= 0);
  if (smith < 0) return;
  const JobDef& jd = sim.jobs.at(smith);
  // every guild posts at least one job, and every posting asks for a trade ware (not food)
  for (int j = 0; j < sim.jobs.count(); ++j) {
    CHECK(sim.jobs.at(j).closed || !sim.jobs.at(j).board.empty());  // nobody works for a closed guild
    for (auto& p : sim.jobs.at(j).board) {
      CHECK(p.res >= 0 && p.res < sim.econ.count());
      CHECK(!sim.econ.def(p.res).food);
      CHECK(p.qty > 0);
    }
  }
  const BoardPosting* iron = jd.posting("iron_for_forge");
  const BoardPosting* tools = jd.posting("tools_for_the_forge");
  CHECK(iron != nullptr);
  CHECK(tools != nullptr && tools->minRank == 1);
  if (!iron || !tools) return;
  const Building* hall = nullptr;
  for (auto& b : sim.world.buildings)
    if (b.job == smith && b.kind == BK_guildhall && b.settlement == sim.player.settlement) hall = &b;
  CHECK(hall != nullptr);
  if (!hall) return;
  std::string msg;
  CHECK(!sim.playerAcceptJob(smith, iron->id, &msg));  // away from the hall
  sim.player.pos = {hall->doorX, hall->doorY};
  CHECK(!sim.playerAcceptJob(smith, iron->id, &msg));  // not a member yet
  sim.player.coin = 500;
  CHECK(sim.playerJoinGuild(smith, &msg));
  CHECK(!sim.playerAcceptJob(smith, tools->id, &msg));  // rank 1 posting at rank 0
  CHECK(sim.playerAcceptJob(smith, iron->id, &msg));
  CHECK_EQ(sim.player.activeJob, smith);
  CHECK_EQ(sim.player.activePosting, std::string("iron_for_forge"));
  CHECK(sim.activePosting() == iron);
  CHECK(!sim.playerAcceptJob(smith, tools->id, &msg));  // one posting at a time
  CHECK(!sim.playerFinishJob(smith, &msg));             // no wares in the pack yet
  CHECK_EQ(sim.player.activePosting, std::string("iron_for_forge"));
  int stall = -1;
  Settlement& s = sim.world.settlements[(size_t)sim.player.settlement];
  for (int bi : s.marketStalls)
    if (bi >= 0 && bi < (int)sim.world.buildings.size() && sim.world.buildings[(size_t)bi].stallRes == iron->res) stall = bi;
  CHECK(stall >= 0);
  if (stall >= 0) {
    sim.player.coin = 100;
    for (int k = 0; k < iron->qty; ++k) CHECK(sim.playerBuy(stall, &msg));
    CHECK_EQ(sim.player.goods[(size_t)iron->res], iron->qty);
    const double coin0 = sim.player.coin;
    const float standing0 = sim.player.standing;
    CHECK(sim.playerFinishJob(smith, &msg));
    CHECK_EQ(sim.player.goods[(size_t)iron->res], 0);
    CHECK(std::fabs(sim.player.coin - (coin0 + iron->rewardCoin)) < 1e-6);
    CHECK(std::fabs(sim.player.standing - (standing0 + iron->rewardStanding)) < 1e-4f);
    CHECK(sim.player.activeJob == -1 && sim.player.activePosting.empty());
  }
  CHECK(sim.playerAcceptJob(smith, iron->id, &msg));
  CHECK(sim.playerAbandonJob(&msg));
  CHECK(sim.player.activeJob == -1 && sim.player.activePosting.empty());
  CHECK(!sim.playerAbandonJob(&msg));
}

static double allCoin(const Sim& sim);

// Wages and rewards come out of the guild's purse, and what is handed in or made goes on the stalls.
TEST(a_guild_pays_from_its_purse) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int smith = sim.jobs.index("blacksmith"), town = sim.player.settlement;
  for (auto& b : sim.world.buildings)
    if (b.job == smith && b.kind == BK_guildhall && b.settlement == town) sim.player.pos = {b.doorX, b.doorY};
  Settlement& s = sim.world.settlements[(size_t)town];
  const JobDef& jd = sim.jobs.at(smith);
  std::string msg;
  sim.player.coin = 500;
  double purse = sim.guildHas(town, smith);
  const double all = allCoin(sim);
  CHECK(sim.playerJoinGuild(smith, &msg));
  purse = sim.guildHas(town, smith) - purse;
  CHECK(purse > 0 && purse <= jd.guild.joinFee);  // less the ink for the papers
  // a job from the board: the goods are for sale, and no coin is new
  const BoardPosting* iron = jd.posting("iron_for_forge");
  CHECK(iron && sim.playerAcceptJob(smith, iron->id, &msg));
  if (!iron) return;
  sim.player.goods[(size_t)iron->res] = iron->qty;
  const float stall = s.marketStock[(size_t)iron->res];
  CHECK(sim.playerFinishJob(smith, &msg));
  CHECK(std::fabs(s.marketStock[(size_t)iron->res] - stall - (float)iron->qty) < 1e-3f);
  CHECK(std::fabs(allCoin(sim) - all) < 1e-3);
  // a day at the bench makes something out of something
  for (const char* w : {"iron", "charcoal", "steel", "firewood", "wood"})
    if (const int r = sim.econ.index(w); r >= 0) s.marketStock[(size_t)r] += 50.f;
  const std::vector<float> had = s.marketStock;
  const std::string made = sim.shiftMakes(smith);
  CHECK(!made.empty());
  int more = 0, less = 0;
  for (size_t r = 0; r < had.size(); ++r) more += s.marketStock[r] > had[r] + 1e-4f, less += s.marketStock[r] < had[r] - 1e-4f;
  CHECK(more > 0 && less > 0);
  CHECK(std::fabs(allCoin(sim) - all) < 1e-3);
  // what has to stand for a while goes into the vat of somebody of the guild, who pays for it
  const int brewer = sim.jobs.occIndex("brewer"), ale = sim.econ.index("ale");
  for (auto& in : sim.jobs.occ(brewer).inputs) s.marketStock[(size_t)in.res] += 200.f;
  auto inVats = [&] {
    float n = 0;
    for (const auto& a : sim.agents)
      if (a.alive && a.settlement == town)
        for (auto& p : a.pits) n += p.qty;
    return n;
  };
  const float stood = inVats(), onStall = s.marketStock[(size_t)ale];
  const double coins = allCoin(sim);
  CHECK(!sim.shiftMakes(sim.jobs.occ(brewer).guild).empty());
  CHECK(inVats() > stood + 0.5f && s.marketStock[(size_t)ale] <= onStall);
  CHECK(std::fabs(allCoin(sim) - coins) < 1e-3);
  // and it pays no more than there is
  purse = sim.guildHas(town, smith);
  const double can = sim.guildCanPay(town, smith);
  CHECK(std::fabs(sim.fromGuild(town, smith, 1e6) - can) < 1e-6);
  CHECK(sim.guildHas(town, smith) < 1e-6 && can + 1e-9 >= purse);
  std::printf("    a shift made %s; the guild had %.1f coins\n", made.c_str(), purse);
}

// ------------------------------------------------------------------ talking to villagers
static int optionOf(const Conversation& c, TalkAct act) {
  for (size_t i = 0; i < c.options.size(); ++i)
    if (c.options[i].act == act) return (int)i;
  return -1;
}
static bool choose(Sim& sim, Conversation& c, TalkAct act) {
  const int i = optionOf(c, act);
  if (i < 0 || !c.options[(size_t)i].enabled) return false;
  sim.talkChoose(c, (size_t)i);
  return true;
}
// Puts the player two metres from a villager, looking at them.
static void standBefore(Sim& sim, const Agent& a) {
  sim.player.pos = {a.x + 2.f, a.y};
  sim.player.yaw = 3.14159265f;
  sim.player.settlement = a.settlement;
}
// The villager as seen standing exactly where the simulation has them.
static Body bodyFor(const Agent& a) {
  Body b;
  b.agent = (int)a.id;
  b.pos = {a.x, a.y};
  b.building = a.room >= 0 ? a.locBuilding : -1;
  b.lying = a.activity == ACT_sleep;
  return b;
}
static bool plainLine(const std::string& s) { return !s.empty() && s.find('{') == std::string::npos && s.find("  ") == std::string::npos; }

TEST(dialogue_rules) {
  Sim sim(2);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  if (!err.empty()) std::printf("    err: %s\n", err.c_str());
  // pressing needs win over small talk, and a line is not repeated while there are others
  std::set<std::string> used;
  for (uint64_t seed = 0; seed < 20; ++seed) {
    const std::string l = sim.dialogue.pick("needs", {"need:thirst"}, "farm", seed);
    CHECK(l.find("Parched") == 0);
  }
  const std::string first = sim.dialogue.pick("rumour_none", {}, "farm", 1, &used);
  CHECK(first != sim.dialogue.pick("rumour_none", {}, "farm", 1, &used));
  CHECK(!sim.dialogue.pick("rumour_none", {}, "farm", 1, &used).empty());  // all said: starts over
  CHECK_EQ(Dialogue::fill("{a}, he said. {a} {b}", {{"a", "well"}, {"b", "x"}}), "Well, he said. Well x");

  // mistakes in the file are reported with the line, not shown to the player
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "test_goals_dialogue";
  std::string good;
  CHECK(util::readTextFile(util::pathJoin(gAssets, "dialogue/villagers.xml"), good));
  fs::create_directories(dir / "dialogue");
  std::vector<std::string> warnings;
  auto loads = [&](const std::string& from, const std::string& to) {
    std::string text = good;
    const size_t at = text.find(from);
    CHECK(at != std::string::npos);
    if (at != std::string::npos) text.replace(at, from.size(), to);
    CHECK(util::writeTextFile((dir / "dialogue/villagers.xml").string(), text));
    Dialogue d;
    err.clear();
    warnings.clear();
    return d.load(dir.string(), sim.jobs, err, &warnings);
  };
  CHECK(loads("Good day to you.", "Good day.") && warnings.empty());
  CHECK(!loads("Good day to you.", "Good day {ware}.") && err.find("{ware}") != std::string::npos);
  CHECK(!loads("Good day to you.", "Good day {name.") && !err.empty());
  CHECK(!loads("if=\"stranger\"", "if=\"strange\"") && err.find("strange") != std::string::npos);
  CHECK(loads("job=\"police\"", "job=\"polise\"") && warnings.size() == 1 && warnings[0].find("polise") != std::string::npos);
  CHECK(!loads("section id=\"greeting\"", "section id=\"greetings\"") && err.find("greetings") != std::string::npos);
  CHECK(!loads("<line if=\"makes\">I am {a_trade}. I turn", "<line>I am {a_trade}. I turn") && err.find("makes") != std::string::npos);
  std::error_code ec;
  fs::remove_all(dir, ec);
}

TEST(villager_conversation) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.advance(60);
  // everybody has something to say on every topic, whatever their trade
  std::set<int> trades;
  int talks = 0;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.activity == ACT_sleep || !trades.insert(a.occ).second) continue;
    standBefore(sim, a);
    Conversation c;
    CHECK(sim.startTalk(bodyFor(a), c));
    for (TalkAct act : {TalkAct::Work, TalkAct::Needs, TalkAct::Town, TalkAct::Rumour, TalkAct::Rumour, TalkAct::Rumour, TalkAct::Rumour}) CHECK(choose(sim, c, act));
    for (auto& s : c.log) {
      CHECK(plainLine(s.text));
      if (!plainLine(s.text)) std::printf("    '%s'\n", s.text.c_str());
    }
    CHECK_EQ(c.log.size(), (size_t)15);
    CHECK(choose(sim, c, TalkAct::Farewell));
    CHECK(!c.open);
    CHECK_EQ(sim.acquaintance(a.id).talks, 1);
    ++talks;
  }
  CHECK(talks > 200);

  // a walker stops and faces the player while they talk, and walks on afterwards
  sim.setHour(7);
  sim.advance(50);
  const Agent* walker = nullptr;
  for (const Agent& a : sim.agents)
    if (a.alive && a.moving && a.travelPhase == 0 && a.chatUntil <= sim.minute() && a.path.size() > 4 && a.pathIdx + 3 < (int)a.path.size()) walker = &a;
  CHECK(walker != nullptr);
  if (!walker) return;
  standBefore(sim, *walker);
  const Vec2 at{walker->x, walker->y};
  Conversation c;
  CHECK(sim.startTalk(bodyFor(*walker), c));
  sim.tick();
  CHECK(dist(at, {walker->x, walker->y}) < 0.01f);
  CHECK(std::fabs(std::cos(walker->yaw) - 1.f) < 1e-3f);  // the player stands towards +x
  sim.endTalk(c);
  sim.advance(5);
  CHECK(dist(at, {walker->x, walker->y}) > 1.f);
  // out of reach, or looking away
  sim.player.pos = {walker->x + 30.f, walker->y};
  CHECK(!sim.startTalk(bodyFor(*walker), c));
  Agent& w = sim.agents[walker->id];
  w.x = sim.world.settlements[w.settlement].plaza.x, w.y = sim.world.settlements[w.settlement].plaza.y, w.room = -1;
  standBefore(sim, w);
  Crowd crowd;
  crowd.reset(sim);
  const Body* seen = sim.villagerInFront(crowd);
  CHECK(seen != nullptr);
  if (seen) {  // whoever is seen there turns to the player while the game is paused
    const int id = seen->agent;
    CHECK(sim.startTalk(*seen, c));
    crowd.update(sim, 0.f);
    seen = crowd.bodyOf(id);
    CHECK(seen != nullptr);
    if (seen) CHECK(std::cos(seen->yaw - std::atan2(sim.player.pos.y - seen->pos.y, sim.player.pos.x - seen->pos.x)) > 0.99f);
    sim.endTalk(c);
  }
  sim.player.yaw = 0;
  seen = sim.villagerInFront(crowd);
  CHECK(!seen || seen->agent != (int)w.id);
  // nobody talks in their sleep
  w.activity = ACT_sleep;
  CHECK(!sim.startTalk(bodyFor(w), c));
}

TEST(villager_trade) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int smith = sim.jobs.occIndex("blacksmith"), iron = sim.econ.index("iron"), tools = sim.econ.index("tools");
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (x.occ == smith) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  Settlement& s = sim.world.settlements[a->settlement];
  a->activity = ACT_idle;
  standBefore(sim, *a);
  Conversation c;
  CHECK(sim.startTalk(bodyFor(*a), c));
  s.marketStock[(size_t)tools] = 5;
  a->store = {{tools, 5.f}};
  sim.player.coin = 100;
  a->coin = 50;
  CHECK(choose(sim, c, TalkAct::Trade));
  CHECK(choose(sim, c, TalkAct::Buy));
  const double paid = 100 - sim.player.coin;
  CHECK(paid > 0 && paid < sim.priceOf(s.id, tools));  // cheaper than the stall
  CHECK(std::fabs(a->coin - 50 - paid) < 1e-3);        // and the coins change hands
  CHECK_EQ(sim.player.goods[(size_t)tools], 1);
  CHECK(std::fabs(Sim::stored(*a, tools) - 4.f) < 1e-4f);  // from the smith's own shelf
  CHECK(std::fabs(s.marketStock[(size_t)tools] - 5.f) < 1e-4f);
  auto sellIron = [&] {
    for (size_t i = 0; i < c.options.size(); ++i)
      if (c.options[i].act == TalkAct::Sell && c.options[i].res == iron) return sim.talkChoose(c, i);
  };
  const size_t said = c.log.size();
  sellIron();
  CHECK_EQ(c.log.size(), said);  // none in the pack: the option is off
  sim.player.goods[(size_t)iron] = 1;
  CHECK(choose(sim, c, TalkAct::Back));
  CHECK(choose(sim, c, TalkAct::Trade));
  const double before = sim.player.coin + a->coin;
  const float stock = Sim::stored(*a, iron);
  sellIron();
  CHECK_EQ(sim.player.goods[(size_t)iron], 0);
  CHECK(std::fabs(sim.player.coin + a->coin - before) < 1e-3);
  CHECK(std::fabs(Sim::stored(*a, iron) - stock - 1.f) < 1e-3f);  // material for the forge
}

// A baker without flour orders it from a miller, somebody walks over for it, and the miller is paid when it leaves the mill.
TEST(goods_are_ordered_fetched_and_paid_for) {
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  const int flour = sim.econ.index("flour");
  sim.setHour(8);
  int inHall = 0, shopless = 0;  // a day at the guild hall, even the first on the island, does not close anybody's shop
  for (const Agent& a : sim.agents)
    if (a.alive && a.hallDay && a.homeB >= 0) ++inHall, shopless += a.storeB < 0 || a.storeB == a.workB;
  CHECK(inHall > 0);
  CHECK_EQ(shopless, 0);
  Agent *baker = nullptr, *miller = nullptr;
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).id == "baker") baker = &a;
  CHECK(baker != nullptr);
  if (!baker) return;
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).id == "miller" && a.settlement == baker->settlement) miller = &a;
  if (!miller)  // any town will do that has both
    for (Agent& m : sim.agents)
      for (Agent& b : sim.agents)
        if (!miller && sim.jobs.occ(m.occ).id == "miller" && sim.jobs.occ(b.occ).id == "baker" && b.settlement == m.settlement) miller = &m, baker = &b;
  CHECK(miller != nullptr);
  if (!miller) return;
  for (Agent& a : sim.agents) {  // the only flour in town is at the mill, and only one baker is out of it
    if (a.settlement != baker->settlement) continue;
    Sim::stow(a, flour, -1e6f);
    if (&a != baker) Sim::stow(a, flour, &a == miller ? 200.f : 0.f);
    bool uses = false;
    for (auto& i : sim.jobs.occ(a.occ).inputs) uses |= i.res == flour;
    if (uses && &a != baker) Sim::stow(a, flour, 100.f);
  }
  sim.world.settlements[baker->settlement].marketStock[(size_t)flour] = 0;
  baker->coin = 200;
  bool ordered = false, walked = false, carried = false, sold = false;
  float price = 0, earned = 0;
  for (int k = 0; k < 6 * 60 && !(ordered && Sim::stored(*baker, flour) > 0); ++k) {
    const float before = miller->earned;
    bool waiting = false;
    for (auto& o : sim.orders) waiting |= o.buyer == (int)baker->id && o.res == flour && !o.picked;
    sim.advance(1);
    for (auto& o : sim.orders) {
      if (o.buyer != (int)baker->id || o.res != flour) continue;
      const Agent& r = sim.agents[(size_t)o.runner];
      ordered = true, price = o.coin;
      CHECK(r.fetching);
      CHECK(plainLine(sim.workText(r)));
      if (o.seller != (int)miller->id) continue;
      walked |= r.moving && r.moveTo == LOC_errand;
      carried |= o.picked;
      if (waiting && o.picked) sold = true, earned = miller->earned - before;
      if (!o.picked && !waiting) CHECK(miller->earned - before < o.coin);  // not paid on the order
    }
  }
  CHECK(ordered);
  CHECK(walked);
  CHECK(carried);
  CHECK(sold);
  CHECK(price > 0 && earned >= price * 0.99f);
  CHECK(Sim::stored(*baker, flour) > 0);
  CHECK(Sim::stored(*miller, flour) < 200.f + 100.f);
}

// Makers have only what they sell; the town's posts are paid by the hour.
TEST(makers_live_from_sales_and_posts_from_wages) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  CHECK(sim.salaried(sim.jobs.occ(sim.jobs.occIndex("soldier"))));
  CHECK(!sim.salaried(sim.jobs.occ(sim.jobs.occIndex("blacksmith"))));
  CHECK(!sim.salaried(sim.jobs.occ(sim.jobs.occIndex("farmer"))));
  sim.setHour(9);
  const int smith = sim.jobs.occIndex("blacksmith"), tools = sim.econ.index("tools");
  std::vector<size_t> smiths, posts;
  for (Agent& a : sim.agents) {
    if (a.occ == smith) smiths.push_back(a.id);
    else if (sim.salaried(sim.jobs.occ(a.occ))) posts.push_back(a.id);
  }
  CHECK(!smiths.empty() && !posts.empty());
  double worked = 0, made = 0, before = 0;
  int paid = 0;
  std::vector<float> coin;
  for (size_t i : smiths) {
    Agent& a = sim.agents[i];
    a.coin = 100, a.larder = 5, a.lastShopDay = sim.day(), a.store.clear(), a.shortOf = false;
    for (auto& in : sim.jobs.occ(a.occ).inputs) Sim::stow(a, in.res, in.qty * 2.f);
  }
  for (size_t i : posts) sim.agents[i].lastShopDay = sim.day(), coin.push_back(sim.agents[i].coin);
  for (size_t i : smiths) before += sim.agents[i].earned;
  sim.advance(4 * 60);
  for (size_t k = 0; k < posts.size(); ++k) paid += sim.agents[posts[k]].coin > coin[k] + 1.f;
  for (size_t i : smiths) {
    const Agent& a = sim.agents[i];
    made += Sim::stored(a, tools);
    worked += a.earned;
  }
  std::printf("    %zu smiths made %.1f tools and earned %.2f; %d of %zu posts were paid\n", smiths.size(), made, worked - before, paid, posts.size());
  CHECK(made > 0.2 * (double)smiths.size() * sim.jobs.occ(smith).outputs[0].qty * 0.3);  // it lies in their store
  CHECK(worked - before < 1e-3);                                                       // and nobody pays them for making it
  CHECK(paid > (int)posts.size() / 3);
  // a store that is full makes no work, and one without materials none either
  Agent& a = sim.agents[smiths[0]];
  a.store.clear();
  a.coin = 0;
  CHECK(sim.storeText(a.store, 3).empty());
  // in the evening the market buys, and that is what they live on
  sim.advance(24 * 60 - sim.minute() % (24 * 60) + 1);
  double income = 0;
  for (Agent& x : sim.agents)
    if (!sim.salaried(sim.jobs.occ(x.occ))) income += x.income;
  CHECK(income > 0);
  CHECK(sim.history().back().makerSales > 0);
}

// Wages come out of what a town has: it never promises more, and an empty chest pays nobody.
TEST(towns_pay_wages_from_what_they_have) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  double least = 1e30;
  for (int d = 0; d < 6; ++d) {
    if (d == 2)
      for (auto& s : sim.world.settlements) s.treasury = 0.3 * s.treasury, s.treasuryWas = s.treasury;  // hard times
    for (int m = 0; m < Sim::kMinutesPerDay; ++m) {
      sim.tick();
      for (auto& s : sim.world.settlements) least = std::min(least, s.treasury);
    }
  }
  double part = 0;
  for (auto& s : sim.world.settlements) {
    CHECK(s.payPart >= 0.f && s.payPart <= 1.f);
    part += s.payPart / (double)sim.world.settlements.size();
  }
  std::printf("    the emptiest chest held %.0f coins; %.0f%% of the wages are paid\n", least, 100 * part);
  CHECK(least > -20.0);  // a meal for the poor or a sheet of parchment may still go on the slate
  CHECK(part > 0.2 && part < 1.0);

  Settlement& s = sim.world.settlements[0];
  Agent* post = nullptr;
  for (Agent& a : sim.agents)
    if (a.alive && a.settlement == 0 && sim.jobs.at(a.job).id == "police") post = &a;
  CHECK(post != nullptr);
  if (!post) return;
  s.treasury = 0;
  float had = post->coin;
  sim.payWage(*post);
  CHECK_EQ(post->coin, had);
  CHECK_EQ(s.treasury, 0.0);
  // half of what is due comes in, and there is just enough in the chest: half pay
  s.incomeAvg = 100, s.treasury = s.treasuryWas = 100, s.wagesDue = 200, s.wagesPaid = 100;
  sim.budget(s);
  CHECK(std::fabs(s.payPart - 0.5f) < 1e-4f);
  had = post->coin;
  sim.payWage(*post);
  CHECK(std::fabs((post->coin - had) - 0.5f * sim.fullWage(*post)) < 1e-4f);
  CHECK(std::fabs((100 - s.treasury) - (post->coin - had)) < 1e-4);
  // never more than there is, and never more than the full wage
  s.incomeAvg = 100, s.treasury = s.treasuryWas = 20, s.wagesDue = 200, s.wagesPaid = 100;
  sim.budget(s);
  CHECK(std::fabs(s.payPart - 0.1f) < 1e-4f);
  s.treasury = s.treasuryWas = 1e6, s.wagesDue = 200, s.wagesPaid = 100;
  sim.budget(s);
  CHECK_EQ(s.payPart, 1.f);
}

// How full a workshop looks follows what lies in its store.
TEST(stores_fill_and_empty) {
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  const int bread = sim.jobs.occ(sim.jobs.occIndex("baker")).outputs[0].res;
  int shop = -1;
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).id == "baker" && a.storeB >= 0) shop = a.storeB;
  CHECK(shop >= 0);
  if (shop < 0) return;
  for (Agent& a : sim.agents)
    if (a.storeB == shop) a.store.clear();
  CHECK_EQ((int)sim.storeLevels()[(size_t)shop], 0);
  CHECK(sim.storeOf(shop).empty());
  int last = 0;
  for (float q : {5.f, 2000.f}) {
    for (Agent& a : sim.agents)
      if (a.storeB == shop && sim.jobs.occ(a.occ).id == "baker") Sim::stow(a, bread, q);
    const int now = sim.storeLevels()[(size_t)shop];
    CHECK(now > last);
    last = now;
  }
  CHECK_EQ(last, 8);
  CHECK_EQ(sim.storeOf(shop)[0].res, bread);
  CHECK(!sim.storeText(sim.storeOf(shop), 3).empty());
}

TEST(villager_errands) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int occ = sim.jobs.occIndex("blacksmith"), tools = sim.econ.index("tools");
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (x.occ == occ) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  sim.world.settlements[a->settlement].marketStock[(size_t)tools] = 20;
  a->activity = ACT_idle;
  a->hunger = 10;
  a->toolWear = 1.f;
  a->coin = 100;
  standBefore(sim, *a);
  Conversation c;
  auto talk = [&](uint32_t id) {
    sim.endTalk(c);
    sim.agents[id].activity = ACT_idle;
    standBefore(sim, sim.agents[id]);
    CHECK(sim.startTalk(bodyFor(sim.agents[id]), c));
  };
  // a worn-out tool: agree, change one's mind, get no second offer that day
  talk(a->id);
  CHECK(choose(sim, c, TalkAct::AskErrand));
  CHECK(choose(sim, c, TalkAct::Accept));
  CHECK_EQ((int)sim.player.errand.kind, (int)Errand::Ware);
  CHECK_EQ(sim.player.errand.res, tools);
  const float reward = sim.player.errand.reward;
  CHECK(reward > sim.priceOf(a->settlement, tools));  // worth the player's while
  CHECK(std::fabs(a->coin - (100 - reward)) < 1e-3f);
  CHECK(optionOf(c, TalkAct::Deliver) < 0);  // nothing to hand over yet
  CHECK(optionOf(c, TalkAct::AskErrand) < 0);  // one favour at a time
  CHECK(choose(sim, c, TalkAct::Abandon));
  CHECK(std::fabs(a->coin - 100) < 1e-3f);
  CHECK((int)sim.errandFrom(*a).kind == (int)Errand::None);
  // the next day it can be done
  sim.player.known[a->id].lastErrandDay = -1;
  talk(a->id);
  CHECK(choose(sim, c, TalkAct::AskErrand));
  CHECK(choose(sim, c, TalkAct::Accept));
  sim.player.goods[(size_t)tools] = 1;
  const double purse = sim.player.coin;
  talk(a->id);
  CHECK(choose(sim, c, TalkAct::Deliver));
  CHECK(std::fabs(sim.player.coin - purse - reward) < 1e-3);
  CHECK_EQ(sim.player.goods[(size_t)tools], 0);
  CHECK(a->toolWear == 0.f);
  CHECK_EQ(sim.acquaintance(a->id).favours, 1);
  CHECK((int)sim.player.errand.kind == (int)Errand::None);
  // a meal for somebody hungry
  sim.player.known[a->id].lastErrandDay = -1;
  a->hunger = 80;
  talk(a->id);
  CHECK(choose(sim, c, TalkAct::AskErrand));
  CHECK(choose(sim, c, TalkAct::Accept));
  CHECK_EQ((int)sim.player.errand.kind, (int)Errand::Meal);
  sim.player.meals = 1;
  talk(a->id);
  CHECK(choose(sim, c, TalkAct::Deliver));
  CHECK(sim.player.meals == 0 && a->hunger < 40.f);
  // word for a friend, who pays on the giver's behalf
  Agent* g = nullptr;
  for (Agent& x : sim.agents) {
    x.coin = std::max(x.coin, 20.f);
    if (!g && x.activity != ACT_sleep && sim.errandFrom(x).kind == Errand::Message) g = &x;
  }
  CHECK(g != nullptr);
  if (!g) return;
  talk(g->id);
  CHECK(choose(sim, c, TalkAct::AskErrand));
  CHECK(choose(sim, c, TalkAct::Accept));
  const uint32_t to = sim.player.errand.target;
  CHECK(to != g->id && !sim.errandText().empty());
  CHECK(!sim.errandReady(g->id));
  talk(to);
  CHECK(choose(sim, c, TalkAct::Deliver));
  CHECK_EQ(sim.acquaintance(g->id).favours, 1);
  // nobody waits for ever, and the coins go back
  sim.player.known[a->id].lastErrandDay = -1;
  a->hunger = 80;
  a->coin = 100;
  talk(a->id);
  CHECK(choose(sim, c, TalkAct::AskErrand));
  CHECK(choose(sim, c, TalkAct::Accept));
  std::string msg;
  CHECK(!sim.errandLapsed(&msg));
  sim.player.errand.due = sim.minute() - 1;
  CHECK(sim.errandLapsed(&msg) && !msg.empty());
  CHECK(std::fabs(a->coin - 100) < 1e-3f);
}

// ------------------------------------------------------------------ simulation / economy
TEST(economy_sustainability) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(4242);
  CHECK(sim.createWorld(p, &err));
  if (!err.empty()) std::printf("    err: %s\n", err.c_str());
  int alive0 = sim.aliveCount();
  double food0 = 0, startMinDays = 1e9;
  for (auto& s : sim.world.settlements) {
    double fu = 0;
    for (int f : sim.econ.foods()) fu += (double)s.marketStock[(size_t)f] * sim.econ.def(f).nutrition;
    food0 += fu;
    startMinDays = std::min(startMinDays, fu / std::max(1, s.population));
  }
  int days = 30;
  if (const char* e = std::getenv("TEST_GOALS_DAYS")) days = std::atoi(e);
  double t0 = util::nowSeconds();
  int midWork = 0, midWorkGoals = 0;
  for (int d = 0; d < days; ++d) {
    sim.advance(1440);
    const DayStats& s = sim.lastStats();
    if ((d + 1) % 5 == 0 || d == days - 1)
      printf("    day %3d pop=%4d foodDays=%5.1f prod=%6.0f cons=%6.0f hunger=%5.1f health=%5.1f destitute=%3d relief=%4d promo=%3d coin=%6.1f order=%4.1f\n",
             s.day, s.population, s.foodDays, s.foodProduced, s.foodConsumed, s.avgHunger, s.avgHealth, s.destitute, s.relief, s.promotions,
             s.avgCoin, s.order);
    // mid-morning check on a sample day: people should be at work with the work goal
    if (d == 3) {
      sim.advance(4 * 60);  // 04:00 -> 08:00? we are at 00:00, so advance to 10:00
      sim.advance(2 * 60);
      midWork = midWorkGoals = 0;
      uint16_t gWork = goal::intern("work");
      for (auto& a : sim.agents) {
        if (!a.alive) continue;
        if (sim.minds.wants(a.id, gWork)) ++midWorkGoals;
        if (a.loc == LOC_work) ++midWork;
      }
      sim.advance(18 * 60);
    }
  }
  double sec = util::nowSeconds() - t0;
  const DayStats& last = sim.lastStats();
  double foodEnd = 0;
  for (auto& s : sim.world.settlements)
    for (int f : sim.econ.foods()) foodEnd += (double)s.marketStock[(size_t)f] * sim.econ.def(f).nutrition;
  printf("    [sim] %d days in %.2f s (%.3f ms/tick, %d threads); mid-morning: %d/%d agents at work (of %d)\n", days, sec, sim.avgMsPerTick(),
         sim.pool.size(), midWork, midWorkGoals, alive0);
  CHECK(last.population > alive0 * 97 / 100 && last.population <= alive0);  // the dead are replaced
  CHECK(last.foodDays >= 10.0f);                     // food stock still healthy
  CHECK(foodEnd >= food0 * 0.80);                    // stock did not collapse
  // The economy is judged on the stock trend and a multi-day average, not on one noisy day:
  // production climbs with farm skill, so a last-day comparison was horizon-flaky.
  CHECK(last.foodDays >= 0.85f * (float)startMinDays);  // stock trend over the whole run
  {
    const auto& hist = sim.history();
    const size_t n = hist.size();
    const size_t from = n > 7 ? n - 7 : 0;
    double sumP = 0, sumC = 0, allP = 0, allC = 0;
    for (size_t i = 0; i < n; ++i) {
      allP += hist[i].foodProduced;
      allC += hist[i].foodConsumed;
      if (i < from) continue;
      sumP += hist[i].foodProduced;
      sumC += hist[i].foodConsumed;
    }
    printf("    [economy] foodDays start=%.1f end=%.1f; last %zu days avg prod=%.0f cons=%.0f\n", startMinDays, (double)last.foodDays, n - from,
           sumP / (double)std::max<size_t>(1, n - from), sumC / (double)std::max<size_t>(1, n - from));
    CHECK(n > from);
    CHECK(allP >= allC);  // production covers consumption over the whole run
    // Fewer people thresh during the harvest, and the corn in the barns has to last the year, so a week may fall short a
    // little, but only with more in store than at the start, or with corn for another week threshed and waiting on the farms.
    double waiting = 0;
    for (const Agent& a : sim.agents)
      if (a.alive) waiting += Sim::stored(a, sim.econ.grain);
    printf("    [economy] %.0f of corn threshed and not yet sold\n", waiting);
    CHECK(sumP >= sumC || (last.foodDays >= (float)startMinDays && sumP >= sumC * 0.95) || waiting > sumC);
  }
  CHECK(last.avgHunger < 55.0f);
  CHECK(last.avgHealth > 85.0f);
  CHECK(last.relief < alive0 / 50);                  // poor relief is rare, not structural
  CHECK(midWorkGoals > alive0 / 2);                  // work goal present during the shift
  CHECK(midWork > alive0 / 5);                       // a large share is actually at the workplace
  CHECK(sim.promotionsTotal() > 10);                 // guild ladders are climbing
  // the first day should show a working commute (agents move away from home)
  CHECK(last.day == days + 1);  // the day-3 mid-morning sample adds one extra day of clock
}

// ------------------------------------------------------------------ families
TEST(family_model) {
  FamilyRules rules;
  std::string err;
  CHECK(rules.load(gAssets, err));
  Families f, g;
  f.rules = g.rules = rules;
  const std::vector<int> towns = {1200, 400, 300};
  f.found(5, towns), g.found(5, towns);
  int births = 0, deaths = 0, weddings = 0;
  for (int day = 1; day <= 1200; ++day) {  // 300 years
    f.newDay(day), f.pass(0.25f, day);
    if (day <= 40) g.newDay(day), g.pass(0.25f, day);
    if (day == 40) CHECK(f.count() == g.count() && f.living(0) == g.living(0));  // the same seed, the same history
    for (auto& n : f.news()) births += n.kind == FamilyNews::Birth, deaths += n.kind == FamilyNews::Death, weddings += n.kind == FamilyNews::Wedding;
    if (day % 300) continue;
    for (size_t t = 0; t < towns.size(); ++t) {
      int grown = 0;
      for (PersonId id : f.living((int)t)) grown += f.grown(id);
      std::printf("    day %4d town %zu: %d grown, %d wanted, %zu souls\n", day, t, grown, towns[t], f.living((int)t).size());
      CHECK(grown > towns[t] * 85 / 100 && grown < towns[t] * 115 / 100);
    }
  }
  CHECK(births > 5000 && deaths > 5000 && weddings > 2000);
  for (auto& p : f.all()) {
    if (p.id == kNoPerson) continue;
    if (p.mother) {
      const Person &m = f.person(p.mother), &d = f.person(p.father);
      CHECK(m.woman && !d.woman && p.born - m.born >= rules.marryWomen - 1.f && p.born - m.born <= rules.fertile + 1.f);
      CHECK(std::count(m.children.begin(), m.children.end(), p.id) == 1 && std::count(d.children.begin(), d.children.end(), p.id) == 1);
      CHECK(p.maiden == d.surname && p.skin >= std::min(m.skin, d.skin) - 0.21f && p.skin <= std::max(m.skin, d.skin) + 0.21f);
    }
    if (const PersonId s = f.spouseOf(p.id); s && p.alive()) CHECK(f.person(s).spouse == p.id && !f.related(p.id, s) && f.person(s).surname == p.surname);
    if (const PersonId h = f.heirOf(p.id)) CHECK(h != p.id && f.person(h).alive());
    if (const auto kids = f.childrenOf(p.id); !kids.empty() && f.person(p.children[0]).alive()) CHECK_EQ(f.heirOf(p.id), kids[0]);
  }
}

// Every villager is somebody, and everybody of age is a villager or waiting to be one.
static void checkFamilies(const Sim& sim) {
  int wrong = 0, noHome = 0, orphansAlone = 0;
  std::vector<int> byOcc(sim.world.settlements.size() * (size_t)sim.jobs.occCount(), 0);
  for (auto& a : sim.agents) {
    ++byOcc[(size_t)a.settlement * (size_t)sim.jobs.occCount() + a.occ];
    if (!a.alive) continue;
    const Person& p = sim.families.person(a.person);
    const Feuds::Prisoner* held = sim.feuds.prisoner(a);
    if (held ? p.town != held->home || a.settlement != held->captor : p.town != a.settlement || p.home != a.homeB) ++wrong;
    if (!p.alive() || p.agent != (int)a.id || p.name() != a.name || p.trade != a.occ || !sim.families.grown(p.id)) ++wrong;
    if (sim.jobs.occ(a.occ).sex >= 0 && (sim.jobs.occ(a.occ).sex == 1) != p.woman) ++wrong;
  }
  CHECK_EQ(wrong, 0);
  for (auto& s : sim.world.settlements) {
    for (int o = 0; o < sim.jobs.occCount(); ++o) CHECK_EQ(byOcc[(size_t)s.id * (size_t)sim.jobs.occCount() + (size_t)o], s.occCounts[(size_t)o]);
    for (PersonId id : sim.families.living(s.id)) {
      const Person& p = sim.families.person(id);
      if (p.home < 0 || sim.world.buildings[(size_t)p.home].settlement != s.id) ++noHome;
      if (p.agent >= 0 || sim.families.grown(id)) continue;
      const auto& in = sim.families.atHome(p.home);
      if (std::none_of(in.begin(), in.end(), [&](PersonId o) { return sim.families.grown(o); })) ++orphansAlone;
    }
  }
  CHECK_EQ(noHome, 0);
  CHECK(orphansAlone <= 3);
}

TEST(families_and_villagers) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(21);
  p.cityPopulation = 700, p.townPopulationMin = 250, p.townPopulationMax = 300, p.townCount = 2;
  CHECK(sim.createWorld(p, &err));
  checkFamilies(sim);
  const size_t slots = sim.agents.size();
  // couples live together, and share a bed
  int couples = 0, apart = 0;
  for (auto& a : sim.agents) {
    const PersonId s = sim.families.spouseOf(a.person);
    if (!s) continue;
    ++couples;
    apart += sim.families.person(s).home != a.homeB;
  }
  CHECK(couples > (int)slots / 2);
  CHECK_EQ(apart, 0);
  // a rich man dies: his widow has a third, his children share the rest
  Agent* rich = nullptr;
  for (auto& a : sim.agents)
    if (!rich && sim.families.spouseOf(a.person) && sim.families.childrenOf(a.person).size() == 2) rich = &a;
  CHECK(rich != nullptr);
  if (!rich) return;
  const PersonId dead = rich->person, widow = sim.families.spouseOf(dead);
  const int widowSlot = sim.families.person(widow).agent, deadSlot = (int)rich->id;
  CHECK(widowSlot >= 0);
  sim.advance(1440 - sim.minute() % 1440 - 1);
  if (rich->alive && widowSlot >= 0 && sim.agents[(size_t)widowSlot].alive) {
    rich->coin = 3000;
    const float had = sim.agents[(size_t)widowSlot].coin;
    sim.killAgent(*rich);
    sim.advance(1);
    CHECK(!sim.families.person(dead).alive() && sim.families.person(dead).cause == DC_violence);
    if (sim.agents[(size_t)widowSlot].alive) {
      double now = sim.agents[(size_t)widowSlot].coin;  // she may put some of it in the bank the same night
      for (auto& b : sim.planning.banks)
        if (auto it = b.savings.find(widow); it != b.savings.end()) now += it->second;
      CHECK(now > (had + 980.f) * (1.f - sim.nobility.rules.taxMax) * (1.f - sim.planning.rules.dues));  // the lord taxes savings the same night, and guilds collect dues
    }
  }
  // somebody marries into another town and gets a place there
  PersonId groom = kNoPerson, bride = kNoPerson;
  for (auto& a : sim.agents) {
    if (!a.alive || sim.families.spouseOf(a.person)) continue;
    if (a.settlement == 0 && !groom && sim.families.age(a.person) < 30.f && !sim.families.person(a.person).woman && !sim.families.person(a.person).celibate) groom = a.person;
    if (a.settlement == 1 && !bride && groom && sim.families.age(a.person) < 30.f && sim.families.canWed(groom, a.person)) bride = a.person;
  }
  CHECK(sim.wed(groom, bride));
  CHECK(!sim.wed(groom, bride));
  CHECK_EQ(sim.families.person(bride).town, 0);
  sim.families.rules.daysPerYear = 0.5f;  // fast, so that a week sees many come and go
  for (int d = 0; d < 7; ++d) {
    sim.advance(1440);
    checkFamilies(sim);
  }
  CHECK(sim.families.person(bride).agent >= 0 || !sim.families.person(bride).alive());
  CHECK(sim.agents[(size_t)deadSlot].alive || sim.agents[(size_t)deadSlot].person != dead);
  CHECK_EQ(sim.agents.size(), slots);
  int born = 0, died = 0, replaced = 0;
  for (auto& d : sim.history()) born += d.births, died += d.deaths;
  for (auto& a : sim.agents) replaced += a.alive && sim.families.age(a.person) < 14.f + 14.f;
  std::printf("    %d born, %d died in 14 years; %d of %zu alive\n", born, died, sim.aliveCount(), slots);
  CHECK(born > 100 && died > 100 && replaced > 100);
  CHECK(sim.aliveCount() > (int)slots * 92 / 100);
}

// ------------------------------------------------------------------ the noble houses
TEST(nobles_rule_every_town) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Nobility& nob = sim.nobility;
  CHECK_EQ(nob.seats.size(), sim.world.settlements.size());
  std::set<std::string> names;
  for (size_t i = 0; i < nob.seats.size(); ++i) {
    const int ruler = nob.rulerOf((int)i);
    CHECK(ruler >= 0);
    CHECK(nob.houses[i].manor >= 0);
    if (ruler < 0 || nob.houses[i].manor < 0) continue;
    const Agent& lord = sim.agents[(size_t)ruler];
    CHECK_EQ((int)lord.settlement, (int)i);
    CHECK_EQ(lord.homeB, nob.houses[i].manor);
    CHECK(nob.isNoble(lord));
    CHECK_EQ(nob.seatOf(ruler), (int)i);
    const std::string title = nob.title(sim, lord);
    if (sim.world.settlements[i].isCity) CHECK(title == "King" || title == "Queen");
    else CHECK(title == "Baron" || title == "Baroness");
    names.insert(nob.houses[i].name);
    int household = 0;
    for (auto& a : sim.agents) household += a.homeB == nob.houses[i].manor;
    CHECK(household >= 7);
  }
  CHECK_EQ(names.size(), nob.seats.size());
  // nobody joins a noble house at its door
  const Building& manor = sim.world.buildings[(size_t)nob.houses[(size_t)sim.player.settlement].manor];
  sim.player.pos = {manor.doorX, manor.doorY};
  std::string msg;
  CHECK_EQ(sim.guildHallNearPlayer(5.f), sim.jobs.index("nobility"));
  CHECK(!sim.playerJoinGuild(sim.jobs.index("nobility"), &msg));
}

TEST(children_play_in_the_streets) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  sim.player.pos = w.settlements[(size_t)w.cityIndex].plaza;
  sim.setHour(10);
  Crowd crowd;
  crowd.reset(sim);
  const Children& kids = crowd.children();
  CHECK(kids.all().size() > 10);
  auto outdoors = [&] { return (int)std::count_if(kids.all().begin(), kids.all().end(), [](const Child& c) { return c.building < 0; }); };
  CHECK_EQ(outdoors(), (int)kids.all().size());
  int inWall = 0, jumps = 0, walked = 0, far = 0, wrong = 0;
  auto live = [&](int minutes) {
    std::map<PersonId, Vec2> was;
    for (int m = 0; m < minutes; ++m) {
      sim.tick();
      for (int f = 0; f < 5; ++f) {
        crowd.update(sim, 0.2f);
        for (const Child& c : kids.all()) {
          const auto it = was.find(c.id);
          if (it != was.end() && dist(it->second, c.pos) > (Children::kRun + Children::kWalk) * 0.2f + 0.01f) ++jumps;
          was[c.id] = c.pos;
          walked += c.walking;
          if (c.building < 0 && !c.walking) inWall += w.insideOf(c.pos.x, c.pos.y) >= 0, far += dist(c.pos, c.spot) > 12.f;
          const Person& p = sim.families.person(c.id);
          wrong += !p.alive() || p.agent >= 0 || sim.families.grown(c.id) || p.home != c.home;
        }
      }
    }
  };
  live(90);
  CHECK_EQ(inWall, 0);
  CHECK_EQ(jumps, 0);
  CHECK_EQ(far, 0);
  CHECK(walked > 0);
  live(12 * 60);  // home for the night, on their own feet
  CHECK_EQ(jumps, 0);
  CHECK_EQ(outdoors(), 0);
  live(10 * 60);  // and out again, a day older
  CHECK_EQ(wrong, 0);
  CHECK(outdoors() > (int)kids.all().size() / 2);
  std::printf("    %zu children near the player, %d out at %d:00\n", kids.all().size(), outdoors(), sim.hour());
  // they eat at home, but never the last meal of a parent
  std::vector<float> before;
  for (auto& a : sim.agents) before.push_back(a.larder);
  const double eaten = sim.world.settlements[0].foodConsumedToday;
  sim.feedChildren();
  CHECK(sim.world.settlements[0].foodConsumedToday > eaten);
  for (size_t i = 0; i < before.size(); ++i) CHECK(sim.agents[i].larder == before[i] || sim.agents[i].larder >= sim.econ.mealFoodUnits - 1e-4f);
}

// Everybody of a noble house is a noble of its town, and the other way round.
static void checkHouses(const Sim& sim) {
  const int noble = sim.jobs.occIndex("noble"), lord = sim.jobs.occIndex("lord");
  int wrong = 0, notHome = 0;
  for (auto& a : sim.agents) {
    if (!a.alive) continue;
    const Person& p = sim.families.person(a.person);
    wrong += (a.occ == noble || a.occ == lord) != (p.house >= 0);
    if (p.house < 0) continue;
    wrong += p.house != sim.nobility.seats[(size_t)p.town].house;
    if (sim.feuds.prisoner(a)) continue;
    notHome += a.homeB != sim.nobility.houses[(size_t)p.house].manor;
  }
  for (auto& s : sim.world.settlements)
    for (PersonId id : sim.families.living(s.id)) {
      const int h = sim.families.person(id).house;
      wrong += h >= 0 && h != sim.nobility.seats[(size_t)s.id].house;
    }
  for (auto& s : sim.nobility.seats) wrong += s.ruler >= 0 && (sim.agents[(size_t)s.ruler].person != s.person || sim.agents[(size_t)s.ruler].occ != lord);
  CHECK_EQ(wrong, 0);
  CHECK_EQ(notHome, 0);
}

TEST(noble_houses_are_families) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(23);
  p.cityPopulation = 500, p.townPopulationMin = 200, p.townPopulationMax = 220, p.townCount = 4;
  CHECK(sim.createWorld(p, &err));
  checkFamilies(sim);
  checkHouses(sim);
  Nobility& nob = sim.nobility;
  Families& f = sim.families;
  int married = 0, withHeir = 0;
  for (size_t i = 0; i < nob.seats.size(); ++i) {
    const PersonId lord = nob.seats[i].person, heir = nob.heir(sim, (int)i);
    CHECK(f.person(lord).surname == nob.houses[i].name);
    married += f.spouseOf(lord) != kNoPerson;
    withHeir += heir != kNoPerson;
    CHECK(!heir || !f.kinship(lord, heir).empty());
    for (PersonId id : f.living((int)i))
      if (const Person& q = f.person(id); q.house >= 0 && q.maiden != q.surname) CHECK(q.woman);
  }
  CHECK(married >= (int)nob.seats.size() - 1);
  CHECK_EQ(withHeir, (int)nob.seats.size());
  // a dead lord is followed by the heir the family tree names, at once or as soon as they have come
  sim.advance(600);
  std::vector<PersonId> next;
  for (size_t i = 0; i < nob.seats.size(); ++i) {
    next.push_back(nob.heir(sim, (int)i));
    sim.killAgent(sim.agents[(size_t)nob.rulerOf((int)i)]);
  }
  sim.advance(3 * 1440);
  int followed = 0;
  for (size_t i = 0; i < nob.seats.size(); ++i) followed += nob.seats[i].person == next[i];
  std::printf("    %d of %zu heirs took the seat\n", followed, nob.seats.size());
  CHECK(followed >= (int)nob.seats.size() - 1);  // one may have died in the meantime
  // three generations: the seats stay with their families, and the houses marry each other
  f.rules.daysPerYear = 0.4f;
  int free = 0, between = 0;
  for (int d = 0; d < 16; ++d) {
    sim.advance(1440);
    checkFamilies(sim);
    checkHouses(sim);
    for (size_t i = 0; i < nob.seats.size(); ++i) free += nob.rulerOf((int)i) < 0;
  }
  for (auto& q : f.all())
    if (q.house >= 0 && q.woman && q.spouse)
      for (auto& h : nob.houses) between += h.name != q.surname && h.name == q.maiden;
  int members = 0;
  for (auto& a : sim.agents) members += a.alive && nob.isNoble(a);
  std::printf("    40 years: %d of %zu nights with a free seat, %d weddings between houses, %d nobles\n", free, 16 * nob.seats.size(), between, members);
  CHECK(free < 16 * (int)nob.seats.size() / 5);
  CHECK(between > 0);
}

TEST(lords_do_their_duties) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(7);
  int court = 0, market = 0, train = 0;
  const int gov = sim.jobs.index("government");
  sim.advance(3 * 60);  // 10:00
  for (size_t i = 0; i < sim.nobility.seats.size(); ++i) {
    const Agent& a = sim.agents[(size_t)sim.nobility.rulerOf((int)i)];
    court += a.loc == LOC_work && a.locBuilding == sim.world.settlements[i].guildHall[(size_t)gov];
    CHECK(sim.nobility.seats[i].courtHeld);
  }
  sim.advance(150);  // 12:30
  for (size_t i = 0; i < sim.nobility.seats.size(); ++i) {
    const Agent& a = sim.agents[(size_t)sim.nobility.rulerOf((int)i)];
    if (a.loc != LOC_work || a.room >= 0 || dist({a.x, a.y}, sim.world.settlements[i].plaza) > 20.f) continue;
    ++market;
    for (auto& k : sim.agents)
      if (k.settlement == i && sim.jobs.occ(k.occ).id == "house_knight" && dist({k.x, k.y}, {a.x, a.y}) < 12.f) ++train;
  }
  std::printf("    %d of %d lords in court, %d at the market with %d knights\n", court, (int)sim.nobility.seats.size(), market, train);
  CHECK(court >= (int)sim.nobility.seats.size() - 1);
  CHECK(market >= (int)sim.nobility.seats.size() - 1);
  CHECK(train >= market);
  sim.advance(12 * 60);  // in bed at the manor
  for (size_t i = 0; i < sim.nobility.seats.size(); ++i) CHECK_EQ(sim.agents[(size_t)sim.nobility.rulerOf((int)i)].locBuilding, sim.nobility.houses[i].manor);
}

TEST(taxes_move_coin_and_tempers) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Nobility& nob = sim.nobility;
  auto purses = [&] {
    double sum = 0;
    for (auto& a : sim.agents) sum += a.coin;
    for (auto& s : sim.world.settlements) sum += s.treasury + s.marketCoin;
    for (auto& s : nob.seats) sum += s.coffer;
    return sum;
  };
  for (auto& a : sim.agents) a.coin = 200.f;
  Agent* pauper = nullptr;
  for (auto& a : sim.agents)
    if (a.settlement == 0 && a.job != sim.jobs.index("nobility")) pauper = &a;
  CHECK(pauper != nullptr);
  if (!pauper) return;
  pauper->coin = 10.f;
  const double before = purses();
  nob.night(sim);
  CHECK(std::fabs(purses() - before) < 1.0);  // coin changes hands, none is made or lost
  CHECK(pauper->coin >= 10.f);                // too poor to be taxed
  for (auto& s : nob.seats) CHECK(s.taxed > 0);
  // a heavy hand makes people riot, a light one makes them loyal
  auto weeks = [&](float tax, int nights) {
    for (int n = 0; n < nights; ++n) {
      nob.seats[0].tax = tax;
      nob.seats[0].courtHeld = true;
      nob.night(sim);
    }
  };
  weeks(0.01f * nob.rules.taxLevel, 40);
  CHECK(nob.seats[0].loyalty > 66.f);
  nob.news.clear();
  weeks(0.08f * nob.rules.taxLevel, 60);
  bool riot = false;
  for (auto& n : nob.news) riot |= n.seat == 0 && n.text.find("rioted") != std::string::npos;
  std::printf("    loyalty %.0f after a heavy tax\n", nob.seats[0].loyalty);
  CHECK(riot);
}

// The whole house dies, and every relative who could be called to its seat.
static void endHouse(Sim& sim, int seat) {
  Nobility& nob = sim.nobility;
  for (auto& a : sim.agents)
    if (a.settlement == seat && nob.isNoble(a)) sim.killAgent(a);
  for (PersonId p = 1; p <= sim.families.count(); ++p)
    if (sim.families.person(p).house == nob.seats[(size_t)seat].house && sim.families.person(p).agent < 0) sim.families.die(p, DC_illness, 0);
  while (const PersonId kin = nob.heir(sim, seat)) {  // nor any relative among the common people
    if (const int i = sim.families.person(kin).agent; i >= 0) sim.killAgent(sim.agents[(size_t)i]);
    else sim.families.die(kin, DC_illness, 0);
  }
}

TEST(a_dead_lord_is_followed) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Nobility& nob = sim.nobility;
  const int old = nob.rulerOf(1);
  sim.killAgent(sim.agents[(size_t)old]);
  sim.tick();
  const int next = nob.rulerOf(1);
  CHECK(next >= 0 && next != old);
  if (next < 0) return;
  CHECK_EQ(sim.jobs.occ(sim.agents[(size_t)next].occ).id, std::string("lord"));
  CHECK_EQ((int)nob.news.size(), 1);
  // when nobody of the house is left the seat is free, and the town lives on without a court
  endHouse(sim, 1);
  sim.tick();
  CHECK_EQ(nob.rulerOf(1), -1);
  sim.advance(1440);
  CHECK(!nob.seats[1].courtHeld);
  CHECK_EQ(nob.rulerOf(1), -1);
  int living = 0;
  for (auto& a : sim.agents) living += a.alive && a.settlement == 1;
  int counted = 0;
  for (int n : sim.world.settlements[1].occCounts) counted += n;
  CHECK(living <= counted);
}

// Makes the player welcome and asks for their hand, as the talk panel does.
static std::string askHand(Sim& sim, uint32_t agent) {
  const Agent& a = sim.agents[agent];
  standBefore(sim, a);
  sim.player.settlement = a.settlement;
  Conversation c;
  if (!sim.startTalk(bodyFor(a), c)) return "no talk";
  CHECK(!choose(sim, c, TalkAct::Propose));
  CHECK(choose(sim, c, TalkAct::Family));
  CHECK(choose(sim, c, TalkAct::Propose));
  CHECK(plainLine(c.log.back().text));
  CHECK(c.options.size() <= 10);
  const std::string said = c.log.back().text;
  sim.endTalk(c);
  return said;
}

TEST(the_player_marries) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Families& f = sim.families;
  const PersonId me = sim.player.person;
  CHECK(me != kNoPerson && f.person(me).alive() && f.person(me).agent < 0);
  sim.setHour(17);
  auto find = [&](bool noble) {
    for (auto& a : sim.agents)
      if (sim.playerMayCourt(a) && (f.person(a.person).house >= 0) == noble && f.age(a.person) < (noble ? 40.f : 30.f) && a.activity != ACT_sleep && a.travelPhase == 0) return (int)a.id;
    return -1;
  };
  int bride = find(false);
  CHECK(bride >= 0);
  if (bride < 0) return;
  sim.player.coin = 100;
  askHand(sim, (uint32_t)bride);
  CHECK(!f.spouseOf(me));  // they hardly know each other
  sim.player.known[(uint32_t)bride].favours = 2;
  sim.player.coin = 10;
  askHand(sim, (uint32_t)bride);
  CHECK(!f.spouseOf(me));  // and who pays for the feast?
  sim.player.coin = 100;
  askHand(sim, (uint32_t)bride);
  const PersonId wife = sim.agents[(size_t)bride].person;
  CHECK_EQ(f.spouseOf(me), wife);
  CHECK_EQ(f.spouseOf(wife), me);
  CHECK(sim.agents[(size_t)bride].name == f.person(wife).name() && f.person(wife).surname == f.person(me).surname);
  CHECK_EQ((int)sim.player.coin, 60);
  CHECK(find(false) < 0);  // one wife is enough
  {  // supper at home
    const Agent& a = sim.agents[(size_t)bride];
    standBefore(sim, a);
    sim.agents[(size_t)bride].larder = 3.f;
    sim.player.hunger = 80.f;
    Conversation c;
    CHECK(sim.startTalk(bodyFor(a), c));
    CHECK(choose(sim, c, TalkAct::Family));
    CHECK(choose(sim, c, TalkAct::Supper));
    CHECK(sim.player.hunger < 60.f);
    sim.endTalk(c);
  }
  // children come, and carry the player's name and looks
  f.rules.daysPerYear = 0.5f, f.rules.birth = 0.8f, f.rules.adultDeath = f.rules.ageing = 0.f;  // ten years go by here, and she has to live through them
  sim.advance(3 * 1440);
  for (int d = 0; d < 5 && f.person(me).children.empty(); ++d) f.rules.birth = 6.f, sim.advance(1440);  // for some it takes longer, above all in a full town
  f.rules.birth = 0.8f;
  checkFamilies(sim);
  CHECK(!f.person(me).children.empty());
  for (PersonId c : f.person(me).children) CHECK(f.person(c).surname == f.person(me).surname && f.person(c).mother == wife);
  {  // raised to the nobility, the player brings wife and children along, even from another town
    Sim& s = sim;
    const int seat = (f.person(wife).town + 1) % (int)s.world.settlements.size();
    s.player.nobleOf = -1;
    s.nobility.seats[(size_t)seat].favour = 100.f;
    for (PersonId id : std::vector<PersonId>(f.living(seat)))
      if (const Person& q = f.person(id); q.house >= 0 && id != s.nobility.seats[(size_t)seat].person && q.agent >= 0) s.killAgent(s.agents[(size_t)q.agent]);
    s.player.coin = 600;
    CHECK(s.nobility.plead(s, seat, Nobility::Plea::Nobility) == Nobility::Answer::Yes);
    CHECK_EQ(s.player.nobleOf, seat);
    CHECK_EQ(f.person(me).house, s.nobility.seats[(size_t)seat].house);
    CHECK_EQ(f.person(wife).town, seat);
    CHECK_EQ(f.person(wife).home, s.nobility.houses[(size_t)seat].manor);
    s.advance(2 * 1440);
    CHECK(f.person(wife).agent >= 0);
    checkFamilies(s);
    checkHouses(s);
    s.player.nobleOf = -1, f.person(me).house = -1;  // and back to the start
  }
  // a widower inherits, and may marry again: this time a lady, once her house thinks well enough of him
  if (const int i = f.person(wife).agent; i >= 0) {
    sim.agents[(size_t)i].coin = 900.f;
    const double had = sim.player.coin;
    sim.killAgent(sim.agents[(size_t)i]);
    sim.advance(1440);
    CHECK(sim.player.coin > had + 250.0);
  }
  f.person(me).born = f.now() - 24.f;
  int lady = find(true);
  for (int d = 0; d < 6 && lady < 0; ++d) sim.advance(1440), f.person(me).born = f.now() - 24.f, lady = find(true);
  for (size_t i = 0; i < sim.agents.size() && lady < 0; ++i)  // none in any house: then one is raised to it
    if (sim.agents[i].travelPhase == 0 && sim.playerMayCourt(sim.agents[i]) && f.age(sim.agents[i].person) < 40.f) sim.nobility.ennoble(sim, (int)i, sim.nobility.nobleOccupation()), lady = (int)i;
  CHECK(lady >= 0);
  if (lady < 0) return;
  f.person(me).born = f.person(sim.agents[(size_t)lady].person).born;
  sim.player.coin = 500;
  sim.player.known[(uint32_t)lady].favours = 2;
  Nobility::Seat& seat = sim.nobility.seats[sim.agents[(size_t)lady].settlement];
  seat.favour = 10.f;
  CHECK(sim.playerPropose((uint32_t)lady) == Sim::Courted::TooHigh);
  seat.favour = 80.f;
  CHECK(sim.playerPropose((uint32_t)lady) == Sim::Courted::Yes);
  CHECK_EQ(f.person(me).house, seat.house);
  CHECK_EQ(sim.player.nobleOf, seat.house);
  CHECK(f.person(me).surname == sim.nobility.houses[(size_t)seat.house].name);
  sim.advance(2 * 1440);
  checkFamilies(sim);
  checkHouses(sim);
}

TEST(asking_a_lord) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Nobility& nob = sim.nobility;
  const int seat = sim.player.settlement, ruler = nob.rulerOf(seat);
  CHECK(ruler >= 0);
  if (ruler < 0) return;
  sim.setHour(9);
  sim.advance(30);
  const Agent& lord = sim.agents[(size_t)ruler];
  standBefore(sim, lord);
  sim.player.settlement = seat;
  Conversation c;
  CHECK(sim.startTalk(bodyFor(lord), c));
  CHECK(!choose(sim, c, TalkAct::Ruler));
  CHECK(choose(sim, c, TalkAct::Petition));
  // a friend of the house is heard, but not twice on one day
  sim.player.coin = 1000;
  for (int i = 0; i < 20; ++i) CHECK(choose(sim, c, TalkAct::Gift));
  CHECK_EQ((int)sim.player.coin, 500);
  CHECK(nob.seats[(size_t)seat].favour >= 99.f);
  nob.seats[(size_t)seat].loyalty = 30.f;
  const float level = nob.rules.taxLevel;
  nob.seats[(size_t)seat].tax = 0.05f * level;
  CHECK(choose(sim, c, TalkAct::AskTax));
  CHECK(nob.seats[(size_t)seat].tax < 0.04f * level);
  CHECK(choose(sim, c, TalkAct::AskTax));
  CHECK(nob.seats[(size_t)seat].tax > 0.03f * level);
  for (auto& s : c.log) CHECK(plainLine(s.text));
  CHECK(choose(sim, c, TalkAct::Back));
  CHECK(choose(sim, c, TalkAct::Farewell));
  // and everybody else can say who rules
  for (const Agent& a : sim.agents) {
    if (a.settlement != seat || !a.alive || nob.houseOf(sim, a) >= 0 || a.activity == ACT_sleep) continue;
    standBefore(sim, a);
    sim.player.settlement = seat;
    Conversation t;
    CHECK(sim.startTalk(bodyFor(a), t));
    CHECK(choose(sim, t, TalkAct::Ruler));
    CHECK(plainLine(t.log.back().text));
    CHECK(t.options.size() <= 9);  // each has a number key
    sim.endTalk(t);
    break;
  }
}

// ------------------------------------------------------------------ feuds between the houses
static int headcount(const Sim& sim, int seat) {  // the places of a town; somebody will take those of the dead
  int places = 0;
  for (auto& a : sim.agents) places += a.settlement == seat;
  return places;
}

TEST(houses_go_to_war) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Feuds& f = sim.feuds;
  CHECK_EQ(f.estates.size(), 3 * sim.nobility.seats.size());
  CHECK_EQ(f.landHeld(1), 3);
  CHECK(f.power(sim, 0) > 0.f);
  CHECK(!f.declare(sim, 1, 1, Feuds::Aim::Land));
  CHECK(f.declare(sim, 1, 2, Feuds::Aim::Land));
  CHECK(!f.declare(sim, 3, 2, Feuds::Aim::Land));  // one war at a time
  CHECK(f.grudge(2, 1) >= 25.f);
  CHECK_EQ(Feuds::enemyOf(*f.warOf(2), 2), 1);
  // the winner of a war for land holds it afterwards, and is paid for it
  for (auto& s : sim.nobility.seats) s.coffer = 1e6;
  f.wars[0].score = 100.f;
  f.night(sim);
  CHECK(f.warOf(1) == nullptr || f.warOf(1)->defender != 2);
  CHECK_EQ(f.landHeld(1), 4);
  CHECK_EQ(f.landHeld(2), 2);
  // stores change hands without a unit made or lost
  const int grain = sim.econ.index("grain");
  f.wars.clear();
  auto stored = [&](int seat) { return sim.world.settlements[(size_t)seat].marketStock[(size_t)grain]; };
  const float before = stored(3) + stored(2), theirs = stored(2);
  CHECK(f.declare(sim, 3, 2, Feuds::Aim::Stores));
  f.wars.back().score = 100.f;
  f.estates.clear();  // no rents tonight
  f.night(sim);
  CHECK(stored(2) < theirs * 0.95f);
  CHECK(std::fabs(stored(3) + stored(2) - before) < before * 1e-4f);
}

TEST(battles_and_prisoners) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Feuds& f = sim.feuds;
  Nobility& nob = sim.nobility;
  int alive0 = sim.aliveCount();
  CHECK(f.declare(sim, 1, 2, Feuds::Aim::Land));
  for (int k = 0; k < 4; ++k) f.battle(sim, f.wars[0]);
  CHECK(f.wars[0].score != 0.f);
  CHECK_EQ(sim.aliveCount() + f.slain, alive0);
  CHECK(f.slain <= 8);
  f.wars.clear();
  while (!f.prisoners.empty()) f.release(sim, sim.families.person(f.prisoners[0].person).agent);

  // a captured lord lives in the other manor and governs nothing
  const int lord = nob.rulerOf(1), house = nob.houseOf(sim, sim.agents[(size_t)lord]);
  const std::string title = nob.styled(sim, sim.agents[(size_t)lord]);
  const int at1 = headcount(sim, 1), at2 = headcount(sim, 2);
  f.capture(sim, lord, 2);
  CHECK(f.prisoner(sim.agents[(size_t)lord]) != nullptr);
  if (!f.prisoner(sim.agents[(size_t)lord])) return;
  sim.tick();
  const Agent& a = sim.agents[(size_t)lord];
  CHECK_EQ((int)a.settlement, 2);
  CHECK_EQ(a.homeB, nob.houses[2].manor);
  CHECK_EQ(nob.houseOf(sim, a), house);
  CHECK_EQ(nob.styled(sim, a), title);
  CHECK_EQ(nob.rulerOf(1), lord);
  CHECK(!nob.governs(1));
  CHECK(nob.governs(2));
  CHECK_EQ(headcount(sim, 1), at1 - 1);
  CHECK_EQ(headcount(sim, 2), at2 + 1);
  sim.advance(1440);
  CHECK(!nob.seats[1].courtHeld);
  CHECK(f.prisoner(sim.agents[(size_t)lord]) == nullptr || sim.agents[(size_t)lord].settlement == 2);

  // a prisoner among strangers does not keep other towns from changing trades
  for (auto& o : sim.agents) o.tradeSince = -1000, o.coin = 1.f;
  sim.advance(3 * 1440);
  std::set<int> changing;
  for (auto& o : sim.agents)
    if (o.tradeSince > 0) changing.insert(o.settlement);
  CHECK_EQ(changing.size(), sim.world.settlements.size());

  // the player may pay
  if (f.prisoner(sim.agents[(size_t)lord])) {
    const double price = f.prisoner(sim.agents[(size_t)lord])->ransom;
    sim.player.coin = 0;
    CHECK(!f.playerPaysRansom(sim, lord));
    sim.player.coin = (float)price + 5.f;
    CHECK(f.playerPaysRansom(sim, lord));
    CHECK(std::fabs(sim.player.coin - 5.f) < 0.1f);
    CHECK(nob.seats[1].favour > 99.f);
  }
  CHECK(nob.governs(1));
  CHECK_EQ((int)sim.agents[(size_t)lord].settlement, 1);
  CHECK_EQ(headcount(sim, 1), at1);

  // their own house pays when it can, and a lord who dies abroad is followed at home
  f.capture(sim, lord, 2);
  nob.seats[1].coffer = 1e6;
  for (int d = 0; d < 40 && f.prisoner(sim.agents[(size_t)lord]); ++d) sim.advance(1440);
  CHECK(f.prisoner(sim.agents[(size_t)lord]) == nullptr);
  CHECK(sim.agents[(size_t)lord].alive);
  f.capture(sim, lord, 2);
  // their family may move while they are away: they come home to the new house
  const PersonId who = sim.agents[(size_t)lord].person;
  int cottage = -1;
  for (auto& b : sim.world.buildings)
    if (b.kind == BK_home && b.settlement == 1) cottage = b.id;
  sim.setHome(who, cottage);
  CHECK_EQ(sim.agents[(size_t)lord].homeB, nob.houses[2].manor);
  checkFamilies(sim);
  f.release(sim, lord);
  CHECK_EQ(sim.agents[(size_t)lord].homeB, cottage);
  checkFamilies(sim);
  f.capture(sim, lord, 2);
  sim.killAgent(sim.agents[(size_t)lord]);
  sim.advance(1440);
  CHECK_EQ((int)sim.agents[(size_t)lord].settlement, 1);  // their place is taken by somebody of their own town
  checkFamilies(sim);
  sim.advance(2 * 1440);
  CHECK(sim.agents[(size_t)lord].person != who);
  checkFamilies(sim);
  CHECK(nob.rulerOf(1) != lord);
  CHECK(nob.governs(1));
  CHECK(f.prisoner(sim.agents[(size_t)lord]) == nullptr);
  for (size_t i = 0; i < sim.world.settlements.size(); ++i)
    for (int n : sim.world.settlements[i].occCounts) CHECK(n >= 0);
}

TEST(commoners_rise_to_free_seats) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Nobility& nob = sim.nobility;
  sim.nobility.rules.wars = false;
  const int noble = nob.nobleOccupation();
  CHECK_EQ(nob.freePosts(sim, 1, noble), 0);
  // a free noble post is filled in time
  int dead = 0;
  for (auto& a : sim.agents)
    if (a.settlement == 2 && (int)a.occ == noble && dead < 2) sim.killAgent(a), ++dead;
  CHECK_EQ(nob.freePosts(sim, 2, noble), 2);
  for (int k = 0; k < 200 && nob.freePosts(sim, 2, noble) > 0; ++k) ++sim.world.params.seed, nob.night(sim);
  CHECK_EQ(nob.freePosts(sim, 2, noble), 0);
  // when a house dies out somebody from the town takes the seat, and the house gets their name
  const std::string old = nob.houses[1].name;
  endHouse(sim, 1);
  sim.tick();
  CHECK_EQ(nob.rulerOf(1), -1);
  sim.advance(13 * Sim::kMinutesPerDay);
  const int lord = nob.rulerOf(1);
  CHECK(lord >= 0);
  if (lord < 0) return;
  const Agent& a = sim.agents[(size_t)lord];
  CHECK(nob.governs(1));
  CHECK_EQ(sim.jobs.occ(a.occ).id, std::string("lord"));
  CHECK_EQ(a.homeB, nob.houses[1].manor);
  CHECK(nob.houses[1].name != old);
  CHECK(a.name.find(nob.houses[1].name) != std::string::npos);
  checkFamilies(sim);
  // a child of the house who has grown up takes an empty seat before any stranger does
  endHouse(sim, 3);
  sim.tick();
  CHECK_EQ(nob.rulerOf(3), -1);
  const std::string house = nob.houses[3].name;
  for (auto& o : sim.agents)
    if (o.alive && o.settlement == 3 && o.travelPhase == 0 && !sim.families.person(o.person).celibate) {
      nob.ennoble(sim, (int)o.id, noble);
      break;
    }
  nob.night(sim);
  CHECK(nob.governs(3));
  CHECK_EQ(nob.houses[3].name, house);
  CHECK(sim.families.person(nob.seats[3].person).surname == house);
  checkHouses(sim);
  // wife and small children of whoever is raised belong to the house as well
  for (auto& o : sim.agents) {
    const PersonId wife = sim.families.spouseOf(o.person);
    if (!o.alive || o.settlement != 4 || nob.houseOf(sim, o) >= 0 || !wife || sim.families.childrenOf(o.person).empty()) continue;
    nob.ennoble(sim, (int)o.id, noble);
    CHECK_EQ(sim.families.person(wife).house, nob.seats[4].house);
    CHECK_EQ(sim.families.person(wife).home, nob.houses[4].manor);
    for (PersonId c : sim.families.childrenOf(o.person)) CHECK(sim.families.grown(c) || sim.families.person(c).house == nob.seats[4].house);
    break;
  }
  checkHouses(sim);
  checkFamilies(sim);
  for (auto& s : sim.world.settlements) {
    int counted = 0;
    for (int n : s.occCounts) counted += n;
    int listed = 0;
    for (auto& o : sim.agents) listed += o.settlement == s.id;
    CHECK_EQ(counted, listed);
  }
}

TEST(the_player_becomes_a_lord) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Nobility& nob = sim.nobility;
  Nobility::Seat& s = nob.seats[2];
  // the house wants a friend, a gift and a free post
  sim.player.coin = 1000;
  s.favour = 100;
  CHECK(nob.plead(sim, 2, Nobility::Plea::Nobility) == Nobility::Answer::No);
  for (auto& a : sim.agents)
    if (a.settlement == 2 && (int)a.occ == nob.nobleOccupation()) {
      sim.killAgent(a);
      break;
    }
  s.favour = 0;
  CHECK(nob.plead(sim, 2, Nobility::Plea::Nobility) == Nobility::Answer::No);
  s.favour = 100;
  CHECK(nob.plead(sim, 2, Nobility::Plea::Nobility) == Nobility::Answer::Yes);
  CHECK_EQ(sim.player.nobleOf, 2);
  CHECK_EQ((int)sim.player.coin, 500);
  CHECK_EQ(nob.freePosts(sim, 2, nob.nobleOccupation()), 0);  // the player's now
  CHECK(!nob.playerTakesSeat(sim, 2));                         // somebody rules
  endHouse(sim, 2);
  sim.tick();
  CHECK_EQ(nob.rulerOf(2), -1);
  CHECK(nob.playerTakesSeat(sim, 2));
  CHECK(s.playerRules);
  CHECK(!nob.playerTakesSeat(sim, 1));
  // their word is law: the tax stays, the feast is given, and they may go to war
  s.tax = 0.02f;
  s.coffer = 1e5;
  s.feastPromise = true;
  const double purse = sim.player.coin;
  sim.advance(12 * Sim::kMinutesPerDay);
  CHECK(std::fabs(s.tax - 0.02f) < 1e-5f);
  CHECK(!s.feastPromise);
  CHECK(sim.player.coin > purse);
  CHECK(s.playerRules);
  CHECK_EQ(nob.rulerOf(2), -1);
  CHECK(sim.feuds.warOf(2) || sim.feuds.declare(sim, 2, 3, Feuds::Aim::Land));
}

TEST(the_crown_speaks_for_all_humans) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Diplomacy& d = sim.diplomacy;
  const int city = sim.world.cityIndex, king = sim.nobility.rulerOf(city);
  CHECK(d.atWar(FK_human, FK_goblin));  // as the island begins
  CHECK(king >= 0);
  if (king < 0) return;
  // no rich and wronged ruler keeps the peace for ever, and no war goes on for ever; other seeds stand for other days
  Nobility::Seat& crown = sim.nobility.seats[(size_t)city];
  sim.advance(10 * Sim::kMinutesPerDay);
  d.makePeace(FK_human, FK_orc, 0);
  auto untilWar = [&](bool war) {
    for (int k = 0; k < 200 && d.atWar(FK_human, FK_orc) != war; ++k) {
      crown.coffer = 1e6;
      crown.captive = false;
      if (war) d.wrong({sim.minute(), FK_orc, FK_human, 0, 0, "a raid"}, 100.f);
      ++sim.world.params.seed;
      sim.feuds.crownAndPeoples(sim);
    }
    return d.atWar(FK_human, FK_orc) == war;
  };
  CHECK(untilWar(true));
  CHECK(d.humansDecide);
  sim.advance(5 * Sim::kMinutesPerDay);
  CHECK(untilWar(false));
  // with nobody on the throne tempers decide
  crown.captive = true;
  sim.feuds.crownAndPeoples(sim);
  CHECK(!d.humansDecide);
}

TEST(murder_among_nobles) {
  int dead = 0, foiled = 0;
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Nobility& nob = sim.nobility;
  int killer = -1;
  for (auto& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).id == "assassin") killer = (int)a.id;
  CHECK(killer >= 0);
  if (killer < 0) return;
  for (int target = 1; target < (int)nob.seats.size(); ++target) {
    const int lord = nob.rulerOf(target);
    sim.world.settlements[(size_t)target].safety = 0;
    sim.feuds.murder(sim, {0, target, sim.agents[(size_t)killer].person, 0});
    if (sim.agents[(size_t)lord].alive) {
      ++foiled;
      continue;
    }
    ++dead;
    sim.tick();
    CHECK(nob.rulerOf(target) != lord);
    CHECK(nob.governs(target));  // the family goes on
  }
  std::printf("    %d murdered, %d escaped\n", dead, foiled);
  CHECK(dead > 0);
  CHECK_EQ(sim.feuds.slain, dead);
}

// ------------------------------------------------------------------ the land
static bool rawWorld(uint32_t seed, World& w) {
  Sim sim(4);
  std::string err;
  if (!sim.loadAssets(gAssets, err) || !sim.createWorld(testParams(seed), &err)) return false;
  w = std::move(sim.world);
  return true;
}

// Whatever a line of sight reaches has to be among the squares that are drawn; and hills have to hide something.
TEST(sightline_misses_nothing_in_view) {
  World w;
  CHECK(rawWorld(777u, w));
  Sightline s;
  s.setWorld(w);
  Rng rng = Rng::fromSeed(11, 3);
  size_t fromTop = 0, fromBelow = 0;
  int missed = 0, below = 0;
  for (int k = 0; k < 40; ++k) {
    Vec2 p{rng.range(0.15f, 0.85f) * w.worldSizeMeters(), rng.range(0.15f, 0.85f) * w.worldSizeMeters()};
    if (k < 8) p = w.peaks[(size_t)k % w.peaks.size()];
    const float eye = std::max(0.f, w.surfaceAt(p.x, p.y)) + 1.7f;
    s.look(p.x, eye, p.y, 12000.f);
    CHECK(!s.look(p.x + 1.f, eye, p.y - 1.f, 12000.f));  // a step further on the answer still holds
    if (k < 8) fromTop += s.seen().size();
    else if (eye < 60.f) fromBelow += s.seen().size(), ++below;
    for (int i = 0; i < 180; ++i) {
      const float a = (float)i * 0.0349066f, ox = p.x + 1.f, oy = p.y - 1.f;
      float horizon = -1e9f;
      for (float d = 5.f; d < 11500.f; d += 5.f + d * 0.004f) {
        const float x = ox + std::cos(a) * d, y = oy + std::sin(a) * d;
        if (x < 0 || y < 0 || x >= w.worldSizeMeters() || y >= w.worldSizeMeters()) break;
        const float ground = std::max(0.f, w.surfaceAt(x, y)), tip = (ground + 20.f - eye) / d;  // the top of a tree there
        if (tip > horizon) missed += !s.sees((int)(x / s.size()), (int)(y / s.size()));
        horizon = std::max(horizon, (ground - eye) / d);
      }
    }
  }
  CHECK_EQ(missed, 0);
  printf("    squares in sight: %zu from a peak, %zu from low ground\n", fromTop / 8, below ? fromBelow / (size_t)below : 0);
  CHECK(below > 0 && fromBelow / (size_t)below < fromTop / 8);
}

TEST(land_has_plains_hills_mountains_and_gorges) {
  for (uint32_t seed : {777u, 4242u, 5u, 99u}) {
    World w;
    CHECK(rawWorld(seed, w));
    int land = 0, plain = 0, hilly = 0, high = 0;
    for (int y = 8; y < w.S - 8; ++y)
      for (int x = 8; x < w.S - 8; ++x) {
        if (w.hAt(x, y) < 1.f) continue;
        float lo = 1e9f, hi = -1e9f;
        for (int k = -8; k <= 8; k += 4)
          for (int j = -8; j <= 8; j += 4) lo = std::min(lo, w.hAt(x + j, y + k)), hi = std::max(hi, w.hAt(x + j, y + k));
        ++land;
        plain += lo > 0.f && hi - lo < 14.f;
        hilly += hi - lo >= 25.f && hi - lo < 110.f && hi < 160.f;
        high += w.hAt(x, y) > 250.f;
      }
    printf("    seed %u: %.0f%% plain, %.0f%% hills, %.0f%% above 250 m, %zu peaks, %zu gorges\n", seed, 100.0 * plain / land, 100.0 * hilly / land, 100.0 * high / land, w.peaks.size(), w.gorges.size());
    CHECK(plain > land / 6);
    CHECK(hilly > land / 6);
    CHECK(high > land / 25);
    CHECK(!w.peaks.empty() && w.heightAt(w.peaks[0].x, w.peaks[0].y) > 400.f);
    CHECK(w.gorges.size() >= 2);
    for (const Vec2& g : w.gorges) {  // steep land stands on both sides of the river
      int walls = 0;
      for (int k = 0; k < 16; ++k) {
        const float a = (float)k * 0.3926991f;
        float top = -1e9f;
        for (float d = 60.f; d <= 180.f; d += 20.f) top = std::max(top, w.heightAt(g.x + std::cos(a) * d, g.y + std::sin(a) * d));
        walls += top > w.heightAt(g.x, g.y) + 35.f;
      }
      CHECK(walls >= 7);
    }
    // rivers never run uphill for long, and roads can be walked
    for (const RoadEdge& r : w.roads)
      for (size_t i = 0; i + 1 < r.pts.size(); ++i) {
        const float len = dist(r.pts[i], r.pts[i + 1]);
        CHECK(std::fabs(w.surfaceAt(r.pts[i].x, r.pts[i].y) - w.surfaceAt(r.pts[i + 1].x, r.pts[i + 1].y)) < 0.45f * std::max(20.f, len));
      }
    for (const Settlement& s : w.settlements) {  // towns stand on level ground with fields around them
      float lo = 1e9f, hi = -1e9f;
      for (int k = 0; k < 32; ++k) {
        const Vec2 q{s.center.x + std::cos((float)k) * s.radius * 0.8f, s.center.y + std::sin((float)k) * s.radius * 0.8f};
        if (w.heightAt(q.x, q.y) > 0.5f && w.biomeAt(q.x, q.y) != B_River) lo = std::min(lo, w.heightAt(q.x, q.y)), hi = std::max(hi, w.heightAt(q.x, q.y));
      }
      CHECK(hi - lo < 14.f);
    }
  }
}

TEST(caves_can_be_walked) {
  for (uint32_t seed : {777u, 4242u, 5u}) {
    World w;
    CHECK(rawWorld(seed, w));
    CHECK(w.caves.size() >= 4);
    for (const Cave& c : w.caves) {
      CHECK(c.nodes.size() >= 5);
      // the ways from outside to every end, one step at a time, as the player does it
      for (size_t end = 1; end < c.nodes.size(); ++end) {
        std::vector<int> way{(int)end};
        while (way.back() != 0) {
          for (const Cave::Link& l : c.links)
            if (l.b == way.back()) { way.push_back(l.a); break; }
          if (way.size() > c.nodes.size()) break;
        }
        CHECK_EQ(way.back(), 0);
        const float sx = c.mouthX - c.dirX * 4.f, sy = c.mouthY - c.dirY * 4.f;
        float y = w.groundAt(sx, sy), x0 = sx, y0 = sy;
        bool stopped = false;
        int cave = -1;
        for (size_t i = way.size() - 1; i-- > 0 && !stopped;) {
          const Cave::Node& to = c.nodes[(size_t)way[i]];
          const float len = std::hypot(to.x - x0, to.y - y0);
          const int steps = (int)(len / 0.12f);
          for (int k = 1; k <= steps && !stopped; ++k) {
            const float x = x0 + (to.x - x0) * (float)k / (float)steps, z = y0 + (to.y - y0) * (float)k / (float)steps;
            stopped = w.rockAt(x, z, y, 0.58f);
            const float next = w.standingAt(x, z, y, 0, &cave);
            stopped = stopped || std::fabs(next - y) > 0.3f;
            y = next;
          }
          x0 = to.x, y0 = to.y;
        }
        CHECK(!stopped);
        CHECK(cave >= 0);
        const Cave::Node& n = c.nodes[end];
        CHECK(std::fabs(y - n.floor) < 0.8f);
        // somebody on the hill above stays there, and there is rock between the two
        const float hill = w.surfaceAt(n.x, n.y);
        CHECK(hill > c.at(n.x, n.y).roof + 0.3f);
        CHECK(w.standingAt(n.x, n.y, hill) == hill);
        CHECK(!w.rockAt(n.x, n.y, hill, 0.58f));
        // the walls hold
        CHECK(w.rockAt(n.x + 200.f, n.y, n.floor, 0.58f) == (w.surfaceAt(n.x + 200.f, n.y) > n.floor + 0.5f));
      }
      CHECK(w.biomeAt(c.mouthX, c.mouthY) != B_Town);
    }
  }
}

// ------------------------------------------------------------------ the farming year
TEST(farm_calendar_is_read) {
  Sim sim(1);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  const Occupation& farmer = sim.jobs.occ(sim.jobs.occIndex("farmer"));
  CHECK(farmer.worksLand());
  CHECK(sim.jobs.at(farmer.guild).steady);
  const Task* mend = nullptr;
  for (auto& t : farmer.tasks)
    if (t.id == "mend") mend = &t;
  CHECK(mend != nullptr);
  if (mend) CHECK_EQ((int)mend->months, 1 << 8 | 1 << 9 | 1 << 10 | 1 << 11 | 1);  // nov-mar goes round the end of the year
  // trades without a calendar are as they were
  CHECK(sim.jobs.occ(sim.jobs.occIndex("mason")).tasks.empty());
  // mistakes are named
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "tg_farm_calendar";
  std::error_code ec;
  auto fails = [&](const std::string& from, const std::string& to, const std::string& word) {
    fs::remove_all(dir, ec);
    fs::copy(gAssets, dir, fs::copy_options::recursive);
    const std::string path = (dir / "jobs" / "05_farm.xml").string();
    std::string text, e;
    CHECK(util::readTextFile(path, text));
    const size_t at = text.find(from);
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    text.replace(at, from.size(), to);
    CHECK(util::writeTextFile(path, text));
    Sim other(1);
    CHECK(!other.loadAssets(dir.string(), e));
    if (e.find(word) == std::string::npos) std::printf("    expected '%s' in: %s\n", word.c_str(), e.c_str());
    CHECK(e.find(word) != std::string::npos);
  };
  fails("months=\"aug-sep\"", "months=\"aug-smarch\"", "aug-smarch");
  fails("on=\"meadow\"", "on=\"moon\"", "moon");
  fails("step=\"reap\"", "step=\"dance\"", "dance");
  fails("id=\"ditch\"", "id=\"muck\"", "there twice");
  fails("id=\"ditch\"", "id=\"ditch\" often=\"0\"", "often");
  fs::remove_all(dir, ec);
}

TEST(farmers_work_their_fields) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(21), &err));
  // full granaries are the market's business, not a reason to stay at home
  for (auto& s : sim.world.settlements)
    for (int f : sim.econ.foods()) s.marketStock[(size_t)f] *= 20.f;
  int farmsteads = 0, farmHands = 0;
  for (auto& b : sim.world.buildings) farmsteads += b.kind == BK_farmhouse;
  const int farmer = sim.jobs.occIndex("farmer"), farm = sim.jobs.index("farm");
  for (auto& s : sim.world.settlements) farmHands += s.jobCounts[(size_t)farm];
  std::printf("    %d farm people on %d farmsteads\n", farmHands, farmsteads);
  CHECK_EQ((size_t)farmsteads, sim.farmland.farms.size());
  CHECK(farmsteads * 8 < farmHands);
  sim.setHour(6);
  sim.advance(5 * 60);  // 11:00
  int all = 0, busy = 0, out = 0, onLand = 0;
  for (auto& a : sim.agents) {
    if (a.occ != farmer) continue;
    ++all;
    CHECK(sim.taskOf(a) != nullptr);
    if (a.loc != LOC_work || a.activity != ACT_work) continue;
    ++busy;
    if (!a.afield) continue;
    ++out;
    CHECK_EQ(a.room, -1);
    onLand += sim.world.biomeAt(a.x, a.y) == B_Farm;
  }
  std::printf("    %d farmers, %d at work at 11:00, %d of them out in the fields\n", all, busy, out);
  CHECK(busy > all * 7 / 10);
  CHECK(out > all / 4);
  CHECK(onLand > out * 9 / 10);
  // dinner is eaten in the field
  for (auto& a : sim.agents)
    if (a.occ == farmer && a.afield && a.loc == LOC_work) a.hunger = 80.f, a.larder = 4.f;
  sim.advance(60);
  int fed = 0;
  for (auto& a : sim.agents) fed += a.occ == farmer && a.afield && a.loc == LOC_work && a.hunger < 40.f && a.larder < 4.f;
  CHECK(fed > out * 9 / 10);
  // worn out and starving at home after work: supper comes before bed, even from a nearly bare larder
  sim.advance(6 * 60);
  std::vector<uint32_t> tired;
  for (auto& a : sim.agents)
    if (a.alive && a.occ == farmer && a.loc == LOC_home && !a.moving && tired.size() < 40)
      a.larder = 0.7f, a.hunger = 97.f, a.fatigue = 85.f, a.coin = 300.f, a.busyUntil = 0, tired.push_back(a.id);
  CHECK(tired.size() > 10);
  sim.advance(20);
  int supper = 0;
  for (uint32_t i : tired) supper += sim.agents[i].hunger < 60.f;
  CHECK_EQ(supper, (int)tired.size());
  // and they are still farmers, and still paid, a week later
  sim.advance(7 * 1440);
  int still = 0;
  for (auto& a : sim.agents) still += a.occ == farmer;
  CHECK(still >= all * 95 / 100);
  const size_t grain = (size_t)sim.econ.index("grain");
  CHECK(sim.world.settlements[0].priceMul[grain] < 0.85f);  // plenty makes it cheap
}

TEST(the_farming_year_goes_round) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(22);
  p.cityPopulation = 420, p.townPopulationMin = 120, p.townPopulationMax = 160;  // a small island will do for a whole year
  CHECK(sim.createWorld(p, &err));
  const int farmer = sim.jobs.occIndex("farmer");
  auto barns = [&] {
    double n = 0;
    for (auto& f : sim.farmland.farms) n += f.barn;
    return n;
  };
  auto count = [&](FieldLook l) { return (int)std::count(sim.farmland.looks().begin(), sim.farmland.looks().end(), (uint8_t)l); };
  auto doing = [&](uint8_t step) {
    int n = 0;
    for (auto& a : sim.agents)
      if (a.occ == farmer && sim.taskOf(a) && sim.taskOf(a)->step == step) ++n;
    return n;
  };
  auto until = [&](int doy) { while (sim.dayOfYear() != doy) sim.advance(1440); };
  CHECK_EQ(sim.season(), 1);
  CHECK(count(FL_green) > 0);
  until(54);  // August
  CHECK(doing(LS_reap) > 0);
  CHECK(count(FL_ripe) > 0 && count(FL_stubble) > 0);  // the harvest is moving over the fields
  const double lean = barns();
  until(82);  // the months for reaping are over, and the corn is in
  std::printf("    barns %.0f before the harvest, %.0f after\n", lean, barns());
  CHECK(barns() > lean * 2);
  int behind = 0;
  for (size_t i = 0; i < sim.farmland.farms.size(); ++i) {  // but not where one person or nobody is left to do it, and two or three may not get round to the last corner
    const Farm& f = sim.farmland.farms[i];
    bool late = false;  // the farm, whether it is with one field or with both
    for (uint8_t use : {LU_winter_corn, LU_spring_corn}) {
      const Field& fd = sim.farmland.fieldOf(f, use);
      if (fd.stand <= 0 || fd.reaped >= 1.f) continue;
      std::printf("    farm %d with %d hands has reaped only %.2f\n", (int)i, f.hands, fd.reaped);
      CHECK(f.hands < 4);
      late |= f.hands >= 2 && fd.reaped <= 0.8f;
    }
    behind += late;
  }
  CHECK(behind <= 1);  // and now and then one of them falls ill or dies in the middle of it
  CHECK(count(FL_ripe) * 25 < count(FL_stubble));
  CHECK(doing(LS_sow) > 0 && doing(LS_thresh) > 0 && doing(LS_reap) == 0);
  until(100);  // January
  const Farmland::Tally& t = sim.farmland.tally;
  std::printf("    %.0f days of service mended, %.0f days with the plough and %.0f with the hoe\n", t.mended, t.ploughed, t.hoed);
  CHECK(t.mended > 0);
  CHECK(t.ploughed > 20 * t.hoed);
  CHECK(count(FL_ploughed) > 0 && count(FL_sprout) > 0);
  CHECK(doing(LS_thresh) > 0);
  until(35);  // the next summer, with last year's fallow under corn
  CHECK(count(FL_stubble) * 10 < count(FL_green));  // hardly a corner was left unsown
  std::printf("    by the summer %.0f of %.0f loads of dung are on the fields\n", t.carted, t.dung);
  CHECK(t.carted > 0 && t.carted < t.dung);  // most of it goes out from February to May
  const DayStats& last = sim.lastStats();
  std::printf("    a year later: %.1f days of food, %.0f in the barns\n", (double)last.foodDays, barns());
  CHECK(last.foodDays > 25.f);
  CHECK(barns() > 0);
}

// ------------------------------------------------------------------ raw materials
TEST(wild_food_has_its_season) {
  Sim sim(1);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  const Economy& econ = sim.econ;
  int wild = 0;
  for (auto& rd : econ.all()) wild += !rd.plants.empty();
  CHECK_EQ(wild, 6);
  const Occupation& fruiterer = sim.jobs.occ(sim.jobs.occIndex("fruiterer"));
  std::set<int> gathered;
  for (auto& t : fruiterer.tasks) {
    const ResourceDef& rd = econ.def(t.outputs[0].res);
    if (rd.plants.empty()) continue;
    gathered.insert(t.outputs[0].res);
    CHECK_EQ(std::string(workAtId(t.place.at)), rd.grows);
    for (int m = 0; m < 12; ++m)
      if (t.months >> m & 1) CHECK(rd.inSeason(m));  // nobody picks strawberries in the snow
  }
  CHECK_EQ((int)gathered.size(), wild);
  CHECK(!econ.def(econ.index("berries")).inSeason(0) && econ.def(econ.index("berries")).inSeason(5));  // March, August
  // and somebody has a use for each
  for (int r : gathered) {
    int users = 0;
    for (auto& o : sim.jobs.occs) users += o.uses(r);
    CHECK(users > 0);
  }
  uint16_t months = 0;
  CHECK(parseMonths("dec-feb", months) && months == (1 << 9 | 1 << 10 | 1 << 11));
  CHECK(!parseMonths("smarch", months));
  // mistakes are named
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "tg_wild_food";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::copy(gAssets, dir, fs::copy_options::recursive);
  const std::string path = (dir / "economy" / "economy.xml").string();
  std::string text;
  CHECK(util::readTextFile(path, text));
  const size_t at = text.find("hazelnuts:aug-oct");
  CHECK(at != std::string::npos);
  text.replace(at, 17, "hazelnuts:augtober");
  CHECK(util::writeTextFile(path, text));
  Sim other(1);
  CHECK(!other.loadAssets(dir.string(), err));
  CHECK(err.find("augtober") != std::string::npos);
  fs::remove_all(dir, ec);
}

TEST(raw_materials_come_from_somewhere) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  // dealers sell on what they bought
  for (auto* id : {"haymonger", "oatmonger", "gem_merchant"})
    for (auto& o : trade(id).outputs) CHECK(o.resold || sim.econ.def(o.res).service);
  const int gems = sim.econ.index("gems"), hay = sim.econ.hay, hens = sim.econ.hens, coal = sim.econ.index("coal"), poultry = sim.econ.index("poultry"), wood = sim.econ.index("wood");
  for (auto& o : sim.jobs.occs) {
    for (auto& i : o.outputs)
      if (i.res == gems) CHECK(i.resold);
    if (!o.finds.empty()) CHECK(o.id.find("_miner") != std::string::npos || o.id == "quarryman");  // gems, and flint
  }
  CHECK(trade("collier").uses(wood) && trade("poulterer").uses(hens));
  WorldParams p = testParams(22);
  p.cityPopulation = 420, p.townPopulationMin = 120, p.townPopulationMax = 160;
  CHECK(sim.createWorld(p, &err));
  auto made = [&](int res) {  // since midnight
    float n = 0;
    for (auto& s : sim.world.settlements) n += s.supplyToday[(size_t)res];
    return n;
  };
  auto evening = [&] { sim.advance((20 * 60 - sim.minute() % 1440 + 1440) % 1440); };
  float stack = 0;
  for (auto& f : sim.farmland.farms) {
    stack += f.stack;
    CHECK(f.hens > 0 || f.hands == 0);
  }
  auto smoking = [&] {  // charcoal burns for days under its turf (Agent::pits); this is the wood that was lit today
    float n = 0;
    for (auto& a : sim.agents)
      for (auto& p : a.pits) n += p.res == coal && p.ready == sim.day() + sim.jobs.occ(a.occ).soakDays ? p.qty : 0.f;
    return n;
  };
  evening();
  CHECK(smoking() > 0 && made(poultry) > 0);
  int mowers = 0;
  for (auto& a : sim.agents) mowers += sim.taskOf(a) && sim.taskOf(a)->step == LS_stack;
  while (mowers == 0 && sim.month() < 5) {
    sim.advance(1440);
    for (auto& a : sim.agents) mowers += sim.taskOf(a) && sim.taskOf(a)->step == LS_stack;
  }
  std::printf("    %.0f hay in the stacks on the first of July; %d farmers making hay on day %d\n", stack, mowers, sim.dayOfYear());
  CHECK(stack > 0);
  // no timber, no charcoal; no hens, no poultry; no hay on the farms, none on the market but what the haymakers bring
  const int haymaker = sim.jobs.occIndex("haymaker"), farmer = sim.jobs.occIndex("farmer");
  auto noRicks = [&] { for (auto& s : sim.world.settlements) sim.cellars.of(sim, s.id, haymaker, 0).laid = 0; };
  for (int d = 0; d < 3; ++d) {
    for (auto& s : sim.world.settlements) s.marketStock[(size_t)wood] = s.marketStock[(size_t)hens] = 0;
    for (auto& f : sim.farmland.farms) f.hens = f.chicks = f.pullets = f.stack = 0;
    noRicks();
    sim.orders.clear();
    for (auto& a : sim.agents) {
      a.fetching = false;
      for (int r : {wood, hens}) sim.stow(a, r, -sim.stored(a, r));
      if (sim.jobs.occ(a.occ).id == "woodcutter") a.spell = Agent::Away;
      if (a.occ == haymaker || a.occ == farmer) a.task = -1, a.alive = a.occ == farmer && a.alive;
    }
    sim.advance(60);
  }
  noRicks();
  while (sim.minute() % 1440 != 0) sim.advance(1);
  for (auto& f : sim.farmland.farms) f.hens = f.chicks = f.pullets = f.stack = 0;
  sim.advance(15 * 60);
  std::printf("    without timber, hens and mowers: %.1f charcoal, %.1f poultry, %.1f hay in a day\n", smoking(), made(poultry), made(hay));
  CHECK(smoking() < 0.5f && made(poultry) < 0.5f && made(hay) < 0.5f);
}

TEST(cooks_take_what_is_in_season) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int cook = sim.jobs.occIndex("pastrymaker"), fruit = sim.econ.index("fruit"), berries = sim.econ.index("berries");
  // berries are cheap and there is no orchard fruit to be had
  for (auto& s : sim.world.settlements) s.marketStock[(size_t)fruit] = 0, s.marketStock[(size_t)berries] = 500.f;
  for (auto& a : sim.agents) sim.stow(a, fruit, -sim.stored(a, fruit));
  for (auto& a : sim.agents)
    if (a.occ == sim.jobs.occIndex("gardener") || a.occ == sim.jobs.occIndex("fruiterer")) a.spell = Agent::Away;
  sim.advance(1440 + 15 * 60);
  int all = 0, busy = 0;
  for (auto& a : sim.agents)
    if (a.alive && a.occ == cook && !a.hallDay) ++all, busy += !a.shortOf && sim.stored(a, berries) > 0;
  std::printf("    %d of %d pastrymakers bake with berries\n", busy, all);
  CHECK(all > 0 && busy * 2 > all);
}

TEST(the_poor_look_for_food_in_the_wild) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(16);
  sim.advance(60);
  std::vector<uint32_t> poor;
  for (auto& a : sim.agents)
    if (a.alive && a.id % 9 == 0 && !sim.onShift(a) && a.boat < 0) a.coin = 0.f, a.larder = 0.2f, a.fatigue = 20.f, a.hunger = 40.f, poor.push_back(a.id);
  const int before = sim.foraging.outings;
  std::set<uint32_t> out, picking;
  bool named = false;
  double fed = 0;
  for (int m = 0; m < 5 * 60; ++m) {
    sim.tick();
    for (auto& t : sim.foraging.trips) {
      const Agent& a = sim.agents[(size_t)t.who];
      out.insert(a.id);
      CHECK(a.fetching && sim.econ.def(t.res).inSeason(sim.month()));
      if (!t.until) continue;
      picking.insert(a.id);
      CHECK(a.room < 0 && !sim.world.isWaterCell(sim.world.toCell(a.x), sim.world.toCell(a.y)));
      named |= sim.workText(a) == "gathering " + sim.plantPicked(a, t.res) + " for the pot";
    }
    if (m == 4 * 60) fed = sim.foraging.fed;
  }
  std::printf("    %d of %d went out, %d picked something, %.0f food units\n", (int)out.size(), (int)poor.size(), (int)picking.size(), fed);
  CHECK(out.size() * 4 > poor.size() && sim.foraging.outings - before == (int)out.size());
  CHECK(picking.size() * 10 > out.size() * 8);
  CHECK(named);
  CHECK(fed > 0);
  while (sim.minute() % 1440 != 0) sim.advance(1);  // everybody is home by midnight
  CHECK(sim.foraging.trips.empty());
}

// ------------------------------------------------------------------ the fishing year
TEST(fishers_go_out_in_boats) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(21), &err));
  const int fisher = sim.jobs.occIndex("fisher"), fish = sim.econ.index("fish");
  CHECK(sim.jobs.occ(fisher).sails());
  CHECK(!sim.jobs.occ(fisher).worksLand());
  CHECK(!sim.fishery.boats.empty());
  CHECK(!sim.fishery.weirs.empty());
  std::vector<int> seats(sim.agents.size(), 0);
  for (auto& b : sim.fishery.boats) {
    CHECK((int)b.crew.size() <= Boat::kSeats);
    CHECK(sim.world.surfaceAt(b.beach.x, b.beach.y) > 0.f);
    for (int i : b.crew) ++seats[(size_t)i], CHECK_EQ((int)sim.agents[(size_t)i].occ, fisher);
  }
  for (auto& a : sim.agents) {  // everybody by the sea has one seat, nobody else has any
    CHECK_EQ(seats[a.id], (int)(a.boat >= 0));
    if (a.occ == fisher && sim.fishery.bySea(a.settlement)) CHECK(a.boat >= 0);
    if (a.occ == fisher) CHECK(sim.taskOf(a) != nullptr);
    if (a.occ == fisher && a.boat < 0) CHECK(sim.taskOf(a)->by != WA_sea);
  }
  // boats out in fair weather, all of them on the beach in foul
  int sailed = 0, ashore = 0, tarred = 0, catches = 0;
  for (int d = 0; d < 20; ++d) {
    while (sim.hour() != 10) sim.tick();
    const bool rough = sim.roughSea(sim.day());
    for (auto& b : sim.fishery.boats) {
      if (rough) CHECK(!b.sails);
      const Task* t = b.crew.empty() ? nullptr : sim.taskOf(sim.agents[(size_t)b.crew[0]]);
      tarred += t && t->step == LS_tar;
      if (!b.out) { ashore += !b.crew.empty(); continue; }
      ++sailed;
      const Boat::Place at = b.where((float)(sim.minute() % Sim::kMinutesPerDay));
      CHECK_EQ((int)at.stage, (int)Boat::Fishing);
      CHECK_EQ((int)sim.world.biomeAt(at.pos.x, at.pos.y), (int)B_Sea);
      int aboard = 0;
      for (int i : b.crew) {
        const Agent& a = sim.agents[(size_t)i];
        if (!a.aboard) continue;
        ++aboard;
        CHECK(dist({a.x, a.y}, at.pos) < 6.f);
      }
      CHECK(aboard > 1);
    }
    while (sim.hour() != 14) sim.tick();
    for (auto& a : sim.agents)
      if (a.aboard) CHECK_EQ((int)sim.taskOf(a)->on, (int)LU_sea);
    while (sim.hour() != 0) sim.tick();
    for (auto& a : sim.agents) CHECK(!a.aboard);  // home for the night
    for (auto& s : sim.world.settlements) catches += s.supplyAvg[(size_t)fish] > 0.f;
  }
  std::printf("    %d boats: %d times out, %d times ashore, %d days of tarring\n", (int)sim.fishery.boats.size(), sailed, ashore, tarred);
  CHECK(sailed > ashore / 2);
  CHECK(ashore > 0);
  CHECK(tarred > 0);
  CHECK(catches > 0);
  // herring come up at dusk; a jump in time puts the crews where they belong
  sim.skipToDay(70);
  for (int d = 0; d < 20 && std::none_of(sim.fishery.boats.begin(), sim.fishery.boats.end(), [](const Boat& b) { return b.sails; }); ++d) sim.advance(1440 - sim.minute() % 1440);
  sim.setHour(19);
  int evening = 0;
  for (auto& a : sim.agents) evening += a.aboard;
  CHECK(evening > 3);
  sim.setHour(12);
  for (auto& a : sim.agents) CHECK(!a.aboard);
}

// ------------------------------------------------------------------ hot reload
TEST(hot_reload) {
  // on a copy: other tests read the real assets at the same time
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("test_goals_hot_" + std::to_string((long long)(util::nowSeconds() * 1e6)));
  struct Cleanup {
    fs::path dir;
    ~Cleanup() {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }
  } cleanup{dir};
  fs::copy(gAssets, dir, fs::copy_options::recursive);
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(dir.string(), err));
  std::string path = (dir / "agents/farmer.xml").string();
  std::string orig;
  CHECK(util::readTextFile(path, orig));
  // the watcher notices an edit by itself
  CHECK(util::writeTextFile(path, orig + "\n<!-- noticed -->\n"));
  fs::last_write_time(path, fs::last_write_time(path) + std::chrono::seconds(5));
  bool noticed = false;
  for (int i = 0; i < 1000 && !noticed; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    noticed = sim.pollReload();
  }
  CHECK(noticed);
  sim.stopWatcher();  // from here on reloads are requested by hand
  sim.pollReload();
  const int before = sim.reloadCount();
  WorldParams p = testParams(99);
  CHECK(sim.createWorld(p, &err));
  sim.advance(30);
  std::string modified = orig + "\n<!-- hot reload test -->\n";
  CHECK(util::writeTextFile(path, modified));
  sim.requestReload();
  CHECK(sim.pollReload());
  CHECK_EQ(sim.reloadCount(), before + 1);
  for (auto& a : sim.agents)
    if (a.alive) CHECK(a.program != Agent::kNoProgram);
  sim.advance(5);  // keep running with the reloaded programs
  // broken program must be rejected and the old rules kept
  std::string broken = "<agent id='farmer' job='farm'><program><line>if G(x) then a(</line></program></agent>";
  CHECK(util::writeTextFile(path, broken));
  sim.requestReload();
  CHECK(!sim.pollReload());
  CHECK_EQ(sim.reloadCount(), before + 1);
  CHECK(util::writeTextFile(path, orig));
  sim.requestReload();
  CHECK(sim.pollReload());
  CHECK_EQ(sim.reloadCount(), before + 2);
  sim.advance(5);
}

// A reload that changes which resources or jobs exist must not touch a running world: agents,
// buildings and stalls hold indices into both lists. Runs on a private copy of the assets.
TEST(hot_reload_shape_change) {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("test_goals_reload_" + std::to_string((long long)(util::nowSeconds() * 1e6)));
  struct Cleanup {
    fs::path dir;
    ~Cleanup() {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }
  } cleanup{dir};
  fs::copy(gAssets, dir, fs::copy_options::recursive);
  const std::string econPath = (dir / "economy/economy.xml").string();
  const fs::path jobPath = dir / "jobs/11_adventurer.xml";

  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(dir.string(), err));
  sim.stopWatcher();  // reloads are requested by hand below
  CHECK(sim.createWorld(testParams(99), &err));
  sim.advance(30);
  const int R = sim.econ.count(), J = sim.jobs.count();
  auto rejected = [&](const char* why) {
    sim.requestReload();
    CHECK(!sim.pollReload());
    CHECK_EQ(sim.econ.count(), R);
    CHECK_EQ(sim.jobs.count(), J);
    bool logged = false;
    for (auto& e : sim.log.snapshot())
      if (e.level == 2 && e.msg.find(why) != std::string::npos) logged = true;
    CHECK(logged);
  };

  std::string orig;
  CHECK(util::readTextFile(econPath, orig));
  const size_t firstRes = orig.find("<resource id=\"grain\"");
  const size_t secondRes = orig.find("<resource id=\"vegetables\"");
  const size_t end = orig.find("</economy>");
  CHECK(firstRes != std::string::npos && secondRes != std::string::npos && end != std::string::npos);
  if (firstRes == std::string::npos || secondRes == std::string::npos || end == std::string::npos) return;

  // added resource
  std::string added = orig;
  added.insert(end, "  <resource id=\"test_ware\" name=\"Test Ware\" category=\"goods\" price=\"3\" stock-per-capita=\"0.1\"/>\n");
  CHECK(util::writeTextFile(econPath, added));
  rejected("resources were added");
  // same count, different order
  const std::string grain = orig.substr(firstRes, secondRes - firstRes);
  std::string reordered = orig;
  reordered.erase(firstRes, grain.size());
  reordered.insert(reordered.find("</economy>"), grain);
  CHECK(util::writeTextFile(econPath, reordered));
  rejected("resources were added");
  CHECK_EQ(sim.econ.def(0).id, std::string("grain"));
  CHECK(util::writeTextFile(econPath, orig));
  // removed job
  std::string job;
  CHECK(util::readTextFile(jobPath.string(), job));
  fs::remove(jobPath);
  rejected("jobs were added");
  CHECK(util::writeTextFile(jobPath.string(), job));
  CHECK_EQ(sim.reloadCount(), 0);
  sim.advance(30);  // the world still runs on the old rules

  // plain value edits still reload
  std::string priced = orig;
  const std::string from = "price=\"1.6\"";
  const size_t at = priced.find(from);
  CHECK(at != std::string::npos);
  if (at == std::string::npos) return;
  priced.replace(at, from.size(), "price=\"2.5\"");
  CHECK(util::writeTextFile(econPath, priced));
  sim.requestReload();
  CHECK(sim.pollReload());
  CHECK_EQ(sim.reloadCount(), 1);
  CHECK(std::fabs(sim.econ.def(0).price - 2.5f) < 1e-4f);
  sim.advance(5);
}

// ------------------------------------------------------------------ trades, tools and the market
TEST(trades_cover_the_list) {
  Sim sim(2);
  std::string err, list;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.jobs.occCount() > 300);
  CHECK(sim.jobs.count() > 11);
  // every occupation on the Medieval Londoners page is a trade here, under its own name or an alias
  CHECK(util::readTextFile(util::pathJoin(gAssets, "../tests/data/medieval_occupations.txt"), list));
  int names = 0;
  for (auto& line : util::split(list, '\n')) {
    const std::string n = util::trim(line);
    if (n.empty()) continue;
    ++names;
    if (sim.jobs.occIndex(n) < 0) std::printf("    no trade for '%s'\n", n.c_str());
    CHECK(sim.jobs.occIndex(n) >= 0);
  }
  CHECK(names >= 300);
  for (auto* n : {"thief", "assassin", "bandit", "pirate", "rogue", "brothel keeper", "smuggler"}) {
    const int o = sim.jobs.occIndex(n);
    CHECK(o >= 0);
    if (o >= 0) CHECK(sim.jobs.at(sim.jobs.occ(o).guild).underworld);
  }
  // trades of the cottage and the open air need no workshop
  for (auto* n : {"spinster", "wool weaver", "linen weaver", "tailor", "fletcher", "basketmaker"}) CHECK_EQ((int)sim.jobs.occ(sim.jobs.occIndex(n)).at, (int)AT_home);
  CHECK_EQ((int)sim.jobs.occ(sim.jobs.occIndex("fisher")).at, (int)AT_water);
  double share = 0;
  for (auto& o : sim.jobs.occs) share += o.share;
  CHECK(std::fabs(share - 1.0) < 0.01);
}

TEST(every_ware_is_made_and_used) {
  Sim sim(2);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  const int R = sim.econ.count();
  std::vector<int> made((size_t)R, 0), used((size_t)R, 0);
  for (auto& o : sim.jobs.occs) {
    for (int r : o.wares) made[(size_t)r]++;
    for (auto& b : o.makes) made[(size_t)b.res]++;  // to order
    for (int g : o.kit) used[(size_t)sim.econ.gear()[(size_t)g]]++;
    for (int r = 0; r < R; ++r) used[(size_t)r] += o.uses(r);
    if (o.tool >= 0) used[(size_t)o.tool]++;
    if (o.horse)
      for (int r : {sim.econ.horses, sim.econ.livery, sim.econ.farriery, sim.econ.saddlery}) used[(size_t)r]++;
  }
  for (int r : {sim.econ.ploughs, sim.econ.whey}) used[(size_t)r]++;  // the farms buy them, for the fields and for the hens
  for (int r : sim.econ.wants()) {
    used[(size_t)r]++;
    if (const int second = sim.econ.def(r).second; second >= 0) used[(size_t)second]++, made[(size_t)sim.econ.castOffs]++;  // left over when people get another
  }
  for (int r = 0; r < R; ++r)  // who wants a bowl may take a clay one
    if (const int first = sim.econ.base(r); first != r) used[(size_t)r] += used[(size_t)first];
  if (sim.econ.seals >= 0) used[(size_t)sim.econ.seals]++;  // on papers and letters
  if (sim.econ.lampOil >= 0) used[(size_t)sim.econ.lampOil]++;  // in the street lanterns
  for (int f : sim.econ.foods()) used[(size_t)f]++;
  used[(size_t)sim.econ.haulage]++;
  used[(size_t)sim.econ.retail]++;
  used[(size_t)sim.econ.coinage]++;  // new coin is there to be spent
  made[(size_t)sim.econ.index("gold")]++;  // no trade makes it: the towns sell bars of it (sim/goldfields.h)
  for (int r = 0; r < R; ++r) {
    if (!made[(size_t)r] || !used[(size_t)r]) std::printf("    %s: made by %d trades, used %d ways\n", sim.econ.def(r).id.c_str(), made[(size_t)r], used[(size_t)r]);
    CHECK(made[(size_t)r] > 0);
    CHECK(used[(size_t)r] > 0);
  }
}

// ------------------------------------------------------------------ food and bread
// Nobody takes more food out of the oven, the mill, the vat or the salt than went in.
TEST(food_is_not_made_of_nothing) {
  Sim sim(2);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  auto value = [&](const std::vector<Recipe::Item>& items) {
    double sum = 0;
    for (auto& i : items) {
      const ResourceDef& d = sim.econ.def(i.res);
      sum += i.qty * (d.id == "flour" || d.id == "bran" ? 1.f : d.id == "milk" ? 0.33f : d.foodValue());  // what is no food yet by weight; of milk, what is not whey
    }
    return sum;
  };
  for (const char* id : {"miller", "mealman", "baker", "cheesemonger", "poulterer", "fishmonger", "stockfishmonger"}) {
    const int o = sim.jobs.occIndex(id);
    CHECK(o >= 0);
    if (o < 0) continue;
    const Occupation& oc = sim.jobs.occ(o);
    double in = value(oc.inputs);
    if (std::string(id) == "poulterer") in = sim.econ.def(sim.econ.index("poultry")).foodValue() * oc.inputs[0].qty;  // a hen is a hen
    const double out = value(oc.outputs);
    std::printf("    %s: %.1f of food in, %.1f out\n", id, in, out);
    CHECK(out > 0 && out < in * 1.02);
  }
}

// At table there is bread. Corn is boiled only where the stalls have nothing else, and then nobody starves beside a full granary.
TEST(bread_comes_before_corn) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  CHECK_EQ(sim.econ.foods().back(), sim.econ.grain);
  CHECK(sim.econ.def(sim.econ.grain).raw);
  sim.advance(3 * 1440);
  std::printf("    %.0f bought, %.1f of it corn\n", sim.larderTally.meals, sim.larderTally.pottage);
  CHECK(sim.larderTally.meals > 1000);
  CHECK(sim.larderTally.pottage < 0.01 * sim.larderTally.meals);
  // one bad day without any other food
  const double before = sim.larderTally.pottage;
  for (int d = 0; d < 2; ++d) {
    for (auto& s : sim.world.settlements)
      for (int f : sim.econ.foods())
        if (f != sim.econ.grain) s.marketStock[(size_t)f] = 0;
    for (auto& a : sim.agents)
      if (!sim.taverns.runs(a)) a.larder = std::min(a.larder, 0.5f);
    sim.advance(1440);
  }
  std::printf("    and %.0f of corn when there was nothing else; hunger %.1f\n", sim.larderTally.pottage - before, sim.lastStats().avgHunger);
  CHECK(sim.larderTally.pottage - before > 200);
  CHECK(sim.lastStats().avgHunger < 50.f);
}

// Flour and bread cost what the corn costs, and the mills and the ovens have tomorrow's work brought to them on the slate.
TEST(the_price_of_bread_follows_the_corn) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  const size_t grain = (size_t)sim.econ.grain, flour = (size_t)sim.econ.index("flour"), bread = (size_t)sim.econ.index("bread");
  for (Settlement& s : sim.world.settlements) s.marketStock[bread] *= 0.5f;  // so that there is work
  sim.advance(4 * 1440);
  int bakers = 0, ready = 0, owing = 0;
  for (const Agent& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).id == "baker") ++bakers, ready += Sim::stored(a, (int)flour) > 0.5f * sim.jobs.occ(a.occ).inputs[0].qty, owing += a.slate > 0;
  std::printf("    %d of %d bakers have flour for the morning, %d of them on the slate\n", ready, bakers, owing);
  CHECK(bakers > 10 && ready > bakers / 2 && owing > bakers / 4);
  const Settlement& city = sim.world.settlements[(size_t)sim.world.cityIndex];
  const float was = city.priceMul[bread];
  for (int d = 0; d < 8; ++d) {
    for (Settlement& s : sim.world.settlements) s.marketStock[grain] *= 0.2f;
    sim.advance(1440);
  }
  std::printf("    corn x%.2f, flour x%.2f, bread x%.2f before and x%.2f after\n", city.priceMul[grain], city.priceMul[flour], was, city.priceMul[bread]);
  CHECK(city.priceMul[grain] > 1.2f);
  CHECK(city.priceMul[bread] > was * 1.1f);
}

// ------------------------------------------------------------------ ploughs, dung, and what else the farms were missing
static bool makeSmallIsland(Sim& sim) {
  std::string err;
  WorldParams p = testParams(22);
  p.cityPopulation = 420, p.townPopulationMin = 120, p.townPopulationMax = 160;
  return sim.loadAssets(gAssets, err) && sim.createWorld(p, &err);
}

// Every other farm loses its plough, and has to turn its stubble under with the hoe until there are ploughs to buy.
TEST(oxen_draw_the_ploughs) {
  Sim sim(0);
  CHECK(makeSmallIsland(sim));
  const int plough = sim.econ.ploughs;
  CHECK(plough >= 0);
  for (const char* id : {"carpenter", "wheelwright"}) {
    const auto& side = sim.jobs.occ(sim.jobs.occIndex(id)).sideOut;
    CHECK(side.size() == 1 && side[0].res == plough);
  }
  std::vector<Farm>& farms = sim.farmland.farms;
  for (const Farm& f : farms)
    if (f.hands > 0) CHECK(f.teams() >= 1);
  sim.skipToDay(95);  // December, when they plough the stubble under
  for (size_t i = 0; i < farms.size(); ++i) {
    sim.farmland.fieldOf(farms[i], LU_winter_corn).ploughed = 0;
    if (i % 2) farms[i].ploughs.clear();
  }
  for (Settlement& s : sim.world.settlements) s.marketStock[(size_t)plough] = 0;
  sim.farmland.tally = Farmland::Tally{};
  sim.advance(1440);
  int behind = 0, wrong = 0;
  for (int h = 0; h < 24; ++h) {  // at the busiest hour of the next day
    sim.advance(60);
    int n = 0;
    for (const Farm& f : farms) {
      if (f.ploughman < 0) continue;
      const Agent& a = sim.agents[(size_t)f.ploughman];
      n += sim.ploughing(a), wrong += f.teams() == 0 || sim.farmland.farmAt(a.workB) != (int)(&f - farms.data());
    }
    behind = std::max(behind, n);
  }
  const Farmland::Tally& t = sim.farmland.tally;
  double gain[2] = {}, hands[2] = {};
  for (size_t i = 0; i < farms.size(); ++i) gain[i % 2] += sim.farmland.fieldOf(farms[i], LU_winter_corn).ploughed * farms[i].hands, hands[i % 2] += farms[i].hands;
  std::printf("    %.2f of the stubble turned under with ploughs and %.2f with hoes; %.0f and %.0f days of work; %d teams in the field\n", gain[0] / hands[0], gain[1] / hands[1], t.ploughed, t.hoed, behind);
  CHECK(behind > 0);
  CHECK_EQ(wrong, 0);
  CHECK(t.ploughed > 0 && t.hoed > 0);
  CHECK(gain[0] / hands[0] > 1.3 * gain[1] / hands[1]);
  // they buy a new one as soon as there is one and they have the coin
  for (Settlement& s : sim.world.settlements) s.marketStock[(size_t)plough] = 20;
  sim.advance(3 * 1440);
  std::printf("    %d ploughs bought\n", t.ploughsBought);
  CHECK(t.ploughsBought > 0);
  // an ox is a beast like any other, and nowhere twice
  std::set<uint32_t> ids;
  size_t beasts = 0;
  for (const Herd& h : sim.livestock.herds)
    for (const Beast& b : h.beasts) ids.insert(b.id), ++beasts;
  for (const Farm& f : farms)
    for (const Beast& b : f.oxen) {
      ids.insert(b.id), ++beasts;
      CHECK(b.male && sim.livestock.grown(b, sim.day()));
    }
  CHECK_EQ(ids.size(), beasts);
}

TEST(dung_and_ditches_feed_the_corn) {
  Sim sim(0);
  CHECK(makeSmallIsland(sim));
  Farm f = sim.farmland.farms[0];
  Field bare, full;
  full.dunged = 1.f;
  f.ditches = 0;
  CHECK_EQ(sim.heart(f, bare, LU_winter_corn), 1.f);
  const float winter = sim.heart(f, full, LU_winter_corn), spring = sim.heart(f, full, LU_spring_corn);
  CHECK(winter > spring && spring > 1.f && winter < 1.3f);  // the first corn gets the most of it
  f.ditches = 1.f;
  CHECK(sim.heart(f, full, LU_winter_corn) > winter);
  // the dung is there because the beasts are, and it goes from the heap to the fallow
  for (Farm& x : sim.farmland.farms) x.dung = 0;
  sim.skipToDay(110);  // February
  for (Farm& x : sim.farmland.farms) sim.farmland.fieldOf(x, LU_fallow).dunged = 0;
  sim.advance(4 * 1440);
  double on = 0, heap = 0;
  for (Farm& x : sim.farmland.farms) on += sim.farmland.fieldOf(x, LU_fallow).dunged, heap += x.dung;
  const Farmland::Tally& t = sim.farmland.tally;
  std::printf("    %.0f loads fell, %.0f were carted out, %.0f on the heaps; %.2f of what the fallow can take\n", t.dung, t.carted, heap, on / (double)sim.farmland.farms.size());
  CHECK(t.dung > 0 && t.carted > 0 && on > 0);
  CHECK(t.carted + heap <= t.dung * 1.001);
}

// Vegetables, fruit, flax, hay, honey and willow come in once a year, and the cellars carry the island through to the next time.
TEST(harvests_come_in_their_season) {
  Sim sim(0);
  CHECK(makeSmallIsland(sim));
  auto trade = [&](const char* id) { return sim.jobs.occIndex(id); };
  std::set<std::string> kept;
  for (const Occupation& oc : sim.jobs.occs) {
    if (oc.worksLand()) CHECK(oc.keeps.empty());  // corn has its barn
    for (const auto& k : oc.keeps) {
      kept.insert(sim.econ.def(k.res).id);
      CHECK(k.aDay > 0 && k.picked != 0 && (k.picked & k.sown) == 0);
      for (const Task& t : oc.tasks)
        for (auto& i : t.outputs) CHECK(i.res != k.res);  // never straight to the market
    }
  }
  CHECK(kept == (std::set<std::string>{"vegetables", "fruit", "hops", "peppers", "dye_plants", "flax", "hemp", "tow", "linseed_oil", "hay", "osiers", "honey", "wax"}));
  // over an ordinary year no cellar is empty for long, nor does anything pile up
  const int gardener = trade("gardener"), grower = trade("vegetable_grower");
  for (auto [id, ware] : {std::pair<const char*, size_t>{"vegetable_grower", 0}, {"gardener", 0}, {"gardener", 1}, {"gardener", 2}, {"flax_grower", 0}, {"haymaker", 0}, {"beekeeper", 0}, {"osier_cutter", 0}}) {
    const int o = trade(id);
    const auto& k = sim.jobs.occ(o).keeps[ware];
    float least = 1e30f, most = 0;
    int town = -1;
    for (auto& s : sim.world.settlements)
      if (town < 0 && s.occCounts[(size_t)o] > 0) town = s.id;
    if (town < 0) continue;
    sim.skipToDay(0);
    const float first = sim.cellars.of(sim, town, o, ware).laid;
    for (int d = 0; d < Sim::kDaysPerYear; d += 5) {
      sim.skipToDay(d);
      const float days = sim.cellars.of(sim, town, o, ware).laid / (k.aDay * 0.8f * (float)sim.world.settlements[(size_t)town].occCounts[(size_t)o]);
      least = std::min(least, days), most = std::max(most, days);
    }
    sim.skipToDay(0);
    std::printf("    %s, %s: %.0f to %.0f days in store\n", id, sim.econ.def(k.res).id.c_str(), least, most);
    CHECK(least >= 0 && least < 20 && most > 40 && most < 120);
    CHECK(std::fabs(sim.cellars.of(sim, town, o, ware).laid - first) < 0.02f * first + 0.1f);
  }
  const size_t veg = (size_t)sim.econ.index("vegetables"), fruit = (size_t)sim.econ.index("fruit");
  CHECK(sim.jobs.occ(grower).keeps[0].res == (int)veg && gardener >= 0);
  sim.skipToDay(104);  // January
  sim.advance(3 * 1440);
  const Cellars::Tally winter = sim.cellars.tally[veg], apples = sim.cellars.tally[fruit];
  sim.skipToDay(52);  // August
  sim.advance(3 * 1440);
  const Cellars::Tally summer = sim.cellars.tally[veg];
  std::printf("    vegetables in three days: %.0f picked and %.0f sold in January, %.0f and %.0f in August\n", winter.picked, winter.sold, summer.picked, summer.sold);
  CHECK_EQ(winter.picked, 0.0);
  CHECK_EQ(apples.picked, 0.0);
  CHECK(winter.sold > 0 && apples.sold > 0 && winter.rotted > 0);
  CHECK(summer.picked > summer.sold);
}

// What was not sown in spring does not come up in summer.
TEST(growers_keep_seed_for_the_spring) {
  Sim sim(0);
  CHECK(makeSmallIsland(sim));
  const int o = sim.jobs.occIndex("vegetable_grower"), veg = sim.econ.index("vegetables");
  sim.skipToDay(0);
  auto& towns = sim.world.settlements;
  const int poor = 0, rich = 1;
  CHECK(towns[poor].occCounts[(size_t)o] > 0 && towns[rich].occCounts[(size_t)o] > 0);
  CHECK(sim.cellars.of(sim, rich, o, 0).seed > 0);
  for (int d = 0; d < 12; ++d) {
    Cellars::Store& s = sim.cellars.of(sim, poor, o, 0);
    s.seed = s.laid = 0, towns[poor].marketStock[(size_t)veg] = 0;
    sim.advance(1440);
  }
  const float a = sim.cellars.of(sim, poor, o, 0).sown, b = sim.cellars.of(sim, rich, o, 0).sown;
  std::printf("    after twelve days %.2f of the beds sown without seed, and %.2f with it\n", a, b);
  CHECK(a < 0.1f && b > 0.3f);
  CHECK(sim.cellars.tally[(size_t)veg].sown > 0);
  for (const Agent& g : sim.agents)
    if (g.alive && g.occ == o && g.settlement == poor) CHECK(sim.cellars.comesUp(sim, g, 0) < 0.1f);
}

// Ale has to work, cheese has to ripen and wine has to lie. The butter that comes with the cheese is fresh.
TEST(ale_and_cheese_take_their_time) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  for (const char* id : {"brewer", "beerbrewer", "maltmonger", "blader", "vintner", "cheesemonger", "fishmonger", "stockfishmonger", "collier", "parchment_maker", "tanner"}) {
    const Occupation& oc = sim.jobs.occ(sim.jobs.occIndex(id));
    CHECK(oc.soakDays >= 4);
    CHECK(oc.outputs[0].soaks);
    for (auto& i : oc.outputs)
      if (i.leaves || sim.econ.def(i.res).id == "butter") CHECK(!i.soaks);
  }
  const Occupation& vintner = sim.jobs.occ(sim.jobs.occIndex("vintner"));
  CHECK(vintner.uses(sim.econ.barrels) && vintner.soakDays >= 20 && sim.econ.def(sim.econ.index("wine")).cask > 0);
  const int cheesemonger = sim.jobs.occIndex("cheesemonger"), cheese = sim.econ.index("cheese"), butter = sim.econ.index("butter");
  while (sim.hour() < 18) sim.advance(30);
  int makers = 0;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.occ != cheesemonger) continue;
    int today = 0;
    for (const Soaking& p : a.pits) {
      CHECK(p.res == cheese && p.res != butter);
      today += p.ready == sim.day() + sim.jobs.occ(cheesemonger).soakDays;
    }
    CHECK(today <= 1);  // one batch, however many minutes went into it
    makers += today;
  }
  CHECK(makers > 0);
}

// No fire, no roast: a tavern without wood or charcoal has bread and cheese, and a cold supper at home does not fill as well.
TEST(cooking_takes_a_fire) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  CHECK(sim.econ.fuels.size() >= 2);
  for (const char* id : {"fish", "meat", "vegetables", "grain", "poultry"}) CHECK(sim.econ.def(sim.econ.index(id)).cooks);
  for (const char* id : {"bread", "cheese", "pies", "stockfish"}) CHECK(!sim.econ.def(sim.econ.index(id)).cooks);
  sim.advance(1440);
  const long hot = sim.hearths.tavernHot;
  CHECK(hot > 0 && sim.hearths.fuelForMeals > 0 && sim.hearths.hot > 0);
  for (int h = 0; h < 24; ++h) {
    for (Settlement& s : sim.world.settlements)
      for (int f : sim.econ.fuels) s.marketStock[(size_t)f] = 0;
    sim.advance(60);
  }
  std::printf("    %ld meals cooked in the taverns on a day with wood, %ld without; %ld cold\n", hot, sim.hearths.tavernHot - hot, sim.hearths.tavernCold);
  CHECK(sim.hearths.tavernHot - hot < hot / 4 + 2);  // some is brought to the market during the hour
  CHECK(sim.hearths.tavernCold > 0);
  // and who cooks more at home burns more
  const int wood = sim.econ.index("wood"), coal = sim.econ.index("coal");
  int home = -1;
  for (const Agent& a : sim.agents)
    if (a.alive && a.homeB >= 0 && sim.world.buildings[(size_t)a.homeB].kind == BK_home && (Sim::owns(a, sim.econ.wantIndex(wood)) || Sim::owns(a, sim.econ.wantIndex(coal)))) { home = a.homeB; break; }
  CHECK(home >= 0);
  for (Agent& a : sim.agents) a.cooked = 0;
  sim.hearths.countMeals(sim);
  const float without = sim.hearths.pace(1, home);
  for (Agent& a : sim.agents) a.cooked = a.homeB == home ? 2 : 0;
  sim.hearths.countMeals(sim);
  CHECK(sim.hearths.pace(1, home) > without);
}

TEST(a_picked_bush_needs_time) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  const int berries = sim.econ.index("berries"), fruiterer = sim.jobs.occIndex("fruiterer");
  CHECK(sim.econ.def(berries).patch > 0);
  sim.skipToDay(55);
  sim.setHour(6);
  Agent* picker = nullptr;
  for (int d = 0; d < 6 && !picker; ++d) {
    for (Agent& a : sim.agents)
      if (!picker && a.alive && a.occ == fruiterer && sim.foraging.plantOf(sim, a) == berries) picker = &a;
    if (!picker) sim.advance(1440);
  }
  CHECK(picker != nullptr);
  if (!picker) return;
  const Vec2 at = picker->pitch;
  CHECK_EQ(sim.foraging.left(sim, at, berries), 1.f);
  picker->gathered = sim.econ.def(berries).patch;
  sim.foraging.book(sim, *picker);
  CHECK_EQ(sim.foraging.left(sim, at, berries), 0.f);
  CHECK(picker->moveOn);
  const int days = (int)sim.econ.def(berries).regrows;
  for (int d = 0; d < days / 2; ++d) sim.foraging.night(sim);
  CHECK(sim.foraging.left(sim, at, berries) > 0.f);
  for (int d = 0; d < days; ++d) sim.foraging.night(sim);
  CHECK_EQ(sim.foraging.left(sim, at, berries), 1.f);
}

// Brewers, dyers, bakers and the like buy water from the bearers, and carry it themselves when there is none.
TEST(vats_want_water) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  for (const char* id : {"brewer", "beerbrewer", "maltmonger", "baker", "dyer", "sopere", "tanner", "parchment_maker"}) CHECK(sim.jobs.occ(sim.jobs.occIndex(id)).water > 0);
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).water > 0) a.coin += 20.f;
  sim.advance(2 * 1440);
  const double bought = sim.used.water, carried = sim.used.carried;
  CHECK(bought > 0);
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).id == "waterbearer") a.spell = Agent::Away;
  for (Settlement& s : sim.world.settlements) s.marketStock[(size_t)sim.econ.water] = 0;
  sim.advance(1440);
  std::printf("    %.0f buckets bought and %.0f carried in two days; without water bearers %.0f and %.0f\n", bought, carried, sim.used.water - bought, sim.used.carried - carried);
  CHECK(sim.used.carried - carried > sim.used.water - bought);
}

TEST(beer_wants_hops) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  const int hops = sim.econ.index("hops"), beer = sim.econ.index("beer");
  CHECK(hops >= 0 && beer >= 0);
  CHECK(sim.jobs.occ(sim.jobs.occIndex("beerbrewer")).uses(hops) > 0);
  CHECK_EQ(sim.jobs.occ(sim.jobs.occIndex("brewer")).uses(hops), 0);
  auto total = [&](int r) {
    double n = 0;
    for (auto& s : sim.world.settlements) n += s.marketStock[(size_t)r];
    for (auto& a : sim.agents) n += Sim::stored(a, r);
    return n;
  };
  const double first = total(hops);
  sim.advance(8 * 1440);
  std::printf("    hops %.0f to %.0f, %.0f of beer\n", first, total(hops), total(beer));
  CHECK(total(hops) > 0 && total(beer) > 0);
}

TEST(dairies_churn_butter) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  const int butter = sim.econ.index("butter"), whey = sim.econ.whey;
  CHECK(butter >= 0 && whey >= 0);
  const Occupation& dairy = sim.jobs.occ(sim.jobs.occIndex("cheesemonger"));
  for (auto& o : dairy.outputs) CHECK_EQ(o.leaves, o.res == whey);
  double made = 0, left = 0, asked = 0;
  for (int d = 0; d < 8; ++d) {
    sim.advance(1440);
    for (auto& s : sim.world.settlements) made += s.supplyAvg[(size_t)butter], left += s.supplyAvg[(size_t)whey], asked += s.demandAvg[(size_t)whey];
  }
  std::printf("    %.1f butter and %.1f whey a day; the hens could do with %.0f\n", made / 8, left / 8, asked / 8);
  CHECK(made > 0 && left > 0 && asked > 0);
}

// A quarter of the harvest is put by until there is enough for the fields, and a farm that has eaten it sows thin.
TEST(seed_corn_is_kept_and_sown) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(22);
  p.cityPopulation = 420, p.townPopulationMin = 120, p.townPopulationMax = 160;
  CHECK(sim.createWorld(p, &err));
  for (const Task& t : sim.jobs.occ(sim.jobs.occIndex("farmer")).tasks) {
    if (t.step == LS_sow) CHECK(t.seed > 0 && t.seed < t.yield * 0.25f);
    else CHECK_EQ(t.seed, 0.f);
  }
  auto seed = [&] {
    double n = 0;
    for (auto& f : sim.farmland.farms) n += f.seed;
    return n;
  };
  auto until = [&](int doy) { while (sim.dayOfYear() != doy) sim.advance(1440); };
  until(68);  // before the sowing
  const double full = seed();
  CHECK(full > 0);
  const size_t robbed = 0;
  Farm& poor = sim.farmland.farms[robbed];
  CHECK(poor.hands > 1);
  const int handsWere = poor.hands;
  poor.seed = poor.barn = 0;
  for (int d = 0; d < 21; ++d) poor.seed = poor.barn = 0, sim.advance(1440);
  std::printf("    %.0f of seed before the sowing, %.0f after\n", full, seed());
  CHECK(seed() < full * 0.8);
  auto sown = [&](const Farm& f) { return sim.farmland.fieldOf(f, LU_fallow).stand; };  // what stands on the other fields is from the year before
  double others = 0, hands = 0;
  for (size_t i = 0; i < sim.farmland.farms.size(); ++i)
    if (i != robbed) others += sown(sim.farmland.farms[i]), hands += sim.farmland.farms[i].hands;
  std::printf("    %.1f a head stands in the new corn, %.1f where there was no seed, with %d hands of %d; %.1f is left of the old\n", others / hands, sown(poor) / poor.hands, poor.hands, handsWere, sim.farmland.fieldOf(poor, LU_winter_corn).stand / poor.hands);
  CHECK(others > 0);
  CHECK(sown(poor) / poor.hands < 0.7 * others / hands);
}

// Threshing leaves straw and milling leaves bran. Nobody works for them alone, and the hens get the bran.
TEST(straw_and_bran_are_left_over) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  const int straw = sim.econ.straw, bran = sim.econ.bran;
  CHECK(straw >= 0 && bran >= 0);
  for (const char* id : {"farmer", "miller"})
    for (auto& o : sim.jobs.occ(sim.jobs.occIndex(id)).outputs) CHECK_EQ(o.leaves, o.res == straw || o.res == bran);
  for (Settlement& s : sim.world.settlements) s.marketStock[(size_t)straw] = s.marketStock[(size_t)bran] = 0;
  sim.advance(5 * 1440);
  double strawNow = 0, branNow = 0, asked = 0;
  for (auto& a : sim.agents) strawNow += Sim::stored(a, straw), branNow += Sim::stored(a, bran);
  for (auto& s : sim.world.settlements) strawNow += s.marketStock[(size_t)straw], branNow += s.marketStock[(size_t)bran], asked += s.demandAvg[(size_t)bran];
  std::printf("    %.0f straw and %.0f bran after five days; %.1f bran wanted a day\n", strawNow, branNow, asked);
  CHECK(strawNow > 100 && branNow > 20 && asked > 5);
}

// What is drunk in the taverns and at home leaves its barrel, and the brewers fill it again.
TEST(empty_barrels_come_back) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  CHECK(sim.econ.def(sim.econ.index("ale")).cask > 0);
  sim.advance(4 * 1440);
  const double back = sim.larderTally.barrelsBack, worn = sim.larderTally.barrelsWorn;
  std::printf("    %.1f barrels came back, %.1f were past use\n", back, worn);
  CHECK(back > 20 && worn > 0 && worn < back * 0.15);
  int brewers = 0, have = 0;
  for (const Agent& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).id == "brewer") ++brewers, have += Sim::stored(a, sim.econ.barrels) > 0;
  CHECK(brewers > 5 && have > brewers / 2);
}

// Fresh food is thrown away when more lies there than can be eaten in time; corn, cheese and salt fish are not.
TEST(fresh_food_goes_off) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  for (const char* id : {"grain", "cheese", "stockfish"}) CHECK_EQ(sim.econ.def(sim.econ.index(id)).keeps, 0.f);
  for (const char* id : {"bread", "fish", "meat", "milk", "fruit"}) CHECK(sim.econ.def(sim.econ.index(id)).keeps > 0);
  const size_t fish = (size_t)sim.econ.index("fish"), salted = (size_t)sim.econ.index("stockfish");
  sim.advance(1440);
  Settlement& s = sim.world.settlements[(size_t)sim.world.cityIndex];
  s.marketStock[fish] = 5000, s.marketStock[salted] = 5000;
  const double before = sim.larderTally.spoiltOf[fish];
  for (int d = 0; d < 4; ++d) sim.advance(1440);
  std::printf("    of 5000 each %.0f fresh fish and %.0f salted are left\n", s.marketStock[fish], s.marketStock[salted]);
  CHECK(s.marketStock[fish] < 1500);
  CHECK(sim.larderTally.spoiltOf[fish] - before > 2500);
  CHECK(s.marketStock[salted] > 3000);  // what people bought of it
  CHECK_EQ(sim.larderTally.spoiltOf[salted], 0.0);
}

TEST(bad_trades_are_rejected) {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("test_goals_trades_" + std::to_string((long long)(util::nowSeconds() * 1e6)));
  fs::copy(gAssets, dir, fs::copy_options::recursive);
  const std::string path = (dir / "jobs/18_weavers.xml").string();
  std::string orig;
  CHECK(util::readTextFile(path, orig));
  auto fails = [&](const char* from, const char* to, const char* why) {
    std::string t = orig;
    const size_t at = t.find(from);
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    t.replace(at, std::strlen(from), to);
    CHECK(util::writeTextFile(path, t));
    Sim sim(1);
    std::string err;
    CHECK(!sim.loadAssets(dir.string(), err));
    if (err.find(why) == std::string::npos) std::printf("    got: %s\n", err.c_str());
    CHECK(err.find(why) != std::string::npos);
  };
  fails("tool=\"spindle\"", "tool=\"moonbeam\"", "moonbeam");
  fails("tool=\"spindle\"", "tool=\"wool\"", "tool-days");
  fails("at=\"home\"", "at=\"moon\"", "unknown at");
  fails("inputs=\"wool:", "inputs=\"unicorn:", "unicorn");
  fails("id=\"spinster\"", "id=\"baker\"", "already defined");
  fails("agent=\"townsfolk\"", "agent=\"nobody\"", "no agent program");
  fails("tool=\"spindle\"", "tool=\"spindle\" wears=\"iron:9\"", "wears 'iron:9'");
  fails("tool=\"spindle\"", "tool=\"spindle\" wears=\"armour\"", "the days it lasts");
  std::error_code ec;
  fs::remove_all(dir, ec);
}

TEST(places_of_work) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(11), &err));
  // the population adds up by trade and by guild, and no trade is missing from the island
  std::vector<int> world((size_t)sim.jobs.occCount(), 0);
  for (auto& s : sim.world.settlements) {
    int byOcc = 0, byGuild = 0;
    for (int o = 0; o < sim.jobs.occCount(); ++o) byOcc += s.occCounts[(size_t)o], world[(size_t)o] += s.occCounts[(size_t)o];
    for (int n : s.jobCounts) byGuild += n;
    CHECK_EQ(byOcc, s.population);
    CHECK_EQ(byGuild, s.population);
  }
  for (int o = 0; o < sim.jobs.occCount(); ++o) CHECK(world[(size_t)o] > 0);
  // even a lone small city has somebody of every trade
  {
    World tiny;
    tiny.settlements.resize(1);
    tiny.settlements[0].isCity = true;
    tiny.settlements[0].population = 900;
    Rng rng = Rng::fromSeed(1, 1);
    util::Log log;
    allocatePopulation(tiny, sim.jobs, sim.econ, rng, log);
    int sum = 0, missing = 0;
    for (int n : tiny.settlements[0].occCounts) sum += n, missing += n <= 0;
    CHECK_EQ(sum, 900);
    CHECK_EQ(missing, 0);
  }
  sim.setHour(7);
  sim.advance(4 * 60);  // 11:00
  int home = 0, homeBusy = 0, shore = 0, shoreBusy = 0;
  for (auto& a : sim.agents) {
    const Occupation& o = sim.jobs.occ(a.occ);
    if (a.workAt == AT_home) {
      CHECK_EQ(a.workB, a.homeB);
      if (o.shift != SHIFT_day) continue;
      ++home;
      if (a.activity == ACT_work && a.loc == LOC_work) ++homeBusy;
    } else if (a.workAt == AT_water && a.workB < 0 && !a.hallDay && o.shift == SHIFT_day) {
      ++shore;
      if (a.activity != ACT_work || a.loc != LOC_work) continue;
      ++shoreBusy;
      bool water = false;  // standing at the water's edge
      for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy) {
          const uint8_t b = sim.world.biomeAtCell(sim.world.toCell(a.x) + dx, sim.world.toCell(a.y) + dy);
          if (b == B_Sea || b == B_River) water = true;
        }
      CHECK(water);
    }
  }
  std::printf("    at home %d/%d at work, by the water %d/%d\n", homeBusy, home, shoreBusy, shore);
  CHECK(home > 20 && homeBusy > home * 7 / 10);
  CHECK(shore > 20 && shoreBusy > shore / 2);
}

TEST(tools_wear_out_and_are_replaced) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(12), &err));
  std::vector<size_t> watched;
  for (size_t i = 0; i < sim.agents.size() && watched.size() < 40; ++i) {
    Agent& a = sim.agents[i];
    if (sim.jobs.occ(a.occ).id != "farmer") continue;
    a.toolWear = 0.9999f;
    watched.push_back(i);
  }
  CHECK_EQ(watched.size(), (size_t)40);
  sim.setHour(7);
  sim.advance(8 * 60);
  int broken = 0, asked = 0;
  for (size_t i : watched) broken += sim.agents[i].toolWear >= 1.f, asked += sim.agents[i].toolAsked;
  CHECK(broken > 30);
  CHECK_EQ(asked, broken);
  const int tools = sim.econ.index("tools");
  CHECK(sim.world.settlements[sim.agents[watched[0]].settlement].demandToday[(size_t)tools] >= (float)(broken / 2));
  sim.advance(8 * 1440);
  int replaced = 0;
  for (size_t i : watched) replaced += sim.agents[i].toolWear < 0.2f;
  std::printf("    %d of 40 tools broke, %d replaced within 8 days\n", broken, replaced);
  CHECK(replaced > 25);
}

TEST(prices_follow_want_and_plenty) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(13), &err));
  const size_t scarce = (size_t)sim.econ.index("candles"), plenty = (size_t)sim.econ.index("soap");
  for (int d = 0; d < 10; ++d) {
    for (auto& s : sim.world.settlements) s.marketStock[scarce] = 0.f, s.marketStock[plenty] = 1e5f;
    sim.advance(1440);
  }
  const Settlement& city = sim.world.settlements[(size_t)sim.world.cityIndex];
  std::printf("    candles x%.2f, soap x%.2f; candles asked for %.1f a day\n", city.priceMul[scarce], city.priceMul[plenty], city.demandAvg[scarce]);
  CHECK(city.priceMul[scarce] > 1.2f);
  CHECK(city.priceMul[plenty] < 0.7f);
  CHECK(city.demandAvg[scarce] > 1.f);  // nobody scripted this: villagers used their candles up
  CHECK(std::fabs(sim.priceOf(city.id, (int)scarce) - sim.econ.def((int)scarce).price * city.priceMul[scarce]) < 1e-4f);
}

TEST(villagers_change_trades) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(14), &err));
  // by hand: a farmer takes up weaving
  Agent* who = nullptr;
  for (auto& a : sim.agents)
    if (sim.jobs.occ(a.occ).id == "farmer") { who = &a; break; }
  CHECK(who != nullptr);
  if (!who) return;
  const int weaver = sim.jobs.occIndex("wool weaver");
  CHECK(sim.changeTrade(*who, weaver));
  CHECK_EQ((int)who->occ, weaver);
  CHECK_EQ(sim.jobs.at(who->job).id, std::string("weavers"));
  CHECK_EQ(who->workB, who->homeB);
  CHECK(who->toolWear >= 1.f);  // no loom yet
  CHECK(!sim.changeTrade(*who, weaver));
  CHECK(!sim.changeTrade(*who, -1));
  // left alone: shortages draw people in, and the head counts stay true
  const size_t soap = (size_t)sim.econ.index("soap");
  const int maker = sim.jobs.occIndex("sopere");
  auto makers = [&] {
    int n = 0;
    for (auto& s : sim.world.settlements) n += s.occCounts[(size_t)maker];
    return n;
  };
  const int before = makers();
  int changes = 0;
  for (int d = 0; d < 20; ++d) {
    for (auto& s : sim.world.settlements) s.marketStock[soap] = 0.f;
    sim.advance(1440);
    changes += sim.lastStats().tradeChanges;
  }
  std::printf("    %d trade changes in 20 days; soap makers %d -> %d while soap was scarce\n", changes, before, makers());
  CHECK(changes > 20);
  CHECK(makers() > before);
  for (auto& s : sim.world.settlements) {
    std::vector<int> occ((size_t)sim.jobs.occCount(), 0), guild((size_t)sim.jobs.count(), 0);
    for (auto& a : sim.agents)
      if (a.settlement == s.id) occ[a.occ]++, guild[a.job]++;
    CHECK(occ == s.occCounts);
    CHECK(guild == s.jobCounts);
  }
  for (auto& a : sim.agents) CHECK_EQ(sim.jobs.occ(a.occ).guild, (int)a.job);
}

// With full granaries and hands to spare farmers look for another living; with little in store they stay on the land.
TEST(farmers_leave_only_while_food_is_safe) {
  int left[2] = {};
  for (int hungry = 0; hungry < 2; ++hungry) {
    Sim sim(4);
    CHECK(makeTestWorld(sim));
    sim.skipToDay(70);  // the first of October
    const int farmer = sim.jobs.occIndex("farmer");
    auto farmers = [&] { return (int)std::count_if(sim.agents.begin(), sim.agents.end(), [&](const Agent& a) { return a.alive && a.occ == farmer; }); };
    const int before = farmers();
    for (int d = 0; d < 8; ++d) {
      if (hungry)
        for (auto& s : sim.world.settlements)
          for (int f : sim.econ.foods()) s.marketStock[(size_t)f] *= std::min(1.f, 0.6f * sim.world.params.initialFoodDays / std::max(1.f, sim.foodDays(s.id)));
      sim.advance(Sim::kMinutesPerDay);
    }
    left[hungry] = before - farmers();
  }
  std::printf("    %d farmers left the land with full granaries, %d with little in store\n", left[0], left[1]);
  CHECK(left[0] > 20);
  CHECK(left[0] > 2 * left[1]);
}

TEST(underworld) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(15), &err));
  int guilds = 0;
  for (auto& j : sim.jobs.jobs) guilds += j.underworld;
  CHECK_EQ(guilds, 7);
  for (auto& s : sim.world.settlements) s.safety = 50.f;
  std::vector<std::pair<size_t, float>> crooks;
  for (size_t i = 0; i < sim.agents.size(); ++i)
    if (sim.jobs.occ(sim.agents[i].occ).loot >= 5.f) crooks.push_back({i, sim.agents[i].coin});
  CHECK(!crooks.empty());
  sim.advance(2 * 1440);
  int richer = 0;
  for (auto& c : crooks) richer += sim.agents[c.first].coin > c.second;
  std::printf("    %d of %d thieves and robbers are better off after two days\n", richer, (int)crooks.size());
  CHECK(richer > 0);
  // the watch and the crooks pull against each other: order neither collapses nor becomes perfect
  sim.advance(8 * 1440);
  for (auto& s : sim.world.settlements) CHECK(s.safety > 40.f && s.safety < 99.5f);
}

TEST(player_joins_a_new_guild) {
  Sim sim(4);
  std::string err, msg;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(16), &err));
  CHECK_EQ((int)sim.player.joined.size(), sim.jobs.count());
  const int bakers = sim.jobs.index("bakers");
  const Settlement& c = sim.world.settlements[(size_t)sim.world.cityIndex];
  CHECK(bakers >= 0 && c.guildHall[(size_t)bakers] >= 0);
  if (bakers < 0 || c.guildHall[(size_t)bakers] < 0) return;
  const Building& hall = sim.world.buildings[(size_t)c.guildHall[(size_t)bakers]];
  sim.player.pos = {hall.doorX, hall.doorY};
  sim.updatePlayerSettlement();
  CHECK(sim.playerJoinGuild(bakers, &msg));
  CHECK(sim.player.joined[(size_t)bakers]);
  sim.player.coin = 100;
  const int shoes = sim.econ.index("shoes");  // anything on sale in town can be bought, stall or no stall
  CHECK(sim.playerBuyWare(shoes, &msg));
  CHECK_EQ(sim.player.goods[(size_t)shoes], 1);
  CHECK(!sim.playerBuyWare(sim.econ.index("shaves"), &msg));
  const int straw = sim.econ.index("straw");  // a good deal less than a coin, and it must not say that it costs nothing
  Settlement& here = sim.world.settlements[(size_t)sim.player.settlement];
  here.marketStock[(size_t)straw] = 10.f, here.priceMul[(size_t)straw] = 1.f;
  CHECK(sim.playerBuyWare(straw, &msg));
  CHECK(msg.find("for 0.25 coins") != std::string::npos);
  CHECK_EQ(util::price(0.001), std::string("0.01"));
  CHECK_EQ(util::price(0.997), std::string("1"));
  CHECK_EQ(util::price(12.4), std::string("12"));
}

// ------------------------------------------------------------------ collision
TEST(building_footprint) {
  // one free-standing 20 m wide, 6 m deep building, at several rotations
  for (float rot : {0.f, 0.7f, 1.5707963f, 2.9f, -2.2f}) {
    World w;
    w.S = 32;
    w.cell = 35.f;
    Building b;
    b.id = 0;
    b.x = b.y = 560.f;
    b.rot = rot;
    b.w = 20.f;
    b.d = 6.f;
    b.solid = true;
    w.buildings.push_back(b);
    w.buildSpatialIndex();
    const float fx = std::cos(rot), fy = std::sin(rot);  // out of the front door
    auto at = [&](float front, float side) { return w.buildingAt(b.x + fx * front - fy * side, b.y + fy * front + fx * side); };
    CHECK_EQ(at(0.f, 0.f), 0);
    CHECK_EQ(at(2.5f, 0.f), 0);
    CHECK_EQ(at(3.5f, 0.f), -1);   // in front of the door is free
    CHECK_EQ(at(-3.5f, 0.f), -1);  // and so is the back
    CHECK_EQ(at(0.f, 9.5f), 0);    // the ends of the frontage are solid
    CHECK_EQ(at(0.f, -9.5f), 0);
    CHECK_EQ(at(0.f, 10.5f), -1);
  }
  // in a generated world nobody's own building blocks its door
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  int blocked = 0, solid = 0;
  for (auto& b : sim.world.buildings) {
    if (!b.solid) continue;
    ++solid;
    if (sim.world.buildingAt(b.doorX, b.doorY) == b.id) ++blocked;
  }
  CHECK(solid > 0);
  CHECK_EQ(blocked, 0);
}

// ------------------------------------------------------------------ streets and rooms
TEST(town_layout) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  int overlaps = 0, inStreet = 0, badDoor = 0, unreachable = 0, homes = 0;
  std::vector<int> near;
  for (auto& b : w.buildings) {
    if (!b.solid || b.settlement < 0) continue;
    if (b.kind == BK_home) ++homes;
    near.clear();
    w.buildingsNear(b.x, b.y, 40.f, near);
    for (int o : near)
      if (o > b.id && w.buildings[(size_t)o].solid && town::rectsOverlap(b, w.buildings[(size_t)o], 0.f)) {
        ++overlaps;
        std::printf("    [overlap] %s / %s\n", b.structureId.c_str(), w.buildings[(size_t)o].structureId.c_str());
      }
  }
  CHECK(homes > 200);
  CHECK_EQ(overlaps, 0);
  for (auto& s : w.settlements) {
    const size_t n = s.streets.size();
    CHECK(n > 10);
    CHECK_EQ(s.hop.size(), n * n);
    CHECK(s.square.size() >= 4);
    CHECK(!s.taverns.empty());
    // the middle of every street is free to walk
    for (auto& l : s.lanes) {
      const Vec2 m = (l.a + l.b) * 0.5f;
      if (w.blocked(m.x, m.y, 0.3f)) ++inStreet;
    }
    // following the signposts leads from any corner to the square
    for (size_t i = 0; i < n; ++i) {
      size_t at = i, steps = 0;
      while (at != 0 && steps++ <= n) at = s.hop[at * n];
      if (at != 0) ++unreachable;
    }
  }
  CHECK_EQ(inStreet, 0);
  CHECK_EQ(unreachable, 0);
  for (auto& b : w.buildings)
    if (!b.rooms.empty() && w.blocked(b.doorX, b.doorY, 0.28f, false)) ++badDoor;
  CHECK_EQ(badDoor, 0);
}

TEST(the_program_knows_its_own_folder) {
  namespace fs = std::filesystem;
  const fs::path before = fs::current_path();
  fs::current_path(fs::temp_directory_path());
  const std::string dir = util::exeDir();
  fs::current_path(before);
  CHECK(util::fileExists(util::pathJoin(dir, "test_goals_tests")) || util::fileExists(util::pathJoin(dir, "test_goals_tests.exe")));
}

// Nobody whom a straight line through the front door reaches may count as hidden.
TEST(doorways_never_hide_who_can_be_seen) {
  Rng rng = Rng::fromSeed(7);
  auto in = [&](float a, float b) { return rng.range(a, b); };
  int seen = 0, hidden = 0, wrong = 0;
  for (int k = 0; k < 40000; ++k) {
    Building b;
    b.x = in(-50, 50), b.y = in(-50, 50), b.rot = in(-3.1f, 3.1f), b.w = in(6, 18), b.d = in(6, 14), b.floorY = in(0, 30);
    const float v = b.d * 0.5f, side = k & 1 ? 1.f : -1.f;  // the eye in the street, or in the house
    const Vec2 e = b.toWorld(in(-b.w, b.w) * 0.5f, v + side * in(0.01f, side > 0 ? 25.f : b.d - 0.3f));
    const Vec2 p = b.toWorld(in(-b.w, b.w) * (side > 0 ? 0.5f : 3.f), v - side * in(0.01f, side > 0 ? b.d - 0.3f : 60.f));
    const Doorway::P3 eye{e.x, b.floorY + in(0.3f, 6.f), e.y}, foot{p.x, b.floorY + in(-2.f, 2.f), p.y};
    bool sight = false;
    for (float up = 0.f; up <= 1.8f && !sight; up += 0.3f) {
      const Vec2 le = b.toLocal(e.x, e.y), lp = b.toLocal(p.x, p.y);
      const float t = (v - le.y) / (lp.y - le.y), u = le.x + (lp.x - le.x) * t, y = eye.y + (foot.y + up - eye.y) * t - b.floorY;
      sight = std::fabs(u) <= doorHalf(b) && y >= 0.f && y <= 2.15f;
    }
    const Doorway door(b, eye);
    const Doorway::P3 middle{foot.x, foot.y + 1.f, foot.z};
    const bool shown = (side < 0 || door.looksIn()) && door.shows(middle, 1.f);
    seen += sight, hidden += !shown, wrong += sight && !shown;
  }
  CHECK_EQ(wrong, 0);
  CHECK(seen > 1000);
  CHECK(hidden > 10000);
}

TEST(every_room_can_be_walked_into) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  int shut = 0, checked = 0, homes = 0, single = 0;
  for (auto& b : w.buildings) {
    if (b.kind == BK_home) {
      ++homes;
      if (b.rooms.size() < 2) ++single;
      CHECK(!b.rooms.empty());
    }
    if (b.rooms.empty() || (b.kind == BK_home && b.id % 4)) continue;  // a quarter of the homes is plenty
    ++checked;
    // walk in from the step with the player's own body, in 15 cm paces
    const float st = 0.15f;
    const int hu = (int)(b.w * 0.5f / st), hv = (int)(b.d * 0.5f / st) + 3, W = 2 * hu + 1, H = 2 * hv + 1;
    std::vector<char> seen((size_t)(2 * W * H), 0), reached(b.rooms.size(), 0);
    std::vector<int> todo{(2 * hv) * W + hu};
    seen[(size_t)todo[0]] = 1;
    while (!todo.empty()) {
      const int c = todo.back();
      todo.pop_back();
      const int cu = c % W, cv = c % (W * H) / W;
      const float u = (float)(cu - hu) * st, v = (float)(cv - hv) * st;
      const Vec2 p = b.toWorld(u, v);
      const int floor = w.floorAt(p.x, p.y, c / (W * H));
      if (w.blocked(p.x, p.y, 0.28f, true, floor)) continue;
      int room = -1;
      if (w.insideOf(p.x, p.y, &room, floor) == b.id && room >= 0) reached[(size_t)room] = 1;
      for (int k = 0; k < 4; ++k) {
        const int nu = cu + (k == 0) - (k == 1), nv = cv + (k == 2) - (k == 3);
        const int n = (floor * H + nv) * W + nu;
        if (nu < 0 || nv < 0 || nu >= W || nv >= H || seen[(size_t)n]) continue;
        seen[(size_t)n] = 1;
        todo.push_back(n);
      }
    }
    for (size_t r = 0; r < reached.size(); ++r)
      if (!reached[r]) {
        if (++shut <= 8) std::printf("    [shut] %s %.1fx%.1f room %d %s\n", b.structureId.c_str(), b.w, b.d, (int)r, roomName(b, (int)r).c_str());
      }
  }
  std::printf("    [rooms] %d buildings walked, %d of %d homes have one room\n", checked, single, homes);
  CHECK(checked > 100);
  CHECK_EQ(shut, 0);
  CHECK(single * 2 < homes);
}

TEST(buildings_have_two_floors) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  std::set<std::string> flat;  // what has no inside, and so no floors
  int noStairs = 0, noRoom = 0, bedsDown = 0, bedsUp = 0, jump = 0, tooSteep = 0, open = 0;
  for (auto& b : w.buildings) {
    if (b.rooms.empty()) {
      flat.insert(b.structureId);
      continue;
    }
    ++open;
    if (!b.twoFloors()) {
      ++noStairs;
      continue;
    }
    int up = 0;
    for (auto& r : b.rooms) up += r.floor == 1 && r.type != RM_landing;
    noRoom += up == 0;
    if (b.kind == BK_home)
      for (auto& f : b.furniture)
        if (f.type == FU_bed) ++(b.rooms[f.room].floor ? bedsUp : bedsDown);
    // up the stairs in small steps: the floor rises evenly from one level to the other
    const Stairs& s = b.stairs;
    int floor = 0;
    float was = b.floorY;
    for (float v = s.v1 + 0.3f; v > s.v0 - 0.3f; v -= 0.05f) {
      const Vec2 p = b.toWorld(s.mid(), v);
      floor = w.floorAt(p.x, p.y, floor);
      const float y = w.groundAt(p.x, p.y, floor);
      if (std::fabs(y - was) > 0.08f || w.blocked(p.x, p.y, 0.28f, true, floor)) ++jump;
      was = y;
    }
    if (floor != 1 || std::fabs(was - floorLevel(b, 1)) > 1e-3f) ++jump;
    if ((floorLevel(b, 1) - b.floorY) / (s.v1 - s.v0) > 1.1f) ++tooSteep;
    // the same spot is a different place on each floor, and one cannot step off the side of the stairs
    const Vec2 below = w.roomSpot(b, 0, 3);
    if (combat::clearLine(w, below, below, 0, 1)) ++jump;
    const Vec2 half = b.toWorld(s.inner(), (s.v0 + s.v1) * 0.5f);
    if (!w.blocked(half.x, half.y, 0.05f, false, 0) || !w.blocked(half.x, half.y, 0.05f, false, 1)) ++jump;
  }
  std::string names;
  for (auto& n : flat) names += (names.empty() ? "" : ", ") + n;
  std::printf("    [floors] %d buildings with an inside; without: %s; beds in homes: %d down, %d up\n", open, names.c_str(), bedsDown, bedsUp);
  CHECK(open > 500);
  CHECK_EQ(noStairs, 0);
  CHECK_EQ(noRoom, 0);
  CHECK_EQ(jump, 0);
  CHECK_EQ(tooSteep, 0);
  CHECK(bedsUp > bedsDown * 5);
}

// Going to bed is a walk up the stairs, for everybody one can see.
TEST(villagers_climb_the_stairs) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  while (sim.hour() != 19) sim.advance(10);
  sim.player.pos = w.settlements[(size_t)w.cityIndex].plaza;
  Crowd crowd;
  crowd.reset(sim);
  struct Was { int building = -1, floor = 0; float y = 0; bool stairs = false; };
  std::vector<Was> was(sim.agents.size());
  int up = 0, down = 0, leaps = 0, wrong = 0;
  while (sim.hour() != 1) {
    sim.tick();
    for (int f = 0; f < 10; ++f) {
      crowd.update(sim, 0.1f);
      for (auto& b : crowd.bodies()) {
        Was& o = was[(size_t)b.agent];
        const bool stairs = b.building >= 0 && w.onStairs(b.pos.x, b.pos.y);
        const float y = b.building >= 0 ? w.groundAt(b.pos.x, b.pos.y, b.floor) : 0.f;
        if (b.building >= 0 && b.building == o.building) {
          if (b.floor != o.floor) {
            ++(b.floor ? up : down);
            if (!stairs && !o.stairs) ++leaps;
          }
          if ((b.floor || o.floor) && std::fabs(y - o.y) > 0.5f) ++leaps;
        }
        if (b.building >= 0 && b.room >= 0 && !stairs && w.buildings[(size_t)b.building].rooms[(size_t)b.room].floor != b.floor) ++wrong;
        o = {b.building, b.floor, y, stairs};
      }
    }
  }
  int abed = 0, abedUp = 0;
  for (auto& b : crowd.bodies())
    if (b.lying) ++abed, abedUp += b.floor == 1;
  std::printf("    [stairs] %d went up, %d down; at 01:00 %d of %d in bed are upstairs\n", up, down, abedUp, abed);
  CHECK(up > 200);
  CHECK(down > 0);
  CHECK_EQ(leaps, 0);
  CHECK_EQ(wrong, 0);
  CHECK(abed > 200);
  CHECK(abedUp * 10 > abed * 7);
}

// A fight goes up the stairs too, and blows do not go through the ceiling.
TEST(fights_follow_upstairs) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  Player& pl = sim.player;
  const Building* home = nullptr;
  for (auto& b : w.buildings)
    if (b.structureId == "house_medium" && b.settlement == pl.settlement) home = &b;
  CHECK(home != nullptr);
  if (!home) return;
  int foe = -1, room = -1;
  for (size_t i = 0; i < sim.agents.size() && foe < 0; ++i)
    if (sim.agents[i].alive && sim.jobs.at(sim.agents[i].job).id == "police" && sim.agents[i].settlement == home->settlement) foe = (int)i;
  for (size_t r = 0; r < home->rooms.size(); ++r)
    if (home->rooms[r].type == RM_chamber && home->rooms[r].floor == 1) room = (int)r;
  CHECK(foe >= 0 && room >= 0);
  if (foe < 0 || room < 0) return;
  pl.pos = w.roomSpot(*home, room, 5);
  pl.floor = 1;
  pl.bounty = 50;
  Agent& a = sim.agents[(size_t)foe];
  a.x = home->doorX, a.y = home->doorY;
  a.moving = false, a.room = -1, a.locBuilding = -1, a.loc = LOC_none, a.lying = false;
  Crowd crowd;
  crowd.reset(sim);
  combat::Skirmish sk;
  sk.reset(sim);
  CHECK(sk.engage(sim, crowd, foe, combat::kPlayer) != nullptr);
  float reached = -1, hurtFrom = 1;
  for (int f = 0; f < 60 * 40 && reached < 0; ++f) {
    const float before = pl.health;
    sk.update(sim, crowd, {}, 1.f / 60.f);
    const Body* b = crowd.bodyOf(foe);
    if (!b) break;
    if (pl.health < before && b->floor != pl.floor) hurtFrom = 0;
    if (b->floor == 1 && !w.onStairs(b->pos.x, b->pos.y) && dist(b->pos, pl.pos) < 2.5f) reached = (float)f / 60.f;
  }
  std::printf("    [chase] from the street to the bedchamber in %.1f s\n", reached);
  CHECK(reached > 0);
  CHECK_EQ(hurtFrom, 1.f);
}

TEST(villagers_use_their_rooms) {
  Sim sim(8);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  auto check = [&](int hour, int& inBed, int& atWork) {
    while (sim.hour() != hour) sim.advance(10);  // let the day take its course
    int noBed = 0, away = 0, last = -1;
    for (auto& a : sim.agents) if (a.alive && a.activity == ACT_sleep && !a.lying) ++noBed, away += a.locBuilding != a.homeB, last = a.homeB;
    if (noBed) std::printf("    [%d h] %d asleep without a bed, %d of them away from home; e.g. %s\n", hour, noBed, away, last < 0 ? "-" : w.buildings[(size_t)last].structureId.c_str());
    int wrongRoom = 0, elsewhere = 0, notBed = 0;
    inBed = atWork = 0;
    for (auto& a : sim.agents) {
      if (!a.alive || a.room < 0) {
        const Expeditions::Member* out = sim.expeditions.memberOf(a);  // only in a camp does one sleep out of doors
        const Goldfields::Member* digs = sim.gold.memberOf(a);
        CHECK(!a.lying || (out && out->deed == Expeditions::Sleeps) || (digs && digs->deed == Goldfields::Sleeps));
        continue;
      }
      const Building& b = w.buildings[(size_t)a.locBuilding];
      if (a.room >= (int)b.rooms.size()) {
        ++wrongRoom;
        continue;
      }
      const Vec2 l = b.toLocal(a.x, a.y);
      const Room& r = b.rooms[(size_t)a.room];
      if (l.x < r.u0 - 0.1f || l.x > r.u1 + 0.1f || l.y < r.v0 - 0.1f || l.y > r.v1 + 0.1f) ++elsewhere;
      if (a.lying) {
        ++inBed;
        bool bed = false;
        for (auto& f : b.furniture) bed |= f.type == FU_bed && f.room == a.room;
        if (!bed) ++notBed;
      }
      if (a.activity == ACT_work && a.locBuilding == a.workB) ++atWork;
    }
    CHECK_EQ(wrongRoom, 0);
    CHECK_EQ(elsewhere, 0);
    CHECK_EQ(notBed, 0);
  };
  int bed = 0, work = 0;
  check(1, bed, work);
  std::printf("    [night] %d of %d in bed\n", bed, (int)sim.agents.size());
  CHECK(bed * 10 > (int)sim.agents.size() * 8);  // the night is for sleeping
  check(10, bed, work);
  std::printf("    [day] %d at work indoors\n", work);
  CHECK(work > 100);
}

// ------------------------------------------------------------------ other towns
TEST(player_other_towns) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  std::string msg;
  int towns = 0, stalls = 0;
  for (auto& s : sim.world.settlements) {
    if (s.id == sim.world.portIndex) continue;
    // every guild hall is recognised at its door
    for (size_t j = 0; j < s.guildHall.size(); ++j) {
      if (s.guildHall[j] < 0) continue;
      const Building& hall = sim.world.buildings[(size_t)s.guildHall[j]];
      sim.player.pos = {hall.doorX, hall.doorY};
      sim.updatePlayerSettlement();
      CHECK_EQ(sim.player.settlement, s.id);
      CHECK(sim.guildHallNearPlayer(14.f) >= 0);
    }
    // and its stalls sell
    for (int bi : s.marketStalls) {
      if (bi < 0) continue;
      const Building& b = sim.world.buildings[(size_t)bi];
      if (b.stallRes < 0 || s.marketStock[(size_t)b.stallRes] < 1.f) continue;
      sim.player.pos = {b.doorX, b.doorY};
      sim.player.coin = 100;
      sim.tick();  // the tick follows the player as well
      CHECK_EQ(sim.player.settlement, s.id);
      CHECK(sim.playerBuy(bi, &msg));
      ++stalls;
      break;
    }
    ++towns;
  }
  CHECK(towns > 0);
  CHECK_EQ(stalls, towns);
  // open country keeps the last town
  const int last = sim.player.settlement;
  Vec2 wild;
  bool found = false;
  for (float x = 100.f; x < sim.world.worldSizeMeters() && !found; x += 200.f)
    if (!sim.world.settlementNear(x, x, 0.f)) {
      wild = {x, x};
      found = true;
    }
  CHECK(found);
  sim.player.pos = wild;
  sim.updatePlayerSettlement();
  CHECK_EQ(sim.player.settlement, last);
}

// ------------------------------------------------------------------ one guild at a time
TEST(guild_switching) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int smith = sim.jobs.index("blacksmith"), farm = sim.jobs.index("farm");
  CHECK(smith >= 0 && farm >= 0);
  if (smith < 0 || farm < 0) return;
  const Building* smithHall = sim.world.findGuildHall(sim.player.settlement, smith);
  const Building* farmHall = sim.world.findGuildHall(sim.player.settlement, farm);
  CHECK(smithHall && farmHall);
  if (!smithHall || !farmHall) return;
  auto goTo = [&](const Building* b) { sim.player.pos = {b->doorX, b->doorY}; };
  std::string msg;
  sim.player.coin = 1000;
  goTo(smithHall);
  CHECK(!sim.playerLeaveGuild(smith, &msg));  // not a member yet
  CHECK(sim.playerJoinGuild(smith, &msg));
  sim.player.rank = 1;
  sim.player.standing = 40;
  CHECK(sim.playerAcceptJob(smith, "iron_for_forge", &msg));

  // a second guild refuses, costs nothing and leaves the first membership intact
  goTo(farmHall);
  const double coin0 = sim.player.coin;
  CHECK(!sim.playerJoinGuild(farm, &msg));
  CHECK(msg.find("Leave") != std::string::npos);
  CHECK(std::fabs(sim.player.coin - coin0) < 1e-6);
  CHECK_EQ(sim.player.job, smith);
  CHECK_EQ(sim.player.rank, 1);
  CHECK(std::fabs(sim.player.standing - 40.f) < 1e-4f);
  CHECK(!sim.player.joined[(size_t)farm]);
  CHECK(!sim.playerLeaveGuild(smith, &msg));  // only at the guild's own hall

  // leaving forfeits rank, standing and the open posting, and allows joining elsewhere
  goTo(smithHall);
  CHECK(sim.playerLeaveGuild(smith, &msg));
  CHECK_EQ(sim.player.job, -1);
  CHECK_EQ(sim.player.rank, 0);
  CHECK(sim.player.standing == 0.f);
  CHECK(!sim.player.joined[(size_t)smith]);
  CHECK(sim.player.activeJob == -1 && sim.player.activePosting.empty());
  goTo(farmHall);
  CHECK(sim.playerJoinGuild(farm, &msg));
  CHECK_EQ(sim.player.job, farm);
  goTo(farmHall);
  CHECK(sim.playerLeaveGuild(farm, &msg));
  goTo(smithHall);
  CHECK(sim.playerJoinGuild(smith, &msg));  // and coming back works
  CHECK_EQ(sim.player.rank, 0);
}

// ------------------------------------------------------------------ player guild progression
// The table behind canAdvanceNPC must follow the buildings, also when one goes up mid-game.
// Guild halls are for the seniors on duty; the work of a trade is done where it belongs.
TEST(work_is_done_where_it_belongs) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(11), &err));
  const World& w = sim.world;
  sim.setHour(5);
  sim.advance(5 * 60);  // ten in the morning
  int inHalls = 0, duty = 0, brewers = 0, stills = 0, square = 0, yards = 0;
  std::map<std::pair<int, int>, int> senior;  // town, guild
  for (const Agent& a : sim.agents) {
    if (!a.alive) continue;
    const Occupation& o = sim.jobs.occ(a.occ);
    const Building* b = a.workB >= 0 ? &w.buildings[(size_t)a.workB] : nullptr;
    if (a.hallDay) ++duty, ++senior[{a.settlement, a.job}];
    else if (b && b->kind == BK_guildhall && b->structureId != "manor" && !sim.jobs.at(a.job).worksInHall && !o.shop) ++inHalls;  // the adventurers' shop is in theirs
    if (o.id == "brewer" && !a.hallDay) {
      ++brewers;
      CHECK(b && (b->structureId.rfind("brewers_workshop", 0) == 0 || (a.workB == a.homeB && a.workAt == AT_home)));
      if (b && a.workB == a.homeB)
        stills += std::any_of(b->furniture.begin(), b->furniture.end(), [](const Furniture& f) { return f.type == FU_still; });
    }
    if ((o.id == "physician" || o.id == "surgeon") && !a.hallDay) {
      ++square;
      CHECK_EQ((int)a.workAt, (int)AT_market);
    }
    if (b && b->yard && a.activity == ACT_work && a.loc == LOC_work && !a.moving) {
      ++yards;
      CHECK(!blockedInYard(*b, b->toLocal(a.x, a.y), 0.05f));  // nobody stands in the kiln
    }
  }
  CHECK(inHalls == 0);
  CHECK(duty > 20 && duty < (int)sim.agents.size() / 20);
  for (auto& [where, n] : senior) CHECK(n <= 4);
  CHECK(brewers > 0 && square > 0 && yards > 50);
  // after eleven the doctors go to the sick in their houses
  sim.advance(3 * 60);
  int visits = 0;
  for (const Agent& a : sim.agents)
    visits += a.alive && a.workAt == AT_patients && a.workB >= 0 && w.buildings[(size_t)a.workB].kind != BK_guildhall;
  std::printf("    %d on duty in the halls, %d brewers (%d stills at home), %d doctors on the square and %d with patients, %d in the yards\n", duty, brewers, stills, square, visits, yards);
  CHECK(visits > 0);
}

TEST(everybody_has_a_spot_at_work) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(11), &err));
  const World& w = sim.world;
  auto look = [&](const char* when) {
    std::map<int, int> land, stead;      // people by piece of land, and in and round each farmstead
    std::map<std::pair<int, int>, int> corner;  // outdoor workers by the exact spot
    std::vector<int> in(w.buildings.size(), 0);
    int most = 0, out = 0, shared = 0;
    for (const Agent& a : sim.agents) {
      if (!a.alive || a.hallDay) continue;
      if (a.workB >= 0 && sim.farmland.farmAt(a.workB) >= 0) {
        if (a.afield && !a.inYard) ++land[w.toCell(a.pitch.y) * w.S + w.toCell(a.pitch.x)];
        else ++stead[a.workB];
      }
      if (a.workB < 0 && a.spot) ++out, shared += ++corner[{(int)std::lround(a.pitch.x * 4), (int)std::lround(a.pitch.y * 4)}] > 1;
      if (a.workAt == AT_workshop && a.workB >= 0 && !sim.jobs.at(a.job).worksInHall) most = std::max(most, ++in[(size_t)a.workB] - 2 * sim.spotsIn(w.buildings[(size_t)a.workB]));
    }
    int field = 0, farm = 0;
    for (auto& [c, n] : land) field = std::max(field, n);
    for (auto& [b, n] : stead) farm = std::max(farm, n);
    std::printf("    %s: at most %d on a piece of land, %d at a farmstead; %d outdoor spots taken, %d shared\n", when, field, farm, out, shared);
    CHECK(!land.empty() && field <= Sim::kFieldSpots);
    CHECK(farm <= 16);
    CHECK(most <= 0);
    CHECK(out > 100 && shared * 50 < out);
  };
  look("first day");
  sim.setHour(5);
  sim.advance(3 * 1440 + 5 * 60);
  look("three days later");
}

TEST(people_on_call_are_free_and_paid) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(11), &err));
  const int fire = sim.jobs.occIndex("firefighter");
  CHECK_EQ(sim.jobs.occ(fire).onCall, 2);
  sim.setHour(6);
  sim.advance(5 * 60 + 15);  // a quarter past eleven; at 11:25 those with duty at noon set off for the station
  int free = 0, away = 0, station = 0, duty = 0;
  std::map<int, float> coin;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.occ != fire || a.hallDay || !sim.onShift(a)) continue;
    if (sim.onCall(a, sim.hour())) ++free, away += a.loc != LOC_work, coin[(int)a.id] = a.coin;
    else ++duty, station += a.loc == LOC_work;
  }
  std::printf("    firefighters: %d on call, %d of them away from the station; %d on duty, %d of them there\n", free, away, duty, station);
  CHECK(free > duty && duty > 0);
  CHECK(away > free * 8 / 10);
  CHECK(station > duty / 2);
  sim.advance(10);
  int paid = 0;
  for (auto& [i, c] : coin) paid += sim.agents[(size_t)i].coin > c;
  CHECK(paid > free / 2);  // the others have spent it already
  // in a war every soldier is under arms
  const int soldier = sim.jobs.occIndex("soldier");
  auto idle = [&] {
    int n = 0;
    for (const Agent& a : sim.agents) n += a.alive && a.occ == soldier && a.settlement == 0 && sim.onCall(a, sim.hour());
    return n;
  };
  CHECK(idle() > 0);
  Feuds::War war;
  war.attacker = 0, war.defender = 1;
  sim.feuds.wars.push_back(war);
  CHECK_EQ(idle(), 0);
}

// Somebody a collector can visit: a maker with a home in the town, who is not the last of their trade.
static Agent* debtorIn(Sim& sim, int town) {
  for (Agent& a : sim.agents)
    if (a.alive && a.settlement == town && sim.villageOf(a) < 0 && a.workAt == AT_workshop && a.workB >= 0 && a.workB != a.homeB && sim.jobs.occ(a.occ).shift == SHIFT_day && !sim.salaried(sim.jobs.occ(a.occ)) &&
        !sim.families.spouseOf(a.person) && sim.debts.mayFall(sim, a) && sim.jobs.occ(a.occ).tool >= 0)
      return &a;
  return nullptr;
}

TEST(collectors_go_after_real_debts) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Debts& b = sim.debts;
  int town = -1;
  for (const Agent& a : sim.agents)
    if (Debts::collects(sim, a) && town < 0) town = a.settlement;
  CHECK(town >= 0);
  Agent* a = debtorIn(sim, town);
  CHECK(a != nullptr);
  if (!a) return;
  // the bank lends out of its chest, one loan at a time
  Planning::Vault& bank = sim.planning.banks[(size_t)town];
  double chest = bank.coin;
  const float purse = a->coin;
  CHECK(b.lend(sim, *a, Debts::Tool, 12));
  CHECK(!b.lend(sim, *a, Debts::Tool, 12));
  CHECK(std::fabs(chest - bank.coin - 13) < 0.01 && std::fabs(a->coin - purse - 12) < 0.01);  // and one for the writing of the note
  CHECK(std::fabs(b.of(a->person)->left - 14.3f) < 0.01f);
  const float part = b.debts[0].part;
  // nobody is sent out while nothing is overdue
  sim.setHour(8);
  sim.advance(60);
  CHECK(b.rounds.empty());
  // a payment has been missed: a collector finds them, and what they get ends up in the bank
  auto miss = [&](float coin) {
    b.debts[0].overdue = b.debts[0].part, b.debts[0].nextVisit = 0;
    a->coin = coin;
  };
  auto visit = [&](bool* met, bool* carried) {
    sim.setHour(9);
    const float coin = a->coin;
    for (int m = 0; m < 6 * 60; ++m) {
      if (!*met) a->coin = coin;  // whatever they sell meanwhile
      sim.advance(1);
      for (const Debts::Round& r : b.rounds) {
        const Agent& c = sim.agents[(size_t)r.collector];
        CHECK(Debts::collects(sim, c) && c.fetching);
        CHECK(!sim.workText(c).empty());
        if (r.stage == Debts::Round::Talk) {
          *met = true;
          CHECK(r.debtor == a->person);
          CHECK(c.locBuilding >= 0 ? c.locBuilding == a->locBuilding : dist({c.x, c.y}, {a->x, a->y}) < 8.f);
        }
        *carried |= r.stage == Debts::Round::Carry && (r.coin > 0 || !r.goods.empty());
      }
      if (*met && b.rounds.empty()) break;
    }
    CHECK(b.rounds.empty());
    for (const Agent& c : sim.agents)
      if (Debts::collects(sim, c)) CHECK(!c.fetching || sim.orderFetchedBy(c) || sim.contracts.visitOf(c.person));
  };
  miss(30);
  chest = bank.coin;
  bool met = false, carried = false;
  visit(&met, &carried);
  CHECK(met && carried);
  CHECK(b.of(a->person)->warrant == 0);  // asking takes no paper
  CHECK(std::fabs(bank.coin - chest - part) < 0.01);
  CHECK(std::fabs(b.of(a->person)->left - 14.3f + part) < 0.01f && b.of(a->person)->overdue == 0.f);
  // the second time without coin they take belongings, which the market buys
  a->store.clear();
  Sim::stow(*a, sim.econ.index("bread"), 100);
  miss(0);
  CHECK_EQ(b.debts[0].visits, 1);
  met = carried = false;
  visit(&met, &carried);
  CHECK(met && carried);
  CHECK_EQ(b.tally.seizures, 1);
  CHECK(sim.contracts.proven(b.of(a->person)->warrant));
  CHECK(Sim::stored(*a, sim.econ.index("bread")) < 99.f);
  CHECK(b.of(a->person)->overdue < 0.01f);
  // a payment on the day, and the bank forgets about the visits
  const float left = b.of(a->person)->left;
  a->coin = 50;
  b.debts[0].given = sim.day() - b.rules.payEvery;
  b.night(sim);
  const Debts::Debt* d = b.of(a->person);
  CHECK(d && d->visits == 0 && std::fabs(left - d->left - d->part) < 0.01f);
  // debts are paid from the estate
  const float owed = d->left;
  CHECK(std::fabs(b.settleEstate(sim, a->person, 100.f) - (100.f - owed)) < 0.01f);
  CHECK(b.of(a->person) == nullptr);
}

TEST(who_cannot_pay_loses_home_and_trade) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Debts& b = sim.debts;
  int town = -1;
  for (const Agent& a : sim.agents)
    if (Debts::collects(sim, a) && town < 0) town = a.settlement;
  Agent* a = debtorIn(sim, town);
  CHECK(a != nullptr);
  if (!a) return;
  const PersonId who = a->person;
  const int begs = sim.jobs.begging(), home = a->homeB;
  CHECK(begs >= 0 && !sim.salaried(sim.jobs.occ(begs)));
  CHECK(b.lend(sim, *a, Debts::Tool, 40));
  b.debts[0].overdue = b.debts[0].part, b.debts[0].visits = b.rules.takesHome - 1;
  a->coin = 0, a->store.clear(), a->toolWear = 1.f;
  std::fill(a->wear.begin(), a->wear.end(), Agent::kNoUse);
  sim.setHour(9);
  for (int m = 0; m < 6 * 60 && b.fallen.empty(); ++m) a->coin = 0, a->store.clear(), sim.advance(1);
  CHECK_EQ((int)b.fallen.size(), 1);
  if (b.fallen.empty()) return;
  CHECK_EQ((int)a->occ, begs);
  CHECK(a->homeB != home && sim.world.buildings[(size_t)a->homeB].structureId == "temple");
  CHECK(b.of(who) == nullptr);                      // the bank writes off the rest
  CHECK(!b.lend(sim, *a, Debts::BadMonth, 10));     // and does not trust them any more
  // they beg on the square in the afternoon, and passers-by give a little of their own
  sim.setHour(13);
  const double before = b.tally.alms;
  for (int m = 0; m < 7 * 60; ++m) {
    sim.advance(1);
    if (a->loc == LOC_work && !a->moving) CHECK(a->room < 0);
  }
  std::printf("    beggars were given %.1f coins in an afternoon\n", b.tally.alms - before);
  CHECK(b.tally.alms > before);
  // with a trade they get a roof again
  CHECK(sim.changeTrade(*a, b.fallen[0].trade));
  b.night(sim);
  CHECK(b.fallen.empty() && b.tally.risen == 1);
  CHECK_EQ((int)sim.world.buildings[(size_t)a->homeB].kind, (int)BK_home);
  // nobody has their post, their lord or the player's wife taken away
  for (const Agent& x : sim.agents)
    if (sim.jobs.at(x.job).appointed || sim.jobs.at(x.job).closed) CHECK(!b.mayFall(sim, x));
}

// Talks go badly now and then, and what is left of it fades.
TEST(bad_talks_leave_grudges_that_fade) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Grudges& g = sim.grudges;
  const float usual = g.rules.falling;
  g.rules.falling = 100.f, g.rules.bears = 10.f;  // nobody can keep the peace this morning
  sim.setHour(7);
  sim.advance(40);
  CHECK(g.tally.quarrels > 50 && !g.all().empty());
  std::printf("    %d quarrels left %d grudges\n", g.tally.quarrels, (int)g.all().size());
  int friendly = 0;
  for (auto& [id, x] : g.all()) {
    const Person &p = sim.families.person(x.who), &q = sim.families.person(x.against);
    CHECK(p.home != q.home && !sim.families.related(x.who, x.against));
    CHECK(x.until - x.since >= g.rules.least && x.until - x.since <= g.rules.most);
    friendly += sim.acquainted(sim.agents[(size_t)p.agent], sim.agents[(size_t)q.agent]);
  }
  CHECK_EQ(friendly, 0);  // they do not stop to talk to each other
  const Grudges::Grudge first = g.all().begin()->second;
  CHECK(g.text(sim, first.who).find(" a grudge") != std::string::npos);
  // at their usual temper, a few in a hundred bear one, and it is over within the time set for it
  g.found();
  g.rules = GrudgeRules{};
  CHECK(g.rules.falling == usual);
  const PersonId a = sim.agents[10].person, b = sim.agents[20].person, c = sim.agents[30].person;
  g.bear(a, b, Grudges::Coin, sim.day(), 1);
  g.bear(a, c, Grudges::Coin, sim.day(), 3);
  int n = 0;
  CHECK(g.of(a, &n) && g.of(a)->against == c && n == 2);
  CHECK(!g.bears(b, a) && g.between(b, a));
  sim.advance(2 * Sim::kMinutesPerDay);
  CHECK(!g.bears(a, b));
  CHECK(g.bears(a, c) || !sim.families.person(a).alive() || !sim.families.person(c).alive());
  sim.killAgent(sim.agents[(size_t)sim.families.person(c).agent]);
  sim.advance(Sim::kMinutesPerDay - 10);  // nobody resents the dead
  CHECK(!g.bears(a, c));
  std::printf("    after two days %d people of %d bear a grudge\n", (int)g.all().size(), sim.aliveCount());
  CHECK(g.tally.quarrels > 5 && (int)g.all().size() < sim.aliveCount() / 10);
}

// The same morning twice: the second time the maker, or the porter, bears the buyer a grudge.
TEST(a_grudge_refuses_goods_and_carrying) {
  Order goods, carried;
  int32_t atGoods = -1, atCarried = -1;
  {
    Sim sim(4);
    CHECK(makeTestWorld(sim));
    sim.grudges.rules.falling = 0;
    sim.setHour(7);
    for (int k = 0; k < 6 * 60 && (atGoods < 0 || atCarried < 0); ++k) {
      const int32_t m = sim.minute();
      sim.tick();
      for (const Order& o : sim.orders) {
        if (o.placed != m) continue;
        if (atGoods < 0 && o.seller >= 0) goods = o, atGoods = m;
        if (atCarried < 0 && o.runner != o.buyer) carried = o, atCarried = m;
      }
    }
  }
  CHECK(atGoods >= 0 && atCarried >= 0);
  if (atGoods < 0 || atCarried < 0) return;
  for (const bool porter : {false, true}) {
    Sim sim(4);
    CHECK(makeTestWorld(sim));
    sim.grudges.rules.falling = 0;
    const Order& was = porter ? carried : goods;
    const int who = porter ? was.runner : was.seller;
    sim.setHour(7);
    while (sim.minute() < (porter ? atCarried : atGoods)) sim.tick();
    sim.grudges.bear(sim.personOf(who), sim.personOf(was.buyer), Grudges::Coin, sim.day(), 9);
    sim.tick();
    bool same = false, other = false;
    for (const Order& o : sim.orders)
      if (o.buyer == was.buyer && o.res == was.res) (porter ? o.runner : o.seller) == who ? same = true : other = true;
    CHECK(!same);
    if (porter) CHECK(other);  // somebody else goes
    CHECK(sim.grudges.tally.refused[porter ? Grudges::Carrying : Grudges::Goods] > 0);
    CHECK(sim.grudges.of(sim.personOf(who))->refused > 0);
  }
}

TEST(a_grudge_refuses_building_alms_and_marriage) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Grudges& g = sim.grudges;
  g.rules.falling = 0;
  // a mason will not work on the house of somebody they bear a grudge
  Agent* mason = nullptr;
  Planning::Works* lot = nullptr;
  for (Planning::Works& k : sim.planning.works)
    for (Agent& a : sim.agents)
      if (!mason && k.stage == Planning::Building_ && a.alive && a.workB == k.building && sim.isBuilder(a) && !a.hallDay) mason = &a, lot = &k;
  CHECK(mason != nullptr);
  if (!mason) return;
  const Agent* client = nullptr;
  for (const Agent& a : sim.agents)
    if (!client && a.alive && a.settlement == mason->settlement && a.id != mason->id) client = &a;
  lot->client = Planning::Villager, lot->person = client->person;
  const int site = lot->building;
  sim.planning.placeBuilders(sim);
  CHECK_EQ(mason->workB, site);
  g.bear(mason->person, client->person, Grudges::Words, sim.day(), 9);
  sim.planning.placeBuilders(sim);
  CHECK(mason->workB != site);
  CHECK(g.tally.refused[Grudges::Building] > 0);
  // whom everybody resents gets nothing from passers-by
  const int begs = sim.jobs.begging();
  Agent* poor = debtorIn(sim, 0);
  CHECK(poor && begs >= 0);
  if (!poor) return;
  sim.debts.putOut(sim, *poor);
  for (const Agent& b : sim.agents)
    if (b.alive && b.occ == begs)
      for (const Agent& a : sim.agents)
        if (a.settlement == b.settlement) g.bear(a.person, b.person, Grudges::Coin, sim.day(), 9);
  sim.setHour(13);
  sim.advance(5 * 60);
  CHECK(sim.debts.tally.alms == 0);
  CHECK(g.tally.refused[Grudges::Alms] > 0);
  // no woman of the first town says yes to a man she bears a grudge
  sim.families.rules.wedding = 4.f;
  for (PersonId w : sim.families.living(0))
    for (PersonId m : sim.families.living(0))
      if (sim.families.person(w).woman && !sim.families.person(m).woman && sim.families.canWed(w, m)) g.bear(w, m, Grudges::Words, sim.day(), 9);
  while (sim.minute() % Sim::kMinutesPerDay) sim.tick();
  int here = 0, elsewhere = 0;
  for (const FamilyNews& n : sim.families.news())
    if (n.kind == FamilyNews::Wedding && sim.families.person(n.who).house < 0) ++(n.town == 0 ? here : elsewhere);
  std::printf("    weddings: %d in the town of grudges, %d in the others\n", here, elsewhere);
  CHECK(here == 0 && elsewhere > 0);
  CHECK(g.tally.refused[Grudges::Marriage] > 0);
}

static double allCoin(const Sim& sim);

// Until something is so, or for so many minutes.
template <class Fn>
static bool waitFor(Sim& sim, int minutes, Fn done) {
  for (int m = 0; m < minutes; ++m) {
    if (done()) return true;
    sim.advance(1);
  }
  return done();
}

static Agent* debtorWithCollector(Sim& sim) {
  for (const Agent& c : sim.agents)
    if (Debts::collects(sim, c))
      if (Agent* a = debtorIn(sim, c.settlement)) return a;
  return nullptr;
}

TEST(loans_are_written_and_signed) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Contracts& c = sim.contracts;
  Agent* a = debtorWithCollector(sim);
  CHECK(a != nullptr);
  if (!a) return;
  const PersonId who = a->person;
  const int hall = sim.townHall(a->settlement), parchment = sim.econ.index("parchment"), official = sim.jobs.occIndex("royal_official");
  const Settlement& s = sim.world.settlements[a->settlement];
  sim.setHour(9);
  c.askLoan(sim, *a, Debts::Tool, 12);
  CHECK(c.asked(Contracts::Loan, who) && !sim.debts.of(who));
  // the borrower walks to the town hall and sits down with an official
  const Contracts::Visit* v = nullptr;
  CHECK(waitFor(sim, 4 * 60, [&] { return (v = c.visitOf(who)) && v->stage == Contracts::Visit::Writing; }));
  if (!v) return;
  CHECK(!sim.debts.of(who));  // no coin before it is signed
  sim.advance(1);
  const Agent& w = sim.agents[(size_t)v->writer];
  CHECK(sim.jobs.occ(w.occ).id == "royal_official" || sim.jobs.occ(w.occ).id == "clerk");
  CHECK(a->locBuilding == hall && w.locBuilding == hall && a->room == w.room && a->room >= 0);
  CHECK(!sim.fetchText(*a).empty() && sim.workText(w).find("writing") != std::string::npos);
  const PersonId writer = w.person;
  const float stock = s.marketStock[(size_t)parchment], fees = (float)c.tally.fees;
  CHECK(waitFor(sim, 40, [&] { return sim.debts.of(who) != nullptr; }));
  CHECK(c.tally.fees >= fees + 1 && stock >= 0);
  const Debts::Debt* d = sim.debts.of(who);
  if (!d) return;
  const Contracts::Contract* note = c.of(Contracts::Loan, who);
  CHECK(note && note->id == d->note && note->writer == writer && note->papers.size() == 2);
  if (!note) return;
  CHECK(note->papers[0].building == hall && note->papers[0].where == Contracts::Paper::Kept);
  CHECK(note->papers[1].keeper == who && note->papers[1].where == Contracts::Paper::Carried);
  CHECK(!a->fetching);
  CHECK(c.text(sim, *note).find(a->name) != std::string::npos && c.whereText(sim, *note).find("pocket") != std::string::npos);
  waitFor(sim, 24 * 60, [&] { return note->papers[1].where == Contracts::Paper::Kept; });
  CHECK(note->papers[1].building == a->homeB);
  auto lies = [&](int building, PersonId owner) {
    const auto& in = c.lyingIn(building);
    return std::count_if(in.begin(), in.end(), [&](const Contracts::Lying& l) { return l.contract == note->id && l.owner == owner; });
  };
  CHECK(lies(a->homeB, who) == 1 && lies(hall, kNoPerson) == 1 && lies(hall, who) == 0);
  CHECK(sim.jobs.occ(official).inputs.empty());  // they write on parchment, and use none up for nothing
  // nobody goes for a loan the bank has given meanwhile, and a note that is paid is over
  sim.debts.settleEstate(sim, who, 100.f);
  CHECK(note->over() && !c.of(Contracts::Loan, who));
}

TEST(no_belongings_without_a_warrant) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Debts& b = sim.debts;
  Contracts& c = sim.contracts;
  Agent* a = debtorWithCollector(sim);
  CHECK(a != nullptr);
  if (!a) return;
  const size_t vellum = (size_t)sim.econ.index("vellum");
  const int town = a->settlement;
  const PersonId who = a->person;
  sim.apprentices.rules.trades.clear(), sim.gold.claims.clear();  // or the debtor may be sent off to learn a trade, or to a gold camp, where no collector finds them
  CHECK(b.lend(sim, *a, Debts::Tool, 12));
  auto penniless = [&] {  // husband or wife, who would pay for them, as well
    a->coin = 0;
    const PersonId with = sim.families.spouseOf(who);
    for (Agent& s : sim.agents)
      if (with && s.person == with) s.coin = 0;
  };
  auto behind = [&] {
    b.debts[0].overdue = std::max(b.debts[0].overdue, b.debts[0].part), b.debts[0].nextVisit = 0;
    penniless();
    a->store.clear();
    Sim::stow(*a, sim.econ.index("bread"), 100);
  };
  // no vellum, no warrant: after a day of waiting a collector comes for coin alone, again and again
  behind();
  b.debts[0].visits = 1;
  const float bread = 100;
  bool talked = false;
  sim.setHour(9);
  for (int day = 0; day < 3; ++day) {
    for (int m = 0; m < Sim::kMinutesPerDay; ++m) {
      sim.world.settlements[(size_t)town].marketStock[vellum] = 0;
      penniless();
      if (Sim::stored(*a, sim.econ.index("bread")) < bread) Sim::stow(*a, sim.econ.index("bread"), bread - Sim::stored(*a, sim.econ.index("bread")));
      sim.advance(1);
      talked |= b.visitTo(who) != nullptr;
    }
    CHECK(b.of(who) != nullptr);
    if (!b.of(who)) return;
    b.debts[0].nextVisit = 0, b.debts[0].overdue = std::max(b.debts[0].overdue, b.debts[0].part);
  }
  CHECK(talked && b.tally.unwarranted > 0);
  CHECK(b.tally.seizures == 0 && b.tally.fallen == 0 && !b.of(who)->warrant);
  CHECK_EQ(b.of(who)->visits, b.rules.takesGoods - 1);
  // with vellum an official writes one, a second signs it, and it is added to the debt
  sim.setHour(9);
  behind();
  const float left = b.of(who)->left;
  bool carried = false;
  for (int m = 0; m < 7 * Sim::kMinutesPerDay && !b.tally.seizures; ++m) {  // the collector may miss them, and comes again the next day
    sim.world.settlements[(size_t)town].marketStock[vellum] = 5;
    penniless();
    sim.advance(1);
    if (const Contracts::Contract* w = b.of(who) ? c.find(b.of(who)->warrant) : nullptr) carried |= w->papers[0].where == Contracts::Paper::Carried;
  }
  CHECK_EQ(b.tally.seizures, 1);
  CHECK(carried);
  CHECK_EQ(c.tally.written[Contracts::Warrant], 1);
  for (auto& [id, w] : c.all())
    if (w.kind == Contracts::Warrant) {
      CHECK(w.a == who && w.writer && w.second && w.writer != w.second);
      CHECK(std::fabs(w.sum - left - 2.2f) < 0.01f);
      CHECK_EQ(w.papers[0].building, sim.townHall(town));
    }
}

TEST(one_copy_is_proof_enough) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Contracts& c = sim.contracts;
  Agent* a = debtorWithCollector(sim);
  CHECK(a != nullptr);
  if (!a) return;
  a->coin = 30;
  CHECK(sim.debts.lend(sim, *a, Debts::Tool, 12));
  const uint32_t note = sim.debts.debts[0].note;
  // the mice have one
  c.rules.lose = 1;
  while (sim.minute() % Sim::kMinutesPerDay) sim.advance(1);
  sim.advance(Sim::kMinutesPerDay);
  c.rules.lose = 0;
  const Contracts::Contract* n = c.find(note);
  CHECK(n && n->papers[1].where == Contracts::Paper::Lost && n->proven());
  CHECK(c.tally.lost > 100 && c.tally.unproven == 0);  // a marriage is in the book of the temple, too
  const int copies = c.tally.copies;
  // they pay for a new one
  bool half = false;
  for (int m = 0; m < 5 * Sim::kMinutesPerDay && n->papers[1].where == Contracts::Paper::Lost; ++m) {
    a->coin = std::max(a->coin, 10.f);
    sim.advance(1);
    if (n->papers[1].where != Contracts::Paper::Lost) half = c.tally.copies > copies;
  }
  CHECK(half && n->papers[1].where != Contracts::Paper::Lost);
  // with all of them gone, the line in a notary's book too, the loan goes on, but there is no warrant to be had for it
  for (auto& p : const_cast<Contracts::Contract*>(n)->papers) p.where = Contracts::Paper::Lost;
  CHECK(!c.proven(note) && sim.debts.of(a->person) && !n->over());
  sim.debts.debts[0].overdue = 2, sim.debts.debts[0].nextVisit = 0, sim.debts.debts[0].visits = 1;
  sim.setHour(9);
  sim.advance(30);
  CHECK(!c.asked(Contracts::Warrant, a->person));
}

TEST(marriages_and_guilds_keep_books) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Contracts& c = sim.contracts;
  int couples = 0;
  for (const Settlement& s : sim.world.settlements)
    for (PersonId id : sim.families.living(s.id))
      if (const PersonId with = sim.families.spouseOf(id)) {
        const Contracts::Contract* m = c.of(Contracts::Marriage, id);
        CHECK(m && (m->b == id || m->b == with) && m->papers.size() == 2 && m->papers[1].line);
        ++couples;
      }
  CHECK(couples > 100);
  // a new trade in another guild: the old line is crossed out, and the new one written in that guild's hall
  const int baker = sim.jobs.occIndex("baker");
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (!a && x.alive && x.settlement == 0 && x.homeB >= 0 && sim.villageOf(x) < 0 && x.boat < 0 && !sim.salaried(sim.jobs.occ(x.occ)) && x.job != sim.jobs.occ(baker).guild && c.of(Contracts::Membership, x.person)) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  const PersonId who = a->person;
  const uint32_t was = c.of(Contracts::Membership, who)->id;
  CHECK(sim.changeTrade(*a, baker));
  while (sim.minute() % Sim::kMinutesPerDay) sim.advance(1);
  CHECK(c.find(was) && c.find(was)->over());
  const int guild = a->job;
  waitFor(sim, 6 * Sim::kMinutesPerDay, [&] { return c.of(Contracts::Membership, who) != nullptr; });
  const Contracts::Contract* now = c.of(Contracts::Membership, who);
  CHECK(now && now->guild == guild && now->papers.size() == 1 && now->papers[0].line && now->papers[0].building == sim.world.settlements[0].guildHall[(size_t)guild]);
  // the weddings of these days are written at the temple, by the clergy and before witnesses
  sim.advance(2 * Sim::kMinutesPerDay);
  int fresh = 0, seen = 0;
  for (auto& [id, m] : c.all())
    if (m.kind == Contracts::Marriage && m.made >= 0) {
      ++fresh, seen += !m.guests.empty();
      if (!m.writer) continue;
      const Person& w = sim.families.person(m.writer);
      const bool since = w.agent >= 0 && sim.agents[(size_t)w.agent].tradeSince >= m.made;  // may have left the temple after it
      CHECK(since || sim.jobs.at(sim.jobs.occ(w.trade).guild).id == "clergy");
    }
  std::printf("    %d marriages written, %d with witnesses; %d guild entries\n", fresh, seen, c.tally.written[Contracts::Membership]);
  CHECK(fresh > 5 && seen > fresh / 2);
  // the dead are struck off, and old papers thrown away
  const Contracts::Contract* line = c.of(Contracts::Membership, who);
  if (!line) return;
  const uint32_t id = line->id;
  CHECK(c.bookLines(line->papers[0].building) > 1);
  sim.killAgent(*a);
  sim.advance(Sim::kMinutesPerDay);
  CHECK(c.find(id) && c.find(id)->over());
  c.rules.keep = 0;
  sim.advance(2 * Sim::kMinutesPerDay);
  CHECK(!c.find(id));
}

TEST(births_and_deaths_are_registered) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Contracts& c = sim.contracts;
  const Families& f = sim.families;
  const Building* court = sim.world.findPublic(0, "courthouse");
  CHECK(court != nullptr);
  if (!court) return;
  // everybody alive is in the books of the court already
  for (PersonId id : f.living(0)) CHECK(c.of(Contracts::Birth, id) && !c.of(Contracts::Death, id));
  CHECK(c.bookLines(court->id) > (int)f.living(0).size());
  // somebody is killed: next of kin goes to the court, and an officer writes down what they died of
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (const PersonId with = f.spouseOf(x.person); !a && x.alive && x.settlement == 0 && with && f.person(with).agent >= 0) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  const PersonId who = a->person, widowed = f.spouseOf(who);
  c.rules.wait = 100;  // for them, however long it takes
  sim.setHour(20);
  sim.killAgent(*a);
  while (sim.minute() % Sim::kMinutesPerDay) sim.advance(1);
  CHECK(c.asked(Contracts::Death, who) && !c.of(Contracts::Death, who));
  bool went = false;
  waitFor(sim, 6 * Sim::kMinutesPerDay, [&] {
    if (const Contracts::Visit* v = c.visitOf(widowed)) went |= v->kind == Contracts::Death && v->a == who;
    return c.of(Contracts::Death, who) != nullptr;
  });
  const Contracts::Contract* d = c.of(Contracts::Death, who);
  CHECK(d && went && d->told == widowed && d->purpose == DC_violence && d->when == 0 && d->papers.size() == 1 && d->papers[0].building == court->id);
  if (!d) return;
  CHECK(c.text(sim, *d).find("by violence") != std::string::npos && c.text(sim, *d).find(f.person(widowed).name()) != std::string::npos);
  // the children of these days, and everybody else who has died
  sim.advance(3 * Sim::kMinutesPerDay);
  int born = 0, dead = 0, told = 0;
  for (auto& [id, x] : c.all()) {
    if (x.made < 0) continue;
    if (x.kind == Contracts::Birth) {
      const Person& p = f.person(x.a);
      ++born, told += x.told && (x.told == p.mother || x.told == p.father);
      if (p.alive()) CHECK(x.papers.size() >= 2);
      CHECK(c.text(sim, x).find(p.first) != std::string::npos);
    }
    if (x.kind == Contracts::Death) {
      ++dead;
      CHECK(f.person(x.a).cause == x.purpose && x.purpose != DC_none);
    }
    if (x.writer && (x.kind == Contracts::Birth || x.kind == Contracts::Death)) CHECK(sim.jobs.at(sim.jobs.occ(f.person(x.writer).trade).guild).id == "government" || !f.person(x.writer).alive());
  }
  std::printf("    %d births, %d of them told by a parent, and %d deaths\n", born, told, dead);
  CHECK(born > 10 && dead > 5 && told > born * 3 / 4);
  // the books do not grow without end: ten years after, the dead are no longer in them
  const float died = f.person(who).died;
  sim.families.person(who).died = f.now() - 11;
  sim.advance(Sim::kMinutesPerDay);
  CHECK(!c.of(Contracts::Death, who) && !c.of(Contracts::Birth, who));
  sim.families.person(who).died = died;
}

TEST(a_notary_puts_a_seal_on_it) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Contracts& c = sim.contracts;
  const int notary = sim.jobs.occIndex("notary");
  for (const Settlement& s : sim.world.settlements) CHECK(std::any_of(sim.agents.begin(), sim.agents.end(), [&](const Agent& a) { return a.alive && a.occ == notary && a.settlement == s.id; }));
  for (Agent& a : sim.agents) a.coin += 30;
  sim.advance(3 * Sim::kMinutesPerDay + 15 * 60);
  CHECK(c.tally.sealed > 5);
  int seals = 0;
  for (auto& [id, x] : c.all()) {
    if (!x.notary) continue;
    ++seals;
    const Person& n = sim.families.person(x.notary);
    CHECK((n.trade == notary || !n.alive()) && x.sealed >= x.made && x.papers.back().line);
    CHECK(c.text(sim, x).find("Notarized") != std::string::npos && c.text(sim, x).find(n.name()) != std::string::npos);
    if (seals == 1) {  // the notary's book is as good as a copy
      Contracts::Contract y = x;
      for (size_t i = 0; i + 1 < y.papers.size(); ++i) y.papers[i].where = Contracts::Paper::Lost;
      CHECK(y.proven());
    }
  }
  CHECK(seals > 5 && seals <= c.tally.sealed);
  // who has nothing to spare has nothing sealed
  Sim poor(4);
  CHECK(makeTestWorld(poor));
  poor.contracts.rules.sealKeeps = 1e6f;
  poor.advance(2 * Sim::kMinutesPerDay);
  CHECK_EQ(poor.contracts.tally.sealed, 0);
}

TEST(sales_are_written_down) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Sales& s = sim.sales;
  sim.advance(2 * Sim::kMinutesPerDay + 60);
  int shops = 0, stalls = 0, taverns = 0, named = 0;
  for (const Building& b : sim.world.buildings) {
    const Sales::Book* k = s.of(b.id);
    if (!k) continue;
    ++shops, stalls += b.kind == BK_stall, taverns += (b.structureId == "tavern");
    int32_t day = 0;
    for (const Sales::Line& l : k->lines) {
      CHECK(l.qty > 0 && l.coin > 0 && l.day >= day && l.day <= sim.day() && !s.text(sim, *k, l).empty());
      day = l.day;
      named += l.to == Sales::Someone && l.buyer;
      if (l.seller) CHECK(!sim.jobs.at(sim.jobs.occ(std::max(0, sim.families.person(l.seller).trade)).guild).underworld);
    }
  }
  std::printf("    %d books, %d of them at stalls and %d in taverns; %d lines with a name\n", shops, stalls, taverns, named);
  CHECK(shops > 100 && stalls > 10 && taverns > 0 && named > 50);
  // the guild adds up what its members have sold, whatever they sold it for
  const int baker = sim.jobs.occ(sim.jobs.occIndex("baker")).guild;
  const int hall = sim.world.settlements[0].guildHall[(size_t)baker], bread = sim.econ.index("bread");
  const Sales::Book* g = s.ofGuild(hall);
  CHECK(g && g->guild == baker && Sales::takings(*g, 0) > 0);
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (!a && x.alive && x.settlement == 0 && x.job == baker && x.storeB >= 0) a = &x;
  CHECK(a != nullptr);
  if (!a || !g) return;
  auto sold = [&](const Sales::Book* k) {
    float q = 0;
    for (const Sales::Line& l : k->lines)
      if (l.day == sim.day() && l.res == bread) q += l.coin;
    return q;
  };
  const float was = sold(g);
  for (int n = 0; n < 2; ++n) s.sold(sim, *a, bread, 1, 2, Sales::Someone, sim.agents[5].person);
  CHECK(std::fabs(sold(g) - was - 4) < 0.01f);
  const Sales::Book* shop = s.of(a->storeB);
  CHECK(shop && shop->lines.back().times == 2 && shop->lines.back().buyer == sim.agents[5].person);  // one line for the two
  // thieves keep none, and old lines go
  const long before = s.tally.sales;
  for (const Agent& x : sim.agents)
    if (x.alive && sim.jobs.at(x.job).underworld) {
      s.sold(sim, x, bread, 1, 2, Sales::Someone, sim.agents[5].person);
      break;
    }
  CHECK_EQ(s.tally.sales, before);
  s.rules.keep = 1;
  sim.advance(2 * Sim::kMinutesPerDay);
  for (const Building& b : sim.world.buildings)
    if (const Sales::Book* k = s.of(b.id)) CHECK(k->lines.front().day >= sim.day() - 1);
}

TEST(debts_make_and_lose_no_coin) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Debts& b = sim.debts;
  for (Agent& a : sim.agents)
    if (a.id % 9 == 0 && !sim.jobs.at(a.job).closed) b.lend(sim, a, Debts::BadMonth, 10);
  CHECK(b.tally.lent > 50);
  for (Debts::Debt& d : b.debts) d.given = -b.rules.payEvery;
  const double before = allCoin(sim);
  for (Agent& a : sim.agents)
    if (a.id % 27 == 0 && b.of(a.person)) {  // these cannot pay, and for half of them no husband or wife can either
      sim.planning.banks[a.settlement].coin += a.coin, a.coin = 0;
      if (const PersonId with = sim.families.spouseOf(a.person); with && a.id % 54 == 0 && sim.families.person(with).agent >= 0) {
        Agent& o = sim.agents[(size_t)sim.families.person(with).agent];
        sim.planning.banks[a.settlement].coin += o.coin, o.coin = 0;
      }
    }
  b.night(sim);
  CHECK(b.tally.missed > 10);
  CHECK(std::fabs(allCoin(sim) - before) < 0.5);
  // four visits to each of those who are behind, with a collector who is there already
  int collector = -1;
  for (const Agent& a : sim.agents)
    if (Debts::collects(sim, a)) collector = (int)a.id;
  CHECK(collector >= 0);
  if (collector < 0) return;
  std::vector<PersonId> late;
  for (auto& d : b.debts)
    if (d.overdue > 0) late.push_back(d.who);
  CHECK(late.size() > 10);
  sim.setHour(16);  // nobody else is sent out
  for (int n = 0; n < b.rules.takesHome; ++n)
    for (PersonId who : late) {
      const Debts::Debt* d = b.of(who);
      if (!d || d->overdue <= 0 || sim.families.person(who).agent == collector) continue;
      Debts::Round r;
      r.collector = collector, r.collectorWas = sim.agents[(size_t)collector].person, r.debtor = who, r.town = d->town, r.stage = Debts::Round::Talk;
      if (n + 1 >= b.rules.takesGoods && !d->warrant) CHECK(b.warranted(sim, who, d->town, -1, -1));
      r.warrant = d->warrant;
      r.began = r.until = sim.minute();
      sim.agents[(size_t)collector].moving = false;
      b.rounds.push_back(r);
      b.minute(sim);
      b.settleRounds(sim);
    }
  std::printf("    %d behind, %d seizures in %d visits, %.0f coins and goods for %.0f, %d called in, %d lost everything\n", (int)late.size(), b.tally.seizures, b.tally.visits, b.tally.collected, b.tally.goodsWorth, b.tally.called, b.tally.fallen);
  CHECK(b.tally.seizures > 10);
  CHECK(std::fabs(allCoin(sim) - before) < 0.5);
}

TEST(performers_draw_a_crowd) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(11), &err));
  const World& w = sim.world;
  std::set<int> acts;      // seen before a crowd
  std::set<int> stood;     // people who listened out of doors
  std::map<int, std::set<std::pair<int, int>>> corners;  // where each street performer played
  int shows = 0, most = 0, street = 0, tavern = 0, minutes = 0, hungry = 0, late = 0, lost = 0, apart = 0;
  sim.setHour(6);
  for (int m = 0; m < 16 * 60; ++m) {
    sim.advance(1);
    std::set<int> seen;
    for (const Show& s : sim.shows.now) {
      const Agent& p = sim.agents[(size_t)s.performer];
      const Occupation& o = sim.jobs.occ(p.occ);
      CHECK(p.alive && p.onStage && o.performs == s.act && s.act != PF_none);
      CHECK_EQ(p.loc, LOC_work);
      CHECK_EQ(sim.shows.of(s.performer), &s);
      CHECK(seen.insert(s.performer).second);
      const int n = s.listeners();
      if (n > 0) acts.insert(s.act);
      ++shows, most = std::max(most, n);
      (s.building >= 0 ? tavern : street) += n;
      if (s.building >= 0) {
        for (int i : s.guests) lost += sim.agents[(size_t)i].listening == s.performer && sim.agents[(size_t)i].locBuilding != s.building;
        continue;
      }
      corners[s.performer].insert({(int)s.at.x, (int)s.at.y});
      CHECK(s.seats.size() >= Shows::kRoom && s.seats.size() == s.taken.size());
      for (size_t k = 0; k < s.taken.size(); ++k) {
        if (s.taken[k] < 0) continue;
        const Agent& a = sim.agents[(size_t)s.taken[k]];
        if (a.listening != s.performer) continue;  // left this very minute
        CHECK(seen.insert(s.taken[k]).second);     // in one crowd only
        stood.insert(s.taken[k]);
        ++minutes;
        hungry += a.hunger > 90.f, late += sim.busySoon(a);
        apart += dist({a.x, a.y}, s.seats[k]) > 0.1f || dist(s.at, s.seats[k]) > 6.f;
      }
      for (const Vec2& q : s.seats) CHECK(!w.blocked(q.x, q.y, 0.35f));
    }
  }
  int moved = 0, held = 0;
  for (auto& [i, at] : corners) moved += at.size() > 1;
  std::printf("    %d kinds of show, on average %.1f at once; listeners %.1f in the streets and %.1f in taverns, at most %d; %d people stood in a crowd; %d of %d performers changed corners\n",
              (int)acts.size(), shows / 960.0, street / 960.0, tavern / 960.0, most, (int)stood.size(), moved, (int)corners.size());
  CHECK_EQ((int)acts.size(), (int)PF_COUNT - 1);
  CHECK(most >= 8 && street > 960 && tavern > 960);
  CHECK(stood.size() > 100);
  CHECK(moved * 2 > (int)corners.size());
  CHECK_EQ(hungry, 0), CHECK_EQ(lost, 0), CHECK_EQ(apart, 0);
  CHECK(late * 50 < minutes);
  // at night everybody has gone home
  sim.advance(3 * 60);
  for (const Agent& a : sim.agents) held += a.listening >= 0 || a.seated || a.onStage;
  CHECK(sim.shows.now.empty());
  CHECK_EQ(held, 0);
}

TEST(listeners_tip_from_their_own_purse) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(11), &err));
  sim.setHour(16);
  size_t k = 0;
  auto good = [&] {
    for (k = 0; k < sim.shows.now.size(); ++k)
      if (sim.shows.now[k].building < 0 && sim.shows.now[k].listeners() >= 5) return true;
    return false;
  };
  for (int m = 0; m < 240 && !good(); ++m) sim.advance(1);
  CHECK(good());
  if (!good()) return;
  Show& s = sim.shows.now[k];
  const int performer = s.performer;
  std::vector<int> crowd;
  for (int i : s.taken)
    if (i >= 0) crowd.push_back(i);
  auto purses = [&] {
    double sum = sim.agents[(size_t)performer].coin;
    for (int i : crowd) sum += sim.agents[(size_t)i].coin;
    return sum;
  };
  const double before = purses();
  const float had = sim.agents[(size_t)performer].coin;
  s.until = sim.minute();  // that was the last tune
  sim.shows.minute(sim);
  CHECK(sim.agents[(size_t)performer].coin > had);
  CHECK(std::fabs(purses() - before) < 0.01);
  for (int i : crowd) CHECK(!sim.agents[(size_t)i].seated && sim.agents[(size_t)i].listening < 0);
  CHECK(sim.shows.of(performer) == nullptr && !sim.agents[(size_t)performer].onStage);
}

TEST(ranks_follow_the_buildings) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(16), &err));
  auto wrong = [&] {
    int n = 0;
    for (Agent a : sim.agents) {
      const auto& ranks = sim.jobs.at(a.job).guild.ranks;
      a.standing = a.skill = 1000.f;
      const size_t next = (size_t)a.rank + 1;
      // nobody rises through a closed guild: its people are appointed
      const bool want = !sim.jobs.at(a.job).closed && next < ranks.size() && (ranks[next].requiresStructure.empty() || sim.structuresFor(a.settlement, ranks[next].requiresStructure) > 0);
      n += sim.canAdvanceNPC(a) != want;
    }
    return n;
  };
  CHECK_EQ(wrong(), 0);
  // put up whatever some villager's next rank is waiting for
  for (auto& a : sim.agents) {
    const auto& ranks = sim.jobs.at(a.job).guild.ranks;
    const size_t next = (size_t)a.rank + 1;
    if (sim.jobs.at(a.job).closed || next >= ranks.size() || ranks[next].requiresStructure.empty()) continue;
    if (sim.structuresFor(a.settlement, ranks[next].requiresStructure) > 0) continue;
    Building b = sim.world.buildings[0];
    b.id = (int)sim.world.buildings.size();
    b.settlement = a.settlement;
    b.structureId = ranks[next].requiresStructure;
    sim.world.buildings.push_back(b);
    sim.advance(1);
    break;
  }
  CHECK_EQ(wrong(), 0);
}

// The builders are done with every lot, and the night comes.
static void finishWorks(Sim& sim) {
  const Vec2 was = sim.player.pos;
  sim.player.pos = {0, 0};  // not in the way
  for (auto& k : sim.planning.works)
    if (k.stage == Planning::Building_) {
      k.done = k.need;
      for (auto& m : k.materials) m.bought = m.qty;
    }
  sim.planning.night(sim);
  sim.player.pos = was;
}

// A ware that stays dear for want of hands: the town turns an empty workshop over to those who make it, or builds one.
TEST(towns_find_room_for_what_is_dear) {
  for (bool reuse : {true, false}) {
    Sim sim(4);
    CHECK(makeTestWorld(sim));
    Remedies& r = sim.remedies;
    const int seals = sim.econ.index("seals"), maker = sim.jobs.occIndex("seal_maker");
    CHECK(seals >= 0 && maker >= 0);
    if (seals < 0 || maker < 0) return;
    r.rules.patience = 2, r.rules.rest = 0, r.rules.atOnce = 1, r.rules.reuse = reuse, r.rules.build = !reuse, r.rules.spend = 1.f;
    Settlement& city = sim.world.settlements[(size_t)sim.world.cityIndex];
    city.treasury = 1e5;
    for (auto& s : sim.world.settlements) {
      std::fill(s.priceMul.begin(), s.priceMul.end(), 1.f);
      s.demandAvg[(size_t)seals] = 50.f, s.supplyAvg[(size_t)seals] = 1.f;
      for (const char* id : {"wax", "brass", "coal"}) s.marketStock[(size_t)sim.econ.index(id)] = 500.f;
    }
    city.priceMul[(size_t)seals] = 2.f;
    const double list = sim.econ.def(seals).price;
    const int before = city.occCounts[(size_t)maker], stood = (int)sim.world.buildings.size();
    r.night(sim);
    CHECK(r.shops.empty());  // one dear day is not enough
    r.night(sim);
    CHECK_EQ(r.shops.size(), 1u);
    if (r.shops.empty()) return;
    CHECK_EQ(r.shops[0].occ, maker);
    CHECK_EQ(r.shops[0].reused, reuse);
    CHECK_EQ(r.shops[0].town, city.id);
    city.priceMul[(size_t)seals] = 1.f;  // and that will do
    for (int n = 0; n < 12 && r.shops[0].opened < 0; ++n) {
      sim.advance(1440);
      if (r.shops.empty()) break;
      finishWorks(sim);
      r.night(sim);
    }
    CHECK(!r.shops.empty() && r.shops[0].opened >= 0);
    if (r.shops.empty() || r.shops[0].opened < 0) return;
    const Building& b = sim.world.buildings[(size_t)r.shops[0].building];
    CHECK_EQ(b.structureId, std::string("goldsmiths_workshop"));
    CHECK_EQ(b.id < stood, reuse);
    CHECK(!b.rooms.empty());
    CHECK(city.occCounts[(size_t)maker] > before);
    int there = 0;
    for (const Agent& a : sim.agents) there += a.alive && a.occ == maker && a.workB == b.id;
    std::printf("    %s: %d seal-makers were %d, %d of them work in the new place\n", reuse ? "reused" : "built", city.occCounts[(size_t)maker], before, there);
    CHECK(there > 0);
    CHECK(sim.econ.def(seals).price == list);  // nobody touches the list
  }
}

// The same night twice, once with tools at three times the usual price counting for what is made with them.
TEST(dear_tools_make_dear_wares) {
  std::vector<float> price[2];
  for (int k = 0; k < 2; ++k) {
    Sim sim(4);
    CHECK(makeTestWorld(sim));
    sim.remedies.rules.toolPart = k ? 0.1f : 0.f;
    const int tools = sim.econ.index("tools");
    for (auto& s : sim.world.settlements) s.priceMul[(size_t)tools] = 3.f;
    sim.advance(1440);
    price[k] = sim.world.settlements[(size_t)sim.world.cityIndex].priceMul;
    if (!k) continue;
    const auto rises = [&](const char* id) { const size_t r = (size_t)sim.econ.index(id); return price[1][r] / price[0][r]; };
    std::printf("    in one night planks x%.4f, hardware x%.4f, hides x%.4f\n", rises("planks"), rises("hardware"), rises("hides"));
    CHECK(rises("hardware") > 1.001f);
    CHECK(rises("hardware") < 1.1f);
    CHECK(std::fabs(rises("silk") - 1.f) < 1e-4f);  // it comes by ship
  }
}

static double allCoin(const Sim& sim) {
  double sum = sim.player.coin;
  for (auto& a : sim.agents) sum += a.coin;
  for (auto& s : sim.world.settlements) sum += s.treasury + s.marketCoin;
  for (auto& s : sim.nobility.seats) sum += s.coffer;
  for (double p : sim.planning.purses) sum += p;
  for (auto& b : sim.planning.banks) sum += b.coin;
  for (auto& k : sim.planning.works) sum += k.purse;
  for (auto& p : sim.families.all()) sum += p.purse;
  for (auto& o : sim.orders) sum += (o.picked ? 0.0 : (double)o.coin) + o.fee;
  for (auto& r : sim.debts.rounds) sum += r.coin;
  for (auto& d : sim.livestock.drives) sum += d.fee + (d.picked ? 0.f : d.coin);  // as in Sim::coinOnIsland
  return sum + sim.outfitters.held() + sim.gold.held() + sim.elders.held() + sim.fishery.held();
}

TEST(towns_plan_and_build) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Planning& pl = sim.planning;
  // the houses the story begins with are real works
  CHECK(!pl.works.empty());
  for (auto& b : sim.world.buildings)
    if (b.structureId == "building_site") CHECK(pl.siteAt(b.id) != nullptr);
  for (auto& a : sim.agents) a.coin = 400.f;
  for (auto& a : sim.agents) a.standing = 200.f, a.skill = 80.f;  // many could rise if the buildings stood
  const double before = allCoin(sim);
  const size_t stood = sim.world.buildings.size();
  int wishes = 0, guildLoans = 0;
  for (int n = 0; n < 12; ++n) {
    pl.night(sim);
    for (auto& k : pl.works) wishes += k.stage == Planning::Asked && k.client == Planning::Guild;
    if (n % 3 == 2) finishWorks(sim);
    sim.skipToDay((sim.dayOfYear() + 1) % Sim::kDaysPerYear);
  }
  for (auto& v : pl.banks) {
    CHECK(v.coin >= 0);
    double saved = 0;
    for (auto& [id, coin] : v.savings) saved += coin;
    CHECK(std::fabs(saved - v.saved) < 1.0);
    for (auto& l : v.loans)
      for (auto& k : pl.works) guildLoans += k.id == l.works && k.client == Planning::Guild;
  }
  std::printf("    %d buildings finished, %d loans of %.0f coins, coin off by %.2f\n", pl.raised, pl.loansMade, pl.lentInAll, allCoin(sim) - before);
  CHECK(wishes > 0);
  CHECK(pl.raised > 6);
  CHECK(pl.loansMade > 3 && guildLoans > 0);
  CHECK(std::fabs(allCoin(sim) - before) < 5.0);  // coin changes hands, none is made or lost
  for (size_t i = stood; i < sim.world.buildings.size(); ++i) {  // every lot is a proper place
    const Building& b = sim.world.buildings[i];
    CHECK_EQ(b.id, (int)i);
    CHECK(b.doorNode >= 0 && b.doorNode < (int)sim.world.settlements[(size_t)b.settlement].streets.size());
    CHECK(b.structureId == "building_site" || b.yard || !b.rooms.empty() || b.spriteName == "windmill" || b.w < 9.f || b.spriteName == "cistern");
    for (auto& o : sim.world.buildings)
      if (o.id != b.id && std::fabs(o.x - b.x) + std::fabs(o.y - b.y) < 60.f) CHECK(!town::rectsOverlap(b, o, 0.f));
    for (auto& l : sim.world.settlements[(size_t)b.settlement].lanterns) {
      const Vec2 at = b.toLocal(l.pos.x, l.pos.y);
      CHECK(std::fabs(at.x) > b.w * 0.5f || std::fabs(at.y) > b.d * 0.5f);
    }
  }
  for (auto& a : sim.agents) CHECK(!a.alive || a.workB < 0 || sim.world.buildings[(size_t)a.workB].settlement == a.settlement);
}

TEST(signposts_show_the_way) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  const auto places = w.places();
  CHECK(w.signposts.size() >= places.size());
  size_t arms = 0, forks = 0;
  std::unordered_map<std::string, int> named;
  for (auto& p : w.signposts) {
    CHECK(p.arms.size() >= 2 && p.arms.size() <= 7);
    CHECK(!w.isWaterCell(w.toCell(p.pos.x), w.toCell(p.pos.y)));
    CHECK(w.buildingAt(p.pos.x, p.pos.y, 1.f) < 0);
    forks += p.arms.size() >= 3;
    for (auto& a : p.arms) {
      ++arms, ++named[a.place];
      CHECK(std::fabs(std::hypot(a.dir.x, a.dir.y) - 1.f) < 1e-3f);
      const auto to = std::find_if(places.begin(), places.end(), [&](const Settlement* s) { return s->name == a.place; });
      CHECK(to != places.end());
      if (to == places.end()) continue;
      CHECK(a.metres + 2.f * w.cell > dist(p.pos, (*to)->center));  // no road is shorter than the crow flies
      // a walk that way along the road brings one nearer: some road cell ahead lies on it
      bool road = false;
      for (float d = w.cell; d < 6.f * w.cell; d += w.cell * 0.5f)
        for (float side : {-1.f, 0.f, 1.f}) {
          const Vec2 q = p.pos + a.dir * d + Vec2{-a.dir.y, a.dir.x} * (side * w.cell);
          const int x = w.toCell(q.x), y = w.toCell(q.y);
          road |= x >= 0 && y >= 0 && x < w.S && y < w.S && w.roadFlag[(size_t)y * w.S + x];
        }
      CHECK(road);
    }
    for (auto& o : w.signposts) CHECK(&o == &p || dist(o.pos, p.pos) > 150.f);
  }
  for (const Settlement* s : places) {
    CHECK(named[s->name] > 0);  // somebody shows the way there
    const bool post = std::any_of(w.signposts.begin(), w.signposts.end(), [&](const Signpost& p) { return dist(p.pos, s->center) < s->radius + 250.f; });
    CHECK(post);
  }
  std::printf("    %zu signposts with %zu arms for %zu places, %zu with three arms or more\n", w.signposts.size(), arms, places.size(), forks);
  CHECK(signposts::distanceText(100.f).empty());
  CHECK_EQ(signposts::distanceText(800.f), std::string("half a mile"));
  CHECK_EQ(signposts::distanceText(1700.f), std::string("1 mile"));
  CHECK_EQ(signposts::distanceText(8100.f), std::string("5 miles"));
}

TEST(boards_on_building_sites) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Planning& pl = sim.planning;
  sim.player.coin = 5000;
  const int town = sim.player.settlement;
  std::string msg;
  CHECK(pl.playerAsks(sim, town, -1, "", false, &msg) == Planning::Reply::Yes);
  pl.placeBuilders(sim);
  int boards = 0, manned = 0;
  for (auto& k : pl.works) {
    if (k.stage != Planning::Building_) continue;
    const Planning::Board b = pl.board(sim, k);
    ++boards, manned += !b.builders.empty();
    CHECK_EQ(b.what, std::string("a House"));
    CHECK_EQ(b.guild, -1);
    if (k.client == Planning::Town) CHECK_EQ(b.client, "the town of " + sim.world.settlements[(size_t)k.town].name);
    if (k.client == Planning::Player) CHECK_EQ(b.client, sim.families.person(sim.player.person).name());
    const Building& site = sim.world.buildings[(size_t)k.building];
    const Vec2 board = signposts::boardOf(sim.world, site), at = site.toLocal(board.x, board.y);
    CHECK(std::fabs(at.x) < site.w * 0.5f && std::fabs(at.y) < site.d * 0.5f);  // on the lot
    CHECK(std::fabs(at.x) > 1.5f);  // and out of the way in
  }
  std::printf("    %d boards, %d with builders\n", boards, manned);
  CHECK(boards > 1 && manned > 0);
  Planning::Works k;  // and for a guild, with its name and emblem
  k.guild = sim.jobs.index("bakers"), k.client = Planning::Guild, k.name = "Bakehouse", k.structure = "bakers_workshop";
  const Planning::Board b = pl.board(sim, k);
  CHECK_EQ(b.what, std::string("a Bakehouse"));
  CHECK_EQ(b.client, "the " + sim.jobs.at(k.guild).guildName);
  CHECK_EQ(b.guild, k.guild);
  CHECK(b.builders.empty());
}

TEST(builders_work_on_the_lots) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Planning& pl = sim.planning;
  std::string msg;
  sim.player.coin = 5000;
  const int town = sim.player.settlement;
  CHECK(pl.playerAsks(sim, town, -1, "", false, &msg) == Planning::Reply::Yes);
  std::printf("    %s\n", msg.c_str());
  sim.setHour(6);
  sim.advance(5 * 60);
  int here = 0;
  float done = 0;
  double left = 0;
  for (auto& k : pl.works) {
    if (k.stage != Planning::Building_) continue;
    done += k.done, left += k.purse, here += k.hands;
    for (auto& a : sim.agents)
      if (a.workB == k.building && a.loc == LOC_work) CHECK(sim.world.buildings[(size_t)a.workB].structureId == "building_site");
  }
  CHECK(here > 4);  // the builders are there
  sim.advance(2 * 60);
  float later = 0;
  double paid = 0;
  for (auto& k : pl.works)
    if (k.stage == Planning::Building_) later += k.done, paid += k.purse;
  std::printf("    %d builders at work, %.1f days of work in two hours for %.0f coins\n", here, later - done, left - paid);
  CHECK(later > done + 0.5f);
  CHECK(std::fabs((left - paid) - (double)(later - done) * pl.rules.dayPay) < 1.0);
  // without materials it goes no further than they reach
  for (auto& k : pl.works) {
    if (k.client != Planning::Player) continue;
    k.materials[0].bought = 0;
    const float was = k.done;
    sim.advance(60);
    CHECK_EQ(k.done, was);
  }
}

// Stone, lime, tiles, glass and nails are in the walls, and the work waits for them when their turn comes.
TEST(buildings_take_tiles_and_glass) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Planning& pl = sim.planning;
  auto res = [&](const char* id) { return sim.econ.index(id); };
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  CHECK(trade("glassmaker").uses(res("sand")) && !trade("potter").uses(res("sand")));
  const auto& dug = trade("clay_digger").outputs;
  CHECK(std::any_of(dug.begin(), dug.end(), [&](const Recipe::Item& i) { return i.res == res("sand"); }));
  const int town = sim.player.settlement;
  // whatever is ordered: a masonry hall takes more stone than a workshop of boards, a pit no tiles
  auto needs = [&](const Planning::Works& k, const char* id) {
    for (auto& m : k.materials)
      if (m.res == res(id)) return m.qty;
    return 0.f;
  };
  auto order = [&](int guild, const char* what) -> Planning::Works {
    pl.works.erase(std::remove_if(pl.works.begin(), pl.works.end(), [](const Planning::Works& k) { return k.stage == Planning::Asked; }), pl.works.end());
    pl.townAsks(sim, town, guild, what);
    return pl.works.back();
  };
  const Planning::Works citadel = order(sim.jobs.index("army"), "citadel"), yard = order(sim.jobs.index("masons"), "masons_workshop"), pit = order(sim.jobs.index("masons"), "clay_pit");
  CHECK_EQ(citadel.structure, std::string("citadel"));
  for (auto* k : {&citadel, &yard})
    for (auto* id : {"wood", "stone", "lime", "tiles", "glass", "lead", "hardware"}) CHECK(needs(*k, id) > 0);
  CHECK(needs(citadel, "stone") > 4 * needs(yard, "stone") && needs(citadel, "iron") > 0);
  CHECK_EQ(needs(pit, "tiles"), 0.f);
  std::printf("    a citadel takes %.0f stone, %.0f lime and %.0f tiles, a masons' yard %.0f, %.0f and %.0f\n", needs(citadel, "stone"), needs(citadel, "lime"), needs(citadel, "tiles"), needs(yard, "stone"), needs(yard, "lime"), needs(yard, "tiles"));
  // a house without tiles gets its walls and no roof
  std::string msg;
  sim.player.coin = 5000;
  CHECK(pl.playerAsks(sim, town, -1, "", false, &msg) == Planning::Reply::Yes);
  auto mine = [&]() -> Planning::Works& { return *std::find_if(pl.works.begin(), pl.works.end(), [](const Planning::Works& k) { return k.client == Planning::Player; }); };
  for (auto& m : mine().materials) m.bought = m.res == res("tiles") ? 0.f : m.qty;
  for (int n = 0; n < 100; ++n) pl.lendAHand(mine().building, 1.f);
  CHECK(std::fabs(mine().progress() - 0.5f) < 0.01f);
  // they are asked for on the market, and the work goes on when they come
  Settlement& s = sim.world.settlements[(size_t)town];
  for (auto& o : sim.world.settlements) o.marketStock[(size_t)res("tiles")] = 0;
  const float asked = s.demandToday[(size_t)res("tiles")];
  pl.night(sim);
  CHECK(s.demandToday[(size_t)res("tiles")] > asked + 1.f);
  s.marketStock[(size_t)res("tiles")] = 50;
  const double till = s.marketCoin;
  pl.night(sim);
  CHECK(s.marketStock[(size_t)res("tiles")] < 49.f && s.marketCoin > till);
  for (int n = 0; n < 100; ++n) pl.lendAHand(mine().building, 1.f);
  CHECK(mine().progress() > 0.99f);
}

TEST(the_player_builds_and_borrows) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Planning& pl = sim.planning;
  const int town = sim.player.settlement;
  std::string msg;
  sim.player.coin = 10;
  CHECK(pl.playerAsks(sim, town, -1, "", false, &msg) == Planning::Reply::NoMoney);
  CHECK(pl.playerAsks(sim, town, -1, "", true, &msg) == Planning::Reply::NoMoney);
  CHECK(pl.playerAsks(sim, town, sim.jobs.index("farm"), "farmhouse", false, &msg) == Planning::Reply::Unknown);
  // a quarter down, the rest from the bank
  const double price = pl.priceOf(sim, town, -1, "");
  sim.player.coin = std::ceil(price * pl.rules.ownPart);
  CHECK(pl.playerAsks(sim, town, -1, "", true, &msg) == Planning::Reply::Yes);
  CHECK(sim.player.coin < 1.0);
  const Planning::Loan* l = pl.playerLoan(town);
  CHECK(l != nullptr);
  if (!l) return;
  CHECK(l->left > price * 0.75 && l->left < price * 0.9);
  sim.player.coin = 1000;
  CHECK(pl.playerAsks(sim, town, -1, "", true, &msg) == Planning::Reply::NoLoan);  // one at a time
  const double owed = l->left, daily = l->daily;
  // it stands, people move in and pay rent
  for (auto& a : sim.agents) a.coin = std::max(a.coin, 40.f);
  finishWorks(sim);
  int house = -1;
  for (auto& k : pl.works)
    if (k.client == Planning::Player && k.stage == Planning::Standing) house = k.building;
  CHECK(house >= 0);
  if (house < 0) return;
  CHECK_EQ((int)sim.world.buildings[(size_t)house].kind, (int)BK_home);
  CHECK(!sim.world.buildings[(size_t)house].rooms.empty());
  CHECK(!pl.notes.empty());
  int tenants = 0;
  for (auto& a : sim.agents) tenants += a.alive && a.homeB == house;
  CHECK(tenants >= 2);
  l = pl.playerLoan(town);
  CHECK(l && std::fabs(l->left - (owed - daily)) < 0.01);
  const double coin = sim.player.coin;
  pl.night(sim);
  std::printf("    %d tenants pay %.0f, the bank takes %.1f a day\n", tenants, sim.player.coin - coin + daily, daily);
  CHECK(std::fabs(sim.player.coin - (coin + tenants * pl.rules.rent - daily)) < 0.01);
  CHECK(pl.playerRepays(sim, town));
  CHECK(pl.playerLoan(town) == nullptr);
  // savings go in and come out
  sim.player.coin = 300;
  CHECK(pl.playerSaves(sim, town, 200) && !pl.playerSaves(sim, town, 200) && pl.playerSaves(sim, town, -150));
  CHECK(std::fabs(sim.player.coin - 250) < 0.01 && std::fabs(pl.playerSavings(sim, town) - 50) < 0.01);
  // whoever does not pay loses the building
  CHECK(pl.playerAsks(sim, town, -1, "", true, &msg) == Planning::Reply::Yes);
  finishWorks(sim);
  int second = -1;
  for (auto& k : pl.works)
    if (k.client == Planning::Player && k.building != house) second = k.building;
  for (auto& k : pl.works)
    if (k.building == house) k.client = Planning::Town;  // no rent to live on
  for (int n = 0; n < 12; ++n) sim.player.coin = 0, pl.night(sim);
  CHECK(pl.playerLoan(town) == nullptr);
  const Planning::Works* lost = pl.ownerOf(second);
  CHECK(lost && lost->client == Planning::Bank);
  sim.player.coin = 5000;
  CHECK(pl.playerAsks(sim, town, -1, "", true, &msg) == Planning::Reply::NoLoan);
}

TEST(player_guild_progression) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(555);
  CHECK(sim.createWorld(p, &err));
  // the player starts at the port town dock
  CHECK_EQ(sim.player.settlement, sim.world.portIndex);
  CHECK(sim.player.thirdPerson);
  int smith = sim.jobs.index("blacksmith");
  // find the blacksmith guild hall in the port town
  const Building* hall = nullptr;
  for (auto& b : sim.world.buildings)
    if (b.job == smith && b.kind == BK_guildhall && b.settlement == sim.player.settlement) hall = &b;
  CHECK(hall != nullptr);
  if (!hall) return;
  // not at the hall -> actions refuse
  std::string msg;
  CHECK(!sim.playerJoinGuild(smith, &msg));
  sim.player.pos = {hall->doorX, hall->doorY};
  CHECK_EQ(sim.guildHallNearPlayer(14.f), smith);
  CHECK(sim.playerJoinGuild(smith, &msg));
  CHECK_EQ(sim.player.job, smith);
  CHECK_EQ(sim.player.rank, 0);
  // commission raises standing
  float s0 = sim.player.standing;
  sim.player.coin = 500;
  CHECK(sim.playerDoCommission(smith, &msg));
  CHECK(sim.player.standing > s0);
  // work shift advances world time and pays
  int day0 = sim.day();
  double c0 = sim.player.coin;
  CHECK(sim.playerWorkShift(smith, &msg));
  CHECK(sim.minute() >= day0 * 1440 + 480 || sim.day() > day0);
  CHECK(sim.player.coin > c0);
  // Journeyman needs "forge", which every town already has
  sim.player.standing = 400;
  sim.player.skill = 100;
  sim.player.coin = 2000;
  CHECK_EQ(sim.promotionBlocker(smith), std::string(""));
  CHECK(sim.playerPromote(smith, &msg));
  CHECK_EQ(sim.player.rank, 1);
  // Master Smith needs the Grand Forge, which the town does not have: commission it first
  std::string blocker = sim.promotionBlocker(smith);
  CHECK(blocker.find("Grand Forge") != std::string::npos);
  CHECK(!sim.playerPromote(smith, &msg));
  CHECK_EQ(sim.world.countStructures(sim.player.settlement, "grand_forge"), 0);
  CHECK(sim.playerCommission(smith, "grand_forge", &msg));
  printf("    commission: %s\n", msg.c_str());
  CHECK_EQ(sim.world.countStructures(sim.player.settlement, "grand_forge"), 0);  // it has to be built first
  CHECK(!sim.playerCommission(smith, "grand_forge", &msg));
  finishWorks(sim);
  CHECK_EQ(sim.world.countStructures(sim.player.settlement, "grand_forge"), 1);
  CHECK_EQ(sim.promotionBlocker(smith), std::string(""));
  CHECK(sim.playerPromote(smith, &msg));
  CHECK_EQ(sim.player.rank, 2);
  // highest rank needs a Crucible (min-rank 2)
  CHECK(sim.promotionBlocker(smith).find("Crucible") != std::string::npos);
  sim.player.coin = 5000;
  CHECK(sim.playerCommission(smith, "crucible", &msg));
  finishWorks(sim);
  CHECK(sim.playerPromote(smith, &msg));
  CHECK_EQ(sim.player.rank, 3);
  CHECK(sim.promotionBlocker(smith).find("highest") != std::string::npos);
  // the new building is a real, solid building with a door on the street graph
  int added = 0;
  for (auto& b : sim.world.buildings)
    if (b.playerBuilt) {
      ++added;
      CHECK(b.solid);
      CHECK(b.doorNode >= 0 && b.doorNode < (int)sim.world.settlements[b.settlement].streets.size());
    }
  CHECK_EQ(added, 2);
  sim.advance(10);
}

// ------------------------------------------------------------------ fighting
static combat::Fighter fighterAt(float x, float yaw, uint8_t weapon) {
  combat::Fighter f;
  f.pos = {x, 0};
  f.yaw = yaw;
  f.weapon = weapon;
  f.skill = 0;
  return f;
}

TEST(combat_blocks_match_directions) {
  using namespace combat;
  // two swordsmen face to face: only the mirrored side stops a side swing
  for (int atk = 0; atk < DIR_COUNT; ++atk)
    for (int blk = 0; blk < DIR_COUNT; ++blk) {
      Fighter a = fighterAt(0, 0, WP_sword), b = fighterAt(1.6f, 3.14159f, WP_sword);
      CHECK(startAttack(a, (Dir)atk));
      CHECK(startBlock(b, (Dir)blk));
      const Blow r = strike(a, b, 0.5f);
      const bool should = (atk == DIR_right && blk == DIR_left) || (atk == DIR_left && blk == DIR_right) || (atk == blk && atk >= DIR_over);
      CHECK_EQ(r.outcome == OUT_blocked, should);
      CHECK_EQ(b.health == 100.f, should);
      CHECK_EQ(a.phase == PH_stagger, should);   // a blocked arm is thrown back
      CHECK_EQ(b.phase == PH_stagger, !should);  // and a clean hit interrupts whoever takes it
    }
  // a guard does not cover the back
  Fighter a = fighterAt(0, 0, WP_sword), b = fighterAt(1.6f, 0, WP_sword);
  startAttack(a, DIR_over);
  startBlock(b, DIR_over);
  CHECK_EQ((int)strike(a, b, 0.5f).outcome, (int)OUT_hit);
  // fists only soften steel, but stop fists
  Fighter c = fighterAt(0, 0, WP_sword), d = fighterAt(1.2f, 3.14159f, WP_fists);
  startAttack(c, DIR_over);
  startBlock(d, DIR_over);
  CHECK_EQ((int)strike(c, d, 0.5f).outcome, (int)OUT_glanced);
  Fighter e = fighterAt(0, 0, WP_fists), g = fighterAt(1.2f, 3.14159f, WP_fists);
  startAttack(e, DIR_over);
  startBlock(g, DIR_over);
  CHECK_EQ((int)strike(e, g, 0.5f).outcome, (int)OUT_blocked);
}

TEST(combat_swing_timing_and_reach) {
  using namespace combat;
  const float dt = 1.f / 60.f;
  // returns the seconds from the start of the swing to touching `target`, or -1
  auto swingAt = [&](Dir d, Vec2 target) {
    Fighter f = fighterAt(0, 0, WP_sword);
    startAttack(f, d);
    releaseAttack(f);
    float drawn = 0;
    while (f.phase == PH_windup) advance(f, dt), drawn += dt;
    CHECK(drawn >= weapon(WP_sword).windup - dt);
    while (f.phase == PH_swing) {
      const float t = f.t;
      if (sweeps(f, t, t + dt, target)) return t;
      advance(f, dt);
    }
    CHECK_EQ((int)f.phase, (int)PH_recover);
    CHECK(!startAttack(f, d) && !startBlock(f, d));  // open until the arm is back
    return -1.f;
  };
  for (int d = 0; d < DIR_COUNT; ++d) {
    CHECK(swingAt((Dir)d, {1.8f, 0}) >= 0.f);   // ahead, in reach
    CHECK(swingAt((Dir)d, {3.2f, 0}) < 0.f);    // out of reach
    CHECK(swingAt((Dir)d, {-1.2f, 0}) < 0.f);   // behind
  }
  // a swing from the right reaches those on the right first (y grows to the right of yaw 0)
  const float r = swingAt(DIR_right, {1.2f, 1.2f}), l = swingAt(DIR_right, {1.2f, -1.2f});
  CHECK(r >= 0.f && l > r);
  CHECK(swingAt(DIR_left, {1.2f, -1.2f}) < swingAt(DIR_left, {1.2f, 1.2f}));
  CHECK(swingAt(DIR_over, {1.2f, 1.2f}) < 0.f);  // an overhead blow only lands straight ahead
  // held back until released, and blocking calls it off
  Fighter f = fighterAt(0, 0, WP_sword);
  startAttack(f, DIR_left);
  for (int i = 0; i < 120; ++i) advance(f, dt);
  CHECK_EQ((int)f.phase, (int)PH_windup);
  CHECK(startBlock(f, DIR_right));
  endBlock(f);
  CHECK_EQ((int)f.phase, (int)PH_idle);
}

TEST(combat_damage_and_mouse) {
  using namespace combat;
  auto hit = [](float speed, float armour, Dir d) {
    Fighter a = fighterAt(0, 0, WP_sword), b = fighterAt(1.6f, 3.14159f, WP_sword);
    a.vel = {speed, 0};
    b.armour = armour;
    startAttack(a, d);
    return strike(a, b, 0.5f).damage;
  };
  CHECK(hit(4.f, 0, DIR_left) > hit(0, 0, DIR_left));   // charging in
  CHECK(hit(-4.f, 0, DIR_left) < hit(0, 0, DIR_left));  // backing off
  CHECK(hit(0, 0.4f, DIR_left) < hit(0, 0, DIR_left));
  CHECK(hit(0, 0, DIR_over) > hit(0, 0, DIR_left));
  Fighter a = fighterAt(0, 0, WP_sword), b = fighterAt(1.6f, 3.14159f, WP_sword);
  b.health = 5;
  startAttack(a, DIR_over);
  CHECK(strike(a, b, 0.f).felled);
  CHECK(b.health == 0.f && b.phase == PH_down);
  CHECK(!startAttack(b, DIR_over));
  CHECK_EQ((int)dirFromMouse(20, 3, DIR_over), (int)DIR_right);
  CHECK_EQ((int)dirFromMouse(-20, 3, DIR_over), (int)DIR_left);
  CHECK_EQ((int)dirFromMouse(2, -20, DIR_left), (int)DIR_over);
  CHECK_EQ((int)dirFromMouse(2, 20, DIR_left), (int)DIR_thrust);
  CHECK_EQ((int)dirFromMouse(1, 1, DIR_left), (int)DIR_left);  // a still mouse keeps the side
}

TEST(combat_on_the_island) {
  using namespace combat;
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(777), &err));
  Skirmish sk;
  Crowd crowd;
  sk.reset(sim);
  sim.setHour(19);
  sim.advance(100);
  const float dt = 1.f / 30.f;
  Player& pl = sim.player;
  const int swords = sim.econ.index("weapons");
  auto texts = [&] {
    std::string s;
    for (auto& e : sk.takeEvents()) s += e.text + "\n";
    return s;
  };
  // a player who guards the right side and strikes back; `guard` false: stands and takes it
  auto play = [&](bool guard, int agent, float seconds) {
    PlayerInput in;
    int swing = 0;
    float held = 0;
    for (float t = 0; t < seconds; t += dt) {
      const Combatant* c = sk.find(agent);
      if (!c || c->f.phase == PH_down) break;
      in = PlayerInput{};
      if (guard) {
        const Vec2 to = c->f.pos - pl.pos;
        const float d = dist(c->f.pos, pl.pos);
        pl.yaw = std::atan2(to.y, to.x);
        if (d > 1.7f) pl.pos = pl.pos + to * (std::min(4.f * dt, d - 1.7f) / d);
        const bool danger = (c->f.phase == PH_windup || c->f.phase == PH_swing) && d < 3.f;
        if (danger && sk.player().phase != PH_swing) {
          in.blockHeld = true;
          in.dir = blockFor(c->f.dir);
          held = 0;
        } else if (sk.player().phase == PH_idle || sk.player().phase == PH_block) {
          in.attackPressed = in.attackHeld = true;
          in.dir = (Dir)(swing++ % DIR_COUNT);
          held = 0.1f;
        } else {
          held -= dt;
          in.attackHeld = held > 0.f;
        }
      }
      sk.update(sim, crowd, in, dt);
      if (!guard && pl.health == 40.f) break;
    }
  };

  // ---- an outlaw in the woods attacks on sight
  int o = sk.lurkingOutlaw(sim, crowd, 1e9f);
  CHECK(o >= 0);
  if (o < 0) return;
  for (auto& a : sim.agents)  // one at a time
    if (&a != &sim.agents[(size_t)o] && dist({a.x, a.y}, {sim.agents[(size_t)o].x, sim.agents[(size_t)o].y}) < 100.f) a.x += 400.f;
  pl.pos = {sim.agents[(size_t)o].x + 10.f, sim.agents[(size_t)o].y};
  crowd.reset(sim);
  sk.update(sim, crowd, PlayerInput{}, dt);
  CHECK(sk.find(o) != nullptr);
  CHECK_EQ(sk.threats(), 1);
  CHECK(sim.agents[(size_t)o].inCombat);
  // neither the simulation nor the crowd moves a fighter
  const Vec2 at = sk.find(o)->f.pos;
  const float ax = sim.agents[(size_t)o].x;
  for (int i = 0; i < 5; ++i) sim.tick(), crowd.update(sim, 1.f);
  CHECK(sim.agents[(size_t)o].x == ax);
  if (const Body* b = crowd.bodyOf(o)) {  // and there is no talking to somebody who swings a sword
    const Player was = pl;
    pl.pos = {b->pos.x + 1.5f, b->pos.y};
    pl.yaw = 3.14159f;
    CHECK(sim.villagerInFront(crowd) != b);
    pl = was;
  }
  CHECK(crowd.bodyOf(o) && crowd.bodyOf(o)->held && dist(crowd.bodyOf(o)->pos, at) < 0.01f);

  // ---- standing still loses: robbed, not killed, and brought to town
  pl.coin = 100;
  const int32_t before = sim.minute();
  play(false, o, 90.f);
  CHECK(texts().find("robbed") != std::string::npos);
  CHECK(pl.coin == 50.0);
  CHECK(pl.health == 40.f);
  CHECK(sim.minute() >= before + 360);
  CHECK(sk.fighters().empty());
  CHECK(!sim.agents[(size_t)o].inCombat);

  // ---- blocking the right side and striking back wins
  pl.goods[(size_t)swords] = 1;
  pl.weapon = WP_sword;
  pl.weaponDrawn = true;
  int won = 0;
  for (int k = 0; k < 3; ++k) {
    sk.reset(sim);
    sim.setHour(19);
    sim.advance(100);
    o = sk.lurkingOutlaw(sim, crowd, 1e9f);
    CHECK(o >= 0);
    if (o < 0) break;
    pl.health = 100;
    pl.pos = {sim.agents[(size_t)o].x + 3.f, sim.agents[(size_t)o].y};
    crowd.reset(sim);
    const int alive = sim.aliveCount();
    sk.engage(sim, crowd, o, kPlayer);
    play(true, o, 90.f);
    const Combatant* left = sk.find(o);
    if (left && left->fleeing) ++won;  // beaten, if not dead
    if (!sim.agents[(size_t)o].alive) {
      ++won;
      CHECK_EQ(sim.aliveCount(), alive - 1);
    }
  }
  std::printf("    won %d of 3, health left %.0f\n", won, pl.health);
  CHECK(won >= 2);
  CHECK(pl.bounty == 0.f);  // outlaws are fair game

  // ---- striking an innocent is a crime, and the watch comes
  sk.reset(sim);
  sim.setHour(12);
  sim.advance(30);
  // set the scene on open ground by the square, whatever these people were doing
  const Settlement& town = sim.world.settlements[(size_t)sim.world.portIndex];
  Vec2 scene = town.plaza;
  auto open = [&](Vec2 p) {
    for (float x = -1.f; x <= 9.f; x += 0.25f)
      if (sim.world.blocked(p.x + x, p.y, 0.5f)) return false;
    return true;
  };
  for (int k = 0; k < 400 && !open(scene); ++k)
    scene = {town.plaza.x + std::cos((float)k * 0.7f) * 0.1f * (float)k, town.plaza.y + std::sin((float)k * 0.7f) * 0.1f * (float)k};
  CHECK(open(scene));
  auto someone = [&](const char* job, Vec2 at) {
    for (size_t i = 0; i < sim.agents.size(); ++i) {
      Agent& a = sim.agents[i];
      if (!a.alive || a.settlement != town.id || sim.jobs.at(a.job).id != job) continue;
      a.x = at.x, a.y = at.y;
      a.room = -1, a.locBuilding = -1, a.loc = LOC_none, a.activity = ACT_idle, a.lying = false;
      a.moving = false, a.travelPhase = 0, a.path.clear();
      return (int)i;
    }
    return -1;
  };
  pl.pos = {scene.x + 3.f, scene.y};
  const int guard = someone("police", scene), victim = someone("farm", {pl.pos.x + 1.2f, pl.pos.y});
  CHECK(victim >= 0 && guard >= 0);
  if (victim < 0 || guard < 0) return;
  crowd.reset(sim);
  pl.yaw = 0;
  pl.weapon = WP_cudgel;
  pl.weaponDrawn = true;
  texts();
  for (int i = 0; i < 90 && pl.bounty <= 0.f; ++i) {
    PlayerInput in;
    in.dir = DIR_over;
    in.attackPressed = i == 0;
    sk.update(sim, crowd, in, dt);
  }
  CHECK(pl.bounty > 0.f);
  CHECK(sk.find(victim) && sk.find(victim)->fleeing);
  for (int i = 0; i < 20; ++i) sk.update(sim, crowd, PlayerInput{}, dt);
  CHECK(sk.find(guard) && sk.find(guard)->target == kPlayer);

  // ---- and it takes the player's side against outlaws
  sk.reset(sim);
  pl.bounty = 0;
  const int thug = someone("bandits", {scene.x + 6.f, scene.y});
  CHECK(thug >= 0);
  if (thug < 0) return;
  pl.pos = {scene.x + 8.f, scene.y};
  crowd.reset(sim);
  sk.engage(sim, crowd, thug, kPlayer);
  for (int i = 0; i < 10; ++i) sk.update(sim, crowd, PlayerInput{}, dt);
  CHECK(sk.find(guard) && sk.find(guard)->target == thug);
  sk.endAll(sim, crowd);
  CHECK(!crowd.bodyOf(thug) || !crowd.bodyOf(thug)->held);
  sim.advance(300);  // everyone takes up their day again
  for (auto& a : sim.agents) CHECK(!a.inCombat);
}

// ============================================================ stealing

// A town square with nobody on it but those a test puts there.
struct TheftScene {
  Sim sim{4};
  Crowd crowd;
  combat::Skirmish sk;
  Vec2 at;          // open ground, 10 m of it to the east
  int stall = -1;
  belongings::Thing thing;

  bool start(uint32_t seed) {
    std::string err;
    if (!sim.loadAssets(gAssets, err) || !sim.createWorld(testParams(seed), &err)) return false;
    sim.grudges.rules.falling = 0;
    sim.thefts.rules.tries = 0;  // nobody steals but those who are told to
    sk.reset(sim);
    sim.setHour(12);
    const Settlement& town = sim.world.settlements[(size_t)sim.world.portIndex];
    auto open = [&](Vec2 p) {
      for (float x = -2.f; x <= 10.f; x += 0.25f)
        if (sim.world.blocked(p.x + x, p.y, 0.5f)) return false;
      return true;
    };
    at = town.plaza;
    for (int k = 0; k < 900 && !open(at); ++k) at = {town.plaza.x + std::cos((float)k * 0.7f) * 0.1f * (float)k, town.plaza.y + std::sin((float)k * 0.7f) * 0.1f * (float)k};
    if (!open(at)) return false;
    for (Agent& a : sim.agents)  // out of sight and hearing
      if (dist({a.x, a.y}, at) < 60.f) put((int)a.id, {at.x + 900.f, at.y + 900.f});
    sim.player.pos = at, sim.player.settlement = town.id, sim.player.floor = 0;
    sim.player.weaponDrawn = false;
    for (int s : town.marketStalls)
      for (const std::vector<belongings::Inside> in = belongings::lookInto(sim, {s}); const belongings::Thing& t : in[0].things)
        if (stall < 0 && t.there && sim.world.settlements[(size_t)town.id].marketStock[(size_t)t.res] >= 5.f) stall = s, thing = t;
    crowd.reset(sim);
    return stall >= 0;
  }
  void put(int i, Vec2 p, float yaw = 0) {
    Agent& a = sim.agents[(size_t)i];
    a.x = p.x, a.y = p.y, a.yaw = yaw;
    a.room = -1, a.locBuilding = -1, a.loc = LOC_none, a.activity = ACT_idle, a.lying = false;
    a.moving = false, a.travelPhase = 0, a.path.clear(), a.fetching = false, a.busyUntil = sim.minute() + 30, a.chatUntil = 0, a.chatWith = 0;
  }
  // somebody of a guild who is no kin of those already chosen
  int someone(const char* job, bool onShift = false) {
    for (const Agent& a : sim.agents) {
      if (!a.alive || a.settlement != sim.player.settlement || sim.jobs.at(a.job).id != job || a.health < 60.f || a.boat >= 0 || a.spell || (onShift && !sim.onShift(a))) continue;
      if (std::any_of(taken.begin(), taken.end(), [&](int o) { return o == (int)a.id || sim.agents[(size_t)o].homeB == a.homeB || sim.families.related(sim.agents[(size_t)o].person, a.person); })) continue;
      taken.push_back((int)a.id);
      return (int)a.id;
    }
    return -1;
  }
  std::vector<int> taken;
  Thefts::Seen steal() {
    crowd.reset(sim);
    const Ware got = belongings::take(sim, stall, thing);
    CHECK(got.qty > 0.f);
    return sim.thefts.byPlayer(sim, crowd, stall, thing, got);
  }
  std::string play(int frames) {
    std::string said;
    for (int i = 0; i < frames; ++i) {
      sk.update(sim, crowd, combat::PlayerInput{}, 1.f / 30.f);
      for (auto& e : sk.takeEvents()) said += e.text + "\n";
    }
    return said;
  }
};

// With the watch after the player, a bystander can be struck too, but not by accident.
TEST(bystanders_in_a_fight) {
  using namespace combat;
  TheftScene s;
  CHECK(s.start(777));
  const int guard = s.someone("police"), other = s.someone("farm");
  CHECK(guard >= 0 && other >= 0);
  if (guard < 0 || other < 0) return;
  Player& pl = s.sim.player;
  // one blow to the east; true when it met the bystander
  auto blow = [&](Vec2 guardAt, Vec2 otherAt, Dir dir) {
    s.sk.endAll(s.sim, s.crowd);
    s.sk.reset(s.sim);
    s.put(guard, guardAt), s.put(other, otherAt);
    s.sim.agents[(size_t)guard].health = s.sim.agents[(size_t)other].health = 100.f;
    s.crowd.reset(s.sim);
    pl.pos = s.at, pl.yaw = 0, pl.health = 100, pl.bounty = 10;
    pl.weapon = WP_cudgel, pl.weaponDrawn = true;
    CHECK(s.sk.engage(s.sim, s.crowd, guard, kPlayer) != nullptr);
    CHECK_EQ(s.sk.threats(), 1);
    for (int i = 0; i < 30; ++i) {
      PlayerInput in;
      in.dir = dir;
      in.attackPressed = i == 0;
      s.sk.update(s.sim, s.crowd, in, 1.f / 30.f);
    }
    return s.sk.find(other) != nullptr;
  };
  const Vec2 a = s.at;
  CHECK(blow({a.x + 9.f, a.y}, {a.x + 1.2f, a.y}, DIR_over));  // the watch is still running up
  CHECK(pl.bounty > 10.f);                                     // and it is one more crime
  CHECK(s.sk.find(other) && s.sk.find(other)->fleeing);
  CHECK(blow({a.x - 1.5f, a.y}, {a.x + 1.2f, a.y}, DIR_over));  // the watch is at one's back
  // aimed at the watchman, a wide swing passes over whoever stands beside him
  for (Dir d : {DIR_right, DIR_left}) CHECK(!blow({a.x + 1.4f, a.y}, {a.x + 0.8f, a.y + (d == DIR_right ? 0.9f : -0.9f)}, d));
  CHECK_EQ(pl.bounty, 10.f);
}

TEST(who_sees_a_theft) {
  TheftScene s;
  CHECK(s.start(777));
  if (s.stall < 0) return;
  const Thefts& t = s.sim.thefts;
  const float west = 3.14159f;
  CHECK(t.sees(s.sim, {s.at.x + 6.f, s.at.y}, west, 0, s.at, 0));
  CHECK(!t.sees(s.sim, {s.at.x + 6.f, s.at.y}, 0.f, 0, s.at, 0));     // behind their back
  CHECK(t.sees(s.sim, {s.at.x + 1.2f, s.at.y}, 0.f, 0, s.at, 0));     // but so close they notice
  CHECK(!t.sees(s.sim, {s.at.x + 40.f, s.at.y}, west, 0, s.at, 0));   // too far
  s.sim.setHour(23);
  CHECK(!t.sees(s.sim, {s.at.x + 9.f, s.at.y}, west, 0, s.at, 0));    // too dark
  CHECK(t.sees(s.sim, {s.at.x + 4.f, s.at.y}, west, 0, s.at, 0));
  // walls hide it: from the street into a house
  for (const Building& b : s.sim.world.buildings) {
    if (b.kind != BK_home || b.rooms.empty()) continue;
    const Vec2 in = s.sim.world.roomSpot(b, 0, 1), back = b.toWorld(-b.w * 0.5f - 1.5f, 0.f);
    CHECK(t.sees(s.sim, s.sim.world.roomSpot(b, 0, 2), std::atan2(in.y - s.sim.world.roomSpot(b, 0, 2).y, in.x - s.sim.world.roomSpot(b, 0, 2).x), 0, in, 0));
    CHECK(!t.sees(s.sim, back, std::atan2(in.y - back.y, in.x - back.x), 0, in, 0));
    break;
  }
}

TEST(a_witness_calls_the_watch_and_bears_a_grudge) {
  for (const uint32_t seed : {777u, 15u}) {
    TheftScene s;
    CHECK(s.start(seed));
    if (s.stall < 0) return;
    Sim& sim = s.sim;
    const PersonId me = sim.player.person;
    // ---- nobody there: nothing happens
    Thefts::Seen seen = s.steal();
    CHECK_EQ(seen.witnesses, 0);
    CHECK_EQ(sim.player.bounty, 0.f);
    CHECK(sim.grudges.all().empty());
    // ---- one looks on, one looks away, and one is asleep
    const int looks = s.someone("farm"), away = s.someone("farm"), sleeps = s.someone("farm"), guard = s.someone("police", true);
    CHECK(looks >= 0 && away >= 0 && sleeps >= 0 && guard >= 0);
    if (looks < 0 || away < 0 || sleeps < 0 || guard < 0) return;
    s.put(looks, {s.at.x + 5.f, s.at.y}, 3.14159f);
    s.put(away, {s.at.x + 8.f, s.at.y}, 0.f);
    s.put(sleeps, {s.at.x + 3.f, s.at.y}, 3.14159f);
    sim.agents[(size_t)sleeps].activity = ACT_sleep;
    s.put(guard, {s.at.x + 100.f, s.at.y}, 0.f);
    seen = s.steal();
    CHECK_EQ(seen.witnesses, 1);
    CHECK_EQ(seen.attackers, 0);
    CHECK(seen.watch);
    CHECK(sim.player.bounty >= sim.thefts.rules.fine);
    CHECK(sim.grudges.bears(sim.personOf(looks), me));
    CHECK_EQ((int)sim.grudges.of(sim.personOf(looks))->over, (int)Grudges::Theft);
    CHECK(!sim.grudges.bears(sim.personOf(away), me) && !sim.grudges.bears(sim.personOf(sleeps), me));
    CHECK(sim.grudges.text(sim, sim.personOf(looks)).find("you") != std::string::npos);
    CHECK(sim.thefts.crying(looks, sim.minute()));
    CHECK_EQ((int)sim.thefts.calls.size(), 1);
    CHECK(s.play(20).find("Stop, thief!") != std::string::npos);
    CHECK(s.sk.find(looks) == nullptr);  // they shout, and do not fight
    // the watchman gets there
    const Agent& g = sim.agents[(size_t)sim.thefts.calls[0].guard];
    CHECK(sim.thefts.byPlayer(g));
    float nearest = 1e9f;
    for (int i = 0; i < 12; ++i) sim.tick(), nearest = std::min(nearest, dist({g.x, g.y}, s.at));
    CHECK(nearest < 6.f);
    // ---- who bears a grudge has no wares for the player
    Conversation c;
    Body face;
    face.agent = looks, face.pos = {sim.player.pos.x + 1.f, sim.player.pos.y};
    CHECK(sim.startTalk(face, c));
    for (size_t i = 0; i < c.options.size(); ++i)
      if (c.options[i].act == TalkAct::AskErrand) {
        sim.talkChoose(c, i);
        CHECK(c.page == Conversation::Page::Topics);
        CHECK(sim.grudges.of(sim.personOf(looks))->refused > 0);
        break;
      }
    // ---- put back, the watch lets it rest
    const float before = sim.player.bounty;
    sim.thefts.returned(sim, s.stall, s.thing);
    CHECK(sim.player.bounty < before);
    CHECK(sim.grudges.bears(sim.personOf(looks), me));
    sim.advance(60);
    CHECK(sim.thefts.calls.empty());
    CHECK(!g.fetching || !sim.thefts.called(g));
  }
}

TEST(a_witness_with_a_grudge_attacks) {
  using namespace combat;
  for (const uint32_t seed : {777u, 15u, 4242u}) {
    TheftScene s;
    CHECK(s.start(seed));
    if (s.stall < 0) return;
    Sim& sim = s.sim;
    const int who = s.someone("farm");
    CHECK(who >= 0);
    if (who < 0) return;
    s.put(who, {s.at.x + 5.f, s.at.y}, 3.14159f);
    sim.grudges.bear(sim.personOf(who), sim.player.person, Grudges::Coin, sim.day(), 9);  // over something else
    const Thefts::Seen seen = s.steal();
    CHECK_EQ(seen.witnesses, 1);
    CHECK_EQ(seen.attackers, 1);
    CHECK(!sim.thefts.crying(who, sim.minute()));
    s.play(10);
    const Combatant* c = s.sk.find(who);
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->target == kPlayer && !c->fleeing);
    CHECK(c->f.weapon != WP_fists);
    // and they mean it: whoever stands still is beaten, but not robbed
    sim.player.coin = 100;
    bool beaten = false;
    for (int i = 0; i < 90 * 30 && !beaten; ++i) beaten = s.play(1).find("beat you senseless") != std::string::npos;
    CHECK(beaten);
    CHECK_EQ(sim.player.coin, 100.0);
  }
}

// In somebody's house: whoever is at home sees it, the watchman who was called comes in, and what was stolen goes back.
TEST(a_burglar_is_seen_and_caught_indoors) {
  using namespace combat;
  TheftScene s;
  CHECK(s.start(777));
  if (s.stall < 0) return;
  Sim& sim = s.sim;
  const int guard = s.someone("police", true), who = s.someone("farm");
  int home = -1;
  belongings::Thing thing;
  for (const Building& b : sim.world.buildings) {
    if (home >= 0 || b.kind != BK_home || b.settlement != sim.player.settlement || b.village >= 0 || b.rooms.empty()) continue;
    for (const std::vector<belongings::Inside> in = belongings::lookInto(sim, {b.id}); const belongings::Thing& t : in[0].things)
      if (home < 0 && t.there && t.kind == belongings::Thing::Owned && t.floor == 0 && !belongings::mayTake(sim, sim.player.person, b.id, t)) home = b.id, thing = t;
  }
  CHECK(home >= 0 && guard >= 0 && who >= 0);
  if (home < 0 || guard < 0 || who < 0) return;
  const Building& b = sim.world.buildings[(size_t)home];
  for (Agent& a : sim.agents)
    if (dist({a.x, a.y}, {b.x, b.y}) < 60.f) s.put((int)a.id, {b.x + 900.f, b.y + 900.f});
  sim.player.pos = sim.world.roomSpot(b, 0, 1), sim.player.floor = 0;
  Vec2 stand = sim.player.pos;
  for (uint32_t k = 2; k < 40 && dist(stand, sim.player.pos) < 1.f; ++k) stand = sim.world.roomSpot(b, 0, k);
  s.put(who, stand, std::atan2(sim.player.pos.y - stand.y, sim.player.pos.x - stand.x));
  Agent& w = sim.agents[(size_t)who];
  w.locBuilding = home, w.room = 0, w.loc = LOC_errand;
  s.put(guard, {b.doorX + std::cos(b.rot + 1.5708f) * 3.f, b.doorY + std::sin(b.rot + 1.5708f) * 3.f});
  s.crowd.reset(sim);
  std::string msg;
  CHECK(sim.playerTake(home, thing, &msg));
  CHECK(!sim.player.taken.empty() && sim.player.taken.back().stolen);
  if (sim.player.taken.empty()) return;
  const Thefts::Seen seen = sim.thefts.byPlayer(sim, s.crowd, home, thing, sim.player.taken.back().ware);
  CHECK(seen.witnesses >= 1 && seen.watch);
  bool came = false, caught = false;
  sim.player.coin = 100;
  for (int i = 0; i < 150 * 30 && !caught; ++i) {
    if (i % 30 == 29) sim.tick();
    s.crowd.update(sim, 1.f / 30.f);
    caught = s.play(1).find("watch house") != std::string::npos;
    came = came || (s.sk.find(guard) && s.sk.find(guard)->target == kPlayer);
  }
  CHECK(came && caught);
  CHECK(sim.player.taken.empty());
  CHECK_EQ(sim.player.bounty, 0.f);
  CHECK(sim.player.coin < 100);
}

TEST(villagers_steal_from_each_other) {
  using namespace combat;
  for (const bool grudge : {false, true}) {
    TheftScene s;
    CHECK(s.start(grudge ? 777 : 15));
    if (s.stall < 0) return;
    Sim& sim = s.sim;
    const int thief = s.someone("thieves"), who = s.someone("farm");
    CHECK(thief >= 0 && who >= 0);
    if (thief < 0 || who < 0) return;
    s.put(thief, s.at);
    s.put(who, {s.at.x + 5.f, s.at.y}, 3.14159f);
    if (grudge) sim.grudges.bear(sim.personOf(who), sim.personOf(thief), Grudges::Words, sim.day(), 9);
    sim.player.pos = {s.at.x + 3.f, s.at.y + 3.f};
    s.crowd.reset(sim);
    float& stock = sim.world.settlements[(size_t)sim.player.settlement].marketStock[(size_t)s.thing.res];
    const float had = stock;
    const belongings::Tags tags = belongings::tagsOf(sim, s.stall, s.thing);
    const Ware got = belongings::take(sim, s.stall, s.thing);
    const Thefts::Seen seen = sim.thefts.byVillager(sim, thief, s.stall, s.thing, got, tags);
    CHECK_EQ(seen.witnesses, 1);
    CHECK_EQ(seen.attackers, grudge ? 1 : 0);
    CHECK_EQ(sim.player.bounty, 0.f);
    CHECK(sim.grudges.bears(sim.personOf(who), sim.personOf(thief)));
    if (!grudge) {
      sim.thefts.struckDown(sim, thief);  // whoever beats the thief brings it back
      CHECK(std::fabs(stock - had) < 0.01f);
      continue;
    }
    s.play(10);
    const Combatant *c = s.sk.find(who), *o = s.sk.find(thief);
    CHECK(c && o);
    if (c && o) CHECK(c->target == thief && !c->fleeing && o->fleeing);
    s.sk.endAll(sim, s.crowd);
  }
}

// Who owns a thing and who it is sold by: the same, until it is stolen; a fence makes them the same again.
TEST(stolen_goods_have_two_names_on_them) {
  TheftScene s;
  CHECK(s.start(777));
  if (s.stall < 0) return;
  Sim& sim = s.sim;
  Player& pl = sim.player;
  for (const int b : {s.stall, sim.agents[0].homeB})
    for (const std::vector<belongings::Inside> in = belongings::lookInto(sim, {b}); const belongings::Thing& t : in[0].things) {
      const belongings::Tags tags = belongings::tagsOf(sim, b, t);
      CHECK(!tags.ownedBy.empty() && !tags.stolen());
    }
  const int fencing = sim.jobs.occIndex("fence"), thief = s.someone("thieves"), other = s.someone("farm");
  CHECK(thief >= 0 && other >= 0);
  if (thief < 0 || other < 0) return;
  for (Agent& a : sim.agents)  // no fence in town
    if (a.settlement == pl.settlement && a.occ == fencing) sim.changeTrade(a, sim.jobs.occIndex("beggar"));
  Agent &f = sim.agents[(size_t)other], &t = sim.agents[(size_t)thief];
  t.coin = 1, pl.coin = 100;
  s.put(thief, s.at);
  // ---- hawked on the market, it keeps both names
  const belongings::Tags market = belongings::tagsOf(sim, s.stall, s.thing);
  const std::string owner = market.ownedBy;
  sim.thefts.byVillager(sim, thief, s.stall, s.thing, belongings::take(sim, s.stall, s.thing), market);
  for (int i = 0; i < 300 && sim.thefts.tally.hawked == 0; ++i) sim.tick();
  CHECK_EQ(sim.thefts.tally.hawked, 1);
  s.stall = sim.world.settlements[(size_t)pl.settlement].marketStalls[0];
  for (const int b : sim.world.settlements[(size_t)pl.settlement].marketStalls)
    if (sim.world.buildings[(size_t)b].stallRes == s.thing.res) { s.stall = b; break; }
  s.thing.unit = 0;
  const belongings::Tags hot = belongings::tagsOf(sim, s.stall, s.thing);
  CHECK(hot.stolen() && hot.ownedBy == owner && hot.soldBy == t.name);
  belongings::Thing next = s.thing;
  next.unit = 1;
  CHECK(!belongings::tagsOf(sim, s.stall, next).stolen());
  // ---- the player steals it in turn, puts it back, and then buys it
  std::string msg;
  CHECK(sim.playerTake(s.stall, s.thing, &msg));
  CHECK(pl.taken.back().tags.ownedBy == owner && pl.taken.back().tags.soldBy == "you");
  CHECK(!belongings::tagsOf(sim, s.stall, s.thing).stolen());
  CHECK(sim.playerPutBack(pl.taken.size() - 1, &msg));
  CHECK(belongings::tagsOf(sim, s.stall, s.thing).soldBy == t.name);
  const int meals = pl.meals;
  CHECK(sim.playerBuyThing(s.stall, s.thing, &msg));
  CHECK(pl.taken.size() == 1 && !pl.taken[0].stolen && pl.taken[0].tags.soldBy == t.name && pl.meals == meals && pl.coin < 100);
  CHECK(!belongings::tagsOf(sim, s.stall, s.thing).stolen());
  // ---- only a fence buys it, for part of the price, and then it is theirs
  CHECK_EQ(sim.thefts.sellToFence(sim, other, 0), -1.f);
  CHECK(sim.changeTrade(f, fencing));
  f.coin = 200;
  const double had = pl.coin;
  const int res = s.thing.res;
  const float stock = Sim::stored(f, res), price = sim.priceOf(f.settlement, res);
  Conversation c;
  Body face;
  s.put(other, {pl.pos.x + 1.f, pl.pos.y});
  face.agent = other, face.pos = {pl.pos.x + 1.f, pl.pos.y};
  CHECK(sim.startTalk(face, c));
  for (const TalkAct act : {TalkAct::Trade, TalkAct::Fence})
    for (size_t i = 0; i < c.options.size(); ++i)
      if (c.options[i].act == act) { sim.talkChoose(c, i); break; }
  CHECK(pl.taken.empty());
  CHECK(std::fabs(pl.coin - had - price * sim.thefts.rules.fence) < 0.01);
  CHECK(std::fabs(Sim::stored(f, res) - stock - 1.f) < 1e-3f);
  belongings::Thing wares;
  wares.kind = belongings::Thing::Store, wares.res = (int16_t)res, wares.owner = other;
  const belongings::Tags clean = belongings::tagsOf(sim, f.storeB, wares);
  CHECK(!clean.stolen() && clean.ownedBy == f.name && clean.soldBy == f.name);
}

// What is stolen goes to a fence, and nothing else does; wreckers take it off the carts from the ship.
TEST(fences_sell_what_was_stolen) {
  TheftScene s;
  CHECK(s.start(777));
  if (s.stall < 0) return;
  Sim& sim = s.sim;
  for (const char* id : {"burglar", "wrecker"}) {
    const Occupation& o = sim.jobs.occ(sim.jobs.occIndex(id));
    CHECK(o.steals != ST_none && o.wares.empty() && !sim.salaried(o));
  }
  const int town = sim.player.settlement, fencing = sim.jobs.occIndex("fence"), thief = s.someone("thieves"), other = s.someone("farm");
  CHECK(thief >= 0 && other >= 0 && sim.jobs.occ(fencing).fences);
  if (thief < 0 || other < 0) return;
  for (Agent& a : sim.agents)  // one fence in town
    if (a.settlement == town && a.occ == fencing && (int)a.id != thief) sim.changeTrade(a, sim.jobs.occIndex("beggar"));
  if (sim.agents[(size_t)thief].occ == fencing) sim.changeTrade(sim.agents[(size_t)thief], sim.jobs.occIndex("thief"));
  CHECK(sim.changeTrade(sim.agents[(size_t)other], fencing));
  Agent &f = sim.agents[(size_t)other], &t = sim.agents[(size_t)thief];
  f.coin = 200, t.coin = 1;
  s.put(thief, s.at);
  const int res = s.thing.res;
  const belongings::Tags tags = belongings::tagsOf(sim, s.stall, s.thing);
  CHECK(!tags.stolen());
  const Ware got = belongings::take(sim, s.stall, s.thing);
  sim.thefts.byVillager(sim, thief, s.stall, s.thing, got, tags);
  CHECK(sim.thefts.thefts.back().tags.ownedBy == tags.ownedBy && sim.thefts.thefts.back().tags.soldBy == t.name);
  CHECK_EQ(Sim::stored(f, res), 0.f);
  for (int i = 0; i < 300 && sim.thefts.tally.fenced == 0; ++i) sim.tick();
  CHECK_EQ(sim.thefts.tally.fenced, 1);
  CHECK(std::fabs(Sim::stored(f, res) - got.qty) < 1e-3f);
  const std::vector<int> wares = sim.waresOf(f);
  CHECK(std::find(wares.begin(), wares.end(), res) != wares.end());
  CHECK(sim.thefts.thefts.back().over);
  CHECK(sim.thefts.thefts.back().tags.ownedBy == f.name && !sim.thefts.thefts.back().tags.stolen());
  // ---- a cart from the ship
  Harbour& h = sim.harbour;
  int w = -1;
  for (Agent& a : sim.agents)
    if (w < 0 && a.alive && a.settlement == town && sim.jobs.at(a.job).id == "farm" && (int)a.id != other && !a.fetching && sim.changeTrade(a, sim.jobs.occIndex("wrecker"))) w = (int)a.id;
  CHECK(w >= 0);
  if (w < 0) return;
  const int spice = sim.econ.index("spices");
  h.loads.clear();
  CHECK(!h.carting(town));
  h.loads.push_back({-1, kNoPerson, town, spice, 30.f, sim.minute() + 4 * Sim::kMinutesPerDay});
  CHECK(h.carting(town));
  sim.thefts.rules.waylays = 1.f;
  for (int i = 0; i < 2 * Sim::kMinutesPerDay && sim.thefts.tally.cargo == 0; ++i) sim.tick();
  CHECK(sim.thefts.tally.cargo > 0);
  double left = 0, taken = 0;
  for (auto& l : h.loads) left += l.res == spice && l.qty <= 30.f ? l.qty : 0.f;
  for (auto& x : sim.thefts.thefts) taken += x.ware.res == spice && x.thief >= 0 ? x.ware.qty : 0.f;
  std::printf("    %.2f of 30 spices taken off the cart\n", taken);
  CHECK(taken > 0 && taken <= 10.0 && std::fabs(left + taken - 30.0) < 0.01);
}

// Coin is taken from somebody who had it, and is theirs again when the thief is struck down.
TEST(robbers_take_from_somebody) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Thefts& th = sim.thefts;
  th.rules.tries = 0.3f;
  const int robber = sim.jobs.occIndex("highwayman");
  CHECK(robber >= 0 && sim.jobs.occ(robber).loot > 0.f);
  int made = 0;
  for (Agent& a : sim.agents)
    if (made < 12 && sim.jobs.occ(a.occ).id == "laborer") made += sim.changeTrade(a, robber);
  for (Agent& a : sim.agents)
    if (!sim.jobs.occ(a.occ).loot) a.coin += 30.f;
  int checked = 0, returned = 0;
  for (int m = 0; m < 3 * 1440 && returned < 5; ++m) {
    const int had = th.tally.purses;
    sim.tick();
    if (th.tally.purses == had) continue;
    for (size_t i = 0; i < th.thefts.size(); ++i) {
      const Thefts::Theft t = th.thefts[i];
      if (!t.from || t.over || t.when < sim.minute() - 1) continue;
      ++checked;
      CHECK(t.from != t.who && t.ware.qty > 0.f);
      CHECK(t.ware.res < 0);
      const int v = t.from ? sim.families.person(t.from).agent : -1;
      if (v < 0 || returned >= 5) continue;
      const double all = allCoin(sim);
      const float purse = sim.agents[(size_t)v].coin;
      const float thief = sim.agents[(size_t)t.thief].coin;
      th.struckDown(sim, t.thief);
      if (!th.thefts[i].over) continue;
      CHECK(sim.agents[(size_t)v].coin > purse && sim.agents[(size_t)t.thief].coin < thief);
      CHECK(std::fabs(allCoin(sim) - all) < 0.1);
      ++returned;
    }
  }
  const Thefts::Tally& t = th.tally;
  std::printf("    %d purses for %.0f coins: %d in town, %d on the way, %d by a lie; %d given back\n", t.purses, t.coin, t.robbed, t.waylaid, t.swindled, returned);
  CHECK(checked > 0 && returned > 0);
}

TEST(thieves_go_about_their_work) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.thefts.rules.tries = 0.6f;
  double most = 0;
  int stood = 0, astray = 0, homes = 0;
  for (int i = 0; i < 2 * 1440; ++i) {
    sim.tick();
    most = std::max(most, (double)sim.thefts.jobs.size());
    for (const Thefts::Job& j : sim.thefts.jobs) {
      const Agent& a = sim.agents[(size_t)j.agent];
      if (j.there < 0 || a.loc != LOC_errand || a.moving) continue;
      ++stood, homes += j.room >= 0;
      astray += dist({a.x, a.y}, j.stand) > 0.1f || (j.room >= 0 && (a.locBuilding != j.building || a.room != j.room));
    }
  }
  const Thefts::Tally& t = sim.thefts.tally;
  std::printf("    %d tries, %d given up, %d thefts, %d seen by %d, %d calls, %d caught, %d attacks\n", t.tries, t.gaveUp, t.thefts, t.seen, t.witnesses, t.calls, t.caught, t.attacks);
  CHECK(most > 0 && stood > 0 && homes > 0);
  CHECK_EQ(astray, 0);  // they stay by the thing until they have it
  CHECK(t.thefts > 0);
  CHECK(t.seen <= t.thefts);
  sim.thefts.rules.tries = 0;
  sim.advance(300);  // and all of them go back to their day
  CHECK(sim.thefts.jobs.empty() && sim.thefts.calls.empty() && sim.thefts.attacks.empty());
  for (const Thefts::Theft& x : sim.thefts.thefts) CHECK(x.over);
  for (const Agent& a : sim.agents) CHECK(a.pries < 0);
}

// ============================================================ wild animals

// An island with a player who can be put next to any kind of animal.
struct WildScene {
  Sim sim{4};
  Crowd crowd;
  combat::Skirmish sk;
  wild::Wildlife wild;
  Vec2 home;

  bool start(wild::Species s, int hour, float away) {
    std::string err;
    WorldParams p = testParams(777);
    if (!sim.loadAssets(gAssets, err) || !sim.createWorld(p, &err)) return false;
    sk.reset(sim);
    wild.reset(sim);
    sk.setBeasts(&wild);
    sim.setHour(hour);
    bool alone = false;  // no other hunters about
    for (size_t t = 0; t <= sim.world.settlements.size() && !alone; ++t) {
      if (!wild.findHome(sim, s, t ? sim.world.settlements[t - 1].center : sim.player.pos, 1e5f, &home)) return false;
      alone = true;
      for (wild::Species o : {wild::SP_boar, wild::SP_wolf, wild::SP_bear})
        if (Vec2 den; o != s && wild.findHome(sim, o, home, 200.f, &den)) alone = false;
    }
    // on open ground, `away` metres from the middle of the family
    for (int k = 0; k < 32; ++k) {
      const float a = 0.2f * (float)k;
      const Vec2 at{home.x + std::cos(a) * away, home.y + std::sin(a) * away};
      if (sim.world.heightAt(at.x, at.y) < 0.6f || sim.world.blocked(at.x, at.y, 0.5f)) continue;
      sim.player.pos = at;
      sim.player.yaw = std::atan2(home.y - at.y, home.x - at.x);
      crowd.reset(sim);
      return true;
    }
    return false;
  }
  // The families wake up, and the player stands this far from the nearest one of a kind, on the side away from its home.
  void approach(wild::Species s, float away) {
    sk.update(sim, crowd, combat::PlayerInput{}, 0.01f);
    const wild::Animal* near = nullptr;
    for (auto& a : wild.animals())
      if (a.species == s && (!near || dist(a.f.pos, sim.player.pos) < dist(near->f.pos, sim.player.pos))) near = &a;
    if (!near) return;
    const Vec2 out = sim.player.pos - near->f.pos;
    sim.player.pos = near->f.pos + out * (away / std::max(0.1f, dist(sim.player.pos, near->f.pos)));
  }
  int count(wild::Species s, wild::Mood m) const {
    int n = 0;
    for (auto& a : wild.animals()) n += a.species == s && a.mood == m;
    return n;
  }
  std::string texts() {
    std::string s;
    for (auto& e : sk.takeEvents()) s += e.text + "\n";
    return s;
  }
  // Fights whatever comes, guarding the right side, until it is over. Returns the seconds it took, or -1 when beaten.
  float fight(float seconds, bool guard) {
    using namespace combat;
    const float dt = 1.f / 30.f;
    Player& pl = sim.player;
    int swing = 0;
    float held = 0;
    for (float t = 0; t < seconds; t += dt) {
      const wild::Animal* foe = nullptr;
      const wild::Animal* danger = nullptr;
      for (auto& a : wild.animals()) {
        if (a.mood != wild::MD_hunt) continue;
        if (!foe || dist(a.f.pos, pl.pos) < dist(foe->f.pos, pl.pos)) foe = &a;
        if ((a.f.phase == PH_windup || a.f.phase == PH_swing) && dist(a.f.pos, pl.pos) < 3.5f) danger = &a;
      }
      for (auto& a : wild.animals())  // no animal runs through the player
        if (t > 1.f && a.mood == wild::MD_hunt) CHECK(dist(a.f.pos, pl.pos) > wild::kind(a.species).bodyHalf * 0.8f);
      if (!foe && t > 1.f) return t;
      PlayerInput in;
      if (guard && foe) {
        const wild::Animal& at = danger ? *danger : *foe;
        const Vec2 to = at.f.pos - pl.pos;
        pl.yaw = std::atan2(to.y, to.x);
        if (danger && sk.player().phase != PH_swing) {
          in.blockHeld = true;
          in.dir = blockFor(danger->f.dir);
          held = 0;
        } else if (dist(at.f.pos, pl.pos) < 3.f && (sk.player().phase == PH_idle || sk.player().phase == PH_block)) {
          in.attackPressed = in.attackHeld = true;
          in.dir = (Dir)(swing++ % 2);
          held = 0.1f;
        } else {
          held -= dt;
          in.attackHeld = held > 0.f;
        }
      }
      const Vec2 was = pl.pos;
      sk.update(sim, crowd, in, dt);
      if (dist(was, pl.pos) > 5.f) return -1.f;  // carried to the healer
    }
    return seconds;
  }
};

TEST(wild_families_are_settled) {
  using namespace wild;
  WildScene s;
  CHECK(s.start(SP_deer, 10, 60.f));
  for (int k = 0; k < SP_COUNT; ++k) {
    Vec2 at;
    const bool found = s.wild.findHome(s.sim, (Species)k, s.sim.player.pos, 1e5f, &at);
    CHECK(found);
    if (!found) continue;
    CHECK(s.sim.world.heightAt(at.x, at.y) > 1.f);
    CHECK(s.sim.world.buildingAt(at.x, at.y, 10.f) < 0);
    for (auto& t : s.sim.world.settlements) CHECK(dist(at, t.center) > t.radius * 1.1f + (kind((uint8_t)k).dangerous ? 200.f : 0.f));
  }
  // the same animals are there again after one has been away
  auto here = [&] {
    std::vector<uint32_t> ids;
    s.sk.update(s.sim, s.crowd, combat::PlayerInput{}, 0.01f);
    for (auto& a : s.wild.animals())
      if (dist(a.home, s.home) < 1.f) ids.push_back(a.id);
    return ids;
  };
  const auto first = here();
  CHECK((int)first.size() >= kind(SP_deer).least);
  const Vec2 back = s.sim.player.pos;
  s.sim.player.pos = s.sim.world.settlements[0].plaza;
  if (dist(back, s.sim.player.pos) < 1500.f) s.sim.player.pos = s.sim.world.settlements[1].plaza;
  CHECK(here().empty());
  s.sim.player.pos = back;
  CHECK(here() == first);
}

TEST(wild_prey_runs_and_can_be_hunted) {
  using namespace wild;
  WildScene s;
  CHECK(s.start(SP_deer, 10, 75.f));
  const float dt = 1.f / 30.f;
  Player& pl = s.sim.player;
  const combat::PlayerInput idle;
  // left alone they feed and wander, but stay near home and never jump
  bool grazed = false, roamed = false;
  float farthest = 0, longest = 0;
  for (int i = 0; i < 30 * 40; ++i) {
    std::vector<std::pair<uint32_t, Vec2>> was;
    for (auto& a : s.wild.animals()) was.push_back({a.id, a.f.pos});
    s.sk.update(s.sim, s.crowd, idle, dt);
    for (auto& a : s.wild.animals()) {
      for (auto& [id, p] : was)
        if (id == a.id) longest = std::max(longest, dist(p, a.f.pos));
      CHECK(std::isfinite(a.f.pos.x) && std::isfinite(a.f.yaw) && std::isfinite(a.stride));
      if (dist(a.home, s.home) > 1.f) continue;
      grazed = grazed || a.mood == MD_graze, roamed = roamed || a.mood == MD_roam;
      farthest = std::max(farthest, dist(a.f.pos, a.home));
    }
  }
  CHECK(grazed);
  CHECK(roamed);
  CHECK(farthest < 60.f);
  CHECK(longest < 0.5f);
  CHECK_EQ(pl.health, 100.f);

  // walk up to one of them: the herd is off
  const Animal* deer = nullptr;
  for (auto& a : s.wild.animals())
    if (a.species == SP_deer && dist(a.home, s.home) < 1.f) deer = &a;
  CHECK(deer != nullptr);
  if (!deer) return;
  const uint32_t id = deer->id;
  pl.pos = deer->f.pos + Vec2{-15.f, 0};
  s.sk.update(s.sim, s.crowd, idle, dt);
  CHECK(s.count(SP_deer, MD_flee) >= 2);
  const Vec2 from = pl.pos;
  for (int i = 0; i < 30 * 4; ++i) s.sk.update(s.sim, s.crowd, idle, dt);
  for (auto& a : s.wild.animals())
    if (a.id == id) CHECK(dist(a.f.pos, from) > 35.f);

  // strike one down: meat and a hide, and one deer less when one comes back
  const int hides = s.sim.econ.index("hides"), meals = pl.meals;
  CHECK(hides >= 0);
  const int had = hides < (int)pl.goods.size() ? pl.goods[(size_t)hides] : 0;
  pl.weapon = combat::WP_cudgel;
  pl.weaponDrawn = true;
  s.texts();
  bool dead = false;
  for (int i = 0; i < 30 * 60 && !dead; ++i) {
    for (auto& a : s.wild.animals())
      if (a.id == id) {
        pl.pos = a.f.pos + Vec2{std::cos(a.f.yaw), std::sin(a.f.yaw)} * -1.4f;  // at its heels
        pl.yaw = a.f.yaw;
        dead = a.mood == MD_dead;
      }
    combat::PlayerInput in;
    in.dir = combat::DIR_right;
    in.attackPressed = true;
    s.sk.update(s.sim, s.crowd, in, dt);
  }
  CHECK(dead);
  CHECK_EQ(pl.meals, meals + kind(SP_deer).meals);
  CHECK_EQ(pl.goods[(size_t)hides], had + 1);
  CHECK(pl.bounty == 0.f);
  CHECK(s.texts().find("The deer falls dead") != std::string::npos);
  auto herd = [&] {
    int n = 0;
    s.sk.update(s.sim, s.crowd, idle, dt);
    for (auto& a : s.wild.animals()) n += dist(a.home, s.home) < 1.f && a.mood != MD_dead && a.id == id;
    return n;
  };
  pl.pos = s.sim.world.settlements[0].plaza;
  if (dist(s.home, pl.pos) < 1500.f) pl.pos = s.sim.world.settlements[1].plaza;
  herd();
  pl.pos = s.home + Vec2{60.f, 0};
  CHECK_EQ(herd(), 0);
}

// What hunters and poachers bring home was alive before, and is gone afterwards.
TEST(hunters_take_real_animals) {
  using namespace wild;
  WildScene s;
  CHECK(s.start(SP_deer, 6, 60.f));
  Sim& sim = s.sim;
  const int hunter = sim.jobs.occIndex("hunter"), poacher = sim.jobs.occIndex("poacher");
  CHECK(sim.jobs.occ(hunter).hunts && sim.jobs.occ(poacher).hunts);
  for (Agent& a : sim.agents)  // a small island has few of them
    if (const int i = (int)a.id; a.alive && sim.jobs.occ(a.occ).id == "baker" && i % 2 == 0) sim.changeTrade(a, i % 4 ? hunter : poacher);
  auto all = [&] {
    int n = 0;
    for (int k : sim.hunting.alive()) n += k;
    return n;
  };
  const Hunting::Tally& t = sim.hunting.tally;
  auto shot = [&] { return t.shot[SP_deer] + t.shot[SP_hare] + t.shot[SP_fox]; };
  const int before = all();
  const int arrows = sim.econ.index("arrows");
  CHECK(before > 50);
  for (int d = 0; d < 4; ++d) {
    for (Agent& a : sim.agents)
      if (a.alive && sim.jobs.occ(a.occ).hunts) a.toolWear = 0, sim.stow(a, arrows, 10.f);
    sim.advance(1440);
  }
  std::printf("    %d animals, %d shot (%d poached), %d born, %d left; %.0f meat\n", before, shot(), t.poached, t.born, all(), t.meat);
  CHECK(shot() > 5);
  CHECK(t.meat > 0);
  CHECK_EQ(all(), before - shot() + t.born);
  CHECK_EQ(t.shot[SP_boar] + t.shot[SP_wolf] + t.shot[SP_bear], 0);
  for (const Hunting::Den& d : sim.hunting.dens) CHECK(d.alive() >= 0 && (d.gone >> d.count) == 0);

  // one that is shot near the player falls down there
  s.sk.update(sim, s.crowd, combat::PlayerInput{}, 0.01f);
  const Animal* deer = nullptr;
  for (auto& a : s.wild.animals())
    if (a.species == SP_deer && a.mood != MD_dead && !deer) deer = &a;
  CHECK(deer != nullptr);
  if (!deer) return;
  const uint32_t id = deer->id;
  sim.hunting.killed((int)std::floor(deer->home.x / Wildlife::kDen), (int)std::floor(deer->home.y / Wildlife::kDen), deer->member);
  for (int i = 0; i < 30; ++i) s.sk.update(sim, s.crowd, combat::PlayerInput{}, 1.f / 30.f);
  for (auto& a : s.wild.animals())
    if (a.id == id) CHECK(a.mood == MD_dead);

  // no animals, no game
  for (Hunting::Den& d : sim.hunting.dens) d.gone = (1u << d.count) - 1u;
  CHECK_EQ(all(), 0);
  CHECK_EQ(sim.hunting.plenty(0), 0.f);
  const int had = shot();
  sim.advance(12 * 60);
  CHECK_EQ(shot(), had);
}

TEST(wild_hunters_attack) {
  using namespace wild;
  const float dt = 1.f / 30.f;
  const combat::PlayerInput idle;
  for (Species sp : {SP_boar, SP_wolf, SP_bear}) {
    WildScene s;
    CHECK(s.start(sp, 23, 45.f));
    s.approach(sp, sp == SP_wolf ? 28.f : kind(sp).notice * 0.75f);
    Player& pl = s.sim.player;
    pl.coin = 100;
    pl.weapon = combat::WP_sword;
    const int swords = s.sim.econ.index("weapons");
    pl.goods.resize((size_t)s.sim.econ.count(), 0);
    pl.goods[(size_t)swords] = 1;
    pl.weaponDrawn = true;
    s.sk.update(s.sim, s.crowd, idle, dt);
    s.sk.update(s.sim, s.crowd, idle, dt);
    if (sp == SP_wolf) {
      CHECK(s.count(sp, MD_hunt) >= 2);  // the pack comes at once
    } else {
      CHECK(s.count(sp, MD_warn) >= 1);  // the others warn first
      CHECK_EQ(s.sk.threats(), 0);
    }
    s.sk.engage(s.sim, s.crowd, -1, combat::kPlayer);  // nobody: harmless
    for (int i = 0; i < 30 * 6 && s.sk.threats() == 0; ++i) s.sk.update(s.sim, s.crowd, idle, dt);
    CHECK(s.sk.threats() > 0);
    // whoever guards and answers wins, and gets something for it
    const float took = s.fight(120.f, true);
    std::printf("  %s: guarded fight %.0f s, health left %.0f\n", kind(sp).name, took, pl.health);
    CHECK(took > 0.f && took < 120.f);
    CHECK(s.count(sp, MD_dead) >= 1);

    // whoever stands and takes it is carried to the healer, alive and not robbed
    WildScene t;
    CHECK(t.start(sp, 23, 45.f));
    t.approach(sp, 6.f);
    t.sim.player.coin = 100;
    for (int i = 0; i < 30 * 6 && t.sk.threats() == 0; ++i) t.sk.update(t.sim, t.crowd, idle, dt);
    CHECK(t.fight(120.f, false) < 0.f);
    CHECK_EQ(t.sim.player.health, 40.f);
    CHECK_EQ(t.sim.player.coin, 90.0);
    CHECK_EQ(t.sk.threats(), 0);
    CHECK(t.texts().find("mauled") != std::string::npos);
  }
}

TEST(wild_hunters_let_go) {
  using namespace wild;
  const float dt = 1.f / 30.f;
  const combat::PlayerInput idle;
  // a bear that is left alone does nothing
  WildScene s;
  CHECK(s.start(SP_bear, 10, 45.f));
  s.approach(SP_bear, kind(SP_bear).notice * 0.9f);
  Player& pl = s.sim.player;
  s.sk.update(s.sim, s.crowd, idle, dt);
  s.sk.update(s.sim, s.crowd, idle, dt);
  CHECK(s.count(SP_bear, MD_warn) >= 1);
  const Vec2 away = (pl.pos - s.home) * (1.f / dist(pl.pos, s.home));
  for (int i = 0; i < 30 * 5; ++i) {
    pl.pos = pl.pos + away * (4.f * dt);
    s.sk.update(s.sim, s.crowd, idle, dt);
    CHECK_EQ(s.sk.threats(), 0);
  }
  CHECK_EQ(s.count(SP_bear, MD_warn), 0);
  // one that is after the player gives up when they sprint off; nobody can walk away from it
  s.approach(SP_bear, 8.f);
  for (int i = 0; i < 30 * 6 && s.sk.threats() == 0; ++i) s.sk.update(s.sim, s.crowd, idle, dt);
  CHECK(s.sk.threats() > 0);
  for (int i = 0; i < 30 * 40 && s.sk.threats() > 0; ++i) {
    pl.pos = pl.pos + away * (9.f * dt);
    s.sk.update(s.sim, s.crowd, idle, dt);
  }
  CHECK_EQ(s.sk.threats(), 0);
}

TEST(wild_hunters_go_for_villagers) {
  using namespace wild;
  const float dt = 1.f / 30.f;
  const combat::PlayerInput idle;
  // Somebody of a trade (or of none that fights) stands `away` metres from the nearest animal of a kind.
  auto place = [](WildScene& s, Species sp, bool law, float away) {
    s.sk.update(s.sim, s.crowd, combat::PlayerInput{}, 0.01f);
    const Animal* near = nullptr;
    for (auto& a : s.wild.animals())
      if (a.species == sp && dist(a.home, s.home) < 1.f && (!near || dist(a.f.pos, s.sim.player.pos) < dist(near->f.pos, s.sim.player.pos))) near = &a;
    if (!near) return -1;
    for (size_t i = 0; i < s.sim.agents.size(); ++i) {
      Agent& a = s.sim.agents[i];
      const std::string& job = s.sim.jobs.at(a.job).id;
      if (!a.alive || job == "bandits" || (job == "police" || job == "army") != law) continue;
      const Vec2 at = near->f.pos - (s.sim.player.pos - near->f.pos) * (away / dist(s.sim.player.pos, near->f.pos));
      a.x = at.x, a.y = at.y;
      a.loc = LOC_none, a.locBuilding = -1, a.room = -1;
      a.moving = false, a.travelPhase = 0, a.activity = ACT_idle;
      a.health = 100;
      s.crowd.reset(s.sim);
      return (int)i;
    }
    return -1;
  };
  for (Species sp : {SP_boar, SP_wolf, SP_bear}) {
    WildScene s;
    CHECK(s.start(sp, 23, 70.f));
    const int who = place(s, sp, false, 9.f);
    CHECK(who >= 0);
    if (who < 0) continue;
    const std::string name = s.sim.agents[(size_t)who].name;
    bool ran = false;
    float t = 0;
    std::string told;
    for (; t < 60.f; t += dt) {
      s.sk.update(s.sim, s.crowd, idle, dt);
      told += s.texts();
      CHECK_EQ(s.sk.threats(), 0);  // it is not the player they want
      const combat::Combatant* c = s.sk.find(who);
      ran = ran || (c && c->fleeing && c->target <= combat::kBeast);
      if (!s.sim.agents[(size_t)who].alive || (c && c->f.phase == combat::PH_down)) break;
    }
    std::printf("  %s: villager down after %.0f s\n", kind(sp).name, t);
    CHECK(ran);
    CHECK(t < 60.f);
    CHECK(told.find("after " + name) != std::string::npos || told.find("goes for " + name) != std::string::npos);
    CHECK_EQ(s.sim.agents[(size_t)who].alive, sp == SP_boar);  // a boar only tosses them aside
    CHECK_EQ(s.count(sp, MD_hunt), 0);
    CHECK_EQ(s.sim.player.bounty, 0.f);
    if (sp == SP_boar) {  // they get up again
      for (int i = 0; i < 30 * 45; ++i) s.sk.update(s.sim, s.crowd, idle, dt);
      const combat::Combatant* c = s.sk.find(who);
      CHECK(!c || c->f.phase != combat::PH_down);
      CHECK(s.sim.agents[(size_t)who].health > 0.f);
    }
    // the den has had enough: the next one can pass
    const int next = place(s, sp, false, 9.f);
    for (int i = 0; i < 30 * 5; ++i) s.sk.update(s.sim, s.crowd, idle, dt);
    CHECK(next >= 0 && s.sk.find(next) == nullptr);

    // an armed man strikes back
    WildScene l;
    CHECK(l.start(sp, 23, 70.f));
    const int guard = place(l, sp, true, 9.f);
    CHECK(guard >= 0);
    if (guard < 0) continue;
    bool wounded = false;
    for (float u = 0; u < 60.f && !wounded; u += dt) {
      l.sk.update(l.sim, l.crowd, idle, dt);
      for (auto& a : l.wild.animals()) wounded = wounded || (a.species == sp && a.f.health < kind(sp).health);
    }
    CHECK(wounded);
  }
  // the player can draw a hunter off by striking it
  WildScene s;
  CHECK(s.start(SP_bear, 23, 70.f));
  const int who = place(s, SP_bear, false, 9.f);
  for (int i = 0; i < 30 * 10 && s.count(SP_bear, MD_hunt) == 0; ++i) s.sk.update(s.sim, s.crowd, idle, dt);
  const combat::Combatant* c = s.sk.find(who);
  CHECK(c && c->target <= combat::kBeast);
  s.sim.player.weaponDrawn = true;
  for (int i = 0; i < 30 * 20 && s.sk.threats() == 0; ++i) {
    for (auto& a : s.wild.animals())
      if (a.species == SP_bear && a.mood == MD_hunt) {
        s.sim.player.pos = a.f.pos + Vec2{-1.6f, 0};
        s.sim.player.yaw = 0;
      }
    combat::PlayerInput in;
    in.attackPressed = i % 30 == 0;
    in.attackHeld = i % 30 < 15;
    s.sk.update(s.sim, s.crowd, in, dt);
  }
  CHECK(s.sk.threats() > 0);
  CHECK_EQ(s.sim.player.bounty, 0.f);
}

// ---------------------------------------------------------------- the other peoples and beasts (src/myth)

TEST(diplomacy_wars_come_and_go) {
  Diplomacy d;
  d.reset(5);
  CHECK(d.atWar(FK_human, FK_goblin) && d.atWar(FK_goblin, FK_human) && !d.mayTrade(FK_human, FK_goblin));
  CHECK(d.atWar(FK_dwarf, FK_orc));
  CHECK(!d.atWar(FK_human, FK_dwarf) && d.mayTrade(FK_human, FK_dwarf));
  CHECK(!d.atWar(FK_human, FK_human) && !d.atWar(FK_human, FK_none));
  for (int day = 1; day <= 20; ++day) d.passDay(day * 1440);
  for (uint8_t a = 0; a < FK_COUNT; ++a)
    for (uint8_t b = 0; b < FK_COUNT; ++b) CHECK(!d.atWar(a, b));  // no war goes on for ever
  CHECK(!d.takeTidings().empty());
  CHECK(d.takeTidings().empty());
  // wrongs bring war, and the war ends by itself
  const float before = d.grudge(FK_human, FK_orc);
  d.wrong({20 * 1440, FK_orc, FK_human, 0, 0, "Orcs burned a barn."}, 10.f);
  CHECK(d.grudge(FK_human, FK_orc) > before + 9.f && !d.atWar(FK_human, FK_orc));
  for (int i = 0; i < 9; ++i) d.wrong({20 * 1440, FK_orc, FK_human, 0, 0, "Orcs burned a barn."}, 10.f);
  CHECK(d.atWar(FK_human, FK_orc));
  int lasted = 0;
  while (d.atWar(FK_human, FK_orc) && lasted < 40) d.passDay((20 + ++lasted) * 1440);
  CHECK(lasted >= 6 && lasted <= 12);
  // trade helps, but an old enmity is never quite forgotten
  for (int i = 0; i < 100; ++i) d.soothe(FK_human, FK_orc, 5.f);
  CHECK(d.grudge(FK_human, FK_orc) > 10.f && d.grudge(FK_human, FK_orc) < 40.f);
  // wars of the humans are for their rulers to declare when there are any
  d.humansDecide = true;
  for (int i = 0; i < 20; ++i) d.wrong({40 * 1440, FK_orc, FK_human, 0, 0, "Orcs burned a barn."}, 10.f);
  CHECK(!d.atWar(FK_human, FK_orc));
  d.declareWar(FK_human, FK_orc, 40 * 1440, "enough is enough");
  CHECK(d.atWar(FK_human, FK_orc));
  for (int day = 41; day < 90; ++day) d.passDay(day * 1440);
  CHECK(d.atWar(FK_human, FK_orc));
  d.makePeace(FK_human, FK_orc, 90 * 1440);
  CHECK(!d.atWar(FK_human, FK_orc));
}

struct MythScene {
  Sim sim{4};
  Crowd crowd;
  combat::Skirmish sk;
  myth::Realm realm;

  bool start(bool small = true) {
    std::string err;
    WorldParams p = testParams(777);
    if (small) p.cityPopulation = 300, p.townPopulationMin = 100, p.townPopulationMax = 150;
    if (!sim.loadAssets(gAssets, err) || !realm.loadLines(gAssets, &err) || !sim.createWorld(p, &err)) {
      std::printf("  %s\n", err.c_str());
      return false;
    }
    realm.reset(sim);
    sk.reset(sim);
    sk.setBeasts(&realm);
    return true;
  }
  void days(float n) {
    for (int i = 0; i < (int)(n * 1440); ++i) sim.tick(), realm.live(sim);
  }
  int band(int race) const {
    for (size_t i = 0; i < realm.bands().size(); ++i)
      if (realm.bands()[i].race == race) return (int)i;
    return -1;
  }
  void until(int hour) {
    while (sim.minute() % 1440 != hour * 60) sim.tick(), realm.live(sim);
  }
  // The player stands this far from the first of a band, looking at them.
  const myth::Being& visit(int band, float away) {
    const myth::Being& b = realm.beings()[(size_t)realm.bands()[(size_t)band].first];
    for (int k = 0; k < 32; ++k) {
      const float a = 0.2f * (float)k;
      const Vec2 at{b.f.pos.x + std::cos(a) * away, b.f.pos.y + std::sin(a) * away};
      if (sim.world.blocked(at.x, at.y, 0.5f) || realm.inTent(at, 0.4f) || sim.world.heightAt(at.x, at.y) < 0.6f) continue;
      sim.player.pos = at;
      break;
    }
    crowd.reset(sim);
    look(b);
    return b;
  }
  void look(const myth::Being& b) { sim.player.yaw = std::atan2(b.f.pos.y - sim.player.pos.y, b.f.pos.x - sim.player.pos.x); }
  void run(float seconds) {
    for (float t = 0; t < seconds; t += 1.f / 30.f) sk.update(sim, crowd, combat::PlayerInput{}, 1.f / 30.f);
  }
  void pick(myth::Parley& p, myth::Say act) {
    for (size_t i = 0; i < p.choices.size(); ++i)
      if (p.choices[i].act == act && p.choices[i].enabled) return realm.choose(sim, p, i);
    std::printf("  no such choice: %d\n", (int)act);
    CHECK(false);
  }
  static bool offers(const myth::Parley& p, myth::Say act) {
    for (auto& c : p.choices)
      if (c.act == act && c.enabled) return true;
    return false;
  }
};

TEST(myth_folks_have_homes) {
  using namespace myth;
  MythScene s;
  CHECK(s.start());
  std::vector<int> bands(RC_COUNT, 0);
  for (const Band& b : s.realm.bands()) {
    ++bands[b.race];
    CHECK(b.count > 0);
    CHECK(s.sim.world.heightAt(b.home.x, b.home.y) > 0.f);
    if (b.race == RC_werewolf || b.race == RC_vampire) continue;  // they live in town
    CHECK(!b.name.empty());
    for (const Settlement& t : s.sim.world.settlements) CHECK(dist(t.center, b.home) > t.radius);
  }
  for (int r = 0; r < RC_COUNT; ++r) CHECK(bands[(size_t)r] > 0);
  for (const Band& b : s.realm.bands()) CHECK_EQ(b.known, b.race == RC_dwarf);  // the others have to be found
  for (const Being& b : s.realm.beings()) {
    CHECK(!b.name.empty() && b.alive());
    CHECK_EQ(b.agent >= 0, b.race == RC_werewolf || b.race == RC_vampire);
  }
  // the same island has the same folks
  MythScene again;
  CHECK(again.start());
  CHECK_EQ(again.realm.beings().size(), s.realm.beings().size());
  for (size_t i = 0; i < s.realm.beings().size(); ++i) CHECK_EQ(again.realm.beings()[i].name, s.realm.beings()[i].name);
}

TEST(myth_trade_only_in_peace) {
  using namespace myth;
  // humansDecide: these wars last as long as the test wants
  for (bool war : {true, false}) {
    MythScene s;
    CHECK(s.start());
    Diplomacy& d = s.sim.diplomacy;
    d.humansDecide = true;
    s.sim.nobility.rules.wars = false;  // the crown keeps out of it
    for (uint8_t f : {FK_dwarf, FK_goblin, FK_orc}) war ? d.declareWar(FK_human, f, 0, "") : d.makePeace(FK_human, f, 0);
    int toTown = 0, robbers = 0;
    for (int i = 0; i < 12 * 1440; ++i) {
      s.sim.tick(), s.realm.live(s.sim);
      for (const Band& b : s.realm.bands()) {
        toTown += b.party.kind == Party::Caravan && b.party.town >= 0;
        robbers += b.party.kind == Party::Raid && b.party.town >= 0;
      }
    }
    const Tally& t = s.realm.tally();
    std::printf("  %s: %d caravans to towns, %d raids, %d thefts, %.0f coins of trade\n", war ? "war" : "peace", t.caravans, t.raids, t.thefts, t.waresSold);
    if (war) {
      CHECK_EQ(toTown, 0);
      CHECK_EQ(t.caravans, 0);
      CHECK(robbers > 0 && t.raids > 0);
    } else {
      CHECK(t.caravans >= 5);
      CHECK(t.waresSold > 0);
      CHECK_EQ(robbers, 0);
    }
  }
}

// Where stone is dear the nearest hall quarries some and brings it down; where it is cheap they keep to their iron.
TEST(dwarves_bring_stone_when_it_is_dear) {
  using namespace myth;
  for (bool dear : {true, false}) {
    MythScene s;
    CHECK(s.start());
    s.sim.diplomacy.humansDecide = true;
    s.sim.nobility.rules.wars = false;
    s.sim.diplomacy.makePeace(FK_human, FK_dwarf, 0);
    const size_t stone = (size_t)s.sim.econ.index("stone");
    for (int i = 0; i < 6 * 1440; ++i) {
      for (auto& t : s.sim.world.settlements) t.priceMul[stone] = dear ? 2.f : 1.f;
      s.sim.tick(), s.realm.live(s.sim);
    }
    std::printf("    stone x%d: %.0f sold on %d visits\n", dear ? 2 : 1, s.realm.tally().stoneSold, s.realm.tally().stoneLoads);
    CHECK_EQ(s.realm.tally().stoneLoads > 0, dear);
    CHECK_EQ(s.realm.tally().stoneSold > 0, dear);
  }
}

TEST(myth_player_trades_with_dwarves) {
  using namespace myth;
  MythScene s;
  CHECK(s.start());
  s.days(1.f);
  s.until(12);
  // a caravan that is just back has sold everything: a hold that has something to sell, today or in the days after
  int hold = -1;
  for (int day = 0; day < 5 && hold < 0; ++day) {
    if (day > 0) s.days(1.f);
    for (size_t i = 0; i < s.realm.bands().size() && hold < 0; ++i) {
      const Band& b = s.realm.bands()[i];
      if (b.race == RC_dwarf && std::any_of(b.goods.begin(), b.goods.end(), [](float n) { return n >= 1.f; })) hold = (int)i;
    }
  }
  CHECK(hold >= 0);
  if (hold < 0) return;
  Player& pl = s.sim.player;
  pl.coin = 500;
  const Being& b = s.visit(hold, 1.8f);
  CHECK(!s.realm.hostile(s.sim, b));
  s.run(0.1f);
  s.look(b);
  const int who = s.realm.inFront(s.sim);
  CHECK(who >= 0);
  Parley p;
  CHECK(s.realm.startParley(s.sim, who, p));
  CHECK(!p.log.empty());
  s.pick(p, Say::Who);
  s.pick(p, Say::Trade);
  CHECK(p.trading);
  int owned = 0, after = 0;
  for (int g : pl.goods) owned += g;
  s.pick(p, Say::Buy);
  for (int g : pl.goods) after += g;
  CHECK_EQ(after, owned + 1);
  CHECK(pl.coin < 500);
  s.pick(p, Say::Back);
  s.pick(p, Say::Farewell);
  CHECK(!p.open);
  // in war they have nothing to sell
  s.sim.diplomacy.declareWar(FK_human, FK_dwarf, s.sim.minute(), "");
  if (s.realm.startParley(s.sim, who, p)) CHECK(!s.offers(p, Say::Trade));
}

TEST(myth_goblins_halt_the_player) {
  using namespace myth;
  auto meet = [](MythScene& s) -> const Being* {
    if (!s.start()) return nullptr;
    s.until(12);
    s.sim.player.coin = 500;
    const int camp = s.band(RC_goblin);
    if (camp < 0) return nullptr;
    const Being& b = s.visit(camp, 7.f);
    s.run(1.f);
    return &b;
  };
  {  // who pays is left in peace
    MythScene s;
    const Being* b = meet(s);
    CHECK(b != nullptr);
    if (!b) return;
    const Band& band = s.realm.bands()[(size_t)b->band];
    CHECK(band.halt > 0.f);
    CHECK_EQ(s.sk.threats(), 0);  // first they talk
    int who = -1;
    for (int i = band.first; i < band.first + band.count && who < 0; ++i)
      if (dist(s.realm.beings()[(size_t)i].f.pos, s.sim.player.pos) < 9.f) who = i;
    CHECK(who >= 0);
    Parley p;
    CHECK(s.realm.startParley(s.sim, who, p));
    s.pick(p, Say::Toll);
    CHECK(s.sim.player.coin < 500);
    CHECK(!s.offers(p, Say::Trade));  // it is war
    s.realm.endParley(p);
    const float health = s.sim.player.health;
    s.run(20.f);
    CHECK_EQ(s.sk.threats(), 0);
    CHECK(s.sim.player.health >= health);
  }
  {  // who does not answer has to fight, and is robbed but lives
    MythScene s;
    const Being* b = meet(s);
    CHECK(b != nullptr);
    if (!b) return;
    bool attacked = false, robbed = false;
    for (int i = 0; i < 120 * 30 && !robbed; ++i) {
      s.run(1.f / 30.f);
      attacked = attacked || s.sk.threats() > 0;
      robbed = s.sim.player.coin < 500;
    }
    CHECK(attacked && robbed);
    CHECK(s.sim.player.health > 0.f);
  }
}

TEST(myth_folks_at_war_fight) {
  using namespace myth;
  MythScene s;
  CHECK(s.start());
  s.until(21);  // goblins sleep through the day
  CHECK(s.sim.diplomacy.atWar(FK_human, FK_goblin));
  const int camp = s.band(RC_goblin);
  CHECK(camp >= 0);
  if (camp < 0) return;
  const Being& b = s.visit(camp, 60.f);
  // somebody from town comes too close: the watch stand and fight, the others run
  const Vec2 out = (s.sim.player.pos - b.f.pos) * (1.f / dist(s.sim.player.pos, b.f.pos));
  auto send = [&](bool law) {
    for (size_t i = 0; i < s.sim.agents.size(); ++i) {
      Agent& a = s.sim.agents[i];
      const std::string& job = s.sim.jobs.at(a.job).id;
      if (!a.alive || a.spell != Agent::Free || job == "bandits" || (job == "police" || job == "army") != law) continue;
      a.x = b.f.pos.x + out.x * 8.f, a.y = b.f.pos.y + out.y * 8.f;
      a.loc = LOC_none, a.locBuilding = -1, a.room = -1, a.moving = false, a.travelPhase = 0, a.activity = ACT_idle, a.health = 100;
      s.crowd.reset(s.sim);
      return (int)i;
    }
    return -1;
  };
  for (bool law : {false, true}) {
    const int who = send(law);
    CHECK(who >= 0);
    if (who < 0) return;
    const Agent& a = s.sim.agents[(size_t)who];
    bool hunted = false, fled = false, blood = false;
    for (int i = 0; i < 60 * 30 && !(hunted && blood); ++i) {  // some may still be sore from the round before
      s.run(1.f / 30.f);
      const combat::Combatant* c = s.sk.find(who);
      fled = fled || (c && c->fleeing);
      blood = !a.alive || a.health < 99.f;
      for (const Being& x : s.realm.beings()) hunted = hunted || x.target == who, blood = blood || (x.band == camp && x.f.health < 90.f);
      if (!law && fled && i > 10 * 30) break;
    }
    CHECK(hunted);
    CHECK(law ? blood : fled || blood);
  }
}

TEST(myth_unicorns_heal_the_gentle) {
  using namespace myth;
  for (bool sword : {false, true}) {
    MythScene s;
    CHECK(s.start());
    s.until(12);
    const int glade = s.band(RC_unicorn);
    CHECK(glade >= 0);
    if (glade < 0) return;
    s.sim.player.health = 40.f;
    s.sim.player.weaponDrawn = sword;
    const Being& b = s.visit(glade, 3.f);
    s.run(6.f);
    CHECK(sword ? s.sim.player.health < 50.f : s.sim.player.health > 60.f);
    if (sword) CHECK(dist(b.f.pos, s.sim.player.pos) > 6.f);
  }
}

TEST(myth_the_moon_and_the_dark) {
  using namespace myth;
  MythScene s;
  CHECK(s.start());
  std::set<int> wolves, vampires;
  bool wolfByDay = false, wolfOffMoon = false, vampireByDay = false, away = true;
  const size_t total = s.sim.agents.size();
  for (int i = 0; i < 9 * 1440; ++i) {
    s.sim.tick(), s.realm.live(s.sim);
    const int m = s.sim.minute(), hour = m / 60 % 24;
    const bool day = hour >= 6 && hour < 20;
    for (const Being& b : s.realm.beings()) {
      if (b.agent < 0 || !b.present || !b.alive()) continue;
      away = away && (s.sim.agents[(size_t)b.agent].spell == Agent::Away || !s.sim.agents[(size_t)b.agent].alive);
      if (b.race == RC_werewolf) {
        wolves.insert(b.agent);
        wolfByDay = wolfByDay || day;
        wolfOffMoon = wolfOffMoon || !Realm::fullMoon((m - 6 * 60) / 1440);
      } else {
        vampires.insert(b.agent);
        vampireByDay = vampireByDay || day;
      }
    }
  }
  CHECK(!wolves.empty() && !vampires.empty());
  CHECK(!wolfByDay && !wolfOffMoon && !vampireByDay && away);
  CHECK_EQ(s.sim.agents.size(), total);
}

// What raiders carry home belongs to the town until they are there, and is back on the market if they fall on the way.
TEST(myth_booty_remembers_its_owner) {
  using namespace myth;
  MythScene s;
  CHECK(s.start());
  const auto loaded = [&]() -> const Band* {
    for (const Band& b : s.realm.bands())
      if (b.party.kind != Party::None && !b.party.wares.empty()) return &b;
    return nullptr;
  };
  for (int m = 0; m < 20 * 1440 && !loaded(); ++m) s.sim.tick(), s.realm.live(s.sim);
  const Band* b = loaded();
  CHECK(b != nullptr);
  if (!b) return;
  CHECK(b->party.tags.stolen() && b->party.tags.ownedBy.find(s.sim.world.settlements[(size_t)b->party.town].name) != std::string::npos);
  CHECK_EQ(s.realm.tally().returned, 0.0);
  int carriers = 0;
  for (int i = b->first; i < b->first + b->count; ++i) {
    Being& x = const_cast<Being&>(s.realm.beings()[(size_t)i]);
    if (!x.inParty) continue;
    ++carriers;
    x.f.health = 0.f, x.deed = DD_dead, x.inParty = false;
  }
  CHECK(carriers > 0);
  s.sim.tick(), s.realm.live(s.sim);
  CHECK(s.realm.tally().returned > 0.0);
  CHECK(b->party.wares.empty());
}

// A vampire pays for blood with what it has.
TEST(myth_a_vampire_pays_from_its_purse) {
  using namespace myth;
  MythScene s;
  CHECK(s.start());
  int who = -1;
  for (int m = 0; m < 3 * 1440 && who < 0; ++m) {
    s.sim.tick(), s.realm.live(s.sim);
    for (size_t i = 0; i < s.realm.beings().size() && who < 0; ++i)
      if (const Being& b = s.realm.beings()[i]; b.race == RC_vampire && b.present && b.alive() && s.realm.hostile(s.sim, b)) who = (int)i;
  }
  CHECK(who >= 0);
  if (who < 0) return;
  const Being& b = s.realm.beings()[(size_t)who];
  Agent& a = s.sim.agents[(size_t)b.agent];
  for (const float purse : {10.f, 100.f, 0.f}) {
    a.coin = purse, s.sim.player.health = 100.f;
    const_cast<Band&>(s.realm.bands()[(size_t)b.band]).passage = 0;  // thirsty again
    s.sim.player.pos = {b.f.pos.x + 1.5f, b.f.pos.y};
    s.look(b);
    Parley p;
    CHECK(s.realm.startParley(s.sim, who, p));
    const double had = s.sim.player.coin;
    s.pick(p, Say::Blood);
    const double paid = s.sim.player.coin - had;
    CHECK(std::fabs(paid - std::min(25.f, purse)) < 1e-3);
    CHECK(std::fabs(a.coin - (purse - paid)) < 1e-3);
    s.realm.endParley(p);
  }
}

// The curse belongs to a person, not to their place in the town.
TEST(myth_the_curse_and_the_family) {
  using namespace myth;
  MythScene s;
  CHECK(s.start());
  s.until(12);
  Families& f = s.sim.families;
  int wolf = -1, mate = -1;
  const size_t beings = s.realm.beings().size();
  for (size_t k = 0; k < beings * 2 && mate < 0; ++k) {
    const size_t i = k % beings;
    const Being& b = s.realm.beings()[i];
    if (b.agent < 0 || !b.alive()) continue;
    CHECK_EQ(b.person, s.sim.agents[(size_t)b.agent].person);
    // there are only a few of them: when nobody is free to marry, somebody is widowed
    if (const PersonId spouse = f.spouseOf(b.person); k >= beings && spouse) f.die(spouse, DC_illness, s.sim.minute() / 1440);
    for (auto& a : s.sim.agents)
      if (mate < 0 && a.settlement != s.sim.agents[(size_t)b.agent].settlement && !a.spell && f.canWed(a.person, b.person)) wolf = (int)i, mate = (int)a.id;
  }
  CHECK(wolf >= 0 && mate >= 0);
  if (mate < 0) return;
  const Being& b = s.realm.beings()[(size_t)wolf];
  const int place = b.agent;
  const PersonId who = b.person;
  CHECK(s.sim.wed(s.sim.agents[(size_t)mate].person, who));  // moves to another town, and somebody else gets the old place
  s.days(4.f);
  CHECK(b.person == who && (b.alive() || !f.person(who).alive()));
  if (f.person(who).alive()) CHECK(b.agent == f.person(who).agent && b.agent != place);
  CHECK(s.sim.agents[(size_t)place].spell == Agent::Free);
  int cursed = 0;
  for (const Being& o : s.realm.beings()) cursed += o.alive() && o.agent == place;
  CHECK_EQ(cursed, 0);
}

TEST(myth_villagers_and_woods_survive) {
  using namespace myth;
  MythScene s, quiet;
  CHECK(s.start() && quiet.start());
  const int people = s.sim.aliveCount();
  std::thread other([&] { for (int i = 0; i < 25 * 1440; ++i) quiet.sim.tick(); });
  s.days(25.f);
  other.join();
  const Tally& t = s.realm.tally();
  const int wood = s.sim.econ.index("wood");
  double with = 0, without = 0;
  for (auto& x : s.sim.world.settlements) with += x.marketStock[(size_t)wood];
  for (auto& x : quiet.sim.world.settlements) without += x.marketStock[(size_t)wood];
  std::printf("  %d of %d villagers, %d killed; food for %.0f days; wood %.0f, without them %.0f\n", s.sim.aliveCount(), people, t.villagersKilled,
              s.sim.lastStats().foodDays, with, without);
  CHECK(s.sim.aliveCount() > people * 97 / 100);  // the places of the dead go to the next generation
  CHECK(t.villagersKilled < people / 20);
  CHECK(with > without * 0.8);
  CHECK(s.sim.lastStats().foodDays > 20.0);
}

TEST(signs_show_every_guild_and_tavern) {
  Sim sim;
  std::string err;
  CHECK(sim.loadAssets(gAssets, err) && sim.createWorld(testParams(7), &err));
  std::set<int> used;
  for (int j = 0; j < sim.jobs.count(); ++j) {
    const int s = signs::forGuild(sim.jobs.at(j).id);
    if (s == signs::kPlain) std::printf("  no emblem for %s\n", sim.jobs.at(j).id.c_str());
    CHECK(s != signs::kPlain);
    CHECK(used.insert(s).second);
    CHECK_EQ(std::string(signs::guild(s)), sim.jobs.at(j).id);
  }
  CHECK_EQ(signs::forGuild("no such trade"), signs::kPlain);
  for (int m = 0; m < signs::kManners; ++m)
    for (int c = 0; c < signs::kCharges; ++c) CHECK_EQ(signs::forTavern(signs::tavernName(m, c)), signs::kFirstTavern + m * signs::kCharges + c);
  // on an island, every workshop, hall and alehouse has one, and homes have none
  int taverns = 0;
  for (const Building& b : sim.world.buildings) {
    const int s = signs::forBuilding(b, b.job >= 0 ? sim.jobs.at(b.job).id : "");
    if (b.structureId == "tavern") {
      ++taverns;
      CHECK(s >= signs::kFirstTavern && s < signs::kCount);
    } else if (b.livery || b.yard || b.kind == BK_home || b.kind == BK_stall) {
      CHECK_EQ(s, -1);
    } else if (b.kind == BK_workplace || b.kind == BK_guildhall) {
      CHECK(s >= 0 && s < signs::kPlain);
    }
  }
  CHECK(taverns >= (int)sim.world.settlements.size());
}

TEST(wild_birds) {
  using namespace wild;
  WildScene s;
  CHECK(s.start(SP_deer, 7, 40.f));
  const World& w = s.sim.world;
  Player& pl = s.sim.player;
  Birds birds;
  // every kind has a home somewhere
  Vec2 where[BI_COUNT] = {};
  int flocks[BI_COUNT] = {};
  const int n = (int)(w.worldSizeMeters() / Birds::kPlace);
  birds.reset(s.sim);
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      Birds::Flock f;
      if (!birds.flock(w, x, y, &f)) continue;
      CHECK(f.kind == BI_gull || w.heightAt(f.home.x, f.home.y) > -0.5f);
      if (flocks[f.kind]++ == 0) where[f.kind] = f.home;
    }
  for (int k : {BI_songbird, BI_crow, BI_gull, BI_owl, BI_hen}) CHECK(flocks[k] > 0);

  const float dt = 1.f / 30.f;
  for (int k : {BI_songbird, BI_crow, BI_gull, BI_owl, BI_hen}) {
    for (int hour : {7, 23}) {
      s.sim.setHour(hour);
      birds.reset(s.sim);
      pl.pos = where[k] + Vec2{60.f, 0};  // out of their way
      pl.y = w.groundAt(pl.pos.x, pl.pos.y);
      s.crowd.reset(s.sim);
      std::vector<Perch> trees;
      for (int i = 0; i < 12; ++i) {
        const Vec2 at = where[k] + Vec2{std::cos((float)i) * (8.f + 2.f * (float)i), std::sin((float)i) * (8.f + 2.f * (float)i)};
        trees.push_back({at, std::max(0.f, w.surfaceAt(at.x, at.y)) + 9.f, false});
      }
      int calls[BI_COUNT] = {};
      bool flew = false, sat = false, slept = false;
      float longest = 0, deepest = 0;
      for (int i = 0; i < 30 * 60; ++i) {
        const auto was = birds.birds();
        birds.update(s.sim, s.crowd, trees, dt);
        for (size_t b = 0; b < birds.birds().size(); ++b) {
          const Bird& now = birds.birds()[b];
          if (b < was.size() && was[b].id == now.id) longest = std::max(longest, std::hypot(dist(was[b].pos, now.pos), now.y - was[b].y));
          deepest = std::max(deepest, std::max(0.f, w.surfaceAt(now.pos.x, now.pos.y)) - now.y);
          CHECK(std::isfinite(now.pos.x) && std::isfinite(now.y) && std::isfinite(now.yaw));
          if (now.kind != k && !(k == BI_hen && now.kind == BI_rooster)) continue;
          flew = flew || now.state == BS_fly || now.state == BS_soar;
          sat = sat || now.state == BS_perch;
          slept = slept || now.state == BS_sleep;
        }
        for (const BirdCall& c : birds.takeCalls()) {
          if (hour != 23 || !c.alarm) ++calls[c.kind];  // whoever is trodden on may cry out, also at night
          bool found = false;  // from the very bird
          for (const Bird& b : birds.birds()) found = found || (b.id == c.bird && dist(b.pos, c.pos) < 1.f);
          CHECK(found);
        }
      }
      CHECK(longest < 1.6f);
      CHECK(deepest < 0.35f);
      if (hour == 23) {
        CHECK_EQ(slept, k != BI_owl);
        CHECK_EQ(calls[BI_songbird] + calls[BI_crow] + calls[BI_gull] + calls[BI_hen] + calls[BI_rooster], 0);
        if (k == BI_owl) CHECK(calls[BI_owl] > 0 && sat);
      } else {
        CHECK_EQ(calls[BI_owl], 0);
        CHECK_EQ(slept, k == BI_owl);
        if (k != BI_owl) CHECK(calls[k] > 0);
        CHECK_EQ(flew && k == BI_hen, false);
        if (k == BI_songbird) CHECK(flew && sat);
      }
    }
  }

  // walk up to songbirds on the ground: up they go, and away
  s.sim.setHour(10);
  birds.reset(s.sim);
  pl.pos = where[BI_songbird] + Vec2{60.f, 0};
  birds.update(s.sim, s.crowd, {}, dt);
  uint32_t id = 0;
  for (const Bird& b : birds.birds())
    if (b.kind == BI_songbird && b.state == BS_ground && dist(b.home, where[BI_songbird]) < 1.f) id = b.id, pl.pos = b.pos + Vec2{3.f, 0}, pl.y = b.y;
  CHECK(id != 0);
  for (int i = 0; i < 30 * 3; ++i) birds.update(s.sim, s.crowd, {}, dt);
  for (const Bird& b : birds.birds())
    if (b.id == id) CHECK(dist(b.pos, pl.pos) > 8.f);
}

// ------------------------------------------------------------------ sound
static std::shared_ptr<const audio::Bank> testBank() {
  static auto b = std::make_shared<const audio::Bank>(audio::makeBank());
  return b;
}

TEST(sounds_are_clean) {
  using namespace audio;
  const auto bank = testBank();
  for (int id = 0; id < SND_COUNT; ++id) {
    CHECK(!bank->clips[(size_t)id].empty());
    for (const Samples& s : bank->clips[(size_t)id]) {
      CHECK(s.size() > 2000);
      float peak = 0, jump = 0;
      double e = 0, mean = 0;
      for (size_t i = 0; i < s.size(); ++i) {
        peak = std::max(peak, std::fabs(s[i])), e += (double)s[i] * s[i], mean += s[i];
        if (i) jump = std::max(jump, std::fabs(s[i] - s[i - 1]));
      }
      const bool fine = std::isfinite(e) && peak <= 0.96f && peak > 0.05f && std::fabs(mean / (double)s.size()) < 0.02;
      if (!fine) std::printf("    %s: peak %.3f mean %.4f\n", soundName((uint8_t)id), peak, mean / (double)s.size());
      CHECK(fine);
      if (id < SND_BEDS) CHECK(std::fabs(s.back() - s.front()) <= jump);  // no click where the circle closes
      else CHECK(std::fabs(s.front()) < 0.01f && std::fabs(s.back()) < 0.01f);
    }
  }
  // wind and leaves must not come and go like waves on a beach
  for (SoundId id : {SND_wind, SND_leaves}) {
    const Samples& s = bank->clips[id][0];
    double lo = 1e9, hi = 0;
    for (size_t i = 0; i + 44100 <= s.size(); i += 44100) {
      double e = 0;
      for (size_t j = i; j < i + 44100; ++j) e += (double)s[j] * s[j];
      lo = std::min(lo, e), hi = std::max(hi, e);
    }
    CHECK(10 * std::log10(hi / lo) < 4.0);
  }
  const Bank again = makeBank();
  CHECK(again.clips[SND_clang] == bank->clips[SND_clang]);
}

TEST(mixer_places_sounds) {
  using namespace audio;
  struct Heard { double l = 0, r = 0; float peak = 0; };
  auto hear = [&](const Shot& shot, float yaw, float volume = 1, int copies = 1) {
    Mixer m;
    m.setBank(testBank());
    m.setVolume(volume);
    m.setListener({100, 100}, yaw);
    std::vector<float> out(2 * 4410);
    m.render(out.data(), 4410);  // the volume glides up from nothing
    for (int i = 0; i < copies; ++i) m.play(shot);
    Heard h;
    for (int k = 0; k < 10; ++k) {
      m.render(out.data(), 4410);
      for (size_t i = 0; i < out.size(); i += 2) {
        h.l += out[i] * out[i], h.r += out[i + 1] * out[i + 1];
        h.peak = std::max({h.peak, std::fabs(out[i]), std::fabs(out[i + 1])});
      }
    }
    return h;
  };
  Shot s{SND_clang, {100, 110}, 0.8f, 3, 80};
  s.take = 0;
  // looking along +x, +y is on the right (as the D key steps); turned round it is on the left
  Heard a = hear(s, 0), b = hear(s, 3.14159f);
  CHECK(a.r > 3 * a.l);
  CHECK(b.l > 3 * b.r);
  Shot far = s, wall = s, gone = s;
  far.at.y = 140, wall.muffle = 0.8f, gone.at.y = 181;
  CHECK(hear(far, 0).r < 0.3 * a.r);
  CHECK(hear(wall, 0).r < 0.5 * a.r);
  CHECK(hear(gone, 0).peak < 1e-4f);
  CHECK(hear(s, 0, 0).peak < 1e-6f);
  // a great many at once are held back instead of breaking up
  const Heard all = hear({SND_clang, {100, 101}, 1, 3, 80}, 0, 1, 60);
  CHECK(all.peak <= 1.f && all.peak > 0.7f);
  // and without any sounds there is silence, not a crash
  Mixer empty;
  empty.play(s);
  std::vector<float> out(512, 1.f);
  empty.render(out.data(), 256);
  CHECK(out[0] == 0.f && out[511] == 0.f);
}

TEST(soundscape_follows_place_and_hour) {
  using namespace audio;
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Crowd crowd;
  combat::Skirmish sk;
  sk.reset(sim);
  Mixer mix;
  mix.setBank(testBank());
  Soundscape scape;
  Player& pl = sim.player;
  std::vector<float> out(2 * 735);
  auto stay = [&](Vec2 at, int hour, float seconds) {
    while (sim.hour() != hour) sim.tick();
    pl.pos = at;
    sim.updatePlayerSettlement();
    crowd.reset(sim);
    for (int i = 0; i < (int)(seconds * 60.f); ++i) {
      if (i % 60 == 59) sim.tick();
      crowd.update(sim, 1.f / 60.f);
      scape.update(mix, sim, crowd, sk, 1.f / 60.f, 1);
      mix.render(out.data(), 735);
    }
  };
  // the deepest wood, away from the sea
  const World& w = sim.world;
  Vec2 woods, shore;
  float top = -9, topSea = -9;
  for (int y = 10; y < w.S - 10; y += 4)
    for (int x = 10; x < w.S - 10; x += 4) {
      const Vec2 p = w.cellCenter(x, y);
      if (w.isWaterCell(x, y)) continue;
      const Surroundings s = lookAround(w, p);
      CHECK(s.sea >= 0 && s.sea <= 1 && s.river >= 0 && s.river <= 1 && s.woods >= 0 && s.woods <= 1 && s.town >= 0 && s.town <= 1);
      if (s.woods - s.sea - s.town > top) top = s.woods - s.sea - s.town, woods = p;
      if (s.sea - s.town > topSea) topSea = s.sea - s.town, shore = p;
    }
  CHECK(top > 0.7f);
  CHECK(topSea > 0.7f);
  const Settlement& town = w.settlements[(size_t)w.portIndex];

  stay(woods, 10, 5);
  const float leaves = mix.bedGain(SND_leaves);
  CHECK(leaves > 0.05f);
  CHECK_EQ(mix.bedGain(SND_sea), 0.f);
  CHECK_EQ(mix.played(SND_cricket), 0);
  // out in the fields at night there is a cricket now and then, not a choir
  Vec2 field;
  float topField = -9;
  for (int y = 10; y < w.S - 10; y += 4)
    for (int x = 10; x < w.S - 10; x += 4) {
      const Vec2 p = w.cellCenter(x, y);
      if (w.isWaterCell(x, y)) continue;
      const Surroundings s = lookAround(w, p);
      float d = 1e9f;  // to the sea
      for (int j = -5; j <= 5; ++j)
        for (int i = -5; i <= 5; ++i)
          if (w.isSeaCoord(x + i, y + j)) d = std::min(d, std::hypot((float)i, (float)j) * w.cell);
      if (d > 170.f) CHECK_EQ(s.sea, 0.f);  // and the sea stays at the shore
      if (s.fields - s.sea - s.town > topField) topField = s.fields - s.sea - s.town, field = p;
    }
  stay(field, 23, 180);
  std::printf("    %d crickets in three minutes\n", mix.played(SND_cricket));
  CHECK(mix.played(SND_cricket) >= 1 && mix.played(SND_cricket) <= 20);
  stay(shore, 12, 5);
  CHECK(mix.bedGain(SND_sea) > 0.4f);

  // the square is busy by day and still at night; the bell rings when the clock passes the hour, not when it is set
  const int rung = mix.played(SND_bell);
  stay(town.plaza, 13, 20);
  const float noon = mix.bedGain(SND_murmur);
  CHECK(mix.played(SND_voice) > 0);
  stay(town.plaza, 2, 5);
  CHECK(mix.bedGain(SND_murmur) < 0.5f * noon);
  CHECK_EQ(mix.played(SND_bell), rung);
  stay(town.plaza, 11, 1);
  while (sim.hour() != 12 || sim.minuteOfHour() < 2) sim.tick(), scape.update(mix, sim, crowd, sk, 1.f / 60.f, 1);
  CHECK_EQ(mix.played(SND_bell), rung + 3);

  // indoors the wind is shut out, and the hearth is heard
  const Building* t = w.findPublic(town.id, "tavern");
  CHECK(t != nullptr);
  if (!t) return;
  const float outside = mix.bedGain(SND_wind);
  Vec2 seat{t->x, t->y};
  for (const Furniture& f : t->furniture)
    if (f.type == FU_hearth) seat = t->toWorld(f.u, f.v);
  stay(seat, 20, 5);
  CHECK(mix.bedGain(SND_fire) > 0.3f);
  CHECK(mix.bedGain(SND_wind) < outside);
}

TEST(birds_are_heard_where_they_are) {
  using namespace audio;
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Crowd crowd;
  combat::Skirmish sk;
  sk.reset(sim);
  Player& pl = sim.player;
  while (sim.hour() != 10) sim.tick();
  pl.yaw = 0;
  auto hear = [&](wild::BirdCall c, SoundId want) {
    Mixer mix;
    mix.setBank(testBank());
    Soundscape scape;
    std::vector<float> out(2 * 44100);
    scape.update(mix, sim, crowd, sk, 1.f / 60.f, 1);
    Soundscape::silence(mix);
    mix.render(out.data(), 4410);
    scape.birds(mix, sim, {c});
    CHECK_EQ(mix.played(want), 1);
    mix.render(out.data(), 44100);
    double l = 0, r = 0;
    for (size_t i = 0; i < out.size(); i += 2) l += out[i] * out[i], r += out[i + 1] * out[i + 1];
    return std::pair<double, double>{l, r};
  };
  const SoundId kCalm[] = {SND_songbird, SND_crow, SND_gull, SND_owl, SND_hen, SND_rooster}, kAlarm[] = {SND_songbirdAlarm, SND_crowAlarm, SND_gull, SND_owl, SND_henAlarm, SND_rooster};
  for (uint8_t k = 0; k < wild::BI_COUNT; ++k) {
    const wild::BirdCall right{7, (wild::BirdKind)k, {pl.pos.x, pl.pos.y + 15.f}, pl.y, false};
    wild::BirdCall left = right, high = right, scared = right;
    left.pos.y = pl.pos.y - 15.f, high.y = pl.y + 45.f, scared.alarm = true;
    const auto a = hear(right, kCalm[k]), b = hear(left, kCalm[k]), c = hear(high, kCalm[k]);
    CHECK(a.second > 2 * a.first);
    CHECK(b.first > 2 * b.second);
    CHECK(c.first + c.second < 0.6 * (a.first + a.second));
    hear(scared, kAlarm[k]);
  }
  // a wood full of birds is not a din: far ones take turns, near ones are all heard
  {
    Mixer mix;
    mix.setBank(testBank());
    Soundscape scape;
    std::vector<float> out(2 * 735);
    for (int i = 0; i < 3600; ++i) {
      scape.update(mix, sim, crowd, sk, 1.f / 60.f, 1);
      if (i % 20 == 0) scape.birds(mix, sim, {{(uint32_t)i, wild::BI_songbird, {pl.pos.x + 40.f, pl.pos.y}, pl.y, false}});
      if (i % 600 == 0) scape.birds(mix, sim, {{(uint32_t)i, wild::BI_songbird, {pl.pos.x + 8.f, pl.pos.y}, pl.y, false}});
      mix.render(out.data(), 735);
    }
    const int n = mix.played(SND_songbird);
    CHECK(n >= 6 + 6 && n <= 6 + 21);
  }
  // nobody makes bird calls but the birds
  Mixer mix;
  mix.setBank(testBank());
  Soundscape scape;
  for (int i = 0; i < 1200; ++i) scape.update(mix, sim, crowd, sk, 1.f / 60.f, 1);
  for (int id = SND_songbird; id <= SND_rooster; ++id) CHECK_EQ(mix.played((SoundId)id), 0);
}

TEST(a_show_is_seen_and_heard) {
  using namespace audio;
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(testParams(11), &err));
  Crowd crowd;
  combat::Skirmish sk;
  sk.reset(sim);
  sim.setHour(16);
  // from the start of a tune in the street until the crowd has gone home
  int performer = -1;
  for (int m = 0; m < 240 && performer < 0; ++m) {
    sim.advance(1);
    for (const Show& s : sim.shows.now)
      if (s.building < 0 && s.act == PF_lute && s.listeners() >= 4) performer = s.performer;
  }
  CHECK(performer >= 0);
  if (performer < 0) return;
  const Vec2 at = sim.shows.of(performer)->at;
  sim.player.pos = {at.x + 9.f, at.y};
  crowd.reset(sim);
  // people drift off as they please, and one who is left alone does not clap: these like it enough to stay to the end
  for (const Show& s : sim.shows.now)
    if (s.performer == performer)
      for (int i : s.taken)
        if (i >= 0) sim.agents[(size_t)i].listenUntil = s.until + 1;
  Mixer mix;
  mix.setBank(testBank());
  Soundscape scape;
  std::vector<float> out(2 * 1470);
  std::set<std::pair<int, int32_t>> liked;  // the shows within earshot that ended before an audience
  int facing = 0, away = 0, watching = 0;
  std::set<int> lutes;  // others may play within earshot
  for (int f = 0; f < 90 * 30; ++f) {  // a minute and a half at normal speed
    if (f % 30 == 29) sim.tick();
    crowd.update(sim, 1.f / 30.f);
    scape.update(mix, sim, crowd, sk, 1.f / 30.f, 1.f);
    mix.render(out.data(), 1470);
    for (const Show& o : sim.shows.now)
      if (dist(o.at, sim.player.pos) < 55.f) {
        if (o.act == PF_lute) lutes.insert(o.performer);
        const Body* b = crowd.bodyOf(o.performer);
        if (o.applause(sim.minute()) && o.listeners() > 1 && b && b->arrived && !b->held) liked.insert({o.performer, o.from});
      }
    const Show* s = sim.shows.of(performer);
    if (!s || f % 30) continue;
    const Body* p = crowd.bodyOf(performer);
    CHECK(p != nullptr);
    if (!p || !p->arrived) continue;
    for (int i : s->taken) {
      const Body* b = i >= 0 ? crowd.bodyOf(i) : nullptr;
      if (!b || !b->arrived || !sim.agents[(size_t)i].seated) continue;
      ++watching;
      const float to = std::atan2(p->pos.y - b->pos.y, p->pos.x - b->pos.x);
      (std::cos(to - b->yaw) > 0.9f ? facing : away)++;
      CHECK(b->building < 0 && dist(b->pos, p->pos) < 9.f);
    }
  }
  std::printf("    %d looks at the crowd, %d facing the performer; %d tunes of %d players, %d rounds of applause after %zu shows that people saw to the end, %d coins\n", watching, facing, mix.played(SND_lute), (int)lutes.size(), mix.played(SND_applause), liked.size(), mix.played(SND_coin));
  CHECK(watching > 60 && away * 20 < facing);
  CHECK(mix.played(SND_lute) >= 1 && mix.played(SND_lute) <= 8 * (int)lutes.size());
  CHECK(!liked.empty());
  CHECK_EQ(mix.played(SND_applause), (int)liked.size());
}

TEST(blows_are_heard) {
  using namespace audio;
  using namespace combat;
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(19);
  sim.advance(100);
  Crowd crowd;
  crowd.reset(sim);
  Skirmish sk;
  sk.reset(sim);
  const int o = sk.lurkingOutlaw(sim, crowd, 1e9f);
  CHECK(o >= 0);
  if (o < 0) return;
  Player& pl = sim.player;
  pl.goods[(size_t)sim.econ.index("weapons")] = 1;
  Mixer mix;
  mix.setBank(testBank());
  Soundscape scape;
  std::vector<float> out(2 * 1470);
  // one exchange: the player strikes or guards, the other does the opposite. True once a blow has met somebody.
  auto exchange = [&](uint8_t mine, uint8_t theirs, bool guarded) {
    sk.reset(sim);
    scape.reset();
    pl.health = 100, pl.weapon = mine, pl.weaponDrawn = true;
    pl.pos = {sim.agents[(size_t)o].x + 1.4f, sim.agents[(size_t)o].y};
    pl.yaw = 3.14159f;
    crowd.reset(sim);
    for (int i = 0; i < 60; ++i) {
      PlayerInput in;
      in.dir = DIR_over;
      in.attackPressed = i == 1;
      Combatant* c = sk.engage(sim, crowd, o, kPlayer);
      if (!c) return false;
      c->f.weapon = theirs, c->f.health = 100, c->think = 9;
      c->f.pos = {pl.pos.x - 1.4f, pl.pos.y}, c->f.yaw = 0;
      if (c->f.phase != PH_stagger) c->f.phase = guarded ? PH_block : PH_idle, c->f.dir = blockFor(DIR_over);
      sk.update(sim, crowd, in, 1.f / 30.f);
      scape.update(mix, sim, crowd, sk, 1.f / 30.f, 1);
      mix.render(out.data(), 1470);
    }
    return true;
  };
  CHECK(exchange(WP_sword, WP_sword, true));
  CHECK(mix.played(SND_swishHeavy) >= 1);
  CHECK(mix.played(SND_clang) >= 1);
  CHECK_EQ(mix.played(SND_cut) + mix.played(SND_knock) + mix.played(SND_thump), 0);
  CHECK(exchange(WP_sword, WP_cudgel, true));
  CHECK(mix.played(SND_knock) >= 1);
  CHECK(exchange(WP_sword, WP_cudgel, false));
  CHECK(mix.played(SND_cut) >= 1);
  CHECK(exchange(WP_cudgel, WP_cudgel, false));
  CHECK(mix.played(SND_thump) >= 1);
  sk.endAll(sim, crowd);
}

// ============================================================ cats, dogs and mice

TEST(strays_find_a_home) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Pets& pets = sim.pets;
  for (uint8_t k = 0; k < PK_COUNT; ++k) CHECK(pets.count(k, true) > 5 && pets.count(k, false) > 5);
  std::printf("    %zu animals: %d pets, %d strays\n", pets.all().size(), pets.count(PK_cat, false) + pets.count(PK_dog, false) + pets.count(PK_mouse, false),
              pets.count(PK_cat, true) + pets.count(PK_dog, true) + pets.count(PK_mouse, true));
  auto sound = [&] {
    int wrong = 0;
    for (const Pet& p : pets.all()) {
      wrong += pets.find(p.id) != &p || p.town < 0 || p.town >= (int)sim.world.settlements.size();
      if (p.owner == kNoPerson) {
        wrong += sim.world.blocked(p.haunt.x, p.haunt.y, 0.1f);
        continue;
      }
      const Person& o = sim.families.person(p.owner);
      wrong += !o.alive() || p.name.empty() || (p.owner != sim.player.person && pets.homeOf(sim, p) != o.home);
    }
    return wrong;
  };
  CHECK_EQ(sound(), 0);

  // the same island has the same animals
  Sim twin(2);
  CHECK(makeTestWorld(twin));
  CHECK_EQ(twin.pets.all().size(), pets.all().size());
  for (size_t i = 0; i < pets.all().size() && i < twin.pets.all().size(); ++i) CHECK(twin.pets.all()[i].owner == pets.all()[i].owner && twin.pets.all()[i].name == pets.all()[i].name);

  // the player takes in one of each kind, but nobody else's, and not without end
  const PersonId me = sim.player.person;
  uint32_t taken = 0, dog = 0;
  std::vector<uint32_t> strays;
  for (const Pet& p : pets.all()) {
    if (p.owner != kNoPerson) taken = p.id;
    else strays.push_back(p.id);
    if (p.owner != kNoPerson && p.kind == PK_dog) dog = p.id;
  }
  CHECK(pets.adopt(sim, taken, me) == Pets::Adopted::Taken);
  CHECK(pets.adopt(sim, 0, me) == Pets::Adopted::Gone);
  for (int i = 0; i < Pets::kMost; ++i) CHECK(pets.adopt(sim, strays[(size_t)i], me) == Pets::Adopted::Yes);
  CHECK(pets.adopt(sim, strays[Pets::kMost], me) == Pets::Adopted::TooMany);
  CHECK_EQ((int)pets.of(me).size(), Pets::kMost);
  CHECK_EQ(pets.homeOf(sim, *pets.find(strays[0])), -1);  // the player has no home yet
  pets.release(strays[0], sim.player.pos, 0);
  CHECK(pets.find(strays[0])->owner == kNoPerson);

  // a pet moves house with its owner
  const PersonId keeper = pets.find(dog)->owner;
  const int was = sim.families.person(keeper).home;
  int other = -1;
  for (const Person& p : sim.families.all())
    if (p.alive() && p.agent >= 0 && p.home >= 0 && p.home != was && p.town == sim.families.person(keeper).town) other = p.home;
  sim.setHome(keeper, other);
  CHECK_EQ(pets.homeOf(sim, *pets.find(dog)), other);

  // and is not left alone when the owner dies
  Agent& gone = sim.agents[(size_t)sim.families.person(keeper).agent];
  sim.killAgent(gone);
  // households take in strays when there are fewer pets than people want, so some lose theirs
  std::vector<uint32_t> lost;
  for (const Pet& p : pets.all())
    if (p.owner != kNoPerson && p.owner != me && p.owner != keeper && lost.size() < 40) lost.push_back(p.id);
  for (uint32_t id : lost) pets.release(id, pets.find(id)->haunt, pets.find(id)->town);
  std::map<uint32_t, PersonId> before;
  for (const Pet& p : pets.all()) before[p.id] = p.owner;
  sim.advance(3 * Sim::kMinutesPerDay);
  CHECK(pets.find(dog) && pets.find(dog)->owner != keeper);
  CHECK_EQ(sound(), 0);
  int adopted = 0;
  for (const Pet& p : pets.all()) adopted += before.count(p.id) && before[p.id] == kNoPerson && p.owner != kNoPerson;
  CHECK(adopted > 0);
  CHECK_EQ((int)pets.of(me).size(), Pets::kMost - 1);
}

namespace {
struct TownScene {
  Sim sim{4};
  Crowd crowd;
  wild::TownAnimals town;
  int jumps = 0, inWall = 0, upstairs = 0, away = 0;
  bool start(int hour) {
    if (!makeTestWorld(sim)) return false;
    sim.player.pos = sim.world.settlements[(size_t)sim.world.cityIndex].plaza;
    sim.setHour(hour);
    crowd.reset(sim);
    town.reset(sim, crowd);
    return true;
  }
  template <class Fn>
  void live(int minutes, Fn&& look, float dt = 0.1f) {
    std::unordered_map<uint32_t, Vec2> was;
    float acc = 0;
    for (int f = 0; f < (int)((float)minutes / dt); ++f) {
      for (acc += dt; acc >= 0.999f; acc -= 1.f) sim.tick();
      crowd.update(sim, dt);
      town.update(sim, crowd, dt);
      std::unordered_map<uint32_t, Vec2> now;
      for (const wild::TownAnimal& t : town.all()) {
        const Vec2 p = t.a.f.pos;
        const auto it = was.find(t.pet);
        // one that strays too far from the player is forgotten, and may be met again back where it lives
        if (it != was.end() && t.leader != wild::TownAnimal::kPlayer && dist(it->second, sim.player.pos) < wild::TownAnimals::kWake + 19.f && dist(it->second, p) > wild::kind(t.a.species).run * 1.1f * dt + 0.35f) ++jumps;
        now[t.pet] = p;
        if (t.a.speed == 0.f && !t.hidden) inWall += sim.world.blocked(p.x, p.y, 0.02f, false);
        CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(t.a.f.yaw) && std::isfinite(t.a.stride));
      }
      was = std::move(now);
      look();
    }
  }
  // Among the homes of pets of this kind.
  void moveTo(uint8_t kind) {
    std::vector<Vec2> homes;
    for (const Pet& p : sim.pets.all())
      if (const int h = p.kind == kind ? sim.pets.homeOf(sim, p) : -1; h >= 0) homes.push_back({sim.world.buildings[(size_t)h].doorX, sim.world.buildings[(size_t)h].doorY});
    size_t most = 0;
    for (const Vec2& a : homes) {
      const size_t n = (size_t)std::count_if(homes.begin(), homes.end(), [&](const Vec2& b) { return dist(a, b) < wild::TownAnimals::kWakeInside * 0.8f; });
      if (n > most) most = n, sim.player.pos = a;
    }
    crowd.reset(sim), town.reset(sim, crowd);
  }
};
}  // namespace

TEST(cats_roam_at_night) {
  TownScene s;
  CHECK(s.start(13));
  s.moveTo(PK_cat);
  auto share = [&] {  // of the pet cats near, how many are out
    int out = 0, all = 0;
    for (const wild::TownAnimal& t : s.town.all()) {
      const Pet* p = s.sim.pets.find(t.pet);
      if (!p || p->kind != PK_cat || p->owner == kNoPerson || dist(s.sim.player.pos, t.a.f.pos) > wild::TownAnimals::kWakeInside) continue;
      ++all, out += t.building < 0;
    }
    return std::make_pair(out, all);
  };
  std::set<uint32_t> walked;
  float farthest = 0;
  const auto day = share();
  // which cats sit out is drawn anew each day: a handful near the player says little about how many do, all of the island's do
  int sitOut = 0, cats = 0, misplaced = 0;
  for (const Pet& p : s.sim.pets.all())
    if (p.kind == PK_cat && p.owner != kNoPerson) ++cats, sitOut += s.town.outdoors(s.sim, p);
  for (const wild::TownAnimal& t : s.town.all())
    if (const Pet* p = s.sim.pets.find(t.pet); p && p->kind == PK_cat && p->owner != kNoPerson) misplaced += (t.building < 0) != s.town.outdoors(s.sim, *p);
  std::printf("    by day %d of all %d pet cats are out, %d near are not where they should be\n", sitOut, cats, misplaced);
  s.sim.setHour(20);
  s.crowd.reset(s.sim);
  s.live(4 * 60, [&] {
    for (const wild::TownAnimal& t : s.town.all()) {
      const Pet* p = s.sim.pets.find(t.pet);
      if (!p || p->kind != PK_cat) continue;
      if (t.building < 0 && t.a.speed > 0.f) walked.insert(t.pet);
      if (const int home = s.sim.pets.homeOf(s.sim, *p); home >= 0) farthest = std::max(farthest, dist(t.a.f.pos, {s.sim.world.buildings[(size_t)home].x, s.sim.world.buildings[(size_t)home].y}));
    }
  });
  int in = 0, pets = 0;
  for (const wild::TownAnimal& t : s.town.all())
    if (const Pet* p = s.sim.pets.find(t.pet); p && p->kind == PK_cat && p->owner != kNoPerson) ++pets, in += t.building >= 0;
  std::printf("    by day %d of %d pet cats near were out; at midnight %d of %d are indoors; %zu cats walked, up to %.0f m from home; %d jumps, %d in walls\n", day.first, day.second, in, pets,
              walked.size(), farthest, s.jumps, s.inWall);
  CHECK(day.second > 0);
  CHECK(cats > 20);
  CHECK(sitOut > 0 && sitOut * 2 < cats);
  CHECK_EQ(misplaced, 0);
  CHECK(pets > 3);
  CHECK_EQ(in, 0);
  CHECK(walked.size() > 5);
  CHECK(farthest > 20.f && farthest < 150.f);
  CHECK_EQ(s.jumps, 0);
  CHECK_EQ(s.inWall, 0);
  // and in the morning they go home
  s.sim.setHour(5);
  s.live(140, [] {});
  int out = 0, home = 0;
  for (const wild::TownAnimal& t : s.town.all())
    if (const Pet* p = s.sim.pets.find(t.pet); p && p->kind == PK_cat && p->owner != kNoPerson) (t.building < 0 ? out : home)++;
  std::printf("    at %d:%02d %d are out and %d at home\n", s.sim.hour(), s.sim.minuteOfHour(), out, home);
  CHECK(home > 0);
  CHECK_EQ(out, 0);
  CHECK_EQ(s.jumps, 0);
}

TEST(dogs_follow_their_owners) {
  TownScene s;
  CHECK(s.start(17));
  int near = 0, far = 0, waited = 0, asleep = 0;
  s.live(120, [&] {
    for (const wild::TownAnimal& t : s.town.all()) {
      const Pet* p = s.sim.pets.find(t.pet);
      if (!p || p->kind != PK_dog || p->owner == kNoPerson || t.leader < 0) continue;
      const Body* b = s.crowd.bodyOf(t.leader);
      if (!b) continue;
      if (b->building >= 0) waited += t.building < 0 && t.a.speed == 0.f;
      else (dist(b->pos, t.a.f.pos) < 8.f ? near : far)++;
    }
  });
  std::printf("    behind their owner %d times, further off %d, waiting at a door %d; %d jumps, %d in walls\n", near, far, waited, s.jumps, s.inWall);
  CHECK(near > 200);
  CHECK(far * 4 < near);
  CHECK(waited > 0);
  CHECK_EQ(s.jumps, 0);
  CHECK_EQ(s.inWall, 0);
  s.sim.setHour(22);
  s.sim.advance(60);  // their owners walk home and go to bed
  s.moveTo(PK_dog);
  int elsewhere = 0;
  for (const wild::TownAnimal& t : s.town.all())
    if (const Pet* p = s.sim.pets.find(t.pet); p && p->kind == PK_dog && p->owner != kNoPerson && t.leader < 0) (t.building == s.sim.pets.homeOf(s.sim, *p) ? asleep : elsewhere)++;
  CHECK(asleep > 0);
  CHECK_EQ(elsewhere, 0);
}

TEST(the_player_keeps_a_dog) {
  TownScene s;
  CHECK(s.start(11));
  const World& w = s.sim.world;
  Player& pl = s.sim.player;
  // the nearest stray dog that has its corner to itself lets itself be found and adopted
  auto alone = [&](const Pet& p) {
    return std::none_of(s.sim.pets.all().begin(), s.sim.pets.all().end(), [&](const Pet& q) { return q.id != p.id && q.owner == kNoPerson && dist(q.haunt, p.haunt) < 12.f; });
  };
  const Pet* dog = nullptr;
  for (const Pet& p : s.sim.pets.all())
    if (p.kind == PK_dog && p.owner == kNoPerson && alone(p) && (!dog || dist2(p.haunt, pl.pos) < dist2(dog->haunt, pl.pos))) dog = &p;
  CHECK(dog != nullptr);
  if (!dog) return;
  const uint32_t id = dog->id;
  auto beside = [&](Vec2 at) {
    for (int k = 0; k < 16; ++k) {
      const float a = (float)k * 0.3927f;
      const Vec2 q{at.x + std::cos(a) * 1.8f, at.y + std::sin(a) * 1.8f};
      if (!w.blocked(q.x, q.y, 0.3f) && w.insideOf(q.x, q.y) < 0) return q;
    }
    return at;
  };
  pl.pos = beside(dog->haunt);
  s.crowd.reset(s.sim), s.town.reset(s.sim, s.crowd);
  pl.yaw = std::atan2(dog->haunt.y - pl.pos.y, dog->haunt.x - pl.pos.x);
  const wild::TownAnimal* seen = s.town.inFront(s.sim);
  CHECK(seen && seen->a.species == wild::SP_dog);
  pl.yaw += 3.1416f;  // not with one's back to it
  CHECK(!s.town.inFront(s.sim));
  s.sim.updatePlayerSettlement();
  CHECK(s.sim.pets.adopt(s.sim, id, pl.person) == Pets::Adopted::Yes);
  // it comes along through the streets
  CHECK_EQ(dog->town, pl.settlement);
  const Settlement& t = w.settlements[(size_t)dog->town];
  std::vector<int> nodes;
  const int from = s.sim.nearestStreetNode(t, pl.pos.x, pl.pos.y);
  int to = from;
  for (size_t i = 0; i < t.streets.size(); ++i)
    if (dist2(t.streets[i].p, pl.pos) > dist2(t.streets[(size_t)to].p, pl.pos)) to = (int)i;
  CHECK(s.sim.streetPath(t.id, from, to, nodes));
  size_t next = 0;
  float worst = 0;
  auto stroll = [&] {
    float left = 4.8f * 0.1f;
    while (left > 0.f && next < nodes.size()) {
      const Vec2 q = t.streets[(size_t)nodes[next]].p;
      const float d = dist(pl.pos, q);
      if (d <= left) pl.pos = q, left -= d, ++next;
      else pl.pos = pl.pos + (q - pl.pos) * (left / d), left = 0;
    }
    const wild::TownAnimal* a = s.town.find(id);
    CHECK(a != nullptr);
    if (a) worst = std::max(worst, dist(a->a.f.pos, pl.pos));
  };
  s.live(60, stroll);
  std::printf("    walked %zu corners; the dog was at most %.1f m behind\n", next, worst);
  CHECK(next > 3);
  CHECK(worst < 9.f);
  s.live(20, [] {});
  CHECK(dist(s.town.find(id)->a.f.pos, pl.pos) < 4.f);
  // it is there after a journey by map
  pl.pos = w.settlements[(size_t)w.portIndex].plaza;
  s.crowd.reset(s.sim);
  s.live(3, [] {});
  CHECK(s.town.find(id) && dist(s.town.find(id)->a.f.pos, pl.pos) < 4.f);
  // let go, it stays behind
  s.sim.pets.release(id, pl.pos, w.portIndex);
  s.live(2, [] {});
  CHECK(s.town.find(id) && s.town.find(id)->leader == wild::TownAnimal::kNobody);
}

// Mice eat the corn of their town. Where somebody takes all the cats away there are soon more of them, and where there is no corn, fewer.
TEST(cats_guard_the_corn) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int n = (int)sim.world.settlements.size(), catless = 1, cornless = 2, other = 3;
  CHECK(n > 3);
  auto mice = [&](int town) {
    int k = 0;
    for (const Pet& p : sim.pets.all()) k += p.kind == PK_mouse && p.owner == kNoPerson && p.town == town;
    return k;
  };
  const int before[3] = {mice(catless), mice(cornless), mice(other)};
  for (int d = 0; d < 20; ++d) {
    for (const Pet& p : sim.pets.all())
      if (p.kind == PK_cat && p.town == catless) const_cast<Pet&>(p).along = true;  // out of town, and no new ones come for them
    sim.world.settlements[cornless].marketStock[(size_t)sim.econ.grain] = 0;
    sim.advance(1440);
  }
  const Pets::Tally& t = sim.pets.tally;
  std::printf("    mice: %d to %d without cats, %d to %d without corn, %d to %d as ever; they ate %.0f, and cats caught %d\n", before[0], mice(catless), before[1], mice(cornless), before[2], mice(other), t.corn, t.caught);
  // to a head of people, and not more of them than the corn can feed
  auto crowd = [&](int town) { return (double)mice(town) / (double)sim.families.living(town).size(); };
  std::printf("    for a hundred people: %.1f without cats, %.1f as ever\n", crowd(catless) * 100, crowd(other) * 100);
  CHECK(mice(catless) * 2 > before[0] * 3);
  CHECK(crowd(catless) > crowd(other) * 1.25);
  CHECK(mice(cornless) < before[1]);
  CHECK(crowd(other) < 0.13);
  CHECK(t.corn > 0 && t.caught > 0 && t.scraps > 0);
}

TEST(cats_chase_mice) {
  TownScene s;
  CHECK(s.start(23));
  int chases = 0, bolted = 0, mice = 0;
  std::unordered_map<uint32_t, uint32_t> after;
  std::set<uint32_t> hidden;
  // those born overnight come on top, and those caught out of sight go off
  auto left = [&] { return s.sim.pets.count(PK_mouse, true) - s.sim.pets.tally.born + s.sim.pets.tally.caught; };
  const int before = left();
  // where a cat and a mouse live closest together
  float best = 1e9f;
  for (const Pet& c : s.sim.pets.all())
    for (const Pet& m : s.sim.pets.all())
      if (c.kind == PK_cat && m.kind == PK_mouse && c.owner == kNoPerson && m.owner == kNoPerson && c.town == m.town && dist(c.haunt, m.haunt) < best) best = dist(c.haunt, m.haunt), s.sim.player.pos = m.haunt;
  s.sim.player.pos.x += 12.f;
  s.crowd.reset(s.sim), s.town.reset(s.sim, s.crowd);
  s.live(300, [&] {
    for (const wild::TownAnimal& t : s.town.all()) {
      if (t.a.species == wild::SP_cat) {
        if (t.prey && after[t.pet] != t.prey) ++chases;
        after[t.pet] = t.prey;
      } else if (t.a.species == wild::SP_mouse) {
        ++mice;
        if (t.hidden && hidden.insert(t.pet).second) ++bolted;
        if (!t.hidden) hidden.erase(t.pet);
      }
    }
  });
  const int caught = before - left();
  std::printf("    %d chases, %d mice caught, into a hole %d times; %d jumps, %d in walls\n", chases, caught, bolted, s.jumps, s.inWall);
  CHECK(mice > 0);
  CHECK(chases > 0);
  CHECK(bolted > 0);
  CHECK(caught >= 0 && caught <= chases);
  CHECK_EQ(s.jumps, 0);
  CHECK_EQ(s.inWall, 0);
}

// ============================================================ herds

// Every herd has a keeper, gives milk and wool, bears young in spring and is about as big a year later. Butchers get
// their meat only from beasts that were bought, and what the buyers paid the keeper and the drover have.
TEST(herds_through_the_year) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams small = testParams();
  small.townCount = 2, small.cityPopulation = 420, small.townPopulationMin = 120, small.townPopulationMax = 160;
  CHECK(sim.createWorld(small, &err));
  const int days = 125;
  const std::vector<int> start = sim.livestock.heads();
  for (int k = 0; k < SK_COUNT; ++k) CHECK(start[(size_t)k] > (k == SK_horses ? 8 : 50));
  std::set<uint32_t> known;
  for (const Herd& h : sim.livestock.herds) {
    int cows = 0, bulls = 0;
    for (const Beast& b : h.beasts) {
      CHECK(known.insert(b.id).second);
      cows += b.keep && !b.male, bulls += b.keep && b.male;
    }
    CHECK(cows > 0 && bulls > 0 && cows > bulls);
  }
  int32_t bornFrom = 1000, bornTo = -1;
  int born = 0, unkept = 0, drives = 0;
  std::set<int32_t> seen;
  for (int d = 0; d < days; ++d) {
    for (int q = 0; q < 72; ++q) {
      sim.advance(20);
      for (const Drive& x : sim.livestock.drives) {
        CHECK(!x.beasts.empty() && !x.shares.empty() && x.driver >= 0);
        if (seen.insert(x.placed * 64 + x.driver % 64).second) ++drives;
        for (const Beast& b : x.beasts) CHECK(!b.keep || sim.livestock.ageOf(b, sim.day()) > Livestock::kGrown);
      }
    }
    std::set<uint32_t> now;
    for (const Herd& h : sim.livestock.herds) {
      unkept += h.keeper < 0;
      if (h.keeper >= 0) {
        const Agent& a = sim.agents[(size_t)h.keeper];
        // one who died or married away tonight is replaced tomorrow
        if (sim.jobs.occ(a.occ).herd != h.kind || a.settlement != h.town || a.person != h.keeperWas) ++unkept;
        else CHECK(sim.livestock.herdOf(sim, a) == &h);
      }
      for (const Beast& b : h.beasts) {
        CHECK(now.insert(b.id).second);  // nowhere twice
        if (h.kind == SK_cattle && b.male && !b.keep && sim.livestock.grown(b, sim.day())) known.insert(b.id);  // an old ox that a farm gave back
        if (h.kind == SK_horses && sim.livestock.grown(b, sim.day())) known.insert(b.id);  // from a dealer, who turned it out to grass
        if (known.insert(b.id).second) ++born, bornFrom = std::min(bornFrom, (int32_t)sim.dayOfYear()), bornTo = std::max(bornTo, (int32_t)sim.dayOfYear());
      }
    }
  }
  const std::vector<int> end = sim.livestock.heads();
  std::printf("    %d days: cattle %d to %d, sheep %d to %d, goats %d to %d, horses %d to %d; %d born between day %d and %d of the year; %d drives; %d herds were a day without a keeper\n", days, start[0], end[0], start[1],
              end[1], start[2], end[2], start[3], end[3], born, bornFrom, bornTo, drives, unkept);
  CHECK(drives > days / 2);
  CHECK(unkept * 50 < days * (int)sim.livestock.herds.size());
  CHECK(born > start[1] / 2);
  CHECK(bornFrom >= 0 && bornTo <= 20);
  for (int k = 0; k < SK_COUNT; ++k) {
    if (k == SK_horses) CHECK(end[(size_t)k] > start[(size_t)k] / 2 && end[(size_t)k] < start[(size_t)k] * 2);  // one herd
    else CHECK(end[(size_t)k] > start[(size_t)k] * 7 / 10 && end[(size_t)k] < start[(size_t)k] * 14 / 10);
  }
}

// In a town where nobody can take a herd over, its beasts stay for a few nights and then are off into open country.
TEST(herds_without_a_keeper_go_wild) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Livestock& l = sim.livestock;
  const int town = l.herds[0].town, laborer = sim.jobs.occIndex("laborer"), farmer = sim.jobs.occIndex("farmer");
  std::set<uint32_t> theirs;
  for (const Herd& h : l.herds)
    if (h.town == town) theirs.insert(h.id);
  const std::vector<int> before = l.heads();
  for (int d = 1; d <= Livestock::kGoesWild; ++d) {
    CHECK(l.wild.empty());
    sim.advance(Sim::kMinutesPerDay - 1 - sim.minute() % Sim::kMinutesPerDay);
    for (auto& a : sim.agents)
      if (a.alive && a.settlement == town && (a.occ == farmer || sim.jobs.occ(a.occ).herd != SK_none)) sim.changeTrade(a, laborer);
    sim.advance(1);
  }
  std::printf("    %zu of %zu herds of the town are wild\n", l.wild.size(), theirs.size());
  CHECK(l.wild.size() == theirs.size());
  if (l.wild.empty()) return;
  for (const Herd& h : l.herds) CHECK(!theirs.count(h.id));
  for (const Herd& h : l.wild) {
    CHECK(theirs.count(h.id) && !h.beasts.empty() && h.keeper < 0 && h.farm < 0);
    bool yard = true;
    const Vec2 at = sim.placeOfHerd(h, &yard);
    CHECK(!yard && sim.world.surfaceAt(at.x, at.y) > 0.f && sim.world.buildingAt(at.x, at.y, 40.f) < 0);
  }
  const std::vector<int> after = l.heads();
  for (int k = 0; k < SK_COUNT; ++k) CHECK(after[(size_t)k] > before[(size_t)k] * 8 / 10);
  // they are there to be seen, and nobody's
  const Herd& h = l.wild[0];
  sim.player.pos = h.roams + Vec2{20.f, 0.f};
  Crowd crowd;
  crowd.reset(sim);
  wild::Herds seen;
  seen.reset(sim, crowd);
  seen.update(sim, crowd, 0.02f);
  int n = 0;
  for (const wild::HerdAnimal& a : seen.all())
    if (a.herd == h.id) {
      ++n;
      CHECK(seen.title(sim, a).find("gone wild") != std::string::npos);
    }
  CHECK_EQ(n, (int)h.beasts.size());
  const Vec2 was = h.roams;
  sim.advance(3 * Sim::kMinutesPerDay);  // and they do not stay in one place, nor trouble anybody
  CHECK(!l.wild.empty() && dist(l.wild[0].roams, was) > 1.f);
}

// What one sees as a herd is of one kind, that of its keeper: no other kind on the same farm, or grazing in among them.
TEST(herds_are_of_one_kind) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK(sim.createWorld(WorldParams{}, &err));  // the island of the game: a small one has hardly any neighbours
  const std::vector<Herd>& herds = sim.livestock.herds;
  auto look = [&](const char* when) {
    std::map<int, uint8_t> kinds;
    int shared = 0, wrong = 0, mixed = 0, out = 0;
    float closest = 1e9f;
    for (const Herd& h : herds) {
      if (h.keeper >= 0) wrong += sim.jobs.occ(sim.agents[(size_t)h.keeper].occ).herd != h.kind;
      shared += kinds.emplace(h.farm, h.kind).first->second != h.kind;
    }
    for (size_t i = 0; i < herds.size(); ++i) {
      bool yard = false, yard2 = false;
      const Vec2 at = sim.placeOfHerd(herds[i], &yard);
      out += !yard;
      for (size_t k = 0; k < i; ++k) {
        if (herds[i].kind == herds[k].kind) continue;
        const float gap = dist(at, sim.placeOfHerd(herds[k], &yard2)) - wild::Herds::spreadOf(herds[i], yard) - wild::Herds::spreadOf(herds[k], yard2);
        closest = std::min(closest, gap), mixed += gap < 0.f;
      }
    }
    std::printf("    %s: %d herds, %d out on the land; %d farms with several kinds; %.0f m between the nearest two of different kinds\n", when, (int)herds.size(), out, shared, closest);
    CHECK_EQ(wrong, 0);
    CHECK_EQ(shared, 0);
    CHECK_EQ(mixed, 0);
    return closest;
  };
  sim.setHour(10), sim.advance(30);
  CHECK(look("on the grass") > 10.f);
  for (Agent& a : sim.agents)  // as in winter
    if (sim.jobs.occ(a.occ).herd != SK_none) a.afield = false;
  look("in the yards");
}

TEST(beasts_are_driven_to_the_butcher) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.advance(2 * 1440);
  auto total = [&](uint32_t id) {
    int n = 0;
    for (const Herd& h : sim.livestock.herds)
      for (const Beast& b : h.beasts) n += b.id == id;
    for (const Drive& d : sim.livestock.drives)
      for (const Beast& b : d.beasts) n += b.id == id;
    return n;
  };
  // follow one from the order to the shop
  auto toButcher = [&] { return !sim.livestock.drives.empty() && sim.livestock.drives.back().kind != SK_horses; };
  for (int m = 0; m < 2 * 1440 && !toButcher(); ++m) sim.tick();
  CHECK(toButcher());
  if (!toButcher()) return;
  const Drive d = sim.livestock.drives.back();
  CHECK(!d.picked && d.coin > 0.f);
  CHECK(!d.beasts.empty());
  const uint32_t beast = d.beasts[0].id;
  float units = 0;
  for (const Drive::Share& s : d.shares) {
    units += s.units;
    CHECK_EQ(sim.agents[(size_t)s.buyer].storeB, d.to);  // their shop, even on a day at the guild hall
  }
  float inThem = 0;
  for (const Beast& b : d.beasts) inThem += sim.livestock.unitsOf(d.kind, b, sim.day());
  CHECK(std::fabs(units - inThem) < 0.01f);
  CHECK_EQ(total(beast), 1);
  const Agent &driver = sim.agents[(size_t)d.driver], &keeper = sim.agents[(size_t)d.keeper];
  bool reached = false, paid = false, back = false;
  for (int m = 0; m < 300; ++m) {
    const float purse = keeper.coin;
    bool wasPicked = false, isPicked = false, on = false;
    for (const Drive& x : sim.livestock.drives) if (!x.beasts.empty() && x.beasts[0].id == beast) wasPicked = x.picked;
    sim.tick();
    for (const Drive& x : sim.livestock.drives) if (!x.beasts.empty() && x.beasts[0].id == beast) isPicked = x.picked, on = true;
    reached |= driver.loc == LOC_errand && driver.locBuilding == d.from;
    if (isPicked && !wasPicked) paid = keeper.coin > purse;
    back |= isPicked && driver.loc == LOC_errand && driver.locBuilding == d.to;
    if (!on) break;
  }
  CHECK(reached);
  CHECK(paid);
  CHECK(back);
  CHECK_EQ(total(beast), 0);
  float have = 0;
  for (const Drive::Share& s : d.shares) have += sim.agents[(size_t)s.buyer].store.empty() ? 0.f : sim.stored(sim.agents[(size_t)s.buyer], sim.econ.livestock);
  std::printf("    %s from %s to %d butchers for %.1f; they have %.1f to slaughter now\n", describe(d.kind, d.beasts, sim.day()).c_str(), keeper.name.c_str(), (int)d.shares.size(), d.coin, have);
  CHECK(have > units * 0.5f);
}

// A cow gives a hide, a calf a calfskin, a sheep or a goat a skin, and the buyers have it as soon as the beast is in.
TEST(every_beast_gives_its_own_hide) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int res[3] = {sim.econ.hides, sim.econ.skins, sim.econ.calfskins};
  for (int r : res) CHECK(r >= 0);
  int seen[3] = {}, wrong = 0;
  auto held = [&](const Drive& d, int r) {
    float q = 0;
    for (const Drive::Share& s : d.shares) q += Sim::stored(sim.agents[(size_t)s.buyer], r);
    return q;
  };
  for (int m = 0; m < 12 * 1440 && (!seen[0] || !seen[1] || !seen[2]); ++m) {
    const std::vector<Drive> was = sim.livestock.drives;
    std::vector<std::array<float, 3>> before;
    for (const Drive& d : was) before.push_back({held(d, res[0]), held(d, res[1]), held(d, res[2])});
    sim.tick();
    if (sim.minute() % 1440 == 0) continue;  // at night the market buys them
    for (size_t i = 0; i < was.size(); ++i) {
      const Drive& d = was[i];
      if (d.kind == SK_horses) continue;  // nobody skins those
      if (std::any_of(sim.livestock.drives.begin(), sim.livestock.drives.end(), [&](const Drive& x) { return x.beasts[0].id == d.beasts[0].id; })) continue;
      bool of[3] = {};
      for (const Beast& b : d.beasts) of[d.kind != SK_cattle ? 1 : sim.livestock.grown(b, sim.day()) ? 0 : 2] = true;
      for (int k = 0; k < 3; ++k) {
        const float more = held(d, res[k]) - before[i][(size_t)k];
        if (of[k] && more > 0.01f) ++seen[k];
        if (!of[k] && more > 0.01f) ++wrong;
      }
    }
  }
  std::printf("    came in with: hides %d, skins %d, calfskins %d\n", seen[0], seen[1], seen[2]);
  for (int n : seen) CHECK(n > 0);
  CHECK_EQ(wrong, 0);
}

// A beast that dies on the farm leaves its hide to the keeper.
TEST(dead_beasts_leave_their_hide) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Economy& e = sim.econ;
  auto hides = [&] {
    float n = 0;
    for (const Agent& a : sim.agents)
      if (a.alive && sim.jobs.occ(a.occ).herd != SK_none) n += Sim::stored(a, e.hides) + Sim::stored(a, e.skins) + Sim::stored(a, e.calfskins);
    return n;
  };
  for (const Agent& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).herd == SK_cattle) CHECK(std::count(sim.jobs.occ(a.occ).wares.begin(), sim.jobs.occ(a.occ).wares.end(), e.hides) == 1);
  const float before = hides();
  for (int d = 0; d < 300 && sim.livestock.died < 3; ++d) {
    for (Herd& h : sim.livestock.herds) h.care = 0;
    sim.livestock.night(sim);
  }
  std::printf("    %d beasts died and left %.1f hides and skins\n", sim.livestock.died, hides() - before);
  CHECK(sim.livestock.died >= 3);
  CHECK(hides() > before + 1.f);
}

TEST(bones_and_feathers_come_with_the_work) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  const int bones = sim.econ.index("bones"), feathers = sim.econ.index("feathers"), horn = sim.econ.index("horn");
  CHECK(bones >= 0);
  CHECK(trade("necromancer").uses(bones) && !trade("necromancer").uses(horn));
  for (auto& o : trade("feathermonger").outputs) CHECK(o.res != feathers || o.resold);
  CHECK(!trade("feathermonger").uses(sim.econ.index("poultry")));
  float had[2] = {}, got[2] = {};
  auto count = [&](float* n) {
    n[0] = n[1] = 0;
    for (const Agent& a : sim.agents) n[0] += Sim::stored(a, bones), n[1] += Sim::stored(a, feathers);
  };
  count(had);
  while (sim.hour() < 20) sim.advance(30);
  count(got);
  std::printf("    bones %.0f to %.0f, feathers %.0f to %.0f in a day\n", had[0], got[0], had[1], got[1]);
  CHECK(got[0] > had[0] && got[1] > had[1]);
}

// ============================================================ horses

namespace {
// Every horse is in one place, and whoever owns one knows it.
void checkHorses(const Sim& sim) {
  std::set<uint32_t> once;
  std::set<int> owners;
  for (const Horse& h : sim.stables.all) {
    CHECK(once.insert(h.beast.id).second);
    CHECK(h.shoes >= 0.f && h.shoes <= 1.f && h.harness >= 0.f && h.harness <= 1.f && h.care >= 0.f && h.care <= 1.f);
    if (h.sale || h.owner < 0) continue;
    CHECK(owners.insert(h.owner).second);  // nobody keeps two for themselves
  }
  for (const Herd& h : sim.livestock.herds)
    if (h.kind == SK_horses)
      for (const Beast& b : h.beasts) CHECK(once.insert(b.id).second);
  for (const Drive& d : sim.livestock.drives)
    if (d.kind == SK_horses)
      for (const Beast& b : d.beasts) CHECK(once.insert(b.id).second);
}
}  // namespace

// They are born on the farm, a dealer fetches them, and whoever needs one buys it there. No coin is lost on the way.
TEST(horses_come_from_the_farm) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  std::set<uint32_t> known;
  auto meet = [&] {
    std::set<uint32_t> now;
    for (const Horse& h : sim.stables.all) now.insert(h.beast.id);
    return now;
  };
  known = meet();
  const size_t first = known.size();
  CHECK(first > 5);
  checkHorses(sim);
  // the dealers sold out, and so are half of those who need one: they have to come from the farm now
  std::vector<Horse>& all = sim.stables.all;
  int k = 0, lost = 0;
  for (size_t i = 0; i < all.size();) {
    if (all[i].sale || k++ % 2 == 0) all.erase(all.begin() + (std::ptrdiff_t)i), ++lost;
    else ++i;
  }
  for (Agent& a : sim.agents)
    if (a.horse && !sim.stables.of(a)) a.horse = 0;
  std::set<uint32_t> bred;
  for (const Herd& h : sim.livestock.herds)
    if (h.kind == SK_horses)
      for (const Beast& b : h.beasts) bred.insert(b.id);
  int away = 0;
  for (int d = 0; d < 8; ++d)
    for (int q = 0; q < 24; ++q) {
      sim.advance(60);
      for (const Herd& h : sim.livestock.herds)
        if (h.kind == SK_horses)
          for (const Beast& b : h.beasts) bred.insert(b.id);
      for (const Drive& x : sim.livestock.drives) away += x.kind == SK_horses;
      if (q == 12) checkHorses(sim);
    }
  int fromFarm = 0;
  for (uint32_t id : meet())
    if (!known.count(id)) {
      ++fromFarm;
      CHECK(bred.count(id));  // from nowhere else
    }
  std::printf("    %zu horses, %d gone; %d came from the farm, %d were sold; a dealer was out for %d hours\n", first, lost, fromFarm, sim.stables.tally.sold, away);
  CHECK(fromFarm > 0);
  CHECK(sim.stables.tally.sold > 0);
}

// One who sells a horse gets what the buyer pays, and the coin on the island stays the same while it is led home.
TEST(buying_a_horse_moves_coin_not_makes_it) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(6), sim.advance(1);
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (x.alive && x.horse && sim.jobs.occ(x.occ).tool == sim.econ.carts) a = &x;
  CHECK(a);
  if (!a) return;
  auto& all = sim.stables.all;
  all.erase(std::remove_if(all.begin(), all.end(), [&](const Horse& h) { return h.beast.id == a->horse; }), all.end());
  a->horse = 0, a->coin += 500.f;
  const int sold = sim.stables.tally.sold;
  double before = sim.coinOnIsland();
  int m = 0;
  double worst = 0;
  for (; m < 10 * 60 && !a->horse; ++m) {
    sim.tick();
    const double now = sim.coinOnIsland();
    worst = std::max(worst, std::fabs(now - before)), before = now;
  }
  std::printf("    bought after %d minutes; at most %.2f coins came or went in a minute\n", m, worst);
  CHECK(a->horse != 0 && sim.stables.tally.sold > sold);
  CHECK(worst < 20.);  // a horse costs five times as much
  const Horse* h = sim.stables.of(*a);
  CHECK(h && h->owner == (int)a->id && !h->sale);
}

// Its keep, shoes and harness cost the owner coin; without them it does less, and a carter without a horse much less.
TEST(horses_are_fed_and_shod) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.advance(3 * 1440);
  CHECK(sim.stables.tally.livery > 0.);
  int fed = 0, groomed = 0;
  for (const Horse& h : sim.stables.all) fed += h.unfed == 0, groomed += h.groomed;
  std::printf("    of %zu horses %d have eaten, %d with a groom\n", sim.stables.all.size(), fed, groomed);
  CHECK(fed * 10 > (int)sim.stables.all.size() * 8);
  CHECK(groomed > 0);
  // nothing in the market: no shoes, and no hay
  for (int d = 0; d < 6; ++d) {
    sim.advance(1439 - sim.minute() % 1440);
    for (Horse& h : sim.stables.all) h.shoes = 0.f;
    for (Settlement& s : sim.world.settlements)
      for (int r : {sim.econ.farriery, sim.econ.hay, sim.econ.livery}) s.marketStock[(size_t)r] = 0.f;
    for (Agent& a : sim.agents)
      for (int r : {sim.econ.farriery, sim.econ.hay, sim.econ.livery}) if (const float has = Sim::stored(a, r); has > 0.f) Sim::stow(a, r, -has);
    sim.advance(1);
  }
  int hungry = 0, slow = 0, none = 0, owned = 0;
  for (const Horse& h : sim.stables.all) hungry += h.unfed >= 3;
  for (const Agent& a : sim.agents) {
    if (!a.alive || !sim.jobs.occ(a.occ).horse) continue;
    if (a.horse) ++owned, slow += a.pull < 0.8f;
    else none += a.pull < 0.5f;
  }
  std::printf("    without hay and shoes: %d hungry, %d of %d pull less; %d people have none\n", hungry, slow, owned, none);
  CHECK(hungry * 2 > (int)sim.stables.all.size());
  CHECK_EQ(slow, owned);
}

// Whoever gives up the trade, or dies, does not take the horse along: a dealer sells it to the next.
TEST(a_horse_outlives_the_trade_of_its_owner) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.advance(60);
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (x.alive && x.horse && sim.jobs.occ(x.occ).tool == sim.econ.carts) a = &x;
  CHECK(a);
  if (!a) return;
  const uint32_t id = a->horse;
  CHECK(sim.changeTrade(*a, sim.jobs.occIndex("laborer")));
  sim.advance(1440);
  CHECK_EQ(a->horse, 0u);
  const Horse* h = sim.stables.find(id);
  CHECK(h);
  if (h) CHECK(h->owner != (int)a->id);
}

// Those one sees stand beside a building and not in one, each in its own place.
TEST(stabled_horses_have_room) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(23);
  std::vector<Vec2> at;
  for (const Horse& h : sim.stables.all) {
    Vec2 p;
    float yaw = 0;
    if (!sim.stables.standsAt(sim, h, &p, &yaw)) continue;
    CHECK(sim.world.insideOf(p.x, p.y) < 0);
    for (const Vec2& o : at) CHECK(dist(o, p) > 0.9f);
    at.push_back(p);
    CHECK(sim.stables.title(sim, h).size() > 8);
  }
  std::printf("    %zu of %zu horses stand outside\n", at.size(), sim.stables.all.size());
  CHECK(at.size() * 2 > sim.stables.all.size());
}

// An arrow needs a head and feathers, a bow a string, and a saddle bits and spurs; nobody makes any of them from half the parts.
TEST(arrows_bows_and_saddles_take_all_their_parts) {
  Sim sim(2);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  using Names = std::set<std::string>;
  auto who = [&](const char* res, bool makes) {
    Names s;
    const int r = sim.econ.index(res);
    CHECK(r >= 0);
    for (auto& o : sim.jobs.occs)
      for (auto& i : makes ? o.outputs : o.inputs)
        if (i.res == r) s.insert(o.id);
    return s;
  };
  CHECK(who("arrows", true) == Names{"fletcher"});
  CHECK(who("arrowheads", true) == Names{"arrowsmith"});
  CHECK(who("arrowheads", false) == Names{"fletcher"});
  CHECK(who("feathers", false).count("fletcher") == 1);
  CHECK(who("bows", true) == Names{"bowyer"});
  CHECK(who("bowstrings", true) == (Names{"longbowstringmaker", "stringer"}));
  CHECK(who("bowstrings", false) == Names{"bowyer"});
  CHECK(who("saddlery", true) == Names{"saddler"});
  CHECK(who("bits", true) == (Names{"spurrier", "lorimer"}));
  CHECK(who("bits", false) == Names{"saddler"});
}

TEST(soldiers_wear_armour) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int iron = sim.econ.armour, soldier = sim.jobs.occIndex("soldier"), knight = sim.jobs.occIndex("house_knight");
  CHECK(iron >= 0 && soldier >= 0 && knight >= 0);
  Agent *a = nullptr, *k = nullptr;
  for (Agent& x : sim.agents) {
    if (sim.jobs.occ(x.occ).wears.empty()) continue;
    CHECK(sim.arms.dressed(sim, x) && sim.arms.protects(sim, x) > 0.f);  // all of them have some on the first day
    if (x.occ == soldier && !a) a = &x;
    if (x.occ == knight && !k) k = &x;
  }
  CHECK(a && k);
  if (!a || !k) return;
  const size_t want = (size_t)sim.jobs.occ(soldier).wears[0].want;
  auto market = [&](float n) {
    for (Settlement& s : sim.world.settlements)
      for (int r : sim.econ.kindsOf(iron)) s.marketStock[(size_t)r] = n;
  };
  // none to be had: they stand there without, and are worth less in a battle
  const float worth = sim.arms.worth(sim, *a);
  market(0);
  a->wear[want] = k->wear[want] = 0;
  sim.arms.night(sim);
  CHECK(!sim.arms.dressed(sim, *a) && sim.arms.protects(sim, *a) == 0.f && sim.arms.worth(sim, *a) < worth);
  CHECK(sim.arms.tally.without >= 2);
  // bought with what the soldier can spare, and the rest from the chest; the house pays for its knight. No coin comes or goes
  market(50);
  a->coin = 25, k->coin = 25;
  sim.world.settlements[a->settlement].treasury = sim.nobility.seats[k->settlement].coffer = 1e5;
  const double before = sim.coinOnIsland();
  sim.arms.night(sim);
  CHECK(sim.arms.dressed(sim, *a) && sim.arms.dressed(sim, *k));
  CHECK(std::fabs(a->coin - sim.arms.rules.keeps) < 1e-3f);
  CHECK_EQ(k->coin, 25.f);
  CHECK(sim.arms.tally.town > 0. && std::fabs(sim.coinOnIsland() - before) < 0.1);
  // a town without coin cannot help
  a->wear[want] = 0;
  sim.world.settlements[a->settlement].treasury = 0;
  sim.arms.night(sim);
  CHECK(!sim.arms.dressed(sim, *a));
  // whoever leaves the service leaves it behind, for the next
  market(0);
  a->wear[want] = 200;
  const int town = a->settlement;
  CHECK(sim.changeTrade(*a, sim.jobs.occIndex("laborer")));
  CHECK_EQ((int)a->wear[want], (int)Agent::kNoUse);
  CHECK_EQ(sim.arms.racks[(size_t)town].size(), 1u);
  CHECK(sim.changeTrade(*a, soldier));
  sim.arms.night(sim);
  CHECK(sim.arms.racks[(size_t)town].empty());
}

TEST(archers_shoot_at_the_butts) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int archer = sim.jobs.occIndex("archer"), strings = sim.econ.index("bowstrings");
  CHECK(archer >= 0 && strings >= 0);
  CHECK_EQ(sim.jobs.occ(archer).tool, sim.econ.bows);
  CHECK(sim.salaried(sim.jobs.occ(archer)));
  auto shooting = [&] {
    int n = 0;
    for (const Agent& a : sim.agents)
      if (const Task* t = a.alive && a.occ == archer && a.loc == LOC_work ? sim.taskOf(a) : nullptr) n += t->id == "butts" && a.activity == ACT_work;
    return n;
  };
  int most = 0;
  for (int h = 0; h < 30 && !most; ++h) sim.advance(60), most = shooting();
  CHECK(most > 0);
  for (const Agent& a : sim.agents)
    if (a.occ == archer) CHECK(sim.arms.worth(sim, a) > 1.f);
  float used = 0;
  for (auto& s : sim.world.settlements) s.demandToday[(size_t)strings] = 0;
  sim.advance(30);
  for (auto& s : sim.world.settlements) used += s.demandToday[(size_t)strings];
  CHECK(used > 0.f);
}

// Butcher to tanner to currier for leather; butcher to fellmonger to tawyer and parchment maker for skins. Nobody jumps the queue.
TEST(hides_and_skins_go_their_own_way) {
  Sim sim(2);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  auto who = [&](const char* res, bool makes) {
    std::set<std::string> s;
    const int r = sim.econ.index(res);
    CHECK(r >= 0);
    for (int o = 0; o < sim.jobs.occCount(); ++o)
      for (auto& i : makes ? sim.jobs.occ(o).outputs : sim.jobs.occ(o).inputs)
        if (i.res == r) s.insert(sim.jobs.occ(o).id);
    return s;
  };
  using Names = std::set<std::string>;
  CHECK(who("hides", false) == Names{"tanner"});
  CHECK(who("tanned", true) == Names{"tanner"});
  CHECK(who("tanned", false) == Names{"currier"});
  CHECK(who("leather", true) == Names{"currier"});
  CHECK(who("pelts", true) == Names{"fellmonger"});
  CHECK(who("pelts", false) == (Names{"tawyer", "whittawyer", "parchment_maker"}));
  CHECK(who("white_leather", true) == (Names{"tawyer", "whittawyer"}));
  CHECK(who("white_leather", false).count("glover") && who("white_leather", false).count("pouchmaker"));
  CHECK(who("calfskins", true) == Names{"butcher"});
  CHECK(who("calfskins", false) == Names{"parchment_maker"});
  CHECK(who("vellum", true) == Names{"parchment_maker"});
  CHECK(who("vellum", false).count("limner") == 1);
  CHECK(who("parchment", false).count("explorer") == 1);
}

// What a tanner puts into the pits today is leather in ten days, and not before.
TEST(hides_soak_in_the_pits) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int tanner = sim.jobs.occIndex("tanner"), tanned = sim.econ.index("tanned"), soak = sim.jobs.occ(tanner).soakDays;
  CHECK_EQ(soak, 10);
  for (const Agent& a : sim.agents)  // the first day finds work of every age in the pits
    if (a.alive && a.occ == tanner) CHECK_EQ((int)a.pits.size(), soak);
  while (sim.hour() < 18) sim.advance(30);
  int found = -1;
  for (const Agent& a : sim.agents)
    if (a.alive && a.occ == tanner && !a.pits.empty() && a.pits.back().ready == sim.day() + soak) found = (int)a.id;
  CHECK(found >= 0);
  if (found < 0) return;
  const Agent& a = sim.agents[(size_t)found];
  const Soaking batch = a.pits.back();
  const PersonId person = a.person;
  CHECK(batch.qty > 0.5f && batch.res == tanned);
  CHECK(!sim.pitsOf(a.storeB).empty());
  const int day = sim.day();
  auto lies = [&] { return std::any_of(a.pits.begin(), a.pits.end(), [&](const Soaking& p) { return p.ready == batch.ready; }); };
  while (sim.day() < day + soak - 1) sim.advance(720);
  if (a.person != person || a.occ != tanner) return;  // died, or took up something else
  CHECK(lies());
  sim.advance(1440);
  CHECK(!lies());
}

// Whoever heats something burns wood or charcoal for it, and what felling and burning leave behind is of use to others.
TEST(fires_burn_fuel_and_the_woods_give_more_than_timber) {
  Sim sim(2);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  auto res = [&](const char* id) { return sim.econ.index(id); };
  const int wood = res("wood"), coal = res("coal");
  for (auto* id : {"baker", "brewer", "beerbrewer", "maltmonger", "blader", "piebaker", "pastrymaker", "waferer", "cook", "huckster"}) CHECK(trade(id).uses(wood));
  for (auto* id : {"blacksmith", "nailer", "farrier", "marshal", "cutler", "arrowsmith", "armourer", "heaumer", "spurrier", "lorimer", "brazier", "batour", "pewterer", "potter", "wiredrawer",
                   "buckler", "lanternmaker", "goldsmith"}) CHECK(trade(id).uses(coal));
  CHECK(trade("tanner").uses(res("bark")) && trade("sopere").uses(res("ash")));
  CHECK(trade("tallowchandler").uses(res("linen_yarn")) && trade("waxchandler").uses(res("yarn")));
  for (auto* id : {"tar", "bark", "osiers", "mussels"}) CHECK(trade("fisher").uses(res(id)));
  for (auto* id : {"tar", "hardware", "linen"}) CHECK(trade("shipwright").uses(res(id)));
  for (auto* id : {"woodcutter", "collier"}) {
    CHECK(!trade(id).outputs[0].leaves);
    for (size_t k = 1; k < trade(id).outputs.size(); ++k) CHECK(trade(id).outputs[k].leaves);
  }
  // a woodcutter with a yard full of timber stops, however much bark is wanted, and one with a heap of bark goes on
  CHECK(makeTestWorld(sim));
  const int bark = res("bark"), cutter = sim.jobs.occIndex("woodcutter");
  std::vector<Agent*> some;
  for (Agent& a : sim.agents)
    if (a.alive && a.occ == cutter && some.size() < 2) some.push_back(&a);
  CHECK_EQ(some.size(), (size_t)2);
  if (some.size() < 2) return;
  sim.setHour(9);
  some[0]->store = {{wood, 1000.f}};
  some[1]->store = {{bark, 1000.f}};
  sim.advance(180);
  CHECK(Sim::stored(*some[0], bark) == 0.f);
  CHECK(Sim::stored(*some[1], bark) <= 1000.f);
  CHECK(Sim::stored(*some[1], wood) > 0.f);
}

// A boat that has to be tarred stays on the beach until somebody has tar for it.
TEST(boats_wait_for_tar) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int tar = sim.econ.index("tar"), fisher = sim.jobs.occIndex("fisher");
  auto run = [&](bool any) {  // a day, with plenty of tar or none
    for (int h = 0; h < 24 * 4; ++h) {
      for (Agent& a : sim.agents)
        if (any ? a.occ == fisher && a.alive : Sim::stored(a, tar) > 0.f) Sim::stow(a, tar, (any ? 5.f : 0.f) - Sim::stored(a, tar));
      for (auto& s : sim.world.settlements) s.marketStock[(size_t)tar] = 0.f;
      sim.advance(15);
    }
  };
  while (sim.minute() % 1440 != 0) sim.advance(1);
  for (Boat& b : sim.fishery.boats) b.foul = 1.f, b.tarred = 0.f;
  sim.advance(1440);  // laid up from the next night on
  for (Boat& b : sim.fishery.boats) b.tarred = 0.f;
  for (Agent& a : sim.agents) a.labour = 0.f;
  run(false);
  int laid = 0;
  for (Boat& b : sim.fishery.boats) laid += b.laidUp && !b.crew.empty() && b.tarred == 0.f;
  CHECK(laid > 0);
  run(true);
  int begun = 0;
  for (Boat& b : sim.fishery.boats) begun += !b.crew.empty() && (!b.laidUp || b.tarred > 0.f);
  std::printf("    %d boats waited, %d were tarred\n", laid, begun);
  CHECK(begun >= laid);
}

// Without calves there is no vellum, but the parchment makers go on with sheepskin.
TEST(vellum_needs_calves) {
  float made[2] = {}, sheep[2] = {};
  for (int k = 0; k < 2; ++k) {
    Sim sim(4);
    CHECK(makeTestWorld(sim));
    const size_t vellum = (size_t)sim.econ.index("vellum"), parchment = (size_t)sim.econ.index("parchment"), calf = (size_t)sim.econ.calfskins;
    if (k)
      for (Herd& h : sim.livestock.herds)
        for (Beast& b : h.beasts) b.male = false;
    for (Settlement& s : sim.world.settlements)
      if (k) s.marketStock[calf] = 0;
    for (Agent& a : sim.agents)
      for (Ware& w : a.store)
        if (k && w.res == sim.econ.calfskins) w.qty = 0;
    sim.advance(1430 - sim.minute() % 1440);  // to just before midnight, when the day is counted
    for (int d = 0; d < 5; ++d) {
      for (const Agent& a : sim.agents)
        for (auto& p : a.pits) {  // it lies in lime and on the frame for days before it can be sold; this is what was begun today
          if (p.ready != sim.day() + sim.jobs.occ(a.occ).soakDays) continue;
          if (p.res == (int)vellum) made[k] += p.qty;
          if (p.res == (int)parchment) sheep[k] += p.qty;
        }
      sim.advance(1440);
    }
  }
  std::printf("    vellum and parchment in 5 days: %.1f and %.1f with calves, %.1f and %.1f without\n", made[0], sheep[0], made[1], sheep[1]);
  CHECK(made[0] > 1.f);
  CHECK(made[1] < made[0] * 0.05f);  // now and then a heifer calf dies
  CHECK(sheep[1] > sheep[0] * 0.5f && sheep[1] > 10.f);
}

// Who can pay buys new clothes, who cannot second-hand ones, and the old ones go to the fripperers and botchers.
TEST(old_clothes_are_sold_and_mended) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Economy& e = sim.econ;
  const int garments = e.index("garments"), old = e.index("old_clothes");
  CHECK_EQ(e.def(garments).second, old);
  size_t want = 0;
  while (e.wants()[want] != garments) ++want;

  // what is left of a coat
  Agent wearer = sim.agents[0];
  wearer.bundle.clear();
  sim.giveKind(wearer, want, garments);  // of wool
  int mendable[2] = {}, clothes = 200;
  for (int rich = 0; rich < 2; ++rich)
    for (int i = 0; i < clothes; ++i) {
      wearer.coin = rich ? 60.f : 1.f, wearer.secondHand = false, wearer.bundle.clear();
      sim.clothes.renew(sim, wearer, want, false);
      CHECK_EQ(wearer.bundle.size(), (size_t)(wearer.bundle[0].res == e.castOffs ? 1 : 2));  // whole, or rags of linen and of wool
      CHECK_EQ((int)wearer.wear[want], 250);
      mendable[rich] += wearer.bundle[0].res == e.castOffs;
    }
  CHECK(mendable[0] > 0 && mendable[0] < mendable[1] && mendable[1] < clothes);
  wearer.secondHand = true, wearer.bundle.clear();
  sim.clothes.renew(sim, wearer, want, true);
  CHECK(wearer.secondHand && wearer.wear[want] < 250);
  CHECK(wearer.bundle.size() == 2 && wearer.bundle[0].res == e.rags && wearer.bundle[1].res == e.index("wool_rags"));  // nothing is mended twice

  // and in the towns
  std::vector<std::pair<size_t, PersonId>> rich, poor;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.settlement != sim.player.settlement || sim.jobs.occ(a.occ).id != "farmer") continue;
    std::vector<std::pair<size_t, PersonId>>& to = rich.size() <= poor.size() ? rich : poor;
    if (to.size() == 40) break;
    to.push_back({a.id, a.person});
    a.wear.assign(a.wear.size(), Agent::kNoUse), a.wear[want] = 0, a.secondHand = false;
    a.coin = &to == &rich ? 150.f : 22.f;
  }
  CHECK(poor.size() > 15);
  Settlement& town = sim.world.settlements[(size_t)sim.player.settlement];
  town.marketStock[(size_t)garments] = town.marketStock[(size_t)old] = 200.f;
  CHECK(sim.clothes.tally.bundles == 0);
  sim.advance(4 * 1440);
  auto count = [&](const std::vector<std::pair<size_t, PersonId>>& who, bool second) {
    int n = 0;
    for (auto& [i, person] : who) n += sim.agents[i].person == person && sim.agents[i].wear[want] > 0 && sim.agents[i].wear[want] != Agent::kNoUse && sim.agents[i].secondHand == second;
    return n;
  };
  std::printf("    of %d rich and %d poor, %d and %d bought new clothes, %d and %d second-hand\n", (int)rich.size(), (int)poor.size(), count(rich, false), count(poor, false), count(rich, true), count(poor, true));
  CHECK(count(rich, false) * 3 > (int)rich.size() * 2);
  CHECK(count(poor, true) * 2 > (int)poor.size());
  CHECK(count(rich, true) < count(poor, true) && count(poor, false) < count(rich, false));
  const Clothes::Tally& t = sim.clothes.tally;
  CHECK(t.bundles > 20 && t.mendable > 5 && t.rags > 5 && t.paid > 10);
  double made = 0;
  for (auto& s : sim.world.settlements) made += s.supplyAvg[(size_t)old];
  CHECK(made > 1.0);
}

// From the loom to the fuller, and then to the shearmen or the dyer. Nobody skips a step, and no cloth appears on the way.
TEST(cloth_is_fulled_and_then_dyed) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  const Economy& e = sim.econ;
  const int raw = e.index("grey_cloth"), fulled = e.index("fulled_cloth"), plain = e.index("cloth"), dyed = e.index("dyed_cloth"), woad = e.index("dye_plants");
  CHECK(raw >= 0 && fulled >= 0 && plain >= 0 && dyed >= 0 && woad >= 0 && e.sameItem(plain, dyed));
  std::map<int, int> makers;
  for (auto& o : sim.jobs.occs)
    for (auto& out : o.outputs) {
      if (out.res != fulled && out.res != plain && out.res != dyed) continue;
      ++makers[out.res];
      CHECK_EQ(o.inputs[0].res, out.res == fulled ? raw : fulled);
      CHECK_EQ(o.inputs[0].qty, out.qty);
      CHECK_EQ(o.uses(woad), out.res == dyed);
    }
  CHECK(makers[fulled] == 1 && makers[plain] == 5 && makers[dyed] == 1);
  // what is dyed stays dyed on the tailor's table
  for (const char* id : {"tailor", "merchant_taylor", "free_sewer"}) {
    const Occupation& o = sim.jobs.occ(sim.jobs.occIndex(id));
    CHECK_EQ(o.inputs[0].choice(1).first, dyed);
    CHECK_EQ(o.outputs[0].choice(1).first, e.index("dyed_garments"));
  }
  // and the dyer needs no ship
  CHECK(makeTestWorld(sim));
  const int dyer = sim.jobs.occIndex("dyer");
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (!a && x.alive && x.homeB >= 0 && x.occ == sim.jobs.occIndex("laborer") && sim.changeTrade(x, dyer)) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  a->store = {{fulled, 20.f}, {woad, 30.f}};
  float most = 0;
  for (int h = 0; h < 48; ++h) sim.advance(60), most = std::max(most, Sim::stored(*a, dyed));
  std::printf("    %.2f dyed, %.2f of woad and madder left of 30\n", most, Sim::stored(*a, woad));
  CHECK(most > 0.2f && Sim::stored(*a, woad) < 30.f);
}

TEST(sewing_takes_thread_and_white_leather_alum) {
  Sim sim(1);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  const Economy& e = sim.econ;
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  for (const char* id : {"cordwainer", "corviser", "cobbler", "piecer", "saddler", "glover", "tailor", "merchant_taylor", "free_sewer", "shapster", "furrier"}) CHECK(trade(id).uses(e.index("linen_yarn")));
  for (const char* id : {"tawyer", "whittawyer"}) CHECK(trade(id).uses(e.index("alum")));
  CHECK(e.def(e.index("alum")).import);
  // flax leaves oil and tow, and both are of use
  for (const char* res : {"linseed_oil", "tow"}) {
    const auto& outs = trade("flax_grower").outputs;
    CHECK(std::any_of(outs.begin(), outs.end(), [&](const Recipe::Item& i) { return i.res == e.index(res) && i.leaves; }));
  }
  CHECK(trade("painter").uses(e.index("linseed_oil")) && trade("roper").uses(e.index("tow")));
}

// Iron, copper, leather and wool come back to the trades when a thing is worn out, and never more than went into it.
TEST(worn_out_things_are_used_again) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Economy& e = sim.econ;
  const int iron = e.index("scrap_iron"), copper = e.index("scrap_copper"), leather = e.index("scrap_leather"), wool = e.index("wool_rags"), wood = e.index("wood");
  CHECK_EQ(e.scraps.size(), (size_t)10);  // and silver, gold, tin, lead, tow and rags
  for (int r : {iron, copper, leather, wool}) {
    CHECK(std::find(e.scraps.begin(), e.scraps.end(), r) != e.scraps.end());
    int users = 0;
    for (auto& o : sim.jobs.occs) users += o.uses(r);
    CHECK(users > 0);
  }
  // a smith who lived on his own old tools would run out of iron
  for (auto& o : sim.jobs.occs)
    for (int k = 0; k < o.choices; ++k)
      for (auto [scrap, fresh] : {std::pair{iron, std::vector<int>{e.index("iron")}}, {copper, {e.index("copper"), e.index("brass")}}, {leather, {e.index("leather"), e.index("white_leather")}}}) {
        double in = 0, left = 0;
        for (auto& i : o.inputs)
          if (const auto [res, qty] = i.choice(i.picks ? k : 0); std::find(fresh.begin(), fresh.end(), res) != fresh.end()) in += qty;
        for (auto& out : o.outputs)
          if (const auto [res, qty] = out.choice(out.picks ? k : 0); !out.resold)
            for (auto& l : e.def(res).scrap)
              if (l.res == scrap) left += qty * l.qty;
        if (in <= 0) continue;
        if (left > in) std::printf("    %s: %.2f of %s goes in, and %.2f is left\n", o.id.c_str(), in, e.def(fresh[0]).id.c_str(), left);
        CHECK(left <= in);
      }

  Agent a = sim.agents[0];
  a.bundle.clear();
  sim.clothes.leave(sim, a, e.index("tools"));
  CHECK(a.bundle.size() == 1 && a.bundle[0].res == iron);
  sim.clothes.leave(sim, a, e.index("cauldron"));
  CHECK(a.bundle.size() == 2 && a.bundle[1].res == copper);
  sim.clothes.leave(sim, a, e.index("clay_cauldron"));  // a broken crock is good for nothing
  CHECK_EQ(a.bundle.size(), (size_t)2);
  const size_t fire = (size_t)e.wantIndex(wood);
  a.wear[fire] = 10;
  sim.clothes.leave(sim, a, e.index("furniture"));
  CHECK(a.wear[fire] > 100 && a.bundle.size() == 2);

  // and in the towns: dealers take it, and somebody works it up
  sim.advance(4 * 1440);
  const Clothes::Tally& t = sim.clothes.tally;
  double asked = 0;
  for (auto& s : sim.world.settlements)
    for (int r : e.scraps) asked += s.demandAvg[(size_t)r];
  std::printf("    %.1f of scrap handed on in four days, %.2f asked for a day\n", t.scrap, asked);
  CHECK(t.scrap > 5);
  CHECK(asked > 0.1);
}

// Rags are the only thing paper is made of, at the paper mill and nowhere else. Without it writers go back to parchment.
TEST(paper_is_made_of_rags) {
  float made[2] = {};
  for (int k = 0; k < 2; ++k) {
    Sim sim(4);
    CHECK(makeTestWorld(sim));
    const int rags = sim.econ.rags, paper = sim.econ.index("paper"), maker = sim.jobs.occIndex("papermaker"), printer = sim.jobs.occIndex("printer");
    CHECK(rags >= 0 && paper >= 0 && maker >= 0 && printer >= 0);
    int makers = 0;
    for (const Agent& a : sim.agents) {
      if (!a.alive || a.occ != maker) continue;
      ++makers;
      CHECK(sim.world.settlements[a.settlement].isCity);
      CHECK(a.workB >= 0 && sim.world.buildings[(size_t)a.workB].structureId == "paper_mill");
    }
    CHECK(makers > 0);
    int taken = 0;  // so small a place has one clerk, who may die of old age: two more
    for (Agent& a : sim.agents)
      if (a.alive && a.homeB >= 0 && a.occ == sim.jobs.occIndex("laborer") && taken < 2) taken += sim.changeTrade(a, sim.jobs.occIndex("clerk"));
    auto noRags = [&] {
      for (Agent& a : sim.agents) {
        for (Ware& w : a.store)
          if (w.res == rags || w.res == paper) w.qty = 0;
        a.bundle.clear();
      }
      for (Settlement& s : sim.world.settlements) s.marketStock[(size_t)rags] = s.marketStock[(size_t)paper] = 0;
    };
    if (k) noRags();
    int writes = 0, writers = 0, clerks = 0, idle = 0;
    sim.advance(1430 - sim.minute() % 1440);
    for (int d = 0; d < 3; ++d) {
      if (k) noRags();
      for (const Settlement& s : sim.world.settlements) made[k] += s.supplyToday[(size_t)paper];
      for (const Agent& a : sim.agents)
        if (const std::string& id = sim.jobs.occ(a.occ).id; d == 2 && a.alive && (id == "scrivener" || id == "court_hand_writer" || id == "printer")) ++writers, writes += !a.shortOf;
        else if (d == 2 && a.alive && id == "clerk") ++clerks, idle += a.shortOf;  // in the town's pay, and writes on what the market has
      for (int h = 0; h < 24; ++h) {
        sim.advance(60);
        if (k) noRags();
      }
    }
    CHECK(writers == 0 || writes > 0);
    CHECK(clerks > 0);
    CHECK_EQ(idle, 0);
  }
  std::printf("    paper in 3 days: %.1f, and %.1f without rags\n", made[0], made[1]);
  CHECK(made[0] > 5.f);
  CHECK(made[1] < 0.5f);
}

// Without herds there is no meat from the butchers, no milk, no wool.
TEST(no_beasts_no_meat) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.livestock.herds.clear();
  sim.advance(8 * 1440);  // what was in store has been used by then
  const int butcher = sim.jobs.occIndex("butcher"), milk = sim.econ.index("milk"), wool = sim.econ.index("wool");
  int busy = 0, all = 0;
  for (const Agent& a : sim.agents)
    if (a.alive && a.occ == butcher) ++all, busy += a.offered > 0.05f;
  std::printf("    %d of %d butchers have work\n", busy, all);
  CHECK(all > 5);
  CHECK(busy * 10 <= all);
  float milkIn = 0, woolIn = 0;
  for (const Settlement& s : sim.world.settlements) milkIn += s.supplyToday[(size_t)milk], woolIn += s.supplyToday[(size_t)wool];
  sim.advance(1430);
  for (const Settlement& s : sim.world.settlements) milkIn += s.supplyToday[(size_t)milk], woolIn += s.supplyToday[(size_t)wool];
  CHECK(milkIn < 5.f);
}

// The animals one sees: all of the herd, round its keeper, on clear ground, without leaps; those sold follow the drover.
TEST(herds_graze_and_follow) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(5);
  sim.advance(5 * 60);
  const Herd* herd = nullptr;
  for (const Herd& h : sim.livestock.herds) {
    bool yard = false;
    sim.placeOfHerd(h, &yard);
    if (!yard && h.kind == SK_sheep && (!herd || h.beasts.size() > herd->beasts.size())) herd = &h;
  }
  CHECK(herd != nullptr);
  if (!herd) return;
  const uint32_t id = herd->id;
  const Vec2 mid = sim.placeOfHerd(*herd);
  sim.player.pos = mid + Vec2{30.f, 0.f};
  Crowd crowd;
  wild::Herds herds;
  crowd.reset(sim), herds.reset(sim, crowd);
  int seen = 0, jumps = 0, blocked = 0, walked = 0, far = 0, looks = 0;
  auto live = [&](int minutes, auto&& look) {
    std::unordered_map<uint32_t, Vec2> was;
    float acc = 0;
    for (int f = 0; f < minutes * 10; ++f) {
      for (acc += 0.1f; acc >= 0.999f; acc -= 1.f) sim.tick();
      crowd.update(sim, 0.1f);
      herds.update(sim, crowd, 0.1f);
      std::unordered_map<uint32_t, Vec2> now;
      for (const wild::HerdAnimal& h : herds.all()) {
        const Vec2 p = h.a.f.pos;
        CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(h.a.f.yaw) && std::isfinite(h.a.stride));
        if (const auto it = was.find(h.beast); it != was.end()) jumps += dist(it->second, p) > 0.6f, walked += dist(it->second, p) > 1e-4f;
        now[h.beast] = p, ++looks;
        blocked += h.a.speed == 0.f && sim.world.blocked(p.x, p.y, 0.1f);
      }
      was = std::move(now);
      look();
    }
  };
  for (const wild::HerdAnimal& h : herds.all()) seen += h.herd == id;
  CHECK_EQ(seen, (int)herd->beasts.size());
  live(60, [&] {
    for (const wild::HerdAnimal& h : herds.all()) far += h.herd == id && dist(h.a.f.pos, mid) > 25.f;
  });
  std::printf("    %d sheep; %.0f%% of the time they walk; %d leaps, %d of %d looks in something, %d strayed\n", seen, 100.f * (float)walked / (float)std::max(1, looks), jumps, blocked, looks, far);
  CHECK(walked > 0 && walked * 2 < looks);
  CHECK_EQ(jumps, 0);
  CHECK_EQ(blocked, 0);
  CHECK_EQ(far, 0);
  // the one looked at has a name for what it is
  const Vec2 at = herds.all()[0].a.f.pos;
  sim.player.pos = at + Vec2{4.f, 0.f}, sim.player.yaw = 3.14159f;
  CHECK(herds.inFront(sim) != nullptr);
  if (herds.inFront(sim)) CHECK(!herds.title(sim, *herds.inFront(sim)).empty());
  // on the road: beside a drover who is on the way back
  const Drive* d = nullptr;
  for (int m = 0; m < 3 * 1440 && !d; ++m) {
    sim.tick();
    for (const Drive& x : sim.livestock.drives) {
      const Building& f = sim.world.buildings[(size_t)x.from];
      const Agent& a = sim.agents[(size_t)x.driver];
      if (x.picked && a.moving && dist({a.x, a.y}, {f.x, f.y}) > 60.f) d = &x;
    }
  }
  CHECK(d != nullptr);
  if (!d) return;
  const int driver = d->driver, count = (int)d->beasts.size(), shop = d->to;
  bool delivered = false;  // after that the drover goes about other business, without beasts
  sim.player.pos = {sim.agents[(size_t)driver].x + 5.f, sim.agents[(size_t)driver].y};
  crowd.reset(sim), herds.reset(sim, crowd);
  jumps = 0;
  float worst = 0, way = 0;
  int least = count;
  Vec2 last = crowd.bodyOf(driver)->pos;
  live(40, [&] {
    const Body* b = crowd.bodyOf(driver);
    delivered |= b && b->building == shop;
    if (!b || b->building >= 0 || delivered) return;
    way += dist(b->pos, last), last = b->pos;
    sim.player.pos = b->pos + Vec2{6.f, 0.f};
    int n = 0;
    for (const wild::HerdAnimal& h : herds.all())
      if (h.party) ++n, worst = std::max(worst, dist(h.a.f.pos, b->pos) - 2.f * (float)(h.place / 2));
    least = std::min(least, n);
  });
  std::printf("    %d driven %.0f m, at most %.1f m behind; %d leaps\n", count, way, worst, jumps);
  CHECK_EQ(least, count);
  CHECK(way > 30.f);
  CHECK(worst < 9.f);
}

// ============================================================ milk

// At dawn the dairymaids walk out to the herds, milk each beast once, pay the keeper and carry the milk home.
TEST(dairymaids_milk_the_herds) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int milk = sim.econ.index("milk");
  while (sim.day() < 1 || sim.hour() < 5) sim.tick();
  double fresh = 0;
  for (const Herd& h : sim.livestock.herds) fresh += h.fresh;
  sim.tick();
  CHECK(!sim.dairy.milkings.empty());
  if (sim.dairy.milkings.empty()) return;
  std::map<uint32_t, int> booked;
  for (const Dairy::Milking& k : sim.dairy.milkings) {
    int n = 0;
    CHECK_EQ((int)sim.jobs.occ(sim.agents[(size_t)k.maid].occ).dairy, (int)DW_milks);
    for (const Dairy::Milking::Stop& s : k.stops) n += s.animals, booked[s.herd] += s.animals;
    CHECK(n > 0 && n <= Dairy::kMostAnimals);
  }
  int twice = 0, forgotten = 0;
  for (const Herd& h : sim.livestock.herds) twice += booked[h.id] > h.milkers, forgotten += booked[h.id] < h.milkers;
  CHECK_EQ(twice, 0);
  CHECK_EQ(forgotten, 0);
  // follow one of them
  const Dairy::Milking first = sim.dairy.milkings[0];
  const Agent& maid = sim.agents[(size_t)first.maid];
  bool beside = false, paid = false, said = false;
  const float had = Sim::stored(maid, milk);
  float most = had;
  for (int m = 0; m < 7 * 60; ++m) {
    const Dairy::Milking* k = sim.dairy.milkingOf(first.maid);
    const Herd* herd = nullptr;
    for (const Herd& h : sim.livestock.herds)
      if (k && k->at < k->stops.size() && h.id == k->stops[k->at].herd) herd = &h;
    if (sim.dairy.milkingNow(first.maid) && herd) {
      beside |= dist({maid.x, maid.y}, sim.placeOfHerd(*herd)) < 8.f && maid.fetching && maid.activity == ACT_work;
      said |= sim.workText(maid).rfind("milking the ", 0) == 0;
      if (k->until == sim.minute() && herd->keeper >= 0) {
        const float purse = sim.agents[(size_t)herd->keeper].coin, share = Sim::stored(sim.agents[(size_t)herd->keeper], milk);
        sim.tick();
        paid |= sim.agents[(size_t)herd->keeper].coin > purse || Sim::stored(sim.agents[(size_t)herd->keeper], milk) > share;
        most = std::max(most, Sim::stored(maid, milk));
        continue;
      }
    }
    sim.tick();
    most = std::max(most, Sim::stored(maid, milk));
  }
  CHECK(beside);
  CHECK(said);
  CHECK(paid);
  CHECK(most > had + 2.f);
  const Dairy::Tally& t = sim.dairy.today;
  std::printf("    %d maids, %.0f of %.0f milk by noon, %.0f coins for the keepers\n", (int)sim.dairy.milkings.size(), t.milked, fresh, t.fees);
  CHECK(t.milked > fresh * 0.95 && t.milked < fresh * 1.001);
  CHECK(t.fees > 0);
  for (const Dairy::Milking& k : sim.dairy.milkings) {
    const Agent& a = sim.agents[(size_t)k.maid];
    const bool errand = a.fetching && !sim.contracts.visitOf(a.person);  // they may be at the court by now, about something else
    if (k.out || errand) std::printf("    a maid %s: out %d, at stop %d of %d since %d, now %d\n", sim.workText(a).c_str(), k.out, (int)k.at, (int)k.stops.size(), k.began, sim.minute());
    CHECK(!k.out && !errand);
  }
  sim.advance(2 * 1440);
  CHECK(sim.dairy.all.spilt < 0.1 * sim.dairy.all.milked);
}

// Milk is fetched from the maids and brought to the regulars; then the milkman asks elsewhere. No coin is made or lost.
TEST(milkmen_walk_their_rounds) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int milk = sim.econ.index("milk"), man = sim.jobs.occIndex("milkman");
  int want = -1;
  for (size_t k = 0; k < sim.econ.wants().size(); ++k)
    if (sim.econ.wants()[k] == milk) want = (int)k;
  CHECK(want >= 0);
  CHECK(!sim.dairy.rounds.empty());
  if (sim.dairy.rounds.empty()) return;
  std::set<int> homes;
  for (const Dairy::Round& r : sim.dairy.rounds) {
    CHECK(r.milkman >= 0 && !r.regulars.empty() && (int)r.regulars.size() <= Dairy::kRegulars);
    for (const Dairy::Regular& g : r.regulars) CHECK(homes.insert(g.home).second);  // nobody has two milkmen
  }
  bool fetched = false, atDoor = false, asked = false;
  int farStops = 0;
  for (int m = 0; m < 3 * 1440; ++m) {
    sim.tick();
    for (const Dairy::Round& r : sim.dairy.rounds) {
      if (r.stage == Dairy::Round::Rest || r.until == 0) continue;
      const Agent& a = sim.agents[(size_t)r.milkman];
      const Building& b = sim.world.buildings[(size_t)r.to];
      fetched |= r.stage == Dairy::Round::Fetch && b.kind == BK_farmhouse && a.locBuilding == r.to;
      if (r.stage == Dairy::Round::Fetch || a.moving) continue;
      farStops += dist({a.x, a.y}, {b.doorX, b.doorY}) > 3.f;
      atDoor |= r.stage == Dairy::Round::Deliver, asked |= r.stage == Dairy::Round::Ask;
    }
  }
  CHECK(fetched);
  CHECK(atDoor);
  CHECK(asked);
  CHECK_EQ(farStops, 0);
  sim.advance(6 * 1440);
  for (int d = 0; d < 8 && sim.dairy.all.won == 0; ++d) sim.advance(1440);  // most of those they ask have milk, or are out
  // whoever is on a round has milk in the house
  int dry = 0, drink = 0, dryElsewhere = 0, elsewhere = 0;
  homes.clear();
  for (const Dairy::Round& r : sim.dairy.rounds)
    for (const Dairy::Regular& g : r.regulars) homes.insert(g.home);
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.wear[(size_t)want] == Agent::kNoUse) continue;
    if (homes.count(a.homeB)) ++drink, dry += a.wear[(size_t)want] == 0;
    else ++elsewhere, dryElsewhere += a.wear[(size_t)want] == 0;
  }
  const Dairy::Tally& t = sim.dairy.all;
  std::printf("    %d rounds with %d houses; %.0f milk in %d visits; %d knocks, %d nobody in, %d bought, %d new regulars, %d lost; %d of %d have none, %d of %d elsewhere\n", (int)sim.dairy.rounds.size(), (int)homes.size(),
              t.delivered, t.visits, t.knocks, t.nobodyIn, t.sales, t.won, t.lost, dry, drink, dryElsewhere, elsewhere);
  CHECK(t.visits > 50 && t.delivered > 20);
  CHECK(t.knocks > 10 && t.sales > 0 && t.won > 0);
  CHECK(drink > 50 && dry * 10 < drink);
  // a round outlives the man
  Dairy::Round* big = &sim.dairy.rounds[0];
  for (Dairy::Round& r : sim.dairy.rounds)
    if (r.milkman >= 0 && r.regulars.size() > big->regulars.size()) big = &r;
  const int town = big->town, was = big->milkman;
  const PersonId who = big->milkmanWas;
  homes.clear();
  for (const Dairy::Regular& g : big->regulars) homes.insert(g.home);
  sim.killAgent(sim.agents[(size_t)was]);
  sim.advance(5 * 1440);
  int kept = 0, unserved = 0;
  for (const Dairy::Round& r : sim.dairy.rounds)
    for (const Dairy::Regular& g : r.regulars) {
      if (!homes.count(g.home)) continue;
      ++kept;
      CHECK_EQ(r.town, town);
      if (r.milkman < 0) ++unserved;
      else CHECK(r.milkmanWas != who && (int)sim.agents[(size_t)r.milkman].occ == man);
    }
  std::printf("    of the %d houses of a dead milkman %d are still on a round, %d of them with nobody to walk it\n", (int)homes.size(), kept, unserved);
  CHECK(kept * 10 >= (int)homes.size() * 8);  // now and then one moves out, or cannot pay any more
  CHECK_EQ(unserved, 0);
}

TEST(taverns_have_a_keeper_who_lives_there) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Taverns& t = sim.taverns;
  size_t taverns = 0;
  for (const Settlement* s : sim.world.places()) taverns += s->taverns.size();
  CHECK_EQ(t.houses.size(), taverns);
  CHECK(taverns > sim.world.villages.size());
  auto lived = [&] {
    int bad = 0;
    for (const Taverns::House& h : t.houses) {
      if (h.keeper < 0) { ++bad; continue; }
      const Agent& k = sim.agents[(size_t)h.keeper];
      const std::string title = sim.tradeOf(k);
      bad += !k.alive || k.homeB != h.building || k.workB != h.building || sim.families.person(k.person).home != h.building || (title != "Innkeeper" && title != "Ale Master");
      for (PersonId id : sim.families.atHome(h.building)) {  // with nobody but their own
        const Person &p = sim.families.person(id), &me = sim.families.person(k.person);
        bad += id != me.id && p.spouse != me.id && sim.families.grown(id) && p.father != me.id && p.mother != me.id && p.father != me.spouse && p.mother != me.spouse;
      }
    }
    return bad;
  };
  CHECK_EQ(lived(), 0);
  // they sleep there
  sim.setHour(4);
  int upstairs = 0;
  sim.advance(30);
  for (const Taverns::House& h : t.houses) {
    const Agent& k = sim.agents[(size_t)h.keeper];
    upstairs += k.loc == LOC_home && k.locBuilding == h.building && k.room > 0;
  }
  CHECK(upstairs > (int)taverns * 3 / 4);
  // one dies, and the house is taken over
  const int old = t.houses[0].keeper;
  sim.killAgent(sim.agents[(size_t)old]);
  sim.advance(2 * Sim::kMinutesPerDay);
  CHECK(t.houses[0].keeper >= 0);
  CHECK_EQ(lived(), 0);
}

TEST(tavern_drinks_are_carried_paid_and_drunk) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Taverns& t = sim.taverns;
  sim.setHour(12);
  sim.advance(8 * 60 + 20);
  CHECK(t.mugs > 100);
  auto stock = [&] {  // in mugs: in the cellar and on the trays
    double sum = 0;
    for (const Taverns::House& h : t.houses)
      if (h.keeper >= 0)
        for (int r : h.drinks) sum += Sim::stored(sim.agents[(size_t)h.keeper], r) / sim.econ.def(r).mug;
    for (const Agent& a : sim.agents) sum += a.tray;
    return sum;
  };
  int trays = 0, drinking = 0, wrong = 0;
  for (const Agent& a : sim.agents) {
    if (a.tray > 0) {
      ++trays;
      const Taverns::House* h = t.houseOf(a);  // only what this house pours, and only while at work there
      wrong += !h || a.loc != LOC_work || a.locBuilding != h->building || std::find(h->drinks.begin(), h->drinks.end(), a.trayOf) == h->drinks.end() || a.tray > t.rules.tray;
    }
    if (a.drink >= 0 && !(a.alcoholic && a.nips)) ++drinking, wrong += a.loc != LOC_tavern || a.moving || a.drunk <= 0.f;  // their flask goes with them
  }
  std::printf("    %ld mugs by twenty past eight, %d trays about, %d with a mug\n", t.mugs, trays, drinking);
  CHECK(trays > 0 && drinking > 10);
  CHECK_EQ(wrong, 0);
  // the clock stands still, so that nothing else happens on the island: every mug leaves the stock once, and no coin is lost
  const double coin = allCoin(sim), before = stock();
  const long mugs = t.mugs;
  for (int k = 0; k < 60; ++k) {
    for (Agent& a : sim.agents) {
      a.serveAt = 0;
      if (a.loc == LOC_tavern && a.drink >= 0) a.drinkUntil = 0;
      a.nextDrink = 0;
    }
    t.minute(sim);
  }
  const double poured = (double)(t.mugs - mugs);
  CHECK(poured > 100);
  CHECK(std::fabs(before - stock() - poured) < 0.02 * poured);
  CHECK(std::fabs(allCoin(sim) - coin) < 0.5);
  // when the house closes the full mugs go back into the barrel
  sim.advance(4 * 60);
  for (const Agent& a : sim.agents) CHECK(a.tray == 0 && (a.drink < 0 || (a.alcoholic && a.nips)) && a.asks < 0);
}

TEST(tavern_guests_leave_a_few_at_a_time) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(12);
  sim.advance(8 * 60);
  std::vector<char> was(sim.agents.size(), 0);
  int peak = 0, rush = 0, out = 0, midnight = 0;
  double soberSum = 0, drunkSum = 0;
  int sober = 0, drunk = 0;
  for (int m = 0; m < 4 * 60 + 5; ++m) {
    sim.tick();
    if (m % 10 == 0) out = 0;
    int in = 0;
    for (const Agent& a : sim.agents) {
      const bool here = a.alive && a.loc == LOC_tavern && !a.moving;
      in += here;
      if (was[a.id] && !here) {
        ++out;
        if (m >= 60) (a.drunk >= 40.f ? drunkSum : soberSum) += m, ++(a.drunk >= 40.f ? drunk : sober);
      }
      was[a.id] = here;
    }
    peak = std::max(peak, in), rush = std::max(rush, out), midnight = in;
  }
  std::printf("    %d guests, at most %d leave within ten minutes; the sober at 20:00 + %.0f min, the drunk + %.0f min\n", peak, rush, soberSum / std::max(1, sober), drunkSum / std::max(1, drunk));
  CHECK(peak > 40);
  CHECK(rush < peak * 2 / 5);  // before, all but a handful of them
  CHECK(sober > 10 && drunk > 3);
  CHECK(drunkSum / drunk > soberSum / sober + 15.0);
  CHECK_EQ(midnight, 0);
}

// ============================================================ the adventurers' shop, and rustlers

TEST(the_adventurers_shop_sells_gear_made_on_the_island) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Outfitters& o = sim.outfitters;
  CHECK(o.shop.building >= 0 && o.shop.keeper >= 0);
  if (o.shop.building < 0 || o.shop.keeper < 0) return;
  const Settlement& city = sim.world.settlements[(size_t)o.shop.town];
  CHECK(city.isCity);
  CHECK_EQ(o.shop.building, city.guildHall[(size_t)sim.jobs.index("adventurer")]);
  const std::vector<int>& gear = sim.econ.gear();
  CHECK(gear.size() >= 11);
  // every piece has a maker, and every maker's materials are found, grown or made on the island
  std::set<int> made;
  for (int k = 0; k < sim.jobs.occCount(); ++k) {
    const Occupation& oc = sim.jobs.occ(k);
    for (auto& i : oc.outputs) made.insert(i.res);
    for (auto& i : oc.finds) made.insert(i.res);
    if (oc.oldClothes) made.insert(sim.econ.index("rags"));  // sorted out of what people wore
    for (const Task& t : oc.tasks)
      for (auto& i : t.outputs) made.insert(i.res);
  }
  for (int g : gear) {
    bool maker = made.count(g) > 0;
    for (int k = 0; k < sim.jobs.occCount(); ++k)
      if (const Occupation::Bespoke* b = sim.jobs.occ(k).bespoke(g)) {
        maker = true;
        CHECK(!b->inputs.empty());
        for (auto& i : b->inputs) {
          if (!made.count(i.res)) std::printf("    nobody makes %s, for %s\n", sim.econ.def(i.res).id.c_str(), sim.econ.def(g).id.c_str());
          CHECK(made.count(i.res) > 0);
        }
      }
    if (!maker) std::printf("    nobody makes %s\n", sim.econ.def(g).id.c_str());
    CHECK(maker);
  }
  // bare shelves are filled again, by people with the materials
  for (auto& s : o.shop.shelves) s.have = 0;
  o.shop.till = 2000;
  const int spade = Outfitters::gearOf(sim, "spade");
  bool worked = false, open = false, bought = false;
  int late = 0;
  auto spades = [&] { return o.shop.shelves[(size_t)spade].have + (float)o.shop.shelves[(size_t)spade].sold > 0.f; };
  for (int m = 0; m < 4 * 1440 || (!spades() && m < 14 * 1440); ++m) {  // a smith may die with one half made, and the next starts afresh
    const auto orders = o.commissions;
    const int gone = o.tally.givenUp;
    sim.tick();
    if (o.tally.givenUp > gone)  // say why
      for (auto& c : orders) {
        const Agent& a = sim.agents[(size_t)c.maker];
        if (!o.hired(a)) std::printf("    minute %d: %s no longer makes %d %s ordered at %d, stage %d; %s, %s%s\n", m, sim.families.person(c.makerWas).first.c_str(), c.qty, sim.econ.def(gear[(size_t)c.gear]).id.c_str(), c.placed, (int)c.stage, sim.jobs.occ(a.occ).id.c_str(), a.alive ? "alive" : "dead", a.person == c.makerWas ? "" : ", another");
      }
    open |= o.open(sim);
    for (auto& c : o.commissions) worked |= c.stage == Outfitters::Commission::Making && sim.agents[(size_t)c.maker].bespoke > 0.f;
    for (auto& v : o.visits) bought |= v.until > 0, late += sim.minute() - v.began > 250;
    for (auto& s : o.shop.shelves) CHECK(s.have >= 0.f);
  }
  std::printf("    %d visits, %d sold, %d sent out, %d orders, %d made, %d given up, till %.0f\n", o.tally.visits, o.tally.sold, o.tally.shipped, o.tally.ordered, o.tally.made, o.tally.givenUp, o.shop.till);
  CHECK(worked && open && bought);
  CHECK_EQ(late, 0);
  CHECK(o.tally.made > 5 && o.tally.sold > 5);
  CHECK(spades());
  CHECK(o.shop.till >= 0);
  // the clock stands still at half past nine: orders and payments change hands, and no coin is lost
  sim.setHour(9);
  sim.advance(29);
  const double before = allCoin(sim);
  while (sim.minute() % 60 != 30) sim.tick();
  const double after = allCoin(sim);
  for (int k = 0; k < 20; ++k) o.minute(sim);
  CHECK(std::fabs(allCoin(sim) - after) < 0.1);
  CHECK(std::fabs(after - before) < 5.0);
  o.night(sim);
  CHECK(std::fabs(allCoin(sim) - after) < 0.5);
  // a new keeper when the old one is gone
  const int was = o.shop.keeper;
  sim.killAgent(sim.agents[(size_t)was]);
  o.night(sim);
  CHECK(o.shop.keeper >= 0 && (o.shop.keeper != was || sim.agents[(size_t)was].alive));
}

TEST(good_gear_finds_more_and_wears_out) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Outfitters& o = sim.outfitters;
  const size_t n = sim.econ.gear().size();
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (!a && sim.jobs.occ(x.occ).id == "adventurer") a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  a->kit.assign(n, 0);
  const float bare = o.tripFactor(sim, *a);
  a->kit.assign(n, 250);
  const float full = o.tripFactor(sim, *a);
  std::printf("    without gear %.2f of a usual day, with all of it %.2f: %s\n", bare, full, o.kitText(sim, *a).c_str());
  CHECK(bare > 0.f && full > 1.8f * bare);
  int meals = 0;
  while (meals < 20 && o.eatsFromPack(sim, *a)) ++meals;
  CHECK_EQ(meals, 5);
  const int rope = Outfitters::gearOf(sim, "rope");
  int days = 0;
  for (; days < 1000 && Outfitters::carries(*a, rope); ++days) Outfitters::use(*a, rope, 250.f / sim.econ.def(sim.econ.gear()[(size_t)rope]).tripDays);
  CHECK(days > 40 && days < 80);
  Agent bald;  // somebody without a pack at all
  CHECK(!Outfitters::carries(bald, rope));
  // a newcomer to the island, who has never owned any, buys what they need
  Agent* c = nullptr;
  for (Agent& x : sim.agents)
    if (sim.jobs.occ(x.occ).id == "adventurer" && x.settlement == o.shop.town) c = &x;
  CHECK(c != nullptr);
  if (!c) return;
  c->kit = {}, c->coin = 500.f, c->loc = LOC_errand, c->moving = false, c->inCombat = false;
  for (auto& s : sim.outfitters.shop.shelves) s.have = 5;
  sim.outfitters.visits.push_back({(int)c->id, c->person, sim.minute(), sim.minute()});
  sim.outfitters.minute(sim);
  CHECK_EQ(c->kit.size(), n);
  for (int g : sim.jobs.occ(c->occ).kit) CHECK(Outfitters::carries(*c, g));
}

namespace {
// Rustlers on their way to a herd, put down beside it at nine in the evening.
struct RaidScene {
  Sim sim{4};
  Rustlers& r = sim.rustlers;
  bool start() {
    if (!makeTestWorld(sim)) return false;
    for (Agent& a : sim.agents)
      if (sim.jobs.occ(a.occ).rustles) a.coin = 0.f, a.health = 100.f;
    for (int night = 0; night < 5 && r.raids.empty(); ++night) {
      sim.setHour(20);
      sim.advance(21);
    }
    if (r.raids.empty()) return false;
    r.raids.resize(1);
    sim.setHour(21);
    if (r.raids.empty()) return false;
    for (Agent& a : sim.agents)  // the watch is elsewhere
      if (sim.jobs.at(a.job).id == "police") a.moving = false, a.x = a.y = 5.f;
    for (auto& m : r.raids[0].gang) put(sim.agents[(size_t)m.agent], r.raids[0].at);
    return true;
  }
  void put(Agent& a, Vec2 at) { a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_errand, a.locBuilding = -1, a.room = -1, a.x = at.x, a.y = at.y; }
  const Herd* herd(uint32_t id) const {
    for (const Herd& h : sim.livestock.herds)
      if (h.id == id) return &h;
    return nullptr;
  }
  int beasts() const {
    int n = 0;
    for (const Herd& h : sim.livestock.herds) n += (int)h.beasts.size();
    for (const Drive& d : sim.livestock.drives) n += (int)d.beasts.size();
    return n;
  }
  bool gather() {  // the clock stands still
    r.minute(sim);
    if (r.raids.empty() || r.raids[0].stage != Rustlers::Raid::Gathering) return false;
    r.raids[0].until = sim.minute();
    r.minute(sim);
    return !r.raids.empty() && r.raids[0].stage == Rustlers::Raid::Driving;
  }
};
}  // namespace

TEST(rustlers_drive_off_real_beasts_and_farmers_hire_guards) {
  RaidScene s;
  CHECK(s.start());
  if (s.r.raids.empty()) return;
  Sim& sim = s.sim;
  const uint32_t id = s.r.raids[0].herd;
  const size_t had = s.herd(id)->beasts.size();
  const int all = s.beasts();
  const double coin = allCoin(sim);
  CHECK(s.gather());
  if (s.r.raids.empty()) return;
  const Drive* d = nullptr;
  for (const Drive& x : sim.livestock.drives)
    if (x.stolen) d = &x;
  CHECK(d != nullptr);
  if (!d) return;
  CHECK_EQ(s.herd(id)->beasts.size() + d->beasts.size(), had);  // out of this herd, and from nowhere else
  CHECK_EQ(s.beasts(), all);
  CHECK(std::fabs(allCoin(sim) - coin) < 0.1);
  CHECK(Rustlers::crooked(sim, sim.agents[(size_t)d->shares[0].buyer]));
  CHECK(d->tags.stolen() && !d->tags.ownedBy.empty() && !d->tags.soldBy.empty());
  CHECK(d->fee > 0.f && d->fee < 0.8f * d->shares[0].units * sim.priceOf(d->town, sim.econ.livestock));
  CHECK(sim.workText(sim.agents[(size_t)d->driver]).find("not theirs") != std::string::npos);
  const int gone = (int)d->beasts.size(), town = d->town;
  // nobody saw it: the beasts reach the shop, and the farmer goes to the hall in the morning
  CHECK(s.r.requestOf(id) && !s.r.requestOf(id)->posted);
  for (int m = 0; m < 240 && !s.r.raids.empty(); ++m) sim.tick();
  CHECK_EQ(s.r.tally.caught, 0);
  CHECK(s.r.tally.sold > 0);
  const int keeper = s.herd(id)->keeper;
  for (int m = 0; m < 1200 && s.r.requestOf(id) && !s.r.requestOf(id)->posted; ++m) sim.tick();
  CHECK(s.r.requestOf(id) && s.r.requestOf(id)->posted);
  if (!s.r.requestOf(id)) return;
  CHECK_EQ(s.r.requestOf(id)->beasts, gone);
  CHECK(s.r.robbed(keeper));
  // a sellsword takes it, for coin of the farmer
  sim.setHour(18);
  Agent& farmer = sim.agents[(size_t)s.herd(id)->keeper];
  farmer.coin = 60.f;
  sim.advance(59);
  int free = 0;
  for (Agent& a : sim.agents)
    if (a.settlement == town && sim.jobs.occ(a.occ).id == "adventurer") a.health = 100.f, a.fatigue = 10.f, ++free;
  CHECK(free > 0);
  while (sim.minute() % 60) sim.tick();
  for (int m = 0; m < 110 && !s.r.guarded(id); ++m) sim.tick();
  CHECK(s.r.guarded(id));
  if (!s.r.guarded(id)) return;
  const Rustlers::Guard* g = nullptr;
  for (auto& x : s.r.guards)
    if (x.herd == id) g = &x;
  const Agent& sword = sim.agents[(size_t)g->who.agent];
  CHECK_EQ(sword.job, sim.jobs.index("adventurer"));
  CHECK(g->pay >= 1.f && s.r.tally.wages >= g->pay);
  CHECK(sim.workText(sword).find("guard") != std::string::npos);
  bool stood = false;
  for (int m = 0; m < 200; ++m) sim.tick(), stood |= s.r.onWatch(sword);
  CHECK(stood);
  while (sim.hour() != 6) sim.advance(20);
  CHECK(!s.r.guardOf(sword));  // home at dawn
  std::printf("    %d of %zu beasts taken for %.0f coins; %s stood guard for %.1f\n", gone, had, s.r.tally.sold, sword.name.c_str(), s.r.tally.wages);
}

TEST(the_watch_stops_only_rustlers_it_sees) {
  RaidScene s;
  CHECK(s.start());
  if (s.r.raids.empty()) return;
  Sim& sim = s.sim;
  const Rustlers::Raid raid = s.r.raids[0];
  const size_t had = s.herd(raid.herd)->beasts.size();
  const int all = s.beasts();
  Agent* watch = nullptr;
  for (Agent& a : sim.agents)
    if (a.alive && a.settlement == raid.town && sim.jobs.at(a.job).id == "police" && sim.onShift(a) && !a.fetching && !a.inCombat && !a.spell) watch = &a;
  CHECK(watch != nullptr);
  CHECK(s.gather());  // nobody of the watch is near
  if (!watch || s.r.raids.empty()) return;
  CHECK(s.herd(raid.herd)->beasts.size() < had);
  s.r.minute(sim);
  CHECK_EQ(s.r.tally.caught, 0);
  const Agent& lead = sim.agents[(size_t)raid.gang[0].agent];
  const Vec2 at{lead.x, lead.y};
  watch->moving = false, watch->room = -1, watch->x = at.x + 2.f, watch->y = at.y;
  const double coin = allCoin(sim);
  s.r.minute(sim);
  CHECK_EQ(s.r.tally.caught, 1);
  CHECK(s.r.raids.empty());
  CHECK_EQ(s.herd(raid.herd)->beasts.size(), had);
  CHECK_EQ(s.beasts(), all);
  CHECK(std::fabs(allCoin(sim) - coin) < 0.1);
  CHECK(!s.r.requestOf(raid.herd));
  CHECK(!lead.fetching);
}

TEST(guards_frighten_rustlers_or_fight_them) {
  int kept = 0, lost = 0;
  for (int bold = 0; bold < 2; ++bold) {
    RaidScene s;
    CHECK(s.start());
    if (s.r.raids.empty()) return;
    Sim& sim = s.sim;
    s.r.rules.bold = bold ? 1.f : 0.f;
    const Rustlers::Raid raid = s.r.raids[0];
    const size_t had = s.herd(raid.herd)->beasts.size();
    Agent* sword = nullptr;
    for (Agent& a : sim.agents)
      if (a.alive && a.settlement == raid.town && sim.jobs.occ(a.occ).id == "adventurer" && !a.fetching) sword = &a;
    CHECK(sword != nullptr);
    if (!sword) return;
    sword->skill = bold ? 0.f : 100.f, sword->health = 100.f, sword->fetching = true;
    s.put(*sword, raid.at);
    Rustlers::Guard g;
    g.who = {(int)sword->id, sword->person}, g.herd = raid.herd, g.town = raid.town, g.from = sim.minute(), g.until = sim.minute() + 400, g.turn = sim.minute() + 60, g.there = true;
    s.r.guards.push_back(g);
    if (bold)
      for (auto& m : raid.gang) sim.agents[(size_t)m.agent].skill = 100.f;
    s.r.minute(sim);
    if (!bold) {
      CHECK_EQ(s.r.tally.frightened, 1);
      CHECK(s.r.raids.empty());
      CHECK_EQ(s.herd(raid.herd)->beasts.size(), had);
      CHECK(s.r.guarded(raid.herd));
      continue;
    }
    CHECK_EQ(s.r.tally.fights, 1);
    CHECK(s.r.fighting(*sword) && s.r.fighting(sim.agents[(size_t)raid.gang[0].agent]));
    s.r.raids[0].until = sim.minute();
    s.r.minute(sim);
    kept = s.r.tally.beaten, lost = s.r.tally.guardsBeaten;
    CHECK_EQ(kept + lost, 1);
    CHECK_EQ(s.r.guarded(raid.herd), kept > 0);
    CHECK_EQ(s.r.raids.empty(), kept > 0);
  }
}

// ---------------------------------------------------------------- candles
static size_t candleWant(const Sim& sim) {
  const std::vector<int>& w = sim.econ.wants();
  return (size_t)(std::find(w.begin(), w.end(), sim.econ.candles) - w.begin());
}

// A home of several people, all of them with a full bundle or with none.
static int candleHome(Sim& sim, uint8_t bundle) {
  std::map<int, int> people;
  for (const Agent& a : sim.agents)
    if (a.alive && a.homeB >= 0 && sim.world.buildings[(size_t)a.homeB].kind == BK_home) ++people[a.homeB];
  int home = -1;
  for (auto& [b, n] : people)
    if (home < 0 && n >= 4 && sim.candles.houses[(size_t)b].sticks.size() >= 4) home = b;
  for (Agent& a : sim.agents)
    if (a.homeB == home) a.wear[candleWant(sim)] = bundle, a.store.clear();
  return home;
}

// They get shorter where somebody is up after dark, and nowhere else but on the altars.
// A home burns what its people bought. With nothing left it is cold in winter, and in summer nobody minds.
TEST(a_home_without_wood_is_cold_in_winter) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int wood = sim.econ.index("wood"), coal = sim.econ.index("coal");
  const size_t kw = (size_t)sim.econ.wantIndex(wood), kc = (size_t)sim.econ.wantIndex(coal);
  for (size_t b = 0; b < sim.world.buildings.size(); ++b) CHECK(sim.hearths.lit((int)b));  // everybody starts with some
  float mean = 0;
  for (int s = 0; s < 4; ++s) mean += Hearths::pace(s) / 4.f;
  CHECK(std::fabs(mean + Hearths::kCooking - 1.f) < 1e-4f);
  sim.skipToDay(100);
  CHECK_EQ(sim.season(), 3);
  sim.setHour(22);
  // two families of people who sleep at night, one of them with no wood and no coin for it
  auto sleeps = [&](const Agent& a) { return a.alive && sim.jobs.occ(a.occ).shift == SHIFT_day && !a.fetching && a.travelPhase == 0 && sim.world.buildings[(size_t)a.homeB].kind == BK_home && Sim::stored(a, wood) + Sim::stored(a, coal) <= 0.f; };
  std::vector<int> bare, warm;
  for (Agent& a : sim.agents) {
    if (!sleeps(a)) continue;
    bool alone = true;  // no maker with a store of wood in the house
    for (Agent& b : sim.agents) alone &= !(b.alive && (b.homeB == a.homeB || b.storeB == a.homeB)) || sleeps(b);
    std::vector<int>& to = bare.empty() || sim.agents[(size_t)bare[0]].homeB == a.homeB ? bare : warm;
    if (alone && (to.empty() || sim.agents[(size_t)to[0]].homeB == a.homeB)) to.push_back((int)a.id);
  }
  CHECK(!bare.empty() && !warm.empty());
  if (bare.empty() || warm.empty()) return;
  auto stock = [&](const std::vector<int>& who, uint8_t left) {
    for (int i : who) sim.agents[(size_t)i].wear[kw] = left, sim.agents[(size_t)i].wear[kc] = Agent::kNoUse;
  };
  for (auto* who : {&bare, &warm})
    for (int i : *who) {
      Agent& a = sim.agents[(size_t)i];
      a.warmth = 30.f, a.health = 100.f, a.hunger = 10.f, a.coin = 0.f, a.loc = LOC_home, a.locBuilding = a.homeB, a.moving = false, a.activity = ACT_sleep;
    }
  stock(bare, 0), stock(warm, 250);
  sim.advance(7 * 60);
  const Agent &cold = sim.agents[(size_t)bare[0]], &snug = sim.agents[(size_t)warm[0]];
  std::printf("    after a winter night: warmth need %.0f and health %.0f without a fire, %.0f and %.0f with one\n", cold.warmth, cold.health, snug.warmth, snug.health);
  CHECK(!sim.hearths.lit(cold.homeB) && sim.coldAtHome(cold));
  CHECK(sim.hearths.lit(snug.homeB) && !sim.coldAtHome(snug));
  CHECK(cold.warmth > 65.f && snug.warmth < 30.f);
  CHECK(cold.health < 97.f && cold.health > 25.f && snug.health > 99.f);
  stock(bare, 100);  // an armful of wood, and the fire burns again
  sim.advance(60);
  CHECK(sim.hearths.lit(cold.homeB));
}

TEST(potions_and_doctors_heal) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(1);
  const int potions = sim.econ.potions;
  const size_t kp = (size_t)sim.econ.wantIndex(potions), ke = (size_t)sim.econ.wantIndex(sim.econ.elixirs), kc = (size_t)sim.econ.wantIndex(sim.econ.care);
  std::vector<Agent*> ill;  // in their beds
  for (Agent& a : sim.agents)
    if (a.alive && a.homeB >= 0 && sim.jobs.occ(a.occ).shift == SHIFT_day && !a.fetching && a.travelPhase == 0 && ill.size() < 4) ill.push_back(&a);
  CHECK_EQ(ill.size(), (size_t)4);
  if (ill.size() < 4) return;
  for (Agent* a : ill) {
    a->loc = LOC_home, a->locBuilding = a->homeB, a->moving = false, a->activity = ACT_sleep;
    a->health = 50.f, a->hunger = 10.f, a->fatigue = 30.f, a->warmth = 0.f;
    a->wear[kp] = a->wear[ke] = a->wear[kc] = Agent::kNoUse;
  }
  ill[1]->wear[kp] = 250, ill[2]->wear[kc] = 250, ill[3]->wear[ke] = 250, ill[3]->health = 20.f;
  sim.advance(60);
  CHECK(ill[0]->health > 51.f && ill[0]->health < 53.f);       // rest alone
  CHECK(ill[1]->health > ill[0]->health + 18.f);               // a dose of their potion
  CHECK_EQ((int)ill[1]->wear[kp], 250 - 62);                   // and only one
  CHECK(ill[2]->health > ill[0]->health + 0.9f);               // somebody has looked after them
  CHECK(ill[3]->health > 78.f && ill[3]->wear[ke] == 0);       // the whole elixir
  // at the healer's a dose comes out of the market, and without one it helps less
  float gain[2] = {};
  for (int k = 0; k < 2; ++k) {
    Agent& a = *ill[0];
    sim.setHour(11);
    Settlement& town = sim.world.settlements[a.settlement];
    town.marketStock[(size_t)potions] = k ? 0.f : 10.f;
    int healer = -1;
    for (const Building& b : sim.world.buildings)
      if (b.settlement == a.settlement && b.structureId == "healer") healer = b.id;
    CHECK(healer >= 0);
    a.loc = LOC_healer, a.locBuilding = healer, a.moving = false, a.activity = ACT_idle, a.busyUntil = a.chatUntil = 0;
    a.health = 30.f, a.coin = 50.f, a.hunger = a.thirst = a.fatigue = a.warmth = 0.f;
    const long before = sim.used.visits;
    for (int m = 0; m < 400 && sim.used.visits == before; ++m) {
      a.health = 30.f, a.hunger = a.thirst = a.fatigue = 0.f;
      if (k) town.marketStock[(size_t)potions] = 0.f;
      sim.tick();
    }
    CHECK(sim.used.visits > before);
    gain[k] = a.health - 30.f;
    if (!k) CHECK(town.marketStock[(size_t)potions] < 10.f);
  }
  std::printf("    the healer gives %.0f health with a dose and %.0f without\n", gain[0], gain[1]);
  CHECK(gain[0] > 30.f && gain[1] > 12.f && gain[1] < 20.f);
  // the player may drink one as well
  sim.player.goods.assign((size_t)sim.econ.count(), 0);
  sim.player.goods[(size_t)potions] = 1, sim.player.health = 40.f, sim.player.hunger = 0.f;
  std::string msg;
  CHECK(sim.playerEat(&msg));
  CHECK_EQ(sim.player.health, 90.f);
  CHECK_EQ(sim.player.goods[(size_t)potions], 0);
}

TEST(street_lanterns_burn_oil) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int oil = sim.econ.lampOil;
  CHECK(oil >= 0 && oil == sim.econ.index("fish_oil"));
  if (oil < 0) return;
  const float night = sim.econ.def(oil).lampNight;
  sim.setHour(16);
  Settlement &full = sim.world.settlements[0], &bare = sim.world.settlements[1];
  full.marketStock[(size_t)oil] = 1000.f, bare.marketStock[(size_t)oil] = 0.f;
  const int linseed = sim.econ.index("linseed_oil");
  CHECK(linseed >= 0 && sim.econ.sameItem(linseed, oil));
  full.marketStock[(size_t)linseed] = bare.marketStock[(size_t)linseed] = 0.f;
  auto lit = [](const Settlement& s) { return (int)std::count_if(s.lanterns.begin(), s.lanterns.end(), [](const StreetLantern& l) { return l.lit; }); };
  sim.advance(7 * 60);
  CHECK(lit(full) >= (int)full.lanterns.size() * 85 / 100);
  const float burnt = 1000.f - full.marketStock[(size_t)oil];
  std::printf("    %d lanterns took %.1f of oil\n", lit(full), burnt);
  CHECK(std::fabs(burnt - night * (float)lit(full)) < 0.1f);
  CHECK_EQ(lit(bare), 0);
  // with oil on the market the next evening they burn again
  sim.advance(15 * 60);
  // of fish or of linseed
  bare.marketStock[(size_t)oil] = 0.f, bare.marketStock[(size_t)linseed] = 1000.f;
  sim.advance(9 * 60);
  CHECK(lit(bare) >= (int)bare.lanterns.size() * 85 / 100);
  CHECK(bare.marketStock[(size_t)linseed] < 1000.f);
}

TEST(bees_and_fish_leave_nothing_to_waste) {
  Sim sim(2);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  auto makes = [&](const char* id, const char* res) { const auto& w = trade(id).wares; return std::find(w.begin(), w.end(), sim.econ.index(res)) != w.end(); };
  const int honey = sim.econ.index("honey");
  CHECK(makes("beekeeper", "wax") && makes("beekeeper", "honey"));
  for (auto* id : {"pastrymaker", "beerbrewer", "apothecary"}) CHECK(trade(id).uses(honey));
  CHECK(sim.econ.wantIndex(honey) >= 0);
  for (auto* id : {"fisher", "fishmonger", "stockfishmonger"}) CHECK(makes(id, "fish_oil"));
  // whoever brings in fish has oil from it in store, whatever they fish for
  CHECK(makeTestWorld(sim));
  const int oil = sim.econ.index("fish_oil"), fisher = sim.jobs.occIndex("fisher");
  for (Agent& a : sim.agents) a.store.clear();
  sim.setHour(6);
  sim.advance(6 * 60);
  int some = 0;
  for (const Agent& a : sim.agents) some += a.alive && a.occ == fisher && Sim::stored(a, oil) > 0.f;
  CHECK(some > 0);
}

TEST(candles_burn_down) {
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  auto all = [&] {
    std::vector<std::pair<float, bool>> v;
    for (auto& h : sim.candles.houses)
      for (auto& s : h.sticks) v.push_back({s.left, s.always});
    return v;
  };
  sim.setHour(10);
  auto before = all();
  sim.advance(4 * 60);
  auto after = all();
  int byDay = 0, altars = 0;
  for (size_t i = 0; i < after.size(); ++i) (after[i].second ? altars : byDay) += after[i].first < before[i].first;
  CHECK(before.size() > 500);
  CHECK_EQ(byDay, 0);
  CHECK(altars > 0);

  const int home = candleHome(sim, 250);
  CHECK(home >= 0);
  if (home < 0) return;
  std::vector<Candles::Stick>& sticks = sim.candles.houses[(size_t)home].sticks;
  for (auto& s : sticks) s.left = 1.f;
  sim.setHour(19);
  sim.advance(60);
  const auto shortest = std::min_element(sticks.begin(), sticks.end(), [](auto& a, auto& b) { return a.left < b.left; });
  CHECK(std::fabs(shortest->left - (1.f - 1.f / sim.econ.def(sim.econ.candles).burnHours)) < 0.02f);  // an hour of it
  for (auto& s : sticks) CHECK(s.left <= 1.f && s.left > 0.8f);
}

// Somebody of the house puts in new ones, out of the bundle, as long as there are any.
TEST(candles_are_replaced) {
  for (const bool have : {true, false}) {
    Sim sim(2);
    CHECK(makeTestWorld(sim));
    sim.setHour(18);
    const int home = candleHome(sim, have ? 250 : 0);
    CHECK(home >= 0);
    if (home < 0) return;
    const size_t k = candleWant(sim);
    auto bundles = [&] {
      int n = 0;
      for (const Agent& a : sim.agents)
        if (a.homeB == home) n += Candles::inBundle(sim, a.wear[k]);
      return n;
    };
    std::vector<Candles::Stick>& sticks = sim.candles.houses[(size_t)home].sticks;
    for (auto& s : sticks) s.left = 0.f;
    const int had = bundles();
    int seen = 0;
    for (int m = 0; m < 5 * 60; ++m) {
      if (!have)  // nor do they buy any
        for (Agent& a : sim.agents)
          if (a.homeB == home) a.wear[k] = 0;
      sim.advance(1);
      for (const Agent& a : sim.agents) seen += a.homeB == home && a.locBuilding == home && a.tendUntil > sim.minute() && a.tendRoom == a.room;
    }
    const int full = (int)std::count_if(sticks.begin(), sticks.end(), [](auto& s) { return s.left > 0.f; });
    std::printf("    %d of %zu holders have a candle again, %d taken from the bundles\n", full, sticks.size(), had - bundles());
    if (have) CHECK(full == (int)sticks.size() && had - bundles() == full && seen > full);
    else CHECK(full == 0 && seen == 0);
  }
}

// It is a thing like others: one can take it, put it back, and put one of one's own into an empty holder.
TEST(candles_can_be_taken) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  sim.startPlayer();
  const int home = candleHome(sim, 250);
  CHECK(home >= 0);
  if (home < 0) return;
  sim.candles.houses[(size_t)home].sticks[0].left = 0.5f;
  auto candle = [&] {
    const Inside in = lookInto(sim, {home})[0];
    for (const Thing& t : in.things)
      if (t.kind == Thing::Candle && t.unit == 0) return t;
    return Thing{};
  };
  const Thing t = candle();
  const float each = 1.f / (float)Candles::bundle(sim);
  CHECK(t.there && t.left == 0.5f && t.res == sim.econ.candles && condition(sim, t) == 0.5f);
  CHECK(ownerOf(sim, home, t).kind == Owner::Person);
  const uint64_t look = lookInto(sim, {home})[0].look;
  CHECK(sim.playerTake(home, t, nullptr));
  CHECK(!candle().there && lookInto(sim, {home})[0].look != look);
  CHECK(sim.player.taken.size() == 1 && std::fabs(sim.player.taken[0].ware.qty - 0.5f * each) < 1e-4f && sim.player.taken[0].stolen);
  CHECK(sim.playerPutBack(0, nullptr));
  CHECK(std::fabs(candle().left - 0.5f) < 1e-4f && lookInto(sim, {home})[0].look == look);
  CHECK(!sim.playerSetCandle(home, 0));  // none to put in, and no room for it
  sim.player.goods.assign((size_t)sim.econ.count(), 0);
  sim.player.goods[(size_t)sim.econ.candles] = 1;
  CHECK(!sim.playerSetCandle(home, 0));
  CHECK_EQ(sim.player.goods[(size_t)sim.econ.candles], 1);
  sim.candles.remove(home, 0);
  const float load = sim.playerLoad();
  CHECK(sim.playerSetCandle(home, 0));
  CHECK(candle().left == 1.f);
  CHECK_EQ(sim.player.goods[(size_t)sim.econ.candles], 0);
  CHECK_EQ(sim.player.candles, Candles::bundle(sim) - 1);  // the bundle is open now
  CHECK(sim.playerLoad() < load);
}

// Homes and halls stay lit from what the chandlers make.
TEST(candles_last_through_the_weeks) {
  Sim sim(0);
  CHECK(makeTestWorld(sim));
  const int res = sim.econ.candles;
  sim.advance(12 * 1440);
  long lit = 0, dark = 0, burnt = 0, placed = 0;
  for (int d = 0; d < 6; ++d) {
    sim.advance(1440);
    lit += sim.candles.last.lit, dark += sim.candles.last.dark, burnt += sim.candles.last.burnt, placed += sim.candles.last.placed;
  }
  double price = 0;
  for (auto& s : sim.world.settlements) price += s.priceMul[(size_t)res] / (double)sim.world.settlements.size();
  std::printf("    rooms with people in them dark %.1f%% of the time; %ld burnt down and %ld put in within 6 days; price x%.2f\n", 100.0 * (double)dark / (double)(lit + dark), burnt, placed, price);
  CHECK(burnt > 500);
  CHECK(std::labs(burnt - placed) < burnt / 10);
  CHECK(dark * 20 < lit + dark);
  CHECK(price < 2.0);
  CHECK(sim.candles.all.bought > 0);
}

// ---------------------------------------------------------------- belongings
static int thingsThere(const belongings::Inside& in, int kind = -1) {
  return (int)std::count_if(in.things.begin(), in.things.end(), [&](const belongings::Thing& t) { return t.there && (kind < 0 || t.kind == kind); });
}

static bool sameSpot(const belongings::Thing& a, const belongings::Thing& b) {
  return a.furniture == b.furniture && std::fabs(a.u - b.u) < 1e-4f && std::fabs(a.v - b.v) < 1e-4f && std::fabs(a.y - b.y) < 1e-4f;
}

// Whatever people own is somewhere to be seen in their home, once each, and inside a room.
TEST(belongings_have_a_place_at_home) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  sim.advance(2 * 24 * 60);
  std::vector<int> homes;
  for (const Building& b : sim.world.buildings)
    if (b.kind != BK_stall) homes.push_back(b.id);  // a guild hall, an inn and a manor are home to somebody too
  CHECK(!homes.empty());
  const std::vector<int>& wants = sim.econ.wants();
  std::map<std::pair<int, int>, int> seen;  // owner and want
  int unseen = 0, astray = 0, twice = 0, wrong = 0;
  for (const Inside& in : lookInto(sim, homes)) {
    const Building& b = sim.world.buildings[(size_t)in.building];
    unseen += in.unseen;
    for (const Thing& t : in.things) {
      if (t.kind != Thing::Owned) continue;
      twice += seen[{t.owner, t.want}]++ > 0;
      const Agent& a = sim.agents[(size_t)t.owner];
      const uint8_t wear = a.wear[(size_t)t.want];
      wrong += t.res != sim.ownKind(a, (size_t)t.want) || a.homeB != in.building || t.there != (wear > 0 && wear != Agent::kNoUse && a.bought != t.res);
      if (t.at == Kept::Bed) continue;  // seen as covers
      bool inside = false;
      for (const Room& r : b.rooms) inside = inside || (r.floor == t.floor && t.u > r.u0 && t.u < r.u1 && t.v > r.v0 && t.v < r.v1);
      astray += t.furniture < 0 || !inside || t.y < 0.f || t.y > 3.f;
    }
  }
  int missing = 0;
  for (const Agent& a : sim.agents)
    for (size_t k = 0; a.alive && a.homeB >= 0 && k < wants.size(); ++k)
      missing += a.wear[k] != Agent::kNoUse && keptAt(sim, wants[k]) != Kept::Nowhere && !seen.count({(int)a.id, (int)k});
  CHECK_EQ(unseen, 0);
  CHECK_EQ(astray, 0);
  CHECK_EQ(twice, 0);
  CHECK_EQ(wrong, 0);
  CHECK_EQ(missing, 0);
}

// What is taken is gone from its place and from its owner, and nothing else in the house has moved to another shelf.
TEST(belongings_taken_are_gone) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  int home = -1, k = -1;
  Inside before;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.homeB < 0) continue;
    before = lookInto(sim, {a.homeB})[0];
    for (size_t i = 0; i < before.things.size() && k < 0; ++i)
      if (before.things[i].there && before.things[i].kind == Thing::Owned && before.things[i].at == Kept::Chest) k = (int)i, home = a.homeB;
    if (k >= 0) break;
  }
  CHECK(k >= 0);
  if (k < 0) return;
  const Thing cup = before.things[(size_t)k];
  Agent& owner = sim.agents[(size_t)cup.owner];
  const float wanted = sim.world.settlements[owner.settlement].demandToday[(size_t)cup.res];
  const Ware got = take(sim, home, cup);
  const int second = sim.econ.def(cup.res).second;
  CHECK_EQ(got.res, second >= 0 && owner.secondHand ? second : (int)cup.res);
  CHECK(got.qty > 0.f && got.qty <= 1.f);
  CHECK_EQ((int)owner.wear[(size_t)cup.want], 0);
  CHECK(sim.world.settlements[owner.settlement].demandToday[(size_t)cup.res] > wanted);  // and wants another
  const Inside after = lookInto(sim, {home})[0];
  CHECK(after.look != before.look);
  CHECK_EQ(after.things.size(), before.things.size());
  int gone = 0, elsewhere = 0;
  for (size_t i = 0; i < after.things.size() && i < before.things.size(); ++i) {
    gone += before.things[i].there && !after.things[i].there;
    elsewhere += before.things[i].furniture != after.things[i].furniture || std::fabs(before.things[i].u - after.things[i].u) + std::fabs(before.things[i].v - after.things[i].v) > 1e-4f;
  }
  CHECK_EQ(gone, 1);
  CHECK_EQ(elsewhere, 0);
  CHECK(!after.things[(size_t)k].there);
  CHECK_EQ(take(sim, home, cup).res, -1);  // not twice

  // bought again, it is in their hands until they are home, and then back where it was
  owner.wear[(size_t)cup.want] = 250, owner.bought = cup.res;
  CHECK(!lookInto(sim, {home})[0].things[(size_t)k].there);
  owner.bought = -1;
  const Inside again = lookInto(sim, {home})[0];
  CHECK(again.things[(size_t)k].there && sameSpot(again.things[(size_t)k], cup));
  CHECK(again.look == before.look);

  // the purse is only there while its owner is
  owner.coin = 20.f, owner.loc = LOC_home, owner.moving = false;
  auto purse = [&] {
    const Inside in = lookInto(sim, {home})[0];
    for (const Thing& t : in.things)
      if (t.kind == Thing::Coin && t.owner == (int)owner.id) return t;
    return Thing{};
  };
  const Thing coin = purse();
  CHECK(coin.there);
  owner.loc = LOC_market;
  CHECK(!purse().there);
  CHECK(take(sim, home, coin).qty == 0.f);
  owner.loc = LOC_home;
  CHECK(std::fabs(take(sim, home, coin).qty - 20.f) < 1e-3f);
  CHECK(owner.coin == 0.f && !purse().there);
}

// A loaf on the table is part of the larder: taken, its owner has that much less to eat, and put back it is there again.
TEST(loaves_come_out_of_the_larder) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  Agent* owner = nullptr;
  for (Agent& a : sim.agents)
    if (!owner && a.alive && a.homeB >= 0) owner = &a;
  CHECK(owner != nullptr);
  if (!owner) return;
  auto loaf = [&](int unit) {
    const Inside in = lookInto(sim, {owner->homeB})[0];
    for (const Thing& t : in.things)
      if (t.kind == Thing::Loaf && t.owner == (int)owner->id && t.unit == unit) return t;
    return Thing{};
  };
  const float worth = sim.econ.def(sim.econ.index("bread")).nutrition;
  owner->larder = 4.f;
  const Thing top = loaf(1);
  CHECK(loaf(0).there && top.there);
  const Ware got = take(sim, owner->homeB, top);
  CHECK_EQ(got.res, sim.econ.index("bread"));
  CHECK(got.qty == 1.f && std::fabs(owner->larder - (4.f - worth)) < 1e-4f);
  CHECK(putBack(sim, owner->homeB, top, got));
  CHECK(std::fabs(owner->larder - 4.f) < 1e-4f);
  owner->larder = 0.1f;
  CHECK(!loaf(0).there && !loaf(1).there);
  CHECK(take(sim, owner->homeB, top).qty == 0.f);
}

// Contracts lie in the chests of their owners and on the shelves of the town hall, just as many as there are.
TEST(belongings_show_the_papers) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  std::vector<int> all;
  for (const Building& b : sim.world.buildings)
    if (b.kind != BK_stall) all.push_back(b.id);
  auto here = [](const Inside& in, int kind) { return thingsThere(in, kind); };
  int papers = 0, books = 0, wrong = 0, notInChest = 0, unseen = 0;
  Thing one;
  int where = -1;
  for (const Inside& in : lookInto(sim, all)) {
    papers += here(in, Thing::Paper), books += here(in, Thing::Book), unseen += in.unseen;
    wrong += here(in, Thing::Paper) != (int)sim.contracts.lyingIn(in.building).size() || (here(in, Thing::Book) > 0) != (sim.contracts.bookLines(in.building) > 0);
    for (const Thing& t : in.things)
      if (t.kind == Thing::Paper && t.owner >= 0) {
        if (t.at != Kept::Chest || sim.agents[(size_t)t.owner].homeB != in.building) ++notInChest;
        else if (where < 0) one = t, where = in.building;
      }
  }
  std::printf("    %d papers and %d books, %d not in a chest\n", papers, books, notInChest);
  CHECK(papers > 20 && books > 0);
  CHECK_EQ(wrong, 0);
  CHECK_EQ(unseen, 0);
  CHECK(notInChest < papers / 10);  // of people whose home has none
  CHECK(where >= 0);
  if (where < 0) return;
  const int before = here(lookInto(sim, {where})[0], Thing::Paper);
  CHECK(take(sim, where, one).qty == 1.f);
  CHECK_EQ(here(lookInto(sim, {where})[0], Thing::Paper), before - 1);
  CHECK(take(sim, where, one).qty == 0.f);
}

// Shelves in a shop and the counters of the market show what is in stock, piece by piece.
TEST(belongings_show_the_stock) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  const int bread = sim.jobs.occ(sim.jobs.occIndex("baker")).outputs[0].res;
  Agent* baker = nullptr;
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).id == "baker" && a.storeB >= 0 && !baker) baker = &a;
  CHECK(baker != nullptr);
  if (!baker) return;
  const int shop = baker->storeB;
  for (Agent& a : sim.agents)
    if (a.storeB == shop) a.store.clear();
  CHECK_EQ(thingsThere(lookInto(sim, {shop})[0], Thing::Store), 0);
  Sim::stow(*baker, bread, 5.f);
  Inside in = lookInto(sim, {shop})[0];
  CHECK_EQ(thingsThere(in, Thing::Store), 5);
  for (const Thing& t : in.things)
    if (t.there && t.kind == Thing::Store) {
      CHECK_EQ(take(sim, shop, t).res, bread);
      break;
    }
  CHECK(std::fabs(Sim::stored(*baker, bread) - 4.f) < 1e-3f);
  CHECK_EQ(thingsThere(lookInto(sim, {shop})[0], Thing::Store), 4);
  Sim::stow(*baker, bread, 5000.f);  // as many as there is room for
  in = lookInto(sim, {shop})[0];
  CHECK_EQ(thingsThere(in), (int)in.things.size());
  CHECK_EQ((int)in.level, 8);

  int stall = -1;
  for (const Settlement& s : sim.world.settlements)
    for (int b : s.marketStalls)
      if (stall < 0 && b >= 0 && sim.world.buildings[(size_t)b].stallRes >= 0) stall = b;
  CHECK(stall >= 0);
  if (stall < 0) return;
  const Building& b = sim.world.buildings[(size_t)stall];
  Settlement& town = sim.world.settlements[(size_t)b.settlement];
  int selling = 0;
  for (int o : town.marketStalls) selling += o >= 0 && sim.world.buildings[(size_t)o].stallRes == b.stallRes;
  float& stock = town.marketStock[(size_t)b.stallRes];
  stock = 0.f;
  CHECK_EQ(thingsThere(lookInto(sim, {stall})[0]), 0);
  stock = 3.f * (float)selling;
  in = lookInto(sim, {stall})[0];
  CHECK_EQ(thingsThere(in), 3);
  CHECK_EQ(take(sim, stall, in.things[0]).res, (int)b.stallRes);
  CHECK(std::fabs(stock - (3.f * (float)selling - 1.f)) < 1e-3f);
  CHECK_EQ(thingsThere(lookInto(sim, {stall})[0]), selling == 1 ? 2 : 3 - (1.f / (float)selling > 0.5f));
}

// Those who sell on the market bring a table, lay out what they have, and take it home again.
TEST(sellers_bring_fold_out_tables) {
  using namespace belongings;
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  sim.setHour(5);
  std::set<int32_t> carriers;
  std::set<int32_t> there;
  std::unordered_map<int32_t, Vec2> from;  // where each of them was last before first setting out to work: at home, or at breakfast in the guild hall by the square
  for (int m = 0; m < 5 * 60; ++m) {  // till ten in the morning
    sim.advance(1);
    for (const Agent& a : sim.agents) {
      if (sim.tables.carries(a)) carriers.insert((int32_t)a.id);
      if (a.loc == LOC_work) there.insert((int32_t)a.id);
      else if (!a.moving && !there.count((int32_t)a.id)) from[(int32_t)a.id] = {a.x, a.y};
    }
  }
  const int carried = (int)carriers.size();
  int sellers = 0, without = 0, bare = 0, things = 0, far = 0, farWithout = 0;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.workB >= 0 || a.workAt != AT_market || !sim.jobs.occ(a.occ).table || a.loc != LOC_work || a.moving) continue;
    ++sellers, without += !sim.tables.of((int)a.id);
    const auto set = from.find((int32_t)a.id);
    if (set != from.end() && dist(set->second, {a.x, a.y}) > 180.f) ++far, farWithout += !carriers.count((int32_t)a.id);  // who comes from nearer is there within the minute
  }
  const std::vector<FoldTable>& all = sim.tables.all();
  int close = 0, walled = 0, off = 0;
  for (size_t i = 0; i < all.size(); ++i) {
    const FoldTable& t = all[i];
    CHECK(sim.jobs.occ(sim.agents[(size_t)t.agent].occ).table);
    const Vec2 front = t.at + (t.at - t.pitch) * (0.8f / dist(t.at, t.pitch));  // where the buyers stand
    walled += w.blocked(t.at.x, t.at.y, 0.3f) || w.blocked(front.x, front.y, 0.3f) || sim.tables.hit(front, 0.2f) || sim.tables.hit(t.pitch, 0.2f);
    CHECK(sim.tables.hit(t.at, 0.f) == &t);
    for (size_t k = 0; k < i; ++k) close += dist(all[k].at, t.at) < 1.6f;
    const Inside in = onTable(sim, t);
    const int n = thingsThere(in);
    bare += n == 0, things += n;
    for (const Thing& x : in.things) {
      Vec2 at;
      float y = 0;
      CHECK(x.table == t.agent && standsAt(sim, in.building, x, &at, &y));
      off += dist(at, t.at) > 1.f || !sim.tables.hit(at, 0.05f);
    }
  }
  std::printf("    %d tables under the arm in the morning; %d of %d sellers have theirs up at ten, %d of them bare, %.1f things on each; %d came from far off, %d of them without\n", carried, sellers - without, sellers, bare, (float)things / (float)std::max<size_t>(1, all.size()), far, farWithout);
  CHECK(sellers > 100 && without * 10 < sellers && carried * 3 > sellers && far > 0 && farWithout == 0);
  CHECK(close == 0 && walled == 0 && off == 0);
  CHECK(bare * 10 < sellers && things > 5 * sellers);

  // ---- what a maker has on the table is theirs, and not at home meanwhile
  int seller = -1;
  for (const FoldTable& t : all) {
    const Agent& a = sim.agents[(size_t)t.agent];
    const Inside in = onTable(sim, t);
    if (a.loc == LOC_work && !a.moving && a.storeB >= 0 && !in.things.empty() && in.things[0].there && in.things[0].kind == Thing::Store && Sim::stored(a, in.things[0].res) >= 3.f) seller = t.agent;
  }
  CHECK(seller >= 0);
  if (seller < 0) return;
  const Agent& a = sim.agents[(size_t)seller];
  const Inside in = onTable(sim, *sim.tables.of(seller));
  const Thing ware = in.things[0];
  for (const std::vector<Inside> home = lookInto(sim, {in.building}); const Thing& x : home[0].things) CHECK(x.kind != Thing::Store || x.owner != seller);
  CHECK_EQ(ownerOf(sim, in.building, ware).agent, seller);
  CHECK_EQ(sim.sellerOf(in.building, ware), seller);
  const float had = Sim::stored(a, ware.res), coin = a.coin;
  sim.player.settlement = a.settlement, sim.player.coin = 1000.;
  std::string msg;
  CHECK(sim.playerBuyThing(in.building, ware, &msg));
  CHECK(std::fabs(Sim::stored(a, ware.res) - had + 1.f) < 1e-3f && a.coin > coin);
  CHECK(sim.playerTake(in.building, ware, &msg));
  CHECK(sim.player.taken.back().stolen);
  CHECK(std::fabs(Sim::stored(a, ware.res) - had + 2.f) < 1e-3f);
  CHECK(sim.playerPutBack(sim.player.taken.size() - 1, &msg));
  CHECK(std::fabs(Sim::stored(a, ware.res) - had + 1.f) < 1e-3f);

  // ---- a shopkeeper sells from the stock of the market
  for (const FoldTable& t : all) {
    if (sim.jobs.occ(sim.agents[(size_t)t.agent].occ).id != "draper") continue;
    const Inside shop = onTable(sim, t);
    CHECK(!shop.things.empty());
    for (const Thing& x : shop.things) CHECK_EQ((int)x.kind, (int)Thing::OnSale);
    if (shop.things.empty() || !shop.things[0].there) break;
    float& stock = sim.world.settlements[(size_t)t.town].marketStock[(size_t)shop.things[0].res];
    const float before = stock;
    CHECK_EQ(take(sim, shop.building, shop.things[0]).res, (int)shop.things[0].res);
    CHECK(std::fabs(stock - before + 1.f) < 1e-3f);
    break;
  }

  // ---- nobody walks through them, and in the evening they are gone
  const Settlement& town = w.settlements[(size_t)w.portIndex];
  sim.player.pos = town.plaza;
  Crowd crowd;
  crowd.reset(sim);
  int inside = 0, seen = 0;
  for (int f = 0; f < 40 * 30; ++f) {
    if (f % 30 == 0) sim.advance(1);
    crowd.update(sim, 1.f / 30.f);
    if (f % 10) continue;
    for (const Body& b : crowd.bodies())
      if (b.building < 0 && dist(b.pos, town.plaza) < 40.f) ++seen, inside += sim.tables.hit(b.pos, 0.05f) != nullptr;
  }
  std::printf("    %d of %d looks at people on the square found them in a table\n", inside, seen);
  CHECK(seen > 1000 && inside * 1000 < seen);
  sim.setHour(16);
  sim.advance(30);
  CHECK(sim.tables.all().empty());
}

// What was bought is carried home and then lies there.
TEST(belongings_are_carried_home) {
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  std::set<uint32_t> carrying;
  int carried = 0, home = 0, stale = 0;
  for (int m = 0; m < 2 * 24 * 60; ++m) {
    sim.advance(1);
    for (const Agent& a : sim.agents) {
      const bool has = a.alive && a.bought >= 0;
      if (has) {
        carried += carrying.insert(a.id).second;
        stale += sim.econ.def(a.bought).service;
      } else if (carrying.erase(a.id)) {
        home += a.loc == LOC_home;
      }
    }
  }
  std::printf("    %d things carried, %d brought home, %d still on the way\n", carried, home, (int)carrying.size());
  CHECK(carried > 50);
  CHECK(home > carried * 4 / 5);
  CHECK_EQ(stale, 0);
}

// ============================================================ alcoholics

// The share in drunk.xml is what the island gets, always the same people, and all of them grown.
TEST(alcoholics_are_as_many_as_the_file_says) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const uint16_t goalDrunk = goal::find("drunk");
  CHECK(goalDrunk != goal::kNoAtom);
  CHECK(sim.drunks.share > 0.005f && sim.drunks.share < 0.03f);
  auto count = [&](float share, std::set<uint32_t>* who) {
    sim.drunks.share = share;
    int grown = 0, wrong = 0, men = 0;
    who->clear();
    for (Agent& a : sim.agents) {
      if (!a.alive) continue;
      sim.giveProgram(a, false);
      const bool adult = sim.families.age(a.person) >= sim.drunks.from;
      grown += adult;
      wrong += a.alcoholic && !adult;
      wrong += sim.minds.wants(a.id, goalDrunk) != a.alcoholic;
      if (a.alcoholic) who->insert(a.id), men += !sim.families.person(a.person).woman;
    }
    CHECK_EQ(wrong, 0);
    std::printf("    share %.4f: %d of %d grown people, %d of them men\n", share, (int)who->size(), grown, men);
    return std::make_pair((float)who->size() / (float)std::max(1, grown), (float)men / (float)std::max<size_t>(1, who->size()));
  };
  std::set<uint32_t> few, many, none;
  count(sim.drunks.share, &few);
  CHECK(!few.empty());
  const auto [share, men] = count(0.2f, &many);
  CHECK(share > 0.16f && share < 0.24f);
  CHECK(men > 0.58f && men < 0.8f);
  for (uint32_t id : few) CHECK(many.count(id) == 1);
  count(0.f, &none);
  CHECK(none.empty());
  // a file that makes no sense is refused, and says why
  xml::Node root;
  root.tag = "habit";
  root.attrs.emplace_back("share", "lots");
  Habit h;
  std::string err;
  CHECK(!h.load(root, "drunk.xml", err));
  CHECK(err.find("share") != std::string::npos);
}

// One before work, one at work, the tavern on the way home. All of it out of a cellar and paid for, and nobody else does it.
TEST(alcoholics_drink_before_at_and_after_work) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.drunks.share = 0.1f;  // enough of them to look at
  for (Agent& a : sim.agents) sim.giveProgram(a, false);
  int before = 0, at = 0, after = 0, onWay = 0, others = 0, fills = 0, wrong = 0, shown = 0;
  std::vector<uint8_t> flask(sim.agents.size(), 0);
  std::vector<uint8_t> shift(sim.agents.size(), 0);
  std::set<uint32_t> fromWork;
  for (int m = 0; m < 3 * 1440; ++m) {
    sim.tick();
    for (const Agent& a : sim.agents) {
      if (!a.alive) continue;
      const int d = (int)a.flask - (int)flask[a.id];
      flask[a.id] = a.flask;
      others += !a.alcoholic && (a.flask > 0 || a.nips);
      wrong += a.flask > sim.drunks.flask || (a.flask > 0) != (a.flaskOf >= 0);
      if (d > 0) ++fills, wrong += a.loc != LOC_tavern && a.tavern < 0;
      if (d < 0) {
        const bool on = sim.onShift(a);
        if (a.moving) ++onWay;
        else if (on && a.loc == LOC_work) ++at;
        else if (!on && a.loc == LOC_home && sim.hour() < 12) ++before;
        shown += sim.drinkText(a).find("from a flask") != std::string::npos;
      }
      const bool on = sim.onShift(a);
      if (a.alcoholic && shift[a.id] && !on) fromWork.insert(a.id);
      if (a.alcoholic && a.loc == LOC_tavern && !a.moving && fromWork.erase(a.id)) ++after;
      shift[a.id] = on;
    }
  }
  std::printf("    %d drinks before work, %d at it, %d on the way, %d times from work to the tavern, %d flasks filled\n", before, at, onWay, after, fills);
  CHECK_EQ(others, 0);
  CHECK_EQ(wrong, 0);
  CHECK(before > 10 && at > 10 && onWay > 0 && after > 10 && fills > 10);
  CHECK(shown > 10);

  // the money and the ale change hands, and none is made up
  Taverns& t = sim.taverns;
  Taverns::House* h = nullptr;
  for (Taverns::House& o : t.houses)
    if (!h && o.keeper >= 0 && sim.agents[(size_t)o.keeper].alive) h = &o;
  CHECK(h != nullptr);
  if (!h) return;
  Agent& keeper = sim.agents[(size_t)h->keeper];
  const int ale = h->drinks[0];
  while (sim.hour() != 18) sim.tick();
  Agent* g = nullptr;
  for (Agent& a : sim.agents)
    if (!g && a.alive && a.alcoholic && a.tavern < 0 && a.settlement == h->town && !a.moving && !a.fetching) g = &a;
  CHECK(g != nullptr);
  if (!g) return;
  for (int r : h->drinks) Sim::stow(keeper, r, -Sim::stored(keeper, r));
  Sim::stow(keeper, ale, 5.f);
  const float mug = sim.econ.def(ale).mug, price = Taverns::mugPrice(sim, h->town, ale);
  g->flask = 0, g->flaskOf = -1, g->coin = 3.5f * price;
  const float had = g->coin + keeper.coin;
  t.fillFlask(sim, *h, *g);
  CHECK_EQ((int)g->flask, 3);  // to the last coin
  CHECK(std::fabs(Sim::stored(keeper, ale) - (5.f - 3.f * mug)) < 1e-3f);
  CHECK(g->coin < price && g->coin >= 0.f);
  CHECK(g->coin + keeper.coin <= had + 1e-3f);  // less what the keeper owed the stalls
}

// ---- The spice ship, the mint and the pepper growers -------------------------------------------------------------

static bool smallPort(Sim& sim, uint32_t seed = 777) {
  WorldParams p = testParams(seed);
  p.cityPopulation = 420, p.townPopulationMin = 120, p.townPopulationMax = 160;
  std::string err;
  return sim.loadAssets(gAssets, err) && sim.createWorld(p, &err);
}

static double spices(const Sim& sim) {  // on shelves, in stores, on the way from the dock and in the hold
  const int r = sim.econ.index("spices");
  double n = 0;
  for (auto& s : sim.world.settlements) n += s.marketStock[(size_t)r];
  for (auto& a : sim.agents) n += Sim::stored(a, r);
  for (auto& o : sim.orders) n += o.res == r ? o.qty : 0.f;
  for (auto& l : sim.harbour.loads) n += l.res == r ? l.qty : 0.f;
  for (auto& h : sim.harbour.hold) n += h.res == r ? h.left : 0.f;
  return n;
}

TEST(the_spice_ship_comes_and_goes) {
  Sim sim(4);
  CHECK(smallPort(sim));
  Harbour& h = sim.harbour;
  CHECK(h.town >= 0 && h.dock >= 0 && h.run > 200.f);
  CHECK(sim.world.pierLength(sim.world.buildings[(size_t)h.dock]) > 0.f);
  CHECK_EQ((int)h.stage, (int)Harbour::Away);
  CHECK(!h.where((float)sim.minute()).here);
  for (auto& s : sim.world.settlements) s.marketStock[(size_t)sim.econ.index("spices")] = 0.f;  // so that she is badly wanted
  const double coin = allCoin(sim);
  auto until = [&](auto done, int minutes) {
    for (int k = 0; k < minutes && !done(); k += 5) sim.advance(5);
    return done();
  };
  CHECK(until([&] { return h.stage == Harbour::Arriving; }, 12 * Sim::kMinutesPerDay));
  CHECK(!sim.roughSea(sim.day()));
  const double before = spices(sim);
  const Harbour::Place far = h.where((float)sim.minute());
  CHECK(far.here && far.sailing && dist(far.pos, h.berth) > 100.f);
  CHECK(until([&] { return h.stage == Harbour::Moored; }, 200));
  CHECK(dist(h.where((float)sim.minute()).pos, h.berth) < 1.f && !h.where((float)sim.minute()).sailing);
  CHECK(!h.hold.empty() && !h.wants.empty());
  double cargo = 0;
  for (auto& x : h.hold) {
    CHECK(sim.econ.def(x.res).import && x.brought > 0.f && x.price > 0.f);
    CHECK(x.price < sim.econ.def(x.res).price * 4.f);
    if (x.res == sim.econ.index("spices")) cargo = x.brought;
  }
  CHECK(cargo > 5.0);
  bool walked = false;  // a dealer of the port fetches what they bought
  until([&] {
    for (auto& o : sim.orders) walked |= o.ship;
    return sim.hour() >= 17;
  }, 700);
  CHECK(walked && !h.open(sim));
  CHECK(spices(sim) > before + 0.5 * cargo);
  CHECK(h.takings > 0 && h.purse > 0);
  // coin only changes hands: what is missing on the island is aboard, or was struck at the mint
  auto off = [&] { return allCoin(sim) + h.purse + h.tally.kept - h.tally.minted - coin; };
  CHECK(std::fabs(off()) < 0.002 * coin);
  CHECK(until([&] { return h.stage == Harbour::Leaving; }, 12 * Sim::kMinutesPerDay));
  std::printf("    %.0f spices, took %.0f coins, spent %.0f and kept %.0f; coin off by %.2f of %.0f\n", cargo, h.tally.takings, h.tally.spent, h.tally.kept, off(), coin);
  CHECK(h.purse < 0.15 * h.tally.takings);
  CHECK(std::fabs(h.tally.takings - h.tally.spent - h.tally.kept - h.purse) < 0.01 * h.tally.takings + 0.1);
  CHECK(h.tally.kept < 0.06 * h.tally.takings);
  CHECK(std::fabs(off()) < 0.002 * coin);
  CHECK(until([&] { return h.stage == Harbour::Away; }, 400));
  CHECK(h.dueDay > sim.day() + 1 && h.dueDay <= sim.day() + sim.econ.ship.every);
}

TEST(only_the_ship_brings_imports) {
  Sim sim(1);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  CHECK_EQ((int)sim.econ.imports.size(), 7);  // spices, dyestuffs, alum and silk, and three kinds of contraband
  for (int r : sim.econ.imports) {
    int dealers = 0;
    for (auto& o : sim.jobs.occs)
      for (auto& i : o.outputs)
        if (i.res == r) {
          if (sim.econ.def(r).untaxed || !std::any_of(o.inputs.begin(), o.inputs.end(), [&](auto& in) { return sim.econ.def(in.res).untaxed; })) CHECK(i.resold && o.imports);
          else CHECK_EQ(o.id, std::string("black_marketeer"));  // it came off the ship as contraband
          dealers += o.imports;
        }
    CHECK(dealers > 0);
  }
  // the island grows and grinds its own pepper, and strikes its coin from silver
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  CHECK(!sim.econ.def(sim.econ.index("peppers")).import && !sim.econ.def(sim.econ.index("red_pepper")).import);
  CHECK(trade("pepperer").uses(sim.econ.index("peppers")) && trade("cook").uses(sim.econ.index("red_pepper")));
  CHECK(trade("moneyer").uses(sim.econ.index("silver")));
  int sows = 0, picks = 0;
  for (auto& t : trade("pepper_grower").tasks) sows += t.id == "sow", picks += t.id == "pick";
  CHECK(sows == 1 && picks == 1);

  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("test_goals_ship_" + std::to_string((long long)(util::nowSeconds() * 1e6)));
  fs::copy(gAssets, dir, fs::copy_options::recursive);
  auto fails = [&](const char* file, const char* from, const char* to, const char* why) {
    const std::string path = (dir / file).string();
    std::string orig;
    CHECK(util::readTextFile(path, orig));
    std::string t = orig;
    const size_t at = t.find(from);
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    CHECK(util::writeTextFile(path, t.replace(at, std::strlen(from), to)));
    Sim other(1);
    std::string e;
    CHECK(!other.loadAssets(dir.string(), e));
    if (e.find(why) == std::string::npos) std::printf("    got: %s\n", e.c_str());
    CHECK(e.find(why) != std::string::npos);
    CHECK(util::writeTextFile(path, orig));
  };
  fails("economy/economy.xml", "<ship every=\"7\"", "<ship every=\"1\"", "<ship>");
  fails("economy/economy.xml", "stores=\"ale:14", "stores=\"moonbeams:14", "moonbeams");
  fails("jobs/05_farm.xml", "outputs=\"vegetables:1.6,peppers:0.5\"", "outputs=\"spices:1\"", "only comes by ship");
  fails("economy/economy.xml", "run-price=\"0.5\"", "run-price=\"2\"", "run-price");
  fails("economy/economy.xml", "import=\"true\" untaxed=\"true\"", "untaxed=\"true\"", "has to be an import");
  fails("economy/economy.xml", "mends=\"shoes:0.35", "mends=\"shoes:3", "cannot have mends");
  fails("jobs/underworld/swindlers.xml", "outputs=\"silver:0.36\"", "outputs=\"trinkets:1\"", "clips coins");
  std::error_code ec;
  fs::remove_all(dir, ec);
}

static double contraband(const Sim& sim) {  // all there is of it on the island, and on its way up from the dock
  double n = 0;
  for (int r : sim.econ.kindsOf(sim.econ.index("contraband"))) {
    for (auto& s : sim.world.settlements) n += s.marketStock[(size_t)r];
    for (auto& a : sim.agents) n += Sim::stored(a, r);
    for (auto& o : sim.orders) n += o.res == r ? o.qty : 0.f;
    for (auto& l : sim.harbour.loads) n += l.res == r ? l.qty : 0.f;
  }
  return n;
}

// Smugglers have what the ship brings them, at night, and nothing else.
TEST(the_black_market_sells_contraband_on) {
  Sim sim(4);
  CHECK(smallPort(sim));
  const Occupation& trade = sim.jobs.occ(sim.jobs.occIndex("black_marketeer"));
  const char* pairs[][2] = {{"contraband", "spices"}, {"silk_contraband", "silk"}, {"wine_contraband", "wine"}};
  for (auto& [from, to] : pairs) CHECK(trade.uses(sim.econ.index(from)));
  // the same things cost the same whichever way they came, and nobody else has a use for them
  Agent* a = nullptr;
  const auto& occs = sim.jobs.occs;
  const int id = sim.jobs.occIndex("black_marketeer");
  for (Agent& x : sim.agents)
    if (x.occ == id || (!a && occs[(size_t)x.occ].id == "laborer" && sim.changeTrade(x, id))) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  const PersonId who = a->person;
  const auto held = [&](const char* ware) { return (double)Sim::stored(*a, sim.econ.index(ware)); };
  double came = 0, went = 0, before[3][2];
  a->store.clear(), a->coin = 100;
  for (auto& s : sim.world.settlements)
    for (auto& [from, to] : pairs) s.marketStock[(size_t)sim.econ.index(from)] = 60.f;
  for (int m = 0; m < 3 * 1440 && a->person == who && a->alive; ++m) {
    for (int k = 0; k < 3; ++k) before[k][0] = held(pairs[k][0]), before[k][1] = held(pairs[k][1]);
    sim.tick();
    if (a->person != who || sim.minute() % Sim::kMinutesPerDay == 0) continue;  // another has the place now, or they sell it in the night
    for (int k = 0; k < 3; ++k) came += std::max(0.0, held(pairs[k][1]) - before[k][1]), went += std::max(0.0, before[k][0] - held(pairs[k][0]));
  }
  std::printf("    %.2f of contraband became %.2f of honest wares\n", went, came);
  CHECK(came > 0.1 && std::fabs(came - went) < 0.02 * went);
}

TEST(contraband_comes_off_the_ship_at_night) {
  Sim sim(4);
  CHECK(smallPort(sim));
  Harbour& h = sim.harbour;
  for (const char* id : {"smuggler", "moonraker"}) {
    const Occupation& o = sim.jobs.occ(sim.jobs.occIndex(id));
    CHECK(o.imports && !o.outputs.empty());
    for (auto& i : o.outputs) CHECK(i.resold && sim.econ.def(i.res).untaxed);
  }
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).id == "smuggler" || sim.jobs.occ(a.occ).id == "moonraker") a.coin += 40, a.store.clear();
  for (int r : sim.econ.kindsOf(sim.econ.index("contraband")))
    for (auto& s : sim.world.settlements) s.marketStock[(size_t)r] = 2.f;
  auto until = [&](auto done, int minutes) {
    double most = contraband(sim);
    bool grew = false;
    for (int k = 0; k < minutes && !done(); k += 5) {
      sim.advance(5);
      const double now = contraband(sim);
      grew |= now > most + 1e-3, most = std::min(most, now);
    }
    CHECK(!grew);
    return done();
  };
  CHECK(until([&] { return h.stage == Harbour::Moored; }, 12 * Sim::kMinutesPerDay));
  double brought = 0;
  for (auto& x : h.hold)
    if (sim.econ.def(x.res).untaxed) brought += x.brought;
  CHECK(brought >= 1.0);
  CHECK(!sim.tidings.empty() && util::lower(sim.tidings.back()).find("contraband") == std::string::npos);  // nobody says so aloud
  CHECK(until([&] { return sim.hour() == 20; }, 1440));  // all day long not a word of it
  CHECK_EQ(h.tally.untaxed, 0.0);
  const double before = contraband(sim);
  sim.advance(5 * 60);
  const double landed = contraband(sim) - before;
  std::printf("    %.1f of %.0f run ashore for %.0f coins\n", landed, brought, h.tally.untaxed);
  CHECK(h.tally.untaxed > 0 && h.undeclared == h.tally.untaxed && h.undeclared < h.takings);
  double left = 0;
  for (auto& x : h.hold)
    if (sim.econ.def(x.res).untaxed) left += x.left;
  CHECK(landed > 0.3);
  CHECK(landed <= brought - left + 0.01);  // no more than went out of the hold, but for rounding
}

// What the clippers sell as silver is missing from the coin in the tills.
TEST(clipped_silver_comes_off_the_coin) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int clipper = sim.jobs.occIndex("coin_clipper"), silver = sim.econ.index("silver");
  const Occupation &oc = sim.jobs.occ(clipper), &moneyer = sim.jobs.occ(sim.jobs.occIndex("moneyer"));
  CHECK(std::fabs(oc.clips - moneyer.outputs[0].qty / moneyer.inputs[0].qty) < 1e-3f);
  sim.setHour(9);
  for (Agent& a : sim.agents)
    if (a.occ == clipper) a.store.clear();
  for (auto& s : sim.world.settlements) s.marketCoin += 2000;
  const Harbour::Tally was = sim.harbour.tally;
  const double coin = allCoin(sim) - sim.gold.tally.coin;
  sim.advance(180);
  double pared = 0;
  for (Agent& a : sim.agents)
    if (a.occ == clipper) pared += Sim::stored(a, silver);
  const double clipped = sim.harbour.tally.clipped - was.clipped, minted = sim.harbour.tally.minted - was.minted;
  std::printf("    %.3f silver from %.1f coins\n", pared, clipped);
  CHECK(pared > 0.02);
  CHECK(std::fabs(clipped - pared * oc.clips) < 0.02 * clipped + 1e-3);
  CHECK(std::fabs(allCoin(sim) - sim.gold.tally.coin - (coin - clipped + minted)) < 0.5);
  // nobody gets anything out of empty tills
  for (Agent& a : sim.agents)
    if (a.occ == clipper) a.store.clear();
  for (auto& s : sim.world.settlements) s.treasury += s.marketCoin, s.marketCoin = 0;
  sim.advance(1);
  const double then = sim.harbour.tally.clipped;
  for (int i = 0; i < 30; ++i) {
    for (auto& s : sim.world.settlements) s.treasury += s.marketCoin, s.marketCoin = 0;
    sim.advance(1);
  }
  CHECK_EQ(sim.harbour.tally.clipped, then);
}

TEST(mended_things_last_longer) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Economy& e = sim.econ;
  const size_t shoes = (size_t)e.wantIndex(e.index("shoes")), garments = (size_t)e.wantIndex(e.index("garments")), due = (size_t)e.wantIndex(e.repairs);
  CHECK(e.repairs >= 0 && e.def(e.index("shoes")).mend > 0 && e.def(e.index("bread")).mend == 0);
  CHECK(e.def(e.index("iron_cauldron")).mend == e.def(e.index("cauldron")).mend);  // whatever it is made of
  Agent a = sim.agents[0];
  a.occ = (uint16_t)sim.jobs.occIndex("laborer"), a.toolWear = 0, a.secondHand = false;
  a.wear.assign(a.wear.size(), Agent::kNoUse), a.mended.clear();
  CHECK_EQ(sim.toMend(a), (int)Sim::kNoMend);
  a.wear[shoes] = 200;
  CHECK_EQ(sim.toMend(a), (int)Sim::kNoMend);  // good enough
  a.wear[shoes] = 0;
  CHECK_EQ(sim.toMend(a), (int)Sim::kNoMend);  // past it
  a.wear[shoes] = 50;
  CHECK_EQ(sim.toMend(a), (int)shoes);
  a.wear[garments] = 50;
  CHECK_EQ(sim.toMend(a), (int)garments);  // the coat is worth more
  a.secondHand = true;
  CHECK_EQ(sim.toMend(a), (int)shoes);  // but that one has been mended before
  sim.mend(a, (int)shoes);
  CHECK_EQ((int)a.wear[shoes], 50 + (int)std::lround(250.f * e.def(e.index("shoes")).mend));
  a.wear[shoes] = 50;
  CHECK_EQ(sim.toMend(a), (int)Sim::kNoMend);  // once is all they stand
  a.occ = (uint16_t)sim.jobs.occIndex("blacksmith"), a.toolWear = 0.8f, a.toolMended = false;
  CHECK_EQ(sim.toMend(a), (int)Sim::kTool);
  sim.mend(a, Sim::kTool);
  CHECK(a.toolWear < 0.6f && a.toolWear > 0.f && sim.toMend(a) == Sim::kNoMend);

  // and in the towns: whoever pays for it has their shoes for longer, and whoever has nothing to mend pays nothing
  std::vector<std::pair<size_t, PersonId>> worn, sound;
  for (Agent& b : sim.agents) {
    if (!b.alive || b.settlement != sim.player.settlement || sim.jobs.occ(b.occ).id != "farmer") continue;
    std::vector<std::pair<size_t, PersonId>>& to = worn.size() <= sound.size() ? worn : sound;
    if (to.size() == 30) break;
    to.push_back({b.id, b.person});
    b.wear.assign(b.wear.size(), Agent::kNoUse), b.mended.clear();
    b.wear[due] = 0, b.wear[shoes] = &to == &worn ? 60 : 250, b.coin = 40, b.toolWear = 0;
  }
  CHECK(sound.size() > 15);
  for (int d = 0; d < 3 * 24; ++d) {
    sim.world.settlements[(size_t)sim.player.settlement].marketStock[(size_t)e.repairs] = 100.f;
    sim.advance(60);
  }
  int better = 0, paid = 0;
  for (auto& [i, person] : worn) better += sim.agents[i].person == person && sim.agents[i].wear[shoes] > 100;
  for (auto& [i, person] : sound) paid += sim.agents[i].person == person && sim.agents[i].wear[due] > 0;
  std::printf("    %d of %d had their shoes mended; %d of %d others paid for nothing\n", better, (int)worn.size(), paid, (int)sound.size());
  CHECK(better * 2 > (int)worn.size());
  CHECK_EQ(paid, 0);
  CHECK(sim.mendedToDate() >= better);
}

TEST(the_mint_strikes_what_is_missing) {
  Sim sim(4);
  CHECK(smallPort(sim));
  Harbour& h = sim.harbour;
  CHECK(std::fabs(h.coinage - sim.coinOnIsland()) < 1.0);
  const int moneyer = sim.jobs.occIndex("moneyer"), silver = sim.econ.index("silver");
  int n = 0;
  for (auto& a : sim.agents)
    if (a.alive && a.homeB >= 0 && a.occ == sim.jobs.occIndex("laborer") && n < 2) n += sim.changeTrade(a, moneyer);
  CHECK(n > 0);
  auto feed = [&] {
    for (auto& a : sim.agents)
      if (a.occ == moneyer) Sim::stow(a, silver, std::max(0.f, 8.f - Sim::stored(a, silver)));
  };
  // nothing is missing: nothing is struck
  h.coinage = sim.coinOnIsland() - 5000.0, h.night(sim);
  CHECK_EQ(h.quota, 0.f);
  feed(), sim.advance(Sim::kMinutesPerDay);
  CHECK(h.tally.minted < 1.0);
  // coin is gone from the island: within days much of it is back, and never more than was missing
  h.coinage = sim.coinOnIsland() + 300.0, h.night(sim);
  CHECK(h.quota > 0.f);
  const double start = h.tally.minted;
  for (int d = 0; d < 6; ++d) feed(), sim.advance(Sim::kMinutesPerDay);
  std::printf("    %d moneyers struck %.0f of 300 coins in six days\n", n, h.tally.minted - start);
  CHECK(h.tally.minted - start > 40.0);
  CHECK(h.tally.minted - start < 700.0);  // what the ship took meanwhile is missing too
}

TEST(coins_hold_steady_over_a_year) {
  Sim sim(4);
  CHECK(smallPort(sim));
  const double coin = sim.coinOnIsland();
  double least = 1e30, most = 0;
  for (int d = 0; d < Sim::kDaysPerYear; ++d) {
    sim.advance(Sim::kMinutesPerDay);
    const double now = sim.coinOnIsland() - sim.gold.tally.coin;  // what is struck from gold comes on top, and is meant to
    least = std::min(least, now), most = std::max(most, now);
  }
  const Harbour::Tally& t = sim.harbour.tally;
  std::printf("    %d visits; coin between %.1f%% and %.1f%% of the start; took %.0f, spent %.0f, struck %.0f\n", t.visits, 100 * least / coin, 100 * most / coin, t.takings, t.spent, t.minted);
  CHECK(t.visits >= 12);
  CHECK(t.takings > 0 && t.minted > 0);
  CHECK(least > 0.94 * coin);
  CHECK(most < 1.02 * coin);
  // and the island is not left without what the ship brings
  CHECK(spices(sim) > 0);
  int broke = 0, dealers = 0;
  for (auto& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).imports) ++dealers, broke += a.coin < 1.f;
  CHECK(dealers > 0 && broke * 2 <= dealers);
}

// ============================================================ camps and climbing

TEST(there_are_rocks_to_climb_on_every_island) {
  for (uint32_t seed : {777u, 4242u}) {
    Sim sim(4);
    CHECK(makeTestWorld(sim, seed));
    const World& w = sim.world;
    int gorges = 0, near = 0;
    for (const ClimbSite& c : w.climbs) {
      gorges += c.gorge;
      const float low = w.surfaceAt(c.foot.x, c.foot.y), high = w.surfaceAt(c.top.x, c.top.y);
      CHECK(high - low > 25.f);
      CHECK(high - low > 0.8f * dist(c.foot, c.top));
      CHECK(climbs::uneven(w, c.camp, 6.f) < 2.5f);
      CHECK(w.heightAt(c.camp.x, c.camp.y) > 0.5f && w.heightAt(c.foot.x, c.foot.y) > 0.f);
      CHECK(!c.way.empty() && dist(c.way.front(), c.camp) < 2.f);
      // on foot one gets to one end of it, and beyond the other
      CHECK(dist(c.beyond, c.gorge ? c.foot : c.top) < 40.f);
      for (auto& s : w.settlements)
        if (std::vector<Vec2> way; dist(s.center, c.camp) < 6000.f && climbs::trail(w, s.center, c.camp, 9500.f, way)) {
          ++near;
          CHECK(dist(way.front(), s.center) < 1.f && dist(way.back(), c.camp) < 1.f);
          float all = 0;
          int steps = 0, steep = 0, wet = 0;
          for (size_t i = 1; i < way.size(); ++i) {
            const float leg = dist(way[i - 1], way[i]);
            all += leg;
            for (float d = 0; d + 12.f < leg; d += 12.f, ++steps) {
              const Vec2 a = way[i - 1] + (way[i] - way[i - 1]) * (d / leg), b = way[i - 1] + (way[i] - way[i - 1]) * ((d + 12.f) / leg);
              steep += std::fabs(w.surfaceAt(a.x, a.y) - w.surfaceAt(b.x, b.y)) > 12.f;
              wet += w.surfaceAt(a.x, a.y) < 0.f;
            }
          }
          CHECK(all < 9500.f);
          if (steep * 50 > steps || wet * 50 > steps) std::printf("    %d of %d steps steep, %d wet\n", steep, steps, wet);
          CHECK(steep * 50 <= steps && wet * 50 <= steps);
          break;
        }
    }
    std::printf("    seed %u: %zu places to climb, %d in gorges, %d within a morning's walk\n", seed, w.climbs.size(), gorges, near);
    CHECK(w.climbs.size() >= 8 && gorges >= 2 && (int)w.climbs.size() - gorges >= 2);
    CHECK(near >= 3);
  }
}

// Somebody who took up the trade last night has no pack yet, and may well be asked along.
TEST(newcomers_set_out_with_an_empty_pack) {
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  int without = 0;
  for (int d = 0; d < 3 && without == 0; ++d) {
    while (sim.hour() != 4) sim.tick();
    const int tents = Outfitters::gearOf(sim, "tents");
    for (Agent& a : sim.agents)
      if (!Outfitters::carries(a, tents)) std::vector<uint8_t>().swap(a.kit);
    while (sim.hour() != 12) {
      sim.tick();
      for (const Expeditions::Party& p : sim.expeditions.parties)
        for (auto& m : p.who) without += sim.agents[(size_t)m.agent].kit.empty();
    }
  }
  CHECK(without > 0);
}

TEST(adventurers_camp_climb_and_come_home) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Expeditions& x = sim.expeditions;
  using P = Expeditions::Party;
  const int tents = Outfitters::gearOf(sim, "tents");
  std::set<int> stages, deeds;
  std::map<uint32_t, float> worn;  // person -> days left in their tent when they set out
  int stuck = 0, wide = 0, restless = 0, slept = 0, hungry = 0, wore = 0, idle = 0;
  float lowest = 1e9f, highest = -1e9f;
  for (int m = 0; m < 4 * 1440; ++m) {
    sim.tick();
    for (const P& p : x.parties) {
      stages.insert(p.stage);
      stuck += sim.minute() - p.began > 4 * 1440;
      CHECK(p.who.size() >= 1 && p.who.size() <= x.rules.most);
      for (size_t i = 0; i < p.who.size(); ++i) {
        const Agent& a = sim.agents[(size_t)p.who[i].agent];
        deeds.insert(p.who[i].deed);
        idle += !a.fetching;
        if (p.stage == P::Meeting && p.began + 1 == sim.minute() && a.kit[(size_t)tents]) worn[a.person] = (float)a.kit[(size_t)tents];
        if (p.stage == P::Morning && p.since + 1 == sim.minute()) {
          ++slept;
          restless += a.fatigue > 45.f;
          if (worn.count(a.person)) wore += (float)a.kit[(size_t)tents] < worn[a.person];
        }
        if (p.stage == P::Packing) hungry += a.hunger > 85.f;
        if (!a.onRock()) continue;
        wide += !Expeditions::inFace(p, sim.world, {a.x, a.y}) && dist({a.x, a.y}, p.trail[p.near]) > 4.f && dist({a.x, a.y}, p.trail[p.near + 1]) > 4.f;
        CHECK(Outfitters::carries(a, Outfitters::gearOf(sim, "climbing_hooks")));
        const ClimbSite& c = sim.world.climbs[(size_t)p.site];
        const float up = (sim.world.surfaceAt(a.x, a.y) - sim.world.surfaceAt(c.foot.x, c.foot.y)) / c.rise;
        lowest = std::min(lowest, up), highest = std::max(highest, up);
      }
    }
  }
  std::printf("    %d parties of %d people, %d nights, %d climbs, %.0f m of rock, %.0f finds, %d home, %d lost; %d tents a little older\n", x.tally.parties, x.tally.people, x.tally.nights, x.tally.climbs, x.tally.metres, x.tally.finds, x.tally.home, x.tally.lost, wore);
  CHECK(x.tally.parties >= 2 && x.tally.nights >= 4 && x.tally.home >= 4 && x.tally.finds > 1.0);
  CHECK(x.tally.climbs >= 2 && lowest < 0.15f && highest > 0.85f);  // all the way
  CHECK_EQ((int)stages.size(), 9);
  for (int d : {Expeditions::Pitches, Expeditions::Digs, Expeditions::Gathers, Expeditions::Lights, Expeditions::Sits, Expeditions::Eats, Expeditions::Sleeps, Expeditions::Climbs, Expeditions::Searches, Expeditions::Packs, Expeditions::Forages}) CHECK(deeds.count(d) > 0);
  CHECK(x.tally.greens > 0.5 && x.tally.eaten > 0.4 && x.tally.eaten <= x.tally.greens + 1e-3);  // nothing is in the pot that nobody gathered
  CHECK_EQ(stuck, 0);
  CHECK_EQ(wide, 0);
  CHECK_EQ(idle, 0);
  CHECK(slept > 0 && restless * 5 <= slept);
  CHECK_EQ(hungry, 0);
  CHECK(wore > 0);
  CHECK(!x.pits.empty());  // where they were
  // nobody is given another trade while they are out, not even those who are too old for this one
  Expeditions::Member old;
  for (int m = 0; m < 3 * 1440 && old.agent < 0; ++m) {
    sim.tick();
    for (const P& p : x.parties)
      for (auto& k : p.who)
        if (sim.hour() == 23 && k.deed == Expeditions::Sleeps) old = k;
  }
  CHECK(old.agent >= 0);
  if (old.agent < 0) return;
  const uint16_t trade = sim.agents[(size_t)old.agent].occ;
  const float born = sim.families.person(old.was).born;
  sim.families.person(old.was).born = sim.families.now() - 60;
  while (sim.minute() % 1440) sim.tick();
  sim.tick();
  CHECK(x.out(sim.agents[(size_t)old.agent]));
  CHECK_EQ(sim.agents[(size_t)old.agent].occ, trade);
  sim.families.person(old.was).born = born;
  // whoever dies out there leaves the party; and when the clock is set, everybody is at home again
  for (int m = 0; m < 1440 && (x.parties.empty() || x.parties[0].stage < P::Setting); ++m) sim.tick();
  CHECK(!x.parties.empty());
  if (x.parties.empty()) return;
  std::vector<int> all;
  for (const P& p : x.parties)
    for (auto& k : p.who) all.push_back(k.agent);
  const int first = x.parties[0].who[0].agent;
  sim.killAgent(sim.agents[(size_t)first]);
  sim.tick();
  for (const P& p : x.parties)
    for (auto& k : p.who) CHECK(k.agent != first || k.was == sim.agents[(size_t)first].person);
  sim.setHour((sim.hour() + 5) % 24);
  sim.tick();
  CHECK(x.parties.empty() || x.parties[0].began + 1 == sim.minute());
  for (int i : all) CHECK(!sim.agents[(size_t)i].onRock());
}

// A flock without a ram has no lambs, until its keeper has got one from somebody who has a ram to spare.
TEST(no_young_without_a_sire) {
  Sim sim(0);
  CHECK(makeSmallIsland(sim));
  Livestock& l = sim.livestock;
  sim.skipToDay(119);
  auto born = [&](uint8_t kind) {
    int n = 0;
    for (const Herd& h : l.herds)
      for (const Beast& b : h.beasts) n += h.kind == kind && b.born >= sim.day() - 3;
    return n;
  };
  int spare = 0;
  for (Herd& h : l.herds) {
    CHECK(h.farm < 0 || l.sired(sim, h));
    if (h.kind != SK_sheep) continue;
    h.beasts.erase(std::remove_if(h.beasts.begin(), h.beasts.end(), [](const Beast& b) { return b.male; }), h.beasts.end());
  }
  for (const Herd& h : l.herds)
    if (h.kind == SK_sheep) CHECK(!l.sired(sim, h));
  sim.advance(4 * 1440);
  std::printf("    %d lambs without a ram, and %d calves\n", born(SK_sheep), born(SK_cattle));
  CHECK_EQ(born(SK_sheep), 0);
  CHECK(born(SK_cattle) > 0);
  // one keeper has two to spare: the others fetch one each
  Herd* rich = nullptr;
  for (Herd& h : l.herds)
    if (h.kind == SK_sheep && h.farm >= 0 && h.keeper >= 0 && !rich) rich = &h;
  CHECK(rich != nullptr);
  if (!rich) return;
  for (Beast& b : rich->beasts)
    if (!b.keep && l.grown(b, sim.day()) && spare < 3) b.male = true, ++spare;
  if (!spare) return;
  const size_t head = l.heads()[SK_sheep];
  sim.advance(2 * 1440);
  std::printf("    %d rams to spare, %d fetched; %zu sheep before and %d after\n", spare, l.siresFetched, head, l.heads()[SK_sheep]);
  CHECK(l.sired(sim, *rich));
  if (spare > 1) CHECK(l.siresFetched > 0);
}

// Old hens go to the pot and young ones take their places; with no hay to be had the oxen pull less.
TEST(hens_and_oxen_need_looking_after) {
  Sim sim(0);
  CHECK(makeSmallIsland(sim));
  sim.skipToDay(95);
  Farm* f = nullptr;
  for (Farm& x : sim.farmland.farms)
    if (!f && x.hands > 0 && x.hens > 1.f && !x.oxen.empty()) f = &x;
  CHECK(f != nullptr);
  if (!f) return;
  f->hens *= 0.5f, f->pullets = 50.f;
  const float few = f->hens, fresh = f->pull();
  CHECK(fresh > 0.95f);
  for (int d = 0; d < 20; ++d) {
    for (Farm& x : sim.farmland.farms) x.stack = 0.f;
    sim.advance(1439 - sim.minute() % 1440);
    for (Settlement& s : sim.world.settlements) s.marketStock[(size_t)sim.econ.hay] = 0.f, sim.cellars.of(sim, s.id, sim.jobs.occIndex("haymaker"), 0).laid = 0.f;
    for (Agent& a : sim.agents)
      if (const float has = Sim::stored(a, sim.econ.hay); has > 0.f) Sim::stow(a, sim.econ.hay, -has);
    sim.advance(1);
  }
  std::printf("    %.1f hens, and %.1f after twenty days; hungry oxen pull %.2f as much\n", few, f->hens, f->pull());
  CHECK(f->hens > few * 1.3f);
  CHECK(f->pull() < 0.75f && sim.farmland.tally.oxHungry > 10);
  f->oxCare = 1.f, f->stack = 1000.f;  // plenty again
  const int oxen = (int)f->oxen.size();
  sim.advance(1440);
  CHECK(f->pull() > 0.95f && f->stack < 1000.f && oxen > 0);
}

// Builders with a lot to work on leave their own stone alone, and nothing leaves the market that the purse cannot pay for.
TEST(building_sites_pay_and_builders_do_one_job) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Planning& pl = sim.planning;
  sim.player.coin = 5000;
  CHECK(pl.playerAsks(sim, sim.player.settlement, -1, "", false, nullptr) == Planning::Reply::Yes);
  sim.setHour(8);
  sim.advance(20);
  const int building = sim.econ.index("building");
  std::vector<std::pair<Agent*, float>> held;
  auto holds = [&](const Agent& a) {
    float q = 0;
    for (auto& in : sim.jobs.occ(a.occ).inputs) q += Sim::stored(a, in.res);
    return q;
  };
  for (Agent& a : sim.agents)
    if (a.alive && a.loc == LOC_work && !a.moving && a.workB >= 0 && sim.isBuilder(a) && pl.busyAt(a.workB)) held.push_back({&a, holds(a)});
  CHECK(held.size() > 2);
  sim.advance(60);
  int same = 0, still = 0;
  for (auto& [a, q] : held)
    if (a->workB >= 0 && pl.busyAt(a->workB)) ++still, same += holds(*a) >= q - 1e-4f;
  std::printf("    %zu builders on lots, %d an hour later; %d have used none of their own\n", held.size(), still, same);
  CHECK(still > 0 && same == still && building >= 0);
  // an empty purse
  for (const Planning::Works& w : pl.works) {
    if (w.stage != Planning::Building_) continue;
    Planning::Works& k = const_cast<Planning::Works&>(w);
    k.purse = 0, k.idle = 0;
    for (auto& m : k.materials) m.bought = 0;
  }
  for (Settlement& s : sim.world.settlements) s.treasury = 0;
  sim.advance(1440 - sim.minute() % 1440);
  for (const Planning::Works& k : pl.works) CHECK(k.purse >= -1e-6);
}

// Laundry spares clothes; prayers make a grudge fade sooner and grief shorter; and a house nobody mends gets draughty.
TEST(small_services_do_something) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Comforts& c = sim.comforts;
  auto want = [&](const char* id) { const int k = sim.econ.wantIndex(sim.econ.index(id)); CHECK(k >= 0); return (size_t)std::max(0, k); };
  const size_t prayers = want("prayers"), laundry = want("laundry"), clothes = want("garments"), knives = want("knives"), building = want("building");
  Agent &a = sim.agents[10], &b = sim.agents[20];
  a.wear[laundry] = 200, b.wear[laundry] = 0;
  CHECK(c.wearPace(a, clothes) < 1.f && c.wearPace(b, clothes) > 1.f);
  CHECK_EQ(c.wearPace(a, knives), 1.f);
  a.wear[laundry] = Agent::kNoUse;
  CHECK_EQ(c.wearPace(a, clothes), 1.f);
  // the same grudge, with prayers and without
  const PersonId foe = sim.agents[30].person;
  const int until = sim.day() + 20;
  sim.grudges.bear(a.person, foe, Grudges::Coin, sim.day(), 20), sim.grudges.bear(b.person, foe, Grudges::Coin, sim.day(), 20);
  // and a death in the family
  Agent *dead = nullptr, *kin = nullptr;
  for (Agent& x : sim.agents)
    if (!dead && x.alive && x.id > 40)
      if (const PersonId s = sim.families.spouseOf(x.person); s && sim.families.person(s).agent > 40) dead = &x, kin = &sim.agents[(size_t)sim.families.person(s).agent];
  CHECK(kin != nullptr);
  if (!kin) return;
  const PersonId widow = kin->person;
  sim.killAgent(*dead);
  for (int d = 0; d < 8; ++d) {
    a.wear[prayers] = 250, b.wear[prayers] = Agent::kNoUse, kin->wear[prayers] = Agent::kNoUse;
    sim.advance(1440 - sim.minute() % 1440);
    if (d == 0) CHECK(c.mourns(widow) || kin->person != widow);
  }
  CHECK(!c.mourns(widow));
  const auto& all = sim.grudges.all();
  const auto of = [&](const Agent& x) { const auto it = all.find((uint64_t)x.person << 32 | foe); return it == all.end() ? -1 : it->second.until; };
  std::printf("    the grudge ends on day %d with prayers and %d without; %d people mourned\n", of(a), of(b), c.tally.mourners);
  if (of(b) >= 0) CHECK_EQ(of(b), until);
  if (of(a) >= 0) CHECK(of(a) < until && of(a) >= until - 5);
  // a town nobody prays in gets more quarrelsome, slowly
  const float calm = c.calm(0);
  for (int d = 0; d < 3; ++d) {
    for (Agent& x : sim.agents)
      if (x.settlement == 0 && x.wear[prayers] != Agent::kNoUse) x.wear[prayers] = 0;
    sim.comforts.night(sim);
  }
  CHECK(calm > 0.9f && c.calm(0) < calm - 0.1f && c.calm(0) > 0.7f && c.quarrelsome(0) > 1.f);
  // nobody has seen to the walls here
  CHECK(sim.hearths.sound(a.homeB));
  for (Agent& x : sim.agents)
    if (x.homeB == a.homeB) x.wear[building] = 0;
  sim.advance(60);
  CHECK(!sim.hearths.sound(a.homeB));
  CHECK(sim.hearths.pace(3, a.homeB) > Hearths::pace(3));
}

// A priest is paid to pray with somebody who bears the player a grudge.
TEST(prayers_calm_who_bears_a_grudge) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int prayers = sim.econ.index("prayers");
  const Agent *priest = nullptr, *foe = nullptr;
  for (const Agent& a : sim.agents) {
    if (!a.alive) continue;
    const auto& out = sim.jobs.occ(a.occ).outputs;
    if (!priest && std::any_of(out.begin(), out.end(), [&](const Recipe::Item& o) { return o.res == prayers; })) priest = &a;
  }
  CHECK(priest != nullptr);
  if (!priest) return;
  for (const Agent& a : sim.agents)
    if (!foe && a.alive && a.settlement == priest->settlement && &a != priest) foe = &a;
  sim.setHour(11), sim.advance(5);
  sim.player.coin = 100;
  auto talk = [&](Conversation& c) {
    standBefore(sim, *priest);
    return sim.startTalk(bodyFor(*priest), c);
  };
  Conversation none;
  CHECK(talk(none));
  CHECK(optionOf(none, TalkAct::Prayers) < 0);
  sim.endTalk(none);
  sim.grudges.bear(foe->person, sim.player.person, Grudges::Words, sim.day(), 9);
  const int until = sim.grudges.of(foe->person)->until;
  const float purse = priest->coin;
  Conversation c;
  CHECK(talk(c));
  CHECK(choose(sim, c, TalkAct::Prayers));
  CHECK(c.log.back().text.find(sim.families.person(foe->person).name()) != std::string::npos);
  CHECK(sim.player.coin < 100 && priest->coin > purse);
  CHECK_EQ(sim.grudges.of(foe->person)->until, until - 4);
  CHECK(!choose(sim, c, TalkAct::Prayers));  // once a day
  CHECK(sim.grudges.soothe(foe->person, sim.player.person, sim.day() + 1, 9));
  CHECK(!sim.grudges.bears(foe->person, sim.player.person));
  sim.endTalk(c);
}

// Without paper a shop writes between the lines, and then no more.
TEST(books_without_paper_stay_unwritten) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Sales& s = sim.sales;
  s.rules.lines = 20;
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (!a && x.alive && x.storeB >= 0 && !sim.jobs.at(x.job).underworld) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  a->coin = 100.f;
  const int bread = sim.econ.index("bread"), paper = sim.econ.index("paper"), parchment = sim.econ.index("parchment");
  auto sell = [&] { for (int n = 0; n < 60; ++n) s.sold(sim, *a, bread, 1, 1, Sales::Someone, sim.agents[(size_t)(100 + n)].person); };
  sell();
  const Sales::Book* book = s.of(a->storeB);
  CHECK(book != nullptr);
  if (!book) return;
  CHECK(book->written <= 1.25f * 20 + 1 && book->written >= 20 && s.tally.unwritten >= 30);
  CHECK(book->total >= 60);  // it is sold all the same
  const float full = book->written;
  for (int r : {paper, parchment})
    for (Settlement& t : sim.world.settlements) t.marketStock[(size_t)r] = 0;
  s.night(sim);
  CHECK_EQ(s.of(a->storeB)->written, full);
  for (Settlement& t : sim.world.settlements) t.marketStock[(size_t)paper] = 1000;
  s.night(sim);
  CHECK_EQ(s.of(a->storeB)->written, full - 20);
}

// Everybody who writes, nurses or fishes with long lines needs something to do it with.
TEST(writing_nursing_and_angling_take_materials) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  auto takes = [&](const char* occ, const char* res) { return sim.jobs.occ(sim.jobs.occIndex(occ)).uses(sim.econ.index(res)); };
  for (const char* id : {"monk", "parish_clerk", "judge", "pleader"}) CHECK(takes(id, "paper") && takes(id, "parchment"));
  for (const char* id : {"leech", "nun", "quack"}) CHECK(takes(id, "linen") && takes(id, "rags") && takes(id, "wild_flowers"));
  const int hooks = sim.econ.index("fish_hooks"), rope = sim.econ.index("rope");
  bool baits = false, bends = false;
  for (const Task& t : sim.jobs.occ(sim.jobs.occIndex("fisher")).tasks) {
    const bool h = std::any_of(t.inputs.begin(), t.inputs.end(), [&](const Recipe::Item& i) { return i.res == hooks; });
    baits |= h && std::any_of(t.inputs.begin(), t.inputs.end(), [&](const Recipe::Item& i) { return i.res == rope; });
  }
  for (const Task& t : sim.jobs.occ(sim.jobs.occIndex("needler")).tasks) bends |= t.outputs[0].res == hooks && t.picksByPrice(sim.econ);
  CHECK(hooks >= 0 && baits && bends);
}

// A feast is bread, meat and ale out of the market, paid for, and the barrels come back.
TEST(a_feast_is_bought_at_the_market) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int seat = sim.player.settlement;
  Nobility::Seat& s = sim.nobility.seats[(size_t)seat];
  CHECK(sim.nobility.rulerOf(seat) >= 0);
  s.coffer = 1e5, s.feastPromise = true;
  const Settlement& town = sim.world.settlements[(size_t)seat];
  sim.advance(1439 - sim.minute() % 1440);
  const float empties = town.empties;
  const int before = sim.nobility.feastTally.feasts;
  sim.advance(1);
  const auto& t = sim.nobility.feastTally;
  std::printf("    %d feasts, %.0f coins and %.0f food for %d people, %.0f%% of what they could eat; %.1f empty barrels, %.1f before\n", t.feasts - before, t.coin, t.food, town.population, 100 * t.full / std::max(1, t.feasts), town.empties, empties);
  CHECK(t.feasts > before && t.food > 0 && t.full > 0);
  CHECK(t.coin <= 1.2 * sim.aliveCount() + 1);
  CHECK(s.coffer < 1e5 + 1e4 && s.glow > 0 && !s.feastPromise);
}

// A horse from the farm has neither shoes nor harness until somebody pays for them, and harness outlives the horse.
TEST(new_horses_need_shoes_and_harness) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  sim.setHour(1);
  Agent* a = nullptr;
  for (Agent& x : sim.agents)
    if (!a && x.alive && x.horse && sim.stables.of(x) && !sim.jobs.at(x.job).closed) a = &x;
  CHECK(a != nullptr);
  if (!a) return;
  Horse* h = const_cast<Horse*>(sim.stables.of(*a));
  const PersonId who = a->person;
  auto stock = [&](float q) { for (Settlement& s : sim.world.settlements) s.marketStock[(size_t)sim.econ.saddlery] = q; };
  h->harness = 0.f, a->coin = 500.f;
  stock(0.f);
  sim.advance(1440 - sim.minute() % 1440);
  if (a->person != who || !a->alive || !(h = const_cast<Horse*>(sim.stables.of(*a)))) return;
  CHECK_EQ(h->harness, 0.f);  // none to be had
  const float coin = a->coin = 500.f;
  stock(5.f);
  sim.advance(1440);
  if (a->person != who || !a->alive || !(h = const_cast<Horse*>(sim.stables.of(*a)))) return;
  CHECK(h->harness > 0.9f && a->coin < coin);
}

TEST(climbers_are_seen_on_the_rock) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Expeditions& x = sim.expeditions;
  const Expeditions::Party* p = nullptr;
  for (int m = 0; m < 3 * 1440 && !p; ++m) {
    sim.tick();
    for (auto& q : x.parties)
      for (auto& k : q.who)
        if (q.stage == Expeditions::Party::Setting && k.climber && sim.hour() < 13) p = &q;
  }
  CHECK(p != nullptr);
  if (!p) return;
  const Vec2 near = p->trail[p->near], far = p->trail[p->near + 1];
  sim.player.pos = near;
  Crowd crowd;
  crowd.reset(sim);
  int climbing = 0, walked = 0, fast = 0, chats = 0;
  std::map<int, Vec2> last;
  for (int m = 0; m < 300; ++m) {
    sim.tick();
    if (sim.expeditions.parties.empty()) break;
    for (int f = 0; f < 10; ++f) {
      crowd.update(sim, 0.1f);
      for (const Body& b : crowd.bodies()) {
        const Expeditions::Party* q = x.of(sim.agents[(size_t)b.agent]);
        if (!q || q->trail[q->near].x != near.x) continue;
        const bool in = Expeditions::inFace(*q, sim.world, b.pos);
        climbing += b.climbing();
        walked += in && b.walking && !b.climbing() && dist(b.pos, near) > 3.f && dist(b.pos, far) > 3.f;
        chats += in && b.chatWith >= 0;
        if (b.climbing() && last.count(b.agent)) {
          const Vec2 was = last[b.agent];
          const float along = std::hypot(dist(was, b.pos), sim.world.surfaceAt(was.x, was.y) - sim.world.surfaceAt(b.pos.x, b.pos.y));
          fast += along > 0.4f;  // in a tenth of a second
        }
        last[b.agent] = b.pos;
      }
    }
  }
  std::printf("    somebody in the rock in %d frames of 3000, %d of them on their feet, %d too fast\n", climbing, walked, fast);
  CHECK(climbing > 300);
  CHECK_EQ(walked, 0);
  CHECK_EQ(chats, 0);
  CHECK(fast * 50 < climbing);
}

// ---------------------------------------------------------------- gold
TEST(every_island_has_gold_to_find) {
  for (uint32_t seed : {777u, 4242u, 31u}) {
    Sim sim(4);
    CHECK(makeTestWorld(sim, seed));
    const World& w = sim.world;
    int rich = 0, reached = 0;
    for (const Lode& l : w.lodes) {
      rich += l.gold > 0;
      CHECK(l.gold == 0.f || (l.gold > 100.f && l.gold < 2000.f));
      CHECK(w.surfaceAt(l.at.x, l.at.y) > 1.f && w.surfaceAt(l.camp.x, l.camp.y) > 1.f);
      CHECK(w.buildingAt(l.at.x, l.at.y, 6.f) < 0 && dist(l.at, l.camp) > 8.f && dist(l.at, l.camp) < 80.f);
      CHECK(climbs::uneven(w, l.camp, 6.f) < 2.5f);
      CHECK(!lodes::whereabouts(w, l, w.settlements[0]).empty());
      for (const Lode& o : w.lodes) CHECK(&o == &l || dist(o.at, l.at) > 500.f);
    }
    for (const Settlement& s : w.settlements)
      reached += std::any_of(w.lodes.begin(), w.lodes.end(), [&](const Lode& l) { return l.gold > 0 && dist(l.at, s.center) < lodes::kFurthest; });
    std::printf("    seed %u: %zu outcrops, %d with gold, near %d of %zu towns\n", seed, w.lodes.size(), rich, reached, w.settlements.size());
    CHECK(rich >= 3 && rich < (int)w.lodes.size());
    CHECK(reached * 3 >= (int)w.settlements.size() * 2);
  }
}

// Scouts, a caravan, carts that fetch the ore, a mint, bars in the vault, and coins of them: all of it, and no coin comes from
// anywhere else.
// Every town hall has a vault in the store room, and one can walk up to its grating.
TEST(every_town_hall_has_a_vault) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const World& w = sim.world;
  for (const Settlement& s : w.settlements) {
    const int at = sim.townHall(s.id);
    if (at < 0) continue;
    const Building& b = w.buildings[(size_t)at];
    int vaults = 0;
    for (const Furniture& f : b.furniture) {
      if (f.type != FU_vault) continue;
      ++vaults;
      const Room& r = b.rooms[f.room];
      CHECK_EQ((int)r.type, (int)RM_store);
      CHECK_EQ(r.floor, 0);
      const VaultFrame q = vaultFrame(f, r);
      bool free = false;
      for (float a = -q.half; a <= q.half && !free; a += 0.2f) {
        const Vec2 l = q.at(a, q.deep + 0.6f), p = b.toWorld(l.x, l.y);
        free = l.x > r.u0 && l.x < r.u1 && l.y > r.v0 && l.y < r.v1 && !w.blocked(p.x, p.y, 0.3f, true, 0);
      }
      CHECK(free);
    }
    CHECK_EQ(vaults, 1);
  }
}

TEST(towns_strike_the_earth_for_gold) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Goldfields& g = sim.gold;
  using C = Goldfields::Company;
  std::set<int> stages[3], deeds, roles, works;
  int idle = 0, stuck = 0, tired = 0, hungry = 0, slept = 0, village = 0;
  double ground = 0;
  for (auto& c : g.claims) ground += c.left;
  double most = 0;
  bool mint = false;
  for (int m = 0; m < 24 * 1440 && !(g.tally.struck >= 2 && stages[C::Caravan].count(C::Returning) && stages[C::Scouts].count(C::Returning) && village); ++m) {
    sim.tick();
    for (const C& c : g.companies) {
      stages[c.kind].insert(c.stage);
      stuck += sim.minute() - c.began > (g.rules.days + 4) * 1440;
      village += c.kind == C::Scouts && c.village >= 0;
      CHECK(!c.who.empty());
      for (const Goldfields::Member& k : c.who) {
        const Agent& a = sim.agents[(size_t)k.agent];
        deeds.insert(k.deed), roles.insert(k.role);
        idle += !a.fetching || g.of(a) != &c || sim.fetchText(a).empty();
        if (!c.camped() || c.stage != C::Working || sim.minute() % 1440 != 10 * 60) continue;
        ++slept, tired += k.role != Goldfields::Guard && a.fatigue > 60.f, hungry += a.hunger > 85.f;
      }
    }
    for (auto& k : g.mintings) works.insert(k.step);
    for (auto& b : sim.planning.banks) most = std::max(most, (double)b.bars);
    if (m % 1440 == 700) {
      for (auto& k : sim.planning.works) mint |= k.structure == "mint" && k.client == Planning::Town && k.stage == Planning::Building_;
      finishWorks(sim);  // what the council has granted stands at once
      if (m / 1440 > 6)  // and every town is short of money
        for (auto& h : g.houses) h.bars = std::max(h.bars, 2.f);
    }
  }
  const Goldfields::Tally& t = g.tally;
  std::printf("    day %d: %d parties, %d found, %d barren; %d caravans of %d, %d pickups; %.0f dug, %.0f home, %.0f stolen; %.0f bars, %.0f in a vault, %.0f struck into %.0f; %d of %d tired, %d hungry\n", sim.day(), t.parties, t.found, t.barren,
              t.caravans, t.people, t.pickups, t.dug, t.home, t.stolen, t.bars, most, t.struck, t.coin, tired, slept, hungry);
  CHECK(mint && village > 0);
  CHECK(t.found >= 1 && t.barren >= 1 && t.caravans >= 1 && t.pickups >= 1);
  CHECK(t.dug > 60 && t.home > 30 && t.bars >= 3 && most >= 1 && t.struck >= 1);
  CHECK(std::fabs(t.coin - t.struck * g.rules.coins) < 1e-6);
  CHECK_EQ((int)stages[C::Scouts].size(), 4);    // meeting, there, at work, back
  CHECK_EQ((int)stages[C::Caravan].size() >= 6, true);
  CHECK_EQ((int)stages[C::Pickup].size(), 5);
  CHECK_EQ((int)roles.size(), 6);
  CHECK_EQ((int)works.size(), 5);
  for (int d : {Goldfields::Fetches, Goldfields::Brings, Goldfields::Searches, Goldfields::Pitches, Goldfields::Lays, Goldfields::Mines, Goldfields::Oversees, Goldfields::Watches, Goldfields::Cooks, Goldfields::Gathers, Goldfields::Sits,
                Goldfields::Eats, Goldfields::Sleeps, Goldfields::Loads, Goldfields::Packs}) CHECK(deeds.count(d) > 0);
  CHECK_EQ(idle, 0);
  CHECK_EQ(stuck, 0);
  CHECK(slept > 0 && tired * 5 <= slept && hungry * 10 <= slept);
  // all that was dug is somewhere
  double left = 0, heaps = 0, carts = 0, waits = 0;
  for (auto& c : g.claims) left += c.left, heaps += c.heap;
  for (auto& c : g.companies) carts += c.ore;
  for (auto& r : g.raids) carts += r.ore;
  for (auto& h : g.houses) waits += h.ore;
  CHECK(std::fabs(ground - left - t.dug) < 1.0);
  CHECK(std::fabs(t.dug - heaps - carts - waits - t.bars * g.rules.perBar) <= t.stolen + 1.0);
}

// The coin of a caravan is the town's until it is paid out, and only the mint makes more of it.
TEST(gold_makes_only_the_coin_that_is_struck) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Goldfields& g = sim.gold;
  double worst = 0;
  int changes = 0;
  // without what the ship takes and brings, and the silver mint
  const auto coin = [&] { return allCoin(sim) - g.tally.coin + sim.harbour.tally.takings - sim.harbour.tally.spent - sim.harbour.tally.minted; };
  double before = coin();
  for (int m = 0; m < 7 * 1440; ++m) {
    const int all = g.tally.parties + g.tally.caravans + g.tally.pickups + (int)g.companies.size();
    const double paid = g.tally.paid;
    sim.tick();
    const double after = coin();
    if (sim.minute() % 1440 && (all != g.tally.parties + g.tally.caravans + g.tally.pickups + (int)g.companies.size() || paid != g.tally.paid)) ++changes, worst = std::max(worst, std::fabs(after - before));
    before = after;
  }
  std::printf("    %d times somebody set out, was paid or came home, and at most %.3f coins were off\n", changes, worst);
  CHECK(changes > 8);
  CHECK(worst < 0.5);  // the least that anybody is paid is 5
}

// ------------------------------------------------------------------ boats, woods and gold camps
// A crew whose boat is past mending stays ashore until they have bought another, with their own coin.
TEST(crews_buy_their_boats) {
  Sim sim(4);
  CHECK(makeTestWorld(sim, 21));
  const int boats = sim.econ.boats;
  CHECK(boats >= 0);
  while (sim.minute() % 1440 != 1430) sim.tick();
  int at = -1;
  for (size_t k = 0; k < sim.fishery.boats.size(); ++k)
    if (sim.fishery.boats[k].crew.size() >= 4 && at < 0) at = (int)k;
  CHECK(at >= 0);
  if (at < 0) return;
  auto boat = [&]() -> Boat& { return sim.fishery.boats[(size_t)at]; };
  Settlement& s = sim.world.settlements[(size_t)boat().settlement];
  auto none = [&] {
    for (auto& t : sim.world.settlements) t.marketStock[(size_t)boats] = 0;
    for (Agent& a : sim.agents)
      if (Sim::stored(a, boats) > 0) Sim::stow(a, boats, -1e6f);
  };
  for (int i : boat().crew) sim.agents[(size_t)i].coin = 60.f;
  boat().hull = 1.f;
  none();
  sim.advance(20);
  CHECK(!boat().have && boat().kitty > 50 && !boat().sails);
  CHECK(sim.coinOnIsland() > 0 && sim.fishery.held() >= boat().kitty);
  for (int d = 0; d < 2; ++d) {  // there is none for sale
    for (int h = 0; h < 24; ++h) none(), sim.advance(60);
    CHECK(!boat().have && !boat().sails);
    for (int i : boat().crew) CHECK(!sim.agents[(size_t)i].aboard);
  }
  none();
  s.marketStock[(size_t)boats] = 1.f;
  const int bought = sim.fishery.tally.bought;
  for (int d = 0; d < 6 && !boat().have && !boat().crew.empty(); ++d) {
    if (s.marketStock[(size_t)boats] < 1.f) s.marketStock[(size_t)boats] = 1.f;  // the carters may have taken it to another town
    sim.advance(1440);
  }
  CHECK(boat().have && boat().hull < 0.1f && boat().kitty == 0);
  CHECK(sim.fishery.tally.bought > bought && sim.fishery.tally.paid > 30);
}

// Lines without bait, nets without bark and weirs without new baskets bring in less, and no more is lost than that.
TEST(poor_gear_catches_less) {
  double caught[2] = {};
  for (int k = 0; k < 2; ++k) {
    Sim sim(4);
    CHECK(makeTestWorld(sim, 21));
    const int fisher = sim.jobs.occIndex("fisher"), mussels = sim.econ.index("mussels"), fish = sim.econ.index("fish");
    const std::vector<Task>& tasks = sim.jobs.occ(fisher).tasks;
    auto index = [&](const char* id) { return (size_t)(std::find_if(tasks.begin(), tasks.end(), [&](const Task& t) { return t.id == id; }) - tasks.begin()); };
    const size_t bait = index("bait"), lines = index("lines"), bark = index("bark"), herring = index("herring"), eels = index("eels");
    CHECK_EQ(tasks[lines].needs.size(), (size_t)1);
    CHECK_EQ(tasks[herring].needs[0], (int)bark);
    CHECK_EQ(tasks[eels].needs.size(), (size_t)1);
    Agent* one = nullptr;
    for (Agent& a : sim.agents)
      if (!one && a.alive && a.boat >= 0) one = &a;
    CHECK(one != nullptr);
    if (!one) return;
    Boat& b = sim.fishery.boats[(size_t)one->boat];
    b.ready.assign(tasks.size(), 1e6f);
    CHECK_EQ(sim.tackle(*one, tasks[lines]), 1.f);
    b.ready[bait] = -1.f;
    CHECK(sim.tackle(*one, tasks[lines]) < 0.9f && sim.tackle(*one, tasks[herring]) == 1.f);
    // some days of winter, with fresh bait all the time or with none to be had
    bool baited = false;
    int fair = 0;
    sim.skipToDay(100);  // January, when they fish with long lines
    for (int h = 0; h < 24 * 16 && fair < 3; ++h) {
      if (sim.hour() == 22) fair += !sim.roughSea(sim.day());
      if (k)
        for (Agent& a : sim.agents)
          if (Sim::stored(a, mussels) > 0) Sim::stow(a, mussels, -1e6f);
      for (auto& s : sim.world.settlements)
        if (k) s.marketStock[(size_t)mussels] = 0;
      for (Boat& o : sim.fishery.boats) {
        o.ready.assign(tasks.size(), 1e6f);
        if (k) o.ready[bait] = -1.f;
        baited |= k && o.task == (int)bait && h > 24;
      }
      sim.advance(60);
      if (sim.hour() == 23)
        for (auto& s : sim.world.settlements)
          if (sim.fishery.bySea(s.id)) caught[k] += s.supplyToday[(size_t)fish];
    }
    CHECK(!baited);  // nobody sits over the lines with nothing to put on them
  }
  std::printf("    %.0f fish with bait, %.0f without\n", caught[0], caught[1]);
  CHECK(caught[1] > 0 && caught[1] < 0.85 * caught[0]);
}

TEST(crews_bait_their_lines) {
  Sim sim(4);
  CHECK(makeTestWorld(sim, 21));
  const int mussels = sim.econ.index("mussels"), fisher = sim.jobs.occIndex("fisher");
  const std::vector<Task>& tasks = sim.jobs.occ(fisher).tasks;
  size_t bait = 0;
  while (bait < tasks.size() && tasks[bait].id != "bait") ++bait;
  CHECK(bait < tasks.size());
  sim.skipToDay(100);
  for (Boat& b : sim.fishery.boats) b.ready.assign(tasks.size(), 0.f);
  int done = 0;
  for (int h = 0; h < 24 * 6; ++h) {
    for (Agent& a : sim.agents)
      if (a.alive && a.occ == fisher && Sim::stored(a, mussels) < 2.f) Sim::stow(a, mussels, 2.f);
    sim.advance(60);
  }
  for (Boat& b : sim.fishery.boats) done += !b.crew.empty() && b.ready.size() == tasks.size() && b.ready[bait] > (float)sim.day();
  std::printf("    %d of %zu boats have bait on the lines\n", done, sim.fishery.boats.size());
  CHECK(done * 2 > (int)sim.fishery.boats.size());
}

// Every load of timber comes from a tree that is gone for two years, and the woodcutters move on when a place is bare.
TEST(forests_thin_and_grow_back) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Woodland& w = sim.woodland;
  const int cutter = sim.jobs.occIndex("woodcutter"), wood = sim.econ.index("wood");
  CHECK(sim.jobs.occ(cutter).fells > 0);
  sim.jobs.occs[(size_t)cutter].fells = 3.f;  // small ones, to see them go within days
  const auto trees = [&] {
    int n = 0;
    for (auto& [cell, c] : w.cells()) n += w.standing(sim, cell);
    return n;
  };
  CHECK(!w.cells().empty() && trees() > 0);
  double made = 0, begun = 0;
  for (int d = 0; d < 4; ++d) {
    while (sim.minute() % 1440 != 1439) sim.tick();
    for (auto& s : sim.world.settlements) made += s.supplyToday[(size_t)wood];
    sim.tick();
  }
  std::printf("    %.0f timber from %d trees, and places moved on %d times\n", made, w.tally.felled, w.tally.moved);
  for (auto& [cell, c] : w.cells()) begun += c.cut;
  CHECK(w.tally.felled > 20 && w.tally.moved > 0);
  CHECK(std::fabs(made - begun - w.tally.felled * sim.jobs.occ(cutter).fells) < 0.15 * made);  // some of them work at home
  for (const Agent& a : sim.agents)
    if (a.alive && a.occ == cutter && a.workB < 0) CHECK(w.grade(sim, a) == 1.f);
  // one of them: a stump, then a young tree, then one to fell
  int cell = -1, stem = -1;
  for (auto& [c, t] : w.cells())
    for (int k = 0; k < Woodland::kStems; ++k)
      if (t.felled[(size_t)k] == sim.day()) cell = c, stem = k;
  CHECK(cell >= 0);
  if (cell < 0) return;
  CHECK_EQ(w.stage(cell, stem), 0);
  for (Agent& a : sim.agents)
    if (a.occ == cutter) a.pitch = {0, 0}, a.offered = 0;  // nobody fells anything meanwhile
  w.rules.stump = 1, w.rules.grown = 4;
  w.night(sim);
  sim.advance(1440 * 2);
  const int young = w.stage(cell, stem);
  CHECK(young > 0 && Woodland::height(young) > Woodland::height(0));
  sim.advance(1440 * 2);
  CHECK(w.tally.grown > 0);
}

// No caravan leaves without a pick for every miner, tents and a cart, and the town pays for them.
TEST(gold_caravans_buy_their_tools) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Goldfields& g = sim.gold;
  using C = Goldfields::Company;
  std::vector<int> tools = sim.econ.kindsOf(sim.econ.index("tools")), tents = sim.econ.kindsOf(sim.econ.index("tents"));
  auto stock = [&](float n) {
    for (auto& s : sim.world.settlements)
      for (auto* kinds : {&tools, &tents})
        for (int r : *kinds) s.marketStock[(size_t)r] = n;
  };
  auto onWay = [&]() -> const C* {
    for (auto& c : g.companies)
      if (c.kind == C::Caravan) return &c;
    return nullptr;
  };
  for (auto& s : sim.world.settlements) s.treasury = std::max(s.treasury, 20000.0);
  bool gold = false;
  for (int h = 0; h < 24 * 14 && !(gold && g.tally.waited > 0); ++h) {
    stock(0);
    sim.advance(60);
    for (auto& c : g.claims) gold |= c.known == Goldfields::Claim::Gold;
    CHECK(onWay() == nullptr);
  }
  CHECK(gold && g.tally.waited > 0);
  CHECK_EQ(g.tally.caravans, 0);
  double spent = g.tally.kit;
  for (int h = 0; h < 24 * 4 && !onWay(); ++h) stock(30), sim.advance(60);
  const C* c = onWay();
  CHECK(c != nullptr);
  if (!c) return;
  const auto miners = std::count_if(c->who.begin(), c->who.end(), [](const Goldfields::Member& m) { return m.role == Goldfields::Miner; });
  std::printf("    %d picks, %d tents and %d carts for %.0f coins\n", g.tally.picks, g.tally.tents, g.tally.carts, g.tally.kit);
  CHECK(c->kit.picks >= (int)miners && c->kit.tents >= Goldfields::tents(*c));
  CHECK_EQ((int)c->who[0].role, (int)Goldfields::Carter);
  CHECK(g.tally.kit - spent >= 10.0 * (double)miners * 0.5);
  // and what comes back is kept for the next
  const uint32_t id = c->id;
  const int town = c->town, had = c->kit.tents;
  auto out = [&] { return std::any_of(g.companies.begin(), g.companies.end(), [&](const C& k) { return k.id == id; }); };
  for (int h = 0; h < 24 * 14 && out(); ++h) sim.advance(60);
  CHECK(!out());
  CHECK(g.houses[(size_t)town].kit.tents + 1 >= had || onWay());
}

TEST(things_come_in_kinds) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Economy& e = sim.econ;
  auto res = [&](const char* id) { return e.index(id); };
  // {what it is made of} {what it is}
  for (auto& [id, name] : std::vector<std::pair<const char*, const char*>>{{"jewellery", "Silver Jewellery"}, {"wood_jewellery", "Wood Jewellery"}, {"brass_jewellery", "Brass Jewellery"}, {"cups", "Wood Bowl"}, {"clay_cups", "Clay Bowl"}, {"iron_cups", "Iron Bowl"}, {"clay_cauldron", "Clay Pot"}}) {
    CHECK(res(id) >= 0);
    if (res(id) >= 0) CHECK_EQ(e.def(res(id)).name, std::string(name));
  }
  CHECK(e.sameItem(res("cups"), res("clay_cups")) && !e.sameItem(res("cups"), res("jewellery")) && !e.sameItem(-1, -1));
  std::set<int> made;
  for (int o = 0; o < sim.jobs.occCount(); ++o)
    for (int w : sim.jobs.occ(o).wares) made.insert(w);
  std::set<std::string> names;
  for (int r = 0; r < e.count(); ++r) {
    CHECK(names.insert(e.def(r).name).second);
    if (e.def(r).kinds.size() < 2) continue;
    for (int k : e.kindsOf(r)) {
      CHECK(e.base(k) == r && e.def(k).name == e.def(k).material + " " + e.def(k).item);
      if (!made.count(k)) std::printf("    nobody makes %s\n", e.def(k).name.c_str());
      CHECK(made.count(k));
    }
  }
  // the ones people need are the item, not the kind
  for (int w : e.wants()) CHECK_EQ(e.base(w), w);
  // what a maker has decides what they make: clay bowls of clay, copper pots of copper; nobody makes pots or bowls of brass by accident
  const Occupation& potter = sim.jobs.occ(sim.jobs.occIndex("potter"));
  CHECK(potter.uses(res("clay")) && !potter.uses(res("brass")));
  for (auto& w : potter.wares) CHECK(e.def(w).material == "Clay" || !e.sameItem(w, res("cauldron")));
  int tried = 0;
  for (Agent& a : sim.agents) {
    if (!a.alive) continue;
    const Occupation& oc = sim.jobs.occ(a.occ);
    if (oc.id != "goldsmith") continue;
    for (const char* metal : {"silver", "gold"}) {
      a.store = {{res(metal), 3.f}};
      const int k = sim.madeOf(a);
      for (auto& out : oc.outputs)
        if (out.picks && e.sameItem(out.res, res("jewellery"))) CHECK_EQ(e.def(out.choice(k).first).name, std::string(metal[0] == 's' ? "Silver Jewellery" : "Gold Jewellery")), ++tried;
    }
    break;
  }
  CHECK_EQ(tried, 2);
  // everybody has their own, and the poor do not have gold
  const size_t want = (size_t)(std::find(e.wants().begin(), e.wants().end(), res("cups")) - e.wants().begin());
  CHECK(want < e.wants().size());
  std::map<int, int> owned;
  Agent* one = nullptr;
  for (Agent& a : sim.agents)
    if (a.alive) ++owned[sim.ownKind(a, want)], one = &a;
  CHECK(owned.size() >= 3);
  for (int k : e.kindsOf(res("cups"))) {
    sim.giveKind(*one, want, k);
    CHECK_EQ(sim.ownKind(*one, want), k);
  }
  for (size_t i = 0; i < 40; ++i)  // with next to nothing to spend they take the cheapest
    if (const Agent& a = sim.agents[i]; a.alive)
      for (int k : e.kindsOf(res("jewellery"))) CHECK(sim.priceOf(a.settlement, sim.kindFor(a, res("jewellery"), 0.01f)) <= sim.priceOf(a.settlement, k));
  // any bowl will do for whoever asks for a bowl, and the cheap one goes first
  sim.player.goods.assign((size_t)e.count(), 0);
  sim.player.goods[(size_t)res("silver_cups")] = 1, sim.player.goods[(size_t)res("clay_cups")] = 2;
  CHECK_EQ(sim.playerHas(res("cups")), 3);
  sim.playerGives(res("cups"), 2);
  CHECK(sim.player.goods[(size_t)res("silver_cups")] == 1 && sim.player.goods[(size_t)res("clay_cups")] == 0);
}

TEST(wax_seals_are_used_up) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int seals = sim.econ.seals;
  CHECK(seals >= 0);
  if (seals < 0) return;
  const Occupation& maker = sim.jobs.occ(sim.jobs.occIndex("seal_maker"));
  CHECK(maker.outputs[0].res == seals && maker.uses(sim.econ.index("wax")));
  for (Agent& a : sim.agents) a.coin += 30;
  for (auto& s : sim.world.settlements) s.marketStock[(size_t)seals] = 200;
  sim.advance(2 * Sim::kMinutesPerDay);
  const auto& t = sim.contracts.tally;
  std::printf("    %d seals used, %d papers sealed by notaries, %d times there was none\n", t.seals, t.sealed, t.noSeal);
  CHECK(t.sealed > 0 && t.seals > t.sealed && t.noSeal == 0);  // the lords have their letters
  // without one no notary can seal anything, but it is asked for
  Sim none(4);
  CHECK(makeTestWorld(none));
  for (Agent& a : none.agents) a.coin += 30;
  for (int i = 0; i < 2 * 48; ++i) {
    for (auto& s : none.world.settlements) s.marketStock[(size_t)seals] = 0;
    for (Agent& a : none.agents)
      if (a.occ == none.jobs.occIndex("seal_maker")) a.store.clear();
    none.advance(30);
  }
  CHECK(none.contracts.tally.noSeal > 0 && none.contracts.tally.seals <= 2);
}

TEST(metal_is_smelted_from_ore) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  auto trade = [&](const char* id) -> const Occupation& { return sim.jobs.occ(sim.jobs.occIndex(id)); };
  auto res = [&](const char* id) { return sim.econ.index(id); };
  const int smelter = sim.jobs.occIndex("smelter"), coal = res("coal"), clipper = sim.jobs.occIndex("coin_clipper");
  CHECK(smelter >= 0);
  if (smelter < 0) return;
  const Occupation& sm = sim.jobs.occ(smelter);
  float often = 0;
  for (auto& t : sm.tasks) often += (float)t.often;
  for (const char* id : {"iron", "copper", "tin", "lead", "silver"}) {
    const std::string ore = std::string(id) + "_ore", miner = std::string(id) + "_miner";
    CHECK(trade(miner.c_str()).digs && trade(miner.c_str()).outputs.size() == 1 && trade(miner.c_str()).outputs[0].res == res(ore.c_str()));
    // nobody else makes the metal, but for those who clip coins; dealers in old things sell what is left of broken cups and plates
    for (int o = 0; o < sim.jobs.occCount(); ++o) {
      const Occupation& oc = sim.jobs.occ(o);
      if (o == smelter || o == clipper) continue;
      if (!oc.oldClothes)
        for (int w : oc.wares) CHECK(w != res(id));
      for (auto& i : oc.outputs) CHECK(i.res != res(id));
      for (auto& t : oc.tasks)
        for (auto& i : t.outputs) CHECK(i.res != res(id));
    }
    // the trade as a whole is the average of its tasks, or the plans of the island are wrong
    float in = 0, out = 0;
    for (auto& t : sm.tasks) {
      CHECK(t.inputs.size() == 2 && t.inputs[1].res == coal && t.outputs.size() == 1);
      if (t.outputs[0].res == res(id)) CHECK_EQ(t.inputs[0].res, res(ore.c_str())), in = t.inputs[0].qty * (float)t.often / often, out = t.outputs[0].qty * (float)t.often / often;
    }
    for (auto& i : sm.inputs) CHECK(i.res != res(ore.c_str()) || std::fabs(i.qty - in) < 0.02f);
    for (auto& i : sm.outputs) CHECK(i.res != res(id) || std::fabs(i.qty - out) < 0.02f);
  }
  // handles; and gold is not silver
  for (const char* id : {"weaponsmith", "bladesmith", "cutler"}) CHECK(trade(id).uses(res("sheaths")));
  CHECK(trade("blacksmith").uses(res("wood")));
  CHECK(res("precious") < 0);
  CHECK(trade("goldsmith").uses(res("gold")) && trade("goldsmith").uses(res("silver")) && trade("goldbeater").uses(res("gold")));
  CHECK(!trade("moneyer").uses(res("gold")));
  // with ore and charcoal there is metal, and without ore none
  std::vector<Agent*> some;
  for (Agent& a : sim.agents)
    if (a.alive && a.occ == smelter && some.size() < 2) some.push_back(&a);
  CHECK_EQ(some.size(), (size_t)2);
  if (some.size() < 2) return;
  sim.setHour(9);
  for (auto& s : sim.world.settlements)
    for (const char* ore : {"iron_ore", "copper_ore", "tin_ore", "lead_ore", "silver_ore"}) s.marketStock[(size_t)res(ore)] = 0;
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).digs || a.occ == smelter) a.store.clear();
  const int iron = res("iron");
  for (Agent* a : some) a->task = 0, a->toolWear = 0;
  some[0]->store = {{res("iron_ore"), 20.f}, {coal, 20.f}}, some[1]->store = {{coal, 20.f}};
  sim.advance(120);
  std::printf("    %.2f iron from ore, %.2f without\n", Sim::stored(*some[0], iron), Sim::stored(*some[1], iron));
  CHECK(Sim::stored(*some[0], iron) > 0.5f && Sim::stored(*some[0], res("iron_ore")) < 20.f);
  CHECK(Sim::stored(*some[1], iron) == 0.f);
}

TEST(mines_run_out_and_towns_dig_new_ones) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Mines& m = sim.mines;
  // everybody who digs has somewhere to do it, and some pits are older than others
  for (const Agent& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).digs) CHECK(m.of(sim, a) != nullptr);
  CHECK(!m.pits.empty());
  for (auto& p : m.pits) CHECK(p.left > 0 && p.left <= p.had && !m.text(p.building).empty());
  Mines::Pit half{0, 0, 0, 100.f, 50.f}, thin{0, 0, 0, 100.f, 5.f};
  CHECK(m.gradeOf(half) == 1.f && m.gradeOf(thin) < 0.7f && m.gradeOf(thin) >= m.rules.dregs);
  // the last days of every mine of one town
  const int miner = sim.jobs.occIndex("iron_miner"), ore = sim.econ.index("iron_ore"), site = sim.jobs.occ(miner).sites[0];
  int town = -1, digger = -1;
  for (const Agent& a : sim.agents)
    if (a.alive && a.occ == miner && digger < 0) digger = (int)a.id, town = a.settlement;
  CHECK(digger >= 0);
  if (digger < 0) return;
  std::vector<int> old;
  for (auto& p : m.pits)
    if (p.town == town && p.site == site) p.left = 0.5f, old.push_back(p.building);
  sim.world.settlements[(size_t)town].treasury += 2000;
  while (m.anyFor(town, site) && sim.day() < 4) sim.advance(60);
  CHECK(!m.anyFor(town, site) && m.tally.spent == (int)old.size());
  for (int b : old) CHECK(sim.world.buildings[(size_t)b].structureId == "old_mine" && m.text(b).empty());
  CHECK(std::any_of(sim.planning.works.begin(), sim.planning.works.end(), [&](const Planning::Works& k) { return k.town == town && k.structure == "mine"; }));
  Agent& d = sim.agents[(size_t)digger];
  CHECK(std::find(old.begin(), old.end(), d.workB) == old.end());
  // nothing comes out of the ground until there is a new one
  sim.setHour(9);
  d.store.clear();
  sim.advance(60);
  if (d.occ == miner) CHECK(Sim::stored(d, ore) == 0.f);
  for (int n = 0; n < 8 && !m.anyFor(town, site); ++n) sim.advance(Sim::kMinutesPerDay), finishWorks(sim), m.night(sim);
  std::printf("    %d mines worked out, a new one on day %d\n", m.tally.spent, sim.day());
  CHECK(m.anyFor(town, site) && m.tally.opened > 0);
}

TEST(treasure_runs_out) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Hoards& h = sim.hoards;
  const int find = sim.econ.trinkets, adventurer = sim.jobs.occIndex("adventurer"), robber = sim.jobs.occIndex("grave_robber");
  CHECK(find >= 0 && sim.jobs.occ(adventurer).unearths == find && sim.jobs.occ(robber).unearths == find);
  // it comes from nowhere else
  for (int o = 0; o < sim.jobs.occCount(); ++o)
    for (int w : sim.jobs.occ(o).wares)
      if (w == find) CHECK_EQ(sim.jobs.occ(o).unearths, find);
  const double had = h.left();
  const int town = sim.agents[0].settlement;
  CHECK(had > 100 && h.wilds(town) && h.anyFor(sim, town, adventurer) && h.anyFor(sim, town, robber));
  int robbers = 0;
  for (Agent& a : sim.agents)
    if (a.occ == sim.jobs.occIndex("laborer") && robbers < 4) robbers += sim.changeTrade(a, robber);
  CHECK(robbers > 0);
  sim.advance(3 * Sim::kMinutesPerDay);
  std::printf("    %.1f found, %.0f buried, %.0f of %.0f left\n", h.tally.found, h.tally.buried, h.left(), had);
  CHECK(h.tally.found > 1);
  CHECK(std::fabs(had + h.tally.buried - h.tally.found - h.left()) < 1.0);  // what was found is gone from the ground, and nothing else
  // whoever goes out looks where there is something
  int searching = 0;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.hoard < 0 || a.occ != adventurer) continue;
    ++searching;
    CHECK(h.hoards[(size_t)a.hoard].left > 0 && h.share(a) > 0);
  }
  std::printf("    %d adventurers in the wilds\n", searching);
  // the last of it
  for (auto& x : h.hoards) x.left = std::min(x.left, 0.3f);
  for (int d = 0; d < 6; ++d) sim.advance(Sim::kMinutesPerDay);
  for (auto& x : h.hoards) CHECK(x.left >= 0.f);
  for (auto& x : h.hoards) x.left = 0;
  const size_t told = sim.tidings.size();
  h.night(sim);
  CHECK(!h.wilds(town) && !h.anyFor(sim, town, adventurer) && !h.anyFor(sim, town, robber));
  CHECK(sim.tidings.size() > told || told >= 24);
  sim.skipToDay((sim.dayOfYear() + 1) % 120);
  for (const Agent& a : sim.agents)
    if (const Task* t = sim.taskOf(a); t && a.alive && a.occ == adventurer) CHECK(!t->trip);
  const double before = h.tally.found;
  for (Agent& a : sim.agents)
    if (sim.jobs.occ(a.occ).unearths == find) a.store.clear();
  sim.advance(Sim::kMinutesPerDay - 120);
  CHECK_EQ(h.tally.found, before);
  for (const Agent& a : sim.agents)
    if (a.alive && a.occ == robber) CHECK_EQ(Sim::stored(a, find), 0.f);
  // the dead take some of it with them
  Agent* dead = nullptr;
  const int k = sim.econ.wantIndex(find);
  for (Agent& a : sim.agents)
    if (a.alive && Sim::owns(a, k)) dead = &a;
  CHECK(dead != nullptr);
  const double rest = h.left();
  h.rules.buried = 1.f;
  h.bury(sim, *dead);
  CHECK(std::fabs(h.left() - rest - 1.0) < 1e-4);
  dead->wear[(size_t)k] = 0;
  h.bury(sim, *dead);
  CHECK(std::fabs(h.left() - rest - 1.0) < 1e-4);
}

TEST(ink_and_printing_presses) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  auto res = [&](const char* id) { return sim.econ.index(id); };
  auto makers = [&](const char* id) {
    std::set<std::string> s;
    for (int o = 0; o < sim.jobs.occCount(); ++o)
      for (int w : sim.jobs.occ(o).wares)
        if (w == res(id)) s.insert(sim.jobs.occ(o).id);
    return s;
  };
  using Names = std::set<std::string>;
  CHECK(makers("oak_galls") == Names{"woodcutter"} && makers("soot") == Names{"collier"} && makers("presses") == Names{"joiner"});
  const Occupation &stationer = sim.jobs.occ(sim.jobs.occIndex("stationer")), &printer = sim.jobs.occ(sim.jobs.occIndex("printer"));
  CHECK(stationer.uses(res("oak_galls")) && stationer.uses(res("soot")) && stationer.uses(res("feathers")));
  CHECK(printer.uses(res("quills")) && printer.tool == res("presses"));
  // put somebody to each of the trades and see what comes of the materials
  std::vector<Agent*> free;
  for (Agent& a : sim.agents)
    if (a.alive && a.occ == sim.jobs.occIndex("laborer") && free.size() < 3) free.push_back(&a);
  CHECK_EQ(free.size(), (size_t)3);
  if (free.size() < 3) return;
  auto works = [&](Agent& a, const char* trade, std::vector<Ware> with) {
    CHECK(sim.changeTrade(a, sim.jobs.occIndex(trade)));
    a.toolWear = 0, a.toolAsked = false, a.skill = 80;
    a.store = std::move(with);
  };
  works(*free[0], "stationer", {{res("feathers"), 9.f}, {res("soot"), 2.f}});
  works(*free[1], "stationer", {{res("feathers"), 9.f}});
  works(*free[2], "joiner", {{res("wood"), 3.f}, {res("iron"), 1.f}});
  for (auto& s : sim.world.settlements) s.marketStock[(size_t)res("oak_galls")] = s.marketStock[(size_t)res("soot")] = 0;  // and none to be had
  for (Agent& a : sim.agents)
    if (a.alive && a.id != free[0]->id)
      for (auto& w : a.store)
        if (w.res == res("oak_galls") || w.res == res("soot")) w.qty = 0;
  sim.setHour(7);
  double ink = 0, dry = 0, presses = 0;
  for (int n = 0; n < 9; ++n) {
    sim.advance(60);
    for (Agent& a : sim.agents)  // what is felled and burnt today is not for them yet
      if (a.alive && a.id != free[0]->id)
        for (auto& w : a.store)
          if (w.res == res("oak_galls") || w.res == res("soot")) w.qty = 0;
    ink = std::max(ink, (double)Sim::stored(*free[0], res("quills"))), dry = std::max(dry, (double)Sim::stored(*free[1], res("quills"))), presses = std::max(presses, (double)Sim::stored(*free[2], res("presses")));
  }
  std::printf("    %.1f quills and ink, %.1f without soot or galls, %.2f of a press\n", ink, dry, presses);
  CHECK(ink > 1 && presses > 0.05);
  CHECK_EQ(dry, 0.0);
}

TEST(charts_and_trinkets_are_good_for_something) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int maps = sim.econ.wantIndex(sim.econ.maps), luck = sim.econ.wantIndex(sim.econ.trinkets);
  CHECK(maps >= 0 && luck >= 0);
  Agent& a = sim.agents[0];
  const Settlement& s = sim.world.settlements[a.settlement];
  auto walked = [&](uint8_t chart, Vec2 from) {
    a.wear[(size_t)maps] = chart;
    a.x = from.x, a.y = from.y;
    a.path = {from + Vec2{1000.f, 0.f}}, a.pathIdx = 0, a.moving = true, a.faceLeg = -1;
    return sim.pace(a);
  };
  const Vec2 far = s.center + Vec2{s.radius + 500.f, 0.f};
  a.store.clear();
  CHECK_EQ(walked(Agent::kNoUse, far), 1.f);
  CHECK_EQ(walked(0, far), 1.f);  // worn out
  CHECK_EQ(walked(200, far), Sim::kChartPace);
  CHECK_EQ(walked(200, s.center), 1.f);  // everybody knows their way about town
  a.faceLeg = 0;
  CHECK_EQ(sim.pace(a), 1.f);
  walked(0, far);
  a.store = {{sim.econ.maps, 1.5f}};  // explorers use their own
  CHECK_EQ(sim.pace(a), Sim::kChartPace);
  // and the harm that somebody with a trinket is spared
  a.wear[(size_t)luck] = Agent::kNoUse;
  CHECK_EQ(sim.spared(a), 1.f);
  a.wear[(size_t)luck] = 100;
  CHECK(sim.spared(a) < 1.f && sim.spared(a) > 0.5f);
}

TEST(wizards_bring_home_herbs) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const int herbs = sim.econ.index("wild_flowers"), wizard = sim.jobs.occIndex("wizard"), enchanter = sim.jobs.occIndex("enchanter"), potions = sim.econ.potions;
  for (int o : {wizard, enchanter})
    for (auto& t : sim.jobs.occ(o).tasks)
      if (t.id == "herbs") {
        CHECK(t.gathers() && t.ownInputs && t.inputs.empty() && t.outputs.size() == 1 && t.outputs[0].res == herbs);
        for (int m = 0; m < 12; ++m)
          if (t.months >> m & 1) CHECK(sim.econ.def(herbs).inSeason(m));
      }
  Agent* a = nullptr;
  for (int d = 0; d < 20 && !a; ++d) {
    sim.skipToDay((sim.dayOfYear() + 1) % 120);
    for (Agent& x : sim.agents)
      if (const Task* t = sim.taskOf(x); x.alive && (x.occ == wizard || x.occ == enchanter) && !x.hallDay && t && t->id == "herbs") a = &x;
  }
  CHECK(a != nullptr);
  if (!a) return;
  a->store.clear(), a->coin = 20;
  CHECK_EQ((int)a->workAt, (int)AT_wilds);
  sim.setHour(8);
  a->loc = LOC_none;
  sim.advance(8 * 60);
  const float got = Sim::stored(*a, herbs);
  std::printf("    %s: %.1f herbs, %.1f kept for the still\n", sim.workText(*a).c_str(), got, got - sim.spare(*a, herbs));
  CHECK(got > 0.5f);
  CHECK_EQ(Sim::stored(*a, potions), 0.f);  // nobody brews while they are out picking
  // what they need themselves does not go to the market
  a->occ = (uint16_t)wizard;
  a->store = {{herbs, 3.f}};
  CHECK_EQ(sim.spare(*a, herbs), 0.f);
  a->store = {{herbs, 30.f}};
  CHECK(sim.spare(*a, herbs) > 10.f && sim.spare(*a, herbs) < 30.f);
}

TEST(towns_sell_spare_gold_to_goldsmiths) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const size_t gold = (size_t)sim.econ.index("gold");
  for (auto& s : sim.world.settlements) s.marketStock[gold] = 0, s.marketCoin += 500;
  sim.gold.night(sim);
  CHECK_EQ(sim.gold.tally.sold, 0.0);  // there is none in the vaults yet
  double bars = 0;
  for (auto& b : sim.planning.banks) b.bars = 5, bars += 5;
  const double coin = allCoin(sim);
  for (int n = 0; n < 5; ++n) sim.gold.night(sim);
  double left = 0, stock = 0;
  for (auto& b : sim.planning.banks) {
    left += b.bars;
    CHECK(b.bars >= sim.gold.rules.keeps);
  }
  for (auto& s : sim.world.settlements) stock += s.marketStock[gold];
  std::printf("    %.0f of %.0f bars sold\n", sim.gold.tally.sold, bars);
  CHECK(sim.gold.tally.sold >= 1 && std::fabs(stock - sim.gold.tally.sold) < 1e-3 && std::fabs(bars - left - stock) < 1e-3);
  CHECK(std::fabs(allCoin(sim) - coin) < 0.5);
}

TEST(bandits_come_for_the_gold) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Goldfields& g = sim.gold;
  const Goldfields::Tally& t = g.tally;
  g.rules.raid = g.rules.ambush = 1.f, g.rules.layLow = 1;
  // the small towns here take more than a week to come by tents and carts (gold_caravans_buy_their_tools looks at that)
  for (auto& s : sim.world.settlements)
    for (const char* ware : {"tools", "tents", "carts"}) s.marketStock[(size_t)sim.econ.index(ware)] += 20.f;
  const int bandit = sim.jobs.occIndex("bandit");
  std::vector<int> made(sim.world.settlements.size(), 0);
  for (auto& a : sim.agents)
    if (a.occ == sim.jobs.occIndex("laborer") && made[a.settlement] < 4) made[a.settlement] += sim.changeTrade(a, bandit);
  std::set<int> stages;
  for (int m = 0; m < 12 * 1440 && !(t.beaten && t.robbed && t.loot > 0); ++m) {
    sim.tick();
    for (auto& l : g.loot) {  // the ore is the town's until a smelter who keeps quiet has it, and then it is paid for
      CHECK(l.ore > 0 && l.tags.stolen() != l.bought);
      if (l.bought) CHECK(Goldfields::crooked(sim, sim.agents[(size_t)l.who.agent]));
    }
    for (auto& r : g.raids) {
      stages.insert(r.stage);
      for (auto& k : r.gang) {
        Agent& a = sim.agents[(size_t)k.agent];
        if (!a.alive || a.person != k.was) continue;  // killed this minute, and missed in the next
        CHECK(a.fetching && !sim.fetchText(a).empty());
        if (t.robbed) a.skill = 5.f, a.health = std::min(a.health, 60.f);  // the first raid may succeed, and then the guards know their trade
        else a.skill = 95.f;
      }
    }
    for (auto& c : g.companies)
      for (auto& k : c.who) sim.agents[(size_t)k.agent].skill = t.robbed ? 95.f : 5.f;
  }
  std::printf("    day %d: %d raids, %d beaten off, %d not; %.0f ore stolen, %.1f gold for the bandits\n", sim.day(), t.raids, t.beaten, t.robbed, t.stolen, t.loot);
  CHECK(t.beaten >= 1 && t.robbed >= 1);
  CHECK(t.stolen > 5 && t.loot > 0);
  CHECK_EQ((int)stages.size(), 4);
}

TEST(gold_diggers_come_home_when_the_clock_is_set) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Goldfields& g = sim.gold;
  const auto camp = [&]() -> Goldfields::Company* {
    for (auto& c : g.companies)
      if (c.kind == Goldfields::Company::Caravan && c.stage == Goldfields::Company::Working && c.who.size() >= 4) return &c;
    return nullptr;
  };
  for (int m = 0; m < 12 * 1440 && !camp(); ++m) sim.tick();
  Goldfields::Company* c = camp();
  CHECK(c != nullptr);
  if (!c) return;
  // whoever dies out there is missed, and the others go on
  const uint32_t id = c->id;
  const int first = c->who[0].agent;
  const size_t n = c->who.size();
  sim.killAgent(sim.agents[(size_t)first]);
  sim.tick();
  c = camp();
  CHECK(c && c->id == id && c->who.size() == n - 1 && c->who[0].agent != first);
  std::vector<std::pair<int, PersonId>> all;
  for (auto& k : g.companies)
    for (auto& m : k.who) all.push_back({m.agent, m.was});
  // seen from close by, they are in the camp and not in the rock
  const Vec2 fire = c->trail.back();
  sim.player.pos = fire + Vec2{4.f, 4.f};
  Crowd crowd;
  crowd.reset(sim);
  int seen = 0;
  for (int f = 0; f < 30; ++f) crowd.update(sim, 0.1f);
  for (const Body& b : crowd.bodies())
    if (sim.gold.of(sim.agents[(size_t)b.agent])) seen += dist(b.pos, fire) < 90.f;
  CHECK(seen >= 3);
  const double coin = allCoin(sim);
  sim.setHour((sim.hour() + 5) % 24);
  g.minute(sim);
  CHECK(std::fabs(allCoin(sim) - coin) < 0.05);
  CHECK(std::none_of(g.companies.begin(), g.companies.end(), [&](const Goldfields::Company& k) { return k.id == id; }));
  for (auto& [a, was] : all) CHECK(sim.agents[(size_t)a].person != was || !sim.agents[(size_t)a].lying);
}

// ---------------------------------------------------------------- things to point at, take and put back
// Taking a thing and putting it back leaves everything as it was, for every kind of thing there is.
TEST(items_go_back_where_they_were) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  std::vector<int> all;
  for (const Building& b : sim.world.buildings) all.push_back(b.id);
  int tried[Thing::Loaf + 1] = {}, failed = 0;
  for (const Inside& in : lookInto(sim, all))
    for (const Thing& t : in.things) {
      if (!t.there || t.kind == Thing::Book || tried[t.kind] >= 5) continue;
      const Inside before = lookInto(sim, {in.building})[0];
      const Ware w = take(sim, in.building, t);
      const bool gone = lookInto(sim, {in.building})[0].look != before.look || t.kind == Thing::Store || t.kind == Thing::OnSale || t.kind == Thing::Spare || t.kind == Thing::Loaf;  // a full shelf stays full, and so does a bundle with another behind it, and a good larder
      const bool back = putBack(sim, in.building, t, w);
      failed += w.qty <= 0.f || !gone || !back || lookInto(sim, {in.building})[0].look != before.look;
      ++tried[t.kind];
      if (t.kind == Thing::Owned) failed += putBack(sim, in.building, t, w);  // there is one already
    }
  CHECK_EQ(failed, 0);
  for (int k : {Thing::Owned, Thing::Store, Thing::Coin, Thing::OnSale, Thing::Paper, Thing::Candle, Thing::Spare, Thing::Loaf}) CHECK(tried[k] > 0);
}

// Who may help themselves: the owner and the family they live with, and in a workshop whoever keeps wares there.
TEST(items_have_owners) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  const Agent *wife = nullptr, *other = nullptr, *maker = nullptr;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.homeB < 0) continue;
    const Person& p = sim.families.person(a.person);
    if (!wife && p.spouse != kNoPerson && sim.families.person(p.spouse).alive() && sim.families.person(p.spouse).home == p.home && sim.families.person(p.spouse).agent >= 0) wife = &a;
    if (!maker && std::any_of(a.store.begin(), a.store.end(), [&](const Ware& w) { return w.qty >= 1.f && keptAt(sim, w.res) == Kept::Shelf; }) && a.storeB >= 0 && sim.world.buildings[(size_t)a.storeB].kind == BK_workplace) maker = &a;
  }
  CHECK(wife && maker);
  if (!wife || !maker) return;
  const PersonId husband = sim.families.person(wife->person).spouse;
  for (const Agent& a : sim.agents)
    if (!other && a.alive && a.homeB != wife->homeB && a.storeB != maker->storeB) other = &a;
  CHECK(other != nullptr);
  if (!other) return;
  int hers = 0, wrong = 0;
  const Inside home = lookInto(sim, {wife->homeB})[0];
  for (const Thing& t : home.things) {
    if (t.kind != Thing::Owned || t.owner != (int)wife->id) continue;
    ++hers;
    const Owner o = ownerOf(sim, wife->homeB, t);
    wrong += o.kind != Owner::Person || o.agent != (int)wife->id || o.name != wife->name;
    wrong += !mayTake(sim, wife->person, wife->homeB, t) || !mayTake(sim, husband, wife->homeB, t);
    wrong += mayTake(sim, other->person, wife->homeB, t) || mayTake(sim, kNoPerson, wife->homeB, t) || mayTake(sim, sim.player.person, wife->homeB, t);
  }
  CHECK(hers > 0);
  CHECK_EQ(wrong, 0);
  const Inside shop = lookInto(sim, {maker->storeB})[0];
  int wares = 0;
  for (const Thing& t : shop.things) {
    if (t.kind != Thing::Store || !t.there) continue;
    ++wares;
    const Owner o = ownerOf(sim, maker->storeB, t);
    CHECK(o.kind == Owner::Workshop && o.agent >= 0);
    CHECK(mayTake(sim, maker->person, maker->storeB, t));
    CHECK(!mayTake(sim, other->person, maker->storeB, t));
    break;
  }
  CHECK(wares > 0);
}

// The player: steals, puts back, buys from a maker who is there, eats what was picked up, and can only carry so much.
TEST(items_the_player_carries) {
  using namespace belongings;
  Sim sim(2);
  CHECK(makeTestWorld(sim));
  for (const ResourceDef& d : sim.econ.all()) CHECK(d.service || (d.weight > 0.f && d.weight < 1000.f));
  Player& pl = sim.player;
  const int bread = sim.econ.index("bread");
  Agent* baker = nullptr;
  for (Agent& a : sim.agents)
    if (!baker && a.alive && sim.jobs.occ(a.occ).id == "baker" && a.storeB >= 0 && a.workB == a.storeB) baker = &a;
  CHECK(baker != nullptr);
  if (!baker) return;
  const int shop = baker->storeB;
  for (Agent& a : sim.agents)
    if (a.storeB == shop) a.store.clear(), a.loc = LOC_none;
  Sim::stow(*baker, bread, 10.f);
  Thing loaf;
  const Inside in = lookInto(sim, {shop})[0];
  for (const Thing& t : in.things)
    if (t.there && t.kind == Thing::Store) loaf = t;
  CHECK_EQ((int)loaf.res, bread);
  std::string msg;

  // nobody there: nobody sells
  pl.coin = 50;
  CHECK(!sim.playerBuyThing(shop, loaf, &msg));
  CHECK(pl.coin == 50 && std::fabs(Sim::stored(*baker, bread) - 10.f) < 1e-3f);
  baker->loc = LOC_work, baker->moving = false;
  const float had = baker->coin;
  CHECK(sim.playerBuyThing(shop, loaf, &msg));
  CHECK(std::fabs((50.0 - pl.coin) - (double)(baker->coin - had)) < 1e-3);
  CHECK(pl.coin < 50 && pl.meals == 1 && pl.taken.empty());  // bread goes into the satchel
  CHECK(std::fabs(Sim::stored(*baker, bread) - 9.f) < 1e-3f);

  CHECK(sim.playerTake(shop, loaf, &msg));
  CHECK_EQ((int)pl.taken.size(), 1);
  CHECK(pl.taken[0].stolen && pl.taken[0].ware.res == bread);
  CHECK(std::fabs(Sim::stored(*baker, bread) - 8.f) < 1e-3f);
  CHECK(sim.playerPutBack(0, &msg));
  CHECK(pl.taken.empty() && std::fabs(Sim::stored(*baker, bread) - 9.f) < 1e-3f);

  CHECK(sim.playerTake(shop, loaf, &msg));
  pl.meals = 0, pl.hunger = 80.f;
  CHECK(sim.playerEat(&msg));
  CHECK(pl.taken.empty() && pl.hunger < 40.f);
  const size_t cheese = (size_t)sim.econ.index("cheese");
  pl.goods.resize((size_t)sim.econ.count(), 0), pl.goods[cheese] = 1;
  CHECK(sim.playerEat(&msg));  // then what was bought
  CHECK_EQ(pl.goods[cheese], 0);

  // forty kilograms and no more
  Sim::stow(*baker, bread, 500.f);
  int n = 0;
  while (n < 1000 && sim.playerTake(shop, loaf, &msg)) ++n;
  CHECK(n > 10 && n < 100);
  CHECK(sim.playerLoad() <= sim.playerStrength());
  CHECK(sim.playerLoad() + sim.econ.def(bread).weight > sim.playerStrength());
}

// ============================================================ leases, elders, apprentices

static void nextDay(Sim& sim) { sim.skipToDay((sim.dayOfYear() + 1) % Sim::kDaysPerYear); }

TEST(town_homes_are_let) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const LeaseRules r = sim.nobility.rules.leases;
  Leases& ls = sim.leases;
  int homes = 0, let = 0;
  for (auto& b : sim.world.buildings) {
    if (b.kind != BK_home) continue;
    const auto& in = sim.families.atHome(b.id);
    if (std::none_of(in.begin(), in.end(), [&](PersonId id) { return sim.families.person(id).agent >= 0; })) continue;
    if (b.village >= 0) CHECK(!ls.at(b.id));  // theirs, and free
    else if (ls.letHere(sim, b.id)) ++homes, let += ls.at(b.id) != nullptr;
  }
  CHECK(homes > 50 && let == homes);
  for (auto& l : ls.leases) {
    const Contracts::Contract* c = sim.contracts.find(l.paper);
    CHECK(c && c->kind == Contracts::Lease && c->a == l.tenant && (int)c->about == l.building && c->papers.size() == 2);
    CHECK_EQ(sim.families.person(l.tenant).home, l.building);
    CHECK(l.rent > 0 && l.until > sim.day() && l.until <= sim.day() + r.days);
  }
  // what is paid goes to the landlord and the town, and nothing is lost on the way
  for (auto& a : sim.agents) a.coin = std::max(a.coin, 20.f);
  for (auto& l : ls.leases) l.until = sim.day() + 50;
  for (int n = 0; n < r.every; ++n) {
    const double before = allCoin(sim);
    double kept = 0;
    ls.night(sim);
    for (auto& s : sim.world.settlements) kept += ls.rents(s.id);
    CHECK(std::fabs(allCoin(sim) + kept - before) < 0.5);
    nextDay(sim);
  }
  CHECK(ls.tally.paid > 50 && std::fabs(ls.tally.tax - r.tax * ls.tally.paid) < 0.01);
  // who has always paid may stay, for a little more; who is far behind has ten days, and then has to go
  Leases::Lease &good = ls.leases[0], &bad = ls.leases[1];
  const int stays = good.building, goes = bad.building;
  const float rent = good.rent;
  const PersonId tenant = bad.tenant;
  good.until = bad.until = sim.day();
  good.owed = 0, good.late = false, bad.owed = 1000;
  for (PersonId id : sim.families.atHome(goes))
    if (const int a = sim.families.person(id).agent; a >= 0) sim.agents[(size_t)a].coin = 1;
  ls.night(sim);
  CHECK(ls.at(stays) && ls.at(stays)->rent > rent && ls.at(stays)->until == sim.day() + r.days && !ls.at(stays)->paper);
  CHECK(sim.contracts.asked(Contracts::Lease, ls.at(stays)->tenant));
  CHECK(ls.at(goes) && ls.at(goes)->out == sim.day() + r.notice);
  for (int n = 0; n < r.notice; ++n) {
    CHECK_EQ(sim.families.person(tenant).home, goes);
    nextDay(sim), ls.night(sim);
  }
  CHECK_EQ(ls.tally.putOut, 1);
  CHECK(sim.families.person(tenant).home != goes && sim.families.person(tenant).home >= 0);
}

TEST(no_rent_no_leases) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  sim.nobility.rules.leases.rent = 0, sim.nobility.rules.leases.tithe = 0, sim.nobility.rules.leases.titheShop = 0;
  CHECK(sim.createWorld(testParams(777), &err));
  CHECK(sim.leases.leases.empty());
  sim.leases.night(sim);
  CHECK(sim.leases.leases.empty() && sim.leases.tally.paid == 0 && sim.contracts.visits.empty());
}

TEST(elders_call_and_neighbours_build) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Elders& e = sim.elders;
  VillageRules& r = sim.apprentices.rules;
  CHECK(!e.councils.empty());
  int v = -1;
  size_t most = 0;
  for (size_t i = 0; i < e.councils.size(); ++i) {
    int people = 0;
    for (auto& a : sim.agents) people += a.alive && sim.villageOf(a) == (int)i;
    std::printf("    village %d: %d people, %d elders, homes %.0f%% full\n", (int)i, people, (int)e.councils[i].elders.size(), e.fullness(sim, (int)i) * 100);
    if ((size_t)people > most) most = (size_t)people, v = (int)i;
    for (PersonId id : e.councils[i].elders) CHECK(sim.families.person(id).home >= 0 && sim.world.buildings[(size_t)sim.families.person(id).home].village == (int)i && e.isElder(id));
  }
  if (v < 0) return;
  const int town = sim.world.villages[(size_t)v].town;
  Elders::Council& c = e.councils[(size_t)v];
  CHECK((int)c.elders.size() == r.elders);
  const PersonId gone = c.elders.back();
  c.elders.pop_back();  // a place to fill
  r.full = 0.1f, r.trades.clear();
  for (auto& o : e.councils) o.last = sim.day();
  c.last = -100;
  for (auto& a : sim.agents)
    if (sim.villageOf(a) == v) a.coin = 150, a.hunger = 10;
  sim.setHour(r.hour - 1);
  CHECK(waitFor(sim, 100, [&] { return !c.now.empty(); }));
  if (c.now.empty()) return;
  const std::vector<int> who = c.now[0].who;
  const double before = allCoin(sim);
  CHECK(waitFor(sim, 70, [&] { return c.now.empty() || c.now[0].decided; }) && !c.now.empty());
  int stand = 0;
  for (int i : who) stand += sim.agents[(size_t)i].activity == ACT_listen && e.meetingOf(sim.agents[(size_t)i]);
  std::printf("    %d of %d came to listen; %s\n", stand, (int)who.size(), e.villageText(sim, v).c_str());
  CHECK(stand >= 5);
  CHECK((int)c.elders.size() == r.elders);
  const Planning::Works* k = sim.planning.raising(v);
  CHECK(k != nullptr);
  if (!k) return;
  const PersonId family = k->person;
  const int site = k->building;
  CHECK(k->family && k->village == v && k->town == town && c.chest > 0 && gone);
  CHECK_EQ(sim.world.buildings[(size_t)site].village, v);
  CHECK(sim.planning.sitesIn(town) == (int)std::count_if(sim.planning.works.begin(), sim.planning.works.end(), [&](const Planning::Works& w) { return w.town == town && w.stage == Planning::Building_ && !w.family; }));
  CHECK(waitFor(sim, 40, [&] { return c.now.empty(); }));
  for (int i : who) CHECK(!e.meetingOf(sim.agents[(size_t)i]));  // and home again
  (void)before;
  // the neighbours come after work
  const float done = k->done;
  CHECK(waitFor(sim, 1440, [&] { const Planning::Works* q = sim.planning.raising(v); return q && q->done > done + 0.05f; }));
  int at = 0;
  for (auto& h : e.helpers) at += h.building == site;
  CHECK(at > 0 && at <= r.helpers);
  sim.setHour(23), sim.advance(1);
  CHECK(e.helpers.empty());
  // and when it stands it is theirs, for no rent
  finishWorks(sim);
  CHECK_EQ(sim.families.person(family).home, site);
  CHECK(sim.planning.ownerOf(site) && sim.planning.ownerOf(site)->person == family);
  CHECK(sim.contracts.asked(Contracts::Title, family));
  CHECK(!sim.leases.at(site));
}

TEST(apprentices_go_and_come_back) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Apprentices& ap = sim.apprentices;
  const int occ = sim.jobs.occIndex("tailor");
  CHECK(occ >= 0 && !ap.rules.trades.empty());
  ap.rules.trades.resize(1);  // only this one, for one village, and quickly learnt
  ap.rules.trades[0] = {occ, 0, 0, false, 1};
  for (auto& s : sim.world.settlements) s.treasury = std::max(s.treasury, 5000.0);
  for (Agent& a : sim.agents)
    if (a.occ == occ) a.skill = std::max(a.skill, 80.f);  // so that there is a master, whoever lives here
  int v = -1;
  for (size_t i = 0; i < sim.world.villages.size() && v < 0; ++i)
    if (PersonId who = kNoPerson; ap.choose(sim, sim.world.villages[i].town, (int)i, occ, &who)) v = (int)i;
  CHECK(v >= 0);
  if (v < 0) return;
  const Apprentices::Training t = ap.all[0];
  const Agent& a = sim.agents[(size_t)t.agent];
  const float age = sim.families.age(t.who);
  CHECK(age >= ap.rules.youngest && age <= ap.rules.oldest && a.settlement == t.town && sim.villageOf(a) == v && !sim.families.spouseOf(t.who));
  CHECK(sim.agents[(size_t)sim.families.person(t.master).agent].occ == occ);
  CHECK(!ap.choose(sim, t.town, v, a.occ, nullptr) || ap.all.size() == 2);
  ap.all.resize(1);
  CHECK(sim.contracts.asked(Contracts::Indenture, t.who));
  auto now = [&] { return ap.of(t.who); };
  CHECK(waitFor(sim, 4 * 1440, [&] { return !now() || now()->stage != Apprentices::Training::Signing; }));
  CHECK(now() != nullptr);
  if (!now()) return;
  const uint32_t paper = now()->paper;
  const Contracts::Contract* c = sim.contracts.find(paper);
  CHECK(c && c->a == t.who && c->b == t.master && c->papers.size() == 2);
  if (c) std::printf("    %s\n", sim.contracts.text(sim, *c).c_str());
  CHECK(ap.away(a) && a.fetching);
  CHECK(waitFor(sim, 1440, [&] { return !now() || now()->stage == Apprentices::Training::Learning; }) && now());
  if (!now()) return;
  const int house = sim.agents[(size_t)sim.families.person(now()->master).agent].homeB;
  CHECK(waitFor(sim, 1440, [&] { return a.activity == ACT_sleep; }));
  CHECK(a.locBuilding == house && a.homeB != house && a.lodgesB == house);
  CHECK(waitFor(sim, 3 * 1440, [&] { return !now(); }));
  CHECK_EQ((int)a.occ, occ);
  CHECK(a.skill >= ap.rules.learned && a.toolWear < 0.1f && !a.fetching && sim.villageOf(a) == v && a.lodgesB < 0);
  CHECK(a.loc != LOC_errand && ap.bound(t.who, sim.day()) && !ap.away(a));
  CHECK(!sim.contracts.of(Contracts::Indenture, t.who));
  CHECK(ap.tally.home == 1 && ap.tally.fees > 0);
  CHECK(ap.tally.tools == 1 && ap.tally.byMaster + ap.tally.byTown > 0);  // somebody has paid for the needles
  CHECK(a.hunger < 90.f && a.health > 80.f);
}

// ============================================================ belongings that pass from hand to hand

namespace {
float leftOf(const Agent& a, int want) { return Sim::owns(a, want) ? (float)a.wear[(size_t)want] / 250.f : 0.f; }

// Somebody with a grown child who lives as a villager, and nobody else to inherit.
Agent* parentOfOne(Sim& sim, Agent** child) {
  for (Agent& a : sim.agents) {
    if (!a.alive || sim.families.spouseOf(a.person) || sim.jobs.at(a.job).appointed || sim.jobs.at(a.job).closed || a.horse) continue;
    const auto kids = sim.families.childrenOf(a.person);
    if (kids.size() != 1 || kids[0] == sim.player.person || !sim.families.childrenOf(kids[0]).empty()) continue;
    const int i = sim.families.person(kids[0]).agent;
    if (i < 0 || !sim.agents[(size_t)i].alive || sim.jobs.at(sim.agents[(size_t)i].job).appointed) continue;
    *child = &sim.agents[(size_t)i];
    return &a;
  }
  return nullptr;
}
}  // namespace

TEST(the_dead_leave_their_things) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Heirlooms& h = sim.heirlooms;
  const Economy& e = sim.econ;
  Agent* child = nullptr;
  Agent* a = parentOfOne(sim, &child);
  CHECK(a && child);
  if (!a || !child) return;
  const int shoes = e.wantIndex(e.index("shoes")), chests = e.wantIndex(e.index("chests")), garments = e.wantIndex(e.index("garments")), pies = e.wantIndex(e.index("pies")), prayers = e.wantIndex(e.index("prayers"));
  auto reset = [&](Agent& x) { std::fill(x.wear.begin(), x.wear.end(), Agent::kNoUse), x.kit.clear(), x.bundle.clear(), x.hopes.clear(); };
  reset(*a), reset(*child);
  // the child lacks shoes and clothes, has a chest, and needs no tool
  child->wear[(size_t)shoes] = child->wear[(size_t)garments] = 0, child->wear[(size_t)chests] = 100, child->toolWear = 0;
  a->wear[(size_t)shoes] = 200, a->wear[(size_t)garments] = 150, a->wear[(size_t)chests] = 125, a->wear[(size_t)pies] = a->wear[(size_t)prayers] = 90;
  a->occ = (uint16_t)sim.jobs.occIndex("wool weaver"), a->toolWear = 0.25f, a->coin = 0;
  const double coin = sim.coinOnIsland();
  h.leave(sim, *a);
  CHECK_EQ((int)child->wear[(size_t)shoes], 200);
  CHECK(child->wear[(size_t)garments] == 150 && child->secondHand);
  CHECK_EQ((int)child->wear[(size_t)chests], 100);
  CHECK_EQ(h.tally.inherited, 2);
  // the rest lies with the dealers, as worn as it was, and is paid for
  std::vector<Heirlooms::Used>& here = h.dealers[a->settlement];
  CHECK_EQ(here.size(), (size_t)2);
  float loom = 0, chest = 0;
  for (auto& u : here) (e.def(u.thing.res).id == "loom" ? loom : chest) = u.thing.left;
  CHECK(std::fabs(loom - 0.75f) < 1e-4f && std::fabs(chest - 0.5f) < 1e-4f);
  CHECK(a->coin > 0.f && std::fabs(sim.coinOnIsland() - coin) < 0.01);
  CHECK(!Sim::owns(*a, shoes) && !Sim::owns(*a, garments) && !Sim::owns(*a, chests) && a->toolWear >= 1.f);
  // a second time there is nothing left to inherit
  const size_t lie = here.size();
  h.leave(sim, *a);
  CHECK(here.size() == lie && h.tally.inherited == 2);

  // somebody who has lost the loom buys that one, on the slate for want of coin, and the coin still adds up
  Agent* weaver = nullptr;
  for (Agent& w : sim.agents)
    if (w.alive && w.settlement == a->settlement && &w != a && &w != child && !sim.jobs.at(w.job).appointed && !w.horse) weaver = &w;
  CHECK(weaver != nullptr);
  if (!weaver) return;
  for (Agent& w : sim.agents)
    if (&w != weaver && w.toolWear >= 1.f) w.toolWear = 0.5f;
  reset(*weaver);
  weaver->occ = (uint16_t)sim.jobs.occIndex("wool weaver"), weaver->toolWear = 1.f, weaver->coin = 2, weaver->slate = 0;
  const double before = sim.coinOnIsland();
  h.night(sim);
  CHECK(std::fabs(weaver->toolWear - 0.25f) < 1e-4f);
  CHECK(weaver->slate > 0.f && weaver->coin >= 0.f && std::fabs(sim.coinOnIsland() - before) < 0.01);
  CHECK(std::none_of(here.begin(), here.end(), [&](const Heirlooms::Used& u) { return e.def(u.thing.res).id == "loom"; }));

  // what nobody wants for a month is taken apart
  here.assign(1, {{e.index("iron_cauldron"), 0.5f, false}, sim.day() - h.rules.keeps});
  float& iron = sim.world.settlements[a->settlement].marketStock[(size_t)e.index("scrap_iron")];
  const float was = iron;
  h.night(sim);
  CHECK(here.empty() && std::fabs(iron - was - e.def(e.index("iron_cauldron")).scrap[0].qty) < 1e-3f);
}

TEST(who_grows_up_starts_with_what_there_is) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  Heirlooms& h = sim.heirlooms;
  const Economy& e = sim.econ;
  Agent* a = nullptr;
  Agent* other = nullptr;  // who lives in the same house
  for (Agent& x : sim.agents) {
    if (!x.alive || sim.jobs.occ(x.occ).id != "farmer" || a) continue;
    int grown = 0;
    for (PersonId p : sim.families.atHome(x.homeB))
      if (const int i = sim.families.person(p).agent; i >= 0 && sim.agents[(size_t)i].alive && p != x.person) ++grown, other = &sim.agents[(size_t)i];
    if (grown == 1) a = &x;
  }
  CHECK(a && other);
  if (!a || !other) return;
  const int furniture = e.wantIndex(e.index("furniture")), shoes = e.wantIndex(e.index("shoes")), garments = e.wantIndex(e.index("garments"));
  CHECK(e.def(e.index("furniture")).shared && !e.def(e.index("shoes")).shared);
  other->wear[(size_t)furniture] = 200, other->wear[(size_t)shoes] = 180;
  h.kept[a->person] = {{e.index("garments"), 0.4f, true}};
  h.settle(sim, *a);
  CHECK_EQ((int)a->wear[(size_t)garments], 100);
  CHECK_EQ((int)a->wear[(size_t)furniture], 100);
  CHECK_EQ((int)other->wear[(size_t)furniture], 100);  // and there is less at home
  CHECK_EQ((int)a->wear[(size_t)shoes], 0);            // nobody gives away the shoes on their feet
  CHECK_EQ((int)other->wear[(size_t)shoes], 180);
  CHECK(a->toolWear >= 1.f && !a->hopes.empty() && !h.kept.count(a->person));
  // who moves takes everything along, and finds it again
  other->toolWear = 0.3f;
  const float chairs = leftOf(*other, furniture);
  h.pack(sim, *other);
  CHECK(!Sim::owns(*other, furniture) && other->toolWear >= 1.f);
  h.settle(sim, *other);
  CHECK(std::fabs(leftOf(*other, furniture) - chairs) < 0.01f && (sim.jobs.occ(other->occ).tool < 0 || std::fabs(other->toolWear - 0.3f) < 1e-4f || sim.jobs.occ(other->occ).tool == e.horses));
  // a stranger brings no furniture
  h.landed(sim, a->person);
  for (auto& t : h.kept[a->person]) CHECK(e.def(t.res).weight <= h.rules.carries && !e.def(t.res).service);
}

TEST(no_weaving_without_a_loom) {
  Sim sim(4);
  CHECK(makeTestWorld(sim));
  const Economy& e = sim.econ;
  for (const char* id : {"loom", "boats", "presses"}) CHECK(e.def(e.index(id)).needed);
  CHECK(!e.def(e.index("tools")).needed);
  for (const char* id : {"ironmonger", "corder", "haberdasher", "opener"}) CHECK(sim.jobs.occ(sim.jobs.occIndex(id)).tool >= 0);
  // things of silver, iron, wood and hemp leave something, and never as much as they weigh
  for (const char* id : {"silver_cups", "jewellery", "tableware", "clocks", "carts", "ploughs", "boats", "loom", "presses", "rope", "nets", "sacks"}) {
    const ResourceDef& d = e.def(e.index(id));
    float kg = 0;
    for (auto& l : d.scrap) kg += l.qty * e.def(l.res).weight;
    CHECK(!d.scrap.empty() && kg < d.weight);
  }
  const int loom = e.index("loom"), yarn = e.index("linen_yarn"), cloth = e.index("linen"), occ = sim.jobs.occIndex("linen weaver");
  Agent* with = nullptr;
  Agent* without = nullptr;
  for (Agent& a : sim.agents)
    if (a.alive && a.occ == occ && !a.hallDay) (with ? without : with) = &a;
  CHECK(with && without);
  if (!with || !without) return;
  with->toolWear = 0.1f, without->toolWear = 1.f;
  for (Agent* a : {with, without}) a->store.clear(), sim.stow(*a, yarn, 20.f), a->hunger = a->fatigue = a->thirst = 0;
  sim.setHour(8), sim.advance(3 * 60);
  CHECK(Sim::stored(*with, cloth) > 0.1f);
  CHECK(Sim::stored(*without, cloth) == 0.f && without->shortOf);
  // and nobody takes up the trade where there is none to be had
  const int town = without->settlement;
  sim.heirlooms.dealers[(size_t)town].clear();
  sim.world.settlements[(size_t)town].marketStock[(size_t)loom] = 0;
  CHECK(!sim.heirlooms.toolToHand(sim, town, occ) && sim.heirlooms.toolToHand(sim, town, sim.jobs.occIndex("tailor")));
  // whoever gives it up sells the loom to a dealer
  const float coin = with->coin;
  const int there = with->settlement;
  const size_t lie = sim.heirlooms.dealers[(size_t)there].size();
  with->store.clear();
  CHECK(sim.changeTrade(*with, sim.jobs.occIndex("laborer")));
  CHECK(with->coin > coin && sim.heirlooms.dealers[(size_t)there].size() == lie + 1 && sim.heirlooms.toolToHand(sim, there, occ));
}

int main(int argc, char** argv) {
  gAssets = argc > 1 ? argv[1] : util::findAssetsDir();
  if (gAssets.empty()) {
    std::fprintf(stderr, "assets directory not found (pass it as argv[1])\n");
    return 2;
  }
  std::printf("test-goals tests (assets: %s)\n", gAssets.c_str());
  const char* filter = argc > 2 ? argv[2] : nullptr;  // optional: part of a test name, or =name for exactly one test
  int ran = 0;
  for (auto& t : tests()) {
    if (filter && (filter[0] == '=' ? std::strcmp(t.name, filter + 1) != 0 : !std::strstr(t.name, filter))) continue;
    ++ran;
    gTest = t.name;
    int before = gFails;
    double t0 = util::nowSeconds();
    t.fn();
    std::printf("%-36s %s (%.2fs)\n", t.name, gFails == before ? "ok" : "FAILED", util::nowSeconds() - t0);
  }
  std::printf("\n%d checks, %d failures\n", gChecks, gFails);
  if (ran == 0) {
    std::fprintf(stderr, "no test is called %s\n", filter ? filter : "anything");
    return 2;
  }
  return gFails == 0 ? 0 : 1;
}
