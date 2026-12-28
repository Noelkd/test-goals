#include "wild/wildlife.h"

#include <algorithm>
#include <cmath>

// GUESS: numbers, tempers and spoils below are first guesses, to be tuned by playing.
namespace wild {

using namespace combat;

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kBodyStays = 120.f;    // seconds a carcass lies there
constexpr int32_t kNewYoung = 3 * 1440; // minutes until a den has made up its losses
constexpr int kAtOnce = 2;             // wolves that go in together; the rest circle
constexpr float kTether = 170.f;       // hunters do not follow further than this from home

//  name    danger health arm  half  high  walk run  tired breath notice weapon   family meals hides furs
const Kind kKinds[SP_COUNT] = {
    {"deer", false, 45.f, 0.f, 0.62f, 1.15f, 1.0f, 11.f, 6.8f, 7.f, 24.f, WP_fists, 3, 6, 3, 1, 0},
    {"hare", false, 8.f, 0.f, 0.18f, 0.28f, 0.7f, 11.5f, 6.0f, 4.f, 13.f, WP_fists, 1, 3, 1, 0, 0},
    {"fox", false, 22.f, 0.f, 0.32f, 0.38f, 1.1f, 10.f, 6.5f, 6.f, 20.f, WP_fangs, 1, 2, 0, 0, 1},
    {"boar", true, 75.f, 0.25f, 0.52f, 0.85f, 0.9f, 8.6f, 6.0f, 6.f, 15.f, WP_tusks, 1, 3, 3, 1, 0},
    {"wolf", true, 45.f, 0.f, 0.52f, 0.78f, 1.3f, 8.0f, 6.0f, 12.f, 15.f, WP_fangs, 3, 5, 0, 0, 1},
    {"bear", true, 100.f, 0.45f, 0.80f, 1.10f, 1.0f, 7.4f, 5.4f, 9.f, 22.f, WP_claws, 1, 1, 4, 0, 2},
};

float len(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }
Vec2 unit(Vec2 v) {
  const float l = len(v);
  return l > 1e-4f ? v * (1.f / l) : Vec2{1, 0};
}
Vec2 heading(float yaw) { return {std::cos(yaw), std::sin(yaw)}; }
Vec2 turned(Vec2 v, float a) { return {v.x * std::cos(a) - v.y * std::sin(a), v.x * std::sin(a) + v.y * std::cos(a)}; }
int64_t denKey(int x, int y) { return ((int64_t)x << 32) | (uint32_t)y; }

bool dry(const World& w, Vec2 p) { return w.heightAt(p.x, p.y) > 0.5f; }
}  // namespace

const Kind& kind(uint8_t s) { return kKinds[s < SP_COUNT ? s : (uint8_t)SP_deer]; }

bool Wildlife::night(const Sim& sim) { return sim.hour() >= 21 || sim.hour() < 5; }

// ============================================================ who lives where

bool Wildlife::family(const World& w, int dx, int dy, Family* out) const {
  Rng r = Rng::fromSeed(hash2(dx, dy, (uint64_t)w.params.seed * 31 + 97), 77);
  for (int tries = 0; tries < 6; ++tries) {
    const Vec2 p{((float)dx + r.f()) * kDen, ((float)dy + r.f()) * kDen};
    const uint8_t bio = w.biomeAt(p.x, p.y);
    if (bio != B_Forest && bio != B_Grass && bio != B_Farm && bio != B_Mountain) continue;
    if (w.heightAt(p.x, p.y) < 1.5f || w.buildingAt(p.x, p.y, 15.f) >= 0) continue;
    //                                            deer  hare  fox   boar  wolf  bear, in hundredths of all dens
    static const int kForest[SP_COUNT] = {26, 8, 10, 13, 9, 6};
    static const int kGrass[SP_COUNT] = {17, 25, 7, 2, 3, 0};
    static const int kFarm[SP_COUNT] = {3, 22, 6, 0, 0, 0};
    static const int kMountain[SP_COUNT] = {12, 0, 0, 0, 9, 14};
    const int* share = bio == B_Forest ? kForest : (bio == B_Grass ? kGrass : (bio == B_Farm ? kFarm : kMountain));
    int roll = r.irange(0, 99), s = 0;
    while (s < SP_COUNT && roll >= share[s]) roll -= share[s++];
    if (s == SP_COUNT) return false;  // an empty square
    const bool danger = kKinds[s].dangerous;
    for (const Settlement& t : w.settlements)
      if (dist(p, t.center) < t.radius * 1.15f + (danger ? 260.f : 30.f)) return false;
    if (danger) {  // they keep away from the roads
      const int cx = w.toCell(p.x), cy = w.toCell(p.y);
      for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x)
          if (w.biomeAtCell(cx + x, cy + y) == B_Road) return false;
    }
    out->species = (Species)s;
    out->count = r.irange(kKinds[s].least, kKinds[s].most);
    out->home = p;
    return true;
  }
  return false;
}

