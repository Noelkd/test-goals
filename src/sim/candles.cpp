#include "sim/candles.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/rng.h"
#include "sim/sim.h"
#include "world/roomlamps.h"

namespace {
constexpr int kEvery = 5;            // minutes between two looks at who is up where
constexpr int kDusk = 18 * 60 + 30, kDawn = 6 * 60 + 30;
constexpr int kLeftOn = 23;          // o'clock, until which a light waits for those who are out
constexpr int kBuysFrom = 8, kBuysTo = 18;  // o'clock: when halls and the like see to what they have put by, once an hour
constexpr float kPutBy = 4.f;        // days of use that they have then

bool isHome(const Building& b) { return b.kind == BK_home || b.kind == BK_farmhouse; }

// The homes with somebody to buy candles for them. On many a farm people only work.
std::vector<char> livedIn(const Sim& sim) {
  const std::vector<Building>& all = sim.world.buildings;
  std::vector<char> out(all.size(), 0);
  for (const Agent& a : sim.agents)
    if (a.alive && a.homeB >= 0 && a.homeB < (int)all.size() && isHome(all[(size_t)a.homeB])) out[(size_t)a.homeB] = 1;
  return out;
}

int bundleWant(const Sim& sim) {
  const std::vector<int>& w = sim.econ.wants();
  for (size_t k = 0; k < w.size(); ++k)
    if (w[k] == sim.econ.candles) return (int)k;
  return -1;
}
int each(const Sim& sim) { return std::max(1, 250 / Candles::bundle(sim)); }  // of Agent::wear

bool free(const Agent& a, int32_t m) {
  return a.alive && !a.moving && !a.fetching && !a.onStage && !a.seated && !a.inCombat && !a.spell && !a.aboard && a.travelPhase == 0 && a.activity != ACT_sleep && a.busyUntil <= m && a.chatUntil <= m &&
         a.calledOn <= m && a.deskUntil <= m && a.listening < 0 && a.room >= 0;
}
}  // namespace

bool Candles::darkAt(int t) { return t >= kDusk || t < kDawn; }
int Candles::bundle(const Sim& sim) { return sim.econ.candles < 0 ? 1 : std::max(1, sim.econ.def(sim.econ.candles).bundle); }
int Candles::inBundle(const Sim& sim, uint8_t wear) { return wear == Agent::kNoUse ? 0 : wear / each(sim); }

const Candles::Stick* Candles::stick(int building, int i) const {
  if (building < 0 || building >= (int)houses.size() || i < 0 || i >= (int)houses[(size_t)building].sticks.size()) return nullptr;
  return &houses[(size_t)building].sticks[(size_t)i];
}

float Candles::hoursLeft(const Sim& sim, const Stick& s) const { return s.left * sim.econ.def(sim.econ.candles).burnHours; }

bool Candles::place(int building, int i, float left) {
  if (!stick(building, i) || stick(building, i)->left > 0.f || left <= 0.f) return false;
  houses[(size_t)building].sticks[(size_t)i].left = std::min(1.f, left);
  return true;
}

float Candles::remove(int building, int i) {
  if (!stick(building, i)) return 0.f;
  Stick& s = houses[(size_t)building].sticks[(size_t)i];
  s.burning = false;
  return std::exchange(s.left, 0.f);
}

// New houses come with empty holders. In one that is furnished anew the candles of before stay, as far as there are places.
void Candles::sync(const Sim& sim) {
  const std::vector<Building>& all = sim.world.buildings;
  if (houses.size() != all.size()) houses.resize(all.size());
  for (size_t b = 0; b < all.size(); ++b) {
    House& h = houses[b];
    if (h.rooms == all[b].rooms.size() && h.furniture == all[b].furniture.size()) continue;
    h.rooms = all[b].rooms.size(), h.furniture = all[b].furniture.size();
    const std::vector<Stick> was = std::move(h.sticks);
    h.sticks.clear(), h.hearths = 0;
    const std::vector<RoomLamp> lamps = lampsInside(all[b]);
    for (size_t i = 0; i < lamps.size(); ++i) {
      if (!lamps[i].candle()) {
        h.hearths |= 1u << (lamps[i].room & 31);
        continue;
      }
      Stick s;
      s.lamp = (int16_t)i, s.room = (int8_t)lamps[i].room, s.always = lamps[i].always;
      if (h.sticks.size() < was.size()) s.left = was[h.sticks.size()].left;
      h.sticks.push_back(s);
    }
  }
}

