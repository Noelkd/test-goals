#include "sim/planning.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"
#include "world/town.h"

namespace {
const char* kHouse = "house_large";
constexpr int kPerSite = 4;          // builders sent to a lot before the next gets any
constexpr int kStages = 4;           // steps in which a house is seen to grow
constexpr int kWaits = 20;           // days before a request nobody could grant is dropped
constexpr float kHouseHigh = 8.2f;
constexpr float kGardenTree = 8.f;             // timber in a tree that had to make way; one in the forest gives 20 (fells="...")
constexpr float kAhead = 0.2f, kOrdered = 0.5f;  // of the work: how early materials are bought, and what is only needed later on, as it may have to be made first
constexpr double kDayMinutes = 480;  // of work

int stageOf(const Planning::Works& k) { return k.refit ? kStages - 1 : std::min(kStages - 1, (int)(k.progress() * kStages)); }
}  // namespace

// ============================================================ what is asked for

bool Planning::describe(const Sim& sim, Works& k) const {
  k.materials.clear();
  auto add = [&](const char* id, float qty) {
    if (const int r = sim.econ.index(id); r >= 0) k.materials.push_back({r, qty});
  };
  // Walls, roof and windows, by its size. What the structure's own list names already stays as it is there.
  auto fabric = [&](const std::string& sprite, float high) {
    const float wall = 2.f * (k.w + k.d) * high, under = k.w * k.d;
    auto part = [&](const char* id, float qty, float from, float to) {
      const int r = sim.econ.index(id);
      if (r >= 0 && std::none_of(k.materials.begin(), k.materials.end(), [&](const Works::Item& m) { return m.res == r; })) k.materials.push_back({r, std::max(0.1f, std::round(qty * 10.f) / 10.f), 0.f, from, to});
    };
    part("stone", wall * (town::isMasonry(sprite) ? rules.stoneWall : rules.footing), 0.f, 0.5f);
    part("lime", wall * rules.lime, 0.f, 0.8f);
    part("hardware", under * rules.nails, 0.f, 1.f);
    if (sprite == "cistern") return;  // open to the sky
    part("tiles", under * rules.tiles, 0.5f, 0.85f);
    part("glass", wall * rules.glass, 0.8f, 1.f);
    part("lead", wall * rules.glass * rules.cames, 0.8f, 1.f);
  };
  if (k.structure.empty() || k.structure == kHouse) {
    k.structure = kHouse, k.name = "House", k.guild = -1;
    k.w = 8.f, k.d = 11.f, k.ground = GR_street;
    k.need = k.w * k.d * rules.workPerArea;
    add("wood", 12), add("planks", 3), fabric(kHouse, kHouseHigh);
    return true;
  }
  if (k.guild < 0 || k.guild >= sim.jobs.count()) return false;
  const StructureDef* sd = sim.jobs.at(k.guild).structure(k.structure);
  // farmsteads need land of their own, and the lots themselves are nobody's to order
  if (!sd || sd->publicBuilding || sd->id == "building_site" || sd->id == "farmhouse") return false;
  k.name = sd->guildHall ? sim.jobs.at(k.guild).guildName + " Hall" : sd->name;
  k.w = sd->width, k.d = sd->depth, k.ground = sd->ground;
  const bool yard = town::isYard(sd->sprite);
  k.need = std::max(4.f, k.w * k.d * (yard ? rules.yardWork : rules.workPerArea));
  for (auto& c : sd->cost) k.materials.push_back({c.res, c.qty});
  if (k.materials.empty()) {
    add("wood", yard ? 6.f : 12.f);
    if (yard) add("stone", 3);
  }
  if (!yard) fabric(sd->guildHall ? sim.jobs.at(k.guild).guildHallSprite : sd->sprite, sd->height);
  return true;
}

double Planning::goods(const Sim& sim, const Works& k) const {
  double sum = 0;
  for (auto& m : k.materials) sum += (double)m.qty * sim.priceOf(k.town, m.res);
  return sum * (1.0 + rules.spare);
}

double Planning::priceOf(const Sim& sim, int town, int guild, const std::string& structure) const {
  Works k;
  k.town = town, k.guild = guild, k.structure = structure;
  if (!describe(sim, k)) return 0;
  double sum = labour(k) + goods(sim, k);
  if (guild >= 0)
    if (const StructureDef* sd = sim.jobs.at(guild).structure(structure)) sum += sd->costCoin;  // furniture and tools
  float fee = rules.lotFee;
  if (sim.nobility.governs(town)) fee *= 0.5f + 1.5f * sim.nobility.character(sim, (uint32_t)sim.nobility.rulerOf(town)).greed;
  return std::ceil(sum * (1.0 + fee));
}

bool Planning::wanted(int town, int guild, const std::string& structure) const {
  return std::any_of(works.begin(), works.end(), [&](const Works& k) { return k.town == town && k.stage != Standing && !k.family && k.guild == guild && k.structure == structure; });
}

Planning::Works& Planning::ask(Sim& sim, int town, uint8_t client, int guild, const std::string& structure, PersonId person) {
  Works k;
  k.id = next_++, k.town = town, k.client = client, k.guild = guild, k.structure = structure, k.person = person;
  k.asked = sim.day();
  describe(sim, k);
  works.push_back(std::move(k));
  return works.back();
}

double Planning::priceAmongNeighbours(const Sim& sim, int town) const {
  Works k;
  k.town = town;
  describe(sim, k);
  return std::ceil(goods(sim, k) * (1.0 + sim.apprentices.rules.plot));
}

const Planning::Works* Planning::raising(int village) const {
  for (auto& k : works)
    if (k.family && k.village == village && k.stage == Building_) return &k;
  return nullptr;
}

Planning::Reply Planning::eldersAsk(Sim& sim, int town, int village, PersonId who) {
  if (raising(village)) return Reply::Waiting;
  Works& k = ask(sim, town, Villager, -1, kHouse, who);
  k.village = village, k.family = true;
  const Reply r = grant(sim, k, true);
  if (r != Reply::Yes) works.pop_back();
  else sim.buildingsChanged();
  return r;
}

float Planning::lendAHand(int building, float days) {
  for (Works& k : works) {
    if (k.building != building || k.stage != Building_) continue;
    const float did = std::clamp(k.need * k.stocked() - k.done, 0.f, days);
    k.done += did;
    return did;
  }
  return 0;
}

void Planning::townAsks(Sim& sim, int town, int guild, const std::string& structure) {
  if (!wanted(town, guild, structure)) ask(sim, town, Town, guild, structure, kNoPerson);
}

