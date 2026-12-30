#include "wild/town_animals.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"

// GUESS: distances, paces and tempers are first guesses, to be tuned by watching them.
namespace wild {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kGap = 1.5f;        // metres a pet keeps behind its owner
constexpr float kLeftBehind = 45.f; // a pet of the player that is further away than this catches up unseen

float yawTo(Vec2 from, Vec2 to) { return std::atan2(to.y - from.y, to.x - from.x); }
float wrap(float a) { return a - 2.f * kPi * std::round(a / (2.f * kPi)); }
float hourOf(const Sim& sim) { return (float)sim.hour() + (float)sim.minuteOfHour() / 60.f; }
Vec2 stepOf(const Building& b) { return {b.doorX + std::cos(b.rot) * 1.2f, b.doorY + std::sin(b.rot) * 1.2f}; }
bool dark(float hour) { return hour >= 21.f || hour < 5.5f; }

// Beside the door, out of the way of those who go in and out.
Vec2 besideDoor(const World& w, const Building& b, uint32_t key) {
  if (b.rooms.empty()) return stepOf(b);
  const float side = key & 1 ? 1.f : -1.f;
  for (float s : {side, -side}) {
    const Vec2 q = b.toWorld(s * (doorHalf(b) + 0.7f), b.d * 0.5f + 0.75f);
    if (!w.blocked(q.x, q.y, 0.3f)) return q;
  }
  return stepOf(b);
}
}  // namespace

Species speciesOf(uint8_t k) { return k == PK_cat ? SP_cat : (k == PK_dog ? SP_dog : SP_mouse); }

bool TownAnimals::nearBy(const World& w, Vec2 p, float radius) { return !w.blocked(p.x, p.y, radius) && w.insideOf(p.x, p.y) < 0 && w.surfaceAt(p.x, p.y) > 0.3f; }

bool TownAnimals::prowls(const Pet& p, float hour) {
  const float own = hashFloat((int)p.id, 1, 6611);  // not all on one stroke of the clock
  return p.kind == PK_cat && (hour >= 20.3f + 0.6f * own || hour < 4.8f + own);
}

// By day some cats sit on the doorstep instead of sleeping indoors.
bool TownAnimals::outdoors(const Sim& sim, const Pet& p) const {
  const float hour = hourOf(sim);
  if (p.kind != PK_cat) return false;
  return prowls(p, hour) || (hour > 9.f + hashFloat((int)p.id, 2, 6611) && hour < 17.f && hashFloat((int)p.id, sim.day(), 6612) < 0.35f);
}

const TownAnimal* TownAnimals::find(uint32_t pet) const {
  for (const TownAnimal& t : all_)
    if (t.pet == pet) return &t;
  return nullptr;
}

float TownAnimals::scoreOf(const Player& pl, Vec2 at) {
  const float d = dist(pl.pos, at);
  const float along = d > 0.01f ? ((at.x - pl.pos.x) * std::cos(pl.yaw) + (at.y - pl.pos.y) * std::sin(pl.yaw)) / d : 1.f;
  return along < 0.55f ? 1e9f : d + 3.f * (1.f - along);
}

const TownAnimal* TownAnimals::inFront(const Sim& sim, float* score) const {
  const Player& pl = sim.player;
  if (pl.cave >= 0 || pl.floor != 0) return nullptr;
  const int in = sim.world.insideOf(pl.pos.x, pl.pos.y);
  const TownAnimal* best = nullptr;
  float bs = 1e8f;
  for (const TownAnimal& t : all_) {
    if (t.hidden || t.building != in || dist(t.a.f.pos, pl.pos) > kReach) continue;
    if (const float s = scoreOf(pl, t.a.f.pos); s < bs) bs = s, best = &t;
  }
  if (score) *score = bs;
  return best;
}

void TownAnimals::stay(TownAnimal& t, Mood m, double lasts) {
  t.route.clear(), t.next = 0;
  t.trailing = false, t.prey = 0;
  t.rest = m, t.until = clock_ + lasts;
}

