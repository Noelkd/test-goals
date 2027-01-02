#include "sim/farming.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

// ============================================================ the land

void Farmland::share(const World& w, const std::vector<int>& farmsteads) {
  farms.clear();
  farmOf_.assign(w.buildings.size(), -1);
  look_.assign((size_t)w.S * w.S, FL_none);
  turn_ = 0;
  places_.assign(w.settlements.size(), 0);
  std::vector<std::vector<int>> of(w.settlements.size());  // farms by town
  for (int bi : farmsteads) {
    Farm f;
    f.building = bi;
    f.settlement = w.buildings[(size_t)bi].settlement;
    farmOf_[(size_t)bi] = (int)farms.size();
    of[(size_t)f.settlement].push_back((int)farms.size());
    places_[(size_t)f.settlement] += w.buildings[(size_t)bi].capacity;
    farms.push_back(std::move(f));
  }
  auto spot = [&](const Farm& f) { return Vec2{w.buildings[(size_t)f.building].x, w.buildings[(size_t)f.building].y}; };
  // Land goes by the block of 2 x 2 cells, as the generator sowed it.
  std::vector<std::vector<std::pair<int, int>>> arable(w.settlements.size());  // (cell, which of the three fields)
  for (int y = 0; y < w.S; ++y)
    for (int x = 0; x < w.S; ++x) {
      const size_t i = (size_t)y * w.S + x;
      if (w.biome[i] != B_Farm || w.owner[i] >= of.size() || of[w.owner[i]].empty()) continue;
      const Vec2 mid{(float)(x / 2 * 2 + 1) * w.cell, (float)(y / 2 * 2 + 1) * w.cell};
      Farm* best = nullptr;
      float bd = 1e30f;
      for (int k : of[w.owner[i]]) {
        const float d = dist2(mid, spot(farms[(size_t)k]));
        if (d < bd) bd = d, best = &farms[(size_t)k];
      }
      const uint64_t h = hash2(x / 2, y / 2, w.params.seed + 41u);
      if (w.farmCrop[i] == 2) best->meadow.push_back((int)i);
      else if (w.farmCrop[i] == 1 && h % 3 == 0) best->garden.push_back((int)i);
      else {
        const int field = (int)((h >> 8) % 3);
        best->arable[field].cells.push_back((int)i);
        arable[w.owner[i]].push_back({(int)i, field});
      }
    }
  for (auto& f : farms) {
    const Vec2 home = spot(f);
    auto nearer = [&](int a, int b) {
      const float da = dist2(w.cellCenter(a % w.S, a / w.S), home), db = dist2(w.cellCenter(b % w.S, b / w.S), home);
      return da != db ? da < db : a < b;
    };
    for (int k = 0; k < 3; ++k) {
      std::vector<int>& c = f.arable[k].cells;
      if (c.empty()) {  // where land is short, neighbours share a field
        for (auto& [cell, field] : arable[(size_t)f.settlement])
          if (field == k) c.push_back(cell);
        const size_t n = std::min<size_t>(c.size(), 4);
        std::partial_sort(c.begin(), c.begin() + (long)n, c.end(), nearer);
        c.resize(n);
        f.arable[k].borrowed = true;
      } else {
        std::sort(c.begin(), c.end(), nearer);
      }
    }
    std::sort(f.garden.begin(), f.garden.end(), nearer);
    std::sort(f.meadow.begin(), f.meadow.end(), nearer);
  }
}

void Farmland::begin(int farm, int hands, float yieldPerHand, float seedPerHand) {
  Farm& f = farms[(size_t)farm];
  Field &fallow = fieldOf(f, LU_fallow), &winter = fieldOf(f, LU_winter_corn), &spring = fieldOf(f, LU_spring_corn);
  fallow.ploughed = 0.7f;
  fallow.dunged = 0.3f, winter.dunged = spring.dunged = f.ditches = 0.5f;
  winter.sown = spring.sown = winter.weeded = 1.f;
  spring.weeded = 0.4f;
  winter.stand = 0.55f * yieldPerHand * (float)hands;
  spring.stand = 0.45f * yieldPerHand * (float)hands;
  f.barn = (yieldPerHand - seedPerHand) * (float)hands * 25.f / (float)Sim::kDaysPerYear;  // the last of the old corn lasts into the harvest
}

