#include "sim/contracts.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <unordered_set>

#include "core/xml.h"
#include "sim/sim.h"

namespace {
const char* const kIds[Contracts::KIND_COUNT] = {"loan", "warrant", "marriage", "membership", "birth", "death", "lease", "title", "indenture"};
constexpr int kFirstCall = 8, kLastCall = 14;  // o'clock, between which people set off to sign something
constexpr int kEvery = 5;                      // minutes between two looks at who could go
constexpr int kLongest = 300;                  // minutes a visit may take before everybody goes back to work
constexpr int kBench = 3;                      // visits for each writer at a time, one at the desk and the others waiting
constexpr int kForGuests = 20;                 // minutes to wait for the witnesses
constexpr float kYearsBack = 10.f;             // the dead are in the books of the court for so long
constexpr float kKeeps = 2.f;                  // coins left to somebody who pays for a copy

int agentIndex(const Sim& sim, PersonId who) {
  const int i = who ? sim.families.person(who).agent : -1;
  return i >= 0 && sim.agents[(size_t)i].alive ? i : -1;
}

bool among(const std::vector<int>& list, int x) { return std::find(list.begin(), list.end(), x) != list.end(); }

int32_t tomorrow(const Sim& sim) { return (sim.minute() / Sim::kMinutesPerDay + 1) * Sim::kMinutesPerDay; }

// Can leave what they are doing, and set off now.
bool canCome(const Sim& sim, const Agent& a) {
  const int32_t m = sim.minute();
  return a.alive && !a.fetching && !a.onStage && !a.seated && !a.moving && !a.inCombat && !a.spell && !a.aboard && a.travelPhase == 0 && a.busyUntil <= m && a.calledOn <= m && a.activity != ACT_sleep &&
         !(a.patrolDuty && sim.onShift(a)) && !sim.feuds.prisoner(a);
}

bool there(const Agent& a, int office) { return a.alive && !a.moving && a.loc == LOC_errand && a.locBuilding == office; }

// A record of something that has happened. It is never over.
bool record(uint8_t kind) { return kind == Contracts::Birth || kind == Contracts::Death; }

// The loose copy that somebody can take to a notary; the lines of a child are in the hands of the parents.
bool theirs(const Contracts::Contract& c, const Contracts::Paper& p, PersonId who) {
  return !p.line && p.where != Contracts::Paper::Lost && (p.keeper == who || (c.kind == Contracts::Birth && p.keeper == c.a));
}

std::string dayText(int day) { return day < 0 ? std::string("long ago") : util::fmt("on day %d", day + 1); }
}  // namespace

// ============================================================ the file

bool ContractRules::load(const std::string& assetsDir, const Economy& econ, const Jobs& jobs, std::string& err) {
  const std::string path = util::pathJoin(assetsDir, "economy/contracts.xml");
  xml::Node root;
  if (!xml::parseFile(path, root, err)) return false;
  auto fail = [&](const std::string& what) { return err = path + ": " + what, false; };
  if (root.tag != "contracts") return fail("root element must be <contracts>");
  bool good = true;
  auto number = [&](const xml::Node& n, const char* key, float usual, float least, float most) {
    const std::string s = n.attr(key);
    if (s.empty()) return usual;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || *end || !(v >= least && v <= most)) good = false, err = path + ": bad value '" + s + "' for " + key;
    return v;
  };
  auto trades = [&](const xml::Node& n, const char* key) {
    std::vector<int> out;
    const std::string s = n.attr(key);
    for (size_t at = 0; at < s.size();) {
      const size_t comma = std::min(s.find(',', at), s.size());
      const std::string id = s.substr(at, comma - at);
      const int occ = jobs.occIndex(id);
      if (occ < 0) good = false, err = path + ": unknown trade '" + id + "'";
      else out.push_back(occ);
      at = comma + 1;
    }
    return out;
  };
  lose = number(root, "lose", lose, 0, 1), copyFee = number(root, "copy-fee", copyFee, 0, 10);
  keep = (int)number(root, "keep", (float)keep, 0, 10000), wait = (int)number(root, "wait", (float)wait, 1, 1000);
  notaries = trades(root, "notaries");
  sealing = (int)number(root, "sealing", (float)sealing, 1, 240), sealKeeps = number(root, "seal-keeps", sealKeeps, 0, 10000);
  kinds.assign(Contracts::KIND_COUNT, {});
  for (const xml::Node* n : root.childrenOf("contract")) {
    const std::string id = n->attr("id");
    const auto at = std::find_if(std::begin(kIds), std::end(kIds), [&](const char* k) { return id == k; });
    if (at == std::end(kIds)) return fail("unknown contract '" + id + "'");
    ContractKind& k = kinds[(size_t)(at - std::begin(kIds))];
    if (!k.id.empty()) return fail("contract '" + id + "' is there twice");
    k.id = id, k.name = n->attr("name", id);
    k.on = econ.index(n->attr("on"));
    if (k.on < 0) return fail("contract '" + id + "' is written on something unknown");
    k.sheet = number(*n, "sheet", k.sheet, 0, 100), k.copies = (int)number(*n, "copies", 1, 0, 2);
    k.fee = number(*n, "fee", 0, 0, 1000), k.freeBelow = number(*n, "free-below", 0, 0, 1000), k.notary = number(*n, "notary", 0, 0, 1000);
    k.minutes = (int)number(*n, "minutes", 15, 1, 240), k.guests = (int)number(*n, "guests", 0, 0, 8);
    k.book = n->attr("book") == "true", k.absent = n->attr("absent") == "true";
    if (k.copies == 0 && !k.book) return fail("contract '" + id + "' has neither copies nor a book");
    const std::string where = n->attr("at");
    if (where == "town_hall") k.at = ContractKind::TownHall;
    else if (where == "temple") k.at = ContractKind::Temple;
    else if (where == "guild_hall") k.at = ContractKind::GuildHall;
    else if (where == "courthouse") k.at = ContractKind::Court;
    else return fail("contract '" + id + "' is written nowhere: at=\"" + where + "\"");
    k.by = trades(*n, "by"), k.second = trades(*n, "second");
    if (k.by.empty() && k.at != ContractKind::GuildHall) return fail("nobody writes contract '" + id + "'");
  }
  for (size_t k = 0; k < kinds.size(); ++k)
    if (kinds[k].id.empty()) return fail(std::string("no contract '") + kIds[k] + "'");
  return good;
}

// ============================================================ the chest

Contracts::Contract* Contracts::mine(uint32_t id) {
  stale_ = true;
  const auto it = all_.find(id);
  return it == all_.end() ? nullptr : &it->second;
}

const Contracts::Contract* Contracts::find(uint32_t id) const {
  const auto it = all_.find(id);
  return it == all_.end() ? nullptr : &it->second;
}

const Contracts::Contract* Contracts::of(uint8_t kind, PersonId who) const {
  const auto it = by_[kind].find(who);
  return it == by_[kind].end() ? nullptr : find(it->second);
}

void Contracts::index() const {
  if (!stale_) return;
  stale_ = false, ++version_;
  for (auto& l : lying_) l.clear();
  for (auto& l : lines_) l.clear();
  for (auto& [id, c] : all_)
    for (size_t i = 0; i < c.papers.size(); ++i) {
      const Paper& p = c.papers[i];
      if (p.where != Paper::Kept || p.building < 0 || (p.line && c.over())) continue;
      if ((size_t)p.building >= lying_.size()) lying_.resize((size_t)p.building + 1), lines_.resize((size_t)p.building + 1);
      if (p.line) lines_[(size_t)p.building].push_back(id);
      else lying_[(size_t)p.building].push_back({id * 4 + (uint32_t)i, id, p.keeper});
    }
}

