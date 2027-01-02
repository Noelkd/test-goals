#include "sim/livestock.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
// GUESS: herds and yields are first guesses that feed the island about as well as before there were animals.
const StockDef kStock[SK_COUNT] = {
    {"cattle", "a cow", "cattle", "cow", "bull", "calf", 9, 0.92f, 8.f, 0.55f, 0.f},
    {"sheep", "a sheep", "sheep", "ewe", "ram", "lamb", 22, 1.45f, 2.f, 0.f, 3.5f},
    {"goats", "a goat", "goats", "nanny goat", "billy goat", "kid", 15, 1.5f, 2.f, 0.48f, 0.f},
    {"horses", "a horse", "horses", "mare", "stallion", "foal", 10, 0.8f, 0.f, 0.f, 0.f},  // sold to dealers (sim/stables.h), never to a butcher
};
constexpr int kBirthDays = 20;      // the first of the year: March and April
constexpr int kOld = 720;           // days after which a female is sold with the others
constexpr int kShearFrom = 30, kShearDays = 20;  // June and July
constexpr float kDroverShare = 0.09f;  // of the price
constexpr float kPaid = 0.95f;      // of the market's price, as between other makers
constexpr float kFoodCoin = 3.f;    // never spent on beasts
constexpr float kReorderDays = 1.5f, kOrderDays = 6.f;  // of work for a butcher
constexpr int kFirstDrive = 6, kLastDrive = 15;  // o'clock
constexpr int kLate = 240;          // minutes after which a drive is taken as arrived
constexpr uint32_t kVealOneIn = 3;  // bull calves that are sold young
constexpr int kVealFrom = 20, kVealDays = 85;  // at an age of so many days, some sooner and some later: vellum all through the year
constexpr float kVealUnits = 3.f;   // of livestock in a calf
constexpr float kNextDoor = 1500.f; // metres between two farms, for a bull to be led over

uint64_t mix(uint32_t id, int a, int b) { return hash64((uint64_t)id * 2654435761u + (uint64_t)a * 7919u + (uint64_t)b * 104729u); }
float roll(uint32_t id, int a, int b) { return (float)(mix(id, a, b) >> 40) / 16777216.f; }
}  // namespace

const StockDef& stock(uint8_t kind) { return kStock[kind < SK_COUNT ? kind : 0]; }

std::string describe(uint8_t kind, const std::vector<Beast>& beasts, int day) {
  const int young = (int)std::count_if(beasts.begin(), beasts.end(), [&](const Beast& b) { return day - b.born < Livestock::kGrown; }), old = (int)beasts.size() - young;
  const std::string calves = young == 1 ? std::string("a ") + stock(kind).young : std::to_string(young) + (kind == SK_horses ? " foals" : " calves");
  return young == 0 ? countBeasts(kind, old) : old == 0 ? calves : countBeasts(kind, old) + " and " + calves;
}

std::string countBeasts(uint8_t kind, int n) { return n == 1 ? stock(kind).one : std::to_string(n) + " " + stock(kind).many; }

int Livestock::daysToSpread(int dayOfYear) {
  const int next = Livestock::kGrown + kBirthDays / 2;  // most of this spring's young are grown by then
  const int d = next % Sim::kDaysPerYear - dayOfYear;
  return d > 0 ? d : d + Sim::kDaysPerYear;
}

int Livestock::vealAge(const Herd& h, const Beast& b) {
  if (h.kind != SK_cattle || !b.male || mix(b.id, 8, 1) % kVealOneIn) return 0;
  return kVealFrom + (int)(mix(b.id, 9, 1) % kVealDays);
}

bool Livestock::veal(const Herd& h, const Beast& b, int day) const {
  const int at = vealAge(h, b);
  return at > 0 && !grown(b, day) && ageOf(b, day) >= at;
}

Livestock::Skin Livestock::skinOf(const Economy& e, uint8_t kind, bool grown) {
  if (kind == SK_cattle) return grown ? Skin{e.hides, 3.5f} : Skin{e.calfskins, 1.5f};
  return kind == SK_horses ? Skin{e.hides, grown ? 3.5f : 1.5f} : Skin{e.skins, grown ? 1.1f : 0.5f};
}

float Livestock::unitsOf(uint8_t kind, const Beast& b, int day) const { return grown(b, day) ? stock(kind).units : kVealUnits; }