void Wildlife::reset(const Sim& sim) {
  animals_.clear();
  awake_.clear();
  losses_.clear();
  rng_ = Rng::fromSeed(sim.world.params.seed, 8086);
  wokeAt_ = {-1e9f, -1e9f};
  scan_ = 0;
  safe_ = false;
}

void Wildlife::wakeDens(const Sim& sim, Vec2 at) {
  const World& w = sim.world;
  wokeAt_ = at;
  auto middle = [](int64_t key) { return Vec2{((float)(int32_t)(key >> 32) + 0.5f) * kDen, ((float)(int32_t)(uint32_t)key + 0.5f) * kDen}; };
  awake_.erase(std::remove_if(awake_.begin(), awake_.end(), [&](int64_t k) { return dist(middle(k), at) > kForget; }), awake_.end());
  animals_.erase(std::remove_if(animals_.begin(), animals_.end(), [&](const Animal& a) {
    return dist(a.f.pos, at) > kForget || (a.mood != MD_dead && std::find(awake_.begin(), awake_.end(), a.den) == awake_.end());
  }), animals_.end());

  const int x0 = (int)std::floor((at.x - kWake) / kDen), x1 = (int)std::floor((at.x + kWake) / kDen);
  const int y0 = (int)std::floor((at.y - kWake) / kDen), y1 = (int)std::floor((at.y + kWake) / kDen);
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const int64_t key = denKey(x, y);
      if (dist(middle(key), at) > kWake || std::find(awake_.begin(), awake_.end(), key) != awake_.end()) continue;
      awake_.push_back(key);
      Family fam;
      if (!family(w, x, y, &fam)) continue;
      auto lost = losses_.find(key);
      if (lost != losses_.end() && sim.minute() - lost->second.minute > kNewYoung) losses_.erase(lost), lost = losses_.end();
      const Kind& k = kind(fam.species);
      for (int i = 0; i < fam.count; ++i) {
        if (lost != losses_.end() && (lost->second.members >> i & 1u)) continue;
        Rng r = Rng::fromSeed(hash2(x, y, w.params.seed), 500 + (uint64_t)i);
        Animal a;
        a.id = (uint32_t)(hash2(x, y, (uint64_t)w.params.seed + 3) + (uint64_t)i);
        a.species = fam.species;
        a.den = key;
        a.member = i;
        a.male = i == 0;  // every herd has its stag
        a.size = (a.male ? 1.06f : 0.95f) * r.range(0.94f, 1.05f);
        a.home = fam.home;
        a.f.pos = fam.home;
        const float spread = fam.species == SP_hare ? 14.f : 9.f;
        for (int t = 0; t < 8; ++t) {
          const Vec2 p = fam.home + turned({r.range(1.f, spread), 0}, r.range(-kPi, kPi));
          if (!dry(w, p) || w.blocked(p.x, p.y, 0.5f)) continue;
          a.f.pos = p;
          break;
        }
        // it may still lie there, killed, while its square was away: then there is no second one
        if (std::any_of(animals_.begin(), animals_.end(), [&](const Animal& o) { return o.id == a.id; })) continue;
        a.f.yaw = r.range(-kPi, kPi);
        a.f.health = k.health;
        a.f.armour = k.armour;
        a.f.weapon = k.weapon;
        a.f.skill = 0;
        a.breath = k.breath;
        a.circle = r.chance(0.5f) ? 1.f : -1.f;
        a.goal = a.f.pos;
        a.moodEnds = r.range(2.f, 9.f);
        animals_.push_back(a);
      }
    }
}

