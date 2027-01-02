// Where people stand at work. Every place of work has a fixed number of spots, and whoever finds it full goes to
// the next one: another workshop of the kind, another stretch of the shore, another piece of the field.
// Also here: people on call, who have nothing to do until somebody needs them.
//
// Everything that hands out spots runs on the main thread.
#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"
#include "world/town.h"

namespace {
// Outdoor places by WorkAt: how many can work at one, and how far from its middle they stand.
struct Place { int slots; float radius; };
Place roomAt(uint8_t at) {
  switch (at) {
    case AT_gate: return {3, 2.4f};
    case AT_road: return {3, 2.4f};
    case AT_wilds: return {2, 6.f};
    case AT_doors: return {2, 0.6f};
    case AT_water: return {4, 2.8f};
    case AT_forest: return {4, 8.f};
    case AT_market: return {4, 2.4f};
    case AT_churchyard: case AT_stage: return {1, 0.f};
    default: return {3, 2.2f};  // a street corner
  }
}
constexpr float kHerdsApart = 60.f;  // metres between the middles of two herds of different kinds; each is up to 17 m from middle to edge
constexpr float kHerdWalk = 1500.f;  // metres from the farm to which a keeper goes for that
constexpr int kGraves = 24;
constexpr uint8_t kWeir = AT_COUNT;  // a kind of place of its own
constexpr float kStageRoom = 6.f, kStallRoom = 3.2f;  // metres kept clear for a crowd round a performer, and before the counter of a stall

// town, kind of place, place, slot; never 0
uint64_t spotKey(int town, uint8_t at, int place) { return (uint64_t)(town + 1) << 48 | (uint64_t)at << 40 | (uint64_t)place << 8; }
}  // namespace

// How many places of a kind a town has. The market has its stalls first, then rows of pitches on the square.
int Sim::placesFor(int town, uint8_t at, int* slots) const {
  const Settlement& s = world.settlements[(size_t)town];
  const size_t t = (size_t)town;
  *slots = roomAt(at).slots;
  switch (at) {
    case AT_gate: return (int)gates_[t].size();
    case AT_road: return (int)roads_[t].size();
    case AT_wilds: return (int)wilds_[t].size();
    case AT_doors: return (int)homes_[t].size();
    case AT_water: return (int)shore_[t].size();
    case AT_forest: return (int)woods_[t].size();
    case AT_stage: return (int)stages_[t].size();
    case AT_churchyard: return publicBuilding(town, "temple") ? kGraves : 0;
    case AT_market: return (int)s.marketStalls.size() + tables::pitchesWithin(squareRadius(s));
    default: return (int)s.streets.size();
  }
}

// Where one stands there; false where a wall is in the way, or there is no such slot.
bool Sim::spotAt(int town, uint8_t at, int place, int slot, Vec2* p) const {
  const Settlement& s = world.settlements[(size_t)town];
  const size_t t = (size_t)town, i = (size_t)place;
  const Place room = roomAt(at);
  Vec2 mid;
  switch (at) {
    case AT_gate: mid = gates_[t][i]; break;
    case AT_road: mid = roads_[t][i]; break;
    case AT_wilds: mid = wilds_[t][i]; break;
    case AT_water: mid = shore_[t][i]; break;
    case AT_forest: mid = woods_[t][i]; break;
    case AT_stage: mid = stages_[t][i]; break;
    case AT_doors: {  // on either side of the door
      const Building& b = world.buildings[(size_t)homes_[t][i]];
      const float aside = slot ? room.radius : -room.radius;
      *p = {b.doorX - std::sin(b.rot) * aside, b.doorY + std::cos(b.rot) * aside};
      return true;
    }
    case AT_churchyard: {  // among the graves, on either side of the church
      const Building& b = *publicBuilding(town, "temple");
      *p = b.toWorld((b.w * 0.5f + 1.4f + 2.f * (float)(place / 2 % 2)) * (place & 1 ? 1.f : -1.f), ((float)(place / 4) / (kGraves / 4 - 1) - 0.5f) * b.d);
      return !world.blocked(p->x, p->y, 0.5f);
    }
    case AT_market:
      if (i >= s.marketStalls.size()) {
        if (slot > 0) return false;
        *p = tables::marketPitch(s, (int)(i - s.marketStalls.size()));
        if (std::any_of(stages_[t].begin(), stages_[t].end(), [&](const Vec2& q) { return dist2(*p, q) < kStageRoom * kStageRoom; })) return false;
        for (int b : s.marketStalls)
          if (dist2(*p, {world.buildings[(size_t)b].doorX, world.buildings[(size_t)b].doorY}) < kStallRoom * kStallRoom) return false;
        return !world.blocked(p->x, p->y, 0.5f);
      }
      mid = {world.buildings[(size_t)s.marketStalls[i]].doorX, world.buildings[(size_t)s.marketStalls[i]].doorY};
      break;
    default: mid = s.streets[i].p; break;
  }
  const float ang = 6.2832f * (hashFloat(town, place, 811) + (float)slot / (float)room.slots);
  *p = {mid.x + std::cos(ang) * room.radius, mid.y + std::sin(ang) * room.radius};
  if (at == AT_water && world.isWaterCell(world.toCell(p->x), world.toCell(p->y))) return false;
  return !world.blocked(p->x, p->y, 0.4f);
}

