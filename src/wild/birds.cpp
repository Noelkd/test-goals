#include "wild/birds.h"

#include <algorithm>
#include <cmath>

// GUESS: numbers and habits below are first guesses, to be tuned by looking and listening.
namespace wild {

namespace {
constexpr float kPi = 3.14159265f;

struct Habit {
  const char* name;
  int least, most;          // birds in a flock
  float speed, turn, climb; // m/s, radians per second, m/s
  float beat;               // wing beats per second
  float cruise;             // metres above the ground
  float shy;                // metres at which a walking player puts them up
  float callMin, callMax;   // seconds between calls while awake
};
const Habit kHabits[BI_COUNT] = {
    {"songbird", 2, 5, 7.5f, 5.0f, 4.0f, 11.f, 5.f, 6.5f, 5.f, 18.f},
    {"crow", 2, 6, 9.0f, 2.6f, 3.0f, 3.6f, 10.f, 14.f, 12.f, 45.f},
    {"gull", 3, 7, 9.5f, 1.8f, 2.6f, 2.4f, 13.f, 9.f, 9.f, 35.f},
    {"owl", 1, 1, 6.5f, 2.4f, 2.4f, 2.2f, 7.f, 9.f, 14.f, 40.f},
    {"hen", 3, 5, 2.6f, 5.0f, 1.0f, 6.0f, 1.f, 2.6f, 8.f, 30.f},
    {"rooster", 1, 1, 2.8f, 5.0f, 1.0f, 6.0f, 1.f, 2.6f, 60.f, 180.f},
};

float len(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }
Vec2 heading(float a) { return {std::cos(a), std::sin(a)}; }
float wrap(float a) { return std::remainder(a, 2.f * kPi); }
int64_t keyOf(int x, int y) { return ((int64_t)x << 32) | (uint32_t)y; }
float footing(const World& w, Vec2 p) { return std::max(0.f, w.surfaceAt(p.x, p.y)); }  // the ground, or the water over it
bool water(const World& w, Vec2 p) { return w.surfaceAt(p.x, p.y) < 0.f; }
}  // namespace

const char* birdName(uint8_t k) { return k < BI_COUNT ? kHabits[k].name : "?"; }

// ============================================================ who lives where

bool Birds::flock(const World& w, int px, int py, Flock* out) const {
  Rng r = Rng::fromSeed(hash2(px, py, (uint64_t)w.params.seed * 17 + 5), 91);
  const Vec2 mid{((float)px + 0.5f) * kPlace, ((float)py + 0.5f) * kPlace};
  auto settle = [&](BirdKind k, Vec2 home) {
    out->kind = k;
    out->count = r.irange(kHabits[k].least, kHabits[k].most);
    out->home = home;
    return true;
  };
  // hens scratch about in front of most farmhouses
  std::vector<int> near;
  w.buildingsNear(mid.x, mid.y, kPlace * 0.75f, near);
  for (int i : near) {
    const Building& b = w.buildings[(size_t)i];
    if (b.kind != BK_farmhouse || (int)std::floor(b.x / kPlace) != px || (int)std::floor(b.y / kPlace) != py) continue;
    if (r.chance(0.35f)) break;
    const Vec2 yard = b.toWorld(b.w * 0.25f, b.d * 0.5f + 4.5f);
    if (w.blocked(yard.x, yard.y, 0.4f) || water(w, yard)) break;
    return settle(BI_hen, yard);
  }
  for (int tries = 0; tries < 5; ++tries) {
    const Vec2 p{((float)px + r.f()) * kPlace, ((float)py + r.f()) * kPlace};
    if (w.blocked(p.x, p.y, 0.6f)) continue;
    const uint8_t bio = w.biomeAt(p.x, p.y);
    const float roll = r.f();
    bool shore = false;
    const int cx = w.toCell(p.x), cy = w.toCell(p.y);
    if (bio == B_Sea || bio == B_Beach || bio == B_Town || bio == B_Grass || bio == B_Road)
      for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) shore = shore || (w.biomeAtCell(cx + x, cy + y) == B_Sea) != (bio == B_Sea);
    if (shore && roll < (bio == B_Sea ? 0.35f : 0.55f)) return settle(BI_gull, p);
    if (water(w, p)) continue;
    if (bio == B_Forest) {
      if (roll < 0.62f) return settle(BI_songbird, p);
      if (roll < 0.74f) return settle(BI_owl, p);
      return roll < 0.84f ? settle(BI_crow, p) : false;
    }
    if (bio == B_Farm) return roll < 0.26f ? settle(BI_crow, p) : (roll < 0.50f ? settle(BI_songbird, p) : false);
    if (bio == B_Grass) return roll < 0.10f ? settle(BI_crow, p) : (roll < 0.48f ? settle(BI_songbird, p) : false);
    if (bio == B_Town) return roll < 0.45f ? settle(BI_songbird, p) : false;
    if (bio == B_Mountain || bio == B_Rock) return roll < 0.15f ? settle(BI_crow, p) : false;
  }
  return false;
}

