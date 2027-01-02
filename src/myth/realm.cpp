#include "myth/realm.h"

#include <algorithm>
#include <cmath>

// GUESS: numbers, tempers and trades below are first guesses, to be tuned by playing.
namespace myth {

using namespace combat;

namespace {
constexpr int32_t kDay = 1440;
constexpr float kPace = 70.f;            // metres a minute on a journey
constexpr float kPi = 3.14159265f;
constexpr float kQuarrelWay = 5000.f;    // camps nearer than this get in each other's way
constexpr int32_t kMourning = 12 * kDay; // until a band has replaced somebody it lost
constexpr float kGrove = 100.f;          // no felling this near a grove
constexpr float kStoneWay = 20000.f;     // metres that dwarves haul stone
constexpr float kStoneDay = 1.5f;        // of it that each of them quarries a day, besides the iron
constexpr float kStoneLoad = 10.f;       // the least worth the way
constexpr float kStoneLeast = 1.1f;      // times the list price, below which they keep it
constexpr float kFoodSafe = 18.f;        // days of food below which a town sells none to other folks
constexpr float kFoodKeep = 8.f;         // days of food a band likes to have in store

const char* const kGoblin[] = {"Snik", "Grubba", "Zagrat", "Mizzle", "Rikkit", "Ogg", "Pugg", "Skrag", "Nab", "Wort", "Yikka", "Druzz"};
const char* const kOrc[] = {"Gorbag", "Ushra", "Morgul", "Lurz", "Bolga", "Shagra", "Throk", "Varka", "Drogash", "Murzul"};
const char* const kDwarf[] = {"Borin", "Hilda", "Durgan", "Thrain", "Magnild", "Orik", "Brunhild", "Gimra", "Fundin", "Sigrun", "Balgar", "Torvi"};
const char* const kUnicorn[] = {"Silvermane", "Dewstep", "Moonbrow", "Asphodel", "Whitethorn", "Starling"};
const char* const kTreant[] = {"Old Knotbeard", "Rowanmother", "Slowoak", "Mossback", "Hollowbole", "Ashenlimb", "Birchwhisper", "Elderroot"};
template <size_t N>
std::string pickName(const char* const (&n)[N], Rng& r) { return n[r.next() % N]; }

const Breed kBreeds[RC_COUNT] = {
    // name      plural       evil   folk       arm    skill weapon     high   girth  walk  run  notice band  sleeps
    {"goblin",   "goblins",   true,  FK_goblin, 0.f,   28.f, WP_knife,  1.22f, 0.26f, 1.5f, 4.1f, 26.f, 5, 8, 7, 14},
    {"orc",      "orcs",      true,  FK_orc,    0.25f, 48.f, WP_axe,    1.98f, 0.38f, 1.5f, 3.8f, 28.f, 4, 6, 23, 6},
    {"dwarf",    "dwarves",   false, FK_dwarf,  0.35f, 52.f, WP_hammer, 1.32f, 0.34f, 1.3f, 3.4f, 24.f, 5, 7, 22, 5},
    {"werewolf", "werewolves", true, FK_none,   0.2f,  45.f, WP_claws,  2.08f, 0.40f, 1.9f, 6.2f, 38.f, 1, 1, 24, 24},
    {"vampire",  "vampires",  true,  FK_none,   0.15f, 70.f, WP_talons, 1.80f, 0.30f, 1.4f, 5.2f, 22.f, 1, 1, 24, 24},
    {"unicorn",  "unicorns",  false, FK_none,   0.1f,  55.f, WP_horn,   1.55f, 0.75f, 1.3f, 9.5f, 22.f, 2, 3, 22, 4},
    {"treant",   "treants",   false, FK_none,   0.55f, 40.f, WP_bough,  4.30f, 0.80f, 0.9f, 2.9f, 34.f, 1, 2, 21, 5},
};

Vec2 polar(float r, float a) { return {std::cos(a) * r, std::sin(a) * r}; }
bool dry(const World& w, Vec2 p) { return w.heightAt(p.x, p.y) > 0.6f; }

// Can one walk from a to b without getting wet?
bool landWay(const World& w, Vec2 a, Vec2 b) {
  const int n = (int)(dist(a, b) / (w.cell * 0.7f)) + 1;
  int wet = 0;
  for (int i = 0; i <= n; ++i) {
    const Vec2 p = a + (b - a) * ((float)i / (float)n);
    if (!dry(w, p) && ++wet > 2) return false;  // a brook can be waded
  }
  return true;
}

float foodDaysIn(const Sim& sim, const Settlement& s) { return sim.foodDays(s.id); }
}  // namespace

const Breed& breed(uint8_t r) { return kBreeds[r < RC_COUNT ? r : (uint8_t)RC_goblin]; }

const char* deedName(uint8_t d) {
  static const char* n[] = {"asleep", "resting", "eating", "working", "strolling", "on the way", "trading", "plundering", "prowling", "dead"};
  return d <= DD_dead ? n[d] : "?";
}

int Realm::living(const Band& b) const {
  int n = 0;
  for (int i = b.first; i < b.first + b.count; ++i) n += beings_[(size_t)i].alive();
  return n;
}

int Realm::nearestBand(Vec2 p, float maxDist, int race, bool knownOnly) const {
  int best = -1;
  for (size_t i = 0; i < bands_.size(); ++i) {
    const Band& b = bands_[i];
    if ((race >= 0 && b.race != race) || (knownOnly && !b.known) || (race < 0 && (b.race == RC_werewolf || b.race == RC_vampire)) || dist(b.home, p) >= maxDist) continue;
    maxDist = dist(b.home, p), best = (int)i;
  }
  return best;
}

bool Realm::inTent(Vec2 p, float body) const {
  for (const Band& b : bands_) {
    if (std::fabs(b.home.x - p.x) > 20.f || std::fabs(b.home.y - p.y) > 20.f) continue;
    for (const Vec2& t : b.tents)
      if (dist(t, p) < kTent + body) return true;
  }
  return false;
}

void Realm::news(Sim& sim, const std::string& text, bool aloud) {
  sim.tidings.push_back(text);
  if (sim.tidings.size() > 24) sim.tidings.erase(sim.tidings.begin());
  if (aloud) news_.push_back(text);
}

std::vector<std::string> Realm::takeNews() {
  std::vector<std::string> n;
  n.swap(news_);
  return n;
}

// ============================================================ who lives where

bool Realm::findSite(const World& w, Race r, Vec2* at, std::string* name) {
  const float size = w.worldSizeMeters();
  float best = -1e9f;
  auto rough = [&](Vec2 p) {  // metres the ground rises or falls within a camp; 99 where there is water
    const float h = w.heightAt(p.x, p.y);
    float most = 0;
    for (int k = 0; k < 8; ++k) {
      const Vec2 q = p + polar(11.f, (float)k * kPi / 4.f);
      most = dry(w, q) ? std::max(most, std::fabs(w.heightAt(q.x, q.y) - h)) : 99.f;
      if (most > 90.f) break;
    }
    return most;
  };
  auto adventurers = [&](Vec2 p) { return std::any_of(w.climbs.begin(), w.climbs.end(), [&](const ClimbSite& c) { return dist(p, c.camp) < 150.f; }) || std::any_of(w.lodes.begin(), w.lodes.end(), [&](const Lode& l) { return dist(p, l.camp) < 150.f; }); };  // they have their own camps there, and so have those who dig for gold
  if (r == RC_goblin || r == RC_orc) {  // at the mouth of a cave, if there is one to spare
    for (const Cave& c : w.caves) {
      Vec2 p;
      float flat = 99.f;
      for (float out = 17.f; out < 60.f; out += 7.f)  // on the most level ground in front of it
        for (float side : {0.f, -0.5f, 0.5f}) {
          const float a = std::atan2(-c.dirY, -c.dirX) + side;
          const Vec2 q = Vec2{c.mouthX, c.mouthY} + polar(out, a);
          const float f = rough(q) + 0.02f * out;
          if (f < flat) flat = f, p = q;
        }
      if (flat > 6.f || !dry(w, p) || w.buildingAt(p.x, p.y, 30.f) >= 0 || adventurers(p)) continue;
      float town = 1e9f, other = 1e9f;
      for (const Settlement* s : w.places()) town = std::min(town, dist(p, s->center) - s->radius);
      for (const Band& b : bands_) other = std::min(other, dist(p, b.home));
      if (town < 500.f || other < 400.f) continue;
      const float score = rng_.f() - std::fabs(town - (r == RC_orc ? 3000.f : 1500.f)) / 1500.f - flat * 0.4f;
      if (score > best) best = score, *at = p, *name = c.name;
    }
    if (best > -1e8f) return true;
  }
  for (int tries = 0; tries < (r == RC_dwarf ? 4000 : 900); ++tries) {
    const Vec2 p{rng_.range(0.04f, 0.96f) * size, rng_.range(0.04f, 0.96f) * size};
    const uint8_t bio = w.biomeAt(p.x, p.y);
    const float h = w.heightAt(p.x, p.y), slope = w.slopeAt(w.toCell(p.x), w.toCell(p.y));
    if (h < 2.f || w.buildingAt(p.x, p.y, 30.f) >= 0 || adventurers(p)) continue;
    float town = 1e9f, other = 1e9f;
    for (const Settlement* s : w.places()) town = std::min(town, dist(p, s->center) - s->radius);
    // evil and good keep well apart, and so do two camps of one kind
    for (const Band& b : bands_) other = std::min(other, dist(p, b.home) * (b.race == r || breed(b.race).evil != breed(r).evil ? 1.f : 1.8f));
    if (town < (r == RC_treant || r == RC_unicorn ? 260.f : 700.f) || other < 700.f) continue;
    float score = rng_.f() - slope * 1.5f;
    if (r != RC_goblin && r != RC_orc)  // the caves are taken
      for (const Cave& c : w.caves) score -= dist(p, {c.mouthX, c.mouthY}) < 900.f ? 1.5f : 0.f;
    switch (r) {
      case RC_goblin: score += bio == B_Forest ? 1.f : (bio == B_Grass ? 0.3f : -3.f); score -= std::fabs(town - 1500.f) / 1500.f; break;
      case RC_orc: score += std::min(h, 60.f) / 40.f + (bio == B_Farm || bio == B_Road ? -3.f : 0.f); score -= std::fabs(town - 2200.f) / 2200.f; break;
      case RC_dwarf: score += std::min(h, 400.f) / 100.f - std::max(0.f, town - 4000.f) / 3000.f; break;  // high up, where there is a shelf to build on
      case RC_unicorn: score += bio == B_Grass ? 1.f : (bio == B_Forest ? 0.6f : -3.f); score -= town / 6000.f; break;
      default: score += bio == B_Forest ? 2.f : -9.f; score -= town / 4000.f; break;
    }
    if (score <= best) continue;
    const float uneven = rough(p);
    score -= uneven * 0.5f;
    if (uneven < (r == RC_dwarf ? 6.f : 4.f) && score > best) best = score, *at = p;
  }
  return best > -2.f;
}

void Realm::settle(Sim& sim, Race r, int count) {
  static const char* const kPlace[RC_COUNT][6] = {
      {"Muckwarren", "Snagglepit", "Rotroot", "Bonepick Hollow", "Greasefire", "Tanglemire"},
      {"Redtusk", "Skullcleft", "Ironmaw", "Ashfang", "Grimstead", "Blackhowe"},
      {"Karak Dun", "Stonehearth", "Deepanvil", "Goldvein", "Hammerfell Hold", "Greybeard's Rest"},
      {"", "", "", "", "", ""}, {"", "", "", "", "", ""},
      {"Dewglade", "Silverlea", "Moonmeadow", "Whitefern", "Starwell", "Hushwater"},
      {"Elderholt", "Mosswood", "Rootdeep", "Greenhallow", "Oldbough", "Leafmere"}};
  const Breed& k = breed(r);
  for (int n = 0; n < count; ++n) {
    Band b;
    b.race = r;
    if (!findSite(sim.world, r, &b.home, &b.name)) return;
    if (b.name.empty()) b.name = kPlace[r][n % 6];
    b.first = (int)beings_.size();
    b.count = rng_.irange(k.least, k.most);
    b.food = (float)b.count * rng_.range(5.f, 9.f);
    b.coin = k.folk == FK_none ? 0.f : (float)b.count * rng_.range(4.f, 12.f);
    b.goods.assign((size_t)sim.econ.count(), 0.f);
    for (auto& [res, units] : makes_[r]) b.goods[(size_t)res] = units * (float)b.count * rng_.range(3.f, 7.f);  // days of work
    b.nextTrade = rng_.irange(0, 3) * kDay;
    for (int i = 0; i < b.count; ++i) {
      Being x;
      x.race = r;
      x.band = (int)bands_.size();
      x.seed = (uint32_t)rng_.next();
      x.chief = i == 0;
      x.woman = rng_.chance(0.4f);
      x.name = r == RC_goblin ? pickName(kGoblin, rng_) : (r == RC_orc ? pickName(kOrc, rng_) : (r == RC_dwarf ? pickName(kDwarf, rng_) : (r == RC_unicorn ? pickName(kUnicorn, rng_) : pickName(kTreant, rng_))));
      const bool folk = k.folk != FK_none;
      x.spot = b.home + polar(folk ? 8.5f : rng_.range(3.f, 12.f), 2.f * kPi * ((float)i + 0.5f) / (float)b.count);
      x.f.pos = x.goal = x.spot;
      x.f.yaw = rng_.range(-kPi, kPi);
      x.f.armour = k.armour, x.f.weapon = k.weapon;
      x.f.skill = std::clamp(k.skill + rng_.range(-10.f, 10.f) + (x.chief ? 12.f : 0.f), 0.f, 95.f);
      if (r == RC_goblin && (i % 3) == 1) x.f.weapon = WP_cudgel;
      x.strafe = rng_.chance(0.5f) ? 1.f : -1.f;
      beings_.push_back(x);
    }
    for (int i = 0; i * 2 < b.count && k.folk != FK_none; ++i) {
      const Vec2 at = b.home + polar(r == RC_dwarf ? 12.5f : 11.5f, 2.f * kPi * 2.f * ((float)i + 0.5f) / (float)b.count);
      if (dry(sim.world, at)) b.tents.push_back(at);
    }
    b.known = r == RC_dwarf;  // they trade with everybody, so everybody knows the way
    bands_.push_back(std::move(b));
  }
}

// Some villager carries the curse. Nobody whose absence would be noticed: no watch, army, nobles, clerks of the town, lamplighters or outlaws.
void Realm::chooseCursed(Sim& sim, Race r, Being& b) {
  for (int tries = 0; tries < 400; ++tries) {
    const int i = rng_.irange(0, (int)sim.agents.size() - 1);
    const Agent& a = sim.agents[(size_t)i];
    const JobDef& j = sim.jobs.at(a.job);
    if (!a.alive || a.spell || a.inCombat || a.homeB < 0 || a.patrolDuty || j.id == "bandits" || j.id == "police" || j.id == "army" || j.id == "government" || j.id == "nobility") continue;
    if (dist({a.x, a.y}, sim.player.pos) < kNear || std::any_of(beings_.begin(), beings_.end(), [&](const Being& o) { return o.agent == i; })) continue;
    // one of a kind in a town, as long as there are enough towns
    if (tries < 200 && std::any_of(beings_.begin(), beings_.end(), [&](const Being& o) { return o.race == r && o.agent >= 0 && o.alive() && sim.agents[(size_t)o.agent].settlement == a.settlement; })) continue;
    const Building& h = sim.world.buildings[(size_t)a.homeB];
    b.agent = i;
    b.person = a.person;
    b.name = a.name;
    b.seed = a.id;
    b.present = false;
    b.deed = DD_rest;
    b.f = Fighter{};
    b.f.armour = breed(r).armour, b.f.skill = breed(r).skill, b.f.weapon = breed(r).weapon;
    b.spot = b.goal = b.f.pos = {h.doorX, h.doorY};
    bands_[(size_t)b.band].home = b.spot;
    bands_[(size_t)b.band].angry = bands_[(size_t)b.band].passage = 0;
    return;
  }
  b.deed = DD_dead;
  b.agent = -1;
  b.person = kNoPerson;
  b.died = minuteNow_;
}

void Realm::reset(Sim& sim) {
  beings_.clear();
  bands_.clear();
  news_.clear();
  tally_ = {};
  lastFoe_ = -1;
  minuteNow_ = sim.minute();
  rng_ = Rng::fromSeed(sim.world.params.seed, 6666);
  makes_.assign(RC_COUNT, {});
  auto makes = [&](Race r, const char* id, float units) {
    const int res = sim.econ.index(id);
    if (res >= 0) makes_[r].push_back({res, units});
  };
  makes(RC_goblin, "hides", 0.30f), makes(RC_goblin, "horn", 0.25f), makes(RC_goblin, "trinkets", 0.033f);
  makes(RC_orc, "hides", 0.35f), makes(RC_orc, "furs", 0.06f), makes(RC_orc, "stone", 0.45f);
  makes(RC_dwarf, "iron", 0.50f), makes(RC_dwarf, "copper", 0.12f), makes(RC_dwarf, "tools", 0.04f), makes(RC_dwarf, "weapons", 0.03f), makes(RC_dwarf, "silver", 0.004f), makes(RC_dwarf, "gold", 0.0017f);
  if (sim.world.settlements.empty()) return;
  // a big island has room for all of these; a small one takes as many as find a place
  const float land = std::clamp(sim.world.worldSizeMeters() / 38000.f, 0.35f, 1.5f);
  auto n = [&](int most) { return std::max(2, (int)std::lround((float)most * land)); };
  settle(sim, RC_dwarf, n(5)), settle(sim, RC_goblin, n(7)), settle(sim, RC_orc, n(5)), settle(sim, RC_treant, n(9)), settle(sim, RC_unicorn, n(6));
  for (Race r : {RC_werewolf, RC_vampire})
    for (int i = 0; i < (r == RC_werewolf ? 4 : 3); ++i) {
      Band b;
      b.race = r;
      b.first = (int)beings_.size(), b.count = 1;
      b.goods.assign((size_t)sim.econ.count(), 0.f);
      Being x;
      x.race = r, x.band = (int)bands_.size(), x.chief = true;
      bands_.push_back(b);
      beings_.push_back(x);
      chooseCursed(sim, r, beings_.back());
    }
}

// ============================================================ death and return

void Realm::fell(Being& b, int32_t m) {
  b.deed = DD_dead;
  b.died = m;
  b.inParty = false;
  b.downFor = 0;
  b.target = kNobody;
  b.f.health = 0;
  b.f.vel = {0, 0};
  b.f.phase = PH_down;
  ++tally_.fallen;
}

void Realm::slain() {
  ++tally_.villagersKilled;
}

// Finds a villager who is out of doors near a place and out of the player's sight, and hurts or kills them.
bool Realm::hurtSomebody(Sim& sim, int settlement, Vec2 at, float reach, float deadly, uint8_t race, std::string* who) {
  const int n = (int)sim.agents.size();
  for (int tries = 0; tries < 600; ++tries) {
    Agent& a = sim.agents[(size_t)rng_.irange(0, n - 1)];
    if (!a.alive || a.settlement != settlement || a.inCombat || a.spell || a.aboard || dist({a.x, a.y}, sim.player.pos) < kNear) continue;
    if (tries < 500 && (a.room >= 0 || a.travelPhase != 0 || dist({a.x, a.y}, at) > reach)) continue;  // nobody is out: somebody is dragged from bed
    *who = a.name;
    if (rng_.chance(deadly)) {
      sim.killAgent(a);
      slain();
      return true;
    }
    a.health = std::max(12.f, a.health - (race == RC_vampire ? 35.f : 45.f));
    ++tally_.villagersHurt;
    return false;
  }
  return false;
}

// ============================================================ trade

// The town in reach of a hall that pays most for stone, if it pays enough to haul it down the mountain.
int Realm::stoneTown(const Sim& sim, const Band& b) const {
  const int stone = sim.econ.index("stone");
  const float dear = sim.remedies.rules.dwarfStone;
  if (b.race != RC_dwarf || stone < 0 || dear <= 0) return -1;
  int best = -1;
  float most = dear;
  for (const Settlement& s : sim.world.settlements)
    if (const float p = s.priceMul[(size_t)stone]; p >= most && dist(s.center, b.home) < kStoneWay && landWay(sim.world, b.home, s.plaza)) most = p, best = s.id;
  return best;
}

// On the town's own market: the caravan sells what it has a little below the price of the day and buys food with it.
void Realm::barter(Sim& sim, Band& b, Settlement& s) {
  double value = 0;
  const int stone = sim.econ.index("stone");
  for (size_t r = 0; r < b.goods.size(); ++r) {
    const float price = 0.8f * sim.priceOf(s.id, (int)r);
    const float n = std::min(std::floor(b.goods[r]), price > 0.f ? (float)std::floor(std::max(0.0, s.marketCoin * 0.25) / price) : 0.f);
    if (n < 1.f) continue;
    if (b.race == RC_dwarf && (int)r == stone) {
      if (s.priceMul[r] < kStoneLeast) continue;  // they would rather take it home again
      ++tally_.stoneLoads, tally_.stoneSold += n;
    }
    b.goods[r] -= n;
    b.coin += n * price;
    s.marketStock[r] += n;
    s.supplyToday[r] += n;
    s.marketCoin -= n * price;
    value += n * price;
  }
  float want = (float)living(b) * kFoodKeep - b.food;
  for (int f : sim.econ.foods()) {
    if (want <= 0.5f || foodDaysIn(sim, s) < kFoodSafe) break;
    const float each = sim.econ.def(f).nutrition, price = std::max(0.1f, sim.priceOf(s.id, f));
    const float n = std::floor(std::min({want / each, b.coin / price, s.marketStock[(size_t)f] * 0.02f}));
    if (n < 1.f) continue;
    b.coin -= n * price, b.food += n * each, want -= n * each;
    s.marketStock[(size_t)f] -= n;
    s.demandToday[(size_t)f] += n;
    s.marketCoin += n * price;
    s.foodConsumedToday += n * each;
    tally_.foodBought += n * each;
    value += n * price;
  }
  tally_.waresSold += value;
  if (value > 0) sim.diplomacy.soothe(breed(b.race).folk, FK_human, breed(b.race).evil ? 2.f : 5.f), ++tally_.caravans;
}

// Between two camps: food against wares, at list prices.
void Realm::barter(Sim& sim, Band& a, Band& b) {
  double value = 0;
  auto feed = [&](Band& buyer, Band& seller) {
    const float spare = seller.food - (float)living(seller) * 4.f, want = (float)living(buyer) * kFoodKeep - buyer.food;
    float units = std::min({spare, want, buyer.coin / 2.f});
    if (units > 1.f) buyer.food += units, seller.food -= units, buyer.coin -= units * 2.f, seller.coin += units * 2.f, value += units * 2.f;
  };
  auto swap = [&](Band& buyer, Band& seller) {  // for the own hearth, or to sell on
    for (auto& [res, units] : makes_[seller.race]) {
      const float price = sim.econ.def(res).price, n = std::floor(std::min(seller.goods[(size_t)res] * 0.5f, buyer.coin * 0.3f / std::max(0.1f, price)));
      if (n < 1.f) continue;
      seller.goods[(size_t)res] -= n, buyer.goods[(size_t)res] += n;
      buyer.coin -= n * price, seller.coin += n * price;
      value += n * price;
    }
  };
  swap(b, a), swap(a, b), feed(a, b), feed(b, a);
  if (value > 0) ++tally_.campTrades, sim.diplomacy.soothe(breed(a.race).folk, breed(b.race).folk, 2.f);
}

// ============================================================ parties: caravans, thieves and raiders

void Realm::sendParty(Band& b, Party p, int size, int32_t m) {
  p.since = m;
  p.stage = Party::Out;
  b.party = p;
  int n = 0;
  for (int i = b.first; i < b.first + b.count && n < size; ++i) {
    Being& x = beings_[(size_t)(p.kind == Party::Caravan ? i : 2 * b.first + b.count - 1 - i)];  // the chief leads the trade, the young ones the raids
    if (!x.alive() || x.f.health < 50.f || x.target != kNobody) continue;
    x.inParty = true;
    x.deed = DD_travel;
    x.goal = p.goal + polar(n ? 2.2f : 0.f, 2.1f * (float)n);
    ++n;
  }
  if (!n) b.party = {};
}

void Realm::planParty(Sim& sim, int bi, int32_t m, int hour) {
  Band& b = bands_[(size_t)bi];
  const uint8_t me = breed(b.race).folk;
  const World& w = sim.world;
  const int here = living(b);
  if (here < 2) return;
  Diplomacy& d = sim.diplomacy;

  auto nearestTown = [&] {
    int best = -1;
    float bd = 14000.f;
    for (const Settlement& s : w.settlements)
      if (dist(s.center, b.home) < bd && landWay(w, b.home, s.plaza)) bd = dist(s.center, b.home), best = s.id;
    return best;
  };
  auto nearestCamp = [&](bool war) {
    int best = -1;
    float bd = 9000.f;
    for (size_t i = 0; i < bands_.size(); ++i) {
      const Band& o = bands_[i];
      const uint8_t f = breed(o.race).folk;
      if (f == FK_none || f == me || d.atWar(me, f) != war || !living(o) || dist(o.home, b.home) >= bd || !landWay(w, b.home, o.home)) continue;
      bd = dist(o.home, b.home), best = (int)i;
    }
    return best;
  };

  if (hour == 7) {  // to market
    const int stone = sim.econ.index("stone");
    const int pays = stone >= 0 && b.goods[(size_t)stone] >= kStoneLoad && d.mayTrade(me, FK_human) ? stoneTown(sim, b) : -1;  // they do not wait with it
    if (m < b.nextTrade && pays < 0) return;
    b.nextTrade = m + rng_.irange(2, 4) * kDay;
    Party p;
    p.kind = Party::Caravan;
    if (pays >= 0) p.town = pays;
    else if (d.mayTrade(me, FK_human) && !rng_.chance(0.3f)) p.town = nearestTown();
    if (p.town < 0) p.band = nearestCamp(false);
    if (p.town < 0 && p.band < 0 && d.mayTrade(me, FK_human)) p.town = nearestTown();
    if (p.town < 0 && p.band < 0) return;
    p.goal = p.town >= 0 ? w.settlements[(size_t)p.town].plaza + polar(5.f, 1.3f * (float)bi) : bands_[(size_t)p.band].home + polar(5.f, 1.f);
    return sendParty(b, p, std::min(3, here - 1), m);
  }

  // hour == 20: out to rob, in war or in the way of goblins
  const bool warHuman = d.atWar(me, FK_human);
  const int foeCamp = nearestCamp(true);
  const bool evil = breed(b.race).evil;
  Party p;
  if (evil && warHuman && rng_.chance(b.race == RC_goblin ? 0.30f : 0.24f)) p.kind = Party::Raid;
  else if (evil && !warHuman && rng_.chance(b.race == RC_goblin ? 0.13f : 0.10f)) p.kind = Party::Theft;
  else if (foeCamp >= 0 && rng_.chance(0.18f)) p.kind = Party::Raid, p.band = foeCamp;
  if (p.kind == Party::None) return;
  if (p.band < 0) {  // a lonely farmhouse
    float bd = 9000.f;
    for (const Building& f : w.buildings) {
      if (f.kind != BK_farmhouse) continue;
      const float away = dist({f.x, f.y}, b.home) * rng_.range(0.8f, 1.6f);
      if (away >= bd || !landWay(w, b.home, {f.doorX, f.doorY})) continue;
      bd = away, p.town = f.settlement, p.goal = {f.doorX, f.doorY};
    }
    if (p.town < 0) return;
  } else {
    p.goal = bands_[(size_t)p.band].home;
  }
  sendParty(b, p, p.kind == Party::Theft ? std::min(2, here) : std::clamp(here - 1, 1, 5), m);
}

void Realm::plunder(Sim& sim, Band& b, int32_t m) {
  Party& p = b.party;
  const uint8_t me = breed(b.race).folk;
  Diplomacy& d = sim.diplomacy;
  int here = 0;
  bool seen = false;  // then what happens happens before the player's eyes, see bodies.cpp
  for (int i = b.first; i < b.first + b.count; ++i) {
    const Being& x = beings_[(size_t)i];
    if (x.inParty && dist(x.f.pos, p.goal) < 40.f) ++here, seen = seen || x.near;
  }
  if (p.town >= 0) {
    Settlement& s = sim.world.settlements[(size_t)p.town];
    const float greed = (p.kind == Party::Raid ? 0.12f : 0.05f) * (float)here;
    for (int f : sim.econ.foods()) {
      const float n = std::min(greed * 0.25f, s.marketStock[(size_t)f] * 0.0005f);
      if (n <= 0.f) continue;
      s.marketStock[(size_t)f] -= n;
      const auto has = std::find_if(p.wares.begin(), p.wares.end(), [&](const Ware& x) { return x.res == f; });
      if (has != p.wares.end()) has->qty += n;
      else p.wares.push_back({f, n});
    }
    const float coin = (float)std::min((double)greed * 1.5, std::max(0.0, s.marketCoin * 0.001));
    s.marketCoin -= coin, p.coin += coin;
    if (p.tags.ownedBy.empty()) p.tags.fence("the market of " + s.name, kNoPerson), p.tags.soldBy = std::string("the ") + breed(b.race).plural + " of " + b.name;
    if (seen || p.kind != Party::Raid) return;
    if (rng_.chance(b.race == RC_orc ? 0.014f : 0.007f)) {
      std::string who;
      const bool dead = hurtSomebody(sim, p.town, p.goal, 900.f, b.race == RC_orc ? 0.4f : 0.12f, b.race, &who);
      if (!who.empty()) {
        const std::string text = util::fmt("%s %s %s near %s.", b.race == RC_orc ? "Orcs" : "Goblins", dead ? "killed" : "beat down", who.c_str(), s.name.c_str());
        d.wrong({m, me, FK_human, p.town, dead ? 1 : 0, text}, dead ? 14.f : 5.f);
        news(sim, text);
      }
    }
    // farmers with pitchforks, and the watch if there is order in the town
    for (int i = b.first; i < b.first + b.count; ++i) {
      Being& x = beings_[(size_t)i];
      if (x.inParty && rng_.chance(0.0016f * (0.4f + s.safety / 100.f))) fell(x, m);
    }
    return;
  }
  // another camp: blow against blow
  Band& o = bands_[(size_t)p.band];
  if (seen) return;
  auto lose = [&](Band& t, bool party) {
    const float hard = 1.f - breed(t.race).armour - breed(t.race).skill * 0.005f;
    for (int i = t.first; i < t.first + t.count; ++i) {
      Being& x = beings_[(size_t)i];
      if (x.alive() && !x.near && x.inParty == party && rng_.chance(0.010f * hard)) return fell(x, m);
    }
  };
  lose(o, false), lose(b, true);
  const float n = std::min(o.food * 0.01f, 0.2f * (float)here);
  o.food -= n, p.food += n;
}

void Realm::giveBack(Sim& sim, Band& b) {
  Party& p = b.party;
  if (p.town < 0 || (p.wares.empty() && p.coin <= 0.f)) return;
  Settlement& s = sim.world.settlements[(size_t)p.town];
  for (const Ware& x : p.wares) s.marketStock[(size_t)x.res] += x.qty, tally_.returned += x.qty * sim.econ.def(x.res).nutrition;
  s.marketCoin += p.coin;
  news(sim, util::fmt("What the %s of %s had stolen was found, and is back with %s.", breed(b.race).plural, b.name.c_str(), p.tags.ownedBy.c_str()));
}

std::string Realm::booty(const Sim& sim, const Being& b) const {
  const Party& p = bands_[(size_t)b.band].party;
  if (!b.inParty || !p.tags.stolen()) return {};
  float food = 0;
  for (const Ware& x : p.wares) food += x.qty;
  std::string what;
  if (const Ware* most = p.wares.empty() ? nullptr : &*std::max_element(p.wares.begin(), p.wares.end(), [](const Ware& x, const Ware& y) { return x.qty < y.qty; }); most && food >= 0.5f)
    what = util::lower(sim.econ.def(most->res).name) + (p.wares.size() > 1 ? " and other food" : "");
  if (p.coin >= 1.f) what += (what.empty() ? "" : ", and ") + util::fmt("%d coins", (int)p.coin);
  return what.empty() ? what : what + " that belong to " + p.tags.ownedBy;
}

void Realm::runParty(Sim& sim, int bi, int32_t m) {
  Band& b = bands_[(size_t)bi];
  Party& p = b.party;
  const uint8_t me = breed(b.race).folk;
  const uint8_t them = p.town >= 0 ? (uint8_t)FK_human : breed(bands_[(size_t)p.band].race).folk;
  int n = 0, there = 0;
  for (int i = b.first; i < b.first + b.count; ++i) {
    const Being& x = beings_[(size_t)i];
    if (x.inParty) ++n, there += dist(x.f.pos, p.goal) < 14.f;
  }
  if (!n) {
    giveBack(sim, b);
    b.party = {};
    return;
  }
  auto turnBack = [&] {
    p.stage = Party::Back;
    p.goal = b.home;
    for (int i = b.first; i < b.first + b.count; ++i)
      if (beings_[(size_t)i].inParty) beings_[(size_t)i].goal = beings_[(size_t)i].spot, beings_[(size_t)i].deed = DD_travel;
  };
  const bool war = sim.diplomacy.atWar(me, them);
  const std::string where = p.town >= 0 ? sim.world.settlements[(size_t)p.town].name : (p.band >= 0 ? bands_[(size_t)p.band].name : "");
  const char* plural = breed(b.race).plural;
  switch (p.stage) {
    case Party::Out:
      // war has broken out, or peace: whatever they were about, it is off
      if ((p.kind == Party::Caravan && war) || (p.kind == Party::Raid && !war) || m - p.since > 9 * 60) return turnBack();
      if (there * 2 < n && !(there && m - p.since > 6 * 60)) return;
      p.stage = Party::There;
      p.until = m + (p.kind == Party::Caravan ? 150 : (p.kind == Party::Raid ? 45 : 25));
      for (int i = b.first; i < b.first + b.count; ++i)
        if (beings_[(size_t)i].inParty) beings_[(size_t)i].deed = p.kind == Party::Caravan ? DD_trade : DD_plunder;
      if (p.kind == Party::Caravan) {
        if (p.town >= 0) barter(sim, b, sim.world.settlements[(size_t)p.town]);
        else barter(sim, b, bands_[(size_t)p.band]);
        if (p.town >= 0) news(sim, util::fmt("A caravan of %s from %s has come to %s to trade.", plural, b.name.c_str(), where.c_str()));
      } else if (p.kind == Party::Raid) {
        ++tally_.raids;
        const std::string text = util::fmt("%s from %s raided %s.", plural, b.name.c_str(), p.town >= 0 ? ("a farm near " + where).c_str() : where.c_str());
        std::string loud = text;
        loud[0] = (char)std::toupper((unsigned char)loud[0]);
        sim.diplomacy.wrong({m, me, them, p.town, 0, loud}, 8.f);
        news(sim, loud, p.town >= 0 && p.town == sim.player.settlement);
        if (p.town >= 0) sim.world.settlements[(size_t)p.town].safety = std::max(0.f, sim.world.settlements[(size_t)p.town].safety - 2.f);
      }
      return;
    case Party::There:
      if (p.kind == Party::Caravan) {
        if (war || m >= p.until) turnBack();
        return;
      }
      plunder(sim, b, m);
      if (m < p.until) return;
      if (p.kind == Party::Theft && (!p.wares.empty() || p.coin > 0.5f)) {
        ++tally_.thefts;
        const std::string text = util::fmt("Something was stolen from a farm near %s in the night. There were %s tracks.", where.c_str(), breed(b.race).name);
        sim.diplomacy.wrong({m, me, FK_human, p.town, 0, text}, 8.f);
        news(sim, text);
      }
      return turnBack();
    case Party::Back: {
      int back = 0;
      for (int i = b.first; i < b.first + b.count; ++i)
        back += beings_[(size_t)i].inParty && dist(beings_[(size_t)i].f.pos, b.home) < 30.f;
      if (back < n) return;
      for (const Ware& x : p.wares) p.food += x.qty * sim.econ.def(x.res).nutrition;  // into the pot, and nobody asks any more whose it was
      b.food += p.food, b.coin += p.coin;
      if (p.town >= 0) tally_.foodStolen += p.food, tally_.coinStolen += p.coin;
      for (int i = b.first; i < b.first + b.count; ++i)
        if (beings_[(size_t)i].inParty) beings_[(size_t)i].inParty = false, beings_[(size_t)i].deed = DD_rest, beings_[(size_t)i].until = 0;
      b.party = {};
      return;
    }
  }
}

// ============================================================ a minute, and a day

void Realm::campLife(Sim& sim, Being& b, int32_t m, int hour) {
  const Breed& k = breed(b.race);
  Band& band = bands_[(size_t)b.band];
  b.f.health = std::min(100.f, b.f.health + (b.race == RC_treant ? 0.03f : 0.06f));
  b.hunger = std::min(100.f, b.hunger + 100.f / (14.f * 60.f));
  const bool night = k.sleepFrom > k.sleepTo ? hour >= k.sleepFrom || hour < k.sleepTo : hour >= k.sleepFrom && hour < k.sleepTo;
  if (night) {
    if (b.deed != DD_sleep && b.target == kNobody) b.deed = DD_sleep, b.goal = b.spot;
    return;
  }
  if (b.deed == DD_sleep) b.until = 0;
  if (m < b.until) return;
  const float a = rng_.range(-kPi, kPi);
  if (k.folk == FK_none) {  // unicorns and treants go about their woods
    const float roll = rng_.f();
    b.deed = roll < 0.35f ? DD_rest : (roll < 0.75f ? DD_work : DD_stroll);
    if (b.deed != DD_rest) {
      const Vec2 p = band.home + polar(rng_.range(4.f, b.race == RC_treant ? 55.f : 38.f), a);
      if (dry(sim.world, p) && !sim.world.blocked(p.x, p.y, k.girth)) b.goal = p;
    }
    b.until = m + rng_.irange(12, 45);
    return;
  }
  if (b.hunger > 60.f && band.food >= 0.6f) {
    band.food -= 0.6f;
    b.hunger -= 60.f;
    b.deed = DD_eat, b.goal = band.home + polar(2.8f, a);
    b.until = m + 25;
    return;
  }
  const float roll = rng_.f();
  if (roll < 0.55f) b.deed = DD_work, b.goal = b.spot + polar(rng_.range(1.5f, 4.f), a);
  else if (roll < 0.85f) b.deed = DD_rest, b.goal = band.home + polar(rng_.range(2.4f, 3.4f), a);
  else b.deed = DD_stroll, b.goal = band.home + polar(rng_.range(12.f, 30.f), a);
  if (!dry(sim.world, b.goal) || sim.world.blocked(b.goal.x, b.goal.y, 0.4f)) b.goal = b.spot;
  b.until = m + rng_.irange(20, 70);
}

// Werewolves and vampires. `present` says that they are out in their true shape; the villager is then nowhere to be seen.
void Realm::nightLife(Sim& sim, Being& b, int32_t m, int hour) {
  const Person& who = sim.families.person(b.person);
  if (who.alive() && who.agent != b.agent) {  // married into another town: the curse goes along, not to whoever has their old place
    b.present = b.near = false;
    b.target = kNobody;
    if (who.agent < 0) return;
    b.agent = who.agent;
  }
  Agent& a = sim.agents[(size_t)b.agent];
  const Settlement& s = sim.world.settlements[(size_t)who.town];
  const bool wolf = b.race == RC_werewolf;
  if (!who.alive() || !a.alive) {  // killed in their sleep, or dead of old age: now everybody sees what they were
    const bool here = a.person == b.person, killed = who.alive() || who.cause == DC_violence;
    const bool byPlayer = here && killed && sim.player.bounty >= 80.f && dist({a.x, a.y}, sim.player.pos) < 30.f;
    const std::string text = util::fmt("%s of %s was a %s all along!", b.name.c_str(), s.name.c_str(), breed(b.race).name);
    if (byPlayer) sim.player.bounty = std::max(0.f, sim.player.bounty - 90.f);
    news(sim, byPlayer ? text + " The watch lets the matter rest." : text, byPlayer);
    if (here) a.spell = Agent::Free;
    if (killed) slain();
    return fell(b, m);
  }
  b.name = a.name;  // a wedding may change it
  const bool dark = hour >= 21 || hour < 5;
  const bool out = dark && (!wolf || fullMoon((m - 6 * 60) / kDay));
  if (out && !b.present) {
    if (a.inCombat || a.chatUntil > m) return;
    const bool in = a.room >= 0 && a.locBuilding >= 0;
    const Building* h = in ? &sim.world.buildings[(size_t)a.locBuilding] : nullptr;
    b.f.pos = h ? Vec2{h->doorX, h->doorY} : Vec2{a.x, a.y};
    b.f.floor = 0;
    b.f.health = 100.f;
    b.f.phase = PH_idle;
    b.present = true;
    b.deed = DD_prowl;
    b.until = 0;
    b.near = false;
    a.moving = false;
    a.path.clear();
    a.travelPhase = 0, a.travelDest = -1;
    a.spell = Agent::Away;
    return;
  }
  if (!out) {
    if (b.present) {
      b.present = b.near = false;
      b.target = kNobody;
      sim.entomb(a);
      a.health = std::max(20.f, b.f.health);
      if (wolf) a.spell = Agent::Free;  // wakes with a headache and mud on the sheets
    } else if (!wolf && a.spell == Agent::Free && !a.inCombat) {
      sim.entomb(a);
    }
    if (!wolf) a.hunger = a.thirst = a.fatigue = 10.f;
    return;
  }
  // ---- out
  a.hunger = std::max(0.f, a.hunger - 0.2f);
  if (m >= b.until) {
    b.until = m + rng_.irange(15, 40);
    if (wolf) b.goal = s.center + polar(s.radius * rng_.range(1.0f, 1.5f), rng_.range(-kPi, kPi));
    else if (!s.streets.empty()) b.goal = s.streets[rng_.next() % s.streets.size()].p;
    if (!dry(sim.world, b.goal)) b.goal = b.f.pos;
  }
  if (b.near || !rng_.chance(wolf ? 0.0016f : 0.0020f)) return;
  std::string victim;
  const bool dead = hurtSomebody(sim, a.settlement, b.f.pos, s.radius * 1.2f, wolf ? 0.35f : 0.06f, b.race, &victim);
  if (victim.empty()) return;
  if (wolf) news(sim, util::fmt("%s was %s by some beast at %s, under the full moon.", victim.c_str(), dead ? "torn to pieces" : "mauled", s.name.c_str()));
  else news(sim, dead ? util::fmt("They found %s in %s without a drop of blood.", victim.c_str(), s.name.c_str())
                      : util::fmt("%s of %s woke pale as wax, with two little wounds on the neck.", victim.c_str(), s.name.c_str()));
}

// Neighbours in the hills who never liked each other find something to quarrel about. Enough of it brings war.
void Realm::borderQuarrels(Sim& sim, int32_t m) {
  static const char* about[] = {"a stolen goat", "a shifted border stone", "a caravan that came back empty", "an old song about somebody's grandmother"};
  for (size_t i = 0; i < bands_.size(); ++i)
    for (size_t j = i + 1; j < bands_.size(); ++j) {
      const Band &a = bands_[i], &b = bands_[j];
      const uint8_t fa = breed(a.race).folk, fb = breed(b.race).folk;
      if (fa == FK_none || fb == FK_none || fa == fb || dist(a.home, b.home) > kQuarrelWay || !living(a) || !living(b)) continue;
      if (sim.diplomacy.atWar(fa, fb) || sim.diplomacy.grudge(fa, fb) < 25.f || !rng_.chance(0.06f)) continue;
      sim.diplomacy.wrong({m, fa, fb, -1, 0, util::fmt("%s and %s fell out over %s.", a.name.c_str(), b.name.c_str(), about[rng_.next() % 4])}, 14.f);
    }
}

void Realm::daily(Sim& sim, int32_t m) {
  for (Tiding& t : sim.diplomacy.takeTidings()) news(sim, t.text, t.text.find("humans") != std::string::npos);
  borderQuarrels(sim, m);
  for (Band& b : bands_) {
    const Breed& k = breed(b.race);
    const int n = living(b);
    if (k.folk != FK_none) {
      // hunting, herding and gathering do not quite feed a camp: the rest is bought or taken
      b.food += (float)n * (b.race == RC_goblin ? 0.72f : (b.race == RC_orc ? 0.80f : 0.45f));
      b.food = std::min(b.food, (float)b.count * 20.f);
      for (auto& [res, units] : makes_[b.race]) b.goods[(size_t)res] = std::min(b.goods[(size_t)res] + units * (float)n, units * 12.f * (float)b.count);
      if (const int stone = sim.econ.index("stone"); stoneTown(sim, b) >= 0)  // they quarry it when somebody will pay for it
        b.goods[(size_t)stone] = std::min(b.goods[(size_t)stone] + kStoneDay * (float)n, kStoneDay * 6.f * (float)b.count);
    }
    for (int i = b.first; i < b.first + b.count; ++i) {
      Being& x = beings_[(size_t)i];
      if (x.alive()) {
        if (k.folk != FK_none && b.food < 0.5f) x.f.health = std::max(20.f, x.f.health - 5.f);
        continue;
      }
      if (m - x.died < kMourning * (n ? 1 : 2) || dist(b.home, sim.player.pos) < kNear) continue;
      if (x.agent >= 0 || k.sleepFrom == 24) {  // the curse finds somebody else
        chooseCursed(sim, x.race, x);
        continue;
      }
      if (k.folk != FK_none && b.food < 2.f * (float)n) continue;
      x.f.health = 100.f, x.f.phase = PH_idle, x.f.t = 0;
      x.f.pos = x.goal = x.spot;
      x.deed = DD_rest, x.until = 0;
      x.near = x.fleeing = false;
      x.seed = (uint32_t)rng_.next();
    }
    if (!n || b.home.x == 0.f) continue;
    if (b.race == RC_unicorn) {  // they come to the bedsides of the sick
      int town = -1;
      float bd = 6000.f;
      for (const Settlement& s : sim.world.settlements)
        if (dist(s.center, b.home) < bd) bd = dist(s.center, b.home), town = s.id;
      if (town < 0) continue;
      int cures = n;
      const size_t N = sim.agents.size(), from = rng_.next() % N;
      for (size_t i = 0; i < N && cures; ++i) {
        Agent& a = sim.agents[(from + i) % N];
        if (!a.alive || a.settlement != town || a.health > 60.f) continue;
        a.health = std::min(100.f, a.health + 40.f);
        --cures, ++tally_.healed;
        if (rng_.chance(0.15f)) news(sim, util::fmt("%s of %s was at death's door, and a white horse stood at the window. Now look at them!", a.name.c_str(), sim.world.settlements[(size_t)town].name.c_str()));
      }
    }
    if (b.race == RC_treant) {  // whoever fells, digs or hunts in a grove is told to do it elsewhere
      int moved = 0;
      for (Agent& a : sim.agents) {
        if (!a.alive || a.workAt != AT_forest || a.workB >= 0 || dist(a.pitch, b.home) > kGrove) continue;
        const Vec2 off = a.pitch - b.home;
        const float along = std::atan2(off.y, off.x);
        for (int t = 0; t < 14; ++t) {
          const Vec2 p = b.home + polar(kGrove + 6.f + 6.f * (float)t, along + ((t & 1) ? 0.25f : -0.25f) * (float)t);
          if (!dry(sim.world, p) || sim.world.blocked(p.x, p.y, 1.f) || (t < 10 && sim.world.biomeAt(p.x, p.y) != B_Forest)) continue;
          a.pitch = p;
          ++moved;
          break;
        }
      }
      tally_.woodcuttersMoved += moved;
      if (moved) news(sim, util::fmt("The trees of %s walk. They sent %d people out of their grove, and nobody argued.", b.name.c_str(), moved));
    }
  }
}

void Realm::minute(Sim& sim, int32_t m) {
  const int hour = (m / 60) % 24;
  if (m % kDay == 5 * 60) daily(sim, m);
  if (m % 60 == 0 && (hour == 7 || hour == 20))
    for (size_t i = 0; i < bands_.size(); ++i)
      if (breed(bands_[i].race).folk != FK_none && bands_[i].party.kind == Party::None) planParty(sim, (int)i, m, hour);
  if (m % kDay == 21 * 60 && fullMoon((m - 6 * 60) / kDay)) news_.push_back("A full moon rises.");
  for (size_t i = 0; i < bands_.size(); ++i)
    if (bands_[i].party.kind != Party::None) runParty(sim, (int)i, m);

  for (Being& b : beings_) {
    if (!b.alive()) continue;
    if (b.agent >= 0) nightLife(sim, b, m, hour);
    else if (!b.inParty) campLife(sim, b, m, hour);
    if (b.near || !b.present || !b.alive()) continue;
    // on a journey, out of the player's sight
    const float d = dist(b.f.pos, b.goal);
    if (d <= kPace) b.f.pos = b.goal;
    else b.f.pos = b.f.pos + (b.goal - b.f.pos) * (kPace / d);
    // nothing evil goes through a grove unpunished
    if (b.inParty && breed(b.race).evil && rng_.chance(0.25f)) {
      for (const Band& g : bands_)
        if (g.race == RC_treant && dist(g.home, b.f.pos) < 90.f && living(g) && rng_.chance(0.3f)) {
          news(sim, util::fmt("The trees of %s have killed %s %s.", g.name.c_str(), b.race == RC_orc ? "an" : "a", breed(b.race).name));
          fell(b, m);
          break;
        }
    }
  }
}

void Realm::live(Sim& sim) {
  // after a jump in time the last three days are enough
  minuteNow_ = std::max(minuteNow_, sim.minute() - 3 * kDay);
  if (minuteNow_ > sim.minute()) minuteNow_ = sim.minute();
  while (minuteNow_ < sim.minute()) minute(sim, ++minuteNow_);
}

}  // namespace myth