int Sim::placeOfSpot(const Agent& a) { return a.spot && (uint8_t)(a.spot >> 40) == a.workAt ? (int)(uint32_t)(a.spot >> 8) : -1; }

void Sim::leaveSpot(Agent& a) {
  if (!a.spot) return;
  if (const auto it = spots_.find(a.spot & ~(uint64_t)0xFF); it != spots_.end()) it->second &= (uint16_t)~(1u << (a.spot & 0xFF));
  a.spot = 0;
}

void Sim::countSpots() {
  spots_.clear();
  posts_.assign(world.buildings.size(), 0);
  for (Agent& a : agents) {
    if (!a.alive || a.boat >= 0) a.spot = 0;  // a crew stands by its boat
    if (!a.alive) continue;
    if (a.spot) spots_[a.spot & ~(uint64_t)0xFF] |= (uint16_t)(1u << (a.spot & 0xFF));
    if (a.postB >= 0 && a.postB < (int)posts_.size()) ++posts_[(size_t)a.postB];
  }
}

void Sim::choosePitch(Agent& a, uint32_t salt) {
  const Task* t = taskOf(a);
  const int town = a.settlement;
  const Settlement& s = world.settlements[(size_t)town];
  const uint64_t h = hash64((uint64_t)a.id * 2654435761u + salt);
  const uint64_t before = a.spot & ~(uint64_t)0xFF;
  foraging.book(*this, a);
  a.moveOn = false;
  const int plant = foraging.plantOf(*this, a);
  leaveSpot(a);
  if (jobs.occ(a.occ).hunts && a.workAt == AT_forest && hunting.giveGround(*this, a, salt)) return;
  auto hold = [&](uint8_t at, int place, int slots, auto&& where) {
    uint16_t& used = spots_[spotKey(town, at, place)];
    for (int k = 0; k < slots; ++k) {
      Vec2 p;
      if (used >> k & 1 || !where(k, &p)) continue;
      used |= (uint16_t)(1u << k);
      a.spot = spotKey(town, at, place) | (uint64_t)k;
      a.pitch = p;
      return true;
    }
    return false;
  };
  if (a.workAt == AT_water && a.boat < 0 && t && t->on == LU_weir) {  // along the bank on both sides of the weir
    const std::vector<int>& ws = fishery.weirsOf(town);
    for (size_t k = 0; k < ws.size(); ++k) {
      const int i = ws[(h + k) % ws.size()];
      const Weir& v = fishery.weirs[(size_t)i];
      const float along = v.across + 1.5708f;
      if (hold(kWeir, i, 4, [&](int slot, Vec2* p) {
            const float d = ((float)slot - 1.5f) * 6.f;
            *p = {v.bank.x + std::cos(along) * d, v.bank.y + std::sin(along) * d};
            return world.buildingAt(p->x, p->y, 1.f) < 0 && !world.isWaterCell(world.toCell(p->x), world.toCell(p->y));
          })) return;
    }
  }
  if (a.workAt == AT_water && (a.boat >= 0 || shore_[(size_t)town].empty())) {
    a.pitch = waterPitch(a, salt);
    return;
  }
  if (a.workAt == AT_wilds && jobs.occ(a.occ).unearths >= 0) {  // where there is still something to be found, and every day at the same place until it is empty
    int slots = 0;
    const int n = placesFor(town, AT_wilds, &slots);
    for (int k = 0; k < n; ++k) {
      const int place = (int)((hash64(a.id * 131u) + (uint64_t)k) % (uint64_t)n);
      if (hoards.atBarrow(town, place) > 0.f && hold(AT_wilds, place, slots, [&](int i, Vec2* p) { return spotAt(town, AT_wilds, place, i, p); })) return;
    }
  }
  // Where a kind of place is full they go to the next best: from the gate out along the road, from the market into the streets.
  uint8_t kinds[3] = {a.workAt, AT_COUNT, AT_COUNT};
  if (a.workAt == AT_gate) kinds[1] = AT_road, kinds[2] = AT_street;
  else if (a.workAt == AT_market || a.workAt == AT_road || a.workAt == AT_stage) kinds[1] = AT_street;
  for (const uint8_t at : kinds) {
    if (at == AT_COUNT) break;
    int slots = 0;
    const int n = placesFor(town, at, &slots);
    auto take = [&](int place) { return hold(at, place, slots, [&](int k, Vec2* p) { return spotAt(town, at, place, k, p); }); };
    int stalls = 0;
    if (at == AT_market && !s.marketStalls.empty()) {
      // Those with a table need a pitch on the square. The others stand beside a stall, by preference one selling the
      // wares they deal in, and otherwise somewhere on the square.
      stalls = (int)s.marketStalls.size();
      for (int k = 0; k < stalls && !jobs.occ(a.occ).table; ++k)
        for (auto& o : jobs.occ(a.occ).outputs)
          if (world.buildings[(size_t)s.marketStalls[(size_t)k]].stallRes == o.res && take(k)) return;
      for (int k = 0; k < stalls && !jobs.occ(a.occ).table; ++k)
        if (take((int)((h + (uint64_t)k) % (uint64_t)stalls))) return;
    }
    for (const bool again : {false, true})  // performers do not play the same corner twice running, if there is another; and nobody picks where others have just been
      for (int k = 0; k < n - stalls; ++k) {
        const int place = stalls + (int)((h + (uint64_t)k) % (uint64_t)(n - stalls));
        if (Vec2 p; plant >= 0 && !again && spotAt(town, at, place, 0, &p) && foraging.left(*this, p, plant) < 0.9f) continue;
        if (plant >= 0 && again && spotKey(town, at, place) != before && take(place)) return;
        if ((at == AT_stage && spotKey(town, at, place) == before) == again && take(place)) return;
      }
  }
  // more people than the town has spots: they share one
  int slots = 0;
  const int n = placesFor(town, a.workAt, &slots);
  a.pitch = s.plaza;
  for (int k = 0; k < 40 && n > 0; ++k)
    if (spotAt(town, a.workAt, (int)(hash64(h + (uint64_t)k) % (uint64_t)n), (int)((h >> 32) % (uint64_t)slots), &a.pitch)) return;
}

