// The folks and beasts near the player, in real time: how they walk, whom they go for and how they fight.
#include <algorithm>
#include <cmath>

#include "myth/realm.h"

// GUESS: distances and tempers below are first guesses, to be tuned by playing.
namespace myth {

using namespace combat;

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kHail = 9.f;       // seconds the player has to answer before they attack
constexpr float kGiveUp = 55.f;
constexpr float kLies = 90.f;      // seconds a body stays
constexpr int kAtOnce = 2;         // of a band go in together, the rest circle

float len(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }
Vec2 unit(Vec2 v) {
  const float l = len(v);
  return l > 1e-4f ? v * (1.f / l) : Vec2{1, 0};
}
Vec2 turned(Vec2 v, float a) { return {v.x * std::cos(a) - v.y * std::sin(a), v.x * std::sin(a) + v.y * std::cos(a)}; }
bool dry(const World& w, Vec2 p) { return w.heightAt(p.x, p.y) > 0.4f; }
bool humanoid(const Being& b) { return b.race != RC_unicorn && b.race != RC_treant && b.race != RC_werewolf; }
std::string capital(std::string s) {
  if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
  return s;
}
std::string aName(const Being& b) { return std::string(b.race == RC_orc || b.race == RC_unicorn ? (b.race == RC_orc ? "an " : "a ") : "a ") + breed(b.race).name; }
}  // namespace

Being* Realm::being(int id) { return const_cast<Being*>(static_cast<const Realm*>(this)->being(id)); }
const Being* Realm::being(int id) const {
  const int i = kMyth - id;
  return id <= kMyth && i < (int)beings_.size() ? &beings_[(size_t)i] : nullptr;
}

const Fighter* Realm::fighter(int id) const {
  const Being* b = being(id);
  return b && b->alive() && b->near ? &b->f : nullptr;
}

int Realm::threats() const {
  int n = 0;
  for (const Being& b : beings_) n += b.near && b.alive() && b.target == kPlayer && !b.fleeing;
  return n;
}

int Realm::hunterOf(int agent, Vec2 at) const {
  int best = kNobody;
  float bd = 1e9f;
  for (const Being& b : beings_)
    if (b.near && b.alive() && !b.fleeing && b.target == agent && dist(b.f.pos, at) < bd) bd = dist(b.f.pos, at), best = idOf(b);
  return best;
}

// ============================================================ friend and foe

bool Realm::hostile(const Sim& sim, const Being& b) const {
  const Band& band = bands_[(size_t)b.band];
  if (band.angry > sim.minute()) return true;
  if (band.passage > sim.minute()) return false;
  if (b.race == RC_werewolf || b.race == RC_vampire) return true;
  return breed(b.race).evil && sim.diplomacy.atWar(breed(b.race).folk, FK_human);
}

bool Realm::preysOn(const Sim& sim, const Being& b) const {
  if (b.race == RC_werewolf || b.race == RC_vampire) return true;
  return breed(b.race).evil && sim.diplomacy.atWar(breed(b.race).folk, FK_human);
}

bool Realm::enemies(const Sim& sim, const Being& a, const Being& b) const {
  const Breed &ka = breed(a.race), &kb = breed(b.race);
  if (ka.folk != FK_none && kb.folk != FK_none) return sim.diplomacy.atWar(ka.folk, kb.folk);
  if (ka.evil == kb.evil) return false;
  // unicorns and treants strike at robbers and night creatures, and leave those who come in peace alone
  const Being& bad = ka.evil ? a : b;
  return bad.race == RC_werewolf || bad.race == RC_vampire || (bad.inParty && bands_[(size_t)bad.band].party.kind != Party::Caravan);
}

void Realm::anger(Sim& sim, Being& b) {
  Band& band = bands_[(size_t)b.band];
  band.angry = sim.minute() + 240;
  band.passage = 0;
  band.halt = -1;
  for (int i = band.first; i < band.first + band.count; ++i) {
    Being& o = beings_[(size_t)i];
    if (!o.near || !o.alive() || dist(o.f.pos, b.f.pos) > 45.f || o.fleeing) continue;
    if (o.target != kPlayer) o.think = rng_.range(0.1f, 0.9f);
    o.target = kPlayer;
    if (o.deed == DD_sleep) o.deed = DD_rest;
  }
}

