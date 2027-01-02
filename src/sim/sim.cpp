#include "sim/sim.h"

#include <memory_resource>

#include "gpu/thinker.h"
#include "world/town.h"

#include <unordered_map>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>

#include "core/xml.h"

// ============================================================ nested rule set

struct RuleSet {
  Economy econ;
  Jobs jobs;
  Maslow maslow;
  Dialogue dialogue;
  FamilyRules family;
  NobleRules nobles;
  ContractRules contracts;
  SalesRules sales;
  VillageRules villages;
  Habit drunks;
  std::vector<std::shared_ptr<const goal::Program>> progs, drunkProgs;
};

// ============================================================ small helpers

const char* locName(uint8_t loc) {
  static const char* n[] = {"nowhere", "home", "work", "market", "guild hall", "plaza", "tavern", "healer", "temple", "well", "road", "an errand"};
  return loc < sizeof(n) / sizeof(n[0]) ? n[loc] : "?";
}

const char* activityName(uint8_t a) {
  static const char* n[] = {"idle", "walking", "eating", "working", "sleeping", "resting", "visiting", "studying",
                            "training", "healing", "praying", "exploring", "drinking", "warming up", "listening"};
  return a < sizeof(n) / sizeof(n[0]) ? n[a] : "?";
}

int needIdFromName(const std::string& s) {
  for (int i = 0; i < NEED_COUNT; ++i)
    if (s == needIdName((uint8_t)i)) return i;
  return -1;
}

namespace {

bool loadExpandedXml(const std::string& path, xml::Node& out, std::string& err, int depth = 0) {
  if (!xml::parseFile(path, out, err)) return false;
  if (depth > 8) {
    err = path + ": includes nested too deeply";
    return false;
  }
  std::vector<xml::Node> outCh;
  for (auto& c : out.children) {
    if (c.tag == "include") {
      std::string f = c.attr("file");
      if (f.empty()) {
        err = path + ": <include> without file";
        return false;
      }
      std::string incPath = util::pathJoin(util::dirName(path), f);
      xml::Node inc;
      if (!loadExpandedXml(incPath, inc, err, depth + 1)) return false;
      for (auto& cc : inc.children) outCh.push_back(cc);
      if (inc.children.empty() && !inc.textTrim().empty()) outCh.push_back(inc);
    } else {
      xml::Node expanded;
      // recursively expand inside this child
      xml::Node tmp = c;
      std::function<bool(xml::Node&)> rec = [&](xml::Node& node) -> bool {
        std::vector<xml::Node> ch;
        for (auto& k : node.children) {
          if (k.tag == "include") {
            std::string f = k.attr("file");
            std::string incPath = util::pathJoin(util::dirName(path), f);
            xml::Node inc;
            if (!loadExpandedXml(incPath, inc, err, depth + 1)) return false;
            for (auto& cc : inc.children) ch.push_back(cc);
            if (inc.children.empty() && !inc.textTrim().empty()) ch.push_back(inc);
          } else {
            if (!rec(k)) return false;
            ch.push_back(k);
          }
        }
        node.children = std::move(ch);
        return true;
      };
      if (!rec(tmp)) return false;
      outCh.push_back(std::move(tmp));
    }
  }
  out.children = std::move(outCh);
  return true;
}

}  // namespace

// ============================================================ lifecycle

Sim::Sim(int threads) : pool(threads) {
  families.refuses = [this](PersonId asked, PersonId by) { return grudges.refuses(asked, by, Grudges::Marriage); };
}

Sim::~Sim() { stopWatcher(); }

bool Sim::thinkOnCard(bool on, std::string* why) {
  if (card_) card_->release(minds), card_.reset();
  if (!on) return true;
  std::string e;
  card_ = gpu::Thinker::open(e);
  if (card_) log.info("The villagers think on " + card_->device());
  else if (why) *why = e;
  return card_ != nullptr;
}

void Sim::stopWatcher() {
  {
    std::lock_guard<std::mutex> lk(watcherMu_);
    stopWatcher_ = true;
  }
  watcherCv_.notify_all();
  if (watcher_.joinable()) watcher_.join();
}

void Sim::rebuildWatched(bool record) {
  std::vector<RuleFile> now;
  auto addFile = [&](const std::string& p) {
    int64_t t = util::fileMTime(p);
    if (t != util::kNoMTime) now.push_back({p, t});
  };
  addFile(util::pathJoin(assetsDir_, "economy/economy.xml"));
  addFile(util::pathJoin(assetsDir_, "economy/contracts.xml"));
  addFile(util::pathJoin(assetsDir_, "economy/villages.xml"));
  addFile(util::pathJoin(assetsDir_, "needs/maslow.xml"));
  addFile(util::pathJoin(assetsDir_, "family/family.xml"));
  addFile(util::pathJoin(assetsDir_, "nobility/houses.xml"));
  for (auto& f : util::listDir(util::pathJoin(assetsDir_, "jobs"), ".xml")) addFile(f);
  for (auto& f : util::listDir(util::pathJoin(assetsDir_, "jobs/underworld"), ".xml")) addFile(f);
  for (auto& f : util::listDir(util::pathJoin(assetsDir_, "agents"), ".xml")) addFile(f);
  for (auto& f : util::listDir(util::pathJoin(assetsDir_, "common"), ".xml")) addFile(f);
  for (auto& f : util::listDir(util::pathJoin(assetsDir_, "dialogue"), ".xml")) addFile(f);
  if (record) {
    watched_ = now;
    return;
  }
  // compare with watched_
  bool changed = now.size() != watched_.size();
  if (!changed) {
    for (size_t i = 0; i < now.size(); ++i)
      if (now[i].path != watched_[i].path || now[i].mtime != watched_[i].mtime) {
        changed = true;
        break;
      }
  }
  watched_ = now;
  if (changed) requestReload();
}

void Sim::watcherLoop() {
  while (!stopWatcher_) {
    {
      std::unique_lock<std::mutex> lk(watcherMu_);
      if (watcherCv_.wait_for(lk, std::chrono::milliseconds(600), [this] { return stopWatcher_.load(); })) break;
    }
    rebuildWatched(false);
  }
}

void Sim::requestReload() { reloadFlag_.store(true); }

bool Sim::pollReload() {
  if (!reloadFlag_.exchange(false)) return false;
  std::string err;
  if (!applyReload(&err)) {
    log.error("Hot reload failed (keeping previous rules): " + err);
    return false;
  }
  return true;
}

bool Sim::loadRuleSet(RuleSet& rs, std::string& err, bool verbose) {
  if (!rs.econ.load(assetsDir_, err)) return false;
  if (!rs.jobs.load(assetsDir_, rs.econ, err)) return false;
  if (!rs.maslow.load(assetsDir_, err)) return false;
  if (!rs.family.load(assetsDir_, err)) return false;
  if (!rs.nobles.load(assetsDir_, err)) return false;
  if (!rs.contracts.load(assetsDir_, rs.econ, rs.jobs, err) || !rs.sales.load(assetsDir_, err) || !rs.villages.load(assetsDir_, rs.jobs, err)) return false;
  std::vector<std::string> warnings;
  if (!rs.dialogue.load(assetsDir_, rs.jobs, err, &warnings)) return false;
  for (auto& w : warnings) log.warn(w);
  const int J = rs.jobs.count();
  // agent programs
  std::string adir = util::pathJoin(assetsDir_, "agents");
  std::vector<std::string> files = util::listDir(adir, ".xml");
  std::unordered_map<std::string, std::shared_ptr<const goal::Program>> byJob;
  for (auto& f : files) {
    std::string fname = f.substr(f.find_last_of("/\\") + 1);
    if (fname == "common.xml") continue;
    xml::Node root;
    std::string e;
    if (!loadExpandedXml(f, root, e)) {
      err = e;
      return false;
    }
    if (root.tag == "habit") {
      if (!rs.drunks.load(root, fname, err)) return false;
      continue;
    }
    if (root.tag != "agent") continue;  // helper fragment
    auto prog = std::make_shared<goal::Program>();
    if (!goal::compileAgentXml(root, *prog, e)) {
      err = fname + ": " + e;
      return false;
    }
    if (!goal::validateAtoms(*prog, e)) {
      err = e;
      return false;
    }
    prog->source = fname;
    std::string jobId = root.attr("job", prog->id);
    byJob[jobId] = prog;
  }
  rs.progs.assign((size_t)J, nullptr);
  for (int j = 0; j < J; ++j) {
    auto it = byJob.find(rs.jobs.at(j).id);
    if (it == byJob.end() && !rs.jobs.at(j).agentProgram.empty()) it = byJob.find(rs.jobs.at(j).agentProgram);
    if (it == byJob.end()) {
      err = "no agent program for job '" + rs.jobs.at(j).id + "' (need assets/agents/<name>.xml with job=\"" +
            rs.jobs.at(j).id + "\", or agent=\"townsfolk\" in its job file)";
      return false;
    }
    rs.progs[(size_t)j] = it->second;
    if (verbose) {
      const auto& p = *it->second;
      log.info(util::fmt("  agent program %-14s rules=%d percept-rules=%d program=%d", rs.jobs.at(j).id.c_str(),
                         (int)p.rules.size(), (int)p.perceptRules.size(), (int)p.program.size()));
    }
  }
  for (auto& p : rs.progs) rs.drunkProgs.push_back(rs.drunks.on(*p));
  // knowledge of unknown external actions
  static const char* knownVerbs[] = {"go(home)", "go(work)", "go(market)", "go(guild)", "go(plaza)", "go(tavern)", "go(healer)",
                                     "go(temple)", "go(well)", "go(explore)", "eat", "drink", "buy(food)", "sleep", "rest", "work",
                                     "socialize", "visit(family)", "pray", "study", "train", "heal", "request_advance", "warm_up", "idle", "eat_out", "fill_flask", "swig"};
  auto known = [&](uint16_t atom) {
    const std::string& n = goal::name(atom);
    for (auto* k : knownVerbs)
      if (n == k) return true;
    return false;
  };
  for (int j = 0; j < J; ++j) {
    const goal::Program& p = *rs.drunkProgs[(size_t)j];  // has all of the lines of the trade as well
    auto checkRules = [&](const std::vector<goal::Rule>& rules) {
      for (auto& r : rules) {
        for (auto& a : r.thenA)
          if (a.kind == goal::ActKind::External && !known(a.atom))
            log.warn(util::fmt("%s: unknown external action '%s' (ignored at runtime)", rs.jobs.at(j).id.c_str(), goal::name(a.atom).c_str()));
        for (auto& a : r.elseA)
          if (a.kind == goal::ActKind::External && !known(a.atom))
            log.warn(util::fmt("%s: unknown external action '%s' (ignored at runtime)", rs.jobs.at(j).id.c_str(), goal::name(a.atom).c_str()));
      }
    };
    checkRules(p.rules);
    checkRules(p.program);
  }
  return true;
}

bool Sim::loadAssets(const std::string& assetsDir, std::string& err) {
  stopWatcher();
  assetsDir_ = assetsDir;
  auto rs = std::make_unique<RuleSet>();
  if (!loadRuleSet(*rs, err, true)) return false;
  econ = rs->econ;
  jobs = rs->jobs;
  maslow = rs->maslow;
  dialogue = rs->dialogue;
  families.rules = rs->family;
  nobility.rules = rs->nobles;
  programs_ = rs->progs, drunkPrograms_ = rs->drunkProgs, drunks = rs->drunks;
  contracts.rules = rs->contracts, sales.rules = rs->sales, apprentices.rules = rs->villages;
  player.goods.resize((size_t)econ.count(), 0);
  player.joined.resize((size_t)jobs.count(), 0);
  buildVariantLookup();
  if (!buildMinds(err)) return false;
  if (const char* gpu = std::getenv("TEST_GOALS_GPU"); gpu && gpu[0] == '1' && !card_)
    if (std::string why; !thinkOnCard(true, &why)) log.warn("TEST_GOALS_GPU: " + why);
  rebuildWatched(true);
  stopWatcher_ = false;
  watcher_ = std::thread([this] { watcherLoop(); });
  return true;
}

// A running world stores resource and job indices (agents, buildings, stalls, the player) and arrays
// sized by them, so a reload may change values and rules but not which resources/jobs exist or their order.
bool Sim::reloadFitsWorld(const RuleSet& rs, std::string& err) const {
  if (world.settlements.empty()) return true;
  bool same = rs.econ.count() == econ.count();
  for (int i = 0; same && i < econ.count(); ++i) same = rs.econ.def(i).id == econ.def(i).id;
  if (!same) {
    err = "resources were added, removed, renamed or reordered in economy.xml - restart the game to apply this";
    return false;
  }
  same = rs.jobs.count() == jobs.count();
  for (int i = 0; same && i < jobs.count(); ++i) same = rs.jobs.at(i).id == jobs.at(i).id;
  same = same && rs.jobs.occCount() == jobs.occCount();
  for (int i = 0; same && i < jobs.occCount(); ++i) same = rs.jobs.occ(i).id == jobs.occ(i).id;
  if (!same) {
    err = "jobs were added, removed or renamed in assets/jobs - restart the game to apply this";
    return false;
  }
  return true;
}

bool Sim::applyReload(std::string* err) {
  auto rs = std::make_unique<RuleSet>();
  std::string e;
  if (!loadRuleSet(*rs, e, false) || !reloadFitsWorld(*rs, e)) {
    if (err) *err = e;
    return false;
  }
  econ = rs->econ;
  jobs = rs->jobs;
  maslow = rs->maslow;
  dialogue = rs->dialogue;
  families.rules = rs->family;
  nobility.rules = rs->nobles;
  programs_ = rs->progs, drunkPrograms_ = rs->drunkProgs, drunks = rs->drunks;
  contracts.rules = rs->contracts, sales.rules = rs->sales, apprentices.rules = rs->villages;
  player.goods.resize((size_t)econ.count(), 0);
  buildVariantLookup();
  if (std::string why; !buildMinds(why)) log.error(why);  // goes on with the old ones
  refreshStructures();
  for (auto& a : agents) {
    giveProgram(a, false);
    if (a.wear.size() != econ.wants().size()) a.wear.assign(econ.wants().size(), Agent::kNoUse), a.made.clear();  // the list of daily wants changed
    if (a.job < jobs.count()) a.rank = std::min<uint8_t>(a.rank, (uint8_t)(jobs.at(a.job).guild.ranks.size() - 1));
  }
  if (!world.settlements.empty()) {  // trades may be done somewhere else now
    outfitters.refit(*this);
    mapWorkplaces();
    for (auto& a : agents) {
      if (!a.alive || a.boat >= 0 || a.hallDay || a.afield || jobs.at(a.job).closed || feuds.prisoner(a)) continue;
      const int was = a.workB;
      setWorkplace(a);
      if (a.loc == LOC_work && a.workB != was) a.loc = LOC_none;
    }
  }
  if (player.job >= 0 && player.job < jobs.count())
    player.rank = std::min(player.rank, (int)jobs.at(player.job).guild.ranks.size() - 1);
  reloadCount_++;
  log.info(util::fmt("Hot-reloaded %d job programs, %d jobs, %d Maslow needs from %s", (int)programs_.size(), jobs.count(),
                     (int)maslow.flat.size(), assetsDir_.c_str()));
  return true;
}

// ============================================================ lookup tables

void Sim::buildVariantLookup() {
  // verbs
  verbMap_.clear();
  struct KV {
    const char* name;
    uint8_t verb;
  };
  static const KV kVerbs[] = {
      {"go(home)", V_go_home}, {"go(work)", V_go_work}, {"go(market)", V_go_market}, {"go(guild)", V_go_guild},
      {"go(plaza)", V_go_plaza}, {"go(tavern)", V_go_tavern}, {"go(healer)", V_go_healer}, {"go(temple)", V_go_temple},
      {"go(well)", V_go_well}, {"go(explore)", V_go_explore}, {"eat", V_eat}, {"drink", V_drink}, {"buy(food)", V_buy_food},
      {"sleep", V_sleep}, {"rest", V_rest}, {"work", V_work}, {"socialize", V_socialize}, {"visit(family)", V_visit_family},
      {"pray", V_pray}, {"study", V_study}, {"train", V_train}, {"heal", V_heal}, {"request_advance", V_request_advance},
      {"warm_up", V_warm_up}, {"idle", V_idle}, {"eat_out", V_eat_out}, {"fill_flask", V_fill_flask}, {"swig", V_swig}};
  for (auto& kv : kVerbs) {
    uint16_t id = goal::find(kv.name);
    if (id != goal::kNoAtom) verbMap_[id] = kv.verb;
  }
  // goal atoms
  auto ga = [&](const char* n) { return goal::find(n); };
  gSleep_ = goal::intern("sleep");
  gRest_ = goal::intern("rest");
  gEat_ = goal::intern("eat");
  gBuyFood_ = goal::intern("buy_food");
  gDrink_ = goal::intern("drink");
  gHeal_ = goal::intern("heal");
  gWarmUp_ = goal::intern("warm_up");
  gWork_ = goal::intern("work");
  gSocialize_ = goal::intern("socialize");
  gStudy_ = goal::intern("study");
  gTrain_ = goal::intern("train");
  gAdvance_ = goal::intern("advance_guild");
  gExplore_ = goal::intern("explore");
  gEarn_ = goal::intern("earn");
  atomEarn_ = gEarn_;
  atomAdvance_ = gAdvance_;
  atomTrain_ = gTrain_;
  (void)ga;
  // percepts
  const char* pn[PA_COUNT] = {"at(home)", "at(work)", "at(market)", "at(guild)", "at(plaza)", "at(tavern)", "at(healer)",
                              "at(temple)", "at(well)", "is_night", "is_shift", "is_winter", "is_weekend", "has_work",
                              "travelling", "errand", "has_explored", "no_room(guild)", "no_room(tavern)", "no_room(temple)", "no_room(plaza)",
                              "outing(home)", "outing(tavern)", "outing(temple)", "outing(plaza)", "before_work", "drinking", "cold_home"};
  for (int i = 0; i < PA_COUNT; ++i) pa_[i] = goal::intern(pn[i]);

  // Maslow plan
  primaryGoalAtoms_.reset();
  primedGoalMask_.reset();
  mbNeeds_.clear();
  mbLevels_.clear();
  needToMb_.assign(NEED_COUNT, 0xFF);
  for (auto& lv : maslow.levels) {
    MbLevelInfo li;
    for (auto& nd : lv.needs) {
      int nid = needIdFromName(nd.id);
      if (nid < 0) {
        log.warn("maslow.xml: unknown need id '" + nd.id + "' ignored");
        continue;
      }
      MbNeed m;
      m.needId = (uint8_t)nid;
      for (size_t fi = 0; fi < maslow.flat.size(); ++fi)
        if (maslow.flat[fi].id == nd.id) m.flatIdx = (int)fi;
      if (!nd.goal.empty()) m.goal = goal::intern(nd.goal);
      if (!nd.altGoal.empty()) m.altGoal = goal::intern(nd.altGoal);
      for (auto& jg : nd.jobGoals) {
        int ji = jobs.index(jg.first);
        if (ji < 0) {
          log.warn("maslow.xml: need " + nd.id + " references unknown job '" + jg.first + "'");
          continue;
        }
        uint16_t a = goal::intern(jg.second);
        if (a == goal::kNoAtom) {
          log.warn("maslow.xml: atom table full, need " + nd.id + " job goal skipped");
          continue;
        }
        m.jobGoals.emplace_back((uint16_t)ji, a);
        primaryGoalAtoms_.set(a);
      }
      goal::assign(primaryGoalAtoms_, m.goal);
      goal::assign(primaryGoalAtoms_, m.altGoal);
      li.mbIdx.push_back((int)mbNeeds_.size());
      needToMb_[(size_t)nid] = (uint8_t)mbNeeds_.size();
      mbNeeds_.push_back(m);
    }
    if (!li.mbIdx.empty()) mbLevels_.push_back(li);
  }
  // goals derived only from the Maslow config are "primary"; instrument goals adopted by rules are not.
}

// ============================================================ world & agents

bool Sim::createWorld(const WorldParams& p, std::string* err, std::atomic<int>* progress, const WorldGenHooks* hooks) {
  if (jobs.count() == 0 || programs_.empty()) {
    if (err) *err = "assets are not loaded";
    return false;
  }
  World worldNew;
  WorldStats st;
  if (!generateWorld(p, worldNew, jobs, econ, pool, log, progress, &st, hooks)) {
    if (err) *err = "world generation failed (no settlement sites?)";
    return false;
  }
  world = std::move(worldNew);
  worldStats = st;
  refreshStructures();
  minute_ = 0;
  history_.clear();
  events_.clear();
  ticksRun_ = 0;
  simMsTotal_ = 0;
  promotionsTotal_ = 0;
  resetDayAccumulators();
  nobility.raise(*this);
  taverns.houses.clear();  // of the world before
  hunting.clear();
  spawnAgents();
  nobility.found(*this);
  feuds.found(*this);
  planning.found(*this);
  remedies.found(*this);
  debts.found(*this);
  contracts.found(*this);
  sales.found();
  apprentices.found();
  retail_.assign(world.settlements.size() * (size_t)econ.count(), 0.f);
  taverns.found(*this);
  leases.found(*this);  // now that everybody has moved in
  grudges.found();
  elders.found(*this);
  harbour.found(*this);
  gold.found(*this);
  mines.found(*this);
  woodland.found(*this);
  hunting.found(*this);
  diplomacy.reset(world.params.seed);
  tidings.clear();
  player = Player{};
  player.joined.assign((size_t)jobs.count(), 0);
  player.goods.assign((size_t)econ.count(), 0);
  startPlayer();
  pets.found(*this);
  log.info(util::fmt("World ready: %d agents across %d settlements, food stock %.0f days", (int)agents.size(),
                     (int)world.settlements.size(), (double)st.foodDays));
  return true;
}

bool Sim::regenerateWorld(const WorldParams& p, std::string* err, std::atomic<int>* progress, const WorldGenHooks* hooks) {
  return createWorld(p, err, progress, hooks);
}

void Sim::resetDayAccumulators() {
  daySold_ = dayHauled_ = dayMakerSales_ = 0;
  dayOrders_ = 0;
  dayTradeChanges_ = 0;
  dayPromotions_ = dayDeaths_ = dayRelief_ = dayMeals_ = 0;
  dayFoodProd_ = dayFoodCons_ = 0;
  dayStarted_ = true;
  for (auto& s : world.settlements) {
    s.foodProducedToday = s.foodConsumedToday = 0;
    s.reliefToday = 0;
  }
}

// Whose work is at the farmsteads.
bool Sim::onFarm(int occ) const {
  const Occupation& o = jobs.occ(occ);
  return o.at == AT_workshop && jobs.at(o.guild).id == "farm";
}

void Sim::spawnAgents() {
  agents.clear();
  shows.clear();
  tables.clear();
  foraging.clear();
  Rng rng = Rng::fromSeed(world.params.seed, 9001);
  findPitches();
  hoards.found(*this);
  mapWorkplaces();
  for (auto& s : world.settlements) {
    int sid = s.id;
    std::vector<int> homes;
    for (size_t bi = 0; bi < world.buildings.size(); ++bi) {
      const Building& b = world.buildings[bi];
      if (b.settlement != sid) continue;
      if (b.kind == BK_home) homes.push_back((int)bi);
    }
    if (homes.empty()) {
      log.warn("Settlement " + s.name + " has no homes; skipping residents");
      continue;
    }
    // candidate home slots (respecting capacity)
    std::vector<int> homeSlots, farSlots;  // in the town; and in each village as many as it has people
    for (int h : homes)
      for (int c = 0; world.buildings[(size_t)h].village < 0 && c < std::max(1, world.buildings[(size_t)h].capacity); ++c) homeSlots.push_back(h);
    for (auto& v : world.villages) {
      size_t left = v.town == sid ? (size_t)v.population : 0;
      for (int c = 0; left > 0 && c < 8; ++c)
        for (int h : homes)
          if (left > 0 && world.buildings[(size_t)h].village == v.id && c < world.buildings[(size_t)h].capacity) farSlots.push_back(h), --left;
    }
    size_t homeCursor = (size_t)(rng.next() % homeSlots.size()), farCursor = 0;
    int keepers = (int)std::count_if(world.villages.begin(), world.villages.end(), [&](const Settlement& v) { return v.town == sid; });
    for (int o = 0; o < jobs.occCount(); ++o) {
      const int j = jobs.occ(o).guild;
      const JobDef& job = jobs.at(j);
      const int workers = s.occCounts[(size_t)o];
      for (int k = 0; k < workers; ++k) {
        Agent a;
        a.id = (uint32_t)agents.size();
        a.job = (uint16_t)j;
        a.occ = (uint16_t)o;
        a.settlement = (uint8_t)sid;
        a.rng = Rng::fromSeed(world.params.seed * 31u + a.id * 131u + 7u);
        a.spriteSet = (uint8_t)(a.rng.next() % 6);
        const bool villager = onFarm(o) || (jobs.occ(o).id == "taverner" && keepers-- > 0);
        a.homeB = villager && farCursor < farSlots.size() ? farSlots[farCursor++] : homeSlots[homeCursor++ % homeSlots.size()];
        setWorkplace(a);
        a.toolWear = a.rng.f() * 0.95f;  // everyone starts part-way through the life of what they own
        a.wear.resize(econ.wants().size());
        for (size_t k = 0; k < a.wear.size(); ++k) {
          const int res = econ.wants()[k];
          const bool uses = hashFloat((int)a.id, res, world.params.seed + 77u) < econ.def(res).want;
          a.wear[k] = uses ? (uint8_t)(1 + a.rng.next() % 250u) : Agent::kNoUse;
          giveKind(a, k, kindFor(a, res, 1e30f));
          if (econ.def(res).second >= 0) a.secondHand = hashFloat((int)a.id, res, world.params.seed + 78u) < 0.4f;
        }
        // rank distribution: most are rank 0; higher ranks need skills, standing and the right structures
        const auto& ranks = job.guild.ranks;
        int rankMax = (int)ranks.size() - 1;
        int rank = 0;
        if (rankMax >= 1 && a.rng.chance(s.isCity ? 0.34f : 0.24f)) {
          int want = a.rng.chance(s.isCity ? 0.38f : 0.25f) ? 2 : 1;
          if (rankMax >= 3 && a.rng.chance(0.12f)) want = 3;
          for (int r = 1; r <= std::min(want, rankMax); ++r) {
            const RankDef& rd = ranks[(size_t)r];
            if (!rd.requiresStructure.empty() && structuresFor(sid, rd.requiresStructure) == 0) break;
            rank = r;
          }
        }
        a.rank = (uint8_t)rank;
        a.skill = std::min(100.f, std::max(ranks[(size_t)rank].skill + 4.f, 12.f + a.rng.f() * 26.f));
        a.standing = ranks[(size_t)rank].standing + std::max(0.f, a.rng.f() * 10.f - 6.f);
        a.coin = 7.f + a.rng.f() * 10.f;
        a.larder = 2.2f + a.rng.f() * 1.6f;
        a.hunger = 10.f + a.rng.f() * 25.f;
        a.fatigue = 10.f + a.rng.f() * 25.f;
        a.belonging = 46.f + a.rng.f() * 20.f;
        a.purpose = 8.f + a.rng.f() * 18.f;
        a.health = 88.f + a.rng.f() * 12.f;
        // most police walk a beat; the rest man the watch house
        a.patrolDuty = (job.id == "police") && (a.rng.f() < 0.68f);
        if (jobs.occ(o).shift == SHIFT_lamps) a.patrolDuty = true;
        a.program = (uint16_t)j;
        agents.push_back(std::move(a));
      }
    }
  }
  minds.fit(agents.size());
  for (Agent& a : agents) minds.begin(a.id, programs_[a.job]->beliefs, programs_[a.job]->goals);
  foundFamilies();
  for (Agent& a : agents) giveProgram(a, false);  // now that they are somebody
  aliveCount_ = (int)agents.size();
  startFishing();
  startFarms();
  stockWorkshops();
  cellars.found(*this);
  livestock.found(*this);
  startTeams();
  stables.found(*this);
  arms.found(*this);
  heirlooms.found(*this);
  dairy.found(*this);
  candles.found(*this);
  hearths.found(*this);
  comforts.found(*this);
  used = {};
  outfitters.found(*this);
  rustlers.found();
  thefts.found();
  expeditions.found(*this);
  shareLanterns();
  settleLanterns();
  chunkDeltas_.clear();
  size_t nChunks = (agents.size() + (size_t)chunkSize_ - 1) / (size_t)chunkSize_;
  if (nChunks == 0) nChunks = 1;
  chunkDeltas_.resize(nChunks);
  int sidN = (int)world.settlements.size();
  int R = econ.count();
  for (size_t c = 0; c < chunkDeltas_.size(); ++c) {
    ThreadDelta& d = chunkDeltas_[c];
    // agents are stored town by town, so a chunk touches one or two towns; only those are cleared and merged
    const size_t b = c * (size_t)chunkSize_, e = std::min(agents.size(), b + (size_t)chunkSize_);
    d.sid0 = b < e ? agents[b].settlement : 0;
    d.sidN = b < e ? agents[e - 1].settlement - d.sid0 + 1 : 0;
    d.stock.assign((size_t)sidN * (size_t)R, 0.f);
    d.demand.assign((size_t)sidN * (size_t)R, 0.f);
    d.supply.assign((size_t)sidN * (size_t)R, 0.f);
    d.services.assign((size_t)sidN * (size_t)R, 0.f);
    d.retail.assign((size_t)sidN * (size_t)R, 0.f);
    d.marketCoin.assign((size_t)sidN, 0.0);
    d.treasury.assign((size_t)sidN, 0.0);
    d.wagesDue.assign((size_t)sidN, 0.0);
    d.wagesPaid.assign((size_t)sidN, 0.0);
    d.foodProd.assign((size_t)sidN, 0.0);
    d.foodCons.assign((size_t)sidN, 0.0);
    d.empties.assign((size_t)sidN, 0.f);
    d.coinSpent.assign((size_t)sidN, 0.0);
    d.relief.assign((size_t)sidN, 0);
    d.deaths.assign((size_t)sidN, 0);
    d.order.assign((size_t)sidN, 0.f);
  }
  log.info(util::fmt("Spawned %d agents in %d settlements", (int)agents.size(), sidN));
}