void Candles::found(Sim& sim) {
  houses.clear(), tending_.clear();
  today = last = all = {};
  if (sim.econ.candles < 0) return;
  sync(sim);
  const uint32_t seed = sim.world.params.seed;
  const std::vector<char> lived = livedIn(sim);
  for (size_t b = 0; b < houses.size(); ++b) {
    House& h = houses[b];
    for (size_t i = 0; i < h.sticks.size(); ++i) h.sticks[i].left = 0.08f + 0.92f * hashFloat((int)b, (int)i, seed + 9801u);  // some new, some nearly burnt down
    if (lived[b] || h.sticks.empty()) continue;
    h.used = (sim.world.buildings[b].structureId == "tavern" ? 0.7f : 0.15f) * (float)h.sticks.size();  // GUESS, before the first evening
    h.spare = (int)std::ceil(kPutBy * h.used * (0.3f + 0.7f * hashFloat((int)b, 0, seed + 9802u)));
  }
  burn(sim, 0.f);
}

void Candles::settle(Sim& sim) {
  if (sim.econ.candles < 0) return;
  for (const Tending& t : tending_) sim.agents[(size_t)t.agent].tendUntil = 0;
  tending_.clear();
  burn(sim, 0.f);
}

void Candles::burn(Sim& sim, float hours) {
  sync(sim);
  const int t = sim.minute() % Sim::kMinutesPerDay, hour = t / 60;
  const bool dark = darkAt(t), evening = dark && hour >= 12 && hour < kLeftOn;
  up_.assign(houses.size(), 0);
  if (dark) {
    auto up = [&](int b, int room) { if (b >= 0 && b < (int)up_.size() && room >= 0) up_[(size_t)b] |= 1u << (room & 31); };
    struct Lit { int b, room, home, chamber; };
    static thread_local std::vector<Lit> litKept;
    auto& lit = litKept;
    lit.resize(sim.agents.size());
    Lit* to = lit.data();
    sim.pool.run(sim.agents.size(), 192, [&](size_t from, size_t end, int) {
      for (size_t i = from; i < end; ++i) {
        const Agent& a = sim.agents[i];
        Lit& l = to[i] = {-1, -1, -1, -1};
        if (!a.alive || a.activity == ACT_sleep) continue;
        if (!a.moving) l.b = a.locBuilding, l.room = a.room;
        if (!evening || a.homeB < 0) continue;
        l.home = a.homeB;
        if (hash2(a.homeB, 0, 7304) % 5 < 2 && a.homeB < (int)up_.size()) {  // and in some houses in the bedroom
          const Building& b = sim.world.buildings[(size_t)a.homeB];
          for (size_t r = 0; r < b.rooms.size(); ++r)
            if (b.rooms[r].type == RM_chamber) {
              l.chamber = (int)r;
              break;
            }
        }
      }
    });
    for (const Lit& l : lit) up(l.b, l.room), up(l.home, 0), up(l.home, l.chamber);
    if (sim.player.person != kNoPerson && sim.player.cave < 0) {  // the player at home
      int room = -1;
      const int in = sim.world.insideOf(sim.player.pos.x, sim.player.pos.y, &room, sim.player.floor);
      if (in >= 0 && in == sim.families.person(sim.player.person).home) up(in, room);
    }
  }
  const float use = hours / std::max(0.1f, sim.econ.def(sim.econ.candles).burnHours);
  static thread_local std::vector<Tally> partsKept;
  auto& parts = partsKept;
  constexpr size_t kPart = 256;
  parts.assign(houses.size() / kPart + 1, {});
  sim.pool.run(houses.size(), kPart, [&](size_t from, size_t to, int) {
   Tally& now = parts[from / kPart];
   for (size_t b = from; b < to; ++b) {
    House& h = houses[b];
    uint32_t light = sim.hearths.lit((int)b) ? h.hearths : 0u;
    for (Stick& s : h.sticks) {
      s.burning = s.left > 0.f && (s.always || (up_[b] >> (s.room & 31) & 1u));
      if (!s.burning) continue;
      light |= 1u << (s.room & 31);
      s.left -= use;
      if (s.left > 0.f) continue;
      s.left = 0.f, s.burning = false;
      ++now.burnt, ++h.usedToday;
    }
    if (hours <= 0.f || !up_[b]) continue;
    for (uint32_t rooms = up_[b], r = 0; rooms; rooms >>= 1, ++r)
      if (rooms & 1u) ++(light >> r & 1u ? now.lit : now.dark);
   }
  });
  for (const Tally& p : parts)
    for (Tally* t : {&today, &all}) t->burnt += p.burnt, t->lit += p.lit, t->dark += p.dark;
}