int Livestock::forSale(const Herd& h, int day) const {
  return (int)std::count_if(h.beasts.begin(), h.beasts.end(), [&](const Beast& b) { return !b.keep && grown(b, day); });
}

const Herd* Livestock::herdOf(const Sim& sim, const Agent& a) const {
  if (sim.jobs.occ(a.occ).herd == SK_none) return nullptr;
  for (auto& h : herds)
    if (h.keeper == (int)a.id && h.keeperWas == a.person) return &h;
  return nullptr;
}

const Drive* Livestock::driveOf(const Agent& a) const {
  if (a.fetching)
    for (auto& d : drives)
      if (d.driver == (int)a.id) return &d;
  return nullptr;
}

std::vector<int> Livestock::heads() const {
  std::vector<int> n(SK_COUNT, 0);
  for (auto& h : herds) n[h.kind] += (int)h.beasts.size();
  for (auto& h : wild) n[h.kind] += (int)h.beasts.size();
  for (auto& d : drives) n[d.kind] += (int)d.beasts.size();
  return n;
}

int Livestock::headsOf(int town, uint8_t kind) const {
  int n = 0;
  for (auto& h : herds)
    if (h.town == town && h.kind == kind) n += (int)h.beasts.size();
  return n;
}

Beast Livestock::add(int32_t born, bool male, bool keep) {
  Beast b;
  b.id = ++last_, b.born = born, b.male = male, b.keep = keep;
  b.coat = (uint8_t)(mix(b.id, 1, 1) % 4);
  return b;
}

void Livestock::found(Sim& sim) {
  herds.clear(), wild.clear(), drives.clear();
  last_ = lastHerd_ = 0, died = siresFetched = 0;
  if (sim.econ.livestock < 0) return;
  const int doy = sim.dayOfYear(), year0 = sim.day() - doy, Y = Sim::kDaysPerYear;
  for (Agent& a : sim.agents) {
    const uint8_t kind = sim.jobs.occ(a.occ).herd;
    if (!a.alive || kind == SK_none) continue;
    const StockDef& def = stock(kind);
    Herd h;
    h.id = ++lastHerd_, h.kind = kind, h.town = a.settlement, h.farm = a.workB >= 0 ? a.workB : a.homeB;
    h.keeper = (int)a.id, h.keeperWas = a.person;
    auto spring = [&](int yearsAgo) { return year0 - yearsAgo * Y + (int)(mix(last_ + 1, yearsAgo, 7) % kBirthDays); };
    for (int k = 0; k < def.breeders; ++k) h.beasts.push_back(add(spring(1 + (k * 5) / def.breeders), false, true));
    h.beasts.push_back(add(spring(3), true, true));
    // this spring's young, and what is left of last year's
    const float litter = def.young_ * (float)def.breeders, born = std::min(1.f, (float)doy / kBirthDays);
    const int young = (int)(litter * born + roll(h.id, 1, 0)), rest = (int)(litter * (float)daysToSpread(doy) / (float)Y + roll(h.id, 2, 0));
    for (int k = 0; k < young; ++k) h.beasts.push_back(add(year0 + (int)((float)k / (float)young * born * kBirthDays), k & 1, false));
    for (int k = 0; k < rest; ++k) h.beasts.push_back(add(spring(1), k & 1, false));
    h.beasts.erase(std::remove_if(h.beasts.begin(), h.beasts.end(), [&](const Beast& b) { return veal(h, b, sim.day()); }), h.beasts.end());  // sold by now
    h.due = 2.f * roll(h.id, 3, 0);
    // the fleeces of this summer that are not sold yet
    if (def.wool > 0 && sim.econ.index("wool") >= 0) Sim::stow(a, sim.econ.index("wool"), def.wool * (float)def.breeders * 0.6f);
    h.milkers = def.milk > 0 ? def.breeders : 0;
    h.milk = h.fresh = def.milk * (float)h.milkers;
    herds.push_back(std::move(h));
  }
}