// ============================================================ player placement

void Sim::startPlayer() {
  int sid = world.portIndex >= 0 ? world.portIndex : 0;
  if (world.settlements.empty()) return;
  const Settlement& s = world.settlements[(size_t)sid];
  player = Player{};
  player.joined.assign((size_t)jobs.count(), 0);
  player.goods.assign((size_t)econ.count(), 0);
  player.person = families.traveller(22.f);
  families.person(player.person).town = sid;
  player.settlement = sid;
  player.pos = s.isPort ? s.spawn : s.plaza;
  float yaw = std::atan2(s.center.y - player.pos.y, s.center.x - player.pos.x);
  if (s.isPort) {
    // Arrive on the harbour front: the dock nearest the town centre, looking out to sea.
    const Building* dock = nullptr;
    float bd = 1e30f;
    for (auto& b : world.buildings) {
      if (b.settlement != sid || b.structureId != "dock") continue;
      float d2 = (b.x - s.center.x) * (b.x - s.center.x) + (b.y - s.center.y) * (b.y - s.center.y);
      if (d2 < bd) { bd = d2; dock = &b; }
    }
    if (dock) {
      float fx = std::cos(dock->rot), fy = std::sin(dock->rot);
      Vec2 at{dock->doorX - fx * 2.5f, dock->doorY - fy * 2.5f};
      if (world.heightAt(at.x, at.y) > 0.7f) {
        player.pos = at;
        yaw = dock->rot;  // facing the dock and the water beyond
      }
    }
  }
  if (world.heightAt(player.pos.x, player.pos.y) < 0.7f) player.pos = s.plaza;
  player.y = world.heightAt(player.pos.x, player.pos.y);
  player.yaw = yaw;
  player.pitch = 0.f;
  player.thirdPerson = true;
  player.coin = 30;
  player.job = -1;
  if (minute_ < 8 * 60) minute_ = 8 * 60;  // a new game starts in the morning
  log.info(util::fmt("Player starts in %s at the docks (%.0f, %.0f)", s.name.c_str(), player.pos.x, player.pos.y));
}

int Sim::nearestStreetNode(const Settlement& s, float x, float y) const {
  int best = 0;
  float bd = 1e30f;
  for (size_t i = 0; i < s.streets.size(); ++i) {
    float d = (s.streets[i].p.x - x) * (s.streets[i].p.x - x) + (s.streets[i].p.y - y) * (s.streets[i].p.y - y);
    if (d < bd) {
      bd = d;
      best = (int)i;
    }
  }
  return best;
}

void Sim::updatePlayerSettlement() {
  if (const Settlement* s = world.settlementNear(player.pos.x, player.pos.y, 0.f)) player.settlement = s->id;
}

const Building* Sim::hallNearPlayer(float maxDist) const {
  const Building* best = nullptr;
  float bd = 1e9f;
  const int inside = world.insideOf(player.pos.x, player.pos.y);
  for (auto& b : world.buildings) {
    if (b.settlement != player.settlement || b.kind != BK_guildhall || b.job < 0) continue;
    const float dx = b.doorX - player.pos.x, dy = b.doorY - player.pos.y;
    const float d = inside == b.id ? 0.f : std::sqrt(dx * dx + dy * dy);
    if (d >= maxDist) continue;
    // halls face each other across a lane: the door in front of you counts before the one at your back
    const float ahead = d > 0.5f ? (dx * std::cos(player.yaw) + dy * std::sin(player.yaw)) / d : 1.f;
    const float score = d * (4.f - 3.f * ahead);
    if (score < bd) bd = score, best = &b;
  }
  return best;
}

int Sim::guildHallNearPlayer(float maxDist) const {
  const Building* b = hallNearPlayer(maxDist);
  return b ? b->job : -1;
}

// ============================================================ percepts & Maslow

float Sim::needValue(const Agent& a, uint8_t needId) const {
  auto clamp01 = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
  switch (needId) {
    case NEED_hunger: return a.hunger;
    case NEED_thirst: return a.thirst;
    case NEED_fatigue: return a.fatigue;
    case NEED_warmth: return a.warmth;
    case NEED_health: return 100.f - a.health;
    case NEED_security: {
      const JobDef& job = jobs.at(a.job);
      float rankMax = std::max(1.f, (float)(job.guild.ranks.size() - 1));
      return 100.f * (0.45f * clamp01(a.larder / 3.0f) + 0.25f * clamp01(a.coin / 12.0f) + 0.20f +
                      0.10f * clamp01((float)a.rank / rankMax));
    }
    case NEED_belonging: return a.belonging;
    case NEED_esteem: {  // fulfilment = progress up the guild ladder, measured against the next rank's bar
      const JobDef& job = jobs.at(a.job);
      int rankMax = (int)job.guild.ranks.size() - 1;
      if (rankMax <= 0) return 100.f;
      int nr = std::min((int)a.rank + 1, rankMax);
      const RankDef& rd = job.guild.ranks[(size_t)nr];
      float frac = 0.5f * std::min(1.f, a.standing / std::max(1.f, rd.standing)) + 0.5f * std::min(1.f, a.skill / std::max(1.f, rd.skill));
      return std::clamp(100.f * ((float)a.rank + frac) / (float)rankMax, 0.f, 100.f);
    }
    case NEED_purpose: return a.purpose;
    default: return 100.f;
  }
}

bool Sim::canAdvanceNPC(const Agent& a) const {
  if (a.job >= jobs.count()) return false;
  const JobDef& job = jobs.at(a.job);
  if (job.closed) return false;  // its people are appointed
  int nr = (int)a.rank + 1;
  if (nr >= (int)job.guild.ranks.size()) return false;
  const RankDef& rd = job.guild.ranks[(size_t)nr];
  if (a.standing < rd.standing || a.skill < rd.skill) return false;
  return structureReady_[(size_t)a.settlement * rankCount_ + rankFirst_[a.job] + (size_t)nr] != 0;
}

bool Sim::canEarnRank(const Agent& a) const {
  if (a.job >= jobs.count() || jobs.at(a.job).closed) return false;
  const auto& ranks = jobs.at(a.job).guild.ranks;
  const size_t next = (size_t)a.rank + 1;
  return next < ranks.size() && (a.standing < ranks[next].standing || a.skill < ranks[next].skill);
}

// Which ranks have the building they ask for, town by town. Villagers ask every minute, buildings
// hardly ever change: call this whenever the buildings or the guild ranks do.
void Sim::refreshStructures() {
  std::set<std::pair<int, std::string>> standing;
  for (auto& b : world.buildings) {
    if (b.kind == BK_home || b.kind == BK_stall || !standing.emplace(b.settlement, b.structureId).second) continue;
    if (const std::string& like = jobs.likeOf(b.structureId); !like.empty()) standing.emplace(b.settlement, like);
  }
  structuresSeen_ = world.buildings.size();
  rankFirst_.assign((size_t)jobs.count(), 0);
  rankCount_ = 0;
  for (int j = 0; j < jobs.count(); ++j) rankFirst_[(size_t)j] = rankCount_, rankCount_ += jobs.at(j).guild.ranks.size();
  structureReady_.assign(world.settlements.size() * rankCount_, 0);
  for (size_t s = 0; s < world.settlements.size(); ++s)
    for (int j = 0; j < jobs.count(); ++j) {
      const auto& ranks = jobs.at(j).guild.ranks;
      for (size_t r = 0; r < ranks.size(); ++r)
        structureReady_[s * rankCount_ + rankFirst_[(size_t)j] + r] =
            ranks[r].requiresStructure.empty() || standing.count({(int)s, ranks[r].requiresStructure}) > 0;
    }
}

void Sim::fillPercepts(const Agent& a, int hour, bool isNight, bool isShift, int day) {
  uint32_t bits[goal::MAX_ATOMS / 32];
  std::fill(bits, bits + minds.tables.words, 0u);
  struct { float num[MN_Count]; } p;
  p.num[goal::N_hunger] = a.hunger;
  p.num[goal::N_thirst] = a.thirst;
  p.num[goal::N_fatigue] = a.fatigue;
  p.num[goal::N_health] = a.health;
  p.num[goal::N_warmth] = a.warmth;
  p.num[goal::N_coin] = a.coin;
  p.num[goal::N_larder] = a.larder;
  p.num[goal::N_skill] = a.skill;
  p.num[goal::N_standing] = a.standing;
  p.num[goal::N_rank] = (float)a.rank;
  p.num[goal::N_maxrank] = (float)(jobs.at(a.job).guild.ranks.size() - 1);
  p.num[goal::N_hour] = (float)hour + (float)(minute_ % 60) / 60.f;
  p.num[goal::N_day] = (float)day;
  p.num[goal::N_townfood] = townFood_[a.settlement];
  p.num[goal::N_foodprice] = breadPrice_[a.settlement];
  p.num[goal::N_drunk] = a.drunk;
  p.num[goal::N_flask] = (float)a.flask;
  p.num[MN_sickness] = needValue(a, NEED_health);
  p.num[MN_security] = needValue(a, NEED_security);
  p.num[MN_belonging] = a.belonging;
  p.num[MN_esteem] = needValue(a, NEED_esteem);
  p.num[MN_purpose] = a.purpose;
  auto set = [&](PAtom pa, bool on) {
    if (on) bits[pa_[pa] / 32] |= 1u << (pa_[pa] % 32);
  };
  set(PA_at_home, a.loc == LOC_home);
  set(PA_at_work, a.loc == LOC_work);
  // The market stalls stand on the plaza: standing on the plaza means standing at the market.
  set(PA_at_market, a.loc == LOC_market || a.loc == LOC_plaza);
  set(PA_at_guild, a.loc == LOC_guild);
  set(PA_at_plaza, a.loc == LOC_plaza || a.loc == LOC_market);
  set(PA_at_tavern, a.loc == LOC_tavern);
  set(PA_at_healer, a.loc == LOC_healer);
  set(PA_at_temple, a.loc == LOC_temple);
  set(PA_at_well, a.loc == LOC_well);
  set(PA_is_night, isNight);
  // Commuters set off a little before the shift starts so they arrive on time (and fill the streets).
  set(PA_is_shift, isShift || onDuty(a, ((minute_ + 35) / 60) % 24));
  set(PA_is_winter, season() == 3);
  set(PA_is_weekend, day % 7 >= 5);
  set(PA_has_work, true);
  set(PA_travelling, a.travelPhase != 0);
  set(PA_has_explored, minute_ < a.exploreCooldownUntil);
  for (int v = 0; v < VN_COUNT; ++v) set((PAtom)(PA_no_room_guild + v), minute_ < a.noRoomUntil[v]);
  if (!isShift && !isNight) {
    const uint8_t to = outing(a, hour);
    set(to == LOC_tavern ? PA_outing_tavern : (to == LOC_temple ? PA_outing_temple : (to == LOC_plaza ? PA_outing_plaza : PA_outing_home)), true);
  }
  set(PA_drinking, a.drink >= 0);
  set(PA_before_work, a.alcoholic && !isShift && (inShift(a, (hour + 1) % 24) || inShift(a, (hour + 2) % 24)));
  const bool cold = coldAtHome(a);
  set(PA_cold_home, cold);
  // time to see what the market has: the tool of the trade is worn out, there is no fire, or it has been a couple of days
  set(PA_errand, !isShift && !isNight && a.lastShopDay != day && ((a.toolWear >= 1.f && jobs.occ(a.occ).tool >= 0) || cold || day - a.lastShopDay >= 2));
  const bool remembers = !card_;  // and has decided then
  (minds.*(remembers ? &Minds::consider : &Minds::notice))(a.id, bits, p.num, a.program | (canEarnRank(a) ? Minds::kCanEarn : 0u) | (canAdvanceNPC(a) ? Minds::kCanRise : 0u));
}

// Nothing left to burn, in winter.
bool Sim::coldAtHome(const Agent& a) const { return season() == 3 && !hearths.lit(a.homeB); }

// Whoever is unwell at home takes a dose of the potion they have bought, a quarter of the flask, or in a bad way their elixir.
void Sim::treat(Agent& a, ThreadDelta& td, int32_t m) const {
  constexpr int kBetween = 12 * 60;          // minutes
  constexpr float kIll = 70.f, kDying = 30.f;
  constexpr uint8_t kDose = 62;              // of Agent::wear
  if (a.health >= kIll || a.loc != LOC_home || a.moving || m - a.dosedAt < kBetween) return;
  auto have = [&](int k) { return owns(a, k); };
  auto wantsNew = [&](int res) { a.runOut = (int16_t)res; };  // counted in act()
  if (const int k = econ.wantIndex(econ.elixirs); a.health < kDying && have(k)) {
    a.wear[(size_t)k] = 0, a.health = std::min(100.f, a.health + 60.f), a.dosedAt = m;
    wantsNew(econ.elixirs), ++td.used.elixirs;
  } else if (const int p = econ.wantIndex(econ.potions); have(p)) {
    uint8_t& left = a.wear[(size_t)p];
    a.health = std::min(100.f, a.health + 20.f * (float)std::min(left, kDose) / (float)kDose), a.dosedAt = m;
    left = (uint8_t)(left - std::min(left, kDose));
    if (left == 0) wantsNew(econ.potions);
    ++td.used.atHome;
  }
}

// Free time is spent an hour and a half here and an hour and a half there. Everybody has their own hours for moving on.
uint8_t Sim::outing(const Agent& a, int hour) const {
  constexpr int kStay = 90;
  if (hour < 9 || (!onCall(a, hour) && inShift(a, (hour + 1) % 24))) return LOC_home;  // no going out before work
  const int part = (minute_ + (int)(hash64(a.id * 41u) % (uint64_t)kStay)) / kStay;
  const float u = hashFloat((int)a.id, part, 6203);
  uint8_t to = LOC_home;
  uint8_t venue = VN_COUNT;
  if (u < 0.28f) to = LOC_tavern, venue = VN_tavern;
  else if (u < 0.52f && season() != 3) to = LOC_plaza, venue = VN_square;
  else if (u >= 0.52f && u < 0.66f) to = LOC_temple, venue = VN_temple;
  return venue != VN_COUNT && minute_ < a.noRoomUntil[venue] ? (uint8_t)LOC_home : to;
}

bool Sim::inShift(const Agent& a, int hour) const {
  if (const Task* t = taskOf(a))
    if (t->fromHour >= 0) return hour >= t->fromHour && hour < t->toHour;
  switch (jobs.occ(a.occ).shift) {
    case SHIFT_rota: {  // the watch never sleeps: three shifts round the clock
      static const int starts[3] = {6, 14, 22};
      int g = (int)(hash64((uint64_t)a.id * 2654435761u + 7u) % 3);
      return ((hour - starts[g] + 24) % 24) < 8;
    }
    case SHIFT_early: return hour >= 5 && hour < 13;
    case SHIFT_late: return hour >= 13 && hour < 21;
    case SHIFT_night: return hour >= 19 || hour < 3;
    case SHIFT_tavern: return hour >= 14;  // until the last guest has gone
    case SHIFT_lamps: return (hour >= 17 && hour < 23) || (hour >= 4 && hour < 10);
    default: break;
  }
  if (hour >= 17 && hour < outfitters.rules.lanternUntil && outfitters.staysLate(*this, a)) return true;
  if (jobs.at(a.job).roams) return hour >= 9 && hour < 17;
  return hour >= 8 && hour < 16;
}

void Sim::giveProgram(Agent& a, bool afresh) {
  if (a.job >= programs_.size()) return;
  const Person& p = families.person(a.person);
  const bool was = a.alcoholic;
  a.alcoholic = drunks.has(p, p.id == kNoPerson ? 0.f : families.age(p.id), world.params.seed);
  a.program = (uint16_t)(a.job + (a.alcoholic ? programs_.size() : 0));
  const goal::Program& own = *(a.alcoholic ? drunkPrograms_ : programs_)[a.job];
  if (afresh) minds.begin(a.id, own.beliefs, own.goals);
  else if (was != a.alcoholic) minds.adopt(a.id, drunks.extra.goals, a.alcoholic);
}

// All programs and the needs as the tables that minds work with.
bool Sim::buildMinds(std::string& err) {
  std::vector<const goal::Program*> all;
  for (auto* v : {&programs_, &drunkPrograms_})
    for (auto& p : *v) all.push_back(p.get());
  static const uint8_t measure[NEED_COUNT] = {goal::N_hunger, goal::N_thirst, goal::N_fatigue, goal::N_warmth, MN_sickness, MN_security, MN_belonging, MN_esteem, MN_purpose};
  std::vector<ThinkTables::Need> needs;
  for (size_t l = 0; l < mbLevels_.size(); ++l)
    for (int mi : mbLevels_[l].mbIdx) {
      const MbNeed& m = mbNeeds_[(size_t)mi];
      const NeedDef& d = maslow.flat[(size_t)m.flatIdx];
      ThinkTables::Need n;
      n.level = (int)l, n.deficit = d.deficit, n.num = measure[m.needId];
      n.needsRank = m.needId == NEED_esteem;  // nothing left to train for: ready for the next rank, or there is none
      n.goal = m.goal, n.alt = m.altGoal, n.threshold = d.threshold, n.satisfied = d.satisfied, n.jobGoals = m.jobGoals;
      needs.push_back(std::move(n));
    }
  ThinkTables made;
  if (!made.build(all, needs, programs_.size())) {
    err = "the agent programs have too many conditions";
    return false;
  }
  minds.tables = std::move(made);
  minds.fit(agents.size());
  return true;
}

// ============================================================ per-agent tick

void Sim::notice(Agent& a, ThreadDelta& td, int32_t m, int hour, bool isNight, bool isShift, int day) {
  const float dm = 1.0f;
  a.minuteOf = MI_none, a.runOut = -1;
  minds.rest(a.id);
  const bool lodging = a.lodgesB >= 0 && a.fetching && a.loc == LOC_errand && a.locBuilding == a.lodgesB;  // an apprentice at the master's
  const bool asleep = a.activity == ACT_sleep && (a.loc == LOC_home || lodging);
  if (a.bought >= 0 && a.loc == LOC_home && !a.moving) a.bought = -1;  // put away

  // ---------- 1. needs (physiological state)
  a.hunger += dm * (100.f / (econ.hungerHours * 60.f)) * (asleep ? 0.55f : 1.f);
  a.thirst += dm * (100.f / (econ.thirstHours * 60.f)) * (asleep ? 0.6f : 1.f);
  if (asleep) a.fatigue -= dm * (100.f / (econ.sleepHours * 60.f)) * 1.3f;
  else if (a.activity == ACT_rest && a.loc == LOC_home) a.fatigue -= dm * 0.5f;
  else a.fatigue += dm * (100.f / (econ.fatigueHours * 60.f)) * (isShift && a.loc == LOC_work ? 1.15f : 1.f);
  bool indoors = a.loc == LOC_home || lodging || a.loc == LOC_tavern || (a.loc == LOC_work && a.activity == ACT_work);
  bool cold = isNight || season() == 3;
  const bool chilled = a.loc == LOC_home && coldAtHome(a);  // the blankets keep the worst of it off
  if (chilled) a.warmth = std::max(a.warmth, std::min(85.f, a.warmth + dm * 0.12f));
  else if (indoors) a.warmth -= dm * (a.loc == LOC_home && season() == 3 && !hearths.sound(a.homeB) ? 0.25f : 0.6f);  // the wind comes through the walls
  else if (cold) a.warmth += dm * 0.14f * (season() == 3 ? 1.5f : 1.f);
  else a.warmth -= dm * 0.2f;
  if (a.hunger >= 96.f) a.health -= dm * 0.03f;
  if (a.warmth >= 92.f) a.health -= dm * 0.015f;
  if (chilled && a.warmth >= 70.f && a.health > 25.f) a.health -= dm * 0.05f * spared(a);  // a fever, but nobody dies of a cold bed alone
  if (a.hunger < 70.f && a.fatigue < 80.f && a.warmth < 70.f && a.health < 100.f) {
    const int k = econ.wantIndex(econ.care);  // with a doctor to look after them they mend sooner
    const bool cared = k >= 0 && (size_t)k < a.wear.size() && a.wear[(size_t)k] != Agent::kNoUse && a.wear[(size_t)k] > 0;
    a.health += dm * (cared ? 0.05f : 0.03f);
  }
  treat(a, td, m);
  a.drunk = std::max(0.f, a.drunk - dm * taverns.rules.soberUp);
  a.belonging -= dm * 0.016f;
  a.belonging += dm * 0.004f;  // guild & family ties
  a.purpose -= dm * 0.008f;
  a.hunger = std::clamp(a.hunger, 0.f, 100.f);
  a.thirst = std::clamp(a.thirst, 0.f, 100.f);
  a.fatigue = std::clamp(a.fatigue, 0.f, 100.f);
  a.warmth = std::clamp(a.warmth, 0.f, 100.f);
  a.health = std::clamp(a.health, 0.f, 100.f);
  a.belonging = std::clamp(a.belonging, 0.f, 100.f);
  a.purpose = std::clamp(a.purpose, 0.f, 100.f);
  if (a.health <= 0.f) {
    die(a, td);
    return;
  }

  // In the crowd round a performer whatever they were about to do waits. Sim::shows lets them go.
  if (a.seated && a.listening >= 0) {
    a.activity = ACT_listen;
    a.belonging = std::min(100.f, a.belonging + 0.8f);
    a.purpose = std::min(100.f, a.purpose + 0.05f);
    a.minuteOf = MI_listens;
    return;
  }

  // A visit to the guild hall lasts two hours at most, once a day: others are waiting for the place.
  if (a.loc == LOC_guild && !a.moving && m - a.arrivedAt >= 120 && a.noRoomUntil[VN_guild] <= m)
    a.noRoomUntil[VN_guild] = (m / kMinutesPerDay + 1) * kMinutesPerDay + 5 * 60;

  // ---------- 2. percepts
  fillPercepts(a, hour, isNight, isShift, day);
  a.minuteOf = MI_acts;
}

// Between the two comes Minds::think: goals derived from Maslow's hierarchy, then percept rules -> rules -> program.

// Sums over many villagers depend on the order they are added in, and it must not matter whether all notice before
// the first one acts. So whatever goes into `td` as a fraction goes there from here.
void Sim::act(Agent& a, ThreadDelta& td, int32_t m, int hour, bool isShift) {
  if (a.runOut >= 0) td.demand[(size_t)a.settlement * (size_t)econ.count() + (size_t)a.runOut] += 1.f;
  if (a.minuteOf == MI_listens && onCall(a, hour)) onCallWage(a, td);
  if (a.minuteOf != MI_acts) return;

  // ---------- 5. timed activity bookkeeping
  if (a.activity == ACT_sleep && !minds.wants(a.id, gSleep_)) {  // goal dropped (woken): stop sleeping
    a.activity = ACT_idle;
    a.busyUntil = 0;
  }
  if (a.travelPhase == 1 && a.activity == ACT_explore && a.busyUntil <= m) {
    // finished visiting the far town: head home
    startTravel(a, a.settlement);
  }
  bool busy = a.busyUntil > m;
  if (!busy) {
    if (a.activity != ACT_idle && a.activity != ACT_walk) a.activity = ACT_idle;
    if (a.travelPhase == 0 && !a.fetching) {
      for (size_t k = 0, n = minds.actCount(a.id); k < n; ++k) {
        auto it = verbMap_.find(minds.act(a.id, k));
        if (it == verbMap_.end()) continue;
        execVerb(a, it->second, td, m, isShift);
      }
    }
  }

  if (onCall(a, hour)) onCallWage(a, td);

  // ---------- 6. movement (paused while chatting to an acquaintance in the street)
  if (a.moving) {
    if (a.chatUntil > m) {
      a.yaw = a.chatYaw;
      a.activity = ACT_social;
    } else {
      if (a.activity == ACT_social) a.activity = ACT_walk;
      advanceMovement(a, td, m);
    }
  }

  // ---------- 7. the beat: patrolling officers walk the streets all shift
  if (a.patrolDuty) {
    if (isShift && jobs.occ(a.occ).shift == SHIFT_lamps) {
      lampRound(a, td, m);
    } else if (isShift && !a.fetching) {
      policePatrolTick(a, td, m);
      if (!a.moving && a.chatUntil <= m && a.travelPhase == 0) startPatrolLeg(a);
    }
  }

  if (a.listening >= 0 && a.activity == ACT_social) a.activity = ACT_listen;  // a guest of the tavern where somebody plays

  // ---------- 8. indoors: be in the room that suits what one is doing
  placeIndoors(a);
}

int Sim::floorOf(const Agent& a) const {
  if (a.room < 0 || a.locBuilding < 0) return 0;
  const Building& b = world.buildings[(size_t)a.locBuilding];
  return a.room < (int)b.rooms.size() ? b.rooms[(size_t)a.room].floor : 0;
}