int Planning::remedyAsks(Sim& sim, int town, int guild, const std::string& structure) {
  if (wanted(town, guild, structure)) return 0;
  Works& k = ask(sim, town, Town, guild, structure, kNoPerson);
  k.remedy = true;
  return k.id;
}

// Builders on a lot use what the site has bought, and the client pays them. When it has run out they do small jobs for others.
bool Planning::busyAt(int building) const {
  const Works* k = siteAt(building);
  return k && k->stage == Building_ && k->purse > 0 && k->done < k->need * k->stocked() - 1e-3f;
}

bool Planning::mayTurnOver(int building) const {
  for (const Works& k : works) {
    if (k.building != building) continue;
    if (k.stage != Standing || (k.client != Town && k.client != Bank && k.client != Guild)) return false;
    for (const Vault& v : banks)
      for (const Loan& l : v.loans)
        if (l.works == k.id) return false;
  }
  return true;
}

// The walls and the roof stay. New benches, hearths and shelves take some wood and ironware, and the builders a few days.
int Planning::turnOver(Sim& sim, int building, int guild, const std::string& structure) {
  World& w = sim.world;
  const int town = w.buildings[(size_t)building].settlement;
  if (wanted(town, guild, structure) || !mayTurnOver(building)) return 0;
  const float part = sim.remedies.rules.refit;
  Works k;
  k.town = town, k.client = Town, k.guild = guild, k.structure = structure, k.refit = k.remedy = true;
  if (!describe(sim, k)) return 0;
  const int wood = sim.econ.index("wood"), planks = sim.econ.index("planks"), iron = sim.econ.index("hardware");
  k.materials.erase(std::remove_if(k.materials.begin(), k.materials.end(), [&](const Works::Item& m) { return m.res != wood && m.res != planks && m.res != iron; }), k.materials.end());
  for (auto& m : k.materials) m.qty = std::max(0.1f, m.qty * part);
  k.need = std::max(2.f, k.need * part);
  k.price = std::ceil(labour(k) + goods(sim, k));
  if (available(sim, k) < k.price) return 0;
  charge(sim, k, k.price);
  works.erase(std::remove_if(works.begin(), works.end(), [&](const Works& o) { return o.building == building; }), works.end());
  Building& b = w.buildings[(size_t)building];
  const std::string was = b.name;
  clearOut(sim, building);
  --w.settlements[(size_t)town].structureCount[(size_t)b.job];
  b.structureId = b.spriteName = "building_site";
  b.name = k.name + " being fitted out";
  b.job = sim.jobs.index("masons");
  b.capacity = 10;
  k.id = next_++, k.building = building, k.purse = k.price, k.stage = Building_;
  k.asked = k.started = sim.day();
  k.w = b.w, k.d = b.d;
  b.progress = (float)stageOf(k) / kStages;
  town::finishBuilding(w, b);
  buy(sim, k);
  works.push_back(std::move(k));
  ++revision;
  sim.buildingsChanged();
  sim.logEvent(0, util::fmt("%s has its builders turn a %s into a %s", w.settlements[(size_t)town].name.c_str(), util::lower(was).c_str(), util::lower(works.back().name).c_str()));
  return works.back().id;
}

const Planning::Works* Planning::siteAt(int building) const {
  for (auto& k : works)
    if (k.building == building && k.stage == Building_) return &k;
  return nullptr;
}

const Planning::Works* Planning::ownerOf(int building) const {
  for (auto& k : works)
    if (k.building == building && k.stage == Standing) return &k;
  return nullptr;
}

int Planning::sitesIn(int town) const {
  return (int)std::count_if(works.begin(), works.end(), [&](const Works& k) { return k.town == town && k.stage == Building_ && !k.family; });
}

int Planning::mostSites(const Sim& sim, int town) { return 2 + sim.world.settlements[(size_t)town].population / 1500; }

std::string Planning::clientName(const Sim& sim, const Works& k) const {
  switch (k.client) {
    case Guild: return "the " + sim.jobs.at(k.guild).guildName;
    case Town: return "the town";
    case Player: return "you";
    case Bank: return "the bank";
    default: break;
  }
  const Person& p = sim.families.person(k.person);
  return p.agent >= 0 ? sim.nobility.styled(sim, sim.agents[(size_t)p.agent]) : p.name();
}

Planning::Board Planning::board(const Sim& sim, const Works& k) const {
  Board b;
  const StructureDef* sd = k.guild >= 0 ? sim.jobs.at(k.guild).structure(k.structure) : nullptr;
  const size_t n = k.name.size();
  const bool many = n > 1 && k.name[n - 1] == 's' && k.name[n - 2] != 's';  // "Stables"
  const bool vowel = n && std::string("AEIOU").find(k.name[0]) != std::string::npos;
  b.what = (sd && sd->guildHall ? "the " : (many ? "" : (vowel ? "an " : "a "))) + k.name;
  b.client = clientName(sim, k);
  if (k.client == Town) b.client = "the town of " + sim.world.settlements[(size_t)k.town].name;
  if (k.client == Player)  // others read it too
    if (const std::string me = sim.families.person(sim.player.person).name(); me.size() > 1) b.client = me;
  b.guild = k.guild;
  // the most skilled of them is the master
  const Agent* master = nullptr;
  int hands = 0;
  for (const Agent& a : sim.agents)
    if (a.alive && a.workB == k.building && sim.isBuilder(a)) {
      ++hands;
      if (!master || a.skill > master->skill) master = &a;
    }
  if (k.family) b.builders = "the neighbours";
  if (master) b.builders = master->name + (hands > 2 ? util::fmt(" and %d others", hands - 1) : (hands == 2 ? " and another" : ""));
  return b;
}

// ============================================================ money

double Planning::available(const Sim& sim, const Works& k) const {
  switch (k.client) {
    case Guild: return purses[(size_t)k.town * (size_t)sim.jobs.count() + (size_t)k.guild];
    case Town: {
      const Settlement& s = sim.world.settlements[(size_t)k.town];
      if (k.remedy) return std::max(0.0, sim.remedies.rules.spend * s.treasury);
      if (k.structure == "mint") return std::max(0.0, 0.6 * s.treasury);  // which makes more coin than it costs
      if (const StructureDef* d = k.guild >= 0 ? sim.jobs.at(k.guild).structure(k.structure) : nullptr; d && d->lasts > 0) return std::max(0.0, 0.6 * s.treasury);  // or nobody has iron, or stone
      return std::max(0.0, s.treasury - 2.0 * s.population);
    }
    case Noble: return std::max(0.0, sim.nobility.seats[(size_t)k.town].coffer);
    case Player: return sim.player.coin;
    case Villager:
      if (const int a = sim.families.person(k.person).agent; a >= 0) return std::max(0.f, sim.agents[(size_t)a].coin - 15.f);
      return 0;
    default: return 0;
  }
}