void Farmland::settle(const std::vector<Task>& year, int dayOfYear) {
  // how much of a task is done: all of its time, or for the harvest the first days of it
  auto done = [&](uint8_t use, uint8_t step) {
    for (auto& t : year) {
      if (t.on != use || t.step != step) continue;
      int first = 0;  // of its months, counted from March
      while (!(t.months >> first & 1)) ++first;
      if (first == 0)
        for (int m = 11; m > 0 && (t.months >> m & 1); --m) first = m;
      int days = 0;
      for (int m = first; m < 12 && (t.months >> m & 1); ++m) days += 10;
      return std::clamp((float)(dayOfYear - first * 10) / (t.rush ? 9.f : 0.7f * (float)days), 0.f, 1.f);
    }
    return 0.f;
  };
  for (auto& f : farms)
    for (uint8_t use : {LU_fallow, LU_winter_corn, LU_spring_corn}) {
      Field& fd = fieldOf(f, use);
      fd.ploughed = use == LU_spring_corn ? 1.f : done(use, LS_plough);
      fd.sown = use == LU_winter_corn ? 1.f : done(use, LS_sow);
      fd.weeded = done(use, LS_weed), fd.reaped = done(use, LS_reap);
    }
}

void Farmland::newYear() {
  turn_ = (turn_ + 1) % 3;
  for (auto& f : farms) {
    Field &fallow = fieldOf(f, LU_fallow), &winter = fieldOf(f, LU_winter_corn), &spring = fieldOf(f, LU_spring_corn);
    // the corn sown on the fallow in autumn is the winter corn now; the rest starts afresh
    winter.ploughed = winter.weeded = winter.reaped = 0;
    spring.sown = spring.weeded = spring.reaped = spring.stand = 0;  // ploughed during the winter
    fallow.ploughed = fallow.sown = fallow.weeded = fallow.reaped = fallow.stand = fallow.dunged = 0;  // the dung of last year stays in the other two
  }
}

const std::vector<int>& Farmland::landFor(const Farm& f, const Task& t, uint32_t salt, size_t* start) const {
  const std::vector<int>* c = t.on == LU_garden ? &f.garden : &f.meadow;
  float done = -1.f;
  if (t.on <= LU_spring_corn) {
    const Field& fd = fieldOf(f, t.on);
    c = &fd.cells;
    if (fd.borrowed) salt = (uint32_t)f.building;  // several farms are at work here
    else done = t.step == LS_plough ? fd.ploughed : (t.step == LS_sow ? fd.sown : (t.step == LS_weed ? fd.weeded : (t.step == LS_reap ? fd.reaped : (t.step == LS_muck ? fd.dunged : -1.f))));
  }
  const size_t n = c->size();
  *start = n == 0 ? 0 : (done >= 0.f ? std::min(n - 1, (size_t)(done * (float)n)) : (size_t)(hash64(salt) % n));
  return *c;
}

