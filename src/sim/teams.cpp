// What makes the land bear: ploughs and the oxen before them, dung from the herds, and ditches that run.
// The fields themselves, and who does what on which day, are in sim/farming.cpp.
//
// The oxen are real beasts: steers from the cowherds of the town (sim/livestock.h). When one is old its farm gives it back
// to the cowherd, who sells it to the butcher, and takes a young one for a part of the price. A plough comes from the
// market. All the hands of a farm pay for both together.
#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
// GUESS: all of these are first guesses.
constexpr float kHandsToTeam = 10.f;   // on a farm, for each plough and its two oxen
constexpr float kBehind = 4.f;         // hands that one team keeps busy: at the plough, at the heads of the oxen, and breaking clods after them
constexpr float kByHoe = 0.5f;         // of that pace, for whoever has to do it with a hoe
constexpr float kOxHay = 0.1f;         // a day for each in winter, beside the straw
constexpr int kWinter = 80, kGrass = 10;  // days of the year from and until which they stand in the yard
constexpr int kRetires = 600;          // days of age, and up to 120 more
constexpr float kSwap = 0.25f;         // of the price of a steer, for a young one in place of an old one
constexpr float kPaid = 0.95f;         // of the market's price, as between other makers
constexpr float kFoodCoin = 4.f;       // that everybody keeps
constexpr float kDies = 0.0002f;       // any night
constexpr float kStarves = 0.02f;      // and when it has had next to nothing to eat for weeks
constexpr float kWeak = 0.4f;          // of the pace of a team that is well fed, for one that has had nothing for a long time
constexpr float kLoad[SK_COUNT] = {1.f, 0.2f, 0.2f, 1.f};  // cartloads of dung a day from each grown beast in the yard,
constexpr float kPasture = 0.4f;       // and the part of it that can be had when they are out on the grass
constexpr float kRots = 0.01f;         // of a heap, every night
constexpr float kFullyDunged = 60.f;   // loads for what one hand sows
constexpr float kCarts = 6.f;          // loads that one brings out in a day
constexpr float kDungYield = 0.15f;    // more corn from a field that had all it can take; half of that in the second year
constexpr float kDitchYield = 0.05f;   // more winter corn where the water runs off
constexpr float kDitchDays = 3.f;      // of work a year for each hand keep them clear
constexpr float kMends = 2.f;          // days of service that a day of mending gives back

float roll(uint32_t id, int day, int what) { return (float)(hash64((uint64_t)id * 2654435761u + (uint64_t)day * 7919u + (uint64_t)what * 104729u) >> 40) / 16777216.f; }
size_t teamsFor(int hands) { return (size_t)std::max(1L, std::lround((float)hands / kHandsToTeam)); }
bool retires(const Beast& b, int day) { return day - b.born > kRetires + (int)(b.id % 120u); }
}  // namespace

void Sim::startTeams() {
  farmland.tally = Farmland::Tally{};
  for (size_t i = 0; i < farmland.farms.size(); ++i) {
    Farm& f = farmland.farms[i];
    f.oxen.clear(), f.ploughs.clear();
    f.ploughman = -1, f.dung = 0, f.oxCare = 1;
    if (econ.ploughs < 0 || econ.livestock < 0 || f.hands == 0) continue;
    for (size_t k = 0; k < teamsFor(f.hands); ++k) {
      f.ploughs.push_back(0.1f + 0.9f * hashFloat((int)i, (int)k, 9301));
      for (int o = 0; o < 2; ++o) {
        Beast b;
        b.id = livestock.nextId(), b.male = true;
        b.born = day() - Livestock::kGrown - 10 - (int)(roll(b.id, 0, 1) * (float)(kRetires - Livestock::kGrown));
        b.coat = (uint8_t)(roll(b.id, 0, 2) * 4.f);
        f.oxen.push_back(b);
      }
    }
  }
}

void Sim::layDung() {
  const int doy = dayOfYear();
  const float part = doy >= 90 ? 1.f : kPasture;  // the herds are in the yards from December to February
  for (Farm& f : farmland.farms) f.dung *= 1.f - kRots;
  auto lay = [&](Farm& f, float loads) { f.dung += loads, farmland.tally.dung += loads; };
  for (const Herd& h : livestock.herds) {
    const int farm = farmland.farmAt(h.farm);
    if (farm < 0) continue;
    const auto grown = std::count_if(h.beasts.begin(), h.beasts.end(), [&](const Beast& b) { return livestock.grown(b, day()); });
    lay(farmland.farms[(size_t)farm], (float)grown * kLoad[h.kind] * part);
  }
  for (Farm& f : farmland.farms) lay(f, (float)f.oxen.size() * kLoad[SK_cattle] * part);
}