void Sim::movePitches() {
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  sift(some, [](const Agent& a) { return a.moveOn; });
  for (const int i : some) {
    Agent& a = agents[(size_t)i];
    a.moveOn = false;
    if (!a.alive || a.workB >= 0 || a.loc != LOC_work || a.moving || a.inCombat || a.spell) continue;
    choosePitch(a, (uint32_t)minute_);
    a.loc = LOC_none;
    startMove(a, LOC_work, -1);
  }
}

// Buildings without a capacity of their own (taverns, the temple, the wells) take a few.
int Sim::spotsIn(const Building& b) const { return b.capacity > 0 ? b.capacity : 4; }

void Sim::setWorkplace(Agent& a) {
  const Settlement& s = world.settlements[a.settlement];
  const Occupation& oc = jobs.occ(a.occ);
  const Task* task = taskOf(a);
  const bool elsewhere = task && task->moves;
  if (posts_.size() < world.buildings.size()) posts_.resize(world.buildings.size(), 0);
  const int post = a.postB;
  if (post >= 0) --posts_[(size_t)post];
  a.postB = a.workB = -1;
  a.workAt = elsewhere ? task->place.at : oc.at;
  a.hallDay = false;
  // A farm has one kind of animal, so nobody brings another kind to it while there are farms to choose from.
  std::vector<int> others;
  if (oc.herd != SK_none)
    for (const Agent& o : agents)
      if (o.alive && o.id != a.id && o.workB >= 0 && jobs.occ(o.occ).herd != SK_none && jobs.occ(o.occ).herd != oc.herd) others.push_back(o.workB);
  // The one with the most room of those with room, or the one they are used to; with `cram`, room or not.
  auto join = [&](const std::vector<int>& there, uint8_t at, bool cram) {
    if (there.empty()) return false;
    int best = -1, bestLeft = 0;
    const size_t from = hash64(a.id * 31u + a.occ) % there.size();
    for (size_t k = 0; k < there.size(); ++k) {
      const int b = there[(from + k) % there.size()], left = spotsIn(world.buildings[(size_t)b]) - posts_[(size_t)b];
      if (std::find(others.begin(), others.end(), b) != others.end()) continue;
      if (b == post && left > 0) { best = b; break; }
      if ((left > 0 || cram) && (best < 0 || left > bestLeft)) best = b, bestLeft = left;
    }
    if (best < 0) return false;
    a.workB = a.postB = best, a.workAt = at;
    ++posts_[(size_t)best];
    leaveSpot(a);
    return true;
  };
  if (const Taverns::House* h = taverns.houseOf(a))
    if (oc.tavern != TR_none && !elsewhere && join({h->building}, AT_tavern, true)) return;
  // Of several places of a kind, those in the village they live in, or in the town if they live there, come first.
  const int village = villageOf(a);
  std::vector<int> near;
  auto close = [&](const std::vector<int>& there) -> const std::vector<int>& {
    near.clear();
    for (int b : there)
      if (world.buildings[(size_t)b].village == village) near.push_back(b);
    return near;
  };
  auto sitesOf = [&](int k) -> const std::vector<int>& { return sites_[(size_t)a.settlement * jobs.sites.size() + (size_t)k]; };
  const std::vector<int>& sites = elsewhere ? task->place.sites : oc.sites;
  for (;;) {
    for (int k : sites)
      if (join(close(sitesOf(k)), AT_workshop, false) || join(sitesOf(k), AT_workshop, false)) return;
    if (others.empty()) break;
    others.clear();  // no such farm: share one
  }
  if (!elsewhere && oc.sites.empty() && !remedies.shops.empty()) {  // a workshop the town has opened for a trade that usually works at home
    std::vector<int> opened;
    remedies.placesOf(a.settlement, a.occ, &opened);
    if (join(opened, AT_workshop, false)) return;
  }
  // All full. Who can work out of doors or in some other house does that; the watch and the like squeeze in.
  const uint8_t at = a.workAt;
  if (at == AT_workshop)
    for (int k : sites)
      if (join(sitesOf(k), AT_workshop, true)) return;
  auto building = [&](const char* id) {
    const Building* b = publicBuilding(a.settlement, id);
    return b ? std::vector<int>{b->id} : std::vector<int>{};
  };
  switch (at) {
    case AT_tavern:
      if (village >= 0 && join(world.villages[(size_t)village].taverns, at, false)) break;
      join(s.taverns, at, true);
      break;
    case AT_temple: join(building("temple"), at, true); break;
    case AT_healer: join(building("healer"), at, true); break;
    case AT_hall:
      if (s.guildHall[a.job] >= 0) join({s.guildHall[a.job]}, at, true);
      break;
    case AT_household: join(bigHouses_[a.settlement], at, true); break;
    default: break;
  }
  if (a.workB >= 0) return;
  int slots = 0;
  if (atPitch(at) && placesFor(a.settlement, at, &slots) > 0) {
    // whoever has a spot of the kind keeps it
    if (!elsewhere && a.spot && a.spot >> 40 == spotKey(a.settlement, at, 0) >> 40) return;
    return choosePitch(a, elsewhere ? 2u + (uint32_t)day() / 3u : 1u);
  }
  // everything else can be done in the house one lives in, with a still, an oven or a loom put up there
  leaveSpot(a);
  a.workB = a.homeB, a.workAt = AT_home;
  if (!oc.gear.empty() && a.homeB >= 0) town::fitOut(world.buildings[(size_t)a.homeB], oc.gear);
}