void Realm::drop(Being& b) {
  if (b.f.phase != PH_stagger && b.f.phase != PH_down) b.f.phase = PH_idle, b.f.t = 0;
  b.target = kNobody;
  b.bored = 0;
}

void Realm::calm() {
  for (Being& b : beings_)
    if (b.alive() && b.target != kNobody) drop(b);
  for (Band& b : bands_) b.halt = -1, b.angry = 0;
}

void Realm::lookFor(Scene& s, Being& b) {
  const Breed& k = breed(b.race);
  Band& band = bands_[(size_t)b.band];
  const float eyes = k.notice * (b.deed == DD_sleep ? 0.3f : 1.f);
  float bd = 1e9f;
  int best = kNobody;
  const float dp = dist(s.player.pos, b.f.pos);
  if (!safe_ && hostile(s.sim, b) && dp < eyes) best = kPlayer, bd = dp;
  if (b.deed != DD_sleep && preysOn(s.sim, b)) {
    for (const Body& o : s.crowd.bodies()) {
      const float d = dist(o.pos, b.f.pos);
      if (d >= std::min(bd, eyes) || o.building >= 0 || !s.sim.agents[(size_t)o.agent].alive) continue;
      const Combatant* c = s.fight.find(o.agent);
      if (c && c->f.phase == PH_down) continue;
      bd = d, best = o.agent;
    }
  }
  for (const Being& o : beings_) {
    if (!o.near || !o.alive() || !o.present || &o == &b || !enemies(s.sim, b, o)) continue;
    const float d = dist(o.f.pos, b.f.pos);
    if (d < std::min(bd, eyes)) bd = d, best = idOf(o);
  }
  if (best == kNobody) return;
  if (b.deed == DD_sleep) b.deed = DD_rest;
  if (best == kPlayer) {
    // goblins, orcs and vampires would rather have a word first, unless a blade is out
    const bool talks = k.evil && humanoid(b);
    if (talks && band.angry <= s.sim.minute() && !s.sim.player.weaponDrawn) {
      if (band.halt < 0.f) {
        band.halt = kHail;
        s.out.push_back({Event::Warning, capital(aName(b)) + (b.race == RC_vampire ? " steps out of the dark: \"" : " bars your way: \"") + line(k.name, "hail", rng_.next()) + "\"  [E] to answer"});
      }
      return;
    }
    if (threats() == 0) s.out.push_back({Event::Warning, b.race == RC_werewolf ? "A werewolf howls, and comes for you!" : capital(k.plural) + (k.evil ? " attack you!" : " turn on you!")});
    for (int i = band.first; i < band.first + band.count; ++i) {
      Being& o = beings_[(size_t)i];
      if (o.near && o.alive() && !o.fleeing && o.target == kNobody && dist(o.f.pos, b.f.pos) < 40.f) o.target = kPlayer, o.think = rng_.range(0.2f, 1.2f), o.deed = o.deed == DD_sleep ? DD_rest : o.deed;
    }
  } else if (best >= 0) {
    const Combatant* c = s.fight.engage(s.sim, s.crowd, best, idOf(b));
    if (!c) return;
    if (dp < 90.f) s.out.push_back({Event::Warning, capital(aName(b)) + " goes for " + s.sim.agents[(size_t)best].name + "!"});
  }
  b.target = best;
  b.think = rng_.range(0.2f, 0.8f);
}

// ============================================================ legs