void Farmland::paint(int month) {
  bool changed = false;
  auto set = [&](int cell, FieldLook l) {
    if (look_[(size_t)cell] == l) return;
    look_[(size_t)cell] = l;
    changed = true;
  };
  for (auto& f : farms) {
    for (uint8_t use : {LU_fallow, LU_winter_corn, LU_spring_corn}) {
      const Field& fd = fieldOf(f, use);
      const size_t n = fd.borrowed ? 0 : fd.cells.size();
      for (size_t k = 0; k < n; ++k) {
        const int cell = fd.cells[k];
        const float at = ((float)k + 0.5f) / (float)n;
        const bool ploughed = fd.ploughed > at, sown = fd.sown > at, reaped = fd.reaped > at;
        FieldLook l;
        if (use == LU_fallow) l = sown ? FL_sprout : (ploughed ? FL_ploughed : FL_fallow);
        else if (reaped) l = use == LU_winter_corn && ploughed ? FL_ploughed : FL_stubble;
        else if (sown && use == LU_winter_corn) l = month < 2 ? FL_sprout : (month < 4 ? FL_green : FL_ripe);
        else if (sown) l = month < 3 ? FL_sprout : (month < 5 ? FL_green : FL_ripe);
        else l = ploughed ? FL_ploughed : FL_stubble;
        set(cell, l);
      }
    }
    for (int c : f.garden) set(c, FL_garden);
    for (int c : f.meadow) set(c, month == 3 || month == 4 ? FL_hay : FL_meadow);
  }
  if (changed) ++version_;
}

// ============================================================ handing out the work

namespace {
// GUESS: chosen so that the farms bring in about the hay that the dealers used to make out of nothing, and the hens
// that the poulterers sell.
constexpr float kStackPerHand = 10.f;  // hay for which there is room
constexpr float kChicks = 4.f;         // a year from each hen, those that live
constexpr float kHenFeed = 0.008f;     // corn a day for each bird
constexpr float kLays = 240.f;         // days until a hen is past laying
constexpr float kSeedShare = 0.25f;    // of the corn that is carried in, until there is enough to sow all the fields again
constexpr float kThreshInHarvest = 0.22f;  // of the hands, if there is corn in the barn
constexpr float kBranForCorn = 1.5f;   // how much bran feeds a hen as well as one of corn
constexpr float kWheyForCorn = 12.f;   // and how much whey, which is mostly water
constexpr float kDraffForCorn = 4.f;   // and how much of the brewers' grains, which are wet
constexpr int kHatchDays = 70;
constexpr int kLotDays = 8;
int daysToSummer(int doy) { return doy < 30 ? 40 - doy : 160 - doy; }  // until there is new hay, and this year's chicks are grown
}  // namespace

void Sim::startFarms() {
  std::vector<int> steads;
  for (auto& b : world.buildings)
    if (b.kind == BK_farmhouse) steads.push_back(b.id);
  farmland.share(world, steads);
  std::vector<int> hands(farmland.farms.size(), 0);
  float yield = 0, seed = 0;
  for (auto& a : agents) {
    const int farm = farmland.farmAt(a.workB);
    float y = 0, c = 0;
    for (auto& t : jobs.occ(a.occ).tasks)
      if (t.step == LS_sow) y += t.yield, c += t.seed;
    if (farm >= 0 && y > 0) ++hands[(size_t)farm], yield = y, seed = c;
  }
  for (size_t f = 0; f < hands.size(); ++f) farmland.begin((int)f, hands[f], yield, seed), farmland.farms[f].hands = hands[f];
  if (const int farmer = jobs.occIndex("farmer"); farmer >= 0)  // half of the hay is in, and half of the chicks have hatched
    for (auto& f : farmland.farms) {
      f.stack = 0.6f * kStackPerHand * (float)f.hands;
      f.hens = jobs.occ(farmer).hens * (float)f.hands;
      f.chicks = f.pullets = f.hens * kChicks * 0.3f;
    }
  planWork();
}

void Sim::skipToDay(int dayOfYear) {
  const int farmer = jobs.occIndex("farmer"), before = day();
  while (this->dayOfYear() != std::clamp(dayOfYear, 0, kDaysPerYear - 1)) {
    minute_ += kMinutesPerDay;
    if (this->dayOfYear() == 0) farmland.newYear();
  }
  if (farmer >= 0) farmland.settle(jobs.occ(farmer).tasks, this->dayOfYear());
  const float skipped = (float)(day() - before);  // the fishers' gear is as good as it was
  for (auto& b : fishery.boats)
    for (float& until : b.ready) until += skipped;
  for (auto& a : agents)
    for (float& until : a.ready) until += skipped;
  for (auto& a : agents) a.task = -1, a.labour = 0;
  planWork();
  settleBoats();
}