void Birds::reset(const Sim& sim) {
  birds_.clear();
  awake_.clear();
  calls_.clear();
  rng_ = Rng::fromSeed(sim.world.params.seed, 6502);
  wokeAt_ = {-1e9f, -1e9f};
  scan_ = 0;
}

std::vector<BirdCall> Birds::takeCalls() {
  std::vector<BirdCall> c;
  c.swap(calls_);
  return c;
}

void Birds::wakePlaces(const Sim& sim, Vec2 at) {
  const World& w = sim.world;
  wokeAt_ = at;
  auto middle = [](int64_t k) { return Vec2{((float)(int32_t)(k >> 32) + 0.5f) * kPlace, ((float)(int32_t)(uint32_t)k + 0.5f) * kPlace}; };
  awake_.erase(std::remove_if(awake_.begin(), awake_.end(), [&](int64_t k) { return dist(middle(k), at) > kForget; }), awake_.end());
  birds_.erase(std::remove_if(birds_.begin(), birds_.end(), [&](const Bird& b) { return std::find(awake_.begin(), awake_.end(), b.place) == awake_.end(); }), birds_.end());
  const int n = (int)(kWake / kPlace) + 1, cx = (int)std::floor(at.x / kPlace), cy = (int)std::floor(at.y / kPlace);
  for (int y = cy - n; y <= cy + n; ++y)
    for (int x = cx - n; x <= cx + n; ++x) {
      const int64_t key = keyOf(x, y);
      if (dist(middle(key), at) > kWake || std::find(awake_.begin(), awake_.end(), key) != awake_.end()) continue;
      awake_.push_back(key);
      Flock f;
      if (!flock(w, x, y, &f)) continue;
      for (int i = 0; i < f.count; ++i) {
        Rng r = Rng::fromSeed(hash2(x, y, w.params.seed), 900 + (uint64_t)i);
        Bird b;
        b.id = (uint32_t)(hash2(x, y, (uint64_t)w.params.seed + 11) + (uint64_t)i);
        b.kind = f.kind == BI_hen && i == 0 ? BI_rooster : f.kind;
        b.place = key;
        b.home = b.pos = b.goal = f.home;
        for (int t = 0; t < 8; ++t) {
          const Vec2 p = f.home + heading(r.range(-kPi, kPi)) * r.range(0.6f, poultry(b.kind) ? 4.f : 7.f);
          if (w.blocked(p.x, p.y, 0.4f) || (water(w, p) && b.kind != BI_gull)) continue;
          b.pos = p;
          break;
        }
        b.y = footing(w, b.pos);
        b.afloat = water(w, b.pos);
        b.yaw = r.range(-kPi, kPi);
        b.stateEnds = r.range(1.f, 12.f);
        b.nextCall = r.range(1.f, kHabits[b.kind].callMax);
        birds_.push_back(b);
      }
    }
}

// ============================================================ where to next

void Birds::rest(Bird& b, BirdState s, float seconds) {
  b.state = s;
  b.stateFor = 0;
  b.stateEnds = seconds;
  b.speed = b.climb = b.bank = b.flapping = 0;
  b.walk = 0;
}

