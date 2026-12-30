#pragma once
// Fights on the island. Runs in real time (every frame), next to the simulation's minutes: it takes
// villagers out of their daily round while they fight, moves their bodies in the Crowd, and gives them back
// afterwards. Who is where is always read from the bodies one can see, never from Agent::x, y.
#include <string>
#include <unordered_map>
#include <vector>

#include "combat/duel.h"
#include "core/rng.h"
#include "sim/crowd.h"
#include "sim/sim.h"

namespace combat {

constexpr int kPlayer = -1, kNobody = -2;
constexpr int kBeast = -10;  // animals are kBeast, kBeast - 1, ... (see Beasts::fighter)
constexpr int kMyth = -100000000;  // and the folks and beasts of src/myth kMyth, kMyth - 1, ...

enum Side : uint8_t { SIDE_outlaw = 0, SIDE_law, SIDE_folk, SIDE_beast };

struct Combatant {
  Fighter f;
  int agent = kNobody;      // index into Sim::agents
  Side side = SIDE_folk;
  int target = kNobody;     // agent index, kPlayer or an animal
  bool fleeing = false;
  bool looted = false;
  // the head of an NPC
  float think = 0;          // seconds until the next decision
  float react = 0;          // seconds until an incoming swing has been noticed
  bool noticed = false;     // the swing coming at them has been dealt with
  float hold = 0;           // seconds to keep a swing drawn back
  float strafe = 1;
  float bored = 0;          // seconds without a target in reach
  float downFor = 0;
};

struct Fallen {               // somebody who was killed, left lying for a while
  Vec2 pos;
  float yaw = 0, age = 0;
  int agent = kNobody;
  int floor = 0;
};

struct PlayerInput {
  bool attackPressed = false, attackHeld = false;
  bool blockHeld = false;
  Dir dir = DIR_right;      // where the mouse was last pushed
};

struct Event {
  enum Kind : uint8_t { Info = 0, Warning, Bad, Hurt, Hit, Blocked } kind = Info;
  std::string text;         // empty for Hurt, Hit and Blocked
};

// Does nothing solid stand between two places, each on its floor? The stairs lead from one to the other.
bool clearLine(const World& w, const Vec2& a, const Vec2& b, int floorA = 0, int floorB = 0);

class Skirmish;

// Creatures that are not villagers (src/wild). They share the fights: the blade that swings at people can hit
// them, and they go for the player and, through Skirmish::engage() and mauled(), for villagers.
class Beasts {
 public:
  virtual ~Beasts() = default;
  virtual void step(Sim& sim, Crowd& crowd, Skirmish& fight, Fighter& player, float dt, std::vector<Event>& out) = 0;
  // The player's swing between two moments: true when it struck a creature closer than `within`.
  virtual bool struck(Sim& sim, Skirmish& fight, Fighter& player, float t0, float t1, float within, std::vector<Event>& out) = 0;
  // A villager's swing between two moments at the animal they fight, or another that is after them.
  virtual void struckBy(Sim& sim, Skirmish& fight, int agent, Fighter& villager, int beast, float t0, float t1, std::vector<Event>& out) = 0;
  virtual const Fighter* fighter(int beast) const = 0;  // nullptr once it is dead or gone
  virtual int hunterOf(int agent, Vec2 at) const = 0;   // the nearest animal after this villager, or kNobody
  virtual int threats() const = 0;  // how many are after the player
  virtual void calm() = 0;          // the player is beaten: they lose interest
  // The player has been beaten: if one of these did it, takes what they take and returns what happened, else "".
  virtual std::string beatPlayer(Sim&) { return ""; }
};

struct Clash {                // a blow that met somebody, for whoever wants to show or sound it
  Vec2 at;
  uint8_t weapon = WP_fists, guard = WP_fists;  // of the attacker and of the one who was struck at
  Outcome outcome = OUT_hit;
  bool felled = false;
  int victim = kNobody;       // agent index, kPlayer, or kNobody for an animal
};

class Skirmish {
 public:
  void setBeasts(Beasts* b, Beasts* more = nullptr) { beasts_.clear(); for (Beasts* k : {b, more}) if (k) beasts_.push_back(k); }
  void reset(Sim& sim);
  void update(Sim& sim, Crowd& crowd, const PlayerInput& in, float dt);
  void endAll(Sim& sim, Crowd& crowd);    // everybody goes home (before time is skipped)