// Everybody whose trade has a calendar gets a task for the coming day. Runs once a night, when the day's work is counted.
void Sim::planWork() {
  countSpots();
  for (auto& a : agents)
    if (a.hallDay || a.workAt == jobs.occ(a.occ).later) {  // back from the guild hall, or from the patients, to where their day begins
      a.hallDay = false;
      if (!a.alive || feuds.prisoner(a)) continue;
      setWorkplace(a);
      if (a.loc == LOC_work) a.loc = LOC_none;
    }
  planBoats();
  layDung();
  std::vector<std::vector<Agent*>> crews(farmland.farms.size());
  for (auto& a : agents) {
    const std::vector<Task>& tasks = jobs.occ(a.occ).tasks;
    if (!a.alive || tasks.empty()) {
      a.task = -1, a.afield = false, a.labour = 0;
      continue;
    }
    const int farm = farmland.farmAt(a.workB);
    if (farm >= 0 && jobs.occ(a.occ).worksLand()) {
      crews[(size_t)farm].push_back(&a);
      continue;
    }
    // Otherwise any of the month's tasks will do, another one every few days.
    if (a.boat >= 0) continue;  // planBoats() has seen to them
    const bool gear = std::any_of(tasks.begin(), tasks.end(), [](const Task& t) { return !t.readies.empty(); });
    if (gear && a.task >= 0 && a.task < (int)tasks.size()) readyGear(tasks[(size_t)a.task], (size_t)a.task, tasks.size(), a.labour, a.ready);
    a.labour = 0;
    a.crewSlot = (uint8_t)(hash64(a.id) % 12u);
    a.task = gear ? (int16_t)dueTask(a, 1, a.ready, (uint64_t)a.id * 7919u + (uint64_t)day()) : (int16_t)-1;
    if (a.task < 0) a.task = (int16_t)pickTask(a, (uint64_t)a.id * 6151u + (uint64_t)((day() + (int)(a.id % 3)) / 3));
    if (std::any_of(tasks.begin(), tasks.end(), [](const Task& t) { return t.moves; }) && !feuds.prisoner(a)) {  // today's work may be somewhere else
      const int was = a.workB;
      const Vec2 stood = a.pitch;
      setWorkplace(a);
      if (a.loc == LOC_work && (a.workB != was || (was < 0 && dist2(stood, a.pitch) > 1.f))) a.loc = LOC_none;
    }
    if (a.workAt == AT_water && a.workB < 0) choosePitch(a, (uint32_t)day());
  }
  for (size_t f = 0; f < crews.size(); ++f) bookFarm((int)f, crews[f]);
  if (dayOfYear() == 0) farmland.newYear();
  for (size_t f = 0; f < crews.size(); ++f) planFarm((int)f, crews[f]);
  farmland.paint(month());

  giveFarmSpots();
  callToHalls();
  yokeTeams(crews);
  hoards.plan(*this);
}

namespace {
float& progressOf(Field& f, uint8_t step) {
  return step == LS_plough ? f.ploughed : (step == LS_sow ? f.sown : (step == LS_weed ? f.weeded : f.reaped));
}
}  // namespace