// Every herd gets somebody to look after it, and every keeper a herd.
void Livestock::assign(Sim& sim) {
  std::vector<char> has(sim.agents.size(), 0);
  for (Herd& h : herds) {
    if (h.keeper < 0) continue;
    const Agent& a = sim.agents[(size_t)h.keeper];
    if (!a.alive || a.person != h.keeperWas || sim.jobs.occ(a.occ).herd != h.kind || a.settlement != h.town) h.keeper = -1;
    else has[a.id] = 1;
  }
  auto take = [&](Herd& h, Agent& a) {
    h.keeper = (int)a.id, h.keeperWas = a.person, has[a.id] = 1;
  };
  for (Agent& a : sim.agents) {
    const uint8_t kind = sim.jobs.occ(a.occ).herd;
    if (!a.alive || kind == SK_none || has[a.id]) continue;
    Herd* free = nullptr;
    for (Herd& h : herds)
      if (h.keeper < 0 && h.kind == kind && h.town == a.settlement && (!free || h.farm == a.workB)) free = &h;
    if (free) take(*free, a);
  }
  const int farmer = sim.jobs.occIndex("farmer");
  for (Herd& h : herds) {  // one of the farm's hands steps in, or else a neighbour
    if (h.keeper >= 0) continue;
    int trade = -1;
    for (int o = 0; o < sim.jobs.occCount(); ++o)
      if (sim.jobs.occ(o).herd == h.kind) trade = o;
    Agent* best = nullptr;
    auto worth = [&](const Agent& a) { return (a.workB == h.farm ? 0 : 100) + (int)a.rank; };
    for (Agent& a : sim.agents)
      if (a.alive && a.occ == farmer && a.settlement == h.town && a.travelPhase == 0 && !a.spell && !a.fetching && (!best || worth(a) < worth(*best))) best = &a;
    if (trade >= 0 && best && sim.changeTrade(*best, trade)) take(h, *best);
  }
  for (Agent& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).herd != SK_none && !has[a.id] && farmer >= 0) sim.changeTrade(a, farmer);
}

// Without a grown male, their own or one from a farm near by, there are no young.
bool Livestock::sired(const Sim& sim, const Herd& h) const {
  const int day = sim.day();
  const bool tame = h.farm >= 0;
  auto has = [&](const Herd& o) { return std::any_of(o.beasts.begin(), o.beasts.end(), [&](const Beast& b) { return b.male && (b.keep || !tame) && grown(b, day); }); };
  if (has(h)) return true;
  if (!tame) return false;
  const Building& at = sim.world.buildings[(size_t)h.farm];
  return std::any_of(herds.begin(), herds.end(), [&](const Herd& o) {
    if (o.id == h.id || o.kind != h.kind || o.farm < 0 || o.keeper < 0 || !has(o)) return false;
    const Building& b = sim.world.buildings[(size_t)o.farm];
    return dist2({at.x, at.y}, {b.x, b.y}) < kNextDoor * kNextDoor;
  });
}

// The nearest herd that has a male to spare sells it, or takes a grown female for it when the keeper has not the coin.
void Livestock::fetchSire(Sim& sim, Herd& h) {
  if (h.farm < 0 || h.keeper < 0) return;
  const int day = sim.day();
  const Building& at = sim.world.buildings[(size_t)h.farm];
  auto spare = [&](const Beast& b, bool male) { return b.male == male && !b.keep && grown(b, day) && ageOf(b, day) <= kOld; };
  Herd* from = nullptr;
  float best = 1e30f;
  for (Herd& o : herds) {
    if (o.id == h.id || o.kind != h.kind || o.farm < 0 || o.keeper < 0) continue;
    if (std::none_of(o.beasts.begin(), o.beasts.end(), [&](const Beast& b) { return spare(b, true); })) continue;
    const Building& b = sim.world.buildings[(size_t)o.farm];
    if (const float d = dist2({at.x, at.y}, {b.x, b.y}); d < best) best = d, from = &o;
  }
  if (!from) return;
  const auto male = std::find_if(from->beasts.begin(), from->beasts.end(), [&](const Beast& b) { return spare(b, true); });
  const auto female = std::find_if(h.beasts.begin(), h.beasts.end(), [&](const Beast& b) { return spare(b, false); });
  Agent &buyer = sim.agents[(size_t)h.keeper], &seller = sim.agents[(size_t)from->keeper];
  const bool horse = h.kind == SK_horses && sim.econ.horses >= 0;
  const float price = kPaid * (horse ? sim.priceOf(h.town, sim.econ.horses) : stock(h.kind).units * sim.priceOf(h.town, sim.econ.livestock));
  Beast b = *male;
  if (buyer.coin >= price + kFoodCoin) {
    buyer.coin -= price, buyer.earned -= price, seller.coin += price, seller.earned += price;
    sim.sales.sold(sim, (int)seller.id, from->farm, horse ? sim.econ.horses : sim.econ.livestock, horse ? 1.f : stock(h.kind).units, price, Sales::Someone, buyer.person);
    from->beasts.erase(male);
  } else if (female != h.beasts.end()) {
    std::swap(*male, *female);
    h.beasts.erase(female);
  } else {
    return;
  }
  b.keep = true, h.beasts.push_back(b), ++siresFetched;
}