// From their own heap first, and then from the biggest there is at the other farms of the town.
void Sim::cartDung(Farm& f, Field& fd, float work) {
  const float all = kFullyDunged * (float)std::max(1, f.hands);
  float want = std::min(work * kCarts, (1.f - fd.dunged) * all);
  for (Farm* from = &f; from && want > 0.01f;) {
    const float q = std::min(want, from->dung);
    from->dung -= q, want -= q, fd.dunged = std::min(1.f, fd.dunged + q / all), farmland.tally.carted += q;
    from = nullptr;
    for (Farm& o : farmland.farms)
      if (o.settlement == f.settlement && o.dung > 1.f && (!from || o.dung > from->dung)) from = &o;
  }
}

void Sim::clearDitches(Farm& f, float work) { f.ditches = std::min(1.f, f.ditches + work / (kDitchDays * (float)std::max(1, f.hands))); }

// What is worn through is past mending; the rest lasts a little longer.
void Sim::mendTools(Farm& f, const std::vector<Agent*>& hands, float work) {
  const float each = work * kMends / (float)hands.size();
  for (Agent* a : hands) {
    const int tool = jobs.occ(a->occ).tool;
    if (tool < 0 || a->toolWear >= 1.f) continue;
    const float back = std::min(a->toolWear, each / econ.def(tool).toolDays);
    a->toolWear -= back, farmland.tally.mended += back * econ.def(tool).toolDays;
  }
  if (econ.ploughs >= 0)
    for (float& p : f.ploughs)
      if (p > 0.f) p = std::min(1.f, p + each / econ.def(econ.ploughs).toolDays);
}

float Sim::heart(const Farm& f, const Field& fd, uint8_t use) const {
  return 1.f + kDungYield * fd.dunged * (use == LU_winter_corn ? 1.f : 0.5f) + (use == LU_winter_corn ? kDitchYield * f.ditches : 0.f);
}

// In the stall from December to the middle of March.
float Sim::oxHayUntilGrass(const Farm& f, int doy) const {
  const int days = doy >= kWinter ? kDaysPerYear - doy + kGrass : doy < kGrass ? kGrass - doy : kDaysPerYear - kWinter + kGrass;
  return kOxHay * (float)days * (float)f.oxen.size();
}

// Hungry oxen pull less, and a team keeps fewer hands busy.
float Farm::pull() const { return kWeak + (1.f - kWeak) * std::min(1.f, oxCare / 0.85f); }

float Sim::plough(Farm& f, float work) {
  if (econ.ploughs < 0) return work;
  const size_t teams = f.teams();
  const float led = std::min(work, kBehind * (float)teams * f.pull()), rest = work - led;
  farmland.tally.ploughed += led, farmland.tally.hoed += rest;
  for (size_t k = 0; k < teams; ++k) f.ploughs[k] -= led / kBehind / (float)teams / econ.def(econ.ploughs).toolDays;
  return led + kByHoe * rest;
}

bool Sim::farmPays(const std::vector<Agent*>& hands, float coin) {
  float can = 0;
  for (const Agent* a : hands) can += std::max(0.f, a->coin - kFoodCoin);
  if (can < coin || can <= 0.f) return false;
  for (Agent* a : hands) {
    const float part = coin * std::max(0.f, a->coin - kFoodCoin) / can;
    a->coin -= part, a->earned -= part;
  }
  return true;
}