// What a farm's people did today is put to the account of its fields and its barn.
void Sim::bookFarm(int farm, const std::vector<Agent*>& hands) {
  Farm& f = farmland.farms[(size_t)farm];
  float labour[LU_COUNT][LS_COUNT] = {};
  for (Agent* a : hands) {
    if (const Task* t = taskOf(*a))
      if (t->step != LS_none) labour[t->on == LU_none ? 0 : t->on][t->step] += a->labour;
    a->labour = 0;
  }
  const float people = (float)std::max(1, f.hands);
  if (hands.empty()) return;
  const int doy = (dayOfYear() + kDaysPerYear - 1) % kDaysPerYear;  // the day that is over
  float seedWanted = 0;
  for (auto& t : jobs.occ(hands[0]->occ).tasks) seedWanted += t.seed * people;
  for (auto& t : jobs.occ(hands[0]->occ).tasks) {
    const float work = t.step == LS_none ? 0.f : labour[t.on == LU_none ? 0 : t.on][t.step];
    if (work <= 0) continue;
    if (t.step == LS_stack) {
      f.stack = std::max(f.stack, std::min(kStackPerHand * people, f.stack + work * t.outputs[0].qty));
      continue;
    }
    if (t.step == LS_thresh) {
      f.barn = std::max(0.f, f.barn - work * t.outputs[0].qty);
      continue;
    }
    if (t.step == LS_muck || t.step == LS_ditch || t.step == LS_mend) {
      if (t.step == LS_muck) cartDung(f, farmland.fieldOf(f, t.on), work);
      else if (t.step == LS_ditch) clearDitches(f, work);
      else mendTools(f, hands, work);
      continue;
    }
    Field& fd = farmland.fieldOf(f, t.on);
    float& done = progressOf(fd, t.step);
    const float gain = std::min(1.f - done, (t.step == LS_plough ? plough(f, work) : work) / (t.days * people));
    done = done + gain > 0.999f ? 1.f : done + gain;
    // well ploughed land carries more, and so does corn that is kept clean
    if (t.step == LS_sow) {
      const float takes = gain * t.seed * people, kept = std::min(takes, f.seed), more = std::min(takes - kept, f.barn);  // if need be, of the corn they live on
      f.seed -= kept, f.barn -= more;
      fd.stand += gain * t.yield * people * (0.7f + 0.3f * fd.ploughed) * (takes > 0 ? (kept + more) / takes : 1.f);
    }
    if (t.step == LS_reap) {
      const float crop = gain * fd.stand * (0.8f + 0.2f * fd.weeded) * heart(f, fd, t.on), kept = std::clamp(seedWanted - f.seed, 0.f, crop * kSeedShare);
      f.seed += kept, f.barn += crop - kept;
    }
  }
  tendHens(f, **std::max_element(hands.begin(), hands.end(), [](const Agent* x, const Agent* y) { return x->coin != y->coin ? x->coin < y->coin : x->id > y->id; }), jobs.occ(hands[0]->occ).hens * people, doy);
  sellFromFarm(farm, hands, doy);
  keepTeams(f, hands, doy);
}

// The hens find most of what they eat round the farmstead, and get whey from the dairy, wet grains from the brewers, bran from the mill, or else a little of the corn.
// Chicks hatch from March to September. The best of the young hens take the places of the old ones, which go to market with the rest;
// a farm that has no young ones left buys some there.
void Sim::tendHens(Farm& f, Agent& buyer, float keep, int doy) {
  if (keep <= 0 || econ.hens < 0) return;
  const float old = std::max(f.hens / kLays, (f.hens - keep) * 0.03f);
  f.hens -= old, f.spent += old;
  if (const float lack = (keep - f.hens) * 0.1f; lack > 0) {
    const float own = std::min(lack, f.pullets);
    f.pullets -= own, f.hens += own + (own < lack && f.hens < 0.9f * keep ? feedFor(f, buyer, lack - own, econ.hens, 1.f) : 0.f);
  }
  const float feed = kHenFeed * (f.hens + f.chicks + f.pullets), whey = feedFor(f, buyer, feed, econ.whey, kWheyForCorn), draff = whey + feedFor(f, buyer, feed - whey, econ.draff, kDraffForCorn),
              bran = draff + feedFor(f, buyer, feed - draff, econ.bran, kBranForCorn), corn = std::min(feed - bran, f.barn * 0.05f), fed = bran + corn;
  f.barn -= corn;
  if (doy < kHatchDays) f.chicks += f.hens * kChicks / (float)kHatchDays * (feed > 0 ? 0.4f + 0.6f * fed / feed : 1.f);
  const float grown = f.chicks / 30.f;  // they take about a month
  f.chicks -= grown, f.pullets += grown;
}