bool Wildlife::findHome(const Sim& sim, Species s, Vec2 from, float maxDist, Vec2* at) const {
  const int cx = (int)std::floor(from.x / kDen), cy = (int)std::floor(from.y / kDen), n = (int)(maxDist / kDen) + 1;
  float best = maxDist;
  for (int y = cy - n; y <= cy + n; ++y)
    for (int x = cx - n; x <= cx + n; ++x) {
      Family f;
      if (!family(sim.world, x, y, &f) || f.species != s || dist(f.home, from) >= best) continue;
      best = dist(f.home, from);
      *at = f.home;
    }
  return best < maxDist;
}

const Animal* Wildlife::nearest(Vec2 p, float maxDist, bool dangerous) const {
  const Animal* best = nullptr;
  for (const Animal& a : animals_) {
    if (a.mood == MD_dead || (dangerous && !kind(a.species).dangerous) || dist(a.f.pos, p) >= maxDist) continue;
    maxDist = dist(a.f.pos, p);
    best = &a;
  }
  return best;
}

int Wildlife::threats() const {
  int n = 0;
  for (const Animal& a : animals_) n += a.mood == MD_hunt;
  return n;
}

// ============================================================ moods

void Wildlife::mood(Animal& a, Mood m, float lasts) {
  if (a.mood != m) a.moodFor = 0;
  a.mood = m;
  a.moodEnds = lasts;
}

void Wildlife::relax(Animal& a) {
  if (a.f.phase != PH_stagger) a.f.phase = PH_idle, a.f.t = 0;
  a.overrun = 0;
  mood(a, MD_alert, rng_.range(2.f, 5.f));
}

void Wildlife::calm() {
  for (Animal& a : animals_)
    if (a.mood == MD_hunt || a.mood == MD_warn) relax(a);
}

void Wildlife::startle(Animal& a, Vec2 from) {
  for (Animal& o : animals_) {
    if (o.den != a.den || o.mood == MD_dead || (o.mood == MD_flee && &o != &a) || dist(o.f.pos, a.f.pos) > 45.f) continue;
    if (o.f.phase != PH_stagger) o.f.phase = PH_idle, o.f.t = 0;
    mood(o, MD_flee, rng_.range(5.f, 8.f));
    // a herd keeps together; hares go every way
    const float stray = o.species == SP_hare ? 0.9f : 0.3f;
    o.goal = o.f.pos + turned(unit(o.f.pos - from), rng_.range(-stray, stray)) * 200.f;
  }
}

void Wildlife::provoke(Animal& a, std::vector<Event>& out) {
  if (threats() == 0) {
    const char* text = a.species == SP_wolf ? "Wolves! They are closing in on you." : (a.species == SP_bear ? "The bear comes for you!" : "The boar charges!");
    out.push_back({Event::Warning, text});
  }
  for (Animal& o : animals_) {
    if (o.den != a.den || o.mood == MD_dead || o.mood == MD_hunt || o.mood == MD_flee) continue;
    if (&o != &a && (o.species != SP_wolf || dist(o.f.pos, a.f.pos) > 60.f)) continue;  // only wolves hunt together
    mood(o, MD_hunt);
    o.think = rng_.range(0.1f, 1.2f);
    o.breath = kind(o.species).breath;
  }
}

// ============================================================ legs