bool Birds::choosePerch(const World& w, Bird& b, const std::vector<Perch>& perches) {
  const Perch* best = nullptr;
  float luck = 0;
  for (const Perch& p : perches) {
    const float d = dist(p.at, b.home);
    if (d > 45.f || dist(p.at, b.pos) < 4.f || (p.bush && b.kind != BI_songbird)) continue;
    if (b.from.x != 0.f && dist(p.at, b.from) < kHabits[b.kind].shy * 2.f) continue;  // not back to where the danger is
    bool taken = false;
    for (const Bird& o : birds_) taken = taken || (&o != &b && ((o.state == BS_fly && o.goalPerch && dist(o.goal, p.at) < 0.5f) || (o.state != BS_fly && dist(o.pos, p.at) < 0.5f)));
    if (taken) continue;
    const float l = rng_.f() * (p.bush ? 1.5f : 1.f);
    if (l > luck) luck = l, best = &p;
  }
  if (!best) return false;
  b.goal = best->at;
  b.goalY = best->y;
  b.goalPerch = true;
  return true;
}

bool Birds::chooseGround(const World& w, Bird& b) {
  for (int t = 0; t < 12; ++t) {
    const Vec2 p = b.home + heading(rng_.range(-kPi, kPi)) * rng_.range(1.f, 14.f + 4.f * (float)t);
    if (w.blocked(p.x, p.y, 1.2f) || (water(w, p) && b.kind != BI_gull)) continue;
    if (b.from.x != 0.f && dist(p, b.from) < kHabits[b.kind].shy * 2.f) continue;
    b.goal = p;
    b.goalY = footing(w, p);
    b.goalPerch = false;
    return true;
  }
  return false;
}

void Birds::takeWing(const World& w, Bird& b, const std::vector<Perch>& perches) {
  const bool sits = b.kind == BI_owl || (b.kind != BI_gull && rng_.chance(b.kind == BI_songbird ? 0.7f : 0.5f));
  if (!(sits && choosePerch(w, b, perches)) && !chooseGround(w, b)) {
    // nowhere to go: away from here, and down again
    const Vec2 off = b.pos - (b.from.x != 0.f ? b.from : b.home);
    const float l = std::max(0.1f, len(off));
    const Vec2 p = b.pos + off * (30.f / l);
    if (w.blocked(p.x, p.y, 1.f) || (water(w, p) && b.kind != BI_gull)) return;
    b.goal = p;
    b.goalY = footing(w, p);
    b.goalPerch = false;
  }
  b.state = BS_fly;
  b.stateFor = 0;
  b.afloat = false;
  b.speed = std::max(b.speed, 2.f);
}

// ============================================================ wings

void Birds::steer(const World& w, Bird& b, Vec2 to, float toY, float dt) {
  const Habit& h = kHabits[b.kind];
  const Vec2 way = to - b.pos;
  const float d = len(way);
  // slower and nimbler when about to land
  const float near = std::clamp(d / 7.f, 0.f, 1.f), want = h.speed * (0.28f + 0.72f * near);
  b.speed += std::clamp(want - b.speed, -9.f * dt, 7.f * dt);
  const float off = wrap(std::atan2(way.y, way.x) - b.yaw), most = h.turn * (1.f + 4.f * (1.f - near)) * dt;
  const float turn = std::clamp(off, -most, most);
  b.yaw = wrap(b.yaw + turn);
  const float bank = dt > 0.f ? std::clamp(turn / dt * b.speed * 0.06f, -0.9f, 0.9f) : 0.f;
  b.bank += (bank - b.bank) * std::min(1.f, 5.f * dt);
  const Vec2 step = heading(b.yaw) * (b.speed * dt);
  b.pos = d < b.speed * dt ? to : b.pos + step;
  const float ground = footing(w, b.pos);
  const float rise = std::clamp((toY - b.y) * 1.6f, -h.climb * 1.3f, h.climb);
  b.climb += (rise - b.climb) * std::min(1.f, 6.f * dt);
  b.y = std::max(b.y + b.climb * dt, ground);
  // beats its wings to climb and to brake, else glides for a while
  const float glide = b.kind == BI_gull || b.kind == BI_owl || b.kind == BI_crow ? std::sin(b.stateFor * 0.9f + (float)(b.id % 63) * 0.1f) : -1.f;
  const float beating = b.climb > 0.7f || d < 5.f || glide < 0.1f ? 1.f : 0.f;
  b.flapping += (beating - b.flapping) * std::min(1.f, 5.f * dt);
  b.flap = std::fmod(b.flap + dt * 2.f * kPi * h.beat * (0.85f + 0.03f * (float)(b.id % 11)), 2.f * kPi);
}