// Whoever is in a house with an empty holder, and has nothing better to do, sees to it: the rooms in use first.
void Candles::send(Sim& sim) {
  const int32_t m = sim.minute();
  const int k = bundleWant(sim), one = each(sim), pack = bundle(sim);
  have_.assign(houses.size(), 0);
  for (size_t b = 0; b < houses.size(); ++b) have_[b] = houses[b].spare;
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  static thread_local std::vector<std::pair<int, int>> bundlesKept;  // where, and how many they have
  auto& bundles = bundlesKept;
  bundles.resize(sim.agents.size());
  std::pair<int, int>* mine = bundles.data();
  sim.sift(some, [&](const Agent& a) {
    auto& [home, n] = mine[a.id] = {-1, 0};
    if (!a.alive) return false;
    if (k >= 0 && (size_t)k < a.wear.size() && a.wear[(size_t)k] > 0 && a.wear[(size_t)k] < one) return true;
    if (a.storeB >= 0 && Sim::stored(a, sim.econ.candles) > 0.f) return true;
    if (k >= 0 && a.homeB >= 0 && a.homeB < (int)have_.size() && (size_t)k < a.wear.size() && a.wear[(size_t)k] != Agent::kNoUse && a.bought != sim.econ.candles) home = a.homeB, n = a.wear[(size_t)k] / one;
    return false;
  });
  for (const auto& [home, n] : bundles)
    if (home >= 0) have_[(size_t)home] += n;
  for (const int i : some) {
    Agent& a = sim.agents[(size_t)i];
    if (k >= 0 && (size_t)k < a.wear.size() && a.wear[(size_t)k] > 0 && a.wear[(size_t)k] < one)  // the stubs of an old one
      a.wear[(size_t)k] = 0, sim.world.settlements[a.settlement].demandToday[(size_t)sim.econ.candles] += 1.f;
    if (k >= 0 && a.homeB >= 0 && a.homeB < (int)have_.size() && (size_t)k < a.wear.size() && a.wear[(size_t)k] != Agent::kNoUse && a.bought != sim.econ.candles) have_[(size_t)a.homeB] += a.wear[(size_t)k] / one;
    if (a.storeB >= 0 && a.storeB < (int)have_.size()) have_[(size_t)a.storeB] += (int)(Sim::stored(a, sim.econ.candles) * (float)pack);
  }
  std::vector<char> seen(houses.size(), 0);
  for (const Tending& t : tending_) seen[(size_t)t.building] = 1;
  sim.sift(some, [&](const Agent& a) {
    const int bi = a.locBuilding;
    if (bi < 0 || bi >= (int)houses.size() || seen[(size_t)bi] || have_[(size_t)bi] <= 0 || !free(a, m)) return false;
    if (!(a.loc == LOC_home && bi == a.homeB) && !(a.loc == LOC_work && bi == a.workB)) return false;
    const std::vector<Stick>& all_ = houses[(size_t)bi].sticks;
    return std::any_of(all_.begin(), all_.end(), [](const Stick& s) { return s.left <= 0.f; });
  });
  for (const int i : some) {
    Agent& a = sim.agents[(size_t)i];
    const int bi = a.locBuilding;
    if (bi < 0 || bi >= (int)houses.size() || seen[(size_t)bi] || have_[(size_t)bi] <= 0 || !free(a, m)) continue;
    if (!(a.loc == LOC_home && bi == a.homeB) && !(a.loc == LOC_work && bi == a.workB)) continue;
    House& h = houses[(size_t)bi];
    int pick = -1;
    for (int i = 0; i < (int)h.sticks.size(); ++i)
      if (h.sticks[(size_t)i].left <= 0.f && (pick < 0 || ((up_[(size_t)bi] >> (h.sticks[(size_t)i].room & 31) & 1u) && !(up_[(size_t)bi] >> (h.sticks[(size_t)pick].room & 31) & 1u)))) pick = i;
    if (pick < 0) {
      seen[(size_t)bi] = 1;
      continue;
    }
    const Building& b = sim.world.buildings[(size_t)bi];
    const RoomLamp lamp = lampsInside(b)[(size_t)h.sticks[(size_t)pick].lamp];
    const Room& r = b.rooms[(size_t)lamp.room];
    // a place beside it, clear of the furniture, on the side they come from if they are in the room
    const Vec2 from = a.room == lamp.room ? b.toLocal(a.x, a.y) : Vec2{(r.u0 + r.u1) * 0.5f, (r.v0 + r.v1) * 0.5f};
    const float first = std::atan2(from.y - lamp.v, from.x - lamp.u);
    Vec2 stand{};
    bool ok = false;
    for (float away : {0.5f, 0.75f, 1.0f, 1.3f})
      for (int q = 0; q < 12 && !ok; ++q) {
        const float turn = first + 0.5236f * (float)((q + 1) / 2) * (q % 2 ? 1.f : -1.f);
        const Vec2 l{lamp.u + away * std::cos(turn), lamp.v + away * std::sin(turn)};
        if (l.x < r.u0 + 0.25f || l.x > r.u1 - 0.25f || l.y < r.v0 + 0.25f || l.y > r.v1 - 0.25f || b.stairs.holds(l) || blockedInside(b, l, 0.22f, true, r.floor)) continue;
        stand = l, ok = true;
      }
    const Vec2 to = ok ? b.toWorld(stand.x, stand.y) : sim.world.roomSpot(b, lamp.room, a.id), light = b.toWorld(lamp.u, lamp.v);
    const float walk = dist({a.x, a.y}, to) + (sim.floorOf(a) != r.floor ? 9.f : 0.f);
    Tending t;
    t.agent = (int)a.id, t.was = a.person, t.building = bi, t.stick = pick, t.until = m + 2 + (int)std::ceil(walk / 2.5f);
    a.busyUntil = a.tendUntil = t.until;
    a.room = a.tendRoom = (int8_t)lamp.room, a.lying = false;
    a.x = to.x, a.y = to.y, a.yaw = std::atan2(light.y - to.y, light.x - to.x);
    tending_.push_back(t);
    seen[(size_t)bi] = 1;
  }
}