void Sim::keepTeams(Farm& f, const std::vector<Agent*>& hands, int doy) {
  f.ditches = std::max(0.f, f.ditches - 1.f / (float)kDaysPerYear);
  if (econ.ploughs < 0 || econ.livestock < 0) return;
  Settlement& s = world.settlements[(size_t)f.settlement];
  Farmland::Tally& tally = farmland.tally;
  const int today = day();
  float fed = 1.f;
  if (const float need = kOxHay * (float)f.oxen.size(); need > 0 && (doy >= kWinter || doy < kGrass)) {  // of the farm's own hay, and when that is gone from the market
    const float own = std::min(need, f.stack);
    f.stack -= own;
    const float all = own + (own < need ? feedFor(f, **std::max_element(hands.begin(), hands.end(), [](const Agent* x, const Agent* y) { return x->coin != y->coin ? x->coin < y->coin : x->id > y->id; }), need - own, econ.hay, 1.f) : 0.f);
    fed = all / need, tally.oxHay += all, tally.oxHungry += (1.f - fed) * (float)f.oxen.size();
  }
  f.oxCare += (fed - f.oxCare) * 0.1f;
  // ---- ploughs
  const size_t wanted = teamsFor((int)hands.size());
  for (size_t k = f.ploughs.size(); k-- > 0;)
    if (f.ploughs[k] <= 0.f) {
      f.ploughs.erase(f.ploughs.begin() + (std::ptrdiff_t)k), ++tally.ploughsWorn, s.demandToday[(size_t)econ.ploughs] += 0.9f;
      if (!hands.empty()) clothes.leave(*this, *hands[k % hands.size()], econ.ploughs);  // the iron of it is worth something
    }
  if (f.ploughs.size() < wanted) {
    s.demandToday[(size_t)econ.ploughs] += 0.1f;
    float& shelf = s.marketStock[(size_t)econ.ploughs];
    const float price = priceOf(f.settlement, econ.ploughs);
    if (shelf >= 1.f && farmPays(hands, price)) shelf -= 1.f, s.marketCoin += price, f.ploughs.push_back(1.f), ++tally.ploughsBought;
  }
  // ---- oxen: one that dies leaves its hide
  for (size_t k = f.oxen.size(); k-- > 0;) {
    if (roll(f.oxen[k].id, today, 6) >= (f.oxCare < 0.2f ? kStarves : kDies)) continue;
    f.oxen.erase(f.oxen.begin() + (std::ptrdiff_t)k), ++tally.oxenDied;
    const Livestock::Skin skin = Livestock::skinOf(econ, SK_cattle, true);
    if (skin.res < 0) continue;
    const double coin = std::min((double)skin.qty * priceOf(f.settlement, skin.res) * 0.88, std::max(0.0, s.marketCoin));
    s.marketStock[(size_t)skin.res] += skin.qty, s.supplyToday[(size_t)skin.res] += skin.qty;
    s.marketCoin -= coin, hands[0]->coin += (float)coin, hands[0]->earned += (float)coin;
  }
  const auto old = std::find_if(f.oxen.begin(), f.oxen.end(), [&](const Beast& b) { return retires(b, today); });
  const bool swaps = old != f.oxen.end();
  if (!swaps && f.oxen.size() >= 2 * wanted) return;
  // a steer from the nearest cowherd who has one to sell
  const Building& home = world.buildings[(size_t)f.building];
  Herd* from = nullptr;
  size_t which = 0;
  float best = 1e30f;
  for (Herd& h : livestock.herds) {
    if (h.kind != SK_cattle || h.town != f.settlement || h.keeper < 0 || h.farm < 0 || h.due < 1.f) continue;
    const Building& b = world.buildings[(size_t)h.farm];
    const float d = dist2({b.x, b.y}, {home.x, home.y});
    if (d >= best) continue;
    for (size_t i = 0; i < h.beasts.size(); ++i)
      if (const Beast& b = h.beasts[i]; b.male && !b.keep && livestock.grown(b, today) && !retires(b, today + kRetires / 3)) {
        from = &h, which = i, best = d;
        break;
      }
  }
  if (!from) return;
  const float units = stock(SK_cattle).units, price = units * priceOf(f.settlement, econ.livestock) * kPaid * (swaps ? kSwap : 1.f);
  if (!farmPays(hands, price)) return;
  Agent& keeper = agents[(size_t)from->keeper];
  keeper.coin += price, keeper.earned += price;
  sales.sold(*this, (int)keeper.id, from->farm, econ.livestock, units * (swaps ? kSwap : 1.f), price, Sales::Someone, hands[0]->person);
  const Beast young = from->beasts[which];
  from->beasts.erase(from->beasts.begin() + (std::ptrdiff_t)which);
  from->due -= 1.f;
  if (swaps) from->beasts.push_back(*old), *old = young, ++tally.oxenSwapped;
  else f.oxen.push_back(young), ++tally.oxenBought;
}

// The plough is behind the first two oxen, and whoever has the first place on the land of their farm has it in hand.
void Sim::yokeTeams(const std::vector<std::vector<Agent*>>& crews) {
  for (size_t i = 0; i < crews.size(); ++i) {
    Farm& f = farmland.farms[i];
    f.ploughman = -1;
    if (f.teams() == 0) continue;
    const Agent* best = nullptr;
    for (const Agent* a : crews[i])
      if (const Task* t = taskOf(*a); t && t->step == LS_plough && a->afield && !a->inYard && !a->hallDay && (!best || a->crewSlot < best->crewSlot)) best = a;
    if (best) f.ploughman = (int)best->id;
  }
}

bool Sim::ploughing(const Agent& a) const {
  const int farm = farmland.farmAt(a.workB);
  return farm >= 0 && farmland.farms[(size_t)farm].ploughman == (int)a.id && a.alive && a.afield && !a.fetching && a.loc == LOC_work && a.activity == ACT_work;
}

// As in farmPitch: some fields run the other way.
float Sim::rowYaw(const Agent& a) const {
  const int cell = world.toCell(a.pitch.y) * world.S + world.toCell(a.pitch.x);
  return hash64((uint64_t)cell) & 1 ? 0.f : 1.5707963f;
}