const std::vector<Contracts::Lying>& Contracts::lyingIn(int building) const {
  static const std::vector<Lying> none;
  index();
  return building >= 0 && (size_t)building < lying_.size() ? lying_[(size_t)building] : none;
}

const std::vector<uint32_t>& Contracts::linesIn(int building) const {
  static const std::vector<uint32_t> none;
  index();
  return building >= 0 && (size_t)building < lines_.size() ? lines_[(size_t)building] : none;
}

bool Contracts::lose(uint32_t key) {
  const Contract* had = find(key / 4);
  if (!had || key % 4 >= had->papers.size() || had->papers[key % 4].line || had->papers[key % 4].where != Paper::Kept) return false;
  Contract* c = mine(key / 4);
  c->papers[key % 4].where = Paper::Lost;
  ++tally.lost;
  tally.unproven += !c->proven();
  return true;
}

bool Contracts::recover(uint32_t key) {
  const Contract* had = find(key / 4);
  if (!had || key % 4 >= had->papers.size() || had->papers[key % 4].line || had->papers[key % 4].where != Paper::Lost) return false;
  tally.unproven -= !had->proven();
  --tally.lost;
  mine(key / 4)->papers[key % 4].where = Paper::Kept;
  return true;
}

int Contracts::homeOf(const Sim& sim, uint8_t kind, int town, int guild) const {
  switch (rules.kinds[kind].at) {
    case ContractKind::TownHall: return sim.townHall(town);
    case ContractKind::Temple: {
      const Building* b = sim.world.findPublic(town, "temple");
      return b ? b->id : -1;
    }
    case ContractKind::Court: {
      const Building* b = sim.world.findPublic(town, "courthouse");
      return b ? b->id : sim.townHall(town);
    }
    default: {
      const std::vector<int>& halls = sim.world.settlements[(size_t)town].guildHall;
      return guild >= 0 && (size_t)guild < halls.size() ? halls[(size_t)guild] : -1;
    }
  }
}

// Guilds that keep a book: not the thieves, not the servants of a manor, and nobody signs up as a beggar.
static bool keepsBook(const Sim& sim, const Agent& a) {
  const JobDef& g = sim.jobs.at(a.job);
  return !g.closed && !g.underworld && !sim.jobs.occ(a.occ).begs && sim.world.settlements[a.settlement].guildHall[a.job] >= 0;
}

int Contracts::landlords(const Sim& sim, int town) const {
  const int manor = town < (int)sim.nobility.houses.size() ? sim.nobility.houses[(size_t)town].manor : -1;
  return manor >= 0 ? manor : homeOf(sim, Lease, town, -1);
}

Contracts::Contract Contracts::drawnUp(const Visit& v) {
  Contract c;
  c.kind = v.kind, c.town = v.town, c.guild = v.guild, c.a = v.a, c.b = v.b, c.purpose = v.purpose, c.when = v.when;
  if (v.kind == Lease || v.kind == Title || v.kind == Indenture) c.about = v.about, c.sum = v.sum;
  return c;
}

uint32_t Contracts::write(Sim& sim, Contract c, int writer, double fee, bool haveSheet) {
  const ContractKind& k = rules.kinds[c.kind];
  if (!haveSheet && !takeSheet(sim, c.town, c.kind, writer)) return 0;
  c.id = next_++, c.made = sim.day(), c.ended = -1;
  if (writer >= 0) c.writer = sim.agents[(size_t)writer].person;
  c.papers.clear();
  const int office = c.kind == Lease ? landlords(sim, c.town) : homeOf(sim, c.kind, c.town, c.guild);
  const PersonId keeper = c.kind == Birth && c.told ? c.told : c.a == sim.player.person && c.b ? c.b : c.a;  // a parent carries it home
  if (k.copies == 2 || (k.copies == 1 && !k.book)) c.papers.push_back({Paper::Kept, false, kNoPerson, office});
  if (k.copies == 2 || (k.copies == 1 && k.book)) c.papers.push_back({Paper::Carried, false, keeper, sim.families.person(keeper).home}), carried_.push_back(c.id);
  if (k.book) c.papers.push_back({Paper::Kept, true, kNoPerson, office});
  if (c.kind != Warrant)
    for (PersonId who : {c.a, c.b})
      if (who) by_[c.kind][who] = c.id;
  payFee(sim, writer, c.town, fee);
  if (c.kind == Lease) {
    if (double& coffer = sim.nobility.seats[(size_t)c.town].coffer; coffer >= k.fee) coffer -= k.fee, payFee(sim, writer, c.town, k.fee);
    sim.leases.written((int)c.about, c.id);
  }
  ++tally.written[c.kind];
  if (k.notary > 0 && !rules.notaries.empty()) fresh_.push_back(c.id);
  const uint32_t id = c.id;
  all_.emplace(id, std::move(c));
  stale_ = true;
  return id;
}

void Contracts::end(uint32_t id, int day) {
  Contract* c = mine(id);
  if (!c || c->over()) return;
  c->ended = day;
  for (PersonId who : {c->a, c->b})
    if (const auto it = by_[c->kind].find(who); it != by_[c->kind].end() && it->second == id) by_[c->kind].erase(it);
}

void Contracts::enrol(Sim& sim, PersonId who, int guild, int town) {
  Visit v;
  v.kind = Membership, v.town = town, v.guild = guild, v.a = who;
  Contract c;
  c.kind = Membership, c.town = town, c.guild = guild, c.a = who;
  const int writer = anyWriter(sim, v);
  takeSheet(sim, town, Membership, writer);  // there is always room for one more line
  write(sim, c, writer, 0, true);
}

void Contracts::carry(uint32_t id, PersonId by) {
  if (Contract* c = mine(id))
    for (Paper& p : c->papers)
      if (!p.line && p.where == Paper::Kept) return void((p.where = Paper::Carried, p.keeper = by));
}

void Contracts::putBack(uint32_t id) {
  if (Contract* c = mine(id))
    for (Paper& p : c->papers)
      if (p.where == Paper::Carried) p.where = Paper::Kept, p.keeper = kNoPerson;
}