void TownAnimals::greet(uint32_t pet, Vec2 by) {
  for (TownAnimal& t : all_) {
    if (t.pet != pet) continue;
    stay(t, MD_sit, 5.0);
    t.a.mood = MD_sit, t.a.speed = 0;
    t.a.f.yaw = yawTo(t.a.f.pos, by);
  }
}

// ============================================================ who is here

int TownAnimals::leaderOf(const Sim& sim, const Crowd& crowd, const Pet& p, int home) const {
  if (p.owner == kNoPerson) return TownAnimal::kNobody;
  if (p.owner == sim.player.person) return p.along || home < 0 ? TownAnimal::kPlayer : TownAnimal::kNobody;
  if (p.kind != PK_dog) return TownAnimal::kNobody;
  const int i = sim.families.person(p.owner).agent;
  if (i < 0) return TownAnimal::kNobody;
  const Agent& a = sim.agents[(size_t)i];
  const Body* b = a.alive && !a.aboard && a.spell == Agent::Free ? crowd.bodyOf(i) : nullptr;
  return b && (home < 0 || b->building != home) ? i : TownAnimal::kNobody;
}

TownAnimals::Leader TownAnimals::where(const Sim& sim, const Crowd& crowd, int leader) const {
  Leader l;
  if (leader == TownAnimal::kPlayer) {
    const Player& pl = sim.player;
    l.any = true, l.pos = pl.pos, l.yaw = pl.yaw, l.floor = pl.floor;
    l.building = sim.world.insideOf(pl.pos.x, pl.pos.y);
    l.lost = pl.cave >= 0 || pl.floor > 0;  // where no pet goes
  } else if (const Body* b = leader >= 0 ? crowd.bodyOf(leader) : nullptr) {
    l.any = true, l.pos = b->pos, l.yaw = b->yaw, l.building = b->building, l.floor = b->floor;
  }
  return l;
}

// Where an animal is that nobody has watched so far.
void TownAnimals::place(const Sim& sim, const Crowd& crowd, const Pet& p, TownAnimal& t) const {
  const World& w = sim.world;
  const int home = sim.pets.homeOf(sim, p);
  t.leader = leaderOf(sim, crowd, p, home);
  t.building = -1;
  Vec2 at = p.haunt;
  if (t.leader != TownAnimal::kNobody) {
    const Leader l = where(sim, crowd, t.leader);
    at = l.pos;
    if (l.building >= 0 && t.leader != TownAnimal::kPlayer) {
      at = besideDoor(w, w.buildings[(size_t)l.building], p.id);
    } else {
      for (float a : {2.6f, -2.6f, 1.6f, -1.6f, 0.6f, -0.6f}) {
        const Vec2 q{l.pos.x + std::cos(l.yaw + a) * kGap, l.pos.y + std::sin(l.yaw + a) * kGap};
        if (w.blocked(q.x, q.y, 0.3f) || w.insideOf(q.x, q.y) != l.building || w.onStairs(q.x, q.y) || (l.building < 0 && !w.clearLine(l.pos, q))) continue;
        at = q;
        break;
      }
    }
  } else if (home >= 0) {
    const Building& b = w.buildings[(size_t)home];
    at = outdoors(sim, p) ? besideDoor(w, b, p.id) : w.roomSpot(b, 0, p.id * 7u);
  }
  t.a.f.pos = at;
  t.a.f.yaw = 2.f * kPi * hashFloat((int)p.id, 3, 6613);
  t.building = w.insideOf(at.x, at.y);
}