void Realm::walk(const World& w, Being& b, Vec2 dir, float speed, float dt) {
  Fighter& f = b.f;
  const Vec2 old = f.pos;
  f.vel = {0, 0};
  if (speed <= 0.f || len(dir) < 0.001f || dt <= 0.f) return;
  dir = unit(dir);
  const float body = std::min(0.6f, breed(b.race).girth);
  auto open = [&](Vec2 p) { return dry(w, p) && !w.blocked(p.x, p.y, body) && !inTent(p, body); };
  const bool caught = !open(old);
  if (!caught) {
    static const float kTry[9] = {0.f, 0.5f, -0.5f, 1.0f, -1.0f, 1.6f, -1.6f, 2.3f, -2.3f};
    const float ahead = std::max(0.8f, speed * 0.4f);
    for (float t : kTry) {
      const Vec2 d = turned(dir, t * b.strafe);
      if (!open(old + d * ahead)) continue;
      dir = d;
      break;
    }
  }
  const Vec2 mv = dir * (speed * dt);
  auto ok = [&](Vec2 p) { return caught || open(p); };
  if (ok(old + mv)) f.pos = old + mv;
  else if (ok({old.x + mv.x, old.y})) f.pos.x += mv.x;
  else if (ok({old.x, old.y + mv.y})) f.pos.y += mv.y;
  f.vel = (f.pos - old) * (1.f / dt);
}

void Realm::keepApart(const World& w, Being& b, Vec2 player) {
  const float girth = breed(b.race).girth;
  auto push = [&](Vec2 from, float room) {
    const Vec2 off = b.f.pos - from;
    const float d = len(off);
    if (d >= room) return;
    const Vec2 p = from + (d > 0.01f ? off * (1.f / d) : turned({1, 0}, (float)(b.seed % 628) * 0.01f)) * std::min(room, d + 0.05f);
    if (dry(w, p) && !w.blocked(p.x, p.y, 0.3f)) b.f.pos = p;
  };
  for (const Being& o : beings_)
    if (&o != &b && o.near && o.alive() && std::fabs(o.f.pos.x - b.f.pos.x) < 2.f) push(o.f.pos, girth + breed(o.race).girth + 0.1f);
  push(player, girth + 0.38f);
  if (const Being* o = being(b.target)) push(o->f.pos, girth + breed(o->race).girth);
}

// About their own business.
void Realm::goAbout(Scene& s, Being& b, float dt) {
  const World& w = s.sim.world;
  const Breed& k = breed(b.race);
  Vec2 to = b.goal;
  // in a town the way is along the streets
  const Settlement* town = nullptr;
  for (const Settlement& t : w.settlements)
    if (dist(b.f.pos, t.center) < t.radius * 1.15f) town = &t;
  if (town && !town->streets.empty() && dist(b.f.pos, b.goal) > 12.f) {
    if (dist(b.routeTo, b.goal) > 1.f) {
      b.route.clear();
      b.routeTo = b.goal;
      std::vector<int> nodes;
      // as far as the last street before the way out
      if (s.sim.streetPath(town->id, s.sim.nearestStreetNode(*town, b.f.pos.x, b.f.pos.y), s.sim.nearestStreetNode(*town, b.goal.x, b.goal.y), nodes))
        for (int n : nodes) b.route.push_back(town->streets[(size_t)n].p);
    }
    while (!b.route.empty() && dist(b.route.front(), b.f.pos) < 2.2f) b.route.erase(b.route.begin());
    if (!b.route.empty()) to = b.route.front();
  } else if (!town) {
    b.routeTo = {-1e9f, 0};
  }
  const Vec2 way = to - b.f.pos;
  const float d = len(way);
  const bool party = b.inParty && b.deed == DD_travel;
  if (d < 0.7f || b.deed == DD_sleep) {
    walk(w, b, way, 0.f, dt);
    if (b.deed == DD_rest || b.deed == DD_eat) {  // towards the fire
      const Vec2 fire = bands_[(size_t)b.band].home - b.f.pos;
      if (breed(b.race).folk != FK_none && len(fire) > 0.5f && len(fire) < 5.f) b.f.yaw = wrapAngle(b.f.yaw + std::clamp(wrapAngle(std::atan2(fire.y, fire.x) - b.f.yaw), -2.f * dt, 2.f * dt));
    }
    if (b.deed == DD_sleep && d >= 0.7f) walk(w, b, way, k.walk, dt);  // first to bed
    else return;
  }
  const Vec2 was = b.f.pos;
  walk(w, b, way, k.walk * (party ? 1.45f : (b.deed == DD_prowl && b.race == RC_werewolf ? 1.8f : 1.f)), dt);
  if (len(b.f.vel) > 0.1f) {
    const float off = wrapAngle(std::atan2(b.f.vel.y, b.f.vel.x) - b.f.yaw);
    b.f.yaw = wrapAngle(b.f.yaw + std::clamp(off, -5.f * dt, 5.f * dt));
  }
  // a wood, a brook or a wall that cannot be got round: after a while they find a way nobody sees
  b.stuck = dist(was, b.f.pos) < k.walk * dt * 0.3f ? b.stuck + dt : std::max(0.f, b.stuck - dt * 0.5f);
  if (b.stuck > 6.f) {
    b.stuck = 0;
    if (!b.inParty && b.deed != DD_prowl) b.goal = b.f.pos;
    else for (float r = 3.f; r < 40.f; r += 3.f) {
      const Vec2 p = b.f.pos + unit(way) * r;
      if (!dry(w, p) || w.blocked(p.x, p.y, 0.6f)) continue;
      if (dist(p, s.player.pos) > 25.f) b.f.pos = p;
      break;
    }
  }
}