void Contracts::found(Sim& sim) {
  stale_ = true;
  all_.clear(), visits.clear(), carried_.clear(), desks_.clear(), fresh_.clear();
  for (auto& m : by_) m.clear();
  wait_.assign(sim.world.settlements.size() * KIND_COUNT, 0.f);
  next_ = 1, tally = {};
  std::vector<int> office(sim.world.settlements.size() * KIND_COUNT, -1);
  for (const Settlement& s : sim.world.settlements)
    for (uint8_t k = 0; k < KIND_COUNT; ++k)
      if (k != Membership) office[(size_t)s.id * KIND_COUNT + k] = homeOf(sim, k, s.id, -1);
  auto old = [&](uint8_t kind, int town, int guild, PersonId a, PersonId b, int home) -> Contract& {
    Contract c;
    c.id = next_++, c.kind = kind, c.town = town, c.guild = guild, c.a = a, c.b = b, c.made = -1;
    if (home >= 0) c.papers.push_back({Paper::Kept, false, a, home});
    c.papers.push_back({Paper::Kept, true, kNoPerson, kind == Membership ? homeOf(sim, kind, town, guild) : office[(size_t)town * KIND_COUNT + kind]});
    for (PersonId who : {a, b})
      if (who) by_[kind][who] = c.id;
    return all_.emplace_hint(all_.end(), c.id, std::move(c))->second;
  };
  for (const Settlement& s : sim.world.settlements)
    for (PersonId id : sim.families.living(s.id))
      if (const PersonId with = sim.families.spouseOf(id); with && !sim.families.person(id).woman) old(Marriage, s.id, -1, id, with, sim.families.person(id).home);
  for (const Agent& a : sim.agents)
    if (a.alive && a.person && keepsBook(sim, a)) old(Membership, a.settlement, a.job, a.person, kNoPerson, -1);
  // the books of the court, in the order it all happened
  std::vector<std::pair<float, uint32_t>> past;
  const Families& f = sim.families;
  for (const Person& p : f.all()) {
    if (!p.id || p.gone || p.id == sim.player.person || (size_t)p.town >= sim.world.settlements.size()) continue;
    if (p.alive()) past.push_back({p.born, p.id * 2});
    else if (f.now() - p.died < kYearsBack) past.push_back({p.died, p.id * 2 + 1});
  }
  std::sort(past.begin(), past.end());
  for (auto& [at, e] : past) {
    const Person& p = f.person(e / 2);
    Contract& c = old(e & 1 ? Death : Birth, p.town, -1, p.id, kNoPerson, -1);
    c.when = std::min(-1, (int)std::floor((at - f.now()) * f.rules.daysPerYear)), c.purpose = p.cause;
  }
}

// ============================================================ asking

bool Contracts::asked(uint8_t kind, PersonId a, int32_t* since) const {
  for (const Visit& v : visits)
    if (!v.copy && v.kind == kind && (v.a == a || v.b == a)) {
      if (since) *since = v.asked;
      return true;
    }
  return false;
}

double Contracts::promised(int town) const {
  double sum = 0;
  for (const Visit& v : visits)
    if (!v.copy && v.kind == Loan && v.town == town) sum += v.sum + rules.kinds[Loan].fee;
  return sum;
}

void Contracts::askLoan(Sim& sim, const Agent& a, uint8_t purpose, float sum) {
  Visit v;
  v.kind = Loan, v.purpose = purpose, v.town = a.settlement, v.a = a.person, v.sum = sum;
  v.asked = v.notBefore = sim.minute();
  v.coming = {a.person}, v.needed = 1;
  visits.push_back(v);
}

uint32_t Contracts::foundLease(Sim& sim, PersonId tenant, int town, int building, float rent, int until) {
  Contract c;
  c.id = next_++, c.kind = Lease, c.town = town, c.a = tenant, c.about = (uint32_t)building, c.sum = rent, c.when = until, c.made = -1;
  c.papers = {{Paper::Kept, false, kNoPerson, landlords(sim, town)}, {Paper::Kept, false, tenant, building}};
  by_[Lease][tenant] = c.id;
  stale_ = true;
  return all_.emplace_hint(all_.end(), c.id, std::move(c))->first;
}

void Contracts::askLease(Sim& sim, PersonId tenant, int town, int building, float rent, int until) {
  Visit v;
  v.kind = Lease, v.town = town, v.a = tenant, v.about = (uint32_t)building, v.sum = rent, v.when = until;
  v.asked = v.notBefore = sim.minute();
  v.coming = {tenant}, v.needed = 1;
  visits.push_back(v);
}

void Contracts::askIndenture(Sim& sim, PersonId youth, PersonId master, int town, int occ, int days, float fee) {
  Visit v;
  v.kind = Indenture, v.town = town, v.a = youth, v.b = master, v.about = (uint32_t)occ, v.sum = fee, v.when = days;
  v.asked = v.notBefore = sim.minute();
  v.coming = {youth}, v.needed = 1;
  visits.push_back(v);
}

bool Contracts::free(const Sim& sim, const Agent& a) const { return canCome(sim, a); }

void Contracts::askTitle(Sim& sim, PersonId holder, int town, int building, bool freehold) {
  Visit v;
  v.kind = Title, v.purpose = freehold, v.town = town, v.a = holder, v.about = (uint32_t)building;
  v.asked = v.notBefore = sim.minute();
  v.coming = {holder}, v.needed = 1;
  if (holder != sim.player.person) return visits.push_back(v);
  write(sim, drawnUp(v), anyWriter(sim, v), 0);  // the player has it sent
}

void Contracts::passOn(uint32_t id, PersonId to) {
  Contract* c = mine(id);
  if (!c || c->over()) return;
  if (const auto it = by_[c->kind].find(c->a); it != by_[c->kind].end() && it->second == id) by_[c->kind].erase(it);
  for (Paper& p : c->papers)
    if (p.keeper == c->a) p.keeper = to;
  c->a = to;
  by_[c->kind][to] = id;
}

void Contracts::askWarrant(Sim& sim, PersonId debtor, int town, uint32_t note, float sum) {
  Visit v;
  v.kind = Warrant, v.town = town, v.a = debtor, v.about = note, v.sum = sum;
  v.asked = v.notBefore = sim.minute();
  visits.push_back(v);  // whichever collector is free fetches it
}

// ============================================================ who writes

bool Contracts::canWrite(const Sim& sim, const Visit& v, const Agent& a) const {
  if (!a.alive || a.settlement != v.town || std::find(v.coming.begin(), v.coming.end(), a.person) != v.coming.end()) return false;
  if (v.seal) return among(rules.notaries, a.occ);
  const ContractKind& k = rules.kinds[v.kind];
  if (!k.by.empty()) return among(k.by, a.occ);
  return a.job == v.guild && (a.hallDay || sim.jobs.at(a.job).worksInHall) && a.locBuilding == homeOf(sim, v.kind, v.town, v.guild);
}

static bool atDesk(const Agent& a) { return a.alive && a.loc == LOC_work && a.locBuilding >= 0 && a.room >= 0 && !a.moving && !a.fetching && !a.inCombat && !a.spell; }

int Contracts::freeWriter(const Sim& sim, const Visit& v) const {
  for (int i : desks_) {
    const Agent& a = sim.agents[(size_t)i];
    if (atDesk(a) && a.locBuilding == v.office && a.deskUntil <= sim.minute() && a.busyUntil <= sim.minute() && canWrite(sim, v, a)) return i;
  }
  return -1;
}

int Contracts::anyWriter(const Sim& sim, const Visit& v) const {
  const ContractKind& k = rules.kinds[v.kind];
  int best = -1;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.settlement != v.town || a.person == v.a || a.person == v.b) continue;
    if (k.by.empty() ? a.job != v.guild : !among(k.by, a.occ)) continue;
    if (best < 0 || a.rank > sim.agents[(size_t)best].rank) best = (int)a.id;
  }
  return best;
}

// Somebody else who may sign, in the same house if there is one, or the paper is sent over to them.
int Contracts::secondFor(const Sim& sim, const ContractKind& k, int town, int office, int writer) const {
  if (k.second.empty()) return -1;
  int best = -1;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.settlement != town || (int)a.id == writer || !among(k.second, a.occ)) continue;
    if (a.locBuilding == office) return (int)a.id;
    if (best < 0) best = (int)a.id;
  }
  return best;
}