// Bought in the market by one of the hands. Returns how much corn it saves.
float Sim::feedFor(const Farm& f, Agent& buyer, float feed, int res, float forCorn) {
  if (res < 0 || feed <= 0) return 0.f;
  Settlement& s = world.settlements[(size_t)f.settlement];
  const float price = priceOf(s.id, res), want = feed * forCorn;
  s.demandToday[(size_t)res] += want;
  const float q = std::min({want, s.marketStock[(size_t)res], std::max(0.f, buyer.coin - 5.f) / price});
  if (q <= 0) return 0.f;
  s.marketStock[(size_t)res] -= q, s.marketCoin += q * price, buyer.coin -= q * price;
  return q / forCorn;
}

// Every week or so one of the hands, in turn, has hay and young hens to sell: as much as leaves enough until the next summer.
void Sim::sellFromFarm(int farm, const std::vector<Agent*>& hands, int doy) {
  if ((day() + farm) % kLotDays != 0) return;
  Farm& f = farmland.farms[(size_t)farm];
  Settlement& s = world.settlements[(size_t)f.settlement];
  const float part = std::min(1.f, (float)kLotDays / (float)daysToSummer(doy));
  Agent& a = **std::min_element(hands.begin(), hands.end(), [&](const Agent* x, const Agent* y) {
    const uint64_t kx = hash64(x->id * 31u + (uint64_t)day()), ky = hash64(y->id * 31u + (uint64_t)day());
    return kx != ky ? kx < ky : x->id < y->id;
  });
  auto sell = [&](int res, float& from, float coming) {
    if (res < 0 || from <= 0) return;
    const float lot = std::min(from, (from + coming) * part * std::clamp(s.priceMul[(size_t)res], 0.6f, 1.5f));
    if (stored(a, res) > 2.f * lot) return;  // the last is not sold yet
    from -= lot;
    stow(a, res, lot);
    s.supplyToday[(size_t)res] += lot;
  };
  // the oxen have to get through what is left of the winter on it
  float kept = std::min(f.stack, oxHayUntilGrass(f, doy));
  f.stack -= kept, sell(econ.hay, f.stack, 0.f), f.stack += kept;
  if (econ.hens >= 0 && f.spent > 0) stow(a, econ.hens, f.spent), s.supplyToday[(size_t)econ.hens] += f.spent, f.spent = 0;
  sell(econ.hens, f.pullets, f.chicks + f.hens * kChicks * (float)std::max(0, kHatchDays - doy) / (float)kHatchDays * (doy < 30 ? 0.f : 1.f));  // before June, this year's are for the next
}

