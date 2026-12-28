#include "combat/duel.h"

#include <algorithm>
#include <cmath>

namespace combat {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kBody = 0.35f;          // radius of the body a blade can touch
constexpr float kSweep = 1.25f;         // side swings cross this far to either side
constexpr float kNarrow = 0.12f;        // overheads and thrusts only reach what is straight ahead
constexpr float kBlockArc = 1.3f;       // a guard covers this far to either side of where one looks
constexpr float kBlockedStagger = 0.5f; // the attacker's arm is thrown back: the moment to riposte
constexpr float kHitStagger = 0.38f;

// GUESS: all of these numbers are first guesses, to be tuned by playing.
const Weapon kWeapons[WP_COUNT] = {
    //  name      damage reach windup swing recover blunt
    {"Fists",      7.f, 1.25f, 0.28f, 0.22f, 0.28f, true},
    {"Cudgel",    16.f, 1.85f, 0.42f, 0.30f, 0.38f, true},
    {"Knife",     15.f, 1.45f, 0.26f, 0.20f, 0.26f, false},
    {"Sword",     25.f, 2.10f, 0.42f, 0.28f, 0.36f, false},
    {"Fangs",     11.f, 1.55f, 0.45f, 0.26f, 0.45f, false},
    {"Tusks",     19.f, 1.45f, 0.50f, 0.32f, 0.50f, false},
    {"Claws",     27.f, 2.05f, 0.62f, 0.34f, 0.60f, false},
    {"Axe",       27.f, 2.00f, 0.55f, 0.32f, 0.48f, false},
    {"Hammer",    22.f, 1.85f, 0.52f, 0.30f, 0.44f, true},
    {"Talons",    16.f, 1.60f, 0.30f, 0.22f, 0.32f, false},
    {"Horn",      24.f, 1.90f, 0.45f, 0.28f, 0.45f, false},
    {"Bough",     34.f, 3.60f, 0.95f, 0.42f, 0.85f, true},
};
}  // namespace

const char* dirName(uint8_t d) {
  static const char* n[DIR_COUNT] = {"right", "left", "overhead", "thrust"};
  return d < DIR_COUNT ? n[d] : "?";
}

const char* phaseName(uint8_t p) {
  static const char* n[] = {"idle", "windup", "swing", "recover", "block", "stagger", "down"};
  return p <= PH_down ? n[p] : "?";
}

Dir blockFor(Dir attack) {
  if (attack == DIR_right) return DIR_left;
  if (attack == DIR_left) return DIR_right;
  return attack;
}

const Weapon& weapon(uint8_t id) { return kWeapons[id < WP_COUNT ? id : (uint8_t)WP_fists]; }

float wrapAngle(float a) { return std::remainder(a, 2.f * kPi); }

static void enter(Fighter& f, Phase p) {
  f.phase = p;
  f.t = 0;
}

bool startAttack(Fighter& f, Dir d) {
  if (f.phase != PH_idle && f.phase != PH_block) return false;
  enter(f, PH_windup);
  f.dir = d;
  f.released = false;
  f.struck = false;
  return true;
}

bool releaseAttack(Fighter& f) {
  if (f.phase != PH_windup) return false;
  f.released = true;
  return true;
}

bool startBlock(Fighter& f, Dir d) {
  if (f.phase != PH_idle && f.phase != PH_windup && f.phase != PH_block) return false;
  if (f.phase != PH_block) enter(f, PH_block);
  f.dir = d;
  return true;
}

void endBlock(Fighter& f) {
  if (f.phase == PH_block) enter(f, PH_idle);
}

void stagger(Fighter& f, float seconds) {
  if (f.phase == PH_down) return;
  enter(f, PH_stagger);
  f.stagger = seconds;
}