// The town buys the sheet for its officials, and a guild for its members.
bool Contracts::takeSheet(Sim& sim, int town, uint8_t kind, int writer) {
  const ContractKind& k = rules.kinds[kind];
  Settlement& s = sim.world.settlements[(size_t)town];
  s.demandToday[(size_t)k.on] += k.sheet;
  if (s.marketStock[(size_t)k.on] < k.sheet) return ++tally.noSheet, false;
  s.marketStock[(size_t)k.on] -= k.sheet;
  const double cost = (double)k.sheet * sim.priceOf(town, k.on);
  double* chest = &s.treasury;
  if (writer >= 0 && !sim.salaried(sim.jobs.occ(sim.agents[(size_t)writer].occ)))
    if (double& purse = sim.planning.purses[(size_t)town * (size_t)sim.jobs.count() + sim.agents[(size_t)writer].job]; purse >= cost) chest = &purse;
  *chest -= cost, s.marketCoin += cost;
  (k.on == sim.econ.index("vellum") ? tally.vellum : tally.parchment) += k.sheet;
  return true;
}

bool Contracts::sealToBeHad(const Sim& sim, int town) {
  return sim.econ.seals < 0 || sim.world.settlements[(size_t)town].marketStock[(size_t)sim.econ.seals] >= 1.f;
}

double Contracts::takeSeal(Sim& sim, int town) {
  if (sim.econ.seals < 0) return 0;
  Settlement& s = sim.world.settlements[(size_t)town];
  s.demandToday[(size_t)sim.econ.seals] += 1.f;
  if (!sealToBeHad(sim, town)) return ++tally.noSeal, -1;
  s.marketStock[(size_t)sim.econ.seals] -= 1.f;
  const double price = sim.priceOf(town, sim.econ.seals);
  s.marketCoin += price;
  return ++tally.seals, price;
}

void Contracts::payFee(Sim& sim, int writer, int town, double fee) {
  if (fee <= 0) return;
  tally.fees += fee;
  if (writer < 0) return void(sim.world.settlements[(size_t)town].treasury += fee);
  Agent& a = sim.agents[(size_t)writer];
  a.coin += (float)fee, a.earned += (float)fee;
}

// ============================================================ the visit

// What it was about has been settled otherwise.
bool Contracts::pointless(const Sim& sim, const Visit& v) const {
  if (v.copy) {
    const Contract* c = find(v.about);
    if (v.seal) return !c || c->over() || c->notary || std::none_of(c->papers.begin(), c->papers.end(), [&](const Paper& p) { return theirs(*c, p, v.coming[0]); });
    return !c || c->over() || !c->proven() || std::none_of(c->papers.begin(), c->papers.end(), [](const Paper& p) { return p.where == Paper::Lost; });
  }
  if (record(v.kind)) return of(v.kind, v.a) != nullptr;
  const Person& p = sim.families.person(v.a);
  if (!p.alive()) return true;
  switch (v.kind) {
    case Loan: return p.town != v.town || sim.debts.of(v.a) != nullptr;
    case Warrant: {
      const Debts::Debt* d = sim.debts.of(v.a);
      return !d || d->note != v.about || d->warrant || d->overdue <= 0 || p.town != v.town;
    }
    case Marriage: return sim.families.spouseOf(v.a) != v.b;
    case Lease: {
      const Leases::Lease* l = sim.leases.at((int)v.about);
      return !l || l->tenant != v.a || l->paper || l->until != v.when;
    }
    case Title: {
      const Planning::Works* k = sim.planning.ownerOf((int)v.about);
      return !k || k->person != v.a;
    }
    case Indenture: {
      const Apprentices::Training* t = sim.apprentices.of(v.a);
      return !t || t->paper || t->occ != (int)v.about;
    }
    default: return p.agent < 0 || sim.agents[(size_t)p.agent].job != v.guild || p.town != v.town;
  }
}

void Contracts::send(Sim& sim, Visit& v, Agent& a) {
  a.fetching = true;
  a.listening = -1, a.seated = false;
  if (a.loc == LOC_errand) a.loc = LOC_none;
  if (a.locBuilding == v.office && a.room >= 0) a.loc = LOC_errand, a.activity = ACT_idle;  // in the house already
  else sim.startMove(a, LOC_errand, v.office);
}

void Contracts::release(Sim& sim, Visit& v) {
  if (v.stage == Visit::Agreed) return;
  for (PersonId who : v.coming) {
    const int i = sim.families.person(who).agent;
    if (i < 0) continue;
    Agent& a = sim.agents[(size_t)i];
    if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_none, a.activity = ACT_idle;
    if (a.loc == LOC_errand) a.loc = LOC_none, a.activity = ACT_idle;
    a.fetching = false, a.deskUntil = 0;
    if (v.stage == Visit::Writing) a.busyUntil = std::min(a.busyUntil, sim.minute());
  }
  if (v.writer >= 0 && sim.agents[(size_t)v.writer].person == v.writerWas) sim.agents[(size_t)v.writer].deskUntil = 0, sim.agents[(size_t)v.writer].busyUntil = std::min(sim.agents[(size_t)v.writer].busyUntil, sim.minute());
  v.coming.resize(std::min(v.coming.size(), v.needed));
  if (v.kind == Warrant && !v.copy) v.coming.clear(), v.needed = 0;
  v.stage = Visit::Agreed, v.writer = -1, v.writerWas = kNoPerson, v.until = 0;
}

// Sends off everybody who can sign something now, as long as there is room on the writers' benches.
void Contracts::summon(Sim& sim) {
  const int32_t m = sim.minute();
  std::unordered_map<int, int> bench;  // office -> visits there
  for (const Visit& v : visits)
    if (v.stage != Visit::Agreed) ++bench[v.office];
  for (size_t n = 0; n < visits.size();) {
    Visit& v = visits[n];
    if (v.stage != Visit::Agreed || v.notBefore > m) {
      ++n;
      continue;
    }
    if (pointless(sim, v)) {
      visits.erase(visits.begin() + (std::ptrdiff_t)n);
      continue;
    }
    ++n;
    const ContractKind& k = rules.kinds[v.kind];
    if (v.kind == Warrant && !v.copy) {
      v.coming.clear();
      for (const Agent& c : sim.agents)
        if (Debts::collects(sim, c) && c.settlement == v.town && c.person != v.a && !c.hallDay && sim.onShift(c) && canCome(sim, c)) {
          v.coming = {c.person};
          break;
        }
      if (v.coming.empty()) continue;
      v.needed = 1;
    }
    bool ready = true;
    for (size_t i = 0; i < v.needed && ready; ++i) {
      const int a = agentIndex(sim, v.coming[i]);
      ready = a >= 0 && sim.agents[(size_t)a].settlement == v.town && canCome(sim, sim.agents[(size_t)a]);
    }
    if (!ready) continue;
    // to the usual place if somebody writes there today, or else to where one of them works
    const int usual = homeOf(sim, v.kind, v.town, v.guild);
    std::unordered_map<int, int> writers;
    int office = -1;
    for (int i : desks_)
      if (const Agent& a = sim.agents[(size_t)i]; atDesk(a) && canWrite(sim, v, a)) ++writers[a.locBuilding];
    for (int i : desks_) {
      const int b = sim.agents[(size_t)i].locBuilding;
      if (const auto w = writers.find(b); w == writers.end() || bench[b] >= kBench * w->second) continue;
      if (office < 0 || b == usual) office = b;
    }
    if (office < 0) continue;
    if (!v.seal && sim.world.settlements[(size_t)v.town].marketStock[(size_t)k.on] < k.sheet) {  // nothing to write on: the market hears of it
      sim.world.settlements[(size_t)v.town].demandToday[(size_t)k.on] += k.sheet;
      ++tally.noSheet;
      v.notBefore = tomorrow(sim);
      continue;
    }
    if (v.seal && !sealToBeHad(sim, v.town)) {
      takeSeal(sim, v.town);  // asks for one
      v.notBefore = tomorrow(sim);
      continue;
    }
    if (k.guests && !v.copy) {  // parents, brothers and sisters are asked first, then whoever they live with
      std::vector<PersonId> kin;
      for (PersonId who : {v.a, v.b}) {
        const Person& p = sim.families.person(who);
        kin.push_back(p.father), kin.push_back(p.mother);
        for (PersonId q : sim.families.siblingsOf(who)) kin.push_back(q);
        if (p.home >= 0)
          for (PersonId q : sim.families.atHome(p.home)) kin.push_back(q);
      }
      for (PersonId q : kin) {
        if ((int)(v.coming.size() - v.needed) >= k.guests) break;
        if (const int a = agentIndex(sim, q); a >= 0 && sim.agents[(size_t)a].settlement == v.town && std::find(v.coming.begin(), v.coming.end(), q) == v.coming.end() && canCome(sim, sim.agents[(size_t)a])) v.coming.push_back(q);
      }
    }
    v.office = office, v.stage = Visit::Coming, v.began = m, v.until = 0;
    ++bench[office];
    if (v.seal)  // out of the chest and into the pocket
      if (Contract* c = mine(v.about))
        for (Paper& p : c->papers)
          if (theirs(*c, p, v.coming[0]) && p.where == Paper::Kept) p.where = Paper::Carried, p.keeper = v.coming[0], carried_.push_back(c->id);
    for (PersonId who : v.coming) send(sim, v, sim.agents[(size_t)sim.families.person(who).agent]);
  }
}