// ============================================================ heads

// They have called the player to a halt: come up, stand, and wait for an answer.
void Realm::hail(Scene& s, Being& b, float dt) {
  const Vec2 to = s.player.pos - b.f.pos;
  const float d = len(to), stop = b.chief || b.agent >= 0 ? 2.4f : 4.5f + 0.6f * (float)(b.seed % 4);
  walk(s.sim.world, b, to, d > stop ? breed(b.race).walk * 1.7f : 0.f, dt);
  b.f.yaw = wrapAngle(b.f.yaw + std::clamp(wrapAngle(std::atan2(to.y, to.x) - b.f.yaw), -5.f * dt, 5.f * dt));
}

void Realm::fightOn(Scene& s, Being& b, const Fighter& foe, float dt) {
  const World& w = s.sim.world;
  const Breed& k = breed(b.race);
  Fighter& f = b.f;
  const float skill = f.skill / 100.f;
  const Vec2 to = foe.pos - f.pos;
  const float d = std::max(0.01f, len(to));
  const Vec2 ahead = to * (1.f / d), side{-ahead.y, ahead.x};
  if (b.fleeing) {
    endBlock(f);
    const Vec2 home = unit(b.goal - f.pos);
    const Vec2 way = ahead * -1.f + home * 0.4f;
    f.yaw = std::atan2(way.y, way.x);
    walk(w, b, way, f.phase == PH_stagger ? 0.f : k.run * 1.05f, dt);
    b.bored += dt;
    if (d > 40.f || b.bored > 25.f) b.fleeing = false, drop(b);
    return;
  }
  b.bored = d < 7.f ? 0.f : b.bored + dt;
  if (b.bored > 22.f) return drop(b);

  const Weapon& wp = weapon(f.weapon);
  const float girth = b.target == kPlayer || b.target >= 0 ? 0.f : breed(being(b.target)->race).girth * 0.5f;
  const float reach = wp.reach + girth, turn = b.race == RC_treant ? 2.2f : 6.f;
  if (f.phase != PH_swing && f.phase != PH_stagger) f.yaw = wrapAngle(f.yaw + std::clamp(wrapAngle(std::atan2(to.y, to.x) - f.yaw), -turn * dt, turn * dt));

  int busy = 0;
  for (const Being& o : beings_)
    if (&o != &b && o.near && o.target == b.target && !o.fleeing && (o.f.phase == PH_windup || o.f.phase == PH_swing || o.f.phase == PH_recover)) ++busy;
  const bool myTurn = busy < kAtOnce || f.phase == PH_windup;
  const float want = myTurn ? reach * 0.86f : reach + 1.8f;
  Vec2 go{0, 0};
  float speed = 1.7f;
  if (d > want + 0.15f) go = ahead, speed = d > want + 2.5f ? k.run : k.walk * 1.7f;
  else if (d < want - 0.6f) go = ahead * -1.f, speed = k.walk;
  else go = side * b.strafe, speed = b.race == RC_treant ? 0.f : 0.9f;
  if (f.phase == PH_stagger || (f.phase == PH_swing && d < want)) speed = 0;
  walk(w, b, go, speed, dt);

  // ---- guard
  if (humanoid(b)) {
    const float foeOff = std::fabs(wrapAngle(std::atan2(-to.y, -to.x) - foe.yaw));
    const bool danger = (foe.phase == PH_windup || foe.phase == PH_swing) && d < weapon(foe.weapon).reach + 0.9f && foeOff < 1.4f;
    if (!danger) {
      b.noticed = false;
      b.react = rng_.range(0.42f, 0.60f) - 0.28f * skill;
      if (f.phase == PH_block) endBlock(f), b.think = std::min(b.think, 0.05f + 0.25f * (1.f - skill));
    } else if (!b.noticed && (b.react -= dt) <= 0.f) {
      b.noticed = true;
      if (f.phase != PH_windup || rng_.chance(0.35f + 0.5f * skill)) startBlock(f, rng_.chance(0.30f + 0.5f * skill) ? blockFor(foe.dir) : (Dir)rng_.irange(0, DIR_COUNT - 1));
    }
  }
  // ---- sword arm
  if (f.phase == PH_windup) {
    b.hold -= dt;
    if (b.hold <= 0.f && d < reach + 0.5f) releaseAttack(f);
    else if (b.hold < -2.5f) f.phase = PH_idle, f.t = 0;
    return;
  }
  if (f.phase != PH_idle) return;
  b.think -= dt;
  if (b.think > 0.f || !myTurn || d > reach + 0.6f) return;
  Dir dir = b.race == RC_unicorn ? DIR_thrust : (Dir)rng_.irange(0, b.race == RC_treant || b.race == RC_werewolf ? DIR_over : DIR_COUNT - 1);
  if (!startAttack(f, dir)) return;
  b.hold = wp.windup + rng_.range(0.03f, 0.40f);
  b.think = rng_.range(0.6f, 1.7f) - 0.5f * skill;
  if (rng_.chance(0.3f)) b.strafe = -b.strafe;
}