void TownAnimals::sync(const Sim& sim, const Crowd& crowd, bool fresh) {
  minute_ = sim.minute(), from_ = sim.player.pos;
  if (fresh) all_.clear();
  auto reach = [](const Pet& p, int building) { return building >= 0 ? kWakeInside : (p.kind == PK_mouse ? kWakeMouse : kWake); };
  std::vector<uint32_t> here;
  for (size_t i = 0; i < all_.size();) {
    const TownAnimal& t = all_[i];
    const Pet* p = sim.pets.find(t.pet);
    if (p && (t.leader == TownAnimal::kPlayer || dist(t.a.f.pos, from_) < reach(*p, t.leader >= 0 ? -1 : t.building) + 20.f)) {
      here.push_back(t.pet), ++i;
      continue;
    }
    here.push_back(t.pet);  // gone from sight: not back at its door in the same breath
    if (i + 1 < all_.size()) all_[i] = std::move(all_.back());
    all_.pop_back();
  }
  std::sort(here.begin(), here.end());
  for (const Pet& p : sim.pets.all()) {
    if (std::binary_search(here.begin(), here.end(), p.id)) continue;
    // most are far away: leave those out before looking closer
    if (p.owner == kNoPerson && dist2(p.haunt, from_) > kWake * kWake) continue;
    if (p.owner != kNoPerson) {
      const int home = sim.pets.homeOf(sim, p);
      if (leaderOf(sim, crowd, p, home) == TownAnimal::kNobody && (home < 0 || dist2({sim.world.buildings[(size_t)home].x, sim.world.buildings[(size_t)home].y}, from_) > kWake * kWake)) continue;
    }
    TownAnimal t;
    t.pet = p.id;
    place(sim, crowd, p, t);
    if (dist(t.a.f.pos, from_) > reach(p, t.building)) continue;
    t.a.id = 0xE0000000u + p.id;
    t.a.species = speciesOf(p.kind);
    t.a.male = p.male, t.a.size = p.size, t.a.coat = p.coat;
    t.rest = t.leader == TownAnimal::kNobody && p.kind != PK_mouse ? MD_lie : MD_sit;
    t.a.mood = t.rest;
    t.still = clock_ - 60.0 * hashFloat((int)p.id, 4, 6614);
    t.until = clock_ + 12.0 * hashFloat((int)p.id, 5, 6614);
    all_.push_back(std::move(t));
  }
}

void TownAnimals::reset(const Sim& sim, const Crowd& crowd) {
  rng_ = Rng::fromSeed(sim.world.params.seed, 6602);
  clock_ = 0;
  player_ = sim.player.pos, playerPace_ = 0;
  eaten_.clear();
  sync(sim, crowd, true);
}

// ============================================================ getting about

// The way to a place, `into` a building or, with -1, out of doors. In town it goes by the streets.
void TownAnimals::way(const Sim& sim, TownAnimal& t, int town, Vec2 to, int into) const {
  const World& w = sim.world;
  t.route.clear(), t.next = 0;
  t.trailing = false;
  Vec2 at = t.a.f.pos;
  if (into >= 0 && t.building == into) return w.indoorRoute(w.buildings[(size_t)into], at, to, t.route);
  int from = -1, node = -1;
  if (t.building >= 0) {
    const Building& b = w.buildings[(size_t)t.building];
    w.indoorRoute(b, at, {b.doorX, b.doorY}, t.route);
    at = stepOf(b);
    t.route.push_back(at);
    if (b.settlement == town) from = b.doorNode;
  }
  Vec2 out = to;
  if (into >= 0) out = stepOf(w.buildings[(size_t)into]), node = w.buildings[(size_t)into].settlement == town ? w.buildings[(size_t)into].doorNode : -1;
  if (dist2(at, out) > 60.f * 60.f || !w.clearLine(at, out)) {
    const int village = w.villageNear(town, at), toVillage = w.villageNear(town, out);
    const Settlement &s = w.place(town, village), &z = w.place(town, toVillage);
    std::vector<Vec2> streets{at};
    if (!s.streets.empty() && !z.streets.empty() && dist(at, s.center) < s.radius * 1.4f && dist(out, z.center) < z.radius * 1.4f)
      w.way(town, village, from >= 0 ? from : sim.nearestStreetNode(s, at.x, at.y), toVillage, node >= 0 ? node : sim.nearestStreetNode(z, out.x, out.y), streets);
    streets.push_back(out);
    w.straighten(streets);
    t.route.insert(t.route.end(), streets.begin() + 1, streets.end());
  } else {
    t.route.push_back(out);
  }
  if (into >= 0) {
    const Building& b = w.buildings[(size_t)into];
    t.route.push_back({b.doorX, b.doorY});
    w.indoorRoute(b, t.route.back(), to, t.route);
  }
}