void Contracts::minute(Sim& sim) {
  const int32_t m = sim.minute();
  const int h = sim.hour();
  if (m % kEvery == 0 && !visits.empty()) {
    desks_.clear();
    for (const Agent& a : sim.agents)
      if (atDesk(a) && (a.hallDay || sim.jobs.at(a.job).worksInHall || among(rules.notaries, a.occ) || std::any_of(rules.kinds.begin(), rules.kinds.end(), [&](const ContractKind& k) { return among(k.by, a.occ); }))) desks_.push_back((int)a.id);
    if (h >= kFirstCall && h < kLastCall) summon(sim);
  }
  if (m % 10 == 0)
    for (size_t i = 0; i < carried_.size();) {  // into the chest, as soon as they are home
      Contract* c = mine(carried_[i]);
      bool home = !c;
      if (c)
        for (Paper& p : c->papers)
          if (p.where == Paper::Carried)
            if (const int a = agentIndex(sim, p.keeper); a < 0 || (sim.agents[(size_t)a].loc == LOC_home && !sim.agents[(size_t)a].moving)) p.where = Paper::Kept, p.building = sim.families.person(p.keeper).home, p.keeper = c->kind == Birth ? c->a : p.keeper, home = true;
      if (home) carried_[i] = carried_.back(), carried_.pop_back();
      else ++i;
    }
  for (size_t n = 0; n < visits.size();) {
    Visit& v = visits[n++];
    if (v.stage == Visit::Agreed) continue;
    const ContractKind& k = rules.kinds[v.kind];
    bool lost = m < v.began || m - v.began > kLongest;  // or the clock was set
    for (size_t i = 0; i < v.needed; ++i) lost |= agentIndex(sim, v.coming[i]) < 0;
    if (v.writer >= 0) lost |= !sim.agents[(size_t)v.writer].alive || sim.agents[(size_t)v.writer].person != v.writerWas || sim.agents[(size_t)v.writer].inCombat;
    if (lost) {
      release(sim, v);
      v.notBefore = tomorrow(sim);
      continue;
    }
    for (PersonId who : v.coming)  // on duty all the same
      if (const int i = agentIndex(sim, who); i >= 0 && Debts::collects(sim, sim.agents[(size_t)i]) && !sim.onCall(sim.agents[(size_t)i], h)) {
        Agent& c = sim.agents[(size_t)i];
        sim.payWage(c);
      }
    if (v.stage == Visit::Coming) {
      size_t here = 0, all = 0;
      for (size_t i = 0; i < v.coming.size(); ++i) {
        const int j = agentIndex(sim, v.coming[i]);
        if (j < 0) continue;
        Agent& a = sim.agents[(size_t)j];
        if (there(a, v.office)) here += i < v.needed, ++all;
        else if (!a.moving && !a.inCombat && !a.spell) send(sim, v, a);
      }
      if (here < v.needed) continue;
      if (all < v.coming.size()) {
        if (!v.until) v.until = m + kForGuests;
        if (m < v.until) continue;
      }
      const int w = freeWriter(sim, v);
      if (w < 0) continue;
      if (!v.seal && !takeSheet(sim, v.town, v.kind, w)) {
        release(sim, v);
        v.notBefore = tomorrow(sim);
        continue;
      }
      if (v.seal) {
        const double seal = takeSeal(sim, v.town);
        if (seal < 0) {
          release(sim, v);
          v.notBefore = tomorrow(sim);
          continue;
        }
        Agent& notary = sim.agents[(size_t)w];
        notary.coin -= (float)seal, notary.earned -= (float)seal;
      }
      v.stage = Visit::Writing, v.writer = w, v.writerWas = sim.agents[(size_t)w].person, v.until = m + (v.seal ? rules.sealing : k.minutes);
      uint8_t seat = 0;
      auto sit = [&](Agent& a, uint8_t doing) {
        a.deskUntil = a.busyUntil = v.until, a.deskWith = (uint32_t)w, a.deskSeat = seat++, a.activity = doing, a.lying = false;
        a.room = -1;  // up from where they were
        sim.placeIndoors(a);
      };
      sit(sim.agents[(size_t)w], ACT_study);
      for (PersonId who : v.coming)
        if (const int j = agentIndex(sim, who); j >= 0 && there(sim.agents[(size_t)j], v.office)) sit(sim.agents[(size_t)j], ACT_social);
      continue;
    }
    if (sim.salaried(sim.jobs.occ(sim.agents[(size_t)v.writer].occ))) {
      Agent& w = sim.agents[(size_t)v.writer];
      sim.payWage(w);
    }
    if (m < v.until) continue;
    const bool done = sign(sim, v);
    if (done && !v.copy) {
      const float days = (float)(m - v.asked) / (float)Sim::kMinutesPerDay;
      tally.waited[v.kind] += days;
      float& w = wait_[(size_t)v.town * KIND_COUNT + v.kind];
      w += (days - w) * 0.15f;
    }
    release(sim, v);
    visits.erase(visits.begin() + (std::ptrdiff_t)--n);
  }
  if (!fresh_.empty()) toNotary(sim);
}

