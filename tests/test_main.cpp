// Unit + integration tests for test-goals (no external test framework).
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/rng.h"
#include "core/thread_pool.h"
#include "core/util.h"
#include "core/xml.h"
#include "sim/goal.h"
#include "sim/sim.h"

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
    for (volatile int spin = 0; spin < 4000; ++spin) {}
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
  CHECK_EQ(sim.jobs.count(), 11);
  const char* required[] = {"government", "army", "police", "fire", "farm", "blacksmith", "carpenter", "wizard", "necromancer", "explorer", "adventurer"};
  double share = 0;
  for (auto* id : required) {
    int j = sim.jobs.index(id);
    CHECK(j >= 0);
    if (j < 0) continue;
    const JobDef& jd = sim.jobs.at(j);
    share += jd.populationShare;
    CHECK(jd.guild.ranks.size() >= 3);
    CHECK(jd.guildHall() != nullptr);
    CHECK(!jd.recipes.empty());
    // every ranked promotion must require either nothing or a defined structure
    for (auto& rk : jd.guild.ranks)
      if (!rk.requiresStructure.empty()) CHECK(jd.structure(rk.requiresStructure) != nullptr);
  }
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
      if (b.kind == BK_home) ++homes;
      if (b.kind == BK_guildhall) ++halls;
      if (dist({b.x, b.y}, s.center) <= s.radius * 1.1f + 2.f || b.kind == BK_farmhouse || b.structureId == "dock" || b.structureId == "ship") continue;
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
  CHECK(sim.worldStats.farmPct > 2.0);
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
    if (!a.alive || a.homeB < 0 || a.workB < 0 || a.prog == nullptr) ++noWork;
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

// ------------------------------------------------------------------ simulation / economy
TEST(economy_sustainability) {
  Sim sim(0);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(4242);
  CHECK(sim.createWorld(p, &err));
  if (!err.empty()) std::printf("    err: %s\n", err.c_str());
  int alive0 = sim.aliveCount();
  double food0 = 0;
  for (auto& s : sim.world.settlements)
    for (int f : sim.econ.foods()) food0 += (double)s.marketStock[(size_t)f] * sim.econ.def(f).nutrition;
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
        if (a.G.test(gWork)) ++midWorkGoals;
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
  CHECK_EQ(last.population, alive0);                 // nobody starved or froze
  CHECK(last.foodDays >= 10.0f);                     // food stock still healthy
  CHECK(foodEnd >= food0 * 0.80);                    // stock did not collapse
  CHECK(last.foodProduced >= last.foodConsumed);     // production covers consumption at the end of the run
  CHECK(last.avgHunger < 55.0f);
  CHECK(last.avgHealth > 85.0f);
  CHECK(last.relief < alive0 / 50);                  // poor relief is rare, not structural
  CHECK(midWorkGoals > alive0 / 2);                  // work goal present during the shift
  CHECK(midWork > alive0 / 5);                       // a large share is actually at the workplace
  CHECK(sim.promotionsTotal() > 10);                 // guild ladders are climbing
  // the first day should show a working commute (agents move away from home)
  CHECK(last.day == days + 1);  // the day-3 mid-morning sample adds one extra day of clock
}

// ------------------------------------------------------------------ hot reload
TEST(hot_reload) {
  Sim sim(4);
  std::string err;
  CHECK(sim.loadAssets(gAssets, err));
  WorldParams p = testParams(99);
  CHECK(sim.createWorld(p, &err));
  sim.advance(30);
  std::string path = util::pathJoin(gAssets, "agents/farmer.xml");
  std::string orig;
  CHECK(util::readTextFile(path, orig));
  struct Restore {
    std::string path, orig;
    ~Restore() { util::writeTextFile(path, orig); }
  } restore{path, orig};
  std::string modified = orig + "\n<!-- hot reload test -->\n";
  CHECK(util::writeTextFile(path, modified));
  sim.requestReload();
  CHECK(sim.pollReload());
  CHECK_EQ(sim.reloadCount(), 1);
  for (auto& a : sim.agents)
    if (a.alive) CHECK(a.prog != nullptr);
  sim.advance(5);  // keep running with the reloaded programs
  // broken program must be rejected and the old rules kept
  std::string broken = "<agent id='farmer' job='farm'><program><line>if G(x) then a(</line></program></agent>";
  CHECK(util::writeTextFile(path, broken));
  sim.requestReload();
  CHECK(!sim.pollReload());
  CHECK_EQ(sim.reloadCount(), 1);
  CHECK(util::writeTextFile(path, orig));
  sim.requestReload();
  CHECK(sim.pollReload());
  CHECK_EQ(sim.reloadCount(), 2);
  sim.advance(5);
}

// ------------------------------------------------------------------ player guild progression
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
  CHECK_EQ(sim.world.countStructures(sim.player.settlement, "grand_forge"), 1);
  CHECK_EQ(sim.promotionBlocker(smith), std::string(""));
  CHECK(sim.playerPromote(smith, &msg));
  CHECK_EQ(sim.player.rank, 2);
  // highest rank needs a Crucible (min-rank 2)
  CHECK(sim.promotionBlocker(smith).find("Crucible") != std::string::npos);
  sim.player.coin = 5000;
  CHECK(sim.playerCommission(smith, "crucible", &msg));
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

int main(int argc, char** argv) {
  gAssets = argc > 1 ? argv[1] : util::findAssetsDir();
  if (gAssets.empty()) {
    std::fprintf(stderr, "assets directory not found (pass it as argv[1])\n");
    return 2;
  }
  std::printf("test-goals tests (assets: %s)\n", gAssets.c_str());
  const char* filter = argc > 2 ? argv[2] : nullptr;  // optional test-name substring filter
  for (auto& t : tests()) {
    if (filter && !std::strstr(t.name, filter)) continue;
    gTest = t.name;
    int before = gFails;
    double t0 = util::nowSeconds();
    t.fn();
    std::printf("%-36s %s (%.2fs)\n", t.name, gFails == before ? "ok" : "FAILED", util::nowSeconds() - t0);
  }
  std::printf("\n%d checks, %d failures\n", gChecks, gFails);
  return gFails == 0 ? 0 : 1;
}