void TownAnimals::walk(const Sim& sim, TownAnimal& t, float minutes) {
  Animal& a = t.a;
  const Vec2 was = a.f.pos;
  float left = t.next < t.route.size() ? t.pace * minutes : 0.f, yaw = a.f.yaw;
  while (left > 0.f && t.next < t.route.size()) {
    const Vec2 to = t.route[t.next];
    const float d = dist(a.f.pos, to);
    if (d > 0.02f) yaw = yawTo(a.f.pos, to);
    if (d > left) {
      a.f.pos = a.f.pos + (to - a.f.pos) * (left / d);
      left = 0;
    } else {
      a.f.pos = to, left -= d, ++t.next;
    }
  }
  const Kind& k = kind(a.species);
  const float went = dist(was, a.f.pos), pace = std::min(k.run * 1.1f, minutes > 0.f ? t.pace * (went > 1e-5f ? 1.f : 0.f) : 0.f);
  a.speed += (pace - a.speed) * std::min(1.f, minutes * 9.f);
  if (a.speed < 0.03f) a.speed = 0;
  a.f.vel = went > 1e-5f ? (a.f.pos - was) * (1.f / minutes) : Vec2{};
  const float most = (a.species == SP_mouse ? 16.f : 9.f) * minutes;
  a.f.yaw = wrap(a.f.yaw + std::clamp(wrap(yaw - a.f.yaw), -most, most));
  const float leg = k.height * a.size;
  a.stride = std::fmod(a.stride + std::min(went, 1.f) * 2.f * kPi / (leg * (1.35f + 0.30f * a.speed / std::sqrt(leg))), 2.f * kPi);
  if (went > 1e-5f) {
    t.building = sim.world.insideOf(a.f.pos.x, a.f.pos.y);
    t.still = clock_;
    a.mood = a.speed > k.walk * 2.2f ? MD_flee : MD_roam;
  } else if (t.next >= t.route.size()) {
    a.mood = t.rest;
  }
  if (!t.trailing && t.next >= t.route.size()) t.route.clear(), t.next = 0;
  if (t.next > 60) t.route.erase(t.route.begin(), t.route.begin() + (std::ptrdiff_t)t.next), t.next = 0;
}

// ============================================================ what they do