void Planning::charge(Sim& sim, const Works& k, double coin) {
  Settlement& s = sim.world.settlements[(size_t)k.town];
  switch (k.client) {
    case Guild: purses[(size_t)k.town * (size_t)sim.jobs.count() + (size_t)k.guild] -= coin; return;
    case Noble: sim.nobility.seats[(size_t)k.town].coffer -= coin; return;
    case Player: sim.player.coin -= coin; return;
    case Bank: banks[(size_t)k.town].coin -= coin; return;
    case Villager:
      if (Person& p = sim.families.person(k.person); p.alive()) {
        if (p.agent >= 0) sim.agents[(size_t)p.agent].coin -= (float)coin;
        else p.purse -= (float)coin;
        return;
      }
      [[fallthrough]];
    default: s.treasury -= coin; return;
  }
}

double Planning::closeSavings(PersonId id) {
  double sum = 0;
  for (Vault& v : banks)
    if (const auto it = v.savings.find(id); it != v.savings.end()) {
      const double out = std::min(it->second, std::max(0.0, v.coin));
      v.saved -= it->second, v.coin -= out, sum += out;
      v.savings.erase(it);
    }
  return sum;
}

double Planning::playerSavings(const Sim& sim, int town) const {
  const auto it = banks[(size_t)town].savings.find(sim.player.person);
  return it == banks[(size_t)town].savings.end() ? 0.0 : it->second;
}

bool Planning::playerSaves(Sim& sim, int town, double coin) {
  if (town < 0 || town >= (int)banks.size()) return false;
  Vault& v = banks[(size_t)town];
  const double has = playerSavings(sim, town);
  if (coin > 0 ? sim.player.coin < coin : (has < -coin || v.coin < -coin)) return false;
  sim.player.coin -= coin;
  v.coin += coin, v.saved += coin;
  if ((v.savings[sim.player.person] += coin) < 1e-6) v.savings.erase(sim.player.person);
  return true;
}

const Planning::Loan* Planning::playerLoan(int town) const {
  if (town < 0 || town >= (int)banks.size()) return nullptr;
  for (const Loan& l : banks[(size_t)town].loans)
    for (const Works& k : works)
      if (k.id == l.works && k.client == Player) return &l;
  return nullptr;
}

bool Planning::playerRepays(Sim& sim, int town) {
  const Loan* l = playerLoan(town);
  if (!l || sim.player.coin < l->left) return false;
  Vault& v = banks[(size_t)town];
  sim.player.coin -= l->left;
  v.coin += l->left;
  v.lent -= l->left * (1.0 - l->interestShare);
  v.loans.erase(v.loans.begin() + (l - v.loans.data()));
  return true;
}

// Dues, rent, savings, and what is owed to the bank.
void Planning::collect(Sim& sim) {
  const size_t J = (size_t)sim.jobs.count(), S = banks.size();
  std::vector<double> goal(S * J, rules.purseKept);  // a guild takes dues until its purse holds this much
  std::vector<float> part(S * J, rules.dues);
  auto standing = [&](int id) -> Works* {
    for (Works& k : works)
      if (k.id == id) return &k;
    return nullptr;
  };
  for (const Works& k : works)  // enough to go to the bank with, not the whole price
    if (k.client == Guild && k.stage == Asked) {
      const size_t g = (size_t)k.town * J + (size_t)k.guild;
      goal[g] += 1.5 * rules.ownPart * priceOf(sim, k.town, k.guild, k.structure);
      if (!sim.structuresIn(k.town, k.structure)) part[g] = rules.dues * rules.firstDues;  // the first of its kind there: they all chip in
    }
  for (Vault& v : banks)
    for (const Loan& l : v.loans)
      if (const Works* k = standing(l.works); k && k->client == Guild) {
        const size_t g = (size_t)k->town * J + (size_t)k->guild;
        goal[g] += 4.0 * l.daily, part[g] = std::max(part[g], rules.dues * rules.loanDues);
      }
  std::unordered_map<int, size_t> owned;
  for (size_t i = 0; i < works.size(); ++i)
    if (works[i].stage == Standing) owned[works[i].building] = i;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.settlement >= S) continue;
    const size_t g = (size_t)a.settlement * J + a.job;
    if (purses[g] < goal[g]) {
      const float due = std::max(0.f, a.coin - rules.duesFree) * part[g];
      a.coin -= due, purses[g] += due;
    }
    for (int b : {a.homeB, a.workB}) {
      if (b < 0 || owned.empty()) continue;
      const auto it = owned.find(b);
      if (it == owned.end() || (works[it->second].family && works[it->second].client == Villager) || a.person == works[it->second].person || a.coin < 10.f + rules.rent) continue;
      a.coin -= rules.rent;
      charge(sim, works[it->second], -(double)rules.rent);
      if (a.homeB == a.workB) break;  // they live there and work there: one rent
    }
    Vault& v = banks[a.settlement];
    if (a.coin > rules.saveAbove && v.saved < 500.0 + 2.0 * v.lent) {  // more than it can lend it does not take
      const double put = std::floor((a.coin - rules.saveAbove) * rules.savePart);
      if (put >= 1.0) a.coin -= (float)put, v.coin += put, v.saved += put, v.savings[a.person] += put;
    } else if (a.coin < rules.saveFloor && !v.savings.empty()) {
      if (const auto it = v.savings.find(a.person); it != v.savings.end()) {
        const double out = std::min({it->second, std::max(0.0, v.coin), 2.0 * rules.saveFloor});
        a.coin += (float)out, v.coin -= out, v.saved -= out;
        if ((it->second -= out) < 0.01) v.saved -= it->second, v.savings.erase(it);
      }
    }
  }
  for (size_t t = 0; t < S; ++t) {
    Vault& v = banks[t];
    double earned = 0;
    for (size_t i = 0; i < v.loans.size();) {
      Loan& l = v.loans[i];
      Works* k = standing(l.works);
      const double due = std::min(l.daily, l.left);
      if (k && available(sim, *k) + 1e-6 >= due) {
        charge(sim, *k, due);
        v.coin += due, l.left -= due;
        v.lent -= due * (1.0 - l.interestShare);
        earned += due * l.interestShare;
        l.missed = 0;
      } else {
        ++l.missed;
        if (k && k->client == Player && l.missed <= rules.patience)
          notes.push_back({util::fmt("You could not pay the bank %.0f coins. After %d more days it takes the %s.", due, rules.patience + 1 - l.missed, util::lower(k->name).c_str()), 1});
      }
      if (l.left > 0.01 && l.missed <= rules.patience) {
        ++i;
        continue;
      }
      if (l.left > 0.01) {  // the bank takes what it lent the money for
        v.lent -= l.left * (1.0 - l.interestShare);
        if (k) {
          ++seized;
          if (k->client == Player) v.bannedUntil = sim.day() + 60, notes.push_back({"The bank has taken your " + util::lower(k->name) + " for what you owed.", 2});
          sim.logEvent(1, util::fmt("The bank of %s took over the %s: %s could not pay", sim.world.settlements[t].name.c_str(), util::lower(k->name).c_str(), clientName(sim, *k).c_str()));
          if (const Contracts::Contract* c = sim.contracts.of(Contracts::Title, k->person); c && (int)c->about == k->building) sim.contracts.end(c->id, sim.day());
          k->client = Bank, k->person = kNoPerson;
        }
      }
      v.loans.erase(v.loans.begin() + (std::ptrdiff_t)i);
    }
    if (v.loans.empty()) v.lent = 0;
    shareInterest((int)t, earned);
  }
}