// Divides a farm's hands over what the month asks for.
void Sim::planFarm(int farm, std::vector<Agent*>& hands) {
  Farm& f = farmland.farms[(size_t)farm];
  f.hands = (int)hands.size();
  if (hands.empty()) return;
  const std::vector<Task>* tasks = &jobs.occ(hands[0]->occ).tasks;

  // the same people do not always get the same work
  std::sort(hands.begin(), hands.end(), [&](const Agent* a, const Agent* b) {
    const uint64_t ka = hash64((uint64_t)a->id * 977u + (uint64_t)(day() / 4)), kb = hash64((uint64_t)b->id * 977u + (uint64_t)(day() / 4));
    return ka != kb ? ka < kb : a->id < b->id;
  });
  size_t next = 0;
  auto assign = [&](size_t task, float people) {
    int n = (int)people;  // the part of a person left over is a whole one now and then
    n += hashFloat(farm, (int)task, (uint32_t)day()) < people - (float)n;
    for (int slot = 0; slot < n && next < hands.size(); ++slot, ++next) hands[next]->task = (int16_t)task, hands[next]->crewSlot = (uint8_t)(slot % 12);
  };
  constexpr float kPace = 0.85f;  // work an average hand gets done in a day
  const int doy = dayOfYear(), now = month();
  // Bread is wanted all year: enough people thresh to make the corn in the barn last until the next is in.
  for (size_t k = 0; k < tasks->size(); ++k) {
    const Task& t = (*tasks)[k];
    if (t.step != LS_thresh || !(t.months >> now & 1)) continue;
    const float left = f.barn / (t.outputs[0].qty * kPace);  // days of work
    int until = 1;  // days to the end of the coming harvest
    for (int d = 0; d < kDaysPerYear; ++d)
      if ((doy + d) % kDaysPerYear == 60) { until = d + 1; break; }
    // In the harvest a good part of the new corn is put by for seed, and the towns want bread meanwhile: so some go on
    // threshing, but no more than the others can do without and still have everything in well before the months for it are over.
    bool harvest = false;
    float spare = (float)hands.size();
    for (const Task& o : *tasks) {
      if (o.step != LS_reap || !(o.months >> now & 1)) continue;
      harvest = true;
      Field& fd = farmland.fieldOf(f, o.on);
      if (fd.stand <= 0) continue;
      int daysLeft = 10 - doy % 10;
      for (int m = (now + 1) % 12; m != now && (o.months >> m & 1); m = (m + 1) % 12) daysLeft += 10;
      spare -= (1.f - progressOf(fd, LS_reap)) * o.days * (float)hands.size() / kPace / (0.8f * (float)daysLeft);
    }
    const float few = harvest ? kThreshInHarvest * (float)hands.size() : 0.f;
    assign(k, std::min({left, std::max(few, left / (float)std::max(until, 4)), 0.6f * (float)hands.size(), std::max(0.f, spare)}));
  }
  for (size_t k = 0; k < tasks->size(); ++k) {  // as many make hay as it takes to fill the stack before August
    const Task& t = (*tasks)[k];
    if (t.step != LS_stack || !(t.months >> now & 1)) continue;
    const float left = std::max(0.f, kStackPerHand * (float)hands.size() - f.stack) / (t.outputs[0].qty * kPace);
    int daysLeft = 10 - doy % 10;
    for (int m = (now + 1) % 12; m != now && (t.months >> m & 1); m = (m + 1) % 12) daysLeft += 10;
    assign(k, std::min(left / std::max(1.f, 0.8f * (float)daysLeft), 0.4f * (float)hands.size()));
  }
  for (size_t k = 0; k < tasks->size(); ++k) {
    const Task& t = (*tasks)[k];
    if (t.step == LS_thresh || fillsTheDay(t.step) || !(t.months >> now & 1)) continue;
    if (t.step == LS_reap && farmland.fieldOf(f, t.on).stand <= 0) continue;
    if (t.step == LS_weed && farmland.fieldOf(f, t.on).stand <= 0) continue;
    const float left = (1.f - progressOf(farmland.fieldOf(f, t.on), t.step)) * t.days * (float)hands.size() / kPace;
    if (left <= 0) continue;
    int daysLeft = 10 - doy % 10;  // until the months for it are over
    for (int m = (now + 1) % 12; m != now && (t.months >> m & 1); m = (m + 1) % 12) daysLeft += 10;
    assign(k, t.rush ? std::ceil(left) : std::min(std::ceil(left), left / std::max(1.f, 0.7f * (float)daysLeft)));
  }
  std::vector<size_t> rest;
  for (size_t k = 0; k < tasks->size(); ++k)
    if (fillsTheDay((*tasks)[k].step) && ((*tasks)[k].months >> now & 1)) rest.push_back(k);
  for (; next < hands.size(); ++next) {
    hands[next]->crewSlot = (uint8_t)(next % 12);
    hands[next]->task = (int16_t)rest[hash64((uint64_t)hands[next]->id * 31u + (uint64_t)(day() / 4)) % rest.size()];
  }
}

