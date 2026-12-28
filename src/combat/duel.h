#pragma once
// The rules of a melee: weapons, directional swings and blocks, and the timing of one fighter's arms.
// Nothing here knows about the island, villagers or drawing; see combat/skirmish.h for that.
//
// Directions are always in the frame of the fighter who makes them: a swing from my right reaches
// somebody facing me on their left, and that is the side they must block. Overhead swings are met
// with a high block and thrusts with a low one.
#include <cstdint>

#include "world/world.h"

namespace combat {

enum Dir : uint8_t { DIR_right = 0, DIR_left, DIR_over, DIR_thrust, DIR_COUNT };
const char* dirName(uint8_t d);
Dir blockFor(Dir attack);  // the block that stops this attack

enum WeaponId : uint8_t { WP_fists = 0, WP_cudgel, WP_knife, WP_sword,
                          WP_fangs, WP_tusks, WP_claws,  // of wild animals (src/wild)
                          WP_axe, WP_hammer, WP_talons, WP_horn, WP_bough,  // of other folks and beasts (src/myth)
                          WP_COUNT };
struct Weapon {
  const char* name;
  float damage;    // health taken by a clean hit from a standing start
  float reach;     // metres, from the middle of the wielder
  float windup;    // seconds to draw it back; it can be held there
  float swing;     // seconds the blade is dangerous
  float recover;   // seconds until the next move after a miss
  bool blunt;      // knocks people out instead of killing them
};
const Weapon& weapon(uint8_t id);

enum Phase : uint8_t { PH_idle = 0, PH_windup, PH_swing, PH_recover, PH_block, PH_stagger, PH_down };
const char* phaseName(uint8_t p);

struct Fighter {
  Vec2 pos, vel;            // metres, metres per second
  float yaw = 0;
  int floor = 0;            // 1 upstairs in a building, else 0
  float health = 100;       // 0..100
  float armour = 0;         // share of the damage it takes away
  float skill = 30;         // 0..100
  uint8_t weapon = WP_fists;
  Phase phase = PH_idle;
  Dir dir = DIR_right;      // of the swing or the block
  float t = 0;              // seconds in this phase
  float stagger = 0;        // length of the current stagger
  bool released = false;    // the attack button was let go: swing as soon as it is drawn back
  bool struck = false;      // this swing has already hit something
};

// ---- orders. Each returns whether the fighter could obey.
bool startAttack(Fighter& f, Dir d);   // draws the weapon back and holds it
bool releaseAttack(Fighter& f);        // lets the swing go (once drawn back)
bool startBlock(Fighter& f, Dir d);    // also calls off a swing that is still drawn back (a feint)
void endBlock(Fighter& f);
void stagger(Fighter& f, float seconds);

void advance(Fighter& f, float dt);    // timing only

// Where the blade points relative to the fighter's yaw, `t` seconds into a swing (positive = to the right).
float bladeAngle(const Fighter& f, float t);
// Does the blade pass over a body standing at `target` between two moments of this swing?
bool sweeps(const Fighter& f, float t0, float t1, const Vec2& target);

enum Outcome : uint8_t { OUT_hit = 0, OUT_blocked, OUT_glanced };
struct Blow {
  Outcome outcome = OUT_hit;
  float damage = 0;
  bool felled = false;
};
// Lands the attacker's current swing on the defender and staggers whoever deserves it.
// luck: 0..1, spreads the damage by a tenth either way.
Blow strike(Fighter& attacker, Fighter& defender, float luck);

// The direction picked by moving the mouse; `last` is kept when it has hardly moved.
Dir dirFromMouse(float dx, float dy, Dir last);

float wrapAngle(float a);  // to -pi..pi

}  // namespace combat