void Birds::call(Bird& b, bool alarm) {
  const Habit& h = kHabits[b.kind];
  b.sinceCall = 0;
  b.nextCall = rng_.range(h.callMin, h.callMax);
  if (calls_.size() < 256) calls_.push_back({b.id, b.kind, b.pos, b.y, alarm});
}

// ============================================================ a bird's day

void Birds::live(const Sim& sim, Bird& b, const std::vector<Perch>& perches, bool night, float dt) {
  const World& w = sim.world;
  const Habit& h = kHabits[b.kind];
  b.stateFor += dt;
  b.sinceCall += dt;
  const bool resting = b.kind == BI_owl ? !night : night;

  if (b.startle >= 0.f && (b.startle -= dt) < 0.f) {
    if (rng_.chance(0.4f)) call(b, true);
    if (poultry(b.kind)) {
      b.walk = rng_.range(1.2f, 2.2f);
      b.state = BS_ground;
      b.yaw = std::atan2(b.pos.y - b.from.y, b.pos.x - b.from.x) + rng_.range(-0.6f, 0.6f);
      b.stateFor = 0;
      b.stateEnds = 6.f;
    } else {
      takeWing(w, b, perches);
    }
  }

  // ---- songs: at dawn everybody has more to say
  if (!resting) {
    const int hour = sim.hour();
    const float eager = b.kind == BI_rooster ? (hour >= 4 && hour < 8 ? 5.f : 1.f) : (b.kind == BI_songbird && hour < 9 ? 1.8f : 1.f);
    b.nextCall -= dt * eager;
    const bool quiet = b.kind == BI_songbird && b.state == BS_fly;
    if (b.nextCall <= 0.f && !quiet) call(b);
  }

  switch (b.state) {
    case BS_fly: {
      const Vec2 way = b.goal - b.pos;
      const float d = len(way);
      if (d < 0.35f && std::fabs(b.goalY - b.y) < 0.4f) {
        b.pos = b.goal;
        b.y = b.goalY;
        b.afloat = !b.goalPerch && water(w, b.pos);
        b.from = {0, 0};
        return rest(b, b.goalPerch ? BS_perch : BS_ground, rng_.range(5.f, 22.f));
      }
      // over the roofs and trees, and down at the end
      const float cruise = std::max(footing(w, b.pos), b.goalY) + h.cruise, down = b.goalY + d * (w.biomeAt(b.goal.x, b.goal.y) == B_Town ? 1.0f : 0.45f);
      if (b.stateFor > 25.f && d < 12.f) {  // cannot get round to it: straight there
        const float k = std::min(1.f, 2.f * dt);
        b.pos = b.pos + way * k;
        b.y += (b.goalY - b.y) * k;
        return;
      }
      return steer(w, b, b.goal, std::min(cruise, down), dt);
    }
    case BS_soar: {
      const float a = std::atan2(b.pos.y - b.home.y, b.pos.x - b.home.x) + (b.id & 1 ? 0.6f : -0.6f);
      const Vec2 to = b.home + heading(a) * b.ring;
      steer(w, b, b.pos + (to - b.pos) * (12.f / std::max(1.f, dist(to, b.pos))), footing(w, b.home) + h.cruise + 0.35f * b.ring, dt);
      if (b.stateFor > b.stateEnds || resting) takeWing(w, b, perches);
      return;
    }
    case BS_sleep:
      if (!resting) rest(b, b.y > footing(w, b.pos) + 0.3f ? BS_perch : BS_ground, rng_.range(2.f, 30.f));
      return;
    case BS_perch:
      if (resting) return rest(b, BS_sleep, 0);
      if (b.stateFor > b.stateEnds) takeWing(w, b, perches);
      return;
    default: break;
  }

  // ---- on the ground
  if (b.walk > 0.f) {
    b.walk -= dt;
    const float pace = poultry(b.kind) ? (b.from.x != 0.f ? 2.8f : 0.45f) : (b.kind == BI_songbird ? 0.8f : 0.5f);
    const Vec2 p = b.pos + heading(b.yaw) * (pace * dt);
    if (w.blocked(p.x, p.y, 0.25f) || (water(w, p) != b.afloat)) b.yaw = wrap(b.yaw + 2.2f), b.speed = 0;
    else b.pos = p, b.speed = pace;
    b.y = footing(w, b.pos);
    b.flapping = poultry(b.kind) && b.from.x != 0.f ? 1.f : 0.f;
    if (b.walk <= 0.f) b.from = {0, 0};
    return;
  }
  b.speed = 0;
  b.flapping = 0;
  b.y = footing(w, b.pos);
  if (resting && (b.stateFor > 4.f || poultry(b.kind))) {
    // to roost in a tree if there is one
    if (!poultry(b.kind) && b.kind != BI_gull && choosePerch(w, b, perches)) {
      b.state = BS_fly;
      b.stateFor = 0;
      return;
    }
    return rest(b, BS_sleep, 0);
  }
  if (b.kind == BI_owl && b.stateFor > 0.5f && choosePerch(w, b, perches)) {  // owls do not stay on the ground
    b.state = BS_fly;
    b.stateFor = 0;
    return;
  }
  if (rng_.chance(0.35f * dt)) {  // a few steps
    const Vec2 back = b.home - b.pos;
    b.yaw = len(back) > (poultry(b.kind) ? 6.f : 16.f) ? std::atan2(back.y, back.x) : wrap(b.yaw + rng_.range(-1.8f, 1.8f));
    b.walk = rng_.range(0.4f, 1.6f);
    return;
  }
  if (b.stateFor < b.stateEnds || poultry(b.kind)) return;
  if ((b.kind == BI_gull && rng_.chance(0.65f)) || (b.kind == BI_crow && rng_.chance(0.2f))) {
    b.state = BS_soar;
    b.stateFor = 0;
    b.stateEnds = rng_.range(20.f, 60.f);
    b.ring = rng_.range(14.f, 34.f);
    b.afloat = false;
    b.speed = 3.f;
    return;
  }
  takeWing(w, b, perches);
}