// It stays in the chest, but is theirs.
void Planning::shareInterest(int town, double earned) {
  Vault& v = banks[(size_t)town];
  if (earned <= 0 || v.saved <= 0) return;
  const double part = earned * rules.saversShare / v.saved;
  double sum = 0;
  for (auto& [id, coin] : v.savings) coin += coin * part, sum += coin;
  v.saved = sum;
}

// ============================================================ the council

Planning::Reply Planning::grant(Sim& sim, Works& k, bool wantsLoan) {
  const Settlement& s = sim.world.place(k.town, k.village);
  Vault& v = banks[(size_t)k.town];
  k.price = k.family ? priceAmongNeighbours(sim, k.town) : priceOf(sim, k.town, k.guild, k.structure);
  const double own = available(sim, k);
  double loan = 0;
  // villagers keep half their money in hand and guilds a quarter, for the first payments; the player asks for the most the bank gives
  const double pays = k.client == Player ? std::ceil(k.price * rules.ownPart) : (k.client == Villager ? std::min(own, std::max(own * 0.5, k.price * rules.ownPart)) : (k.client == Guild && own < k.price ? std::min(own, std::max(own * 0.75, k.price * rules.ownPart)) : own));
  if (wantsLoan && pays < k.price) {
    loan = std::ceil(k.price - pays);
    if (own + 1e-6 < k.price - loan || k.price - loan < k.price * rules.ownPart - 1.0) return Reply::NoMoney;
    if (v.coin - loan < rules.reserve * v.saved || (k.client == Player && (playerLoan(k.town) || sim.day() < v.bannedUntil))) return Reply::NoLoan;
  } else if (own + 1e-6 < k.price) {
    return Reply::NoMoney;
  }
  town::Plot lot;
  const auto taken = [&](Vec2 p) {
    for (auto& b : sim.fishery.boats)
      if (dist2(b.beach, p) < 20.f * 20.f) return true;
    for (auto& w : sim.fishery.weirs)
      if (dist2(w.bank, p) < 25.f * 25.f) return true;
    return dist2(sim.player.pos, p) < 12.f * 12.f;  // nobody builds on top of the player
  };
  const bool thirsty = k.ground == GR_water && (k.structure == "tanners_workshop" || k.structure == "tanners_workshop_great");  // with no bank to stand on, a tannery fetches its water
  if (!town::findLot(sim.world, s, k.w, k.d, k.ground, lot, taken) && !(thirsty && town::findLot(sim.world, s, k.w, k.d, GR_edge, lot, taken))) return Reply::NoLot;
  charge(sim, k, k.price - loan);
  if (loan > 0) {
    Loan l;
    l.works = k.id;
    l.left = loan * (1.0 + rules.interest);
    l.daily = l.left / rules.loanDays;
    l.interestShare = rules.interest / (1.0 + rules.interest);
    v.coin -= loan, v.lent += loan;
    v.loans.push_back(l);
    ++loansMade, lentInAll += loan;
  }
  k.purse = k.price;
  const float plot = sim.apprentices.rules.plot;
  const double fee = std::min(k.purse, k.price * (k.family ? plot / (1.f + plot) : rules.lotFee));
  k.purse -= fee;
  (k.family ? sim.elders.councils[(size_t)k.village].chest : sim.world.settlements[(size_t)k.town].treasury) += fee;
  open(sim, k, lot.pos, lot.rot);
  sim.logEvent(0, util::fmt("%s gave %s a lot for a new %s%s", s.name.c_str(), clientName(sim, k).c_str(), util::lower(k.name).c_str(), loan > 0 ? util::fmt(", and the bank lent %.0f coins", loan).c_str() : ""));
  return Reply::Yes;
}

// What the building has no use for is sold on the market, and the coin is the client's.
void Planning::useTimber(Sim& sim, Works& k, float wood) {
  const int res = sim.econ.index("wood");
  if (res < 0 || wood <= 0) return;
  tally.timber += wood;
  for (auto& m : k.materials)
    if (m.res == res) {
      const float q = std::min(wood, std::max(0.f, m.qty - m.bought));
      m.bought += q, wood -= q;
    }
  Settlement& town = sim.world.settlements[(size_t)k.town];
  const double coin = std::min((double)wood * sim.priceOf(k.town, res) * 0.88, std::max(0.0, town.marketCoin));
  town.marketStock[(size_t)res] += wood, town.supplyToday[(size_t)res] += wood;
  town.marketCoin -= coin, k.purse += coin;
}