// Whoever has a new paper in the pocket, and the coin for it, has a notary put a seal on it. What was borrowed is not for that.
void Contracts::toNotary(Sim& sim) {
  for (uint32_t id : fresh_) {
    const Contract* c = find(id);
    if (!c || c->notary) continue;
    for (const Paper& p : c->papers) {
      const int i = p.line || p.where != Paper::Carried ? -1 : agentIndex(sim, p.keeper);
      if (i < 0 || sim.agents[(size_t)i].coin - (c->kind == Loan ? c->sum : 0.f) < rules.kinds[c->kind].notary + rules.sealKeeps) continue;
      Visit v;
      v.kind = c->kind, v.copy = v.seal = true, v.about = id, v.town = c->town, v.guild = c->guild, v.a = c->a, v.b = c->b, v.sum = c->sum;
      v.asked = v.notBefore = sim.minute(), v.coming = {p.keeper}, v.needed = 1;
      visits.push_back(v);
      break;
    }
  }
  fresh_.clear();
}

bool Contracts::sign(Sim& sim, Visit& v) {
  if (pointless(sim, v)) return false;
  if (v.seal) return sealIt(sim, v), true;
  if (v.copy) return copyOut(sim, v), true;
  const ContractKind& k = rules.kinds[v.kind];
  switch (v.kind) {
    case Loan: return sim.debts.lend(sim, sim.agents[(size_t)sim.families.person(v.a).agent], (Debts::Purpose)v.purpose, v.sum, v.writer, true);
    case Warrant: return sim.debts.warranted(sim, v.a, v.town, v.writer, secondFor(sim, k, v.town, v.office, v.writer));
    default: break;
  }
  Contract c = drawnUp(v);
  if (record(v.kind) && !v.coming.empty()) c.told = v.coming[0];
  for (size_t i = v.needed; i < v.coming.size(); ++i)
    if (const int j = agentIndex(sim, v.coming[i]); j >= 0 && there(sim.agents[(size_t)j], v.office)) c.guests.push_back(v.coming[i]);
  if (k.guests)  // whoever happens to be there signs for guests who have not come
    for (const Agent& a : sim.agents) {
      if ((int)c.guests.size() >= k.guests) break;
      if (a.alive && !a.moving && a.locBuilding == v.office && a.room >= 0 && (int)a.id != v.writer && std::find(v.coming.begin(), v.coming.end(), a.person) == v.coming.end()) c.guests.push_back(a.person);
    }
  // the two share the fee as they can
  double fee = 0;
  if (k.fee > 0 && v.a) {
    Agent* pay[2] = {nullptr, nullptr};
    int n = 0;
    float have = 0;
    for (PersonId who : {c.told ? c.told : v.a, v.b})
      if (const int j = agentIndex(sim, who); j >= 0) pay[n++] = &sim.agents[(size_t)j], have += pay[n - 1]->coin;
    if (have >= k.freeBelow && have >= k.fee)
      for (int i = 0; i < n; ++i) {
        const float part = k.fee * pay[i]->coin / have;
        pay[i]->coin -= part, fee += part;
      }
  }
  return write(sim, c, v.writer, fee, true) != 0;
}

// From the copy that is left, or from the book.
void Contracts::copyOut(Sim& sim, Visit& v) {
  Contract* c = mine(v.about);
  const double fee = rules.kinds[c->kind].fee * rules.copyFee;
  const int j = agentIndex(sim, v.coming.empty() ? c->a : v.coming[0]);
  if (j >= 0 && fee > 0) {
    const float paid = std::min((float)fee, std::max(0.f, sim.agents[(size_t)j].coin));
    sim.agents[(size_t)j].coin -= paid;
    payFee(sim, v.writer, v.town, paid);
  }
  for (Paper& p : c->papers)
    if (p.where == Paper::Lost) p.where = Paper::Carried, carried_.push_back(c->id);
  ++tally.copies;
}

// The notary puts a name and a seal on it, and a line in a book of their own, which is as good as another copy.
void Contracts::sealIt(Sim& sim, Visit& v) {
  Contract* c = mine(v.about);
  Agent& a = sim.agents[(size_t)agentIndex(sim, v.coming[0])];
  const float paid = std::min(rules.kinds[c->kind].notary, std::max(0.f, a.coin));
  a.coin -= paid;
  payFee(sim, v.writer, v.town, paid);
  c->notary = sim.agents[(size_t)v.writer].person, c->sealed = sim.day();
  c->papers.push_back({Paper::Kept, true, kNoPerson, v.office});
  ++tally.sealed;
}

void Contracts::settle(Sim& sim) {
  for (Visit& v : visits)
    if (v.stage != Visit::Agreed) release(sim, v), v.notBefore = sim.minute();
  for (uint32_t id : carried_)
    if (Contract* c = mine(id))
      for (Paper& p : c->papers)
        if (p.where == Paper::Carried) p.where = Paper::Kept, p.building = sim.families.person(p.keeper).home, p.keeper = c->kind == Birth ? c->a : p.keeper;
  carried_.clear();
}

// ============================================================ the night

// A birth is told by a parent, a death by whoever was closest.
void Contracts::register_(Sim& sim, uint8_t kind, PersonId who, int when) {
  const Families& f = sim.families;
  const Person& p = f.person(who);
  if ((size_t)p.town >= sim.world.settlements.size() || who == sim.player.person || of(kind, who)) return;
  std::vector<PersonId> near;
  if (kind == Death) {
    near.push_back(p.spouse);
    for (PersonId c : p.children) near.push_back(c);
  }
  near.push_back(p.father), near.push_back(p.mother);
  if (kind == Death)
    for (PersonId s : f.siblingsOf(who)) near.push_back(s);
  if (p.home >= 0)
    for (PersonId h : f.atHome(p.home)) near.push_back(h);
  Visit v;
  v.kind = kind, v.town = p.town, v.a = who, v.purpose = p.cause, v.when = when;
  v.asked = v.notBefore = sim.minute();
  for (PersonId q : near)
    if (const int i = q == who ? -1 : agentIndex(sim, q); i >= 0 && sim.agents[(size_t)i].settlement == p.town) {
      v.coming = {q};
      break;
    }
  v.needed = 1;
  if (!v.coming.empty()) return visits.push_back(v);
  Contract c;  // with nobody left to come, the court hears of it all the same
  c.kind = kind, c.town = v.town, c.a = who, c.purpose = v.purpose, c.when = when;
  const int writer = anyWriter(sim, v);
  takeSheet(sim, v.town, kind, writer);  // there is always room for one more line
  write(sim, c, writer, 0, true);
  ++tally.absent[kind];
}