void advance(Fighter& f, float dt) {
  const Weapon& w = weapon(f.weapon);
  f.t += dt;
  switch (f.phase) {
    case PH_windup:
      if (f.released && f.t >= w.windup) enter(f, PH_swing);
      break;
    case PH_swing:
      if (f.t >= w.swing) enter(f, PH_recover);
      break;
    case PH_recover:
      if (f.t >= w.recover) enter(f, PH_idle);
      break;
    case PH_stagger:
      if (f.t >= f.stagger) enter(f, PH_idle);
      break;
    default: break;
  }
}

float bladeAngle(const Fighter& f, float t) {
  const float k = std::clamp(t / weapon(f.weapon).swing, 0.f, 1.f);
  if (f.dir == DIR_right) return kSweep * (1.f - 2.f * k);
  if (f.dir == DIR_left) return -kSweep * (1.f - 2.f * k);
  return 0.f;
}

bool sweeps(const Fighter& f, float t0, float t1, const Vec2& target) {
  const float d = dist(f.pos, target);
  const float reach = weapon(f.weapon).reach + (f.dir == DIR_thrust ? 0.2f : 0.f);
  if (d > reach + kBody) return false;
  if (d < 0.05f) return true;
  const float at = wrapAngle(std::atan2(target.y - f.pos.y, target.x - f.pos.x) - f.yaw);
  const float half = std::asin(std::min(1.f, kBody / std::max(kBody, d)));
  if (f.dir == DIR_over || f.dir == DIR_thrust) {
    // these land part-way through: the arm has to come down or stretch out first
    const float land = weapon(f.weapon).swing * 0.4f;
    return t1 >= land && std::fabs(at) <= half + kNarrow;
  }
  const float a = bladeAngle(f, t0), b = bladeAngle(f, t1);
  return at + half >= std::min(a, b) && at - half <= std::max(a, b);
}

Blow strike(Fighter& attacker, Fighter& defender, float luck) {
  Blow out;
  attacker.struck = true;
  const Weapon& w = weapon(attacker.weapon);

  // the faster the two close on each other, the harder the blow
  Vec2 to = defender.pos - attacker.pos;
  const float d = std::max(0.05f, std::sqrt(to.x * to.x + to.y * to.y));
  to = to * (1.f / d);
  const Vec2 rel = attacker.vel - defender.vel;
  const float closing = rel.x * to.x + rel.y * to.y;
  static const float kDir[DIR_COUNT] = {1.f, 1.f, 1.2f, 0.95f};
  float dmg = w.damage * kDir[attacker.dir] * std::clamp(1.f + 0.07f * closing, 0.7f, 1.45f);
  dmg *= 1.f + 0.25f * std::clamp(attacker.skill, 0.f, 100.f) / 100.f;
  dmg *= 0.9f + 0.2f * std::clamp(luck, 0.f, 1.f);
  dmg *= 1.f - std::clamp(defender.armour, 0.f, 0.9f);

  const float facing = wrapAngle(std::atan2(-to.y, -to.x) - defender.yaw);
  const bool guarded = defender.phase == PH_block && std::fabs(facing) <= kBlockArc && defender.dir == blockFor(attacker.dir);
  if (guarded && (defender.weapon != WP_fists || attacker.weapon == WP_fists)) {
    out.outcome = OUT_blocked;
    stagger(attacker, kBlockedStagger);
    return out;
  }
  if (guarded) {  // bare arms against steel only soften it
    out.outcome = OUT_glanced;
    dmg *= 0.5f;
  }
  out.damage = std::min(dmg, defender.health);
  defender.health -= out.damage;
  if (defender.health <= 0.01f) {
    defender.health = 0;
    enter(defender, PH_down);
    out.felled = true;
  } else {
    stagger(defender, kHitStagger);
  }
  return out;
}

Dir dirFromMouse(float dx, float dy, Dir last) {
  if (dx * dx + dy * dy < 4.f * 4.f) return last;
  if (std::fabs(dx) >= std::fabs(dy)) return dx > 0 ? DIR_right : DIR_left;
  return dy < 0 ? DIR_over : DIR_thrust;  // screen y grows downwards
}

}  // namespace combat