void Planning::open(Sim& sim, Works& k, const Vec2& at, float rot) {
  World& w = sim.world;
  Settlement& s = k.village >= 0 ? w.villages[(size_t)k.village] : w.settlements[(size_t)k.town];
  Building b;
  b.id = (int)w.buildings.size();
  b.structureId = b.spriteName = "building_site";
  b.name = k.name + " being built";
  b.x = at.x, b.y = at.y, b.rot = rot, b.w = k.w, b.d = k.d, b.h = 5;
  b.settlement = k.town, b.village = k.village;
  b.job = sim.jobs.index("masons");
  b.capacity = 10;
  b.kind = BK_workplace;
  b.progress = 0;
  b.playerBuilt = k.client == Player;
  b.doorX = b.x + std::cos(b.rot) * (b.d * 0.5f + 1.f), b.doorY = b.y + std::sin(b.rot) * (b.d * 0.5f + 1.f);
  b.doorNode = sim.nearestStreetNode(s, b.doorX, b.doorY);
  town::finishBuilding(w, b);
  // the garden trees that stood there, or before the door, are felled, and the timber lies ready for the builders
  const size_t stood = s.trees.size();
  s.trees.erase(std::remove_if(s.trees.begin(), s.trees.end(), [&](const Vec2& t) {
    const Vec2 l = b.toLocal(t.x, t.y);
    if (std::fabs(l.x) < 2.5f && l.y > 0.f && l.y < b.d * 0.5f + 6.f) return true;
    return std::fabs(l.x) < b.w * 0.5f + 1.2f && std::fabs(l.y) < b.d * 0.5f + 1.2f;
  }), s.trees.end());
  useTimber(sim, k, kGardenTree * (float)(stood - s.trees.size()));
  s.plots.erase(std::remove_if(s.plots.begin(), s.plots.end(), [&](const EmptyPlot& e) {
    Building lot;
    lot.x = e.pos.x, lot.y = e.pos.y, lot.rot = e.rot, lot.w = e.w, lot.d = e.d;
    return town::rectsOverlap(lot, b, 0.f);
  }), s.plots.end());
  w.buildings.push_back(b);
  w.spatialAdd(b.id);
  k.building = b.id;
  k.stage = Building_;
  k.started = sim.day();
  buy(sim, k);
}

// Stone or tiles have become dearer than was agreed, and the purse cannot pay for them. Whoever asked for the building puts in
// what is missing, as far as they can. When nothing has come for a while the town does, so that no lot stands half built for good.
void Planning::topUp(Sim& sim, Works& k, double need) {
  constexpr int kPatience = 6;  // days
  const double lack = need - k.purse, own = std::min(lack, std::max(0.0, available(sim, k)));
  if (own > 0) charge(sim, k, own), k.purse += own, tally.toppedUp += own;
  double& chest = sim.world.settlements[(size_t)k.town].treasury;
  if (const double rest = std::min(need - k.purse, std::max(0.0, chest) * 0.1); k.idle > kPatience && rest > 0) chest -= rest, k.purse += rest, tally.toppedUp += rest;
}

// Materials are bought at the market as the work goes on, always a fifth ahead of it, and tiles and glass earlier.
void Planning::buy(Sim& sim, Works& k) {
  for (auto& m : k.materials) {
    const float ahead = k.progress() + (m.from > 0 ? kOrdered : kAhead);
    const float want = m.qty * std::clamp((ahead - m.from) / (m.to - m.from), 0.f, 1.f) - m.bought;
    if (want <= 1e-3f) continue;
    Settlement* from = &sim.world.settlements[(size_t)k.town];
    if (from->marketStock[(size_t)m.res] < want) {
      from->demandToday[(size_t)m.res] += want;
      if (k.idle > 4)  // it is fetched from the town that has the most
        for (auto& o : sim.world.settlements)
          if (o.marketStock[(size_t)m.res] > from->marketStock[(size_t)m.res]) from = &o;
    } else {
      from->demandToday[(size_t)m.res] += want;
    }
    float got = std::min(want, std::max(0.f, from->marketStock[(size_t)m.res]));
    const double each = sim.priceOf(from->id, m.res);
    if (got * each > k.purse) topUp(sim, k, got * each);
    got = (float)std::min((double)got, k.purse / std::max(1e-6, each));  // nothing leaves the stall unpaid
    const double cost = std::min(k.purse, (double)got * each);
    from->marketStock[(size_t)m.res] -= got;
    from->marketCoin += cost, k.purse -= cost;
    m.bought += got;
    tally.bought[(size_t)m.res] += got, tally.lacking[(size_t)m.res] += got < want * 0.999f;
  }
}

void Planning::clearOut(Sim& sim, int building) {
  for (Agent& a : sim.agents) {
    if (a.locBuilding == building) a.loc = LOC_none, a.locBuilding = -1, a.room = -1, a.lying = false;
    if (a.moving && a.moveBuilding == building) a.moving = false, a.path.clear();
  }
}

void Planning::finish(Sim& sim, Works& k) {
  World& w = sim.world;
  Building& b = w.buildings[(size_t)k.building];
  Settlement& s = w.settlements[(size_t)k.town];
  clearOut(sim, b.id);
  b.progress = 1;
  b.name = k.name;
  if (k.guild < 0) {
    b.structureId = b.spriteName = kHouse;
    b.name = "Home";
    b.kind = BK_home, b.job = -1, b.capacity = 6, b.h = kHouseHigh;
  } else {
    const StructureDef* sd = sim.jobs.at(k.guild).structure(k.structure);
    b.structureId = k.structure;
    b.spriteName = sd->guildHall ? sim.jobs.at(k.guild).guildHallSprite : sd->sprite;
    b.kind = sd->guildHall ? BK_guildhall : BK_workplace;
    b.job = k.guild, b.capacity = std::max(1, sd->capacity), b.h = sd->height;
    if (sd->guildHall && s.guildHall[(size_t)k.guild] < 0) s.guildHall[(size_t)k.guild] = b.id;
    s.structureCount[(size_t)k.guild]++;
  }
  town::finishBuilding(w, b);
  k.stage = Standing;
  k.finished = sim.day();
  k.hands = 0;
  charge(sim, k, -k.purse);  // what is over
  k.purse = 0;
  ++raised, ++revision;
  ++tally.done, tally.days += k.finished - k.started;
  sim.buildingsChanged();
  const Person& owner = sim.families.person(k.person);
  if (k.family && k.client == Villager && owner.alive() && owner.town == k.town) {
    const PersonId with = sim.families.spouseOf(k.person);
    sim.setHome(k.person, k.building);
    if (with && sim.families.person(with).town == k.town) sim.setHome(with, k.building);
    sim.contracts.askTitle(sim, k.person, k.town, k.building, true);
  } else if (k.guild < 0) {
    moveIn(sim, k.town, k.village, k.building);
  }
  if (k.client == Player) notes.push_back({"Your new " + util::lower(k.name) + " in " + s.name + " is finished.", 0});
  sim.logEvent(0, util::fmt("The %s finished a new %s in %s for %s", k.family ? "neighbours" : "builders", util::lower(k.name).c_str(), s.name.c_str(), clientName(sim, k).c_str()));
}