// ============================================================ on the farm

// Each piece of land has room for kFieldSpots. Who finds the piece in hand full goes to the next of that field, then to
// the same work on another farm of the town. A herd keeps kHerdsApart from those of other kinds, or it would look like
// one herd of all sorts: its keeper goes to the nearest land where that is so, if there is any not too far away.
// Work at the farmstead is done in the barn and at spots round the house.
void Sim::giveFarmSpots() {
  std::unordered_map<int, uint8_t> on;                       // cell -> how many
  std::vector<int> barn(farmland.farms.size(), 0), yard(farmland.farms.size(), 0);
  std::vector<std::vector<Vec2>> yards(farmland.farms.size());
  std::vector<std::vector<int>> of(world.settlements.size());
  for (size_t f = 0; f < farmland.farms.size(); ++f) {
    const Farm& farm = farmland.farms[f];
    of[(size_t)farm.settlement].push_back((int)f);
    const Building& b = world.buildings[(size_t)farm.building];
    const float u = b.w * 0.5f + 2.6f, v = b.d * 0.5f + 2.6f;
    // before the house on either side of the door, at its ends, and behind it
    for (const Vec2 l : {Vec2{-u * 0.75f, v}, {u * 0.75f, v}, {u, v * 0.3f}, {-u, v * 0.3f}, {u * 0.6f, -v}, {-u * 0.6f, -v}, {0.f, -v}, {u, -v * 0.6f}, {-u, -v * 0.6f}, {u * 0.4f, v + 3.f}, {-u * 0.4f, v + 3.f}}) {
      const Vec2 p = b.toWorld(l.x, l.y);
      if (world.blocked(p.x, p.y, 0.5f) || world.isWaterCell(world.toCell(p.x), world.toCell(p.y))) continue;
      if (yards[f].size() < (size_t)kYardSpots) yards[f].push_back(p);
    }
  }
  struct Grazing { Vec2 at; uint8_t kind; };
  std::vector<Grazing> grazing;
  auto toLand = [&](const Agent& a) {
    const Task* t = a.alive && !a.hallDay ? taskOf(a) : nullptr;
    return t && t->on != LU_none && a.workB >= 0 && farmland.farmAt(a.workB) >= 0;
  };
  for (const Agent& a : agents)  // the herds that stay in the yard today
    if (const uint8_t kind = jobs.occ(a.occ).herd; kind != SK_none && a.alive && a.workB >= 0 && !toLand(a)) {
      const Building& b = world.buildings[(size_t)a.workB];
      grazing.push_back({{b.x, b.y}, kind});
    }
  auto apart = [&](Vec2 p, uint8_t kind) {
    return std::none_of(grazing.begin(), grazing.end(), [&](const Grazing& g) { return g.kind != kind && dist2(g.at, p) < kHerdsApart * kHerdsApart; });
  };
  for (const bool herds : {true, false})  // a herd needs a piece of land to itself, so its keeper is seen to first
    for (Agent& a : agents) {
      if (herds != (jobs.occ(a.occ).herd != SK_none)) continue;
      const bool was = a.afield;
      a.afield = a.inYard = false;
      const Task* t = a.alive && !a.hallDay ? taskOf(a) : nullptr;
      const int farm = t && a.workB >= 0 ? farmland.farmAt(a.workB) : -1;
      if (farm >= 0 && t->on != LU_none) {
        const std::vector<int>& near = of[(size_t)farmland.farms[(size_t)farm].settlement];
        if (herds) {
          const uint8_t kind = jobs.occ(a.occ).herd;
          const Building& home = world.buildings[(size_t)a.workB];
          int best = -1;
          float bestD = kHerdWalk * kHerdWalk;
          for (size_t k = 0; k <= near.size() && (k != 1 || best < 0); ++k) {  // their own farm first, then all of them
            size_t start = 0;
            const std::vector<int>& land = farmland.landFor(farmland.farms[(size_t)(k == 0 ? farm : near[k - 1])], *t, a.id + (uint32_t)day() / 3u, &start);
            for (size_t i = 0; i < land.size(); ++i) {
              const int cell = land[(start + i) % land.size()];
              const Vec2 p = world.cellCenter(cell % world.S, cell / world.S);
              const float d = dist2(p, {home.x, home.y});
              if ((k > 0 && d >= bestD) || on.count(cell) || !apart(p, kind)) continue;
              best = cell, bestD = d;
              if (k == 0) break;
            }
          }
          if (best >= 0) {
            on[best] = kFieldSpots;
            a.crewSlot = 1, a.afield = true;
            a.pitch = world.cellCenter(best % world.S, best / world.S);
          }
        }
        const size_t at = (size_t)(std::find(near.begin(), near.end(), farm) - near.begin());
        for (size_t k = 0; k < near.size() && !a.afield; ++k) {
          size_t start = 0;
          const std::vector<int>& land = farmland.landFor(farmland.farms[(size_t)near[(at + k) % near.size()]], *t, a.id + (uint32_t)day() / 3u, &start);
          for (size_t i = 0; i < land.size() && !a.afield; ++i) {
            const int cell = land[(start + i) % land.size()];
            uint8_t& n = on[cell];
            if (n >= (herds ? 1 : kFieldSpots)) continue;
            a.crewSlot = herds ? 1 : n;
            n = herds ? kFieldSpots : n + 1;
            a.afield = true;
            a.pitch = world.cellCenter(cell % world.S, cell / world.S);
          }
        }
      }
      if (farm >= 0 && !a.afield) {
        int &in = barn[(size_t)farm], &out = yard[(size_t)farm];
        const bool full = out >= (int)yards[(size_t)farm].size();
        if ((t->step == LS_thresh && in < kBarnSpots) || full) ++in;
        else a.afield = a.inYard = true, a.pitch = yards[(size_t)farm][(size_t)out++];
      }
      if (herds && a.afield && !a.inYard) grazing.push_back({a.pitch, jobs.occ(a.occ).herd});
      if ((was || a.afield) && a.loc == LOC_work) a.loc = LOC_none;  // off to another place
    }
}