// In the footsteps of its owner, who found the way through doors and round corners.
void TownAnimals::follow(const Sim& sim, TownAnimal& t, const Pet& p, const Leader& l, float minutes) {
  const World& w = sim.world;
  const Kind& k = kind(t.a.species);
  const bool own = t.leader == TownAnimal::kPlayer;
  if (l.building >= 0 && !own) {  // it is not let in
    if (t.waitsAt != l.building) {
      way(sim, t, w.buildings[(size_t)l.building].settlement, besideDoor(w, w.buildings[(size_t)l.building], p.id), -1);
      t.waitsAt = l.building, t.pace = 2.8f;
    }
    if (t.route.empty()) t.rest = clock_ - t.still > 12.0 ? MD_lie : MD_sit;
    return;
  }
  t.waitsAt = -1;
  if (!l.lost) {
    const float moved = dist(l.pos, t.lead);
    if (own && (dist(t.a.f.pos, l.pos) > kLeftBehind || (t.trailing && moved > 15.f))) {  // the player runs faster, and can be anywhere at once
      size_t i = t.route.size();
      float behind = 0;
      if (t.trailing && moved < 15.f)
        while (i > t.next + 1 && behind < 18.f) --i, behind += dist(t.route[i], t.route[i - 1]);
      if (behind >= 18.f) {
        t.a.f.pos = t.route[i - 1], t.next = i;
      } else {
        Vec2 spot = l.pos;
        for (float a : {kPi, 2.4f, -2.4f, 1.6f, -1.6f}) {
          const Vec2 at{l.pos.x + std::cos(l.yaw + a) * kGap, l.pos.y + std::sin(l.yaw + a) * kGap};
          if (w.blocked(at.x, at.y, 0.3f) || w.insideOf(at.x, at.y) != l.building) continue;
          spot = at;
          break;
        }
        t.a.f.pos = spot;
        t.route.clear(), t.next = 0;
        t.trailing = true, t.lead = t.a.f.pos;
      }
      t.building = w.insideOf(t.a.f.pos.x, t.a.f.pos.y);
    } else if (!t.trailing) {
      const Settlement* s = w.settlementNear(t.a.f.pos.x, t.a.f.pos.y, 0.f);
      way(sim, t, s ? s->id : p.town, l.pos, l.building);
      t.trailing = true, t.lead = l.pos;
    } else if (moved > 0.6f) {
      t.route.push_back(l.pos), t.lead = l.pos;
    }
  }
  // how far there is to go
  float left = 0;
  Vec2 at = t.a.f.pos;
  for (size_t i = t.next; i < t.route.size() && left < 60.f; ++i) left += dist(at, t.route[i]), at = t.route[i];
  const bool going = t.pace > 0.f;
  // where the owner stands about, the trail may double back on itself: beside them is near enough
  const bool beside = t.building == l.building && dist(t.a.f.pos, l.pos) < kGap && dist(t.a.f.pos, t.lead) < kGap + 0.5f;
  // the trail cuts corners a little: not there
  if ((beside || left < kGap || (!going && left < kGap + 0.8f)) && (left < 0.05f || !w.blocked(t.a.f.pos.x, t.a.f.pos.y, 0.05f, false))) {
    t.pace = 0;
    if (beside) t.next = t.route.size();
    const double idle = clock_ - t.still;
    t.rest = idle > 30.0 ? MD_lie : (idle > 4.0 ? MD_sit : MD_alert);
    if (idle < 5.0) t.a.f.yaw = wrap(t.a.f.yaw + std::clamp(wrap(yawTo(t.a.f.pos, l.pos) - t.a.f.yaw), -4.f * minutes, 4.f * minutes));
    if (t.a.speed == 0.f) t.a.mood = t.rest;
  } else {
    t.pace = std::clamp((left - kGap) * 1.6f, 0.9f, k.run);
    if (!own) t.pace = std::min(t.pace, 6.f);
  }
}

// About the house.
void TownAnimals::potter(const Sim& sim, TownAnimal& t, const Pet& p, int home) {
  const World& w = sim.world;
  const Building& b = w.buildings[(size_t)home];
  const Kind& k = kind(t.a.species);
  if (t.building != home) {
    if (t.route.empty() || !t.homing) way(sim, t, b.settlement, w.roomSpot(b, 0, p.id * 7u), home), t.pace = p.kind == PK_mouse ? k.walk * 3.f : 2.2f;
    t.homing = true;
    t.rest = MD_lie, t.until = clock_ + 20.0;
    return;
  }
  t.homing = false;
  if (!t.route.empty() || clock_ < t.until) return;
  const bool asleep = p.kind == PK_dog && dark(hourOf(sim));
  if (!asleep && rng_.chance(p.kind == PK_mouse ? 0.7f : 0.3f)) {
    way(sim, t, b.settlement, w.roomSpot(b, 0, (uint32_t)rng_.next()), home);
    t.pace = p.kind == PK_mouse ? 1.6f : k.walk;
  }
  t.rest = asleep || rng_.chance(p.kind == PK_mouse ? 0.1f : 0.65f) ? MD_lie : (rng_.chance(0.6f) ? MD_sit : MD_graze);
  t.until = clock_ + (p.kind == PK_mouse ? rng_.range(2.f, 9.f) : rng_.range(12.f, 45.f));
}