// The most crowded home of the town gives up a couple, with their children, to a new house.
void Planning::moveIn(Sim& sim, int town, int village, int home, const std::vector<PersonId>& notThese) {
  auto grown = [&](int at) {
    int n = 0;
    for (PersonId id : sim.families.atHome(at)) n += sim.families.grown(id);
    return n;
  };
  for (int turn = 0; turn < 2; ++turn) {
    PersonId goes = kNoPerson;
    int most = 3;  // a couple on their own have no reason to move
    for (const Building& b : sim.world.buildings) {
      if (b.kind != BK_home || b.settlement != town || b.village != village || b.id == home) continue;
      const int n = grown(b.id);
      if (n <= most) continue;
      for (PersonId id : sim.families.atHome(b.id)) {
        const Person& p = sim.families.person(id);
        const PersonId s = sim.families.spouseOf(id);
        if (p.house >= 0 || p.woman || !s || p.agent < 0 || sim.families.person(s).home != b.id || sim.families.person(s).agent < 0) continue;
        if (std::find(notThese.begin(), notThese.end(), id) != notThese.end()) continue;
        goes = id, most = n;
        break;
      }
    }
    if (!goes) return;
    const PersonId with = sim.families.spouseOf(goes);
    sim.setHome(goes, home);
    sim.setHome(with, home);
  }
}

// ============================================================ who wants what

void Planning::wishes(Sim& sim, int town) {
  const Settlement& s = sim.world.settlements[(size_t)town];
  const size_t J = (size_t)sim.jobs.count();
  const int day = sim.day();
  Rng rng = Rng::fromSeed(hash2(day, town, sim.world.params.seed), 7331);
  const int waiting = (int)std::count_if(works.begin(), works.end(), [&](const Works& k) { return k.town == town && k.stage == Asked; });
  if (waiting >= 6) return;
  // ---- the guilds: a hall, a place to work, or the building their next rank asks for
  std::vector<int> members(J, 0);
  std::unordered_map<std::string, int> stuck;               // by building: how many could rise if it stood
  std::vector<int> hands(sim.jobs.sites.size(), 0);         // whose trade wants such a place
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.settlement != town) continue;
    ++members[a.job];
    const Occupation& oc = sim.jobs.occ(a.occ);
    if (!oc.sites.empty()) ++hands[(size_t)oc.sites[0]];
    const auto& ranks = sim.jobs.at(a.job).guild.ranks;
    const size_t next = (size_t)a.rank + 1;
    if (next < ranks.size() && !ranks[next].requiresStructure.empty() && a.standing >= ranks[next].standing && a.skill >= ranks[next].skill && !sim.canAdvanceNPC(a))
      ++stuck[ranks[next].requiresStructure];
  }
  struct Wish { float weight; int guild; std::string what; };
  std::vector<Wish> wish;
  for (int j = 0; j < (int)J; ++j) {
    const JobDef& jd = sim.jobs.at(j);
    if (jd.closed || jd.underworld || members[(size_t)j] < 3) continue;  // the council has no lots for thieves
    for (size_t i = 0; i < jd.structures.size(); ++i) {
      const StructureDef& sd = jd.structures[i];
      Works probe;
      probe.guild = j, probe.structure = sd.id;
      if (!describe(sim, probe) || wanted(town, j, sd.id)) continue;
      if (sd.guildHall) {
        if (s.guildHall[(size_t)j] < 0 && members[(size_t)j] >= 4) wish.push_back({(float)members[(size_t)j] * 0.5f, j, sd.id});
        continue;
      }
      const int there = sim.structuresIn(town, sd.id);
      int workers = 0;
      for (size_t q = 0; q < hands.size(); ++q)
        if (sim.jobs.sites[q].guild == j && sim.jobs.sites[q].structure == (int)i) workers = hands[q];
      float weight = 0;
      if (workers >= std::max(2, sd.hands) && (float)workers > 1.6f * (float)(there * std::max(1, sd.capacity))) weight = (float)workers;
      if (const auto it = stuck.find(sd.id); it != stuck.end() && it->second >= 2) weight = std::max(weight, (float)it->second);
      if (weight > 0) wish.push_back({weight, j, sd.id});
    }
  }
  std::sort(wish.begin(), wish.end(), [](const Wish& a, const Wish& b) { return a.weight != b.weight ? a.weight > b.weight : a.what < b.what; });
  // one or two new requests a night. What serves the whole town, the town pays for
  Nobility::Seat& seat = sim.nobility.seats[(size_t)town];
  int asked = 0;
  for (const Wish& q : wish) {
    if (asked >= 2) break;
    if (!rng.chance(0.5f)) continue;
    const double price = priceOf(sim, town, q.guild, q.what);
    uint8_t client = Guild;
    PersonId who = kNoPerson;
    if (sim.jobs.at(q.guild).appointed && s.treasury > 2.0 * s.population + price) client = Town;
    else if (sim.nobility.governs(town) && seat.coffer > 2.5 * price && rng.chance(0.25f)) client = Noble, who = seat.person;  // a patron, for the rent
    ask(sim, town, client, q.guild, q.what, who);
    ++asked;
  }
  // ---- houses, where homes are crowded: the well-to-do build them to let, in the town or in the fullest of its villages
  std::vector<int> room(sim.world.villages.size() + 1, 0), living(room.size(), 0);  // the town last
  auto at = [&](int home) { return home >= 0 && sim.world.buildings[(size_t)home].village >= 0 ? (size_t)sim.world.buildings[(size_t)home].village : room.size() - 1; };
  for (const Building& b : sim.world.buildings)
    if (b.kind == BK_home && b.settlement == town) room[at(b.id)] += std::max(1, b.capacity);
  for (PersonId id : sim.families.living(town))
    if (sim.families.grown(id)) ++living[at(sim.families.person(id).home)];
  size_t full = room.size() - 1;
  for (size_t k = 0; k < room.size(); ++k)
    if (room[k] > 0 && (float)living[k] * (float)room[full] > (float)living[full] * (float)room[k]) full = k;
  const int places = room[full], people = living[full];
  if (wanted(town, -1, kHouse) || (float)people < rules.crowded * (float)places || !rng.chance(0.3f)) return;
  const double price = priceOf(sim, town, -1, "");
  std::vector<const Agent*> rich;
  for (const Agent& a : sim.agents)
    if (a.alive && a.settlement == town && a.person && !sim.jobs.at(a.job).underworld && sim.families.person(a.person).house < 0 && (double)a.coin > 15.0 + price * 0.35 && !sim.feuds.prisoner(a))
      rich.push_back(&a);
  if (rich.empty()) return;
  Works& k = ask(sim, town, Villager, -1, kHouse, rich[(size_t)(rng.next() % rich.size())]->person);
  if (full + 1 < room.size()) k.village = (int)full;
}