void Birds::update(const Sim& sim, const Crowd& crowd, const std::vector<Perch>& perches, float dt) {
  if (dt <= 0.f || sim.world.S == 0) return;
  dt = std::min(dt, 0.1f);
  const Player& pl = sim.player;
  const Vec2 moved = pl.pos - wokeAt_;
  if (len(moved) > 12.f) wakePlaces(sim, pl.pos);
  scan_ -= dt;
  if (scan_ <= 0.f) {
    scan_ = 0.2f;
    for (Bird& b : birds_) {
      if (b.state == BS_fly || b.state == BS_soar || b.startle >= 0.f || (poultry(b.kind) && b.walk > 0.f && b.from.x != 0.f)) continue;
      // up in a tree or asleep they let one come closer
      const float shy = kHabits[b.kind].shy * (b.state == BS_sleep ? 0.4f : 1.f);
      const float up = std::max(0.f, b.y - pl.y - 1.f);
      Vec2 from = pl.pos;
      bool scared = std::hypot(dist(pl.pos, b.pos), up * 1.6f) < shy;
      if (!scared && up < 2.f)
        for (const Body& o : crowd.bodies())  // used to the villagers, but not underfoot
          if (o.building < 0 && o.walking && dist(o.pos, b.pos) < std::min(2.2f, shy * 0.5f)) scared = true, from = o.pos;
      if (!scared) continue;
      for (Bird& o : birds_)  // the whole flock goes up, one after the other
        if (o.place == b.place && o.startle < 0.f && o.state != BS_fly && o.state != BS_soar && dist(o.pos, b.pos) < (poultry(b.kind) ? 1.5f : 12.f))
          o.from = from, o.startle = &o == &b ? 0.02f : rng_.range(0.05f, 0.7f);
    }
  }
  const bool night = sim.hour() >= 21 || sim.hour() < 5;
  for (Bird& b : birds_) live(sim, b, perches, night, dt);
}

}  // namespace wild