// Animals walk the way they face: they turn towards `dir` and press on, round whatever is in the way.
void Wildlife::go(const World& w, Animal& a, Vec2 dir, float speed, float dt, float agility) {
  Fighter& f = a.f;
  const float lookahead = std::max(1.2f, a.speed * 0.45f), body = std::min(0.5f, kind(a.species).height * 0.4f);
  dir = unit(dir);
  const bool stuck = !dry(w, f.pos) || w.blocked(f.pos.x, f.pos.y, body);
  if (speed > 0.f && !stuck) {
    static const float kTry[7] = {0.f, 0.6f, -0.6f, 1.2f, -1.2f, 2.1f, -2.1f};
    for (float t : kTry) {
      const Vec2 d = turned(dir, t * a.circle), p = f.pos + d * lookahead;
      if (!dry(w, p) || w.blocked(p.x, p.y, body)) continue;
      dir = d;
      break;
    }
  }
  const float off = wrapAngle(std::atan2(dir.y, dir.x) - f.yaw);
  const float most = (a.species == SP_hare ? 9.f : (a.species == SP_bear ? 3.6f : 5.f)) * agility * dt;
  if (speed > 0.f) f.yaw = wrapAngle(f.yaw + std::clamp(off, -most, most));
  const float want = speed * std::max(0.15f, std::cos(std::min(1.5f, std::fabs(off))));
  a.speed += std::clamp(want - a.speed, -14.f * dt, 9.f * dt);
  if (a.speed < 0.02f) a.speed = 0;
  const Vec2 old = f.pos, mv = heading(f.yaw) * (a.speed * dt);
  auto ok = [&](Vec2 p) { return stuck || (dry(w, p) && !w.blocked(p.x, p.y, body)); };
  if (ok(old + mv)) f.pos = old + mv;
  else if (ok({old.x + mv.x, old.y})) f.pos.x += mv.x;
  else if (ok({old.x, old.y + mv.y})) f.pos.y += mv.y;
  else a.speed = 0;
  if (dt > 0.f) f.vel = (f.pos - old) * (1.f / dt);
  // a stride lengthens with the pace, and with the legs
  const float leg = kind(a.species).height * a.size;
  a.stride = std::fmod(a.stride + dist(f.pos, old) * 2.f * kPi / (leg * (1.35f + 0.30f * a.speed / std::sqrt(leg))), 2.f * kPi);
}

// Nobody walks through the player or through another animal.
void Wildlife::keepApart(const World& w, Animal& a, Vec2 player) {
  const float half = kind(a.species).bodyHalf * a.size;
  auto push = [&](Vec2 from, float room) {
    const Vec2 off = a.f.pos - from;
    const float d = len(off);
    if (d >= room) return;
    const Vec2 p = from + (d > 0.01f ? off * (1.f / d) : heading((float)(a.id % 628) * 0.01f)) * std::min(room, d + 0.12f);
    if (dry(w, p) && !w.blocked(p.x, p.y, 0.3f)) a.f.pos = p;
  };
  for (const Animal& o : animals_)
    if (&o != &a && o.mood != MD_dead && std::fabs(o.f.pos.x - a.f.pos.x) < 3.f) push(o.f.pos, (half + kind(o.species).bodyHalf * o.size) * 0.85f);
  push(player, half + 0.38f);
}

// ============================================================ heads