void Contracts::night(Sim& sim) {
  const int day = sim.day();
  const int32_t m = sim.minute();
  const Families& f = sim.families;
  stale_ = true;
  // ---- what is over, what has moved house, and what the mice have had
  std::unordered_set<uint32_t> copying;
  std::unordered_set<PersonId> asking[KIND_COUNT];
  for (const Visit& v : visits) {
    if (v.copy) copying.insert(v.about);
    else asking[v.kind].insert(v.a);
  }
  for (auto it = all_.begin(); it != all_.end();) {
    Contract& c = it->second;
    if (c.kind == Birth && c.papers.size() > 1 && !f.person(c.a).alive()) c.papers.erase(std::remove_if(c.papers.begin(), c.papers.end(), [](const Paper& p) { return !p.line; }), c.papers.end());  // goes into the grave with them
    if (!c.over()) {
      if (c.kind == Marriage && f.spouseOf(c.a) != c.b) end(c.id, day);
      if (c.kind == Membership && c.a != sim.player.person) {
        const int i = f.person(c.a).alive() ? agentIndex(sim, c.a) : -1;
        if (i < 0 || sim.agents[(size_t)i].job != c.guild || sim.agents[(size_t)i].settlement != c.town || sim.jobs.occ(sim.agents[(size_t)i].occ).begs) end(c.id, day);
      }
    }
    if (const Person& p = f.person(c.a); record(c.kind) && p.cause != DC_none && f.now() - p.died > kYearsBack) {  // a new book is begun, without them
      by_[c.kind].erase(c.a);
      it = all_.erase(it);
      continue;
    }
    if (c.over() && day - c.ended > rules.keep) {
      it = all_.erase(it);
      continue;
    }
    ++it;
    if (c.over()) continue;
    for (Paper& p : c.papers) {
      if (p.line || !p.keeper || p.where == Paper::Carried) continue;
      if (const Person& who = f.person(p.keeper); !who.alive() && c.b) p.keeper = p.keeper == c.a ? c.b : c.a;
      if (const int home = f.person(p.keeper).home; home >= 0) p.building = home;
      if (p.where == Paper::Kept && hashFloat((int)c.id, day, 6171) < rules.lose) {
        p.where = Paper::Lost;
        ++tally.lost;
        tally.unproven += !c.proven();
      }
      if (p.where != Paper::Lost || !c.proven() || copying.count(c.id)) continue;
      const int i = agentIndex(sim, p.keeper);  // they go for a new one when they can pay for it
      if (i < 0 || sim.agents[(size_t)i].settlement != c.town || sim.agents[(size_t)i].coin < rules.kinds[c.kind].fee * rules.copyFee + kKeeps) continue;
      Visit v;
      v.kind = c.kind, v.copy = true, v.about = c.id, v.town = c.town, v.guild = c.guild, v.a = c.a, v.b = c.b, v.sum = c.sum;
      v.asked = v.notBefore = m, v.coming = {p.keeper}, v.needed = 1;
      visits.push_back(v);
    }
  }
  // ---- last night's births and deaths
  for (const FamilyNews& n : f.news())
    if (n.kind == FamilyNews::Birth || n.kind == FamilyNews::Death) register_(sim, n.kind == FamilyNews::Birth ? Birth : Death, n.who, n.day - 1);
  // ---- weddings, also those the noble houses and the player have made, and new members of a guild
  for (const Settlement& s : sim.world.settlements)
    for (PersonId id : f.living(s.id)) {
      const PersonId with = f.spouseOf(id);
      if (!with) continue;
      const bool player = with == sim.player.person;
      if ((f.person(id).woman && !player) || of(Marriage, id) || asking[Marriage].count(id)) continue;
      Visit v;
      v.kind = Marriage, v.town = s.id, v.a = id, v.b = with;
      v.asked = v.notBefore = m, v.coming = {id, with}, v.needed = 2;
      if (!player) {
        visits.push_back(v);
        continue;
      }
      Contract c;  // the feast has paid for everything
      c.kind = Marriage, c.town = s.id, c.a = with, c.b = id;
      const int writer = anyWriter(sim, v);
      write(sim, c, writer, 0);
    }
  for (const Agent& a : sim.agents) {
    if (!a.alive || !a.person || !keepsBook(sim, a) || of(Membership, a.person)) continue;
    if (asking[Membership].count(a.person) && std::any_of(visits.begin(), visits.end(), [&](const Visit& v) { return v.kind == Membership && v.a == a.person && v.guild == a.job && v.town == a.settlement; })) continue;
    Visit v;
    v.kind = Membership, v.town = a.settlement, v.guild = a.job, v.a = a.person;
    v.asked = v.notBefore = m, v.coming = {a.person}, v.needed = 1;
    visits.push_back(v);
  }
  // ---- who has not come in time
  for (size_t n = 0; n < visits.size();) {
    Visit& v = visits[n];
    bool gone = pointless(sim, v);
    if (!gone && (m - v.asked) / Sim::kMinutesPerDay >= rules.wait) {
      gone = true;
      if (rules.kinds[v.kind].absent && !v.copy) {
        const int writer = anyWriter(sim, v);
        gone = write(sim, drawnUp(v), writer, 0) != 0;
        tally.absent[v.kind] += gone;
      } else if (!v.copy) {
        ++tally.dropped[v.kind];
      }
    }
    if (gone) visits.erase(visits.begin() + (std::ptrdiff_t)n);
    else ++n;
  }
}

float Contracts::waitDays(int town, uint8_t kind) const {
  const size_t i = (size_t)town * KIND_COUNT + kind;
  return i < wait_.size() ? wait_[i] : 0.f;
}

float Contracts::oldest(int town, uint8_t kind, int32_t minute) const {
  int32_t since = minute;
  for (const Visit& v : visits)
    if (v.town == town && v.kind == kind) since = std::min(since, v.asked);
  return (float)(minute - since) / (float)Sim::kMinutesPerDay;
}

// ============================================================ in words

const Contracts::Visit* Contracts::visitOf(PersonId who) const {
  if (who)
    for (const Visit& v : visits)
      if (v.stage != Visit::Agreed && (v.writerWas == who || std::find(v.coming.begin(), v.coming.end(), who) != v.coming.end())) return &v;
  return nullptr;
}

std::string Contracts::visitText(const Sim& sim, const Agent& a) const {
  const Visit* v = visitOf(a.person);
  if (!v) return {};
  const ContractKind& k = rules.kinds[v->kind];
  std::string what;
  if (v->seal) return v->writerWas == a.person ? "putting a seal on the " + util::lower(k.name) + " of " + sim.families.person(v->a).name() : (v->stage == Visit::Writing ? "having the " : a.moving ? "taking the " : "waiting with the ") + util::lower(k.name) + (v->stage == Visit::Writing ? " notarized" : a.moving ? " to the notary" : " for the notary");
  if (v->copy) what = "a copy of the " + util::lower(k.name);
  else if (v->kind == Loan) what = "a loan";
  else if (v->kind == Warrant) what = "a warrant against " + sim.families.person(v->a).name();
  else if (v->kind == Marriage) what = std::find(v->coming.begin(), v->coming.begin() + (std::ptrdiff_t)std::min(v->needed, v->coming.size()), a.person) != v->coming.begin() + (std::ptrdiff_t)std::min(v->needed, v->coming.size()) ? "their marriage" : "the marriage of " + sim.families.person(v->a).name();
  else if (record(v->kind)) {
    const std::string whose = sim.families.kinship(a.person, v->a), of = v->writerWas == a.person || whose.empty() ? sim.families.person(v->a).name() : "their " + whose;
    what = (v->kind == Birth ? "the birth of " : "the death of ") + of;
    if (v->writerWas == a.person) return "writing down " + what;
    return (v->stage == Visit::Writing ? "registering " : a.moving ? "going to the court to register " : "waiting to register ") + what;
  } else if (v->kind == Lease) what = v->writerWas == a.person ? "a lease for " + sim.families.person(v->a).name() : "the lease of their home";
  else if (v->kind == Title) what = v->writerWas == a.person ? "the title deed of " + sim.families.person(v->a).name() : "a title deed";
  else if (v->kind == Indenture) what = v->writerWas == a.person || v->coming.empty() || v->coming[0] != a.person ? "the apprenticeship of " + sim.families.person(v->a).name() : "an apprenticeship";
  else what = "a place in the guild";
  if (v->writerWas == a.person) return "writing out " + what;
  const std::string where = v->office >= 0 ? util::lower(sim.world.buildings[(size_t)v->office].name) : "office";
  if (v->stage == Visit::Writing) return "signing for " + what;
  return a.moving ? "going to the " + where + " to sign for " + what : "waiting to sign for " + what;
}