// Open country, out of the way of people.
static bool lonely(const World& w, Vec2 p) {
  const float size = w.worldSizeMeters();
  if (p.x < 100.f || p.y < 100.f || p.x > size - 100.f || p.y > size - 100.f) return false;
  if (w.surfaceAt(p.x, p.y) < 1.5f || w.isWaterCell(w.toCell(p.x), w.toCell(p.y)) || w.blocked(p.x, p.y, 8.f) || w.buildingAt(p.x, p.y, 60.f) >= 0) return false;
  for (const Settlement* s : w.places())
    if (dist(s->center, p) < s->radius + 200.f) return false;
  for (float a = 0.f; a < 6.f; a += 1.5708f)
    if (std::fabs(w.surfaceAt(p.x + std::cos(a) * 15.f, p.y + std::sin(a) * 15.f) - w.surfaceAt(p.x, p.y)) > 6.f) return false;
  return true;
}

// Beasts that nobody has looked after for some nights are off into open country, and those that are there already live as they can.
void Livestock::goWild(Sim& sim) {
  const int day = sim.day(), doy = sim.dayOfYear(), year = day / Sim::kDaysPerYear + 1;
  for (Herd& h : wild) {
    const StockDef& def = stock(h.kind);
    std::vector<Beast> born;
    if (doy < kBirthDays && (float)h.beasts.size() < 1.5f * (float)def.breeders && sired(sim, h))
      for (const Beast& b : h.beasts)
        if (!b.male && grown(b, day) && (int)(mix(b.id, year, 3) % kBirthDays) == doy && roll(b.id, year, 4) < 0.5f * def.young_) born.push_back(add(day, mix(b.id, year, 5) & 1, false));
    h.beasts.erase(std::remove_if(h.beasts.begin(), h.beasts.end(), [&](const Beast& b) { return roll(b.id, day, 6) < 0.002f; }), h.beasts.end());
    h.beasts.insert(h.beasts.end(), born.begin(), born.end());
    const float a = 6.2832f * roll(h.id, day, 8);
    if (const Vec2 to = h.roams + Vec2{std::cos(a), std::sin(a)} * (60.f + 140.f * roll(h.id, day, 9)); lonely(sim.world, to)) h.roams = to;
  }
  wild.erase(std::remove_if(wild.begin(), wild.end(), [](const Herd& h) { return h.beasts.empty(); }), wild.end());
  for (size_t i = 0; i < herds.size();) {
    Herd& h = herds[i];
    h.alone = h.keeper < 0 ? h.alone + 1 : 0;
    ++i;
    if (h.alone < kGoesWild || h.farm < 0 || h.beasts.empty()) continue;
    const Building& f = sim.world.buildings[(size_t)h.farm];
    Vec2 to;
    bool found = false;
    for (float d = 350.f; d < 3000.f && !found; d += 150.f)
      for (uint32_t k = 0; k < 12 && !found; ++k) {
        const float a = 0.5236f * (float)k + 6.2832f * roll(h.id, 1, 10);
        to = Vec2{f.x, f.y} + Vec2{std::cos(a), std::sin(a)} * d, found = lonely(sim.world, to);
      }
    if (!found) continue;
    h.roams = to, h.farm = -1, h.due = h.milk = h.fresh = 0, h.milkers = 0;
    const std::string text = util::fmt("Nobody looked after a herd of %s near %s, and they have gone wild.", stock(h.kind).many, sim.world.settlements[(size_t)h.town].name.c_str());
    sim.logEvent(1, text);
    sim.tidings.push_back(text);
    if (sim.tidings.size() > 24) sim.tidings.erase(sim.tidings.begin());
    wild.push_back(std::move(h));
    herds.erase(herds.begin() + (std::ptrdiff_t)--i);
  }
}