void Realm::act(Scene& s, Being& b, float dt) {
  Band& band = bands_[(size_t)b.band];
  if (b.target != kNobody) {
    const Fighter* foe = b.target == kPlayer ? &s.player : (b.target >= 0 ? s.fight.villager(b.target) : fighter(b.target));
    const bool over = !foe || foe->phase == PH_down || dist(foe->pos, b.f.pos) > kGiveUp || (b.target == kPlayer && (safe_ || (!b.fleeing && !hostile(s.sim, b))));
    if (!over) return fightOn(s, b, *foe, dt);
    b.fleeing = false;
    drop(b);
  }
  if (b.f.phase == PH_stagger) return walk(s.sim.world, b, {1, 0}, 0.f, dt);
  if (scan_ <= 0.f) lookFor(s, b);
  if (b.target != kNobody) return;
  if (band.halt >= 0.f && breed(b.race).evil && dist(s.player.pos, b.f.pos) < 40.f && b.deed != DD_sleep) return hail(s, b, dt);
  // a unicorn shies away from steel and from those with blood on their hands; others may come close
  if (b.race == RC_unicorn) {
    const float d = dist(s.player.pos, b.f.pos);
    if (d < 14.f && (s.sim.player.weaponDrawn || s.sim.player.bounty >= 1.f || len(s.player.vel) > 6.f)) {
      b.goal = b.f.pos + unit(b.f.pos - s.player.pos) * 30.f;
      b.deed = DD_stroll, b.until = s.sim.minute() + 8;
      const Vec2 way = b.goal - b.f.pos;
      walk(s.sim.world, b, way, breed(b.race).run * 0.8f, dt);
      if (len(b.f.vel) > 0.1f) b.f.yaw = std::atan2(b.f.vel.y, b.f.vel.x);
      return;
    }
    if (d < 6.f && s.sim.player.health < 100.f && len(s.player.vel) < 0.5f) {
      s.player.health = std::min(100.f, s.player.health + 7.f * dt);  // Skirmish hands this back to the player
      if (rng_.chance(dt * 0.25f)) s.out.push_back({Event::Info, b.name + " lowers its horn, and the pain goes out of your wounds."});
    }
  }
  goAbout(s, b, dt);
}

// ============================================================ blows