// From corner to corner within `range` of a place, with rests.
void TownAnimals::prowl(const Sim& sim, TownAnimal& t, int town, Vec2 base, float range) {
  if (!t.route.empty() || clock_ < t.until) return;
  const World& w = sim.world;
  const Kind& k = kind(t.a.species);
  const Settlement& s = w.place(town, w.villageNear(town, base));
  bool found = false;
  for (int n = 0; n < 12 && !found; ++n) {
    Vec2 to;
    if (range > 12.f && !s.streets.empty() && dist(base, s.center) < s.radius * 1.4f && n < 9) {
      to = rng_.pick(s.streets).p;
      if (dist2(to, base) > range * range || dist2(to, t.a.f.pos) < 25.f) continue;
      const float a = 2.f * kPi * rng_.f(), r = rng_.range(1.f, 3.f);
      to = {to.x + std::cos(a) * r, to.y + std::sin(a) * r};
      if (!nearBy(w, to, 0.35f)) continue;
    } else {
      const float a = 2.f * kPi * rng_.f(), r = std::min(range, 12.f) * std::sqrt(rng_.f());
      to = {base.x + std::cos(a) * r, base.y + std::sin(a) * r};
      if (!nearBy(w, to, 0.35f) || (n < 10 && t.building < 0 && !w.clearLine(t.a.f.pos, to))) continue;
    }
    way(sim, t, town, to, -1);
    found = true;
  }
  t.pace = k.walk * (rng_.chance(0.3f) ? 2.f : 1.15f);
  t.rest = rng_.chance(0.55f) ? MD_sit : (rng_.chance(0.6f) ? MD_graze : MD_alert);
  t.until = clock_ + rng_.range(4.f, 16.f);
}

void TownAnimals::mouse(const Sim& sim, const Crowd& crowd, TownAnimal& t, const Pet& p) {
  const Vec2 at = t.a.f.pos;
  const bool in = dist2(at, p.haunt) < 0.05f * 0.05f;
  if (!t.hidden && clock_ >= t.look) {
    t.look = clock_ + 0.2;
    bool fright = dist2(at, sim.player.pos) < 4.f * 4.f && playerPace_ > 6.f;  // somebody running; a slow walker may come near
    for (const TownAnimal& o : all_)
      if (!fright && o.a.species == SP_cat && o.building < 0 && o.a.speed > 0.f && dist2(o.a.f.pos, at) < (o.prey == t.pet ? 25.f : 6.f)) fright = true;
    if (!fright) {
      const Body* b = crowd.nearest(at, 1.1f, nullptr, -1);
      fright = b && b->walking;
    }
    if (fright && !in) {
      t.route = {p.haunt}, t.next = 0;
      t.pace = kind(SP_mouse).run;
      t.rest = MD_graze, t.until = clock_;
      t.prey = 1;  // of others: it runs for its life
    } else if (fright) {
      t.hidden = true, t.until = clock_ + rng_.range(8.f, 40.f);
    }
  }
  if (!t.route.empty()) return;
  if (t.prey) {
    t.prey = 0;
    t.hidden = true, t.until = clock_ + rng_.range(10.f, 40.f);
    return;
  }
  if (clock_ < t.until) return;
  if (t.hidden && !dark(hourOf(sim)) && rng_.chance(0.4f)) {  // they are bolder at night
    t.until = clock_ + rng_.range(5.f, 20.f);
    return;
  }
  t.hidden = false;
  if (in && rng_.chance(0.25f)) {
    t.hidden = true, t.until = clock_ + rng_.range(4.f, 25.f);
    return;
  }
  const World& w = sim.world;
  Vec2 to = p.haunt;
  for (int n = 0; n < 5; ++n) {
    const float a = 2.f * kPi * rng_.f(), r = rng_.range(0.5f, 4.5f);
    const Vec2 q{p.haunt.x + std::cos(a) * r, p.haunt.y + std::sin(a) * r};
    if (!nearBy(w, q, 0.15f) || !w.clearLine(p.haunt, q) || !w.clearLine(at, q)) continue;
    to = q;
    break;
  }
  t.route = {to}, t.next = 0;
  t.pace = rng_.range(1.f, 2.2f);
  t.rest = rng_.chance(0.6f) ? MD_graze : MD_sit;
  t.until = clock_ + rng_.range(1.5f, 7.f);
}