void Livestock::night(Sim& sim) {
  if (sim.econ.livestock < 0) return;
  assign(sim);
  goWild(sim);
  const int day = sim.day(), doy = sim.dayOfYear(), year = day / Sim::kDaysPerYear + 1;
  const int wool = sim.econ.index("wool");
  for (Herd& h : herds) {
    const StockDef& def = stock(h.kind);
    Settlement& town = sim.world.settlements[(size_t)h.town];
    Agent* keeper = h.keeper >= 0 ? &sim.agents[(size_t)h.keeper] : nullptr;
    if (keeper && keeper->workB >= 0) h.farm = keeper->workB;
    const float today = keeper ? std::min(1.f, keeper->offered / 0.7f) : 0.f;  // the part of the day they had time, and hay
    h.care += (today - h.care) * 0.1f;
    // ---- what it gives
    int breeders = 0, sires = 0, grownUp = 0, shorn = 0;
    for (const Beast& b : h.beasts) {
      const bool big = grown(b, day);
      grownUp += big;
      if (b.keep) ++(b.male ? sires : breeders);
      shorn += big && doy >= kShearFrom && doy < kShearFrom + kShearDays && (int)(b.id % kShearDays) == doy - kShearFrom;
    }
    auto give = [&](int res, float q) {
      if (!keeper || res < 0 || q <= 0) return;
      Sim::stow(*keeper, res, q);
      town.supplyToday[(size_t)res] += q;
    };
    // the milk waits for the dairymaids in the morning; what they did not come for today is lost
    sim.dairy.yesterday.spilt += h.milk, sim.dairy.all.spilt += h.milk;
    h.milkers = def.milk > 0 ? breeders : 0;
    h.milk = h.fresh = def.milk * (float)h.milkers * (0.3f + 0.7f * today);
    give(wool, def.wool * (float)shorn * (0.6f + 0.4f * h.care));
    // ---- births in spring, and now and then a loss
    const int most = (int)((float)def.breeders * (1.f + 2.2f * def.young_));
    std::vector<Beast> born;
    if (doy < kBirthDays && sired(sim, h))
      for (const Beast& b : h.beasts) {
        if (b.male || !b.keep || !grown(b, day) || (int)(mix(b.id, year, 3) % kBirthDays) != doy) continue;
        const float expect = (int)h.beasts.size() > most ? 0.f : def.young_ * (0.5f + 0.5f * std::min(1.f, h.care / 0.85f));
        int n = (int)expect;
        n += roll(b.id, year, 4) < expect - (float)n;
        for (int k = 0; k < n; ++k) born.push_back(add(day, mix(b.id, year, 5 + k) & 1, false));
      }
    h.beasts.erase(std::remove_if(h.beasts.begin(), h.beasts.end(), [&](const Beast& b) {
      if (roll(b.id, day, 6) >= (h.kind == SK_horses && ageOf(b, day) > Stables::kOld ? 0.008f : h.care < 0.3f ? 0.002f : 0.0003f)) return false;
      ++died;  // nobody eats what died of an illness, but the keeper skins it
      const Skin s = skinOf(sim.econ, h.kind, grown(b, day));
      give(s.res, s.qty);
      return true;
    }), h.beasts.end());
    h.beasts.insert(h.beasts.end(), born.begin(), born.end());
    // ---- who is kept for breeding: old ones make way for the young
    breeders = sires = 0;
    for (Beast& b : h.beasts) {
      if (b.keep && ageOf(b, day) > kOld + (int)(b.id % 120u)) b.keep = false;
      if (b.keep) ++(b.male ? sires : breeders);
    }
    for (Beast& b : h.beasts) {
      int& have = b.male ? sires : breeders;
      if (!b.keep && grown(b, day) && ageOf(b, day) <= kOld && have < (b.male ? 1 : def.breeders)) b.keep = true, ++have;
    }
    if (sires == 0) fetchSire(sim, h);
    // ---- how many may go: the rest have to last until the next are grown
    const int sale = forSale(h, day);
    const float price = town.priceMul[(size_t)(h.kind == SK_horses && sim.econ.horses >= 0 ? sim.econ.horses : sim.econ.livestock)];
    h.due = std::min((float)sale, h.due + (float)sale / (float)daysToSpread(doy) * std::clamp(price, 0.6f, 2.f));
  }
}