std::string Contracts::title(const Sim& sim, const Contract& c) const {
  std::string s = c.kind == Birth ? "Birth" : c.kind == Death ? "Death" : rules.kinds[c.kind].name;
  s += c.kind == Warrant ? " against " : " of ";
  s += sim.families.person(c.a).name();
  if (c.b) s += " and " + sim.families.person(c.b).first;
  return s;
}

std::string Contracts::text(const Sim& sim, const Contract& c) const {
  const Families& f = sim.families;
  const std::string who = f.person(c.a).name(), town = sim.world.settlements[(size_t)c.town].name;
  std::string s;
  switch (c.kind) {
    case Loan: {
      static const char* const kFor[] = {"for a tool", "for materials", "to come through a bad month"};
      const DebtRules& r = sim.debts.rules;
      s = "The bank of " + town + util::fmt(" lends %s %.0f coins %s, ", who.c_str(), c.sum, kFor[c.purpose % 3]) +
          util::fmt("%.0f of them for the writing of this note. They are to be paid back with %.0f coins in every hundred on top, in %d parts, one every %d days.", rules.kinds[Loan].fee, r.interest * 100.f, r.payments, r.payEvery);
      break;
    }
    case Warrant:
      s = "By this warrant whoever collects for the bank of " + town + " may enter the house of " + who + util::fmt(" and take belongings, until the debt of %.0f coins is paid.", std::ceil(c.sum)) +
          " The loan note has been seen and found good.";
      break;
    case Marriage: s = who + " and " + f.person(c.b).name() + (f.person(c.b).maiden.empty() || f.person(c.b).maiden == f.person(c.b).surname ? "" : ", born " + f.person(c.b).maiden + ",") + " are husband and wife."; break;
    case Birth: {
      const Person& p = f.person(c.a);
      const std::string mother = f.person(p.mother).name(), father = f.person(p.father).name();
      s = p.first + " " + (p.maiden.empty() ? p.surname : p.maiden) + ", " + (p.woman ? "a daughter" : "a son");
      if (p.mother && p.father) s += " of " + father + " and " + mother;
      else if (p.mother || p.father) s += " of " + (p.mother ? mother : father);
      else s = p.name() + ", of parents unknown";
      s += c.when < 0 ? util::fmt(", was born %d years before this story begins.", std::max(1, (int)std::lround((float)-c.when / f.rules.daysPerYear))) : ", was born " + dayText(c.when) + " in " + town + ".";
      break;
    }
    case Death: {
      const Person& p = f.person(c.a);
      s = who + (p.trade >= 0 ? ", " + util::lower(sim.jobs.occ(p.trade).name) : "") + ", of " + town + ", died " + deathCauseText(c.purpose) + util::fmt(" at the age of %d", (int)f.age(c.a));
      s += c.when < 0 ? util::fmt(", %d days before this story begins.", -c.when) : ", " + dayText(c.when) + ".";
      break;
    }
    case Lease: {
      const LeaseRules& r = sim.nobility.rules.leases;
      const int h = sim.nobility.seats[(size_t)c.town].house;
      s = (h >= 0 ? "House " + sim.nobility.houses[(size_t)h].name : "The town") + " lets " + who + " and their household a home in " + town + util::fmt(" for %.2g coins a day, to be paid every %d days, until day %d.", c.sum, r.every, c.when + 1) +
          util::fmt(" Who then owes no more than %.0f days of rent may stay on.", r.behind);
      break;
    }
    case Title: {
      const Building& b = sim.world.buildings[(size_t)c.about];
      const std::string house = b.kind == BK_home ? "house" : util::lower(b.name), where = sim.world.place(b.settlement, b.village).name;
      s = c.purpose ? "The " + house + " that was built in " + where + " belongs to " + who + " and their heirs, with the land it stands on. They owe nobody rent or tithe for it."
                    : "The " + house + " that was built in " + where + " is held by " + who + " and their heirs for good, to live in, to let or to sell. The land stays with the house that rules there, for a tithe of " +
                          util::fmt("%.2g coins a day.", b.kind == BK_home ? sim.nobility.rules.leases.tithe : sim.nobility.rules.leases.titheShop);
      break;
    }
    case Indenture:
      s = who + " is bound to " + f.person(c.b).name() + ", " + util::lower(sim.jobs.occ((int)c.about).name) + util::fmt(", for %d days, to live in the house of the master and to learn the trade.", c.when) +
          " The master gives bed and food, and hides nothing of the craft. " + town + util::fmt(" pays %.0f coins, half when they set off and half at the end. Back home, %s owes the town %d days of work.", c.sum, f.person(c.a).first.c_str(), sim.apprentices.rules.bound);
      break;
    default: s = who + " is a member of the " + sim.jobs.at(c.guild).guildName + " of " + town + "."; break;
  }
  if (c.told) {
    const std::string kin = f.kinship(c.a, c.told);
    s += "\n\nTold to the court by " + f.person(c.told).name() + (kin.empty() ? "" : ", the " + kin) + ".";
  }
  s += "\n\nWritten " + dayText(c.made);
  if (c.writer) {
    const Person& w = f.person(c.writer);
    s += " by " + w.name();
    if (w.trade >= 0) s += ", " + util::lower(sim.jobs.occ(w.trade).name);
  }
  if (c.second) s += ", and signed by " + f.person(c.second).name();
  s += ".";
  if (!c.guests.empty()) {
    s += " Witnesses: ";
    for (size_t i = 0; i < c.guests.size(); ++i) s += (i ? ", " : "") + f.person(c.guests[i]).name();
    s += ".";
  }
  if (c.notary) s += "\n\nNotarized " + dayText(c.sealed) + " by " + f.person(c.notary).name() + ", notary.";
  if (c.over()) s += "\n\nCrossed out " + dayText(c.ended) + ".";
  return s;
}

std::string Contracts::whereText(const Sim& sim, const Contract& c) const {
  std::string s;
  for (const Paper& p : c.papers) {
    const std::string whose = p.keeper ? sim.families.person(p.keeper).name() : "";
    const std::string house = p.building >= 0 ? util::lower(sim.world.buildings[(size_t)p.building].name) : "";
    std::string at;
    if (p.where == Paper::Lost) at = "One copy, that of " + whose + ", is lost";
    else if (p.where == Paper::Carried) at = "One copy is in the pocket of " + whose;
    else if (p.line) at = c.notary && &p == &c.papers.back() ? "The notary has it in the book" : "It is in the book of the " + house;
    else at = p.keeper ? "One copy is in the chest at the home of " + whose : "One copy is on the shelves of the " + house;
    s += (s.empty() ? "" : ". ") + at;
  }
  return s.empty() ? s : s + ".";
}

std::string Contracts::papersText(PersonId who) const {
  std::string s;
  for (uint8_t k : {(uint8_t)Loan, (uint8_t)Lease, (uint8_t)Title, (uint8_t)Indenture, (uint8_t)Marriage, (uint8_t)Birth}) {
    const Contract* c = of(k, who);
    if (!c) continue;
    for (const Paper& p : c->papers)
      if (p.keeper && !p.line) s += (s.empty() ? "Papers: " : ", ") + util::lower(rules.kinds[k].name) + (p.where == Paper::Lost ? " (lost)" : p.where == Paper::Carried ? " (in the pocket)" : c->notary ? " (notarized)" : "");
  }
  return s;
}