int Sim::roomFor(const Agent& a, const Building& b) const {
  // one of the building's rooms of the first type it has; people spread over several of a kind
  auto pick = [&](std::initializer_list<uint8_t> types, uint32_t key) {
    for (uint8_t t : types) {
      int n = 0, seen = 0;
      for (auto& r : b.rooms) n += r.type == t;
      if (n == 0) continue;
      const int k = (int)(hash64(key) % (uint64_t)n);
      for (size_t i = 0; i < b.rooms.size(); ++i)
        if (b.rooms[i].type == t && seen++ == k) return (int)i;
    }
    return 0;
  };
  const Occupation& oc = jobs.occ(a.occ);
  const bool own = a.locBuilding == a.homeB || (a.locBuilding == a.lodgesB && a.loc == LOC_errand);
  if (a.deskUntil > minute_) {  // all of them where the writer sits: before the altar, or at the desk
    for (size_t i = 0; i < b.rooms.size(); ++i)
      if (b.rooms[i].type == RM_nave) return (int)i;
    for (auto& f : b.furniture)
      if (f.type == FU_desk) return f.room;
    return pick({RM_office, RM_council, RM_hall}, a.deskWith);
  }
  if (a.pries >= 0 && a.loc == LOC_errand && a.pries < (int)b.rooms.size()) return a.pries;
  if (a.tendUntil > minute_ && a.tendRoom >= 0 && a.tendRoom < (int)b.rooms.size()) return a.tendRoom;
  if (a.calledOn > minute_) return 0;  // at the door, with a debt collector
  if ((oc.performs != PF_none || oc.tavern != TR_none) && a.loc == LOC_work && a.workAt == AT_tavern) return 0;  // where the guests are
  if (a.activity == ACT_sleep) {
    if (own) {  // everyone has a bed of their own or shares one
      int bed = bedOf(a, b);
      if (bed >= 0) return b.furniture[(size_t)bed].room;
    }
    return pick({RM_chamber, RM_dormitory, RM_ward, RM_hall}, a.id);
  }
  const uint32_t hourKey = a.id * 977u + (uint32_t)(minute_ / 60);
  if (a.loc == LOC_work && !own) {
    if (a.hallDay) return pick({hashFloat((int)hourKey, 9, 5501) < 0.4f ? RM_council : RM_office, RM_hall}, a.id);
    if (a.workAt == AT_patients) return pick({RM_chamber, RM_hall}, (uint32_t)a.workB);
    if (a.workAt == AT_household) return pick({hashFloat((int)hourKey, 9, 5501) < 0.5f ? RM_kitchen : RM_hall, RM_hall}, a.id);
    auto is = [&](const char* w) { return oc.id.find(w) != std::string::npos; };
    if (const Task* t = taskOf(a); t && t->step == LS_thresh) return pick({RM_store, RM_hall}, a.id);
    if (is("cook") || is("baker") || is("scullion")) return pick({RM_kitchen, RM_workroom, RM_hall}, a.id);
    if (is("clerk") || is("notary") || is("scriv") || is("steward")) return pick({RM_office, RM_council, RM_hall}, a.id);
    if (a.rank >= 2) return pick({RM_office, RM_council, RM_workroom, RM_hall}, a.id);
    const float u = hashFloat((int)hourKey, 3, 5501);  // mostly at the bench, now and then fetching from the store
    if (u < 0.14f) return pick({RM_store, RM_kitchen, RM_workroom}, hourKey);
    return pick({RM_workroom, RM_shop, RM_taproom, RM_nave, RM_ward, RM_hall, RM_office}, a.id);
  }
  if (a.loc == LOC_healer) return pick({RM_ward, RM_shop}, a.id);
  if (own) {
    if (a.loc == LOC_work) {
      if (const int g = town::gearType(oc.gear); g >= 0)  // beside the still, the oven or the loom
        for (auto& f : b.furniture)
          if (f.type == g) return f.room;
      return pick({RM_workroom, RM_shop, RM_hall}, a.id);
    }
    if (a.activity == ACT_eat) return pick({RM_hall, RM_kitchen}, a.id);
    const float u = hashFloat((int)hourKey, 5, 5501);
    if (u < 0.3f) return pick({RM_kitchen, RM_hall}, a.id);
    if (u < 0.4f) return pick({RM_chamber, RM_hall}, hourKey);
    return pick({RM_hall, RM_shop, RM_workroom, RM_kitchen}, a.id);
  }
  if (a.loc == LOC_guild && a.rank >= 2) return pick({RM_council, RM_hall}, a.id);
  return 0;
}

int Sim::bedOf(const Agent& a, const Building& b) const {
  int beds = 0;
  for (auto& f : b.furniture) beds += f.type == FU_bed;
  if (beds == 0) return -1;
  int k = a.homeSlot % beds;
  for (size_t i = 0; i < b.furniture.size(); ++i)
    if (b.furniture[i].type == FU_bed && k-- == 0) return (int)i;
  return -1;
}

Vec2 Sim::seatAt(const Agent& a, const Building& b, int room) const {
  const Room& r = b.rooms[(size_t)room];
  const Furniture* at = nullptr;
  for (uint8_t type : {FU_desk, FU_altar, FU_table})
    for (auto& f : b.furniture)
      if (!at && f.room == room && f.type == type) at = &f;
  if (at) {
    // the free places round it: the writer has the first, and the next go to those right across from there
    std::vector<Vec2> free;
    const float du = at->w * 0.5f + 0.5f, dv = at->d * 0.5f + 0.5f;
    for (const Vec2& o : {Vec2{0, -dv}, Vec2{0, dv}, Vec2{-du, 0}, Vec2{du, 0}, Vec2{-0.75f, dv}, Vec2{0.75f, dv}, Vec2{-0.75f, -dv}, Vec2{0.75f, -dv}, Vec2{0, dv + 0.8f}, Vec2{0, -dv - 0.8f}, Vec2{-du - 0.8f, 0}, Vec2{du + 0.8f, 0}}) {
      const Vec2 l{at->u + o.x, at->v + o.y};
      if (l.x > r.u0 + 0.3f && l.x < r.u1 - 0.3f && l.y > r.v0 + 0.3f && l.y < r.v1 - 0.3f && !b.stairs.holds(l) && !blockedInside(b, l, 0.25f, true, r.floor)) free.push_back(l);
    }
    if (!free.empty()) {
      const Vec2 first = free[0];
      std::stable_sort(free.begin() + 1, free.end(), [&](const Vec2& p, const Vec2& q) {
        auto off = [&](const Vec2& l) { return std::fabs(dist(l, first) - 1.6f); };  // near enough to talk
        return off(p) < off(q);
      });
      if (a.deskSeat < free.size()) return b.toWorld(free[a.deskSeat].x, free[a.deskSeat].y);
    }
  }
  return world.roomSpot(b, room, a.id * 31u + (uint32_t)room);
}

void Sim::placeIndoors(Agent& a) {
  if (a.moving || a.locBuilding < 0 || a.locBuilding >= (int)world.buildings.size() || a.loc == LOC_plaza || a.loc == LOC_market) return;
  const Building& b = world.buildings[(size_t)a.locBuilding];
  if (b.rooms.empty()) return;
  const int room = roomFor(a, b);
  const int bed = a.activity == ACT_sleep && (a.locBuilding == a.homeB || (a.locBuilding == a.lodgesB && a.loc == LOC_errand)) ? bedOf(a, b) : -1;
  const bool lying = bed >= 0;
  if (room == a.room && lying == a.lying) return;
  a.room = (int8_t)room;
  a.lying = lying;
  Vec2 p = a.deskUntil > minute_ ? seatAt(a, b, room) : world.roomSpot(b, room, a.id * 31u + (uint32_t)room);
  if (lying) {
    const Furniture& f = b.furniture[(size_t)bed];
    int beds = 0;
    for (auto& g : b.furniture) beds += g.type == FU_bed;
    const Room& r = b.rooms[f.room];
    const float head = f.v < (r.v0 + r.v1) * 0.5f ? -1.f : 1.f;  // the pillow is by the wall
    p = b.toWorld(f.u + (a.homeSlot < beds ? -0.28f : (a.homeSlot < beds * 2 ? 0.28f : 0.f)), f.v + head * (f.d * 0.5f - 0.32f));
  }
  a.x = p.x;
  a.y = p.y;
}

void Sim::die(Agent& a, ThreadDelta& td) {
  a.alive = false;
  a.fate = DC_hardship;
  a.moving = false;
  td.deaths[a.settlement]++;
  aliveCount_.fetch_sub(1);
  world.settlements[a.settlement].deaths++;
}

void Sim::killAgent(Agent& a) {
  if (!a.alive) return;
  a.alive = false;
  a.fate = DC_violence;
  a.moving = false;
  ++dayDeaths_;
  aliveCount_.fetch_sub(1);
  world.settlements[a.settlement].deaths++;
}

void Sim::entomb(Agent& a) {
  a.spell = Agent::Entombed;
  a.moving = false;
  a.path.clear();
  a.pathIdx = 0;
  a.moveTo = LOC_none;
  a.travelDest = -1, a.travelPhase = 0;
  a.chatUntil = 0, a.chatWith = 0;
  a.loc = LOC_home, a.locBuilding = a.homeB, a.room = -1;
  a.activity = ACT_sleep;
  if (a.homeB < 0) return;
  a.x = world.buildings[(size_t)a.homeB].doorX, a.y = world.buildings[(size_t)a.homeB].doorY;
  placeIndoors(a);
}

bool Sim::tryPromoteNPC(Agent& a, ThreadDelta& td) {
  if (!canAdvanceNPC(a)) return false;
  a.rank++;
  minds.setGoal(a.id, gAdvance_, false);
  td.promotions++;
  return true;
}

// ============================================================ actions

namespace {
constexpr float kBreadFirst = 0.8f;  // of its price, by which people judge what they eat every day
constexpr float kDearestMeal = 3.f;  // coins that a tavern pays for what it puts on the table
}  // namespace

void Sim::doEat(Agent& a, ThreadDelta& td, int32_t m) {
  const int sid = a.settlement;
  const int R = econ.count();
  const int base = sid * R;
  const Task* out = a.loc == LOC_work ? taskOf(a) : nullptr;
  const bool packed = out && out->trip && outfitters.eatsFromPack(*this, a);
  if (packed || a.larder >= econ.mealFoodUnits) {
    if (!packed) a.larder -= econ.mealFoodUnits;
    const bool home = a.loc == LOC_home, fire = home && hearths.lit(a.homeB);
    if (home) (fire ? td.hot : td.cold)++, a.cooked = (uint8_t)std::min(250, a.cooked + fire);
    a.hunger = std::max(0.f, a.hunger - econ.hungerPerMeal * (home && !fire ? Hearths::kColdMeal : 1.f));
    a.mealsToday++;
    a.busyUntil = m + 12;
    a.activity = ACT_eat;
    td.meals++;
    td.foodCons[sid] += econ.mealFoodUnits;
    return;
  }
  // An empty larder and no coin: whoever grows, catches or butchers food eats what they have not sold.
  for (auto& w : a.store) {
    const ResourceDef& rd = econ.def(w.res);
    if (!rd.food || w.qty * rd.nutrition < econ.mealFoodUnits) continue;
    w.qty -= econ.mealFoodUnits / rd.nutrition;
    a.hunger = std::max(0.f, a.hunger - econ.hungerPerMeal);
    a.mealsToday++;
    a.busyUntil = m + 12;
    a.activity = ACT_eat;
    td.meals++;
    td.foodCons[sid] += econ.mealFoodUnits;
    return;
  }
  // Destitute: the town provides poor relief from the market if any food is left.
  for (int f : econ.foods()) {
    const ResourceDef& rd = econ.def(f);
    float avail = snapshot_[(size_t)base + f] + td.stock[(size_t)base + f];
    if (avail * rd.nutrition >= econ.mealFoodUnits) {
      float qty = econ.mealFoodUnits / rd.nutrition;
      td.stock[(size_t)base + f] -= qty, td.retail[(size_t)base + f] += qty;
      td.treasury[sid] -= (double)qty * priceOf(sid, f);
      td.marketCoin[sid] += (double)qty * priceOf(sid, f);
      td.relief[sid] += 1;
      a.hunger = std::max(0.f, a.hunger - econ.hungerPerMeal * 0.8f);
      a.mealsToday++;
      a.busyUntil = m + 12;
      a.activity = ACT_eat;
      td.meals++;
      td.foodCons[sid] += qty * rd.nutrition;
      break;
    }
  }
}

// The foods somebody would buy, cheapest first at today's prices, seasoned by what they feel like in these few days. Returns how many.
// Corn from the granary comes last: it makes a pottage, for the days when there is no bread.
int Sim::foodsByPrice(const Agent& a, std::array<int, 16>& order, bool cooked) const {
  float cost[16];
  const std::vector<int>& foods = cooked ? econ.dishes() : econ.foods();
  const int nf = std::min<int>((int)order.size(), (int)foods.size());
  for (int i = 0; i < nf; ++i) {
    const int f = foods[(size_t)i];
    const ResourceDef& rd = econ.def(f);
    order[(size_t)i] = i;
    cost[i] = (rd.raw ? 1000.f : rd.assize ? kBreadFirst : 1.f) * priceOf(a.settlement, f) / rd.foodValue() * (0.5f + 1.0f * hashFloat((int)a.id, f, 4711u + (uint32_t)(day() / 3)));
  }
  std::sort(order.begin(), order.begin() + nf, [&](int x, int y) { return cost[x] < cost[y]; });
  for (int i = 0; i < nf; ++i) order[(size_t)i] = foods[(size_t)order[(size_t)i]];
  return nf;
}

void Sim::doBuyFood(Agent& a, ThreadDelta& td) {
  doShop(a, td);  // while at the market, see to everything else that has run out
  if (a.larder >= econ.larderCap - 0.05f) return;
  const int sid = a.settlement;
  const int R = econ.count();
  const int base = sid * R;
  float need = std::max(0.f, std::min(econ.buyTarget, econ.larderCap) - a.larder);  // top the larder up to buyTarget
  float coin = a.coin - econ.reliefReserve;
  const float need0 = need;
  std::array<int, 16> order;
  const int nf = foodsByPrice(a, order);
  for (int i = 0; i < nf; ++i) {
    const int f = order[(size_t)i];
    if (need <= 1e-3f || coin <= 1e-3f) break;
    const ResourceDef& rd = econ.def(f);
    float pricePerUnit = priceOf(sid, f) / rd.nutrition;  // coins per food unit
    float avail = std::max(0.f, snapshot_[(size_t)base + f] + td.stock[(size_t)base + f]);
    if (avail <= 1e-4f) continue;
    float v = std::min(need, std::min(avail * rd.nutrition, coin / pricePerUnit));
    if (v <= 1e-3f) continue;
    float qty = v / rd.nutrition;
    td.stock[(size_t)base + f] -= qty, td.retail[(size_t)base + f] += qty;
    td.demand[(size_t)base + f] += qty;
    float cost = v * pricePerUnit;
    td.marketCoin[sid] += cost;
    td.coinSpent[sid] += cost;
    a.coin -= cost;
    coin = a.coin - econ.reliefReserve;
    a.larder += v;
    need -= v;
    if (a.bought < 0) a.bought = (int16_t)f;
  }
  // Browsing the stalls for a few minutes after buying keeps the market square busy.
  if (need < need0 - 1e-3f) a.busyUntil = minute_ + 4 + (int32_t)(hash64(a.id * 131u + (uint64_t)minute_ * 7u) % 6u);
}

float Sim::toSpare(const Agent& a) const { return (a.coin - 5.f - 2.f * materialsCost(a)) * 0.7f; }  // food money, and what the next materials cost

int Sim::toMend(const Agent& a) const {
  constexpr float kWorn = 0.5f;  // of its life left, above which nobody thinks of it
  int best = kNoMend;
  float most = econ.repairs >= 0 ? priceOf(a.settlement, econ.repairs) : 1e30f;  // it has to be worth more than it costs
  const std::vector<int>& wants = econ.wants();
  for (size_t k = 0; k < wants.size() && k < a.wear.size(); ++k) {
    const ResourceDef& rd = econ.def(wants[k]);
    if (rd.mend <= 0 || a.wear[k] == 0 || a.wear[k] == Agent::kNoUse || (float)a.wear[k] > kWorn * 250.f || (k < a.mended.size() && a.mended[k])) continue;
    if ((rd.second >= 0 && a.secondHand) || Arms::duty(*this, a, (int)k)) continue;  // mended before they had it; or the town's
    if (const float saves = rd.mend * priceOf(a.settlement, ownKind(a, k)); saves > most) most = saves, best = (int)k;
  }
  if (const int tool = jobs.occ(a.occ).tool; tool >= 0 && !a.toolMended && a.toolWear >= 1.f - kWorn && a.toolWear < 1.f)
    if (const float saves = econ.def(tool).mend * priceOf(a.settlement, tool); saves > most) best = kTool;
  return best;
}

void Sim::mend(Agent& a, int what) const {
  if (what == kTool) {
    a.toolWear = std::max(0.f, a.toolWear - econ.def(jobs.occ(a.occ).tool).mend);
    a.toolMended = true;
  } else if (what >= 0) {
    const size_t k = (size_t)what;
    if (a.mended.size() != a.wear.size()) a.mended.resize(a.wear.size(), 0);
    a.wear[k] = (uint8_t)std::clamp((int)std::lround((float)a.wear[k] + 250.f * econ.def(econ.wants()[k]).mend), 1, 250);
    a.mended[k] = 1;
  }
}

// Replaces worn-out belongings, used-up services and a broken tool from the town market, as far as the purse allows.
void Sim::doShop(Agent& a, ThreadDelta& td) {
  const int day = minute_ / kMinutesPerDay;
  if (a.lastShopDay == day) return;
  a.lastShopDay = day;
  const int sid = a.settlement;
  const size_t base = (size_t)sid * (size_t)econ.count();
  auto buy = [&](int res, float budget) {
    const float price = priceOf(sid, res);
    if (price > budget || snapshot_[base + (size_t)res] + td.stock[base + (size_t)res] < 1.f) return false;
    td.stock[base + (size_t)res] -= 1.f, td.retail[base + (size_t)res] += 1.f;
    a.coin -= price;
    td.marketCoin[sid] += price;
    td.coinSpent[sid] += price;
    td.sold += price;
    if (econ.def(res).service) td.services[base + (size_t)res] += price;
    if (econ.retail >= 0 && !econ.def(res).service) {  // somebody has to stand behind the counter
      td.services[base + (size_t)econ.retail] += 0.08f * priceOf(sid, econ.retail);
      td.demand[base + (size_t)econ.retail] += 0.08f;
      td.stock[base + (size_t)econ.retail] -= 0.08f;
    }
    return true;
  };
  const Occupation& oc = jobs.occ(a.occ);
  // the kind they would like best, or else the cheapest that is there
  auto buyKind = [&](int res, float budget, int* got) {
    const std::vector<int>& kinds = econ.kindsOf(res);
    *got = kindFor(a, res, budget);
    if (buy(*got, budget)) return true;
    if (kinds.size() < 2) return false;
    const int asked = *got;
    std::vector<int> others;
    for (int k : kinds)
      if (k != asked) others.push_back(k);
    std::sort(others.begin(), others.end(), [&](int x, int y) { return priceOf(sid, x) < priceOf(sid, y); });
    for (int k : others)
      if (buy(k, budget)) return td.demand[base + (size_t)k] += 1.f, *got = k, true;
    return false;
  };
  int got = -1;
  if (oc.tool >= 0 && oc.tool != econ.horses && a.toolWear >= 1.f && buyKind(oc.tool, a.coin - 1.f, &got)) {  // the tool of the trade comes first
    a.toolWear = 0.f;
    a.toolAsked = a.toolMended = false;
  }
  const std::vector<int>& wants = econ.wants();
  const size_t W = std::min(wants.size(), a.wear.size());
  if (W == 0) return;
  const bool cold = coldAtHome(a);
  const size_t start = (size_t)(hash64(a.id * 977u + (uint64_t)day) % W);  // no ware is always last in line
  for (size_t i = 0; i < W; ++i) {
    const size_t k = (start + i) % W;
    if (a.wear[k] != 0) continue;
    const ResourceDef& rd = econ.def(wants[k]);
    if (rd.larder > 0 && a.larder + rd.larder > econ.larderCap) continue;  // the pantry is full
    const int broken = wants[k] == econ.repairs ? toMend(a) : kNoMend;
    if (wants[k] == econ.repairs && broken == kNoMend) continue;  // nothing to bring to the cobbler or the tinker
    const float budget = cold && hearths.isFuel(wants[k]) ? std::max(toSpare(a), a.coin - 1.f) : toSpare(a);  // nothing is as urgent as a fire
    const bool isNew = buyKind(wants[k], budget, &got);
    if (!isNew && (rd.second < 0 || !buy(rd.second, std::max(toSpare(a), a.coin - 4.f)))) continue;  // nobody goes in rags as long as there is enough for an old coat and a meal
    if (rd.second >= 0 && a.looksForSecond == isNew) td.demand[base + (size_t)(isNew ? got : rd.second)] += 1.f;  // they had asked for the other kind
    clothes.renew(*this, a, k, !isNew);
    if (k < a.mended.size()) a.mended[k] = 0;
    if (broken != kNoMend) mend(a, broken), ++td.mended;
    if (isNew) giveKind(a, k, got);
    a.larder += rd.larder;
    if (const int home = ownKind(a, k); !rd.service && (a.bought < 0 || econ.def(home).price > econ.def(a.bought).price)) a.bought = (int16_t)home;
  }
}

// A day's use of everything the agent owns. What wears out becomes demand at the town market.
void Sim::wearOut(Agent& a) {
  Settlement& s = world.settlements[a.settlement];
  const std::vector<int>& wants = econ.wants();
  // whoever has coin to spare does not wait until the coat is in rags, which is what the tailor lives on
  const float ease = Clothes::ease(a.coin);
  const int now = month(), last = (now + 11) % 12;
  const bool firstOfMonth = dayOfYear() % 10 == 0;
  auto newlyInSeason = [&](int res) { return firstOfMonth && econ.def(res).inSeason(now) && !econ.def(res).inSeason(last); };
  for (size_t k = 0; k < a.wear.size() && k < wants.size(); ++k) {
    if (a.wear[k] == 0 && newlyInSeason(wants[k])) s.demandToday[(size_t)wants[k]] += 1.f;  // everybody looks forward to the first berries
    if (a.wear[k] == 0 || a.wear[k] == Agent::kNoUse || wants[k] == econ.candles || Arms::duty(*this, a, (int)k)) continue;  // candles only go by burning, and armour in service wears in Arms::night
    const float pace = hearths.isFuel(wants[k]) ? hearths.pace(season(), a.homeB) : comforts.wearPace(a, k);
    const float use = pace * ease * 250.f / std::max(1.f, econ.def(wants[k]).lifeDays);
    int n = (int)use;
    if (a.rng.f() < use - (float)n) ++n;
    a.wear[k] = (uint8_t)std::max(0, (int)a.wear[k] - n);
    if (a.wear[k] == 0) {
      const int second = econ.def(wants[k]).second;
      const bool poor = second >= 0 && toSpare(a) < priceOf(a.settlement, wants[k]);
      if (second >= 0) a.looksForSecond = poor;
      s.demandToday[(size_t)(poor ? second : kindFor(a, wants[k]))] += 1.f;
    }
  }
}

void Sim::eatOutside(Agent& a) {
  if (!outfitters.eatsFromPack(*this, a)) {
    if (a.larder < econ.mealFoodUnits) return;
    a.larder -= econ.mealFoodUnits;
  }
  a.hunger = std::max(0.f, a.hunger - econ.hungerPerMeal);
  ++a.mealsToday, ++dayMeals_;
  dayFoodCons_ += econ.mealFoodUnits;
  a.activity = ACT_eat;
}

const std::vector<Recipe::Item> kNothing;
constexpr float kShelfDays = 8.f, kBarnDays = 40.f;  // of work unsold, after which a maker, or a farmer, makes no more
// Nobody goes on making what would go off before it is sold.
float unsoldDays(const ResourceDef& d, bool steady) { return std::min(steady ? kBarnDays : kShelfDays, d.keeps > 0 ? 0.75f * d.keeps : 1e9f); }