Vec2 Sim::placeOfHerd(const Herd& h, bool* yard) const {
  const Agent* k = h.keeper >= 0 ? &agents[(size_t)h.keeper] : nullptr;
  const bool out = k && k->alive && k->person == h.keeperWas && k->afield && !k->inYard;
  if (yard) *yard = !out;
  if (out) return world.cellCenter(world.toCell(k->pitch.x), world.toCell(k->pitch.y));
  if (h.farm < 0) {
    if (yard) *yard = h.roams.x <= 0.f;
    return h.roams;
  }
  const Building& b = world.buildings[(size_t)h.farm];
  // the sides of the house that have room; the herds of one farm take different ones, away from other kinds next door
  size_t before = 0;
  std::vector<Vec2> next;
  for (const Herd& o : livestock.herds) {
    if (o.farm == h.farm) before += o.id < h.id;
    else if (o.farm >= 0 && o.kind != h.kind)
      if (const Building& n = world.buildings[(size_t)o.farm]; dist2({n.x, n.y}, {b.x, b.y}) < 80.f * 80.f) next.push_back({n.x, n.y});
  }
  static constexpr float kSide[4][2] = {{0, -1}, {1, 0}, {-1, 0}, {0, 1}};
  Vec2 room[4];
  size_t sides = 0;
  for (const bool near : {false, true})
    for (uint32_t i = 0; i < 4; ++i) {
      const float* s = kSide[(i + (uint32_t)h.farm) % 4];
      const Vec2 p = b.toWorld(s[0] * (b.w * 0.5f + 12.f), s[1] * (b.d * 0.5f + 12.f));
      if (std::any_of(next.begin(), next.end(), [&](Vec2 n) { return dist2(n, p) < 40.f * 40.f; }) != near) continue;
      if (world.blocked(p.x, p.y, 5.f) || world.isWaterCell(world.toCell(p.x), world.toCell(p.y))) continue;
      room[sides++] = p;
      if (sides > before) return p;
    }
  return sides ? room[before % sides] : b.toWorld(0, -b.d * 0.5f - 12.f);
}

// ============================================================ to the butcher