void Wildlife::hunt(Sim& sim, Animal& a, const Fighter& pl, float dt) {
  const World& w = sim.world;
  const Kind& k = kind(a.species);
  Fighter& f = a.f;
  const Vec2 to = pl.pos - f.pos;
  const float d = std::max(0.01f, len(to)), reach = weapon(f.weapon).reach;
  const float off = wrapAngle(std::atan2(to.y, to.x) - f.yaw);
  const float run = a.breath > 0.f ? k.run : k.tired;

  if (f.phase == PH_stagger) return go(w, a, heading(f.yaw), 0.f, dt);
  if (f.phase == PH_swing) return go(w, a, heading(f.yaw), d > k.bodyHalf * a.size + 0.45f ? (a.species == SP_boar ? k.run : 4.5f) : 0.f, dt, 0.2f);
  if (f.phase == PH_windup) {
    a.hold -= dt;
    // a boar draws back on the run, the others gather themselves for the leap
    go(w, a, to, d > reach ? (a.species == SP_boar ? run : k.walk * 1.5f) : 0.f, dt);
    if (d <= reach) f.yaw = wrapAngle(f.yaw + std::clamp(off, -4.f * dt, 4.f * dt));
    if (a.hold <= 0.f && d < reach + 0.7f && std::fabs(off) < 0.5f) releaseAttack(f);
    else if (a.hold < -2.f) f.phase = PH_idle, f.t = 0;  // they got away
    return;
  }
  if (a.overrun > 0.f) {  // carried past by its own weight
    a.overrun -= dt;
    return go(w, a, heading(f.yaw), k.run * 0.8f, dt, 0.3f);
  }

  a.think -= dt;
  int busy = 0;
  for (const Animal& o : animals_)
    if (&o != &a && o.mood == MD_hunt && (o.f.phase == PH_windup || o.f.phase == PH_swing || (o.think <= 0.f && dist(o.f.pos, pl.pos) < d))) ++busy;
  const bool myTurn = a.think <= 0.f && busy < kAtOnce;
  if (!myTurn && d < 9.f) {
    // round and round, just out of reach
    const float ring = a.species == SP_wolf ? 4.6f : 3.2f;
    const Vec2 out = to * (-1.f / d), side = turned(out, a.circle * kPi * 0.5f);
    return go(w, a, side + out * std::clamp((ring - d) * 0.8f, -1.2f, 1.2f), a.species == SP_wolf ? 3.4f : 2.2f, dt);
  }
  const float start = a.species == SP_boar ? 6.5f : reach + 0.9f;
  if (d > start || std::fabs(off) > 0.6f) {
    go(w, a, to, d > start ? run : k.walk, dt);
    if (d <= start) f.yaw = wrapAngle(f.yaw + std::clamp(off, -3.f * dt, 3.f * dt));  // turns on the spot
    return;
  }
  Dir dir = DIR_thrust;  // boar always charge head down
  if (a.species == SP_wolf) dir = (Dir)rng_.irange(0, 2) == DIR_over ? DIR_thrust : (rng_.chance(0.5f) ? DIR_right : DIR_left);
  if (a.species == SP_bear) dir = (Dir)rng_.irange(DIR_right, DIR_over);
  if (f.phase == PH_idle && startAttack(f, dir)) {
    a.hold = weapon(f.weapon).windup + rng_.range(0.f, 0.35f);
    a.think = a.species == SP_wolf ? rng_.range(1.4f, 3.0f) : rng_.range(0.8f, 1.8f);
    if (rng_.chance(0.3f)) a.circle = -a.circle;
  }
}