// True while it is busy with a mouse.
bool TownAnimals::hunt(Sim& sim, TownAnimal& t) {
  if (t.building >= 0) return t.prey = 0, false;
  const Vec2 at = t.a.f.pos;
  if (!t.prey) {
    if (clock_ < t.look) return false;
    if (t.rest == MD_sit && clock_ < t.until && t.route.empty()) return false;  // has just lost one
    t.look = clock_ + 0.7;
    for (const TownAnimal& m : all_) {
      if (m.a.species != SP_mouse || m.hidden || m.building >= 0 || dist2(m.a.f.pos, at) > 100.f) continue;
      const Pet* p = sim.pets.find(m.pet);
      if (!p || p->owner != kNoPerson || !rng_.chance(0.2f) || !sim.world.clearLine(at, m.a.f.pos)) continue;
      t.prey = m.pet, t.until = clock_ + 7.0;
      t.trailing = false;
      break;
    }
    if (!t.prey) return false;
  }
  const TownAnimal* m = find(t.prey);
  if (!m || m->hidden || clock_ > t.until || !sim.world.clearLine(at, m->a.f.pos)) {  // got away
    stay(t, MD_sit, 14.0);
    return true;
  }
  const float d = dist(at, m->a.f.pos);
  if (d < 0.35f) {
    eaten_.push_back(t.prey);
    stay(t, MD_graze, 12.0);
    return true;
  }
  t.route = {m->a.f.pos}, t.next = 0;
  t.pace = d > 5.f ? 0.8f : kind(SP_cat).run * 0.62f;  // stalks first, then darts
  return true;
}

void TownAnimals::think(Sim& sim, const Crowd& crowd, TownAnimal& t, const Pet& p, float minutes) {
  const int home = sim.pets.homeOf(sim, p), leader = leaderOf(sim, crowd, p, home);
  if (leader != t.leader) {  // adopted, sent home, or its owner has come or gone
    if (t.trailing || t.leader != TownAnimal::kNobody) t.route.clear(), t.next = 0;
    t.leader = leader, t.trailing = t.homing = false, t.waitsAt = -1;
    t.until = std::min(t.until, clock_ + 0.5), t.pace = 0;
    if (p.kind == PK_mouse) t.hidden = false, t.prey = 0;
  }
  const float hour = hourOf(sim);
  if (leader == TownAnimal::kPlayer) {
    const Leader l = where(sim, crowd, leader);
    if (p.kind == PK_mouse) {  // rides in a pocket and comes out indoors
      const bool out = l.building >= 0 && !l.lost;
      if (!out || t.building != l.building || t.hidden) t.route.clear(), t.next = 0, t.a.f.pos = l.pos, t.building = l.building, t.a.speed = 0;
      t.hidden = !out;
      if (out) potter(sim, t, p, l.building);
      return;
    }
    if (prowls(p, hour) && l.building < 0 && t.building < 0 && !l.lost && dist(t.a.f.pos, l.pos) < 22.f) {
      if (t.trailing) t.route.clear(), t.next = 0, t.trailing = false;
      if (!hunt(sim, t)) prowl(sim, t, std::max(0, sim.player.settlement), l.pos, 11.f);
      return;
    }
    if (clock_ < t.until && dist(t.a.f.pos, l.pos) < 4.f) return;  // being stroked
    return follow(sim, t, p, l, minutes);
  }
  if (leader != TownAnimal::kNobody) {
    if (clock_ >= t.until || dist(t.a.f.pos, sim.player.pos) > 4.f) follow(sim, t, p, where(sim, crowd, leader), minutes);
    return;
  }
  // the player comes up to it, slowly: it stops to see what they want
  if (p.kind != PK_mouse && !t.prey) {
    const Vec2 pl = sim.player.pos;
    const float d = dist(t.a.f.pos, pl);
    if (clock_ >= t.meetAgain && d < 3.4f && playerPace_ < 6.f && sim.player.floor == 0 && sim.player.cave < 0 && t.building == sim.world.insideOf(pl.x, pl.y)) {
      stay(t, MD_sit, 10.0);
      t.homing = false, t.meetAgain = clock_ + 30.0;
    }
    if (clock_ < t.meetAgain - 20.0) {
      if (d < 5.f) t.a.f.yaw = wrap(t.a.f.yaw + std::clamp(wrap(yawTo(t.a.f.pos, pl) - t.a.f.yaw), -4.f * minutes, 4.f * minutes));
      return;
    }
  }
  if (home >= 0) {
    if (p.kind != PK_cat || !outdoors(sim, p)) return potter(sim, t, p, home);
    t.homing = false;
    if (hunt(sim, t)) return;
    const Vec2 step = besideDoor(sim.world, sim.world.buildings[(size_t)home], p.id);
    return prowl(sim, t, sim.world.buildings[(size_t)home].settlement, step, prowls(p, hour) ? kRange : 3.f);
  }
  if (p.kind == PK_mouse) return mouse(sim, crowd, t, p);
  if (p.kind == PK_cat) {
    if (hunt(sim, t)) return;
    if (prowls(p, hour)) return prowl(sim, t, p.town, p.haunt, kRange);
  } else if (!dark(hour)) {
    return prowl(sim, t, p.town, p.haunt, 130.f);
  }
  // resting in its corner
  if (!t.route.empty() || clock_ < t.until) return;
  if (dist(t.a.f.pos, p.haunt) > 6.f) way(sim, t, p.town, p.haunt, -1), t.pace = 1.6f;
  else if (rng_.chance(0.25f)) prowl(sim, t, p.town, p.haunt, 5.f);
  t.rest = rng_.chance(0.7f) ? MD_lie : MD_sit;
  t.until = clock_ + rng_.range(15.f, 60.f);
}