// Butchers who run short put their coin together for a beast, and somebody goes to fetch it.
void Sim::placeDrives(int32_t m) {
  const int h = (m / 60) % 24, res = econ.livestock, drover = jobs.occIndex("drover");
  if (res < 0 || h < kFirstDrive || h > kLastDrive) return;
  std::map<int, std::vector<Agent*>> shops;  // by building, in order
  std::vector<std::vector<Agent*>> drovers(world.settlements.size());
  std::vector<char> waiting(agents.size(), 0);
  for (auto& d : livestock.drives)
    for (auto& s : d.shares) waiting[(size_t)s.buyer] = 1;
  auto needOf = [&](const Agent& a) {
    for (auto& i : jobs.occ(a.occ).inputs)
      if (i.res == res) return i.qty;
    return 0.f;
  };
  for (Agent& a : agents) {
    if (!a.alive || a.spell || feuds.prisoner(a)) continue;
    if (a.occ == drover && freeToFetch(a, m)) drovers[a.settlement].push_back(&a);
    if (needOf(a) > 0 && !waiting[a.id] && a.storeB >= 0 && inShift(a, h)) shops[a.storeB].push_back(&a);
  }
  const int today = day();
  auto calves = [&](const Herd& k) { return std::any_of(k.beasts.begin(), k.beasts.end(), [&](const Beast& b) { return livestock.veal(k, b, today); }); };
  auto smallest = [&](const Herd& k) { return k.kind == SK_cattle && calves(k) ? kVealUnits : k.due >= 1.f ? stock(k.kind).units : 1e9f; };  // that it sells now
  std::vector<std::vector<size_t>> sellers(world.settlements.size());
  for (size_t i = 0; i < livestock.herds.size(); ++i)
    if (const Herd& k = livestock.herds[i]; k.kind != SK_horses && k.farm >= 0 && k.keeper >= 0 && smallest(k) < 1e9f) sellers[(size_t)k.town].push_back(i);
  for (auto& [shop, crew] : shops) {
    const int sid = crew[0]->settlement;
    Settlement& town = world.settlements[(size_t)sid];
    const float price = priceOf(sid, res) * kPaid, each = price * (1.f + kDroverShare);
    std::vector<float> wants;
    float all = 0;
    bool low = false;
    for (Agent* a : crew) {
      const float day = needOf(*a), have = stored(*a, res);
      low |= have < day * kReorderDays;
      const float want = std::max(0.f, day * kOrderDays - have);
      // a beast costs more than most have in their purse: the stallkeepers advance it, and are paid back out of the meat
      if (const float lack = want * each - (a->coin - kFoodCoin); low && lack > 0 && want > 0) {
        const float slate = (float)std::min<double>({(double)lack, (double)(day * kOrderDays * each - a->slate), std::max(0.0, town.marketCoin) * 0.05});
        if (slate > 0) town.marketCoin -= slate, a->coin += slate, a->slate += slate;
      }
      wants.push_back(std::min(want, std::max(0.f, (a->coin - kFoodCoin) / each)));
      all += wants.back();
    }
    if (!low) continue;
    // what is left from a butcher who gave up is on the stalls
    if (float& shelf = town.marketStock[(size_t)res]; shelf > 0.05f && all > 0) {
      const float q = std::min(shelf, all);
      for (size_t i = 0; i < crew.size(); ++i) {
        const float part = q * wants[i] / all;
        crew[i]->coin -= part * price, crew[i]->earned -= part * price;
        town.marketCoin += part * price;
        stow(*crew[i], res, part);
      }
      shelf -= q;
      continue;
    }
    // One of the crew asks for all of them, so only a shop where nobody is on terms with the keeper or the drover is refused.
    auto refused = [&](PersonId who) {
      for (const Agent* a : crew)
        if (!grudges.bears(who, a->person)) return false;
      return grudges.refuses(who, crew[0]->person, Grudges::Beasts);
    };
    // the nearest herd that has something of the right size; a cow where there are mouths enough for it
    Herd* from = nullptr;
    float bestD = 1e30f;
    const Building& b = world.buildings[(size_t)shop];
    for (size_t i : sellers[(size_t)sid]) {
      Herd& k = livestock.herds[i];
      const float least = smallest(k);
      if (least > all) continue;
      const Building& f = world.buildings[(size_t)k.farm];
      float d = dist({b.x, b.y}, {f.x, f.y});
      if (stock(k.kind).units * 2.f < all) d += 1500.f;
      if (least == kVealUnits) d -= 1500.f;  // calves will not wait
      if (d < bestD && !refused(agents[(size_t)k.keeper].person)) bestD = d, from = &k;
    }
    if (!from) continue;
    Agent* driver = nullptr;
    const Building& farm = world.buildings[(size_t)from->farm];
    float near = 1e30f;
    for (Agent* a : drovers[(size_t)sid])
      if (const float d = dist2({a->x, a->y}, {farm.x, farm.y}); !a->fetching && d < near && !refused(a->person)) near = d, driver = a;
    const bool hired = driver != nullptr;
    for (size_t i = 0; i < crew.size() && !driver; ++i)
      if (freeToFetch(*crew[i], m)) driver = crew[i];
    if (!driver) continue;
    Drive d;
    d.town = sid, d.driver = (int)driver->id, d.kind = from->kind, d.keeper = from->keeper, d.keeperWas = from->keeperWas;
    d.from = from->farm, d.to = shop, d.placed = m;
    float total = 0;
    for (const bool young : {true, false})
      for (size_t i = 0; i < from->beasts.size() && d.beasts.size() < 6;) {
        const Beast beast = from->beasts[i];
        const float units = livestock.unitsOf(from->kind, beast, today);
        if (total + units > all || (young ? !livestock.veal(*from, beast, today) : beast.keep || !livestock.grown(beast, today) || from->due < 1.f)) {
          ++i;
          continue;
        }
        d.beasts.push_back(beast), total += units;
        from->beasts.erase(from->beasts.begin() + (std::ptrdiff_t)i);
        if (!young) from->due -= 1.f;
      }
    if (d.beasts.empty()) {
      from->due = 0;
      continue;
    }
    d.coin = total * price, d.fee = hired ? d.coin * kDroverShare : 0.f;
    for (size_t i = 0; i < crew.size(); ++i) {
      if (wants[i] <= 0) continue;
      const float part = wants[i] / all, pays = part * (d.coin + d.fee);
      crew[i]->coin -= pays, crew[i]->earned -= pays;
      d.shares.push_back({(int)crew[i]->id, crew[i]->person, part * total});
    }
    town.supplyToday[(size_t)res] += total;
    driver->fetching = true;
    livestock.drives.push_back(std::move(d));
  }
}