bool Candles::fetchOne(Sim& sim, int building) {
  const int k = bundleWant(sim), one = each(sim), res = sim.econ.candles;
  House& h = houses[(size_t)building];
  Agent *bundleOf = nullptr, *maker = nullptr;
  const float part = 1.f / (float)bundle(sim);
  if (listedAt_ != sim.minute() || nextHome_.size() != sim.agents.size() || firstHome_.size() != houses.size()) {
    listedAt_ = sim.minute();
    firstHome_.assign(houses.size(), -1), firstStore_.assign(houses.size(), -1);
    nextHome_.assign(sim.agents.size(), -1), nextStore_.assign(sim.agents.size(), -1);
    for (int i = (int)sim.agents.size() - 1; i >= 0; --i) {
      const Agent& a = sim.agents[(size_t)i];
      if (a.homeB >= 0 && a.homeB < (int)houses.size()) nextHome_[(size_t)i] = firstHome_[(size_t)a.homeB], firstHome_[(size_t)a.homeB] = i;
      if (a.storeB >= 0 && a.storeB < (int)houses.size()) nextStore_[(size_t)i] = firstStore_[(size_t)a.storeB], firstStore_[(size_t)a.storeB] = i;
    }
  }
  for (int i = firstHome_[(size_t)building]; i >= 0; i = nextHome_[(size_t)i]) {
    Agent& a = sim.agents[(size_t)i];
    if (!a.alive) continue;
    if (k >= 0 && (size_t)k < a.wear.size() && a.wear[(size_t)k] != Agent::kNoUse && a.wear[(size_t)k] >= one && a.bought != res &&
        (!bundleOf || a.wear[(size_t)k] < bundleOf->wear[(size_t)k])) bundleOf = &a;  // the one that is begun
  }
  for (int i = firstStore_[(size_t)building]; i >= 0; i = nextStore_[(size_t)i]) {
    Agent& a = sim.agents[(size_t)i];
    if (!a.alive) continue;
    if (Sim::stored(a, res) >= part && (!maker || Sim::stored(a, res) > Sim::stored(*maker, res))) maker = &a;
  }
  if (bundleOf) {
    uint8_t& w = bundleOf->wear[(size_t)k];
    w = (uint8_t)(w - one);
    if (w < one) w = 0, sim.world.settlements[bundleOf->settlement].demandToday[(size_t)res] += 1.f;
    return true;
  }
  if (maker) return Sim::stow(*maker, res, -part), true;
  if (h.spare <= 0) return false;
  --h.spare;
  return true;
}