void TownAnimals::update(Sim& sim, const Crowd& crowd, float minutes) {
  if (minutes <= 0.f) return;
  clock_ += minutes;
  const float moved = dist(sim.player.pos, player_);
  playerPace_ += ((moved < 5.f ? moved / minutes : 0.f) - playerPace_) * std::min(1.f, minutes * 8.f);
  player_ = sim.player.pos;
  if (sim.minute() != minute_ || dist2(from_, player_) > 8.f * 8.f) sync(sim, crowd, false);
  for (TownAnimal& t : all_) {
    const Pet* p = sim.pets.find(t.pet);
    if (!p) continue;  // gone at the next minute
    think(sim, crowd, t, *p, minutes);
    walk(sim, t, minutes);
    if (t.building < 0 && !t.hidden && t.a.speed == 0.f && sim.world.blocked(t.a.f.pos.x, t.a.f.pos.y, 0.05f, false)) {
      // it stopped against the edge of a well: clear of it; or halfway through something, on its way past: out on the nearest side
      bool clear = false;
      for (const float r : {0.12f, 0.3f, 0.6f, 1.f, 1.5f, 2.2f, 3.2f, 4.5f}) {
        for (int k = 0; k < 16 && !clear; ++k) {
          const float a = (float)k * kPi / 8.f;
          const Vec2 q{t.a.f.pos.x + std::cos(a) * r, t.a.f.pos.y + std::sin(a) * r};
          if (sim.world.blocked(q.x, q.y, 0.06f, false)) continue;
          clear = true;
          if (r <= 0.3f) t.a.f.pos = q;
          else t.route = {q}, t.next = 0, t.trailing = false, t.pace = t.a.speed = kind(t.a.species).walk * 1.5f;
        }
        if (clear) break;
      }
    }
    // nobody treads on them
    const float room = 0.3f + kind(t.a.species).bodyHalf * 0.8f, d = dist(t.a.f.pos, player_);
    if (t.hidden || t.a.species == SP_mouse || t.a.speed > 0.f || d > room || d < 0.01f || sim.player.floor > 0) continue;
    const Vec2 q = player_ + (t.a.f.pos - player_) * (room / d);
    if (!sim.world.blocked(q.x, q.y, 0.2f) && sim.world.insideOf(q.x, q.y) == t.building) t.a.f.pos = q;
  }
  for (uint32_t id : eaten_) {
    sim.pets.caught(id);
    all_.erase(std::remove_if(all_.begin(), all_.end(), [&](const TownAnimal& t) { return t.pet == id; }), all_.end());
  }
  eaten_.clear();
}

}  // namespace wild