// ============================================================ on call

bool Sim::onCall(const Agent& a, int hour) const {
  const Occupation& oc = jobs.occ(a.occ);
  const bool doctor = oc.later == AT_patients;
  if ((oc.onCall == 0 && !doctor) || a.hallDay || a.patrolDuty || a.spell || !inShift(a, hour) || feuds.prisoner(a)) return false;
  if (doctor) return a.atLeisure && a.workAt == AT_patients && hour >= 11;
  if (feuds.atWar(a.settlement) && jobs.at(a.job).id == "army") return false;  // everybody under arms
  int in = 0;  // hours since the shift began
  while (in < 8 && inShift(a, (hour + 23 - in) % 24)) ++in;
  const int began = (hour + 24 - in) % 24, turns = 8 / oc.onCall;
  // They take turns at the duty, so there is always somebody at the station. At night it is the first hours or the last.
  const uint64_t h = hash64((uint64_t)a.id * 7919u + (uint64_t)day() / 3u);
  const int from = began >= 20 ? (h & 1 ? 0 : 8 - oc.onCall) : oc.onCall * (int)(h % (uint64_t)turns);
  return in < from || in >= from + oc.onCall;
}

void Sim::onCallWage(Agent& a, ThreadDelta& td) {
  streetWage(a, td);
  // that they are there to be called keeps the town as quiet as if they stood guard
  if (jobs.at(a.job).appointed) td.order[a.settlement] += (100.f - world.settlements[a.settlement].safety) / 40.f;
}