void Sim::doWork(Agent& a, ThreadDelta& td, int32_t m) {
  if (a.loc != LOC_work || a.moving) return;
  const JobDef& job = jobs.at(a.job);
  const Occupation& oc = jobs.occ(a.occ);
  const bool post = salaried(oc);  // paid for being there; makers only for what they sell
  const bool overtime = minds.wants(a.id, atomEarn_);
  if (!inShift(a, (m / 60) % 24) && !overtime) return;
  const int sid = a.settlement;
  const Settlement& town = world.settlements[(size_t)sid];
  const size_t base = (size_t)sid * (size_t)econ.count();
  a.activity = ACT_work;
  float eff = 0.72f + 0.28f * a.skill / 100.f;
  eff *= 1.f - 0.5f * std::clamp((a.drunk - 20.f) / 60.f, 0.f, 1.f);  // the hands are not what they were this morning
  float pay = 1.f;
  // Tools wear with use. Without a sound one the work goes on by hand, slowly, until it is replaced; or it stops (ResourceDef::needed).
  if (oc.tool >= 0) {
    if (a.toolWear < 1.f && oc.tool != econ.horses) {  // a horse grows old by itself
      a.toolWear += 1.f / (econ.def(oc.tool).toolDays * 480.f);
      if (a.toolWear >= 1.f) clothes.leave(*this, a, oc.tool);
    }
    if (a.toolWear >= 1.f) {
      if (!a.toolAsked) td.demand[base + (size_t)kindFor(a, oc.tool, a.coin)] += 1.f;
      a.toolAsked = true;
      if (econ.def(oc.tool).needed) {  // nobody weaves without a loom
        a.shortOf = true, a.activity = ACT_idle;
        return;
      }
      eff *= 0.35f;
      pay *= 0.6f;
    }
  }
  if (oc.horse && !post && (a.horse || oc.tool != econ.horses)) eff *= a.pull;  // a hand cart, or a horse that has lost its shoes; for a rider no horse is a worn-out tool, above
  if (oc.clips > 0 && town.marketCoin < town.population * 1.0) eff = 0.f;  // the tills are as good as empty, and every coin is looked at twice
  const Task* task = taskOf(a);
  // On a lot they use what the site has bought, and the client pays them (Planning::dayPay). Small jobs for others wait.
  const bool onLot = a.workB >= 0 && world.buildings[(size_t)a.workB].progress < 1.f && isBuilder(a) && planning.busyAt(a.workB);
  const bool toOrder = a.bespoke > 0.f || onLot;
  if (task && task->trip) eff *= outfitters.tripFactor(*this, a);
  const float effort = eff / 480.f;  // tarring a boat takes as long whatever fish sells for
  // the finer work comes first, on the days when there is something to do it with
  bool side = !oc.sideIn.empty() && !post && !toOrder;
  for (auto& in : oc.sideIn) side &= stored(a, in.res) >= in.qty * effort;
  const std::vector<Recipe::Item>& inputs = toOrder ? kNothing : side ? oc.sideIn : inputsOf(a);
  const std::vector<Recipe::Item>& outputs = toOrder ? kNothing : side ? oc.sideOut : outputsOf(a);
  if (toOrder) a.bespoke = onLot ? a.bespoke : std::max(0.f, a.bespoke - effort);
  else if (!oc.outputs.empty()) {
    // Nobody fills a storeroom that is already overflowing. Only steady trades go on: land that is not tended is lost.
    const bool upkeep = task && outputs.empty() && !inputs.empty();  // a boat is tarred however many fish are unsold
    bool glut = true, full = !post && !side && !upkeep;
    for (auto& out : task && task->picksByPrice(econ) ? outputs : oc.outputs) {  // foragers and smelters look at what they bring in today
      if (out.side || out.given || out.leaves) continue;
      const ResourceDef& rd = econ.def(out.res);
      if (!rd.service) glut = false;
      if (out.resold) full = false;  // a dealer buys no more than sells
      if (rd.service && town.marketStock[(size_t)out.res] < 4.f + 3.f * town.demandAvg[(size_t)out.res] + rd.stockPerCapita * (float)town.population) glut = false;
      float have = stored(a, out.res), most = out.qty * unsoldDays(rd, oc.steady);
      if (out.soaks) {  // with what lies in the vats
        most += out.qty * (float)oc.soakDays;
        for (auto& p : a.pits) have += p.res == out.res ? p.qty : 0.f;
      }
      if (rd.service || (out.picks ? daysIn(a, out) < kShelfDays : have < most)) full = false;
    }
    if (task && !oc.keeps.empty()) full = false;  // the land is seen to whatever lies unsold, and the cellar takes what it has room for
    if (glut) eff *= 0.25f;
    if (full) eff = 0.f;  // nobody has bought anything for a while
    if (mints(oc) && a.offered * outputs[0].qty >= harbour.quota) eff = 0.f;  // no more coin than is missing
  }
  if (oc.water > 0 && !toOrder && eff > 0.f && !a.shortOf) eff *= carriesWater(a, oc, eff / 480.f, td);
  const float flow = eff / 480.f;
  const float grade = toOrder ? 1.f : oc.digs ? mines.grade(*this, a) : oc.fells > 0 ? woodland.grade(*this, a) : task ? tackle(a, *task) : 1.f;
  const bool searches = oc.unearths >= 0 && !outputs.empty() && outputs[0].res == oc.unearths;  // for old treasure
  bool ok = grade > 0.f && (!searches || hoards.share(a) > 0.f);  // there has to be something left in the ground
  auto using_ = [&](const Recipe::Item& in, float* qty) {  // the material itself, or what they have that does as well
    *qty = in.qty;
    int res = in.res;
    float most = post ? 1e30f : stored(a, in.res) / in.qty;
    if (post) {
      auto sold = [&](int r) { return snapshot_[base + (size_t)r] + td.stock[base + (size_t)r] >= 1.f; };
      for (size_t k = 0; k < in.instead.size() && !sold(res); ++k)  // the market is out of it
        if (sold(in.instead[k].first)) res = in.instead[k].first, *qty = in.instead[k].second;
    } else {
      for (auto& [other, q] : in.instead)
        if (const float d = stored(a, other) / q; d > most) most = d, res = other, *qty = q;
    }
    return res;
  };
  if (side)
    for (auto& in : oc.inputs) td.demand[base + (size_t)in.res] += in.qty * flow;  // on average, as on any other day
  for (auto& in : inputs) {
    float qty;
    const int res = using_(in, &qty);
    const size_t i = base + (size_t)res;
    if (!in.resold && !side) td.demand[i] += qty * flow;  // the dealers' own trade is no use of the ware
    if (in.side) continue;
    if (!in.resold && (post ? snapshot_[i] + td.stock[i] : stored(a, res)) < qty * flow) ok = false;  // a dealer with bare shelves still minds the shop
    // the town eats before it brews
    if (econ.def(in.res).food && !oc.assize && foodDays(sid) < world.params.initialFoodDays * 0.3f) ok = false;
  }
  a.shortOf = !ok;
  if (task && ok) a.labour += effort;  // no boat is tarred without tar
  if (ok) {
    const int choice = oc.choices > 1 ? madeOf(a) : 0;  // before the last of it is used up
    for (auto& in : inputs) {
      if (in.resold || in.side) continue;  // changes hands in Sim::sellToMarket
      float qty;
      const int res = using_(in, &qty);
      if (post) {  // from the market, at the town's expense
        const double cost = (double)qty * flow * priceOf(sid, res);
        td.stock[base + (size_t)res] -= qty * flow;
        td.marketCoin[sid] += cost, td.treasury[sid] -= cost;
      } else {
        stow(a, res, -qty * flow);
      }
      td.empties[sid] += qty * flow * econ.def(res).cask;
      td.foodProd[sid] -= (double)qty * flow * econ.def(res).foodValue();
    }
    const bool waiting = task && task->on == LU_sea && !a.aboard;  // on the beach before and after the voyage, or left behind
    if (!waiting && !toOrder) a.offered += flow;
    if (oc.hunts && !toOrder) a.stalked = flow;
    for (auto& out : outputs) {
      if (waiting || oc.herd != SK_none || oc.dairy || oc.rustles || oc.hunts) break;  // wool and beasts come from the herd (sim/livestock.h), and milk too (sim/dairy.h). Rustlers take what others have reared, hunters what lives in the wild (sim/hunting.h)
      if (task && task->step == LS_stack) break;  // the hay goes to the farm's stack (Sim::bookFarm)
      if (out.resold || out.side || out.given) continue;
      if (out.leaves && stored(a, out.res) >= out.qty * (oc.steady ? kShelfDays : kBarnDays)) continue;  // straw that nobody wants is ploughed in
      const auto [made, perDay] = out.choice(out.picks ? choice : 0);
      float q = perDay * flow * grade;
      if (searches && out.res == oc.unearths) q = std::min(q, hoards.share(a)), a.unearthed += q;
      if (out.soaks) {
        const int32_t ready = m / kMinutesPerDay + oc.soakDays;
        auto pit = std::find_if(a.pits.rbegin(), a.pits.rend(), [&](const Soaking& p) { return p.ready <= ready && p.res == out.res; });  // the newest of it
        if (pit == a.pits.rend() || pit->ready != ready) a.pits.push_back({out.res, 0.f, ready}), pit = a.pits.rbegin();
        pit->qty += q;
        continue;
      }
      if (econ.def(made).patch > 0 && a.workB < 0) q *= foraging.left(*this, a, made), a.gathered += q;
      if (oc.clips > 0) td.marketCoin[sid] -= q * oc.clips, td.clipped += q * oc.clips;  // they pass the coins on, and the stallkeepers are left with light ones
      if (out.res == econ.coinage) a.coin += q, a.earned += q, td.minted += q;
      else if (post || econ.def(made).service) td.stock[base + (size_t)made] += q;
      else stow(a, made, q);
      td.supply[base + (size_t)made] += q;
      td.foodProd[sid] += (double)q * econ.def(out.res).foodValue();
    }
    if (task && !toOrder)
      for (auto& i : task->laysUp) {
        const auto k = std::find_if(oc.keeps.begin(), oc.keeps.end(), [&](const Occupation::Kept& x) { return x.res == i.res; });
        float q = i.qty * flow * grade * (k == oc.keeps.end() ? 1.f : cellars.comesUp(*this, a, (size_t)(k - oc.keeps.begin())));
        if (econ.def(i.res).patch > 0 && a.workB < 0) q *= foraging.left(*this, a, i.res), a.gathered += q;
        const auto w = std::find_if(a.picked.begin(), a.picked.end(), [&](const Ware& x) { return x.res == i.res; });
        if (w == a.picked.end()) a.picked.push_back({i.res, q});
        else w->qty += q;
      }
    if (task && &outputs != &oc.outputs && !outputs.empty() && !waiting && !post)  // and what comes off whatever they bring in today
      for (auto& out : oc.outputs)
        if (out.leaves && stored(a, out.res) < out.qty * kBarnDays) stow(a, out.res, out.qty * flow * grade), td.supply[base + (size_t)out.res] += out.qty * flow * grade;
    for (auto& find : oc.finds)
      if (!toOrder && stored(a, find.res) < 5.f && a.rng.f() < find.qty * flow) stow(a, find.res, 1.f), td.supply[base + (size_t)find.res] += 1.f;
  }
  if (oc.forges() && ok) a.forged = std::min(2.f, a.forged + flow);  // whom they sell it to: Thefts::stalk
  if (job.underworld && oc.shift != SHIFT_late) td.order[sid] -= 3.f;
  if (post) {
    const float wage = pay * postWage(a);
    a.coin += wage;
    td.treasury[sid] -= wage, td.wagesPaid[sid] += wage, td.wagesDue[sid] += pay * fullWage(a);
  }
  if (a.skill < 85.f) a.skill = std::min(85.f, a.skill + 0.006f);
  else a.skill = std::min(100.f, a.skill + 0.002f);
  a.standing += 0.032f;
  // Chatting with workmates: a word at the bench lifts belonging and earns a little respect (esteem).
  a.belonging = std::min(100.f, a.belonging + 0.35f);
  a.standing += 0.012f;
  a.purpose = std::min(100.f, a.purpose + 0.004f);
  // army / watch / fire / clerks keep order; the quieter the town, the less there is left for them to improve
  if (job.appointed) td.order[sid] += (100.f - town.safety) / 40.f;
  // Street and riverside trades move on to another pitch every hour or two.
  if (a.afield && !a.inYard && (m + (int)a.crewSlot) % 8 == 0) {  // a few steps along the row
    farmPitch(a, m);
    a.x = a.pitch.x, a.y = a.pitch.y;
  }
  const bool roams = a.workAt == AT_street || a.workAt == AT_water || a.workAt == AT_forest || a.workAt == AT_road || a.workAt == AT_doors;
  if (a.workB < 0 && roams && a.boat < 0 && !(task && task->on == LU_weir) && a.rng.f() < (a.workAt == AT_doors ? 1.f / 45.f : 1.f / 100.f)) {
    a.moveOn = true;
  }
}

// Water for the vats and the dough comes from a water bearer, if there is one with a full barrel and they can pay. Otherwise they go to the
// well themselves, two buckets at a time, and that takes part of the day. Whoever works by the river has it at the door.
float Sim::carriesWater(Agent& a, const Occupation& oc, float flow, ThreadDelta& td) {
  if (econ.water < 0 || a.workAt == AT_water) return 1.f;
  const size_t at = (size_t)a.settlement * (size_t)econ.count() + (size_t)econ.water;
  const float need = oc.water * flow, cost = need * priceOf(a.settlement, econ.water);
  td.demand[at] += need;
  if (a.coin > 5.f && snapshot_[at] + td.stock[at] >= 1.f) {
    td.stock[at] -= need, a.coin -= cost, a.earned -= cost;
    td.marketCoin[a.settlement] += cost, td.services[at] += cost;
    td.used.water += need;
    return 1.f;
  }
  td.used.carried += need;
  const float trip = a.workB >= 0 && a.workB < (int)wellTrip_.size() ? wellTrip_[(size_t)a.workB] : 4.f;
  return 1.f / (1.f + 0.5f * oc.water * trip / 480.f);
}

void Sim::findWells() {
  wellTrip_.assign(world.buildings.size(), 12.f);
  for (auto& w : world.buildings) {
    if (w.structureId != "well") continue;
    for (auto& b : world.buildings)
      if (b.settlement == w.settlement) wellTrip_[(size_t)b.id] = std::min(wellTrip_[(size_t)b.id], 2.f + 2.f * dist({b.x, b.y}, {w.x, w.y}) / 70.f);  // minutes there and back, and the winding
  }
}

void Sim::execVerb(Agent& a, uint8_t verb, ThreadDelta& td, int32_t m, bool isShift) {
  if (a.loc == LOC_tavern && !a.moving) {
    const bool leaves = verb == V_go_home || verb == V_go_plaza || verb == V_go_guild || verb == V_go_temple;
    if (leaves && lingers(a, m)) verb = V_socialize;
    else if (!leaves) a.leaveAt = 0;
  }
  switch (verb) {
    case V_go_home: startMove(a, LOC_home, a.homeB); break;
    case V_go_work:
      if (a.patrolDuty && (isShift || jobs.occ(a.occ).shift == SHIFT_lamps)) break;  // their work is in the streets
      if (a.afield && !a.inYard && a.loc != LOC_work && !(a.moving && a.moveTo == LOC_work)) farmPitch(a, m);
      startMove(a, LOC_work, a.workB);
      break;
    case V_go_market: {
      int stall = pickStall(a, true);
      if (!startMove(a, LOC_plaza, stall) || stall < 0) break;  // shop at a food stall on the plaza
      a.browses = tables.toLookAt(*this, a, a.path.back());     // or see what the others have
      if (a.browses >= 0) a.path.back() = FoldTables::before(*tables.of(a.browses), a.id);
    } break;
    case V_go_plaza: visit(a, VN_square); break;
    case V_go_guild: visit(a, VN_guild); break;
    case V_go_tavern: visit(a, VN_tavern); break;
    case V_go_healer: startMove(a, LOC_healer, -1); break;
    case V_go_temple: visit(a, VN_temple); break;
    case V_go_well: startMove(a, LOC_well, -1); break;
    case V_go_explore: {
      if (a.travelPhase != 0 || a.moving || m < a.exploreCooldownUntil) break;
      int n = (int)world.settlements.size();
      if (n < 2) break;
      int dest = (int)(a.rng.next() % (uint64_t)(n - 1));
      if (dest >= a.settlement) dest++;
      startTravel(a, dest);
    } break;
    case V_eat:
      // at home, or at work with what they brought along: nobody walks home from a far field at noon
      if (!a.moving && (a.loc == LOC_home || (a.loc == LOC_work && a.larder >= econ.mealFoodUnits))) doEat(a, td, m);
      break;
    case V_eat_out:  // a hot meal bought at the tavern; the tavern cooks from the town market
      if (a.loc == LOC_tavern && !a.moving && a.coin >= 2.f) {
        const int R_ = econ.count(), base_ = a.settlement * R_;
        bool cooked = false;
        float price = 2.f;
        std::array<int, 16> order;
        const int nf = foodsByPrice(a, order, true);
        // whatever burns and is cheapest; without any there is only what needs no fire
        int fuel = -1;
        float burns = 0, fire = 0;
        for (int f : econ.fuels) {
          const float q = Hearths::kWoodPerMeal * econ.def(econ.fuels[0]).price / econ.def(f).price, costs = q * priceOf(a.settlement, f);
          if (snapshot_[(size_t)base_ + f] + td.stock[(size_t)base_ + f] >= 1.f && (fuel < 0 || costs < fire)) fuel = f, burns = q, fire = costs;
        }
        for (int i = 0; i < nf; ++i) {
          const int f = order[(size_t)i];
          const ResourceDef& rd = econ.def(f);
          const float mealQty = econ.mealFoodUnits / std::max(0.01f, rd.foodValue());  // one meal in item units
          if (rd.cooks && fuel < 0) continue;
          const float costs = mealQty * priceOf(a.settlement, f) + (rd.cooks ? fire : 0.f);
          if (costs > std::min(kDearestMeal, a.coin)) continue;
          float avail = snapshot_[(size_t)base_ + f] + td.stock[(size_t)base_ + f];
          if (avail < mealQty) continue;
          td.stock[(size_t)base_ + f] -= mealQty;
          td.demand[(size_t)base_ + f] += mealQty;
          td.empties[a.settlement] += mealQty * rd.cask;
          if (rd.cooks) td.stock[(size_t)base_ + fuel] -= burns, td.demand[(size_t)base_ + fuel] += burns, td.fuelForMeals += burns;
          ++(rd.cooks ? td.tavernHot : td.tavernCold);
          price = std::max(price, costs);
          // Same food-unit accounting as a home meal (doEat): a meal is mealFoodUnits wherever it is eaten.
          td.foodCons[a.settlement] += econ.mealFoodUnits;
          cooked = true;
          break;
        }
        if (!cooked) break;
        a.coin -= price;
        td.marketCoin[a.settlement] += price;
        if (econ.retail >= 0) td.services[(size_t)base_ + (size_t)econ.retail] += 0.5f;  // for whoever served it
        a.hunger = std::max(0.f, a.hunger - econ.hungerPerMeal);
        a.belonging = std::min(100.f, a.belonging + 1.5f);
        a.mealsToday++;
        td.meals++;
        a.busyUntil = m + 20;
        a.activity = ACT_eat;
      }
      break;
    case V_drink:
      if (a.loc == LOC_home || a.loc == LOC_well || a.loc == LOC_tavern || a.loc == LOC_work) {  // water at home, the well, the tavern or the workplace bucket
        a.thirst = std::max(0.f, a.thirst - 90.f);
        a.busyUntil = m + 4;
        a.activity = ACT_drink;
      }
      break;
    case V_fill_flask:
      a.wantsFlask = a.loc == LOC_tavern && !a.moving;  // Taverns::minute sells it to them
      break;
    case V_swig:
      if (a.flask > 0 && a.drink < 0 && a.activity != ACT_sleep) {
        a.drink = a.flaskOf, a.nips = true, a.drinkUntil = m + 6;
        if (--a.flask == 0) a.flaskOf = -1;
        taverns.goesDown(econ.def(a.drink), a);
      }
      break;
    case V_buy_food:
      if ((a.loc == LOC_market || a.loc == LOC_plaza) && !a.moving) doBuyFood(a, td);
      break;
    case V_sleep:
      if (a.loc == LOC_home && !a.moving) {
        if (a.activity != ACT_sleep) {
          a.activity = ACT_sleep;
          a.busyUntil = m + (int)(econ.sleepHours * 60.f) + 1;
        }
      }
      break;
    case V_rest:
      if (a.loc == LOC_home && !a.moving) {
        a.activity = ACT_rest;
        a.busyUntil = m + 40;
      }
      break;
    case V_work:
      if (a.patrolDuty && isShift) break;  // handled by the patrol pass in act()
      doWork(a, td, m);
      break;
    case V_socialize:
      if ((a.loc == LOC_plaza || a.loc == LOC_tavern) && !a.moving) {
        a.belonging = std::min(100.f, a.belonging + (a.loc == LOC_tavern ? 1.0f : 0.8f));
        a.purpose = std::min(100.f, a.purpose + 0.04f);
        a.activity = ACT_social;  // what they drink there they pay for: sim/taverns.h
      }
      break;
    case V_visit_family:
      if (a.loc == LOC_home) {
        a.belonging = std::min(100.f, a.belonging + 0.7f);
        a.activity = ACT_social;
      }
      break;
    case V_pray:
      if (a.loc == LOC_temple) {
        a.purpose = std::min(100.f, a.purpose + 0.4f);
        a.belonging = std::min(100.f, a.belonging + 0.08f);
        a.activity = ACT_pray;
      }
      break;
    case V_study:
      if (a.loc == LOC_guild && !a.moving) {
        a.skill = std::min(100.f, a.skill + 0.012f);
        a.purpose = std::min(100.f, a.purpose + 0.24f);
        a.standing += 0.015f;
        a.activity = ACT_study;
      }
      break;
    case V_train:
      if (a.loc == LOC_guild && !a.moving) {
        a.standing += 0.07f;
        a.skill = std::min(100.f, a.skill + 0.008f);
        a.activity = ACT_train;
      }
      break;
    case V_heal:
      if (a.loc == LOC_healer && !a.moving && a.coin >= 3.f && a.health < 88.f) {
        a.coin -= 3.f;
        td.treasury[a.settlement] += 3.0;
        // out of that the town buys the dose they are given, a quarter of a flask. When none is to be had, rest and a clean bandage do less, and rest alone less still
        constexpr float kDose = 0.25f;
        constexpr float kLinen = 0.05f, kRags = 0.1f;
        bool dosed = false, bound = false;
        if (const int res = econ.potions; res >= 0) {
          const size_t i = (size_t)a.settlement * (size_t)econ.count() + (size_t)res;
          td.demand[i] += kDose;
          if (snapshot_[i] + td.stock[i] >= kDose) {
            const double cost = (double)kDose * priceOf(a.settlement, res);
            td.stock[i] -= kDose, td.retail[i] += kDose;
            td.marketCoin[a.settlement] += cost, td.treasury[a.settlement] -= cost;
            dosed = true;
          }
        }
        for (const auto& [res, qty] : {std::pair{econ.linen, kLinen}, std::pair{econ.rags, kRags}}) {
          if (dosed || bound || res < 0) break;
          const size_t i = (size_t)a.settlement * (size_t)econ.count() + (size_t)res;
          if (res == econ.linen) td.demand[i] += qty;
          if (snapshot_[i] + td.stock[i] < qty) continue;
          const double cost = (double)qty * priceOf(a.settlement, res);
          td.stock[i] -= qty;
          td.marketCoin[a.settlement] += cost, td.treasury[a.settlement] -= cost;
          bound = true;
        }
        ++td.used.visits, td.used.doses += dosed, td.used.bandages += bound;
        a.health = std::min(100.f, a.health + (dosed ? 32.f : bound ? 14.f : 8.f));
        a.busyUntil = m + 60;
        a.activity = ACT_heal;
      }
      break;
    case V_warm_up:
      if (a.loc == LOC_home && !a.moving && !coldAtHome(a)) {
        a.warmth = std::max(0.f, a.warmth - 2.5f);
        a.activity = ACT_warm;
      }
      break;
    case V_request_advance:
      // at the guild hall, or endorsed by the foreman while at work
      if ((a.loc == LOC_guild || a.loc == LOC_work) && !a.moving) tryPromoteNPC(a, td);
      break;
    case V_idle:
    default: break;
  }
}

// ============================================================ room for visitors

int Sim::visitorLimit(const Building& b) {
  // visitors keep to the room behind the front door, three square metres each
  if (b.rooms.empty()) return std::max(4, (int)(b.w * b.d / 6.f));
  const Room& r = b.rooms[0];
  return std::max(4, (int)((r.u1 - r.u0) * (r.v1 - r.v0) / 3.f));
}

float Sim::squareRadius(const Settlement& s) const {
  float r = 0;
  for (int b : s.marketStalls) r += dist({world.buildings[(size_t)b].x, world.buildings[(size_t)b].y}, s.plaza) / (float)s.marketStalls.size();
  return s.marketStalls.empty() ? 8.f : std::max(4.f, r - 3.f);
}

int Sim::squareLimit(const Settlement& s) const {
  const float r = squareRadius(s);
  return (int)(3.1416f * r * r / 12.f);
}

static const uint8_t kVenueLoc[VN_COUNT] = {LOC_guild, LOC_tavern, LOC_temple, LOC_plaza};

// The building somebody is in or going to; -1 if there is none, as on the square.
static int whereabouts(const Agent& a) {
  if (!a.alive || a.aboard || a.spell == Agent::Away || a.travelPhase != 0) return -1;
  return a.moving ? (a.moveTo == LOC_travel ? -1 : a.moveBuilding) : a.locBuilding;
}

int Sim::peopleIn(int building) const {
  int n = 0;
  for (const Agent& a : agents) n += building >= 0 && whereabouts(a) == building;
  return n;
}

void Sim::visit(Agent& a, uint8_t venue) {
  const uint8_t loc = kVenueLoc[venue];
  if (a.moving ? a.moveTo == loc : a.loc == loc) return;
  if (a.welcomeAt == venue) {
    a.welcomeAt = VN_COUNT;
    if (startMove(a, loc, a.welcomeB) && venue == VN_square) {  // for a walk past the tables, those who sell permitting
      a.browses = tables.toLookAt(*this, a, a.path.back());
      if (a.browses >= 0) a.path.back() = FoldTables::before(*tables.of(a.browses), a.id);
    }
  } else {
    a.askFor = venue;
  }
}

// Agents think in parallel, so they cannot count each other on the way in. They ask, and are answered here one after
// the other; those who are let in set off a minute later. Whoever works or lives in a building goes in without asking.
void Sim::admitVisitors(int32_t m) {
  static thread_local std::vector<int> askers;
  sift(askers, [](Agent& a) {
    a.welcomeAt = VN_COUNT;  // did not go after all
    return a.askFor != VN_COUNT;
  });
  if (askers.empty()) return;
  crowdIn_.assign(world.buildings.size(), 0);
  crowdOn_.assign(world.settlements.size() + world.villages.size(), 0);
  auto squareOf = [&](const Agent& a) {
    const int v = villageOf(a);
    return v >= 0 ? world.settlements.size() + (size_t)v : (size_t)a.settlement;
  };
  static thread_local std::vector<int> inside, onSquare;
  inside.resize(agents.size()), onSquare.resize(agents.size());
  int *in1 = inside.data(), *on1 = onSquare.data();
  pool.run(agents.size(), 192, [&](size_t from, size_t to, int) {
    for (size_t i = from; i < to; ++i) {
      const Agent& a = agents[i];
      in1[i] = whereabouts(a);
      on1[i] = a.alive && (a.moving ? a.moveTo : a.loc) == LOC_plaza ? (int)squareOf(a) : -1;
    }
  });
  for (const int b : inside)
    if (b >= 0 && b < (int)crowdIn_.size()) ++crowdIn_[(size_t)b];
  for (const int q : onSquare)
    if (q >= 0) ++crowdOn_[(size_t)q];
  const size_t n = agents.size(), first = (size_t)(hash64((uint64_t)m) % (uint64_t)n);  // no one is always last in line
  const size_t k0 = (size_t)(std::lower_bound(askers.begin(), askers.end(), (int)first) - askers.begin());
  for (size_t i = 0; i < askers.size(); ++i) {
    Agent& a = agents[(size_t)askers[(k0 + i) % askers.size()]];
    const uint8_t venue = a.askFor;
    if (venue == VN_COUNT) continue;
    a.askFor = VN_COUNT;
    if (!a.alive || a.inCombat || a.spell) continue;
    const Settlement& s = livesIn(a);
    auto enter = [&](int b) {
      if (b < 0 || crowdIn_[(size_t)b] >= visitorLimit(world.buildings[(size_t)b])) return false;
      ++crowdIn_[(size_t)b];
      a.welcomeB = b;
      return true;
    };
    bool in = false;
    if (venue == VN_square) {
      in = crowdOn_[squareOf(a)] < squareLimit(s);
      if (in) ++crowdOn_[squareOf(a)], a.welcomeB = -1;
    } else if (venue == VN_guild) {
      const std::vector<int>& halls = world.settlements[a.settlement].guildHall;
      const int hall = a.job < halls.size() ? halls[a.job] : -1;
      in = hall < 0 || enter(hall);  // a guild too small for a hall meets on the square
      if (hall < 0) a.welcomeB = -1;
    } else if (venue == VN_temple) {
      const Building* t = publicBuilding(a.settlement, "temple");
      in = t && enter(t->id);
    } else {  // the favourite of the day, or one of the next few
      int b = -1;
      locPoint(a, LOC_tavern, &b);
      const auto at = std::find(s.taverns.begin(), s.taverns.end(), b);
      for (size_t k = 0; !in && at != s.taverns.end() && k < std::min<size_t>(3, s.taverns.size()); ++k)
        in = enter(s.taverns[((size_t)(at - s.taverns.begin()) + k) % s.taverns.size()]);
    }
    if (in) a.welcomeAt = venue;
    else a.noRoomUntil[venue] = m + 30 + (int32_t)(hash64(a.id * 17u + (uint64_t)m) % 30u);
  }
}

// ============================================================ movement