namespace {
void payKeeper(Sim& sim, Drive& d) {
  d.picked = true;
  Agent& k = sim.agents[(size_t)d.keeper];
  float all = 0;
  for (const Drive::Share& s : d.shares) all += s.units;
  if (!d.stolen && all > 0)
    for (const Drive::Share& s : d.shares) sim.sales.sold(sim, (int)k.id, d.from, d.kind == SK_horses ? sim.econ.horses : sim.econ.livestock, s.units, d.coin * s.units / all, Sales::Someone, s.buyerWas);
  if (k.alive && k.person == d.keeperWas) k.coin += d.coin, k.earned += d.coin;
  else sim.world.settlements[(size_t)d.town].treasury += d.coin;
}
}  // namespace

void Sim::arriveWith(Drive& d) {
  if (!d.picked) payKeeper(*this, d), dayMakerSales_ += d.coin;
  auto home = [&] {
    Agent& r = agents[(size_t)d.driver];
    if (r.moving && r.moveTo == LOC_errand) r.moving = false, r.path.clear(), r.pathIdx = 0, r.loc = LOC_none, r.activity = ACT_idle;
    r.coin += d.fee, r.earned += d.fee;
    if (r.fetching && r.loc == LOC_errand) r.loc = LOC_none, r.activity = ACT_idle;
    r.fetching = false;
  };
  if (d.kind == SK_horses) return stables.bought(*this, d), home();
  // the hides come off at once, and each has the part they paid for
  Settlement& town = world.settlements[(size_t)d.town];
  const int bought = d.placed / kMinutesPerDay;  // what was a calf then is one still, though it is past midnight
  float units = 0, off[3] = {};
  const int kinds[3] = {econ.hides, econ.skins, econ.calfskins};
  for (const Beast& b : d.beasts) {
    units += livestock.unitsOf(d.kind, b, bought);
    const Livestock::Skin skin = Livestock::skinOf(econ, d.kind, livestock.grown(b, bought));
    for (int k = 0; k < 3; ++k)
      if (kinds[k] == skin.res) off[k] += skin.qty;
  }
  for (int k = 0; k < 3; ++k)
    if (kinds[k] >= 0) town.supplyToday[(size_t)kinds[k]] += off[k];
  for (auto& s : d.shares) {
    Agent& b = agents[(size_t)s.buyer];
    bool uses = false;
    for (auto& i : jobs.occ(b.occ).inputs) uses |= i.res == econ.livestock;
    const bool there = b.alive && b.person == s.buyerWas && uses;
    auto give = [&](int res, float q) {
      if (res < 0 || q <= 0.f) return;
      if (there) stow(b, res, q);
      else town.marketStock[(size_t)res] += q;
    };
    give(econ.livestock, s.units);
    for (int k = 0; k < 3; ++k) give(kinds[k], off[k] * s.units / std::max(0.01f, units));
  }
  home();
}

// Every minute: the drover walks out to the farm, and comes back with the beasts.
void Sim::runDrives(int32_t m) {
  for (size_t k = 0; k < livestock.drives.size();) {
    Drive& d = livestock.drives[k];
    Agent& r = agents[(size_t)d.driver];
    bool done = !r.alive || m - d.placed > kLate || m < d.placed;
    if (!done && !r.inCombat && !r.spell && !r.moving) {
      const int at = d.picked ? d.to : d.from;
      if (r.loc == LOC_errand && r.locBuilding == at) {
        if (d.waitUntil == 0) {
          d.waitUntil = m + (d.picked ? 2 : 6);
          for (auto& s : d.shares) {
            if (d.picked) haggle(r, agents[(size_t)s.buyer], d.waitUntil);
            else if (s.buyer == d.driver) haggle(r, agents[(size_t)d.keeper], d.waitUntil);
          }
        }
        if (m >= d.waitUntil) {
          if (d.picked) done = true;
          else payKeeper(*this, d), dayMakerSales_ += d.coin, d.waitUntil = 0;
        }
      } else {
        if (r.loc == LOC_errand) r.loc = LOC_none;
        r.busyUntil = m;
        startMove(r, LOC_errand, at);
      }
    }
    if (done) {
      arriveWith(d);
      livestock.drives.erase(livestock.drives.begin() + (std::ptrdiff_t)k);
    } else {
      ++k;
    }
  }
}

void Sim::settleDrives() {
  for (auto& d : livestock.drives) arriveWith(d);
  livestock.drives.clear();
}