// Those who do the same work side by side, moving over the piece of land in the course of the day.
void Sim::farmPitch(Agent& a, int32_t m) {
  const int cell = world.toCell(a.pitch.y) * world.S + world.toCell(a.pitch.x);
  const Vec2 mid = world.cellCenter(cell % world.S, cell / world.S);
  const float day = std::clamp(((float)(m % kMinutesPerDay) / 60.f - 6.f) / 12.f, 0.f, 1.f);
  const float along = (day * 2.f - 1.f) * world.cell * 0.42f + (hashFloat((int)a.id, m / 60, 71) - 0.5f) * 1.6f;
  const float side = ((float)(a.crewSlot % kFieldSpots) - 0.5f * (kFieldSpots - 1)) * 7.5f + (hashFloat((int)a.id, 5, 72) - 0.5f) * 1.6f;
  const bool turned = hash64((uint64_t)cell) & 1;  // some fields run the other way
  for (int k = 0; k < 6; ++k) {  // where a house or a pond is in the way, anywhere else on the same piece
    const float u = k ? (hashFloat((int)a.id, k, 73) - 0.5f) * 30.f : side, v = k ? (hashFloat((int)a.id, k, 74) - 0.5f) * 30.f : along;
    const Vec2 p = turned ? Vec2{mid.x + v, mid.y + u} : Vec2{mid.x + u, mid.y + v};
    if (world.buildingAt(p.x, p.y, 1.f) >= 0 || world.isWaterCell(world.toCell(p.x), world.toCell(p.y))) continue;
    a.pitch = p;
    return;
  }
}

std::string Sim::workText(const Agent& a) const {
  if (a.fetching) return fetchText(a);
  if (a.deskUntil > minute_)
    if (const std::string s = contracts.visitText(*this, a); !s.empty()) return s;
  if (onCall(a, hour())) return "on call, and free until somebody needs them";
  if (jobs.occ(a.occ).begs) return "begging for a coin";
  if (a.hallDay) return "seeing to the guild's business at the hall";
  if (a.bespoke > 0.f && !taskOf(a))
    if (const std::string s = outfitters.makingText(*this, a); !s.empty()) return "making " + s;
  if (const Task* t = taskOf(a)) {
    if (t->trip && jobs.occ(a.occ).unearths >= 0 && a.loc == LOC_work && hoards.share(a) <= 0.f) return "looking round an old grave that has nothing left in it";
    std::string s = t->name;
    if (const size_t at = s.find("{plant}"); at != std::string::npos && !t->outputs.empty()) s.replace(at, 7, plantPicked(a, t->outputs[0].res));
    return s;
  }
  if (const uint8_t act = jobs.occ(a.occ).performs) {
    static const char* const kDoing[PF_COUNT] = {"", "playing the lute", "playing the pipe", "beating the drum", "juggling", "telling a story"};
    if (const Show* s = a.onStage ? shows.of((int)a.id) : nullptr) return util::fmt("%s for %d listeners", kDoing[act], s->listeners());
    return "between two performances";
  }
  if (jobs.occ(a.occ).hunts && a.workB < 0)
    if (const std::string s = hunting.text(a); !s.empty()) return s;
  if (jobs.occ(a.occ).digs && !mines.of(*this, a)) return "with nothing left to dig, until the town opens new ground";
  return workPlaceText(a);
}

std::string Sim::workPlaceText(const Agent& a) const {
  if (const Taverns::House* h = taverns.houseOf(a)) {
    std::string name = world.buildings[(size_t)h->building].name;
    if (util::startsWith(name, "The ")) name[0] = 't';
    return "at " + name;
  }
  if (a.hallDay) return workAtText(AT_hall);
  if (a.workB >= 0 && a.workB < (int)world.buildings.size()) {
    const Building& b = world.buildings[(size_t)a.workB];
    if (b.kind == BK_farmhouse && jobs.occ(a.occ).worksLand()) return "in the fields";
    if (b.kind == BK_guildhall && b.job >= 0)
      if (const StructureDef* hall = jobs.at(b.job).guildHall(); hall && jobs.at(b.job).worksInHall) return hall->said;
    if (a.workAt == AT_workshop)
      if (const int k = jobs.siteOf(b.structureId); k >= 0) return jobs.sites[(size_t)k].said;
  }
  return workAtText(a.workAt);
}