bool Sim::streetPath(int sid, int fromNode, int toNode, std::vector<int>& nodes) const {
  const Settlement& s = world.settlements[(size_t)sid];
  const int n = (int)s.streets.size();
  nodes.clear();
  if (n == 0 || s.hop.size() != (size_t)n * (size_t)n) return false;
  fromNode = std::clamp(fromNode, 0, n - 1);
  toNode = std::clamp(toNode, 0, n - 1);
  for (int c = fromNode;; c = s.hop[(size_t)c * (size_t)n + (size_t)toNode]) {
    if (c == 0xFFFF) return nodes.clear(), false;
    nodes.push_back(c);
    if (c == toNode) return true;
  }
}

const Building* Sim::publicBuilding(int sid, const std::string& structureId, int village) const { return world.findPublic(sid, structureId, village); }

Vec2 Sim::locPoint(const Agent& a, uint8_t loc, int* buildingIdx) const {
  const int stall = (loc == LOC_plaza || loc == LOC_market || loc == LOC_tavern || loc == LOC_errand) ? *buildingIdx : -1;  // a market stall to shop at, or the tavern that has room
  *buildingIdx = -1;
  const Settlement& s = livesIn(a);  // their own tavern, green and well; the healer, the temple and the guild halls are in the town
  const Building* b = nullptr;
  if (stall >= 0 && stall < (int)world.buildings.size()) b = &world.buildings[(size_t)stall];
  switch (loc) {
    case LOC_home:
      if (a.homeB >= 0) *buildingIdx = a.homeB;
      break;
    case LOC_work:
      if (a.workB < 0 || a.afield) return a.pitch;
      *buildingIdx = a.workB;
      break;
    case LOC_guild:
      if (const auto& halls = world.settlements[a.settlement].guildHall; a.job < halls.size() && halls[a.job] >= 0) *buildingIdx = halls[a.job];
      break;
    case LOC_tavern:  // people have a few favourites and take turns between them
      if (!b && !s.taverns.empty()) *buildingIdx = s.taverns[hash64(a.id * 53u + (uint32_t)(day() % 3)) % s.taverns.size()];
      break;
    case LOC_errand:
      if (!b) return a.errandAt;
      break;
    case LOC_healer: b = publicBuilding(a.settlement, "healer"); break;
    case LOC_temple: b = publicBuilding(a.settlement, "temple"); break;
    case LOC_well: b = publicBuilding(a.settlement, "well", villageOf(a)); break;
    default: break;
  }
  if (b) *buildingIdx = b->id;
  if (*buildingIdx >= 0 && *buildingIdx < (int)world.buildings.size()) {
    const Building& bb = world.buildings[(size_t)*buildingIdx];
    return {bb.doorX, bb.doorY};
  }
  if (loc == LOC_plaza || loc == LOC_guild) {  // all over the square, not in a heap
    const float r = squareRadius(s);
    for (int t = 0; t < 6; ++t) {
      const float ang = 6.2832f * hashFloat((int)a.id, t + 10 * day(), 6211), d = r * std::sqrt(hashFloat((int)a.id, t + 10 * day(), 6212));
      const Vec2 p{s.plaza.x + std::cos(ang) * d, s.plaza.y + std::sin(ang) * d};
      if (!world.blocked(p.x, p.y, 0.5f)) return p;
    }
  }
  return s.plaza;
}

bool Sim::startMove(Agent& a, uint8_t loc, int buildingIdx) {
  if (a.aboard) return false;                        // not before the boat is back
  if (a.loc == loc && !a.moving) return false;       // already there
  if (a.moving && a.moveTo == loc) return false;     // already on the way
  if (a.travelPhase != 0) return false;
  if (!a.moving && a.chatWith == 0 && a.chatUntil > minute_) return false;  // not while the player talks to them
  // Home trades: the workshop is the front room, so starting and stopping work is not a walk.
  if (!a.moving && (loc == LOC_work || loc == LOC_home) && (a.loc == LOC_work || a.loc == LOC_home) && a.workB >= 0 && a.workB == a.homeB) {
    a.loc = loc;
    a.locBuilding = a.homeB;
    return true;
  }
  a.listening = -1, a.seated = false, a.browses = -1;
  a.leaveAt = 0;
  // Setting off ends a conversation the agent was having while standing still; otherwise the
  // movement step below would pause them mid-street until chatUntil (up to 8 sim minutes).
  if (!a.moving) {
    a.chatUntil = 0;
    a.chatWith = 0;
  }
  const int sid = a.settlement;
  if ((int)world.settlements[(size_t)sid].streets.size() < 2) return false;
  int destB = buildingIdx;
  Vec2 dest = locPoint(a, loc, &destB);
  const int toVillage = destB >= 0 ? world.buildings[(size_t)destB].village : world.villageNear(sid, dest);
  const Settlement& to = world.place(sid, toVillage);
  int toNode = destB >= 0 ? world.buildings[(size_t)destB].doorNode : (loc == LOC_work || loc == LOC_errand ? nearestStreetNode(to, dest.x, dest.y) : 0);
  const Building* out = a.locBuilding >= 0 && a.locBuilding < (int)world.buildings.size() ? &world.buildings[(size_t)a.locBuilding] : nullptr;
  const int fromVillage = out ? out->village : world.villageNear(sid, {a.x, a.y});
  int fromNode = out ? out->doorNode : -1;
  if (fromNode < 0) fromNode = nearestStreetNode(world.place(sid, fromVillage), a.x, a.y);
  a.faceLeg = -1;
  a.path.clear();
  a.path.push_back({a.x, a.y});
  if (a.room >= 0 && a.locBuilding >= 0) {  // out through the front door
    const Building& from = world.buildings[(size_t)a.locBuilding];
    a.path.push_back({from.doorX, from.doorY});
  }
  a.room = -1, a.lying = false;
  // moving from one outdoor pitch to the next outside the town needs no detour through its streets
  if (!(loc == LOC_work && destB < 0 && fromNode == toNode && fromVillage == toVillage)) world.way(sid, fromVillage, fromNode, toVillage, toNode, a.path);
  a.path.push_back(dest);
  a.pathIdx = 0;
  a.moving = true;
  a.moveTo = loc;
  a.moveBuilding = (loc == LOC_home || loc == LOC_work || loc == LOC_guild || loc == LOC_tavern || loc == LOC_healer || loc == LOC_temple || loc == LOC_well || loc == LOC_plaza || loc == LOC_errand) ? destB : -1;  // plaza: a stall
  a.loc = LOC_none;
  a.locBuilding = -1;
  a.activity = ACT_walk;
  return true;
}

// Along the roads from one town to another, from wherever `out` has come to.
bool Sim::roadTo(int from, int destSettlement, std::vector<Vec2>& out) const {
  const int n = (int)world.settlements.size();
  // road-graph Dijkstra between settlements
  std::vector<float> d((size_t)n, 1e30f);
  std::vector<int> prev((size_t)n, -1), prevEdge((size_t)n, -1);
  std::vector<uint8_t> done((size_t)n, 0);
  d[(size_t)from] = 0;
  for (int it = 0; it < n; ++it) {
    int u = -1;
    float best = 1e30f;
    for (int i = 0; i < n; ++i)
      if (!done[(size_t)i] && d[(size_t)i] < best) {
        best = d[(size_t)i];
        u = i;
      }
    if (u < 0) break;
    done[(size_t)u] = 1;
    for (size_t e = 0; e < world.roads.size(); ++e) {
      const RoadEdge& re = world.roads[e];
      int v = -1;
      if (re.a == u) v = re.b;
      else if (re.b == u) v = re.a;
      if (v < 0) continue;
      if (d[(size_t)u] + re.length < d[(size_t)v]) {
        d[(size_t)v] = d[(size_t)u] + re.length;
        prev[(size_t)v] = u;
        prevEdge[(size_t)v] = (int)e;
      }
    }
  }
  if (d[(size_t)destSettlement] >= 1e29f) return false;
  std::vector<int> pathEdges;
  for (int c = destSettlement; c != from; c = prev[(size_t)c]) pathEdges.push_back(prevEdge[(size_t)c]);
  std::reverse(pathEdges.begin(), pathEdges.end());
  for (int e : pathEdges) {
    const RoadEdge& re = world.roads[(size_t)e];
    // orient the polyline so it continues from where we are
    Vec2 cur = out.back();
    bool forward = dist2(cur, re.pts.front()) <= dist2(cur, re.pts.back());
    if (forward) {
      for (auto& p : re.pts) out.push_back(p);
    } else {
      for (auto it = re.pts.rbegin(); it != re.pts.rend(); ++it) out.push_back(*it);
    }
  }
  return true;
}

bool Sim::startTravel(Agent& a, int destSettlement) {
  if (a.aboard) return false;
  const int n = (int)world.settlements.size();
  const bool returning = destSettlement == (int)a.settlement && a.travelDest >= 0;
  const int from = returning ? (int)a.travelDest : (int)a.settlement;
  if (from < 0 || from >= n || destSettlement < 0 || destSettlement >= n || from == destSettlement) return false;
  if (n < 2) return false;
  std::vector<Vec2> road{{a.x, a.y}};
  if (const int v = world.villageNear(from, {a.x, a.y}); v >= 0) world.way(from, v, nearestStreetNode(world.villages[(size_t)v], a.x, a.y), -1, 0, road);
  if (!roadTo(from, destSettlement, road)) return false;
  a.path = std::move(road), a.faceLeg = -1;
  a.path.push_back(world.settlements[(size_t)destSettlement].plaza);
  a.pathIdx = 0;
  a.moving = true;
  a.moveTo = LOC_travel;
  a.room = -1, a.lying = false;
  a.moveBuilding = -1;
  a.travelDest = (int8_t)destSettlement;
  a.travelPhase = returning ? 2 : 0;  // returning trips are phase 2
  a.loc = LOC_none;
  a.locBuilding = -1;
  a.activity = ACT_walk;
  return true;
}

bool Sim::hasChart(const Agent& a) const { return econ.maps >= 0 && (owns(a, econ.wantIndex(econ.maps)) || stored(a, econ.maps) >= 1.f); }

float Sim::pace(const Agent& a) const {
  if (a.onRock()) return 1.f;  // no chart helps there
  const Settlement& s = world.settlements[a.settlement];
  return dist2({a.x, a.y}, s.center) > s.radius * s.radius && hasChart(a) ? kChartPace : 1.f;
}

void Sim::advanceMovement(Agent& a, ThreadDelta& td, int32_t m) {
  float remaining = 1.45f * 60.f * pace(a);  // 1.45 m/s -> metres per sim minute
  while (remaining > 0.f && a.pathIdx < (int)a.path.size()) {
    Vec2 target = a.path[(size_t)a.pathIdx];
    float dx = target.x - a.x, dy = target.y - a.y;
    float d = std::sqrt(dx * dx + dy * dy);
    const float drag = a.pathIdx == a.faceLeg ? a.faceDrag : 1.f;
    if (d * drag <= remaining) {
      a.x = target.x;
      a.y = target.y;
      remaining -= d * drag;
      a.pathIdx++;
    } else {
      a.x += dx / d * remaining / drag;
      a.y += dy / d * remaining / drag;
      a.yaw = std::atan2(dy, dx);
      remaining = 0.f;
    }
  }
  if (a.pathIdx < (int)a.path.size()) return;
  // arrived
  a.moving = false;
  a.path.clear();
  a.pathIdx = 0;
  a.faceLeg = -1;
  if (a.moveTo == LOC_travel) {
    if (a.travelPhase == 0) {
      // reached the far town: look around for a while
      if (a.travelDest >= 0) td.guests.push_back({(int)a.id, a.travelDest});
      a.travelPhase = 1;
      a.activity = ACT_explore;
      a.busyUntil = m + 40;
      a.loc = LOC_none;
      a.locBuilding = -1;
    } else {
      // back home
      a.travelPhase = 0;
      a.travelDest = -1;
      a.loc = LOC_plaza;
      a.locBuilding = -1;
      a.activity = ACT_idle;
      a.exploreCooldownUntil = m + 1440;
      a.standing += 3.5f;
      a.skill = std::min(100.f, a.skill + 0.6f);
      a.purpose = std::min(100.f, a.purpose + 8.f);
    }
    return;
  }
  a.loc = a.moveTo;
  a.arrivedAt = m;
  a.locBuilding = a.moveBuilding;
  if (a.loc == LOC_work && a.moveBuilding != (a.afield || a.workB < 0 ? -1 : a.workB)) {  // sent somewhere else on the way
    a.loc = LOC_none, a.locBuilding = -1, a.activity = ACT_idle;
    return;
  }
  if (a.loc == LOC_home) a.locBuilding = a.homeB;
  else if (a.loc == LOC_work) a.locBuilding = a.afield ? -1 : a.workB;
  else if ((a.loc == LOC_plaza || a.loc == LOC_market) && a.moveBuilding < 0) a.locBuilding = -1;  // stall stays recorded
  a.activity = ACT_idle;
  a.room = -1, a.lying = false;  // placeIndoors() shows them to a room
  if (a.locBuilding >= 0 && a.locBuilding < (int)world.buildings.size() && !world.buildings[(size_t)a.locBuilding].rooms.empty()) return;
  // Nothing to enter: stand somewhere along its front instead of all piling onto one spot.
  if (a.locBuilding >= 0 && a.locBuilding < (int)world.buildings.size() && a.loc != LOC_plaza && a.loc != LOC_market) {
    const Building& bb = world.buildings[(size_t)a.locBuilding];
    const float fx = std::cos(bb.rot), fz = std::sin(bb.rot), tx = -fz, tz = fx;
    const float span = std::max(2.0f, std::min(bb.w, 14.f) * 0.5f + 0.6f);
    if (bb.yard) {  // anywhere in the yard where nothing stands
      for (int k = 0; k < 12; ++k) {
        const Vec2 l{(hashFloat((int)a.id, k, 31338) - 0.5f) * (bb.w - 1.f), (hashFloat((int)a.id, k, 31339) - 0.5f) * (bb.d - 1.f)};
        if (blockedInYard(bb, l, 0.45f)) continue;
        const Vec2 q = bb.toWorld(l.x, l.y);
        a.x = q.x, a.y = q.y;
        return;
      }
    }
    const float u = (hashFloat((int)a.id, 7, 31337) * 2.f - 1.f) * span;
    const float v = (hashFloat((int)a.id, 11, 31337) * 2.f - 1.f) * 1.3f;
    a.x = bb.doorX + tx * u + fx * v;
    a.y = bb.doorY + tz * u + fz * v;
  }
}

// ============================================================ tick

const DayStats& Sim::lastStats() const { return history_.empty() ? emptyStats_ : history_.back(); }

void Sim::logEvent(int level, const std::string& text) {
  std::lock_guard<std::mutex> lk(logMu_);
  events_.push_back({minute_, level, text});
  if (events_.size() > 60) events_.erase(events_.begin(), events_.begin() + 20);
  log.add(level, text);
}

std::vector<SimEvent> Sim::events() const {
  std::lock_guard<std::mutex> lk(logMu_);
  return events_;
}

int Sim::workersOf(int settlement, int job) const {
  int n = 0;
  for (auto& a : agents)
    if (a.alive && a.settlement == settlement && a.job == job) ++n;
  return n;
}

int Sim::structuresFor(int settlement, const std::string& structureId) const {
  int n = 0;
  for (auto& b : world.buildings)
    if (b.settlement == settlement && b.kind != BK_home && b.kind != BK_stall) n += b.structureId == structureId || jobs.likeOf(b.structureId) == structureId;
  return n;
}
int Sim::structuresIn(int settlement, const std::string& structureId) const { return world.countStructures(settlement, structureId); }

float Sim::foodDays(int settlement) const {
  if (settlement < 0 || settlement >= (int)world.settlements.size()) return 0.f;
  const Settlement& s = world.settlements[(size_t)settlement];
  double fu = 0;
  for (int f : econ.foods()) fu += (double)s.marketStock[(size_t)f] * econ.def(f).nutrition;
  return (float)(fu / std::max(1.0, (double)s.population));
}

int Sim::pickStall(Agent& a, bool foodOnly) const {
  if (a.settlement >= world.settlements.size()) return -1;
  const Settlement& s = livesIn(a);
  int cand[32];
  int n = 0;
  for (int bi : s.marketStalls) {
    if (bi < 0 || bi >= (int)world.buildings.size()) continue;
    const Building& b = world.buildings[(size_t)bi];
    if (b.stallRes < 0 || b.stallRes >= econ.count()) continue;
    if (foodOnly && !econ.def(b.stallRes).food) continue;
    if (n < 32) cand[n++] = bi;
  }
  if (n == 0) return -1;
  return cand[a.rng.next() % (uint64_t)n];
}

void Sim::startPatrolLeg(Agent& a) {
  const int sid = a.settlement;
  if (sid < 0 || sid >= (int)world.settlements.size()) return;
  const Settlement& s = world.settlements[(size_t)sid];
  if (s.streets.size() < 2) return;
  const int outside = world.villageNear(sid, {a.x, a.y});  // some live in a village
  const int from = outside >= 0 ? world.villages[(size_t)outside].townNode : nearestStreetNode(s, a.x, a.y);
  int to = (int)(a.rng.next() % (uint64_t)s.streets.size());
  if (to == from) to = (from + 1 + (int)(a.rng.next() % 3u)) % (int)s.streets.size();
  std::vector<int> nodes;
  streetPath(sid, from, to, nodes);
  a.path.clear();
  a.path.push_back({a.x, a.y});
  if (outside >= 0) world.way(sid, outside, nearestStreetNode(world.villages[(size_t)outside], a.x, a.y), -1, from, a.path);
  for (int nd : nodes) a.path.push_back(s.streets[(size_t)nd].p);
  // streetPath() already ends with `to`; pushing it again left a duplicate, collinear waypoint.
  a.pathIdx = 0;
  a.moving = true;
  a.moveTo = LOC_none;
  a.room = -1, a.lying = false;
  a.moveBuilding = -1;
  a.loc = LOC_none;
  a.locBuilding = -1;
  a.activity = ACT_walk;
  a.busyUntil = 0;
}

void Sim::policePatrolTick(Agent& a, ThreadDelta& td, int32_t m) {
  const int sid = a.settlement;
  td.order[sid] += 1.5f * (1.f + 0.1f * (float)a.rank) * (100.f - world.settlements[(size_t)sid].safety) / 40.f;
  streetWage(a, td);
  (void)m;
}

void Sim::setHour(int h) {
  minute_ = (minute_ / kMinutesPerDay) * kMinutesPerDay + std::clamp(h, 0, 23) * 60;
  settleLanterns();
  settleBoats();
  candles.settle(*this);
}

// The lamplighter goes from lantern to lantern, lighting them at dusk and putting them out at dawn. They keep
// to the pace of a Body, so that somebody watching sees each lantern change when they have come to it.
void Sim::lampRound(Agent& a, ThreadDelta& td, int32_t m) {
  streetWage(a, td);
  Settlement& s = world.settlements[a.settlement];
  const bool want = hour() >= 12;
  if (a.moving || a.travelPhase != 0 || a.chatUntil > m) return;
  if (a.hunger > 78.f && a.lampAt < 0 && a.larder >= 1.f) {  // home for a meal, and out again
    if (a.loc != LOC_home) startMove(a, LOC_home, a.homeB);
    else if (a.busyUntil <= m) doEat(a, td, m);
    return;
  }
  const Vec2 at{a.x, a.y};
  if (a.lampAt >= 0) {
    StreetLantern& l = s.lanterns[(size_t)a.lampAt];
    if (l.lit != want && dist2(l.stand, at) < 1.f) {
      a.activity = ACT_work;
      a.yaw = std::atan2(l.pos.y - at.y, l.pos.x - at.x);
      if (m < a.lampDue) return;
      if (want && !fillLantern(a.settlement, td)) l.dry = true;
      else l.lit = want;
      a.lampAt = -1;
      return;  // and a look at the work
    }
    a.lampAt = -1;
  }
  float best = 1e30f;
  const int end = std::min(a.lampEnd, (int)s.lanterns.size());
  for (int i = a.lampFirst; i < end; ++i) {
    StreetLantern& l = s.lanterns[(size_t)i];
    if (!want) l.dry = false;  // another night, another try
    const float d = dist2(l.stand, at);
    if (l.lit != want && !l.dry && d < best) best = d, a.lampAt = i;
  }
  if (a.lampAt < 0) {  // all done
    if (a.loc != LOC_home) startMove(a, LOC_home, a.homeB);
    return;
  }
  const Vec2 to = s.lanterns[(size_t)a.lampAt].stand;
  a.path.assign(1, at);
  if (a.room >= 0 && a.locBuilding >= 0) {
    const Building& b = world.buildings[(size_t)a.locBuilding];
    a.path.push_back({b.doorX, b.doorY});
  }
  const size_t out = a.path.size() - 1;
  const Vec2 set = a.path.back();
  const int outside = world.villageNear(a.settlement, set);
  world.way(a.settlement, outside, nearestStreetNode(world.place(a.settlement, outside), set.x, set.y), -1, nearestStreetNode(s, to.x, to.y), a.path);
  a.path.push_back(to);
  world.straighten(a.path, out);
  float len = 0;
  for (size_t i = 1; i < a.path.size(); ++i) len += dist(a.path[i - 1], a.path[i]);
  a.pathIdx = 0;
  a.moving = true;
  a.moveTo = LOC_none;
  a.moveBuilding = a.locBuilding = -1;
  a.room = -1, a.lying = false;
  a.loc = LOC_none;
  a.activity = ACT_walk;
  a.lampDue = m + 3 + (int32_t)std::min(90.f, len / 2.4f);
  a.busyUntil = a.lampDue;
}

// Oil for one night, from the market and at the town's expense.
bool Sim::fillLantern(int sid, ThreadDelta& td) const {
  if (econ.lampOil < 0) return true;
  const float need = econ.def(econ.lampOil).lampNight;
  const size_t base = (size_t)sid * (size_t)econ.count();
  auto there = [&](int k) { return snapshot_[base + (size_t)k] + td.stock[base + (size_t)k] >= need; };
  int oil = econ.lampOil;
  for (int k : econ.kindsOf(oil))  // the cheapest that is to be had, of fish or of linseed
    if (there(k) && (!there(oil) || priceOf(sid, k) < priceOf(sid, oil))) oil = k;
  const size_t i = base + (size_t)oil;
  td.demand[i] += need;
  if (!there(oil)) return ++td.used.dry, false;
  const double cost = (double)need * priceOf(sid, oil);
  td.stock[i] -= need, td.retail[i] += need;
  td.marketCoin[(size_t)sid] += cost, td.treasury[(size_t)sid] -= cost;
  return ++td.used.filled, true;
}

void Sim::shareLanterns() {
  std::vector<std::vector<Agent*>> lighters(world.settlements.size());
  for (auto& a : agents)
    if (a.alive && jobs.occ(a.occ).shift == SHIFT_lamps) lighters[a.settlement].push_back(&a);
  for (size_t t = 0; t < lighters.size(); ++t) {
    const int n = (int)lighters[t].size(), lamps = (int)world.settlements[t].lanterns.size();
    for (int k = 0; k < n; ++k) {
      Vec2 mid;  // each stretch goes to whoever lives nearest to it, so that the round starts at their door
      const int from = lamps * k / n, to = lamps * (k + 1) / n;
      for (int i = from; i < to; ++i) mid.x += world.settlements[t].lanterns[(size_t)i].pos.x / (float)(to - from), mid.y += world.settlements[t].lanterns[(size_t)i].pos.y / (float)(to - from);
      auto away = [&](const Agent* x) {
        const Building& h = world.buildings[(size_t)x->homeB];
        return dist2({h.doorX, h.doorY}, mid);
      };
      std::iter_swap(lighters[t].begin() + k, std::min_element(lighters[t].begin() + k, lighters[t].end(), [&](const Agent* x, const Agent* y) { return away(x) < away(y); }));
      Agent& a = *lighters[t][(size_t)k];
      a.lampFirst = lamps * k / n, a.lampEnd = lamps * (k + 1) / n;
      a.lampAt = -1;
    }
  }
}

void Sim::settleLanterns() {
  const float h = (float)hour() + (float)minuteOfHour() / 60.f;
  for (auto& a : agents) {
    if (!a.alive || jobs.occ(a.occ).shift != SHIFT_lamps) continue;
    auto& all = world.settlements[a.settlement].lanterns;
    const int end = std::min(a.lampEnd, (int)all.size());
    for (int i = a.lampFirst; i < end; ++i) {
      const float f = (float)(i - a.lampFirst + 1) / (float)(end - a.lampFirst);
      all[(size_t)i].dry = false;
      all[(size_t)i].lit = h < 4.5f + 3.f * f || h > 17.5f + 3.f * f;
    }
  }
}

void Sim::streetWage(Agent& a, ThreadDelta& td) {
  const int sid = a.settlement;
  const float wage = postWage(a);
  a.coin += wage;
  td.treasury[sid] -= wage, td.wagesPaid[sid] += wage, td.wagesDue[sid] += fullWage(a);
  if (a.skill < 85.f) a.skill = std::min(85.f, a.skill + 0.004f);
  a.standing += 0.016f;
  a.belonging = std::min(100.f, a.belonging + 0.2f);
  a.purpose = std::min(100.f, a.purpose + 0.003f);
}

bool Sim::knows(const Agent& a, const Agent& b) const {
  if (a.homeB == b.homeB) return true;                          // neighbours and family
  if (a.job == b.job && ((a.id + b.id) % 3u) == 0u) return true; // guild mates
  return ((a.id * 31u + b.id * 17u) % 11u) == 0u;               // old friends
}