  // player's weapon
  static bool owns(const Sim& sim, uint8_t weaponId);
  void nextWeapon(Sim& sim);
  void drawWeapon(Sim& sim, bool drawn);

  const Fighter& player() const { return me_; }
  const std::vector<Combatant>& fighters() const { return them_; }
  const std::vector<Fallen>& fallen() const { return fallen_; }
  const Combatant* find(int agent) const;
  // For the animals: somebody who is in the fight (nullptr if not), and what becomes of them when they are beaten.
  Fighter* villager(int agent);
  void clash(const Fighter& from, const Fighter& to, int victim, const Blow& b);
  void mauled(Sim& sim, int agent, const std::string& by, bool killed);
  int threats() const;      // people and animals fighting the player right now
  // Would hitting somebody here be an accident? Yes if a foe in reach of the player is nearer to where they aim.
  bool byAccident(Vec2 at) const;
  float playerSpeed() const;  // share of the walking speed left while fighting
  // Nearest outlaw lying in wait outside the towns, or -1.
  int lurkingOutlaw(const Sim& sim, const Crowd& crowd, float maxDist, Vec2* at = nullptr) const;
  std::vector<Event> takeEvents();
  std::vector<Clash> takeClashes();

  Combatant* engage(Sim& sim, Crowd& crowd, int agent, int target);  // draws a villager into the fight
  Combatant* goFor(Sim& sim, Crowd& crowd, int agent, int target);   // and one who means it: they take up what weapon they have

 private:
  Combatant* seek(int agent);
  void step(Sim& sim, Crowd& crowd, float dt);
  void lookAround(Sim& sim, Crowd& crowd);
  void thieves(Sim& sim, Crowd& crowd);   // witnesses who go for one (sim/theft.h)
  void think(Sim& sim, Combatant& c, float dt);
  void walk(Sim& sim, Combatant& c, Vec2 dir, float speed, float dt);
  void playerSwing(Sim& sim, Crowd& crowd, float t0, float t1);
  void npcSwing(Sim& sim, Combatant& c, float t0, float t1);
  void felled(Sim& sim, Combatant& victim, int byAgent, bool blunt);
  void layLow(Sim& sim, Combatant& victim, bool blunt);  // knocked out or dead
  void playerDown(Sim& sim, Crowd& crowd, Side by);
  void crime(Sim& sim, int coins, const char* what);
  void release(Sim& sim, Crowd& crowd, Combatant& c);
  const Fighter* fighterOf(int who) const;
  Fighter* fighterOf(int who);
  bool lawful(const Sim& sim, const Agent& a) const;
  bool outlaw(const Sim& sim, const Agent& a) const;
  bool lurking(const Sim& sim, const Agent& a, const Vec2& at, bool indoors) const;
  void say(Event::Kind k, const std::string& t = "") { events_.push_back({k, t}); }

  std::vector<Beasts*> beasts_;
  int hunterOf(int agent, Vec2 at) const;  // the nearest creature after them, or kNobody
  Fighter me_;
  Vec2 lastPos_;
  bool hasLast_ = false;
  std::vector<Combatant> them_;
  std::vector<Fallen> fallen_;
  std::vector<Event> events_;
  std::vector<Clash> clashes_;
  std::unordered_map<int, float> truce_;  // agent -> seconds before they will pick a fight again
  Rng rng_;
  float scan_ = 0;
  float wantSwing_ = 0;       // an attack ordered a moment too early still counts
  Side downedBy_ = SIDE_outlaw;
};

}  // namespace combat