// Where nobody lives who would buy them: the guild pays for its hall, the house for the manor, the town for its offices, and
// for a workshop or a tavern whoever has most coin of those who work there.
void Candles::restock(Sim& sim) {
  const int res = sim.econ.candles, pack = bundle(sim);
  const std::vector<Building>& all_ = sim.world.buildings;
  const std::vector<char> lived = livedIn(sim);
  std::vector<Agent*> payer(houses.size(), nullptr);
  std::vector<char> posts(houses.size(), 0);
  for (Agent& a : sim.agents) {
    if (!a.alive || a.workB < 0 || a.workB >= (int)houses.size() || lived[(size_t)a.workB] || a.hallDay) continue;
    if (sim.salaried(sim.jobs.occ(a.occ))) posts[(size_t)a.workB] = 1;
    Agent*& p = payer[(size_t)a.workB];
    if (!p || a.coin > p->coin) p = &a;
  }
  for (size_t b = 0; b < houses.size(); ++b) {
    House& h = houses[b];
    if (h.sticks.empty() || lived[b] || (isHome(all_[b]) && !payer[b])) continue;  // nobody uses a house that stands empty
    int empty = 0;
    for (const Stick& s : h.sticks) empty += s.left <= 0.f;
    const int sid = all_[b].settlement;
    const int lacks = empty + (int)std::ceil(kPutBy * h.used) - (b < have_.size() ? have_[b] : h.spare);
    if (lacks <= 0 || (sim.hour() > kBuysFrom && (float)lacks < kPutBy * h.used * 0.5f)) continue;  // later in the day only if they run low
    const int want = (lacks + pack - 1) / pack;
    Settlement& town = sim.world.settlements[(size_t)sid];
    const float price = sim.priceOf(sid, res);
    int seat = -1;
    for (size_t i = 0; i < sim.nobility.seats.size(); ++i)
      if (sim.nobility.houses[(size_t)sim.nobility.seats[i].house].manor == (int)b) seat = (int)i;
    double* chest = nullptr;
    Agent* pays = nullptr;
    if (seat >= 0) chest = &sim.nobility.seats[(size_t)seat].coffer;
    else if (all_[b].kind == BK_guildhall && all_[b].job >= 0) {
      const size_t p = (size_t)sid * (size_t)sim.jobs.count() + (size_t)all_[b].job;
      if (p < sim.planning.purses.size() && sim.planning.purses[p] >= price) chest = &sim.planning.purses[p];
    }
    if (!chest && payer[b] && !posts[b]) pays = payer[b];
    if (!chest && !pays) chest = &town.treasury;
    const double purse = pays ? (double)sim.toSpare(*pays) : *chest;
    const int can = std::min(want, (int)std::max(0.0, purse / price));
    if (can <= 0) continue;
    town.demandToday[(size_t)res] += (float)can;
    float& stock = town.marketStock[(size_t)res];
    const int n = std::min(can, (int)stock);
    if (n <= 0) continue;
    const double cost = (double)n * price;
    stock -= (float)n, town.marketCoin += cost;
    if (pays) pays->coin -= (float)cost;
    else *chest -= cost;
    sim.retail_[(size_t)sid * (size_t)sim.econ.count() + (size_t)res] += (float)n;
    sim.daySold_ += cost;
    h.spare += n * pack;
    today.bought += n, all.bought += n, today.spent += cost, all.spent += cost;
  }
}

void Candles::minute(Sim& sim) {
  if (sim.econ.candles < 0) return;
  const int32_t m = sim.minute();
  for (size_t i = 0; i < tending_.size();) {
    const Tending t = tending_[i];
    if (m < t.until) {
      ++i;
      continue;
    }
    tending_[i] = tending_.back(), tending_.pop_back();
    Agent& a = sim.agents[(size_t)t.agent];
    if (!a.alive || a.person != t.was || a.locBuilding != t.building || a.moving) continue;  // called away
    if (!stick(t.building, t.stick) || stick(t.building, t.stick)->left > 0.f || !fetchOne(sim, t.building)) continue;
    place(t.building, t.stick);
    ++today.placed, ++all.placed;
  }
  if (m % kEvery != 0) return;
  burn(sim, (float)kEvery / 60.f);
  send(sim);
  if (m % 60 == 0 && sim.hour() >= kBuysFrom && sim.hour() <= kBuysTo) restock(sim);
}

void Candles::night(Sim& sim) {
  for (House& h : houses) h.used += ((float)h.usedToday > h.used ? 0.5f : 0.1f) * ((float)h.usedToday - h.used), h.usedToday = 0;
  last = today, today = {};
}