void Sim::streetChats(int32_t m) {
  // Walkers who know each other and pass within a couple of metres stop for a few minutes' talk.
  const float kR = 3.2f, kCell = 6.f;
  struct CellHash {
    size_t operator()(int64_t k) const { return (size_t)((uint64_t)k * 0x9E3779B97F4A7C15ull >> 17); }
  };
  // Who talks to whom depends on the order the cells come in, and that on the map: so it stays one, with its nodes in one piece of memory.
  static thread_local std::vector<std::byte> roomKept(4 << 20);
  auto& room = roomKept;
  std::pmr::monotonic_buffer_resource pieces(room.data(), room.size());
  std::pmr::unordered_map<int64_t, std::pmr::vector<int>, CellHash> grid(&pieces);
  auto key = [&](int sx, int sz) { return ((int64_t)sx << 32) ^ (int64_t)(uint32_t)sz; };
  auto about = [&](const Agent& a) {
    if (!a.alive || a.inCombat || a.spell || a.travelPhase != 0 || a.listening >= 0 || a.onStage || a.onRock()) return false;
    return (a.moving && (a.activity == ACT_walk || a.activity == ACT_social)) || (!a.moving && (a.loc == LOC_plaza || a.loc == LOC_tavern) && a.activity != ACT_sleep);
  };
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  sift(some, [&](const Agent& a) { return (a.chatUntil > m && a.chatWith != 0) || about(a); });
  for (const int i : some) {
    Agent& a = agents[(size_t)i];
    if (a.chatUntil > m && a.chatWith != 0 && a.chatWith < agents.size()) {
      const Agent& b = agents[a.chatWith];  // the other one has left (see startMove): no talking to the air
      if (!b.alive || b.chatWith != a.id || b.chatUntil <= m) a.chatUntil = 0, a.chatWith = 0;
    }
    if (!a.alive || a.inCombat || a.spell || a.travelPhase != 0 || a.chatUntil > m || a.listening >= 0 || a.onStage || a.onRock()) continue;
    const bool walking = a.moving && (a.activity == ACT_walk || a.activity == ACT_social);
    const bool atSquare = !a.moving && (a.loc == LOC_plaza || a.loc == LOC_tavern) && a.activity != ACT_sleep;
    if (!walking && !atSquare) continue;
    grid[key((int)(a.x / kCell), (int)(a.y / kCell))].push_back((int)i);
  }
  if (grid.empty()) return;
  int chats = 0;
  // Who is near enough to an acquaintance: nothing that a chat changes, so all threads look for it.
  using Cell = std::pair<const int64_t, std::pmr::vector<int>>;
  static thread_local std::vector<const Cell*> cellsKept;
  auto& cells = cellsKept;
  static thread_local std::vector<std::vector<std::pair<int, int>>> meetsKept;
  auto& meets = meetsKept;
  cells.clear();
  for (auto& kv : grid) cells.push_back(&kv);
  constexpr size_t kPart = 32;
  const size_t parts = (cells.size() + kPart - 1) / kPart;
  if (meets.size() < parts) meets.resize(parts);
  pool.parallelFor(parts, 1, [&](size_t c, int) {
   auto& mine = meets[c];
   mine.clear();
   for (size_t q = c * kPart; q < std::min(cells.size(), (c + 1) * kPart); ++q) {
    const Cell& kv = *cells[q];
    const int sx = (int)(kv.first >> 32), sz = (int)(int32_t)(kv.first & 0xFFFFFFFF);
    const auto& here = kv.second;
    for (int dx = -1; dx <= 1; ++dx)
      for (int dz = -1; dz <= 1; ++dz) {
        if (dx < 0 || (dx == 0 && dz < 0)) continue;  // each cell pair once
        auto it = grid.find(key(sx + dx, sz + dz));
        if (it == grid.end()) continue;
        const auto& other = it->second;
        const bool same = (dx == 0 && dz == 0);
        for (size_t ia = 0; ia < here.size(); ++ia) {
          for (size_t ib = same ? ia + 1 : 0; ib < other.size(); ++ib) {
            Agent& A = agents[(size_t)here[ia]];
            Agent& B = agents[(size_t)other[ib]];
            const float ddx = B.x - A.x, ddy = B.y - A.y;
            if (ddx * ddx + ddy * ddy > kR * kR) continue;
            if (!knows(A, B)) continue;
            mine.push_back({here[ia], other[ib]});
          }
        }
      }
   }
  });
  for (size_t c = 0; c < parts; ++c)
    for (const auto& [ia, ib] : meets[c]) {
            Agent& A = agents[(size_t)ia];
            Agent& B = agents[(size_t)ib];
            if (A.chatUntil > m || B.chatUntil > m) continue;
            const float ddx = B.x - A.x, ddy = B.y - A.y;
            if (grudges.between(A.person, B.person)) {
              grudges.passBy(A.person, B.person, m);
              continue;
            }
            const int32_t until = m + 4 + (int32_t)(hash64(A.id * 131u + B.id) % 5u);
            A.chatUntil = B.chatUntil = until;
            A.chatWith = B.id;
            B.chatWith = A.id;
            A.chatYaw = std::atan2(ddy, ddx);
            B.chatYaw = std::atan2(-ddy, -ddx);
            ++chats;
            if (grudges.talk(*this, A, B, until)) continue;  // it did neither of them good
            A.belonging = std::min(100.f, A.belonging + 3.5f);
            B.belonging = std::min(100.f, B.belonging + 3.5f);
            A.purpose = std::min(100.f, A.purpose + 0.3f);
            B.purpose = std::min(100.f, B.purpose + 0.3f);
            if (chats > 4000) return;
    }
}

void Sim::tick() {
  if (agents.empty() || world.settlements.empty()) return;
  if (reloadFlag_.load()) pollReload();
  if (structuresSeen_ != world.buildings.size()) refreshStructures();
  updatePlayerSettlement();
  double t0 = util::nowSeconds();
  const int32_t m = minute_;
  const int hour = (m / 60) % 24;
  const bool night = (hour >= 21 || hour < 6);
  const int day = m / 1440;
  const int sidN = (int)world.settlements.size();
  const int R = econ.count();

  snapshot_.assign((size_t)sidN * (size_t)R, 0.f);
  for (int s = 0; s < sidN; ++s)
    for (int r = 0; r < R; ++r) snapshot_[(size_t)s * R + r] = world.settlements[(size_t)s].marketStock[(size_t)r];

  pool.parallelFor(chunkDeltas_.size(), 4, [&](size_t c, int) {
    ThreadDelta& td = chunkDeltas_[c];
    for (auto* v : {&td.stock, &td.demand, &td.supply, &td.services, &td.retail})
      std::fill(v->begin() + (size_t)td.sid0 * R, v->begin() + (size_t)(td.sid0 + td.sidN) * R, 0.f);
    td.sold = td.minted = td.clipped = 0;
    td.mended = 0;
    std::fill(td.marketCoin.begin(), td.marketCoin.end(), 0.0);
    std::fill(td.treasury.begin(), td.treasury.end(), 0.0);
    std::fill(td.wagesDue.begin(), td.wagesDue.end(), 0.0);
    std::fill(td.wagesPaid.begin(), td.wagesPaid.end(), 0.0);
    std::fill(td.foodProd.begin(), td.foodProd.end(), 0.0);
    std::fill(td.foodCons.begin(), td.foodCons.end(), 0.0);
    std::fill(td.empties.begin(), td.empties.end(), 0.f);
    std::fill(td.coinSpent.begin(), td.coinSpent.end(), 0.0);
    std::fill(td.relief.begin(), td.relief.end(), 0);
    std::fill(td.deaths.begin(), td.deaths.end(), 0);
    std::fill(td.order.begin(), td.order.end(), 0.f);
    td.meals = 0;
    td.hot = td.cold = td.tavernHot = td.tavernCold = 0, td.fuelForMeals = 0;
    td.used = {};
    td.promotions = 0;
  });

  townFood_.resize((size_t)sidN), breadPrice_.resize((size_t)sidN);
  for (int s = 0; s < sidN; ++s) townFood_[(size_t)s] = foodDays(s), breadPrice_[(size_t)s] = priceOf(s, econ.foods()[0]);

  const size_t nChunks = chunkDeltas_.size();
  // With a card all notice, then all think, then all act. Otherwise each does the three in one go, which spares the CPU
  // fetching everybody twice. act() sees to it that both come to the same.
  auto everybody = [&](auto&& each) {
    pool.parallelFor(nChunks, 1, [&](size_t c, int) {
      const size_t b = c * (size_t)chunkSize_, e = std::min(agents.size(), b + (size_t)chunkSize_);
      for (size_t i = b; i < e; ++i) each(agents[i], chunkDeltas_[c]);
    });
  };
  auto present = [](const Agent& a) { return a.alive && !a.inCombat && !a.spell; };
  if (card_) {
    everybody([&](Agent& a, ThreadDelta& td) {
      if (present(a)) notice(a, td, m, hour, night, onDuty(a, hour), day);
      else a.minuteOf = MI_none, a.runOut = -1, minds.rest(a.id);
    });
    if (std::string why; !card_->think(minds, why)) {
      log.error("Thinking on the CPU from now on: " + why);
      card_.reset();
      everybody([&](Agent& a, ThreadDelta&) {
        if (a.minuteOf == MI_acts) minds.think(a.id);
      });
    }
    everybody([&](Agent& a, ThreadDelta& td) { act(a, td, m, hour, onDuty(a, hour)); });
  } else {
    everybody([&](Agent& a, ThreadDelta& td) {
      if (!present(a)) return;
      const bool shift = onDuty(a, hour);
      notice(a, td, m, hour, night, shift, day);
      act(a, td, m, hour, shift);
    });
  }

  // deterministic aggregation (chunk order, then settlement order)
  // ware by ware, each thread some of the wares: the chunks are still added up in order
  pool.run((size_t)R, std::max<size_t>(1, (size_t)R / 16 + 1), [&](size_t from, size_t to, int) {
    for (auto& td : chunkDeltas_)
      for (int s = td.sid0; s < td.sid0 + td.sidN; ++s) {
        Settlement& S = world.settlements[(size_t)s];
        const size_t at = (size_t)s * (size_t)R;
        float *stock = S.marketStock.data(), *demand = S.demandToday.data(), *supply = S.supplyToday.data(), *sold = retail_.data() + at;
        double* coin = serviceCoin_.data() + at;
        const float *dStock = td.stock.data() + at, *dDemand = td.demand.data() + at, *dSupply = td.supply.data() + at, *dCoin = td.services.data() + at, *dSold = td.retail.data() + at;
        for (size_t r = from; r < to; ++r) {
          const float v = stock[r] + dStock[r];
          stock[r] = v < 0.f ? 0.f : v;
        }
        for (size_t r = from; r < to; ++r) demand[r] += dDemand[r];
        for (size_t r = from; r < to; ++r) supply[r] += dSupply[r];
        for (size_t r = from; r < to; ++r) coin[r] += dCoin[r];
        for (size_t r = from; r < to; ++r) sold[r] += dSold[r];
      }
  });
  for (auto& td : chunkDeltas_) {
    daySold_ += td.sold, harbour.tally.minted += td.minted, harbour.tally.clipped += td.clipped;
    mended_ += td.mended;
    for (auto& [who, town] : td.guests) {  // the town hall gives something for the news and letters they bring
      const double gift = std::clamp(world.settlements[(size_t)town].treasury, 0.0, kTidings);
      world.settlements[(size_t)town].treasury -= gift, agents[(size_t)who].coin += (float)gift;
    }
    td.guests.clear();
    for (int s = td.sid0; s < td.sid0 + td.sidN; ++s) {
      Settlement& S = world.settlements[(size_t)s];
      S.marketCoin += td.marketCoin[(size_t)s];
      S.treasury += td.treasury[(size_t)s];
      S.wagesDue += td.wagesDue[(size_t)s];
      S.wagesPaid += td.wagesPaid[(size_t)s];
      S.foodProducedToday += td.foodProd[(size_t)s];
      S.foodConsumedToday += td.foodCons[(size_t)s];
      S.empties += td.empties[(size_t)s];
      S.safety = std::clamp(S.safety + td.order[(size_t)s] * 0.00030f, 0.f, 100.f);
      S.reliefToday += td.relief[(size_t)s];
      dayRelief_ += td.relief[(size_t)s];
      dayDeaths_ += td.deaths[(size_t)s];
    }
    dayMeals_ += td.meals;
    used.visits += td.used.visits, used.doses += td.used.doses, used.bandages += td.used.bandages, used.atHome += td.used.atHome, used.elixirs += td.used.elixirs, used.filled += td.used.filled, used.dry += td.used.dry;
    used.water += td.used.water, used.carried += td.used.carried;
    hearths.hot += td.hot, hearths.cold += td.cold, hearths.tavernHot += td.tavernHot, hearths.tavernCold += td.tavernCold, hearths.fuelForMeals += td.fuelForMeals;
    dayPromotions_ += td.promotions;
    for (int s = 0; s < sidN; ++s) {
      dayFoodProd_ += td.foodProd[(size_t)s];
      dayFoodCons_ += td.foodCons[(size_t)s];
    }
    promotionsTotal_ += td.promotions;
  }

  admitVisitors(m);
  shows.minute(*this);
  taverns.minute(*this);
  movePitches();
  tables.minute(*this);
  sailBoats();
  if (m % 60 == 0) changePlaces();
  if (m % 60 == 0) placeOrders(m), placeDrives(m);
  harbour.minute(*this);
  runOrders(m);
  stables.minute(*this);
  runDrives(m);
  dairy.minute(*this);
  clothes.minute(*this);
  candles.minute(*this);
  hearths.minute(*this);
  foraging.minute(*this);
  hunting.minute(*this);
  outfitters.minute(*this);
  rustlers.minute(*this);
  thefts.minute(*this);
  expeditions.minute(*this);
  gold.minute(*this);
  nobility.minute(*this);
  planning.minute(*this);
  debts.minute(*this);
  contracts.minute(*this);
  apprentices.minute(*this);
  elders.minute(*this);
  grudges.minute(m);
  streetChats(m);
  player.hunger = std::min(100.f, player.hunger + 100.f / (float)kMinutesPerDay);
  if (player.hunger < 90.f) player.health = std::min(100.f, player.health + 0.12f);  // wounds close in half a day
  player.bounty = std::max(0.f, player.bounty - 1.f / 60.f);                          // and crimes are forgotten, slowly

  minute_++;
  ticksRun_++;
  simMsTotal_ += (util::nowSeconds() - t0) * 1000.0;
  if (minute_ % kMinutesPerDay == 0) finishDay();
}

void Sim::finishDay() {
  diplomacy.passDay(minute_);
  DayStats d;
  settleOrders();
  settleDrives();
  debts.settleRounds(*this);
  contracts.settle(*this);
  elders.settle(*this);
  dairy.settle(*this);
  foraging.settle(*this);
  outfitters.settle(*this);
  rustlers.settle(*this);
  thefts.settle(*this);
  familyNight(d);
  comforts.night(*this);
  grudges.night(*this);
  shareLanterns();
  d.day = minute_ / kMinutesPerDay;
  d.promotions = dayPromotions_;
  d.deaths = dayDeaths_;
  d.relief = dayRelief_;
  d.destitute = dayRelief_;
  hearths.countMeals(*this);
  double sh = 0, shl = 0, ssec = 0, sbel = 0, sest = 0, spur = 0, scoin = 0;
  int alive = 0;
  int totalDeaths = 0;
  std::vector<int> alivePer((size_t)world.settlements.size(), 0);
  for (auto& a : agents) {
    if (!a.alive) continue;
    ++alive;
    alivePer[a.settlement]++;
    sh += a.hunger;
    shl += a.health;
    ssec += needValue(a, NEED_security);
    sbel += a.belonging;
    sest += needValue(a, NEED_esteem);
    spur += a.purpose;
    scoin += a.coin;
    if (!salaried(jobs.occ(a.occ))) d.idleMakers += a.shortOf, d.poorMakers += a.coin < 2.f;
    a.mealsToday = 0;
    wearOut(a);
  }
  elders.night(*this);
  apprentices.night(*this);
  leases.night(*this);  // the houses live on it
  nobility.night(*this);
  feuds.night(*this);
  planning.night(*this);
  livestock.night(*this);
  stables.night(*this);
  arms.night(*this);
  heirlooms.night(*this);
  dairy.night(*this);
  outfitters.night(*this);
  clothes.night(*this);
  candles.night(*this);
  hearths.night(*this);
  liftPits();
  cellars.night(*this);
  foraging.night(*this);
  mines.night(*this);
  hoards.night(*this);
  woodland.night(*this);
  hunting.night(*this);
  sales.retail(*this, retail_);
  for (auto& s : world.settlements)
    for (int r = 0; r < econ.count(); ++r) {
      const float sold = retail_[(size_t)s.id * (size_t)econ.count() + (size_t)r];
      s.empties += sold * econ.def(r).cask;
      if (!econ.def(r).food) continue;
      larderTally.meals += sold * econ.def(r).nutrition;
      if (econ.def(r).raw) larderTally.pottage += sold * econ.def(r).nutrition;
    }
  returnBarrels();
  spoil();
  std::fill(retail_.begin(), retail_.end(), 0.f);
  sellToMarket();
  advanceCorn();
  sales.night(*this);
  contracts.night(*this);
  debts.night(*this);
  pets.feed(*this);
  pets.night(*this);
  harbour.night(*this);
  settlePrices();
  tradeBetweenTowns();
  remedies.night(*this);
  changeTrades();
  taverns.night(*this);
  for (Agent& a : agents)
    if (a.alive) giveProgram(a, false);  // some have come of age
  planWork();
  expeditions.night(*this);
  gold.night(*this);  // before the budgets, which forget what the wages came to
  planning.placeBuilders(*this);
  d.tradeChanges = dayTradeChanges_;
  d.goodsSold = (float)daySold_;
  d.makerSales = (float)dayMakerSales_;
  d.orders = dayOrders_;
  d.hauled = (float)dayHauled_;
  double avg = alive > 0 ? 1.0 / alive : 0.0;
  d.population = alive;
  d.avgHunger = (float)(sh * avg);
  d.avgHealth = (float)(shl * avg);
  d.avgSecurity = (float)(ssec * avg);
  d.avgBelonging = (float)(sbel * avg);
  d.avgEsteem = (float)(sest * avg);
  d.avgPurpose = (float)(spur * avg);
  d.avgCoin = (float)(scoin * avg);
  d.foodProduced = (float)dayFoodProd_;
  d.foodConsumed = (float)dayFoodCons_;
  double food = 0, minDays = 1e9, order = 0;
  for (auto& s : world.settlements) {
    double fu = 0;
    for (int f : econ.foods()) fu += (double)s.marketStock[(size_t)f] * econ.def(f).nutrition;
    food += fu;
    s.population = alivePer[(size_t)s.id];
    s.villagers = 0;
    minDays = std::min(minDays, fu / std::max(1.0, (double)s.population));
    order += s.safety;
    // a part of the market's coin flows to the town treasury as market tax
    double tax = s.marketCoin * 0.14;
    s.marketCoin -= tax;
    s.treasury += tax;
    s.taxRevenue += tax;
    budget(s);
    s.safety = std::max(35.f, s.safety - 0.6f);
    s.foodProducedToday = s.foodConsumedToday = 0;
    s.reliefToday = 0;
    totalDeaths += s.deaths;
  }
  d.foodStock = (float)food;
  d.foodDays = (float)minDays;
  d.order = (float)(order / std::max<size_t>(1, world.settlements.size()));
  for (auto& v : world.villages) v.population = 0;
  for (auto& a : agents)
    if (const int v = a.alive ? villageOf(a) : -1; v >= 0) ++world.villages[(size_t)v].population, ++world.settlements[(size_t)a.settlement].villagers;
  history_.push_back(d);
  if (history_.size() > 2000) history_.erase(history_.begin(), history_.begin() + 500);
  resetDayAccumulators();
  (void)totalDeaths;
}

// ============================================================ the market: prices, trade between towns, changing trades

float Sim::priceOf(int settlement, int res) const {
  const float list = econ.def(res).price;
  if (settlement < 0 || settlement >= (int)world.settlements.size()) return list;
  const std::vector<float>& mul = world.settlements[(size_t)settlement].priceMul;
  return (size_t)res < mul.size() ? list * mul[(size_t)res] : list;
}

// Everybody has their own taste, and it stays the same: some would always rather have silver than wood. What most people have
// (stock-per-capita) is what most would choose, a little more of them when it is cheap, and nobody spends all they can spare on
// a finer one.
int Sim::kindFor(const Agent& a, int res, float budget) const {
  const std::vector<int>& kinds = econ.kindsOf(res);
  if (kinds.size() < 2) return res;
  int cheapest = kinds[0];
  for (int k : kinds)
    if (priceOf(a.settlement, k) < priceOf(a.settlement, cheapest)) cheapest = k;
  constexpr float kPart = 0.6f;
  auto weight = [&](int k) {
    const float price = priceOf(a.settlement, k), usual = econ.def(k).price;
    if (k != cheapest && price > budget * kPart) return 0.f;
    return (econ.def(k).stockPerCapita + 1e-7f) * (usual / price) * (usual / price);
  };
  float sum = 0;
  for (int k : kinds) sum += weight(k);
  float at = sum * hashFloat((int)a.id, econ.base(res), world.params.seed + 79u);
  for (int k : kinds)
    if ((at -= weight(k)) < 0.f) return k;
  return cheapest;
}

int Sim::ownKind(const Agent& a, size_t want) const {
  const std::vector<int>& kinds = econ.kindsOf(econ.wants()[want]);
  return want < a.made.size() && a.made[want] < kinds.size() ? kinds[a.made[want]] : kinds[0];
}

void Sim::giveKind(Agent& a, size_t want, int res) const {
  const std::vector<int>& kinds = econ.kindsOf(econ.wants()[want]);
  if (a.made.size() != econ.wants().size()) a.made.resize(econ.wants().size(), 0);
  if (const auto it = std::find(kinds.begin(), kinds.end(), res); it != kinds.end()) a.made[want] = (uint8_t)(it - kinds.begin());
}

int Sim::madeOf(const Agent& a) const {
  int choice = 0;
  for (auto& in : jobs.occ(a.occ).inputs) {
    if (!in.picks) continue;
    float most = stored(a, in.res) / in.qty;  // as in doWork: whatever they have most of
    for (int k = 1; k <= (int)in.instead.size(); ++k)
      if (const float d = stored(a, in.instead[(size_t)k - 1].first) / in.instead[(size_t)k - 1].second; d > most) most = d, choice = k;
    break;
  }
  return choice;
}

int Sim::playerHas(int res) const {
  int n = 0;
  if (res >= 0)
    for (int k : econ.kindsOf(res))
      if ((size_t)k < player.goods.size()) n += player.goods[(size_t)k];
  return n;
}

// The cheapest first.
std::vector<Ware> Sim::playerGives(int res, int qty) {
  std::vector<Ware> given;
  std::vector<int> kinds = econ.kindsOf(res);
  std::sort(kinds.begin(), kinds.end(), [&](int x, int y) { return econ.def(x).price < econ.def(y).price; });
  for (int k : kinds)
    if ((size_t)k < player.goods.size()) {
      const int n = std::min(qty, player.goods[(size_t)k]);
      player.goods[(size_t)k] -= n, qty -= n;
      if (n > 0) given.push_back({k, (float)n});
    }
  return given;
}

float Sim::outputPrice(int settlement, const Occupation& o) const {
  float now = 0, list = 0;
  for (auto& out : o.meanOut) {
    now += out.qty * priceOf(settlement, out.res);
    list += out.qty * econ.def(out.res).price;
  }
  return list > 0 ? now / list : 1.f;
}

// How much of one food a town likes to keep in store: its share of the granary the world began with.
float Sim::foodTarget(const Settlement& s, int food) const {
  return econ.storeDays(food, std::max(5.f, world.params.initialFoodDays)) * (float)s.population / econ.def(food).nutrition;
}

// Each night the market looks at what was asked for and what is left on the shelves, and moves its prices.
void Sim::settlePrices() {
  std::vector<float> made((size_t)econ.count()), worn(made.size());
  for (auto& s : world.settlements) {
    // what the makers of a ware all over the island work with, at today's price here: it goes into what they ask
    std::fill(made.begin(), made.end(), 0.f), std::fill(worn.begin(), worn.end(), 0.f);
    for (int o = 0; remedies.rules.toolPart > 0 && o < jobs.occCount(); ++o) {
      int hands = 0;
      for (auto& t : world.settlements) hands += t.occCounts[(size_t)o];
      const Occupation& oc = jobs.occ(o);
      const float dearer = oc.tool < 0 ? 0.f : std::max(0.f, s.priceMul[(size_t)oc.tool] - 1.f);
      for (auto& i : oc.meanOut)
        if (!i.resold && hands) made[(size_t)i.res] += (float)hands * i.qty, worn[(size_t)i.res] += (float)hands * i.qty * dearer;
    }
    for (int r = 0; r < econ.count(); ++r) {
      const size_t i = (size_t)r;
      const ResourceDef& rd = econ.def(r);
      s.demandAvg[i] += (s.demandToday[i] - s.demandAvg[i]) * 0.15f;
      s.supplyAvg[i] += (s.supplyToday[i] - s.supplyAvg[i]) * 0.15f;
      s.demandToday[i] = s.supplyToday[i] = 0;
      if (r == econ.coinage) continue;  // a coin is worth a coin
      float want;
      const float stock = s.marketStock[i] + shelves_[(size_t)s.id * (size_t)econ.count() + i];  // on the stalls and with the makers
      if (rd.food) {
        // what lies in the barns is the farmers' winter, and does not press on the price
        want = std::clamp(foodTarget(s, r) / std::max(1.f, s.marketStock[i]), 0.6f, 1.8f);
      } else {
        // shelves should hold a fortnight of goods, or half a day of a service
        const float target = s.demandAvg[i] * (rd.service ? 0.5f : rd.keeps > 0 ? std::min(15.f, 0.45f * rd.keeps) : 15.f) + 1.f;
        want = std::clamp(std::sqrt(target / (stock + 1.f)), 0.4f, 3.f);
        if (stock < 1.f && !rd.inSeason(month())) want = 1.f;  // nobody bids for strawberries in winter
      }
      if (rd.assize && econ.grain >= 0) {  // the town sets the price of bread by that of corn, whatever the bakers say, and allows a little more when it is short
        const float target = rd.food ? foodTarget(s, r) : s.demandAvg[i] * 0.45f * rd.keeps + 1.f;
        want = s.priceMul[(size_t)econ.grain] * std::clamp(std::sqrt(target / (stock + 1.f)), 1.f, 1.25f);
        s.priceMul[i] += (want - s.priceMul[i]) * 0.5f;
        continue;
      }
      if (!rd.service && made[i] > 0) want *= 1.f + remedies.rules.toolPart * worn[i] / made[i];
      s.priceMul[i] += (want - s.priceMul[i]) * 0.12f;
      if (rd.service) s.marketStock[i] *= 0.4f;  // yesterday's shave cannot be sold today
    }
  }
}

// Carters and boatmen even out plenty and want: goods flow towards the towns that use them, and are paid for.
void Sim::tradeBetweenTowns() {
  const size_t n = world.settlements.size();
  if (n < 2) return;
  std::vector<float> need(n), move(n);
  std::vector<double> value(n, 0.0), out(n, 0.0);
  double haulNeed = 0, haulHave = 0;
  if (econ.haulage >= 0)
    for (auto& s : world.settlements) haulHave += s.supplyAvg[(size_t)econ.haulage];
  std::vector<std::vector<float>> plan((size_t)econ.count());
  for (int r = 0; r < econ.count(); ++r) {
    const ResourceDef& rd = econ.def(r);
    if (rd.service || rd.shopOnly) continue;  // the shop sends its own (Outfitters::night)
    const size_t i = (size_t)r;
    double stock = 0, sum = 0;
    for (size_t k = 0; k < n; ++k) {
      const Settlement& s = world.settlements[k];
      need[k] = rd.food ? (float)s.population : s.demandAvg[i] * 15.f + 0.0005f * (float)s.population;
      stock += s.marketStock[i];
      sum += need[k];
    }
    if (stock < 1.0 || sum <= 0) continue;
    std::vector<float>& mv = plan[i];
    mv.assign(n, 0.f);
    if (!rd.food && stock < 2.0 * (double)n) {
      // rare wares travel whole, one at a time, to the town that wants them most
      size_t to = 0, from = 0;
      auto gap = [&](size_t k) { return stock * need[k] / sum - world.settlements[k].marketStock[i]; };
      for (size_t k = 1; k < n; ++k) {
        if (gap(k) > gap(to)) to = k;
        if (gap(k) < gap(from)) from = k;
      }
      if (from != to && gap(to) >= 0.5 && world.settlements[from].marketStock[i] >= 1.f) mv[to] = 1.f, mv[from] = -1.f;
    } else {
      const double soon = rd.raw || rd.assize ? 0.4 : 0.15;  // the corn carts go first: every town mills and bakes its own, whether it has farms or not
      for (size_t k = 0; k < n; ++k) mv[k] = (float)(soon * (stock * need[k] / sum - world.settlements[k].marketStock[i]));
    }
    for (size_t k = 0; k < n; ++k)
      if (mv[k] < 0) {
        out[k] -= mv[k] * rd.price;
        haulNeed -= mv[k] * rd.price;
      }
  }
  // People carry some of it themselves; the rest waits for hauliers.
  constexpr double kCoinPerLoad = 25.0;
  const double carried = std::min(1.0, 0.35 + haulHave * kCoinPerLoad / std::max(1.0, haulNeed));
  for (int r = 0; r < econ.count(); ++r) {
    const std::vector<float>& mv = plan[(size_t)r];
    const bool whole = !mv.empty() && *std::max_element(mv.begin(), mv.end()) == 1.f;
    for (size_t k = 0; k < mv.size(); ++k) {
      const float q = whole ? mv[k] : mv[k] * (float)carried;
      Settlement& s = world.settlements[k];
      s.marketStock[(size_t)r] = std::max(0.f, s.marketStock[(size_t)r] + q);
      value[k] += (double)q * econ.def(r).price;
    }
  }
  double paid = 0, earned = 0;
  for (size_t k = 0; k < n; ++k) {
    Settlement& s = world.settlements[k];
    if (econ.haulage >= 0) {
      s.demandToday[(size_t)econ.haulage] += (float)(out[k] / kCoinPerLoad);
      serviceCoin_[k * (size_t)econ.count() + (size_t)econ.haulage] += out[k] * std::max(0.0, carried - 0.35) / kCoinPerLoad * priceOf((int)k, econ.haulage);
    }
    if (value[k] > 0) {
      const double pay = std::min(value[k], std::max(0.0, s.marketCoin) * 0.5);
      s.marketCoin -= pay;
      paid += pay;
    } else {
      earned -= value[k];
    }
  }
  for (size_t k = 0; k < n; ++k)
    if (value[k] < 0 && earned > 0) world.settlements[k].marketCoin += paid * (-value[k] / earned);
  dayHauled_ += haulNeed * carried;
}