void Realm::swing(Scene& s, Being& b, float t0, float t1) {
  if (b.target == kNobody) return;
  Fighter* foe = b.target == kPlayer ? (safe_ ? nullptr : &s.player) : (b.target >= 0 ? s.fight.villager(b.target) : (being(b.target) ? &being(b.target)->f : nullptr));
  if (!foe || foe->phase == PH_down) return;
  // the flank of something big is nearer than its middle
  Vec2 at = foe->pos;
  if (const Being* o = being(b.target)) at = at + unit(b.f.pos - at) * std::min(dist(at, b.f.pos) * 0.5f, breed(o->race).girth * 0.6f);
  if (!sweeps(b.f, t0, t1, at) || !clearLine(s.sim.world, b.f.pos, foe->pos, 0, foe->floor)) return;
  const Blow blow = strike(b.f, *foe, rng_.f());
  s.fight.clash(b.f, *foe, b.target <= kMyth ? kNobody : b.target, blow);
  if (b.target == kPlayer) {
    lastFoe_ = (int)(&b - beings_.data());
    s.out.push_back({blow.outcome == OUT_blocked ? Event::Blocked : Event::Hurt, ""});
    return;
  }
  if (Being* o = being(b.target)) {
    if (!blow.felled && o->target == kNobody) o->target = idOf(b), o->think = rng_.range(0.1f, 0.5f);
    wounded(s.sim, *o, blow.felled, idOf(b), s.out);
    return;
  }
  if (!blow.felled) return;
  // goblins rob, vampires drink; orcs and werewolves kill
  const int who = b.target;
  Agent& a = s.sim.agents[(size_t)who];
  const bool kill = b.race == RC_orc || b.race == RC_werewolf;
  const std::string how = aName(b);
  if (kill) slain(s.sim, who);
  else ++tally_.villagersHurt;
  if (!kill && b.race == RC_goblin) bands_[(size_t)b.band].coin += a.coin * 0.5f, a.coin *= 0.5f;
  s.fight.mauled(s.sim, who, how, kill);
  if (breed(b.race).folk != FK_none) {
    const std::string text = util::fmt("%s %s %s near %s.", capital(breed(b.race).plural).c_str(), kill ? "killed" : "beat down", a.name.c_str(), s.sim.world.settlements[a.settlement].name.c_str());
    s.sim.diplomacy.wrong({s.sim.minute(), breed(b.race).folk, FK_human, a.settlement, kill ? 1 : 0, text}, kill ? 14.f : 5.f);
    news(s.sim, text);
  }
  b.target = kNobody;
  if (b.race == RC_vampire || b.race == RC_werewolf) bands_[(size_t)b.band].passage = 0, b.until = 0, b.f.health = std::min(100.f, b.f.health + 40.f);
}

bool Realm::struck(Sim& sim, Skirmish& fight, Fighter& me, float t0, float t1, float within, std::vector<Event>& out) {
  Being* hit = nullptr;
  const bool fighting = fight.threats() > 0;
  for (Being& b : beings_) {
    if (!b.near || !b.alive() || !b.present) continue;
    if (fighting && b.target != kPlayer && !hostile(sim, b)) continue;  // nobody is hit by accident
    const Vec2 off = me.pos - b.f.pos;
    const float d = len(off), girth = breed(b.race).girth;
    if (d > 6.f) continue;
    const Vec2 skin = b.f.pos + unit(off) * std::min(d * 0.5f, girth * 0.6f);
    if (dist(skin, me.pos) >= within || !sweeps(me, t0, t1, skin) || !clearLine(sim.world, me.pos, skin, me.floor)) continue;
    within = dist(skin, me.pos), hit = &b;
  }
  if (!hit) return false;
  const bool wasFoe = hostile(sim, *hit) || hit->target == kPlayer;
  const Blow b = strike(me, hit->f, rng_.f());
  fight.clash(me, hit->f, kNobody, b);
  out.push_back({b.outcome == OUT_blocked ? Event::Blocked : Event::Hit, ""});
  const uint8_t folk = breed(hit->race).folk;
  if (!wasFoe && folk != FK_none)
    sim.diplomacy.wrong({sim.minute(), FK_human, folk, -1, 0, util::fmt("A stranger struck %s of the %s.", hit->name.c_str(), breed(hit->race).plural)}, 10.f);
  if (!wasFoe && !breed(hit->race).evil) {
    if (sim.player.bounty <= 0.f) out.push_back({Event::Bad, std::string("Whoever raises a hand against the ") + breed(hit->race).plural + " is an outlaw. The watch will hear of it."});
    sim.player.bounty += 40.f;
  }
  if (!b.felled) anger(sim, *hit);
  wounded(sim, *hit, b.felled, kPlayer, out);
  return true;
}