// More lots than builders: some who are badly paid take the work.
void Planning::hire(Sim& sim, int town) {
  const int sites = sitesIn(town), occ = sim.jobs.occIndex("laborer");
  if (sites == 0 || occ < 0) return;
  int builders = 0;
  std::vector<Agent*> free;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.settlement != town || a.spell || a.inCombat || a.travelPhase != 0 || sim.expeditions.out(a) || sim.gold.out(a) || sim.apprentices.away(a) || sim.feuds.prisoner(a)) continue;
    const Occupation& oc = sim.jobs.occ(a.occ);
    const JobDef& g = sim.jobs.at(a.job);
    if (sim.isBuilder(a)) {
      ++builders;
      continue;
    }
    if (g.appointed || g.closed || oc.steady || oc.worksLand() || a.boat >= 0 || oc.shift == SHIFT_lamps || sim.day() - a.tradeSince < 12 || a.rank > 1) continue;
    if (sim.families.age(a.person) > 50.f || sim.world.settlements[(size_t)town].occCounts[a.occ] < 3) continue;
    free.push_back(&a);
  }
  const size_t most = std::min<size_t>({2, free.size(), (size_t)std::max(0, sites * kPerSite - builders)});
  std::partial_sort(free.begin(), free.begin() + (std::ptrdiff_t)most, free.end(), [&](const Agent* l, const Agent* r) {
    const float pl = sim.outputPrice(town, sim.jobs.occ(l->occ)), pr = sim.outputPrice(town, sim.jobs.occ(r->occ));
    return pl != pr ? pl < pr : l->id < r->id;
  });
  for (size_t i = 0; i < most; ++i) sim.changeTrade(*free[i], occ);
}

// ============================================================ day and night

void Planning::found(Sim& sim) {
  const size_t S = sim.world.settlements.size();
  works.clear(), notes.clear();
  banks.assign(S, {});
  purses.assign(S * (size_t)sim.jobs.count(), 0.0);
  tally = {}, tally.bought.assign((size_t)sim.econ.count(), 0.0), tally.lacking.assign(tally.bought.size(), 0);
  next_ = 1, revision = 0, raised = loansMade = seized = 0, lentInAll = 0;
  for (size_t t = 0; t < S; ++t) {  // the town puts up what its bank starts with
    Settlement& s = sim.world.settlements[t];
    const double start = std::min(std::max(0.0, s.treasury), std::max(800.0, 1.0 * s.population));
    s.treasury -= start, banks[t].coin = start;
  }
  // the houses that were going up when the story begins are the towns' own
  Rng rng = Rng::fromSeed(sim.world.params.seed, 7330);
  for (Building& b : sim.world.buildings) {
    if (b.structureId != "building_site") continue;
    Works& k = ask(sim, b.settlement, Town, -1, "", kNoPerson);
    k.w = b.w, k.d = b.d;
    k.building = b.id;
    k.stage = Building_;
    k.need = k.w * k.d * rules.workPerArea;
    k.done = k.need * rng.range(0.1f, 0.6f);
    k.price = labour(k) + goods(sim, k);
    k.purse = std::min(std::max(0.0, sim.world.settlements[(size_t)k.town].treasury), k.price * (1.0 - k.progress()));
    sim.world.settlements[(size_t)k.town].treasury -= k.purse;
    for (auto& m : k.materials) m.bought = m.qty * std::clamp((k.progress() + kAhead - m.from) / (m.to - m.from), 0.f, 1.f);
    b.name = "House being built";
    b.progress = (float)stageOf(k) / kStages;
  }
  placeBuilders(sim);
}

void Planning::minute(Sim& sim) {
  constexpr int kEvery = 10;
  if (sim.minute() % kEvery != 0) return;
  std::unordered_map<int, Works*> at;
  for (Works& k : works)
    if (k.stage == Building_) k.hands = 0, at[k.building] = &k;
  if (at.empty()) return;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.workB < 0 || a.loc != LOC_work || a.moving || a.activity != ACT_work) continue;
    const auto it = at.find(a.workB);
    if (it == at.end()) continue;
    Works& k = *it->second;
    ++k.hands;
    const float days = std::min((float)(kEvery / kDayMinutes) * (0.72f + 0.28f * a.skill / 100.f), k.need * k.stocked() - k.done);  // no further than the materials reach
    if (days <= 0.f) continue;
    k.done += days;
    const double pay = std::min(k.purse, (double)days * rules.dayPay);
    a.coin += (float)pay, a.earned += (float)pay, k.purse -= pay;
  }
}