// Labour follows the money: each day a few villagers whose trade pays badly take up one that is short of hands.
constexpr float kSafeGranary = 0.8f;  // of the food the world began with, in every town, before farmers are let go easily
constexpr float kCornAHead = 1.2f;    // of the bread somebody eats: for the hens, the malt and what is lost
constexpr float kSparedHands = 1.1f;  // what those who stay grow in a year, of what is asked for

void Sim::changeTrades() {
  const int day = minute_ / kMinutesPerDay;
  std::vector<std::vector<int>> residents(world.settlements.size());  // people may move: do not count on their order
  for (const Agent& a : agents) residents[a.settlement].push_back((int)a.id);
  // how much of everything its makers could turn out in a day, against what is asked for: goods travel, services do not
  const size_t R = (size_t)econ.count();
  std::vector<float> able(world.settlements.size() * R, 0.f), ableAll(R, 0.f), askedAll(R, 0.f), dealt(R, 0.f);
  for (const Agent& a : agents)
    if (a.alive)
      for (auto& o : jobs.occ(a.occ).meanOut) {
        if (o.resold) dealt[(size_t)o.res] += 0.8f * o.qty;
        else able[a.settlement * R + (size_t)o.res] += 0.8f * o.qty, ableAll[(size_t)o.res] += 0.8f * o.qty;
      }
  if (econ.hay >= 0)  // and the hay of the farms
    for (auto& f : farmland.farms) ableAll[(size_t)econ.hay] += f.stack / (float)kDaysPerYear;
  for (auto& s : world.settlements)
    for (size_t r = 0; r < R; ++r) askedAll[r] += s.demandAvg[r];
  // with full granaries and more hands on the land than the island can eat from, a farmer is as free to go as anybody
  float least = 1e30f;
  for (auto& s : world.settlements) least = std::min(least, foodDays(s.id));
  const bool fullGranaries = least > world.params.initialFoodDays * kSafeGranary;
  // and with little in store nobody is let go as long as the land brings in less than people eat. The millers buy more one
  // week and less the next, so it is the mouths that count
  int mouths = 0;
  for (auto& s : world.settlements) mouths += s.population;
  auto needed = [&](const Occupation& o) {
    return o.steady && !fullGranaries && std::any_of(o.outputs.begin(), o.outputs.end(), [&](const Recipe::Item& i) {
      return econ.def(i.res).raw && ableAll[(size_t)i.res] / 0.8f < kCornAHead * (float)mouths * econ.dietShare(i.res) / econ.def(i.res).nutrition;
    });
  };
  auto spared = [&](const Occupation& o) {
    return o.steady && fullGranaries && !o.outputs.empty() && std::all_of(o.outputs.begin(), o.outputs.end(), [&](const Recipe::Item& i) {
      return !econ.def(i.res).food || ableAll[(size_t)i.res] / 0.8f - i.qty > kSparedHands * askedAll[(size_t)i.res];
    });
  };
  // what those in a trade really bring home, all over the island, against what a day of it is worth
  std::vector<float> takes((size_t)jobs.occCount(), 0.f), hands(takes);
  for (const Agent& a : agents)
    if (a.alive) takes[a.occ] += a.income, hands[a.occ] += 1.f;
  // smugglers have nothing but their margin; other dealers in imports are judged by what they earn at the counter
  auto costOf = [&](const Recipe::Item& i) { return i.qty * (i.resold && econ.def(i.res).untaxed ? econ.ship.runPrice : 1.f); };
  auto dayNet = [&](const Occupation& o) {
    float net = 0;
    for (auto& i : o.meanOut) net += i.qty * econ.def(i.res).price;
    for (auto& i : o.meanIn) net -= costOf(i) * econ.def(i.res).price;
    return std::max(1.f, 0.8f * net);
  };
  for (int o = 0; o < jobs.occCount(); ++o) takes[(size_t)o] = std::min(1.5f, takes[(size_t)o] / std::max(1.f, hands[(size_t)o]) / dayNet(jobs.occ(o)));
  for (auto& s : world.settlements) {
    const std::vector<int>& people = residents[(size_t)s.id];
    const size_t n = people.size();
    if (n == 0) continue;
    // coin a day's work brings in after materials, at today's prices, relative to list prices
    auto prospects = [&](const Occupation& o) -> float {
      if (o.robs() && o.outputs.empty()) {  // less where those who do it go hungry
        const size_t trade = (size_t)(&o - jobs.occs.data());
        return (1.35f - s.safety / 100.f) * (hands[trade] > 0.f ? std::clamp(takes[trade], 0.1f, 1.f) : 1.f);
      }
      if (o.begs) return 0.1f;
      if (o.outputs.empty()) return 1.f;
      float now = 0, list = 0;
      for (auto& i : o.meanOut) {
        now += i.qty * priceOf(s.id, i.res);
        list += i.qty * econ.def(i.res).price;
      }
      for (auto& i : o.meanIn) {
        now -= costOf(i) * priceOf(s.id, i.res);
        list -= costOf(i) * econ.def(i.res).price;
      }
      float v = now / std::max(1.f, list);
      for (auto& i : o.inputs) {
        auto have = [&](int res) { return s.marketStock[(size_t)res] + shelves_[(size_t)s.id * R + (size_t)res]; };
        if (!i.side && !(i.resold && econ.def(i.res).import) && have(i.res) < i.qty && std::none_of(i.instead.begin(), i.instead.end(), [&](auto& e) { return have(e.first) >= e.second; })) v *= 0.5f;  // idle for want of materials
      }
      float sells = 0, parts = 0;  // the part of a day's work that would find a buyer, with one more doing it
      for (auto& i : o.meanOut) {
        if (i.resold) continue;
        const size_t r = (size_t)i.res;
        const bool local = econ.def(i.res).service;
        const float worth = i.qty * econ.def(i.res).price;
        const float wanted = local ? s.demandAvg[r] : askedAll[r], made = (local ? able[(size_t)s.id * R + r] : ableAll[r]) + 0.8f * i.qty;
        sells += worth * std::min(1.2f, wanted / made), parts += worth;
      }
      if (parts <= 0)  // they only deal: what they would sell, shared with the others who do
        for (auto& i : o.meanOut) {
          const float worth = i.qty * econ.def(i.res).price;
          sells += worth * std::min(1.2f, askedAll[(size_t)i.res] / (dealt[(size_t)i.res] + 0.8f * i.qty)), parts += worth;
        }
      v *= sells / parts;
      return v;
    };
    const float farmPlaces = 1.15f * (float)farmland.places(s.id);
    std::vector<int> lost;  // crafts that nobody on the island follows any more: people remember them, should their wares be wanted again
    for (int o = 0; o < jobs.occCount(); ++o)
      if (hands[(size_t)o] < 1.f && !jobs.occ(o).begs && !jobs.at(jobs.occ(o).guild).appointed) lost.push_back(o);
    std::unordered_map<int, int> joined;  // no stampedes: a trade takes on a few new hands a day
    const int tries = (int)n / 50 + 1;
    std::vector<int> asking;
    for (int t = 0; t < tries; ++t) asking.push_back(people[(size_t)(hash64((uint64_t)day * 7919u + (uint64_t)s.id * 131u + (uint64_t)t) % n)]);
    for (int i : people)  // and those who cannot live from what they do
      if (const Agent& a = agents[(size_t)i]; a.coin < 5.f && a.income < 1.5f && hashFloat(i, day, 7920) < 0.25f) asking.push_back(i);
    for (int i : asking) {
      Agent& a = agents[(size_t)i];
      const Occupation& cur = jobs.occ(a.occ);
      const JobDef& guild = jobs.at(a.job);
      if (!a.alive || a.travelPhase != 0 || expeditions.out(a) || gold.out(a) || apprentices.of(a) || apprentices.teaches(a.person) || apprentices.bound(a.person, day) || guild.appointed || day - a.tradeSince < (a.coin < 2.f && a.income < 1.5f ? 6 : 12) + cur.soakDays) continue;  // a tanner has to wait for the first leather
      if (cur.shop) continue;  // the guild pays them
      if (outfitters.hired(a)) continue;  // what is ordered and paid ahead has to be made first
      if (cur.tavern == TR_keeper && a.tavern >= 0 && !(a.coin < 2.f && a.income < 1.5f)) continue;  // it is their home, too
      const bool spare = spared(cur);
      // farmers see the harvest in first, and even then most would not dream of leaving the land
      if (needed(cur) && a.coin >= 2.f) continue;
      if (!(cur.leaveMonths >> month() & 1) || (cur.steady && a.rng.f() > (spare ? 0.75f : 0.25f))) continue;
      if (((s.isCity && s.occCounts[a.occ] < 2) || hands[a.occ] < 2.f) && !cur.begs && !(a.coin < 2.f && a.income < 0.5f)) continue;  // the last of a craft keeps it going, unless nobody will pay for it
      if (isBuilder(a) && planning.sitesIn(s.id) > 0) continue;  // there is work waiting on the lots
      // a living is what the trade brings in, not what it might
      float now = prospects(cur);
      if (!cur.outputs.empty()) now = 0.4f * now + 0.6f * std::min(1.5f, a.income / dayNet(cur));
      const bool caught = cur.robs() && a.rng.f() < 0.25f * s.safety / 100.f;  // hauled up before the watch
      const bool desperate = a.coin < 4.f;
      int best = -1;
      // whoever leaves a farm gives up their share of the land, so it takes a far better living to draw them away
      float bestV = caught ? 0.f : now + (cur.steady && !spare ? 0.8f : 0.35f);
      for (int c = 0; c < 16; ++c) {
        // half the trades they think of are those of their neighbours, so the big ones are always in mind
        const int o = c == 0 && !lost.empty() ? lost[(size_t)(a.rng.next() % lost.size())] : c % 2 ? (int)agents[(size_t)people[(size_t)(a.rng.next() % n)]].occ : (int)(a.rng.next() % (uint64_t)jobs.occCount());
        const Occupation& oc = jobs.occ(o);
        const JobDef& g = jobs.at(oc.guild);
        if (o == a.occ || oc.begs || g.appointed || !suits(families.person(a.person), o) || joined[o] > s.occCounts[(size_t)o] / 10) continue;
        if (g.underworld && !desperate && a.rng.f() > 0.05f) continue;  // most people would rather not
        if (caught && g.underworld) continue;
        if (oc.herd != SK_none || oc.dairy || oc.shop) continue;  // every herd has its keeper, and Dairy::night finds maids and milkmen
        if (oc.onlyAtSite && std::none_of(oc.sites.begin(), oc.sites.end(), [&](int k) { return !sites_[(size_t)s.id * jobs.sites.size() + (size_t)k].empty(); })) continue;
        if (oc.digs && !mines.anyFor(s.id, oc.sites[0])) continue;
        if (oc.unearths >= 0 && !hoards.anyFor(*this, s.id, o)) continue;
        if (oc.worksLand() && (float)s.jobCounts[(size_t)oc.guild] >= farmPlaces) continue;  // no farm has room for another hand
        float v = prospects(oc);
        if (oc.hunts) v *= std::min(1.f, 2.f * hunting.plenty(s.id));  // the woods are empty
        if (!oc.outputs.empty() && oc.loot <= 0 && hands[(size_t)o] > 7.f) v = 0.5f * v + 0.5f * takes[(size_t)o];  // people ask around first
        if (v <= bestV) continue;
        if (!heirlooms.toolToHand(*this, s.id, o)) {  // nobody sits down to weave without a loom, but they ask for one
          s.demandToday[(size_t)oc.tool] += 0.25f;
          continue;
        }
        bestV = v, best = o;
      }
      if (best >= 0 && changeTrade(a, best)) {
        ++joined[best];
        for (auto& o : cur.meanOut)
          if (!o.resold) ableAll[(size_t)o.res] -= 0.8f * o.qty;
      }
    }
  }
}

bool Sim::changeTrade(Agent& a, int occ) {
  if (occ < 0 || occ >= jobs.occCount() || occ == a.occ || a.settlement >= world.settlements.size()) return false;
  Settlement& s = world.settlements[a.settlement];
  const Occupation& to = jobs.occ(occ);
  s.occCounts[a.occ]--;
  s.occCounts[(size_t)occ]++;
  const int oldTool = jobs.occ(a.occ).tool;
  sellUp(a);
  if (to.tool != oldTool) heirlooms.sellTool(*this, a);
  arms.handIn(*this, a);
  a.bespoke = 0;
  a.occ = (uint16_t)occ;
  if (to.guild != a.job) {
    s.jobCounts[a.job]--;
    s.jobCounts[(size_t)to.guild]++;
    a.job = (uint16_t)to.guild;
    a.rank = 0;
    a.standing *= 0.3f;
    giveProgram(a, true);
  }
  a.skill = std::max(10.f, a.skill * 0.6f);
  a.tradeSince = minute_ / kMinutesPerDay;
  if (a.tavern >= 0 && to.tavern == TR_none) taverns.leaves(a);
  a.task = -1, a.afield = false, a.labour = 0, a.boat = -1, a.ready.clear();  // planWork finds them something for tomorrow
  families.person(a.person).trade = occ;
  families.person(a.person).celibate = to.celibate;
  if (to.tool == econ.horses && a.horse) a.toolWear = 0, a.toolAsked = false;
  else if (to.tool != oldTool) {  // the new trade's tool has to be bought
    a.toolWear = to.tool >= 0 ? 1.f : 0.f;
    a.toolMended = false;
    a.toolAsked = to.tool >= 0;
    if (to.tool >= 0) s.demandToday[(size_t)kindFor(a, to.tool, a.coin)] += 1.f;
  }
  if (a.loc == LOC_work) a.loc = LOC_none;  // walk to the new place of work from here
  setWorkplace(a);
  placeStore(a);
  ++dayTradeChanges_;
  return true;
}

// ============================================================ places of work

// Shores and woods near each town, nearest first, for the trades that need no building.
void Sim::findPitches() {
  spots_.clear(), posts_.clear();  // of the world before
  const size_t n = world.settlements.size();
  shore_.assign(n, {});
  woods_.assign(n, {});
  gates_.assign(n, {});
  roads_.assign(n, {});
  wilds_.assign(n, {});
  for (auto& e : world.roads)
    for (int end : {e.a, e.b}) {
      const Settlement& s = world.settlements[(size_t)end];
      bool out = false;
      float next = 0;
      for (size_t q = 0; q < e.pts.size(); ++q) {  // from this town outwards
        const Vec2 p = end == e.a ? e.pts[q] : e.pts[e.pts.size() - 1 - q];
        const float d = dist(p, s.center);
        if (d < s.radius) continue;
        if (d > s.radius + 1000.f) break;
        const Vec2 dir = (p - s.center) * (1.f / d), side{-dir.y, dir.x};
        auto beside = [&](const Vec2& at, float off) { return world.isWaterCell(world.toCell(at.x + side.x * off), world.toCell(at.y + side.y * off)) ? at : at + side * off; };
        if (!out) gates_[(size_t)end].push_back(beside(s.center + dir * (s.radius + 6.f), 4.f)), out = true;
        if (d < next) continue;
        next = d + 60.f;
        if (d > s.radius + 60.f && !world.isWaterCell(world.toCell(p.x), world.toCell(p.y))) roads_[(size_t)end].push_back(beside(p, 5.f));
      }
    }
  for (size_t k = 0; k < n; ++k) {
    const Settlement& s = world.settlements[k];
    const float reach = s.radius + 1100.f, far = s.radius + 5000.f;
    std::vector<std::pair<float, Vec2>> sh, wd;
    for (int y = world.toCell(s.center.y - far); y <= world.toCell(s.center.y + far); ++y)
      for (int x = world.toCell(s.center.x - far); x <= world.toCell(s.center.x + far); ++x) {
        if (world.isWaterCell(x, y) || world.hAt(x, y) < 0.4f) continue;
        const Vec2 c = world.cellCenter(x, y);
        const float d = dist(c, s.center);
        if (d > far) continue;
        if (d <= reach && world.biomeAtCell(x, y) == B_Forest) wd.push_back({d, c});
        if (const uint8_t b = world.biomeAtCell(x, y); d > s.radius + 250.f && d < s.radius + 2200.f && (b == B_Grass || b == B_Forest || b == B_Beach) &&
                                                       world.slopeAt(x, y) < 0.5f && hash2(x, y, 5077u) % 41 == 0)
          wilds_[k].push_back(c);
        static const int kD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto& v : kD) {
          const uint8_t b = world.biomeAtCell(x + v[0], y + v[1]);
          if (b != B_Sea && b != B_River) continue;
          Vec2 p{c.x + (float)v[0] * world.cell * 0.42f, c.y + (float)v[1] * world.cell * 0.42f};  // at the water's edge
          if (world.heightAt(p.x, p.y) < 0.2f) p = c;
          sh.push_back({d, p});
          break;
        }
      }
    auto keep = [](std::vector<std::pair<float, Vec2>>& v, std::vector<Vec2>& out, size_t most) {
      std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
      for (size_t i = 0; i < v.size() && i < most; ++i) out.push_back(v[i].second);
    };
    std::sort(sh.begin(), sh.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    // a town without water has a long walk to the nearest
    if (!sh.empty()) while (sh.back().first > std::max(reach, sh.front().first + 300.f)) sh.pop_back();
    keep(sh, shore_[k], 100);
    keep(wd, woods_[k], 60);
  }
  findStages();
}

void Sim::mapWorkplaces() {
  findWells();
  const size_t K = jobs.sites.size();
  sites_.assign(world.settlements.size() * std::max<size_t>(K, 1), {});
  homes_.assign(world.settlements.size(), {});
  bigHouses_.assign(world.settlements.size(), {});
  std::unordered_map<std::string, int> siteOf;
  for (auto& b : world.buildings) {
    if (b.kind == BK_home) {
      if (b.village >= 0) continue;  // nobody hawks from door to door so far out
      homes_[(size_t)b.settlement].push_back(b.id);
      if (b.structureId == "house_large") bigHouses_[(size_t)b.settlement].push_back(b.id);
      continue;
    }
    if (b.structureId == "manor") bigHouses_[(size_t)b.settlement].insert(bigHouses_[(size_t)b.settlement].end(), 4, b.id);  // the lord keeps the most servants
    const auto [it, fresh] = siteOf.try_emplace(b.structureId, -1);
    if (fresh) it->second = jobs.siteOf(b.structureId);
    if (it->second >= 0) sites_[(size_t)b.settlement * K + (size_t)it->second].push_back(b.id);
  }
}

constexpr int kPlacesChange = 11;  // o'clock

void Sim::changePlaces() {
  const int h = hour();
  if (h < kPlacesChange || h > 20) return;
  std::vector<std::vector<Agent*>> doctors(world.settlements.size());
  for (auto& a : agents) {
    const Occupation& oc = jobs.occ(a.occ);
    if (oc.later == AT_COUNT || !a.alive || a.hallDay || a.spell || a.inCombat || feuds.prisoner(a) || !inShift(a, h)) continue;
    if (oc.later == AT_patients) doctors[a.settlement].push_back(&a);
    else if (a.workAt != oc.later && h == kPlacesChange) {
      a.workB = -1, a.workAt = oc.later;
      if (atPitch(a.workAt)) choosePitch(a, (uint32_t)day());
      else setWorkplace(a);
      if (a.loc == LOC_work) a.loc = LOC_none;
    }
  }
  for (size_t t = 0; t < doctors.size(); ++t) {
    if (doctors[t].empty()) continue;
    // the sick first, then the old, among those who are at home at this hour
    std::vector<std::pair<float, Agent*>> sick;
    for (auto& a : agents)
      if (a.alive && a.settlement == t && (a.loc == LOC_home || (a.loc == LOC_work && a.workB == a.homeB)) && !a.moving && a.homeB >= 0 && !a.spell && jobs.occ(a.occ).later != AT_patients && (a.health < 92.f || families.age(a.person) >= 55.f))
        sick.push_back({a.health - 0.2f * families.age(a.person) + 12.f * hashFloat((int)a.id, h, (uint32_t)day()), &a});
    const size_t n = std::min(sick.size(), doctors[t].size());
    std::partial_sort(sick.begin(), sick.begin() + (std::ptrdiff_t)n, sick.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second->id < b.second->id; });
    size_t next = 0;
    for (Agent* d : doctors[t]) {
      if (d->loc == LOC_work && !d->moving && d->workAt == AT_patients)  // the hour at this bedside did some good
        for (auto& p : agents)
          if (p.alive && p.locBuilding == d->workB && p.homeB == d->workB) p.health = std::min(100.f, p.health + 12.f);
      d->atLeisure = next >= n;  // nobody is ill: their time is their own until somebody is
      if (d->atLeisure) continue;
      const int to = sick[next++].second->homeB;
      if (d->workB == to) continue;
      d->workB = to, d->workAt = AT_patients;
      if (d->loc == LOC_work) d->loc = LOC_none;
    }
  }
}

// Everyday work is done in workshops, homes and outdoors. The hall is where a guild's senior members meet: a few of them,
// in turn, keep its books, look over the work brought in and see to the notices and the training for a day.
void Sim::callToHalls() {
  const size_t J = (size_t)jobs.count();
  std::vector<std::vector<Agent*>> members(world.settlements.size() * J);
  for (auto& a : agents)
    if (a.alive && a.boat < 0 && !a.patrolDuty && jobs.occ(a.occ).tavern == TR_none && !a.spell && a.settlement < world.settlements.size() && !feuds.prisoner(a)) members[(size_t)a.settlement * J + a.job].push_back(&a);
  for (size_t k = 0; k < members.size(); ++k) {
    std::vector<Agent*>& m = members[k];
    const int hall = world.settlements[k / J].guildHall[k % J];
    if (hall < 0 || m.empty() || jobs.at((int)(k % J)).closed || jobs.at((int)(k % J)).worksInHall) continue;
    std::sort(m.begin(), m.end(), [](const Agent* a, const Agent* b) {
      return a->rank != b->rank ? a->rank > b->rank : (a->standing != b->standing ? a->standing > b->standing : a->id < b->id);
    });
    const size_t wanted = std::clamp<size_t>(1 + m.size() / 30, 1, 4), pool = std::min(m.size(), wanted * 3);
    for (size_t i = 0; i < wanted && i < pool; ++i) {
      Agent& a = *m[((size_t)day() * wanted + i) % pool];
      if (!a.hallDay) placeStore(a);  // the shop goes on without them, on the very first day too
      a.hallDay = true, a.afield = false;
      a.workB = hall, a.workAt = AT_hall;
      if (a.loc == LOC_work) a.loc = LOC_none;
    }
  }
}

// ============================================================ player guilds

bool Sim::playerBuy(int stallBuildingIdx, std::string* msg) {
  auto say = [&](const std::string& t) {
    if (msg) *msg = t;
  };
  if (stallBuildingIdx < 0 || stallBuildingIdx >= (int)world.buildings.size()) return say("No stall here"), false;
  const Building& b = world.buildings[(size_t)stallBuildingIdx];
  if (b.kind != BK_stall || b.stallRes < 0) return say("That is not a market stall"), false;
  if (player.settlement != b.settlement) return say("That stall is in another town"), false;
  return playerBuyWare(b.stallRes, msg);
}

bool Sim::playerBuyWare(int res, std::string* msg) {
  auto say = [&](const std::string& t) {
    if (msg) *msg = t;
  };
  if (res < 0 || res >= econ.count() || econ.def(res).service) return say("Nobody sells that"), false;
  if (player.settlement < 0 || player.settlement >= (int)world.settlements.size()) return say("No market here"), false;
  Settlement& s = world.settlements[(size_t)player.settlement];
  const ResourceDef& rd = econ.def(res);
  const float price = priceOf(player.settlement, res);
  if (s.marketStock[(size_t)res] < 1.f) return say(util::fmt("There is no %s left to buy", rd.name.c_str())), false;
  if (player.coin + 1e-6 < price) return say(util::fmt("You need %s coins for 1 %s", util::price(price).c_str(), rd.name.c_str())), false;
  player.coin -= price;
  s.marketStock[(size_t)res] -= 1.f;
  sales.sold(*this, -1, Sales::stallFor(*this, s.id, res), res, 1.f, price, Sales::Someone, player.person);
  s.demandToday[(size_t)res] += 1.f;
  s.marketCoin += price;
  if (rd.food && !rd.raw) {
    player.meals += 1;
    return say(util::fmt("You buy 1 %s for %s coins. (R to eat)", rd.name.c_str(), util::price(price).c_str())), true;
  }
  if ((int)player.goods.size() < econ.count()) player.goods.resize((size_t)econ.count(), 0);
  player.goods[(size_t)res] += 1;
  return say(util::fmt("You buy 1 %s for %s coins. (stowed in your pack)", rd.name.c_str(), util::price(price).c_str())), true;
}

float Sim::playerLoad() const {
  float kg = 0.6f * (float)player.meals;
  for (int r = 0; r < (int)player.goods.size() && r < econ.count(); ++r) kg += econ.def(r).weight * (float)player.goods[(size_t)r];
  if (econ.candles >= 0) kg += econ.def(econ.candles).weight * (float)player.candles / (float)Candles::bundle(*this);
  for (const belongings::Taken& t : player.taken) kg += belongings::weight(*this, t.ware, t.thing.kind);
  return kg;
}

float Sim::playerStrength() const {
  const int pack = econ.index("backpack");
  bool has = pack >= 0 && pack < (int)player.goods.size() && player.goods[(size_t)pack] > 0;
  for (const belongings::Taken& t : player.taken) has = has || (pack >= 0 && t.ware.res == pack);
  return has ? 55.f : 40.f;
}