void Wildlife::think(Sim& sim, const Crowd& crowd, Animal& a, Fighter& pl, float dt, std::vector<Event>& out) {
  const World& w = sim.world;
  const Kind& k = kind(a.species);
  a.moodFor += dt;
  const Vec2 to = pl.pos - a.f.pos;
  const float d = len(to);

  if (a.mood == MD_hunt) {
    a.breath = std::max(0.f, a.breath - (a.speed > k.tired ? dt : 0.f));
    if (safe_ || d > 55.f || dist(a.f.pos, a.home) > kTether) return relax(a);
    return hunt(sim, a, pl, dt);
  }
  if (a.f.phase == PH_stagger) return go(w, a, heading(a.f.yaw), 0.f, dt);

  // ---- who is about? A running player is heard from afar.
  const float pace = len(pl.vel);
  const float ears = k.notice * (pace > 6.f ? 1.7f : (pace < 0.5f ? 0.7f : 1.f));
  if (a.mood != MD_flee) {
    if (!k.dangerous || a.cowed) {
      Vec2 from = pl.pos;
      bool scared = d < ears;
      if (!scared && scan_ <= 0.f) {
        for (const Body& b : crowd.bodies())
          if (b.building < 0 && dist(b.pos, a.f.pos) < k.notice * 0.5f) scared = true, from = b.pos;
        for (const Animal& o : animals_)
          if (o.den != a.den && kind(o.species).dangerous && o.mood != MD_dead && dist(o.f.pos, a.f.pos) < 20.f) scared = true, from = o.f.pos;
      }
      if (scared) return startle(a, from);
      if (d < ears * 1.7f && a.mood != MD_alert) mood(a, MD_alert, rng_.range(2.f, 4.f));
    } else if (!safe_ && dist(pl.pos, a.home) < kTether * 0.8f) {
      if (a.species == SP_wolf) {
        // bold at night; by day they only stand their ground
        const float bold = night(sim) ? 34.f : 12.f;
        if (d < bold) return provoke(a, out);
        if (d < bold + 18.f && a.mood != MD_alert) mood(a, MD_alert, rng_.range(2.f, 4.f));
      } else {
        if (a.mood == MD_warn) {
          if (d < k.notice * 0.45f || (a.moodFor > 4.f && d < k.notice * 0.8f)) return provoke(a, out);
          if (d > k.notice * 1.25f) return relax(a);
        } else if (d < k.notice) {
          if (threats() == 0) out.push_back({Event::Warning, a.species == SP_bear ? "A bear rears up and growls. Back away." : "A boar paws the ground. Back away."});
          mood(a, MD_warn);
        } else if (d < k.notice * 1.6f && a.mood != MD_alert) {
          mood(a, MD_alert, rng_.range(2.f, 4.f));
        }
      }
    }
  }

  switch (a.mood) {
    case MD_flee: {
      a.breath -= dt;
      Vec2 way = a.goal - a.f.pos;
      if (a.species == SP_hare) way = turned(way, 0.8f * std::sin(a.moodFor * 5.f));  // doubling back and forth
      if (d < k.notice && len(way) > 0.f) way = unit(way) + unit(a.f.pos - pl.pos) * 0.8f;
      go(w, a, way, a.breath > 0.f ? k.run : k.tired, dt);
      const bool away = d > k.notice * 1.9f;
      if (len(a.goal - a.f.pos) < 20.f) a.goal = a.f.pos + heading(a.f.yaw) * 200.f;
      if (a.moodFor > a.moodEnds && away) mood(a, MD_alert, rng_.range(3.f, 6.f));
      return;
    }
    case MD_warn:
      go(w, a, to, 0.f, dt);
      a.f.yaw = wrapAngle(a.f.yaw + std::clamp(wrapAngle(std::atan2(to.y, to.x) - a.f.yaw), -2.5f * dt, 2.5f * dt));
      return;
    case MD_roam: {
      a.breath = std::min(k.breath, a.breath + dt);
      const Vec2 way = a.goal - a.f.pos;
      // far from home after a fright: trot back
      go(w, a, way, len(way) < 0.8f ? 0.f : (len(way) > 40.f ? k.walk * 2.f : k.walk), dt);
      if (len(way) < 0.8f || a.moodFor > a.moodEnds) mood(a, MD_graze, rng_.range(5.f, 16.f));
      return;
    }
    default:
      a.breath = std::min(k.breath, a.breath + dt);
      go(w, a, heading(a.f.yaw), 0.f, dt);
      if (a.mood == MD_alert && d < 60.f && a.moodFor > 0.3f && a.species != SP_hare) {  // watches whoever comes
        const float turn = wrapAngle(std::atan2(to.y, to.x) - a.f.yaw);
        if (std::fabs(turn) > 0.9f) a.f.yaw = wrapAngle(a.f.yaw + std::clamp(turn, -1.6f * dt, 1.6f * dt));
      }
      if (a.moodFor < a.moodEnds) return;
      if (a.mood == MD_graze && rng_.chance(0.35f)) return mood(a, MD_alert, rng_.range(1.5f, 4.f));
      if (a.mood == MD_alert && rng_.chance(0.4f)) return mood(a, MD_graze, rng_.range(5.f, 14.f));
      a.goal = a.home + turned({rng_.range(2.f, a.species == SP_deer ? 18.f : 26.f), 0}, rng_.range(-kPi, kPi));
      mood(a, MD_roam, 8.f + dist(a.goal, a.f.pos) / std::max(0.3f, k.walk));
      return;
  }
}

// ============================================================ blows

void Wildlife::bite(Sim& sim, Animal& a, Fighter& pl, float t0, float t1, std::vector<Event>& out) {
  if (safe_ || pl.phase == PH_down || !sweeps(a.f, t0, t1, pl.pos) || !clearLine(sim.world, a.f.pos, pl.pos)) return;
  const Blow b = strike(a.f, pl, rng_.f());
  out.push_back({b.outcome == OUT_blocked ? Event::Blocked : Event::Hurt, ""});
}