void Realm::struckBy(Sim& sim, Skirmish& fight, int agent, Fighter& villager, int id, float t0, float t1, std::vector<Event>& out) {
  Being* b = being(id);
  if (!b || !b->alive()) return;
  const Vec2 off = villager.pos - b->f.pos;
  const Vec2 skin = b->f.pos + unit(off) * std::min(len(off) * 0.5f, breed(b->race).girth * 0.6f);
  if (!sweeps(villager, t0, t1, skin) || !clearLine(sim.world, villager.pos, skin, villager.floor)) return;
  const Blow blow = strike(villager, b->f, rng_.f());
  fight.clash(villager, b->f, kNobody, blow);
  wounded(sim, *b, blow.felled, agent, out);
}

void Realm::wounded(Sim& sim, Being& b, bool felled, int by, std::vector<Event>& out) {
  const Breed& k = breed(b.race);
  Band& band = bands_[(size_t)b.band];
  if (!felled) {
    if (b.race == RC_treant) b.f.stagger *= 0.3f;  // hardly notices
    // goblins lose heart soon, orcs seldom, the others never
    const float nerve = b.race == RC_goblin ? 35.f : (b.race == RC_orc ? 15.f : 0.f);
    if (!b.fleeing && b.f.health < nerve && rng_.chance(0.5f)) {
      b.fleeing = true, b.bored = 0;
      if (b.target == kNobody) b.target = by;
      out.push_back({Event::Info, b.name + " has had enough and runs!"});
    }
    return;
  }
  fell(b, sim.minute());
  if (k.folk != FK_none && band.party.kind == Party::Raid) sim.diplomacy.soothe(k.folk, FK_human, 1.f);
  if (b.agent >= 0) {  // the villager dies with the beast
    Agent& a = sim.agents[(size_t)b.agent];
    a.spell = Agent::Free;
    sim.killAgent(a);
    slain(sim, b.agent);
    news(sim, util::fmt("The %s of %s is dead. It was %s all along!", k.name, sim.world.settlements[a.settlement].name.c_str(), a.name.c_str()));
  }
  if (by != kPlayer) {
    const Being* o = being(by);
    out.push_back({Event::Info, (o ? capital(aName(*o)) : sim.agents[(size_t)by].name) + " slays " + aName(b) + "."});
  } else {
    Player& pl = sim.player;
    std::string got;
    if (k.folk != FK_none) {
      const float share = std::floor(std::min(band.coin, 2.f + band.coin / (float)std::max(1, living(band) + 1)));
      band.coin -= share, pl.coin += share;
      if (share >= 1.f) got = util::fmt(" You take %d coins.", (int)share);
      if (hostile(sim, b)) band.angry = std::max(band.angry, sim.minute() + 240);
    }
    double reward = 0;
    if (k.evil && (k.folk == FK_none || sim.diplomacy.atWar(k.folk, FK_human)) && pl.settlement < (int)sim.world.settlements.size()) {
      Settlement& s = sim.world.settlements[(size_t)pl.settlement];
      reward = std::min(k.folk == FK_none ? 60.0 : 8.0, std::max(0.0, std::floor(s.treasury)));
      s.treasury -= reward, pl.coin += reward;
      if (reward > 0) got += util::fmt(" %s pays you %d.", s.name.c_str(), (int)reward);
    }
    out.push_back({k.evil ? Event::Info : Event::Bad, (b.agent >= 0 ? "The " + std::string(k.name) + " falls. On the ground lies " : std::string()) + b.name + (b.agent >= 0 ? "." : " falls dead.") + got});
  }
  // a band that has lost half its number runs
  if (b.race == RC_goblin && living(band) * 2 <= band.count)
    for (int i = band.first; i < band.first + band.count; ++i) {
      Being& o = beings_[(size_t)i];
      if (o.near && o.alive() && o.target != kNobody) o.fleeing = true, o.bored = 0;
    }
}