bool Sim::playerTake(int building, const belongings::Thing& t, std::string* msg) {
  using namespace belongings;
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (building < 0 || building >= (int)world.buildings.size()) return false;
  if (t.kind == Thing::Book) return say("It is chained to the desk."), false;
  Taken got;
  got.building = building, got.thing = t, got.name = nameOf(*this, t);
  const float kg = weight(*this, {t.res, t.kind == Thing::Coin && t.owner >= 0 ? std::max(0.f, agents[(size_t)t.owner].coin) : 1.f}, t.kind);
  if (playerLoad() + kg > playerStrength()) return say(util::fmt("You carry %.0f kg already, and this is another %.1f.", playerLoad(), kg)), false;
  const bool mine = mayTake(*this, player.person, building, t);
  got.tags = tagsOf(*this, building, t);
  got.ware = take(*this, building, t);
  if (got.ware.qty <= 0.f) return say("It is gone."), false;
  got.stolen = !mine;
  if (!mine) got.tags.steal("you", player.person);
  got.lot = thefts.unlist(*this, building, t);
  if (t.kind == Thing::Coin && mine) player.coin += got.ware.qty;
  else player.taken.push_back(got);
  return say((mine ? "You take the " : "You steal the ") + (t.kind == Thing::Paper ? got.name : util::lower(got.name)) + "."), true;
}

bool Sim::playerPutBack(size_t i, std::string* msg) {
  if (i >= player.taken.size()) return false;
  const belongings::Taken t = player.taken[i];
  const std::string what = t.thing.kind == belongings::Thing::Paper ? t.name : util::lower(t.name);
  if (!belongings::putBack(*this, t.building, t.thing, t.ware)) {
    if (msg) *msg = "There is no place for the " + what + " here any more.";
    return false;
  }
  thefts.relist(t.lot);
  player.taken.erase(player.taken.begin() + (std::ptrdiff_t)i);
  if (msg) *msg = "You put the " + what + " back.";
  return true;
}

// A candle of one's own into an empty holder, in whoever's house: a single one, else out of a new bundle, else one taken elsewhere.
bool Sim::playerHasCandle() const {
  if (econ.candles < 0) return false;
  return player.candles > 0 || ((size_t)econ.candles < player.goods.size() && player.goods[(size_t)econ.candles] > 0) ||
         std::any_of(player.taken.begin(), player.taken.end(), [&](const belongings::Taken& t) { return t.ware.res == econ.candles; });
}

bool Sim::playerSetCandle(int building, int stick, std::string* msg) {
  auto say = [&](const char* s) {
    if (msg) *msg = s;
  };
  if (!playerHasCandle()) return say("You have no candle. The market sells them."), false;
  const Candles::Stick* s = candles.stick(building, stick);
  if (!s || s->left > 0.f) return say("There is one in it already."), false;
  const int pack = Candles::bundle(*this);
  if (player.candles <= 0 && (size_t)econ.candles < player.goods.size() && player.goods[(size_t)econ.candles] > 0) player.goods[(size_t)econ.candles] -= 1, player.candles += pack;
  if (player.candles > 0) {
    --player.candles;
    candles.place(building, stick);
  } else {
    const auto t = std::find_if(player.taken.begin(), player.taken.end(), [&](const belongings::Taken& x) { return x.ware.res == econ.candles; });
    const float left = t->ware.qty * (float)pack;
    if (t->thing.kind != belongings::Thing::Candle && left > 1.01f) t->ware.qty -= 1.f / (float)pack;
    else player.taken.erase(t);
    candles.place(building, stick, left);
  }
  return say("You put a candle in the holder."), true;
}

int Sim::sellerOf(int building, const belongings::Thing& t) const {
  if (t.kind != belongings::Thing::Store || t.res < 0) return -1;
  bool open = false;
  int from = -1;
  if (t.table >= 0) {  // whoever stands behind the table
    if (!tables.of(t.table)) return -1;
    const Agent& a = agents[(size_t)t.table];
    return a.loc == LOC_work && !a.moving && stored(a, t.res) >= 1.f ? t.table : -1;
  }
  for (const Agent& a : agents) {
    if (!a.alive || a.storeB != building || a.moving) continue;
    if ((a.loc == LOC_work && a.workB == building) || (a.loc == LOC_home && a.homeB == building && a.activity != ACT_sleep)) {
      open = true;
      if (t.owner >= 0 && t.owner != (int)a.id) continue;
      if (stored(a, t.res) >= 1.f && (from < 0 || stored(a, t.res) > stored(agents[(size_t)from], t.res))) from = (int)a.id;
    }
  }
  return open ? from : -1;
}

bool Sim::playerBuyThing(int building, const belongings::Thing& t, std::string* msg) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (building < 0 || building >= (int)world.buildings.size() || t.res < 0) return false;
  const int town = world.buildings[(size_t)building].settlement;
  if (t.table >= 0 && (!tables.of(t.table) || agents[(size_t)t.table].loc != LOC_work || agents[(size_t)t.table].moving)) return say("Nobody is here to sell it."), false;
  if (t.kind == belongings::Thing::OnSale) {
    if (player.settlement != town) return say("That stall is in another town"), false;
    belongings::Taken got;
    got.tags = belongings::tagsOf(*this, building, t);
    if (!playerBuyWare(t.res, msg)) return false;
    if (got.lot = thefts.unlist(*this, building, t); !got.lot) return true;
    // somebody had stolen it: it stays what it is, and does not go among the honest wares
    const bool meal = econ.def(t.res).food && !econ.def(t.res).raw;
    (meal ? player.meals : player.goods[(size_t)t.res]) -= 1;
    got.building = building, got.thing = t, got.ware = {t.res, 1.f}, got.name = belongings::nameOf(*this, t);
    player.taken.push_back(got);
    return say("You buy the " + util::lower(got.name) + ". It belongs to " + got.tags.ownedBy + ", and " + got.tags.soldBy + " sold it."), true;
  }
  const int from = sellerOf(building, t);
  if (from < 0) return say("Nobody is here to sell it."), false;
  const ResourceDef& rd = econ.def(t.res);
  const float price = priceOf(town, t.res);
  if (player.coin + 1e-6 < price) return say(util::fmt("You need %s coins for 1 %s", util::price(price).c_str(), rd.name.c_str())), false;
  Agent& a = agents[(size_t)from];
  stow(a, t.res, -1.f);
  player.coin -= price, a.coin += price;
  sales.sold(*this, (int)from, building, t.res, 1.f, price, Sales::Someone, player.person);
  daySold_ += price, dayMakerSales_ += price;
  if (rd.food && !rd.raw) player.meals += 1;
  else {
    if ((int)player.goods.size() < econ.count()) player.goods.resize((size_t)econ.count(), 0);
    player.goods[(size_t)t.res] += 1;
  }
  return say(util::fmt("You buy 1 %s from %s for %s coins.", rd.name.c_str(), a.name.c_str(), util::price(price).c_str())), true;
}

bool Sim::playerEat(std::string* msg) {
  auto say = [&](const std::string& t) {
    if (msg) *msg = t;
  };
  if (player.health < 90.f && (player.meals <= 0 || player.hunger < 12.f))  // nothing to eat, or no appetite: then something for the wounds
    for (const auto& [res, heals] : {std::pair<int, float>{econ.potions, 50.f}, {econ.elixirs, 100.f}})
      if (res >= 0 && (size_t)res < player.goods.size() && player.goods[(size_t)res] > 0) {
        player.goods[(size_t)res] -= 1;
        player.health = std::min(100.f, player.health + heals);
        return say(res == econ.potions ? "You drink a potion, and feel much better." : "You drink an elixir. Your wounds close."), true;
      }
  if (player.meals <= 0 && player.hunger >= 12.f)  // then something they have picked up
    for (size_t i = 0; i < player.taken.size(); ++i) {
      const belongings::Taken& t = player.taken[i];
      if (t.ware.res < 0 || econ.def(t.ware.res).raw || econ.def(t.ware.res).foodValue() <= 0.f) continue;
      const std::string what = util::lower(t.name);
      player.hunger = std::max(0.f, player.hunger - 55.f * std::clamp(t.ware.qty, 0.2f, 1.f));
      player.health = std::min(100.f, player.health + 15.f * std::clamp(t.ware.qty, 0.2f, 1.f));
      player.taken.erase(player.taken.begin() + (std::ptrdiff_t)i);
      return say("You eat the " + what + "."), true;
    }
  if (player.meals <= 0 && player.hunger >= 12.f)  // or bread and the like from the market
    for (int r = 0; r < (int)player.goods.size() && r < econ.count(); ++r)
      if (player.goods[(size_t)r] > 0 && econ.def(r).larder > 0.f) {
        player.goods[(size_t)r] -= 1;
        player.hunger = std::max(0.f, player.hunger - 55.f);
        player.health = std::min(100.f, player.health + 15.f);
        return say("You eat 1 " + econ.def(r).name + "."), true;
      }
  if (player.meals <= 0) return say("Your satchel is empty - buy a meal at a market stall."), false;
  if (player.hunger < 12.f) return say("You are not hungry."), false;
  player.meals -= 1;
  player.hunger = std::max(0.f, player.hunger - 55.f);
  player.health = std::min(100.f, player.health + 15.f);
  return say("You eat a good meal."), true;
}

std::string Sim::promotionBlocker(int job) const {
  if (player.settlement < 0 || player.settlement >= (int)world.settlements.size()) return "You are lost";
  const Settlement& s = world.settlements[(size_t)player.settlement];
  if (job < 0 || job >= jobs.count()) return "No guild";
  const JobDef& jd = jobs.at(job);
  if (player.job != job) return "You are not a member of this guild";
  int nr = player.rank + 1;
  if (nr >= (int)jd.guild.ranks.size()) return "You already hold the highest rank";
  const RankDef& rd = jd.guild.ranks[(size_t)nr];
  if (player.standing + 1e-3f < rd.standing) return util::fmt("Need %.0f guild standing (you have %.0f)", rd.standing, player.standing);
  if (player.skill + 1e-3f < rd.skill) return util::fmt("Need %.0f skill (you have %.0f)", rd.skill, player.skill);
  if (player.coin + 1e-6 < rd.fee) return util::fmt("Need %.0f coins for the promotion fee", rd.fee);
  if (!rd.requiresStructure.empty()) {
    const StructureDef* sd = jd.structure(rd.requiresStructure);
    if (s.id >= 0 && structuresFor(player.settlement, rd.requiresStructure) == 0)
      return util::fmt("The guild requires a %s in %s - commission it below", sd ? sd->name.c_str() : rd.requiresStructure.c_str(), s.name.c_str());
  }
  return {};
}

int Sim::playerStructureRank(int job, const std::string& structureId) const {
  if (job < 0 || job >= jobs.count()) return 0;
  const StructureDef* sd = jobs.at(job).structure(structureId);
  return sd ? sd->minRank : 0;
}

double Sim::guildHas(int town, int job) const {
  return std::max(0.0, jobs.at(job).appointed ? world.settlements[(size_t)town].treasury : planning.purses[(size_t)town * (size_t)jobs.count() + (size_t)job]);
}

void Sim::toGuild(int town, int job, double coin) {
  (jobs.at(job).appointed ? world.settlements[(size_t)town].treasury : planning.purses[(size_t)town * (size_t)jobs.count() + (size_t)job]) += coin;
}

double Sim::fromGuild(int town, int job, double coin) {
  const double own = std::clamp(coin, 0.0, guildHas(town, job)), pays = std::clamp(coin, 0.0, guildCanPay(town, job));
  toGuild(town, job, -own);
  world.settlements[(size_t)town].treasury -= pays - own;
  return pays;
}

double Sim::guildCanPay(int town, int job) const {
  const JobDef& jd = jobs.at(job);
  return guildHas(town, job) + (jd.appointed || jd.underworld ? 0.0 : 0.1 * std::max(0.0, world.settlements[(size_t)town].treasury));
}

double Sim::guildSells(int town, int job, int res, float qty) {
  Settlement& s = world.settlements[(size_t)town];
  const double coin = std::min((double)qty * priceOf(town, res) * kGuildPrice, std::max(0.0, s.marketCoin));
  s.marketStock[(size_t)res] += qty, s.supplyToday[(size_t)res] += qty;
  s.marketCoin -= coin;
  toGuild(town, job, coin);
  return coin;
}

bool Sim::playerJoinGuild(int job, std::string* msg) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (job < 0 || job >= jobs.count()) return say("No such guild"), false;
  if (guildHallNearPlayer(14.f) != job) return say("Stand at the guild hall door first"), false;
  if (jobs.at(job).closed) return say("Nobody simply joins the " + jobs.at(job).guild.name), false;
  if (player.joined[(size_t)job]) return say("You are already a member"), false;
  if (player.job >= 0) return say("Leave the " + jobs.at(player.job).guild.name + " at its hall first"), false;
  const JobDef& jd = jobs.at(job);
  if (player.coin + 1e-6 < jd.guild.joinFee) return say(util::fmt("The joining fee is %.0f coins", jd.guild.joinFee)), false;
  player.coin -= jd.guild.joinFee, toGuild(player.settlement, job, jd.guild.joinFee);
  player.joined[(size_t)job] = 1;
  player.job = job;
  player.rank = 0;
  player.standing = 0;
  player.skill = std::max(player.skill, 8.f);
  contracts.enrol(*this, player.person, job, player.settlement);
  logEvent(0, "You joined the " + jd.guild.name + " as " + jd.guild.ranks[0].name);
  return say("You joined the " + jd.guild.name + " as " + jd.guild.ranks[0].name), true;
}

bool Sim::playerLeaveGuild(int job, std::string* msg) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (job < 0 || job >= jobs.count()) return say("No such guild"), false;
  if (player.job != job) return say("You are not a member of this guild"), false;
  if (guildHallNearPlayer(14.f) != job) return say("Stand at the guild hall door first"), false;
  player.joined[(size_t)job] = 0;
  player.job = -1;
  player.rank = 0;
  player.standing = 0;
  player.activeJob = -1;  // postings are only given to members
  player.activePosting.clear();
  if (const Contracts::Contract* c = contracts.of(Contracts::Membership, player.person)) contracts.end(c->id, day());
  const std::string text = "You left the " + jobs.at(job).guild.name;
  logEvent(0, text);
  return say(text), true;
}

bool Sim::playerPromote(int job, std::string* msg) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (guildHallNearPlayer(14.f) != job) return say("Stand at the guild hall door first"), false;
  std::string blocker = promotionBlocker(job);
  if (!blocker.empty()) return say(blocker), false;
  const JobDef& jd = jobs.at(job);
  const RankDef& rd = jd.guild.ranks[(size_t)(player.rank + 1)];
  player.coin -= rd.fee, toGuild(player.settlement, job, rd.fee);
  player.rank++;
  logEvent(0, util::fmt("You were promoted to %s in the %s", rd.name.c_str(), jd.guild.name.c_str()));
  return say(util::fmt("Promoted! You are now %s of the %s.", rd.name.c_str(), jd.guild.name.c_str())), true;
}

// A day at the bench for the guild: of what its members make, whatever the town is shortest of and has the materials for. The guild
// buys those on the market and sells what comes of it there; what has to stand for days first is bought by a member who has the
// cellar for it (Occupation::soakDays). Empty for guilds that make nothing one can put on a stall.
std::string Sim::shiftMakes(int job) {
  const JobDef& jd = jobs.at(job);
  const int town = player.settlement;
  Settlement& s = world.settlements[(size_t)town];
  const float days = 0.5f + 0.5f * player.skill / 100.f;
  const Occupation* best = nullptr;
  float most = 0, part = 0;
  Agent* cellarer = nullptr;
  for (int o = jd.occFirst; o < jd.occFirst + jd.occCount; ++o) {
    const Occupation& oc = jobs.occ(o);
    // not what needs land, a boat, a herd or a long time; nor what is taken from others
    if (oc.outputs.empty() || oc.worksLand() || oc.sails() || oc.herd != SK_none || oc.dairy || oc.hunts || oc.digs || oc.fells > 0 || oc.unearths >= 0 || oc.clips > 0 || oc.rustles || oc.imports || oc.steals || mints(oc)) continue;
    if (std::any_of(oc.inputs.begin(), oc.inputs.end(), [&](const Recipe::Item& i) { return i.res == econ.livestock || econ.def(i.res).untaxed; })) continue;
    float comes = 0, costs = 0, can = 1;
    for (auto& out : oc.outputs)
      if (!out.resold && !out.side && !out.given && !econ.def(out.res).service) comes += out.qty * priceOf(town, out.res) * (float)kGuildPrice;
    for (auto& in : oc.inputs)
      if (!in.resold && !in.side) costs += in.qty * priceOf(town, in.res), can = std::min(can, s.marketStock[(size_t)in.res] * 0.5f / (in.qty * days));
    Agent* keeper = nullptr;  // the richest of them, who can pay for what they will not sell for a while
    if (oc.soakDays > 0) {
      for (auto& a : agents)
        if (a.alive && a.occ == o && a.settlement == town && a.travelPhase == 0 && (!keeper || a.coin > keeper->coin)) keeper = &a;
      if (!keeper || comes <= 0) continue;
      can = std::min(can, (float)keeper->coin * 0.5f / (comes * days));
    }
    if (const float gain = (comes - costs) * can; comes > 0 && gain > most) most = gain, best = &oc, part = can, cellarer = keeper;
  }
  if (!best) {  // who serves others has served them: there is so much more of it to be had today
    for (int o = jd.occFirst; o < jd.occFirst + jd.occCount && !best; ++o)
      if (const Occupation& oc = jobs.occ(o); s.occCounts[(size_t)o] > 0 && !oc.outputs.empty() && !oc.outputs[0].resold && econ.def(oc.outputs[0].res).service && !mints(oc)) best = &oc;
    if (best) s.marketStock[(size_t)best->outputs[0].res] += best->outputs[0].qty * days, s.supplyToday[(size_t)best->outputs[0].res] += best->outputs[0].qty * days;
    return {};
  }
  const float n = days * part;
  double costs = 0;
  for (auto& in : best->inputs) {
    if (in.resold || in.side) continue;
    const float q = in.qty * n;
    const double coin = (double)q * priceOf(town, in.res);
    s.marketStock[(size_t)in.res] -= q, s.demandToday[(size_t)in.res] += q, s.marketCoin += coin;
    costs += coin;
  }
  toGuild(town, job, -costs);  // lent until the wares are sold, below
  std::string made;
  for (auto& out : best->outputs) {
    if (out.resold || out.side || out.given || econ.def(out.res).service) continue;
    if (out.soaks) {
      const double coin = (double)(out.qty * n) * priceOf(town, out.res) * kGuildPrice;
      cellarer->coin -= coin, toGuild(town, job, coin);
      cellarer->pits.push_back({out.res, out.qty * n, day() + best->soakDays});
    } else {
      guildSells(town, job, out.res, out.qty * n);
    }
    if (made.empty()) made = util::fmt("%.1f %s", out.qty * n, util::lower(econ.def(out.res).name).c_str());
  }
  return made;
}

bool Sim::playerWorkShift(int job, std::string* msg) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (job < 0 || job >= jobs.count()) return say("No guild"), false;
  if (player.job != job) return say("Join the guild first"), false;
  if (guildHallNearPlayer(14.f) != job) return say("Stand at the guild hall door first"), false;
  if (minute_ - player.lastShiftMinute < 300) {
    int wait = 300 - (minute_ - player.lastShiftMinute);
    return say(util::fmt("The guild has no more work for you for another %d min", wait)), false;
  }
  const JobDef& jd = jobs.at(job);
  advance(480);  // eight hours really pass in the world
  double wage = 8.0 * jd.baseWage * (0.7 + 0.3 * player.skill / 100.0) * (1.0 + 0.12 * player.rank);
  const std::string made = shiftMakes(job);
  const double paid = fromGuild(player.settlement, job, wage);
  player.coin += paid;
  player.skill = std::min(100.f, player.skill + 2.0f);
  player.standing += 3.0f;
  player.lastShiftMinute = minute_;
  return say("You worked an 8-hour shift" + (made.empty() ? "" : " and made " + made) + util::fmt(": +%.0f coins, +2 skill, +3 standing.", paid) +
             (paid + 0.5 < wage ? " There is no more in the guild's purse." : "")), true;
}

bool Sim::playerDoCommission(int job, std::string* msg) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (job < 0 || job >= jobs.count()) return say("No guild"), false;
  if (player.job != job) return say("Join the guild first"), false;
  if (guildHallNearPlayer(14.f) != job) return say("Stand at the guild hall door first"), false;
  const JobDef& jd = jobs.at(job);
  int ri = econ.index(jd.commissionItem);
  if (ri < 0) return say("This guild has no commission for you"), false;
  float qty = jd.commissionQty;
  Settlement& s = world.settlements[(size_t)player.settlement];
  for (int kind : econ.kindsOf(ri))  // of whatever material the market has enough of, the usual one first
    if (s.marketStock[(size_t)ri] + 1e-4f < qty && s.marketStock[(size_t)kind] + 1e-4f >= qty) ri = kind;
  if (s.marketStock[(size_t)ri] + 1e-4f < qty) return say(util::fmt("The market has fewer than %.0f %s", qty, econ.def(ri).name.c_str())), false;
  double cost = (double)priceOf(player.settlement, ri) * qty;
  if (player.coin + 1e-6 < cost) return say(util::fmt("You need %.0f coins to buy %.0f %s", cost, qty, econ.def(ri).name.c_str())), false;
  player.coin -= cost;
  s.marketStock[(size_t)ri] -= qty;
  sales.sold(*this, -1, Sales::stallFor(*this, s.id, ri), ri, qty, cost, Sales::Someone, player.person);
  s.marketCoin += cost;
  guildSells(s.id, job, ri, qty);  // the guild puts them out for sale, and keeps the coin
  player.standing += jd.commissionStanding;
  return say(util::fmt("Commission delivered: +%.0f guild standing.", jd.commissionStanding)), true;
}

bool Sim::playerCommission(int job, const std::string& structureId, std::string* msg, bool loan) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (job < 0 || job >= jobs.count()) return say("No guild"), false;
  if (player.job != job) return say("Join the guild first"), false;
  if (guildHallNearPlayer(14.f) != job) return say("Stand at the guild hall door first"), false;
  return planning.playerAsks(*this, player.settlement, job, structureId, loan, msg) == Planning::Reply::Yes;
}

void Sim::buildingsChanged() {
  refreshStructures();
  mapWorkplaces();
  for (auto& a : agents) {  // whose place of work has become something else, or who worked at home for want of a better one
    if (!a.alive || a.boat >= 0 || a.hallDay || a.afield || a.spell || jobs.at(a.job).closed || feuds.prisoner(a)) continue;
    const Occupation& oc = jobs.occ(a.occ);
    if (oc.sites.empty() || oc.worksLand() || a.workAt == oc.later) continue;
    const int was = a.workB;
    const Vec2 stood = a.pitch;
    setWorkplace(a);
    if (a.workB == was) {
      a.pitch = stood;
      continue;
    }
    if (a.loc == LOC_work) a.loc = LOC_none, a.locBuilding = -1;
    if (a.moving && a.moveTo == LOC_work) a.moving = false, a.path.clear(), a.loc = LOC_none;
  }
}

bool Sim::isBuilder(const Agent& a) const {
  const auto& sites = jobs.occ(a.occ).sites;
  return !sites.empty() && jobs.sites[(size_t)sites[0]].id == "building_site";
}

bool Sim::playerBuyResource(int res, float qty, std::string* msg) {
  auto say = [&](const std::string& s) {
    if (msg) *msg = s;
  };
  if (res < 0 || res >= econ.count() || qty <= 0) return say("Nothing to buy"), false;
  if (player.settlement < 0 || player.settlement >= (int)world.settlements.size()) return say("No market here"), false;
  Settlement& s = world.settlements[(size_t)player.settlement];
  if (s.marketStock[(size_t)res] + 1e-4f < qty) return say("The market does not have that many"), false;
  double cost = (double)priceOf(player.settlement, res) * qty;
  if (player.coin + 1e-6 < cost) return say(util::fmt("You need %s coins", util::price(cost).c_str())), false;
  player.coin -= cost;
  s.marketStock[(size_t)res] -= qty;
  sales.sold(*this, -1, Sales::stallFor(*this, s.id, res), res, qty, cost, Sales::Someone, player.person);
  s.marketCoin += cost;
  return say(util::fmt("Bought %.0f %s for %s coins", qty, econ.def(res).name.c_str(), util::price(cost).c_str())), true;
}

// ============================================================ jobs board

const BoardPosting* Sim::activePosting() const {
  if (player.activeJob < 0 || player.activeJob >= jobs.count() || player.activePosting.empty()) return nullptr;
  return jobs.at(player.activeJob).posting(player.activePosting);
}

bool Sim::playerAcceptJob(int job, const std::string& postingId, std::string* msg) {
  auto say = [&](const std::string& t) {
    if (msg) *msg = t;
  };
  if (job < 0 || job >= jobs.count()) return say("No guild"), false;
  if (guildHallNearPlayer(14.f) != job) return say("Stand at the guild hall door first"), false;
  if (!player.joined[(size_t)job]) return say("Join the guild first"), false;
  const JobDef& jd = jobs.at(job);
  const BoardPosting* p = jd.posting(postingId);
  if (!p) return say("That notice is no longer on the board"), false;
  if (player.rank < p->minRank) return say(util::fmt("Requires guild rank %d to take this posting", p->minRank + 1)), false;
  if (!player.activePosting.empty()) return say("Finish or abandon your current job first"), false;
  const double due = (double)p->qty * priceOf(player.settlement, p->res) * kGuildPrice;  // what the goods will bring in
  if (guildCanPay(player.settlement, job) + due + 1e-6 < p->rewardCoin) return say("The guild's purse is too empty to pay for that. Come back in a few days"), false;
  player.activeJob = job;
  player.activePosting = p->id;
  return say(util::fmt("Accepted: %s. Bring %d %s to the hall.", p->title.c_str(), p->qty, econ.def(p->res).item.c_str())), true;
}

bool Sim::playerFinishJob(int job, std::string* msg) {
  auto say = [&](const std::string& t) {
    if (msg) *msg = t;
  };
  if (job < 0 || job >= jobs.count()) return say("No guild"), false;
  if (guildHallNearPlayer(14.f) != job) return say("Deliver the goods at the guild hall door"), false;
  if (player.activeJob != job || player.activePosting.empty()) return say("You have no posting to deliver for this guild"), false;
  const JobDef& jd = jobs.at(job);
  const BoardPosting* p = jd.posting(player.activePosting);
  if (!p) {
    player.activeJob = -1;
    player.activePosting.clear();
    return say("That notice has been taken down"), false;
  }
  const int have = playerHas(p->res);
  if (have < p->qty)
    return say(util::fmt("You need %d %s in your pack (you carry %d)", p->qty, econ.def(p->res).item.c_str(), have)), false;
  for (const Ware& w : playerGives(p->res, p->qty)) guildSells(player.settlement, job, w.res, w.qty);  // onto the stalls
  const double paid = fromGuild(player.settlement, job, p->rewardCoin);
  player.coin += paid;
  player.standing += p->rewardStanding;
  player.skill = std::min(100.f, player.skill + 0.5f);
  logEvent(0, util::fmt("Job done for the %s: %s (+%.0f coins)", jd.guild.name.c_str(), p->title.c_str(), paid));
  player.activeJob = -1;
  player.activePosting.clear();
  return say(util::fmt("Job done: +%.0f coins, +%.0f standing.", paid, p->rewardStanding) + (paid + 0.5 < p->rewardCoin ? " There is no more in the guild's purse." : "")), true;
}

bool Sim::playerAbandonJob(std::string* msg) {
  auto say = [&](const std::string& t) {
    if (msg) *msg = t;
  };
  if (player.activePosting.empty()) return say("You have no active job"), false;
  player.activeJob = -1;
  player.activePosting.clear();
  return say("Posting abandoned."), true;
}