bool Wildlife::struck(Sim& sim, Fighter& me, float t0, float t1, float within, std::vector<Event>& out) {
  Animal* hit = nullptr;
  for (Animal& a : animals_) {
    if (a.mood == MD_dead || dist(a.f.pos, me.pos) > 5.f) continue;
    // a blade may find the chest, the flank or the rump
    for (float along : {0.8f, 0.f, -0.8f}) {
      const Vec2 p = a.f.pos + heading(a.f.yaw) * (along * kind(a.species).bodyHalf * a.size);
      if (dist(p, me.pos) >= within || !sweeps(me, t0, t1, p) || !clearLine(sim.world, me.pos, p)) continue;
      within = dist(p, me.pos);
      hit = &a;
    }
  }
  if (!hit) return false;
  Animal& a = *hit;
  const Kind& k = kind(a.species);
  const Blow b = strike(me, a.f, rng_.f());
  out.push_back({Event::Hit, ""});
  if (!b.felled) {
    a.overrun = 0;
    if (a.species == SP_bear) a.f.stagger *= 0.4f;  // hardly notices
    if (!k.dangerous) {
      startle(a, me.pos);
    } else {
      provoke(a, out);
      if (a.species == SP_wolf && a.f.health < 18.f && rng_.chance(0.5f)) {
        a.cowed = true;
        mood(a, MD_flee, 8.f);
        a.goal = a.f.pos + unit(a.f.pos - me.pos) * 200.f;
      }
    }
    return true;
  }

  // ---- killed, and skinned on the spot
  mood(a, MD_dead);
  a.deadFor = 0;
  a.speed = 0;
  a.f.vel = {0, 0};
  Loss& loss = losses_[a.den];
  loss.members |= 1u << a.member;
  loss.minute = sim.minute();
  Player& pl = sim.player;
  std::string got;
  auto take = [&](const char* id, int n, const char* what) {
    const int r = sim.econ.index(id);
    if (n <= 0 || r < 0) return;
    if ((int)pl.goods.size() < sim.econ.count()) pl.goods.resize((size_t)sim.econ.count(), 0);
    pl.goods[(size_t)r] += n;
    got += (got.empty() ? "" : " and ") + (n > 1 ? util::fmt("%d %ss", n, what) : util::fmt("a %s", what));
  };
  if (k.meals > 0) pl.meals += k.meals, got = k.meals > 1 ? util::fmt("meat for %d meals", k.meals) : std::string("meat for a meal");
  take("hides", k.hides, "hide");
  take("furs", k.furs, "fur");
  out.push_back({Event::Info, util::fmt("The %s falls dead.", k.name) + (got.empty() ? "" : " You take " + got + ".")});

  if (a.species == SP_wolf) {  // a pack that has lost half its number gives up
    int left = 0, dead = 0;
    for (const Animal& o : animals_)
      if (o.den == a.den) ++(o.mood == MD_dead ? dead : left);
    if (left > 0 && dead >= left) {
      for (Animal& o : animals_)
        if (o.den == a.den && o.mood != MD_dead) o.cowed = true;
      startle(a, me.pos);
      out.push_back({Event::Info, "The rest of the pack turns tail."});
    }
  } else if (!k.dangerous) {
    startle(a, me.pos);
  }
  return true;
}

// ============================================================ the clockwork

void Wildlife::step(Sim& sim, const Crowd& crowd, Fighter& player, float dt, std::vector<Event>& out) {
  if (dist(player.pos, wokeAt_) > 25.f) wakeDens(sim, player.pos);
  scan_ -= dt;
  const bool scanning = scan_ <= 0.f;
  if (scanning) {
    safe_ = sim.world.insideOf(player.pos.x, player.pos.y) >= 0;
    for (const Settlement& s : sim.world.settlements) safe_ = safe_ || dist(player.pos, s.center) < s.radius * 1.1f;
  }
  for (Animal& a : animals_) {
    if (a.mood == MD_dead) {
      a.deadFor += dt;
      continue;
    }
    think(sim, crowd, a, player, dt, out);
    keepApart(sim.world, a, player.pos);
    const float t0 = a.f.t;
    const bool swinging = a.f.phase == PH_swing;
    advance(a.f, dt);
    if (swinging && !a.f.struck) bite(sim, a, player, t0, t0 + dt, out);
    if (swinging && a.f.phase == PH_recover && a.species == SP_boar) a.overrun = 1.1f;
    if (player.phase == PH_down) return;
  }
  if (scanning) scan_ = 0.3f;
  animals_.erase(std::remove_if(animals_.begin(), animals_.end(), [](const Animal& a) { return a.deadFor > kBodyStays; }), animals_.end());
}

}  // namespace wild