void Planning::night(Sim& sim) {
  if (banks.empty()) return;
  // what the dead owned goes to their heirs
  for (Works& k : works) {
    if (k.client != Villager && k.client != Noble) continue;
    const Person& p = sim.families.person(k.person);
    if (p.alive()) continue;
    const PersonId heir = sim.families.heirOf(k.person, [&](const Person& q) { return q.alive() && sim.families.grown(q.id); });
    if (k.client == Noble && k.stage != Standing) {
      k.person = heir ? heir : k.person;  // the house still pays
    } else if (heir == sim.player.person && heir) {
      k.client = Player, k.person = kNoPerson;
    } else if (heir) {
      if (const Contracts::Contract* c = sim.contracts.of(Contracts::Title, k.person); c && (int)c->about == k.building) sim.contracts.passOn(c->id, heir);
      k.person = heir;
    } else {
      k.client = Town, k.person = kNoPerson;
    }
  }
  collect(sim);
  for (size_t i = 0; i < works.size(); ++i) {
    Works& k = works[i];
    if (k.stage != Building_) continue;
    Building& b = sim.world.buildings[(size_t)k.building];
    const float before = k.done;
    buy(sim, k);
    if (k.done >= k.need * 0.999f) {
      const float clear = 0.5f * std::sqrt(b.w * b.w + b.d * b.d) + 1.5f;
      if (dist(sim.player.pos, {b.x, b.y}) > clear) finish(sim, k);
      continue;
    }
    k.idle = k.started < sim.day() && before <= k.seen + 0.01f ? k.idle + 1 : 0;
    k.seen = before;
    tally.idle += k.idle > 0;
    if (const float shown = (float)stageOf(k) / kStages; shown != b.progress) b.progress = shown, ++revision;
  }
  bool opened = false;
  for (int t = 0; t < (int)banks.size(); ++t) {
    wishes(sim, t);
    int room = mostSites(sim, t) - sitesIn(t);
    bool granted = false;
    for (const bool first : {true, false})  // before all others, what the town has none of
      for (Works& k : works) {
        if (granted || room <= 0) break;
        if (k.town != t || k.stage != Asked || sim.day() <= k.asked || first != (k.guild >= 0 && !sim.structuresIn(t, k.structure))) continue;
        granted = grant(sim, k, true) == Reply::Yes;
      }
    opened |= granted;
    works.erase(std::remove_if(works.begin(), works.end(), [&](const Works& k) { return k.town == t && k.stage == Asked && sim.day() - k.asked > kWaits; }), works.end());
    hire(sim, t);
    // the building trade is in demand, which draws people into it
    if (const int r = sim.econ.index("building"); r >= 0) sim.world.settlements[(size_t)t].demandToday[(size_t)r] += 0.6f * (float)sitesIn(t);
  }
  if (opened) sim.buildingsChanged();
  // of what stands, only what pays rent or is still paid for has to be remembered
  works.erase(std::remove_if(works.begin(), works.end(), [&](const Works& k) {
    if (k.stage != Standing || (k.client != Guild && k.client != Town) || sim.day() - k.finished < 10) return false;
    for (const Loan& l : banks[(size_t)k.town].loans)
      if (l.works == k.id) return false;
    return true;
  }), works.end());
}

void Planning::placeBuilders(Sim& sim) {
  std::vector<std::vector<int>> lots(banks.size());
  std::unordered_map<int, PersonId> asks;  // lots where a villager or a noble has something built
  for (const Works& k : works)
    if (k.stage == Building_ && !k.family && k.done < k.need * 0.999f) {
      lots[(size_t)k.town].push_back(k.building);
      if (k.client == Villager || k.client == Noble) asks[k.building] = k.person;
    }
  std::vector<size_t> next(banks.size(), 0);
  for (Agent& a : sim.agents) {
    if (!a.alive || a.settlement >= banks.size() || a.hallDay || a.spell || sim.feuds.prisoner(a) || !sim.isBuilder(a) || lots[a.settlement].empty()) continue;
    const std::vector<int>& l = lots[a.settlement];
    const size_t n = next[a.settlement]++, i = n / kPerSite;
    const size_t first = i < l.size() ? i : n % l.size();
    int to = -1;
    for (size_t q = 0; q < l.size() && to < 0; ++q) {  // who bears the client a grudge goes to another lot
      const int lot = l[(first + q) % l.size()];
      const auto client = asks.find(lot);
      if (client == asks.end() || !sim.grudges.refuses(a.person, client->second, Grudges::Building)) to = lot;
    }
    if (a.workB == to) continue;
    if (to >= 0) {
      a.workB = to, a.workAt = AT_workshop;
    } else {  // there is no other: small jobs about the streets
      a.workB = -1, a.workAt = sim.jobs.occ(a.occ).at;
      sim.choosePitch(a, (uint32_t)sim.day());
    }
    if (a.loc == LOC_work) a.loc = LOC_none;
    if (a.moving && a.moveTo == LOC_work) a.moving = false, a.path.clear(), a.loc = LOC_none;
  }
}

// ============================================================ the player

Planning::Reply Planning::playerAsks(Sim& sim, int town, int guild, const std::string& structure, bool loan, std::string* msg) {
  auto say = [&](Reply r, const std::string& t) {
    if (msg) *msg = t;
    return r;
  };
  if (town < 0 || town >= (int)banks.size()) return say(Reply::Unknown, "There is no town here");
  const Settlement& s = sim.world.settlements[(size_t)town];
  Works probe;
  probe.guild = guild, probe.structure = structure;
  if (!describe(sim, probe)) return say(Reply::Unknown, "The council has no lots for that");
  if (guild >= 0) {
    if (wanted(town, guild, structure) && std::any_of(works.begin(), works.end(), [&](const Works& k) { return k.town == town && k.stage == Building_ && k.guild == guild && k.structure == structure; }))
      return say(Reply::Enough, "One is being built in " + s.name + " already");
    const StructureDef* sd = sim.jobs.at(guild).structure(structure);
    const int there = sim.structuresIn(town, structure);
    int workers = 0;
    for (const Agent& a : sim.agents) {
      if (!a.alive || a.settlement != town || a.job != guild) continue;
      const Occupation& oc = sim.jobs.occ(a.occ);
      if (!oc.sites.empty() && sim.jobs.sites[(size_t)oc.sites[0]].id == structure) ++workers;
    }
    if (there > 0 && (sd->guildHall || workers <= there * std::max(1, sd->capacity))) return say(Reply::Enough, s.name + " has all it needs of those");
  } else if (std::count_if(works.begin(), works.end(), [&](const Works& k) { return k.town == town && k.client == Player && k.stage == Building_; }) >= 2) {
    return say(Reply::Waiting, "Let the builders finish what you have ordered first");
  }
  // somebody else's request for the same that still waits is taken over
  works.erase(std::remove_if(works.begin(), works.end(), [&](const Works& k) { return k.town == town && k.stage == Asked && k.guild == guild && guild >= 0 && k.structure == structure; }), works.end());
  Works& k = ask(sim, town, Player, guild, structure, kNoPerson);
  const Reply r = grant(sim, k, loan);
  const double price = k.price;
  const std::string name = util::lower(k.name);
  if (r != Reply::Yes) {
    works.pop_back();
    if (r == Reply::NoMoney) return say(r, util::fmt("You need %.0f coins", loan ? std::ceil(price * rules.ownPart) : price));
    if (r == Reply::NoLoan) return say(r, playerLoan(town) ? "Pay back what you owe first" : (sim.day() < banks[(size_t)town].bannedUntil ? "The bank does not trust you any more" : "The bank has not enough coin to lend"));
    return say(r, "The council finds no free lot in " + s.name);
  }
  const int days = std::max(2, (int)std::ceil(k.need / (float)kPerSite));
  sim.buildingsChanged();
  placeBuilders(sim);
  return say(r, util::fmt("The council gave you a lot. The builders of %s need about %d days for the %s.", s.name.c_str(), days, name.c_str()));
}