std::string Realm::beatPlayer(Sim& sim) {
  if (lastFoe_ < 0) return "";
  Being& b = beings_[(size_t)lastFoe_];
  Band& band = bands_[(size_t)b.band];
  lastFoe_ = -1;
  band.passage = sim.minute() + 12 * 60;
  const char* town = sim.world.settlements[(size_t)sim.player.settlement].name.c_str();
  if (breed(b.race).folk == FK_none) {
    if (b.race == RC_vampire) return "You feel two cold teeth, and then nothing.";
    if (b.race == RC_werewolf) return util::fmt("The beast of %s leaves you for dead.", town);
    return util::fmt("The %s has beaten you to the ground, and lets you live.", breed(b.race).name);
  }
  const double lost = std::floor(sim.player.coin * 0.5);
  sim.player.coin -= lost;
  band.coin += (float)lost;
  return util::fmt("The %s knock you senseless and take %d coins.", breed(b.race).plural, (int)lost);
}

// ============================================================ the clockwork

void Realm::step(Sim& sim, Crowd& crowd, Skirmish& fight, Fighter& player, float dt, std::vector<Event>& out) {
  Scene s{sim, crowd, fight, player, out};
  scan_ -= dt;
  const bool scanning = scan_ <= 0.f;
  if (scanning) safe_ = sim.world.insideOf(player.pos.x, player.pos.y) >= 0 || sim.player.cave >= 0;  // they do not follow indoors or underground
  for (size_t i = 0; i < bands_.size(); ++i) {
    Band& b = bands_[i];
    if (scanning && !b.known && b.race != RC_werewolf && b.race != RC_vampire && dist(b.home, player.pos) < 70.f) {
      b.known = true;
      out.push_back({Event::Info, util::fmt("You have found %s, %s of the %s. It is on your map now.", b.name.c_str(), b.race == RC_dwarf ? "a hold" : (breed(b.race).evil ? "a camp" : "a place"), breed(b.race).plural)});
    }
    if (b.halt < 0.f) continue;
    float nearest = 1e9f;
    for (int k = b.first; k < b.first + b.count; ++k)
      if (beings_[(size_t)k].near && beings_[(size_t)k].alive()) nearest = std::min(nearest, dist(beings_[(size_t)k].f.pos, player.pos));
    b.halt -= dt;
    if (safe_ || nearest > breed(b.race).notice * 1.5f || b.passage > sim.minute()) b.halt = -1;  // gone, or agreed
    else if (b.halt < 0.f || sim.player.weaponDrawn) b.halt = -1, b.angry = sim.minute() + 60;     // time is up
  }
  for (Being& b : beings_) {
    if (!b.alive()) {
      if (b.near && (b.downFor += dt) > kLies) b.near = false;
      continue;
    }
    if (scanning) {
      const float d = dist(b.f.pos, player.pos);
      if (b.present && !b.near && d < kNear) {
        b.near = true;
        b.stuck = 0;
        drop(b);
        // out of the wall or the pond that the journey led through
        for (int k = 0; k < 60 && (!dry(sim.world, b.f.pos) || sim.world.blocked(b.f.pos.x, b.f.pos.y, breed(b.race).girth)); ++k)
          b.f.pos = b.f.pos + turned({1.5f, 0}, (float)k * 0.9f) * (1.f + 0.2f * (float)k);
      } else if (b.near && (!b.present || d > kNear * 1.25f)) {
        b.near = b.fleeing = false;
        b.route.clear(), b.routeTo = {-1e9f, 0};
        drop(b);
      }
    }
    if (!b.near) continue;
    act(s, b, dt);
    keepApart(sim.world, b, player.pos);
    const float t0 = b.f.t;
    const bool swinging = b.f.phase == PH_swing;
    advance(b.f, dt);
    if (swinging && !b.f.struck) swing(s, b, t0, t0 + dt);
    if (player.phase == PH_down) return;
  }
  if (scanning) scan_ = 0.35f;
}

}  // namespace myth
