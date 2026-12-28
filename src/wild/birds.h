#pragma once
// Birds: songbirds, crows, gulls, owls, and the hens and roosters of the farms.
//
// Like the animals of wild/wildlife.h they belong to places that follow from the world seed, live in real time around
// the player, and know nothing about drawing (game/bird.h). They feed on the ground, sit on trees and bushes, fly up
// when somebody comes near, and call. A call is an event with a place, so that it can be heard from the very bird that
// opens its beak: see takeCalls().
#include <cstdint>
#include <vector>

#include "core/rng.h"
#include "sim/crowd.h"
#include "sim/sim.h"

namespace wild {

enum BirdKind : uint8_t { BI_songbird = 0, BI_crow, BI_gull, BI_owl, BI_hen, BI_rooster, BI_COUNT };
const char* birdName(uint8_t kind);
inline bool poultry(uint8_t kind) { return kind == BI_hen || kind == BI_rooster; }

struct Perch {     // the top of a tree or a bush
  Vec2 at;
  float y = 0;     // metres above the sea, where the feet go
  bool bush = false;
};

enum BirdState : uint8_t {
  BS_ground = 0,   // feeding, with a few steps now and then; gulls also float on the water
  BS_perch,        // sitting on a tree or a bush
  BS_fly,          // on the way to `goal`
  BS_soar,         // circling
  BS_sleep
};

struct Bird {
  uint32_t id = 0;       // the same whenever the place wakes up
  BirdKind kind = BI_songbird;
  BirdState state = BS_ground;
  int64_t place = 0;
  Vec2 pos, home;
  float y = 0;           // height of the feet, metres above the sea
  float yaw = 0, bank = 0, climb = 0;  // climb: metres per second
  float speed = 0;
  float flap = 0;        // wing beat, radians
  float flapping = 0;    // 0 gliding .. 1 beating its wings
  float stateFor = 0, stateEnds = 0;
  float sinceCall = 99;  // seconds since the last call began: the beak is open for the first half second
  float nextCall = 0;
  float startle = -1;    // seconds until it takes wing, when frightened
  bool afloat = false;
  // where it is going
  Vec2 goal, from;       // from: what frightened it
  float goalY = 0;
  bool goalPerch = false;
  float ring = 0;        // radius of the circle it soars in
  float walk = 0;        // seconds of walking left
};

struct BirdCall {
  uint32_t bird = 0;     // Bird::id
  BirdKind kind = BI_songbird;
  Vec2 pos;
  float y = 0;
  bool alarm = false;    // frightened up
};

class Birds {
 public:
  void reset(const Sim& sim);
  // Call it every frame. perches: the trees and bushes near the player, as they are drawn.
  void update(const Sim& sim, const Crowd& crowd, const std::vector<Perch>& perches, float dt);
  const std::vector<Bird>& birds() const { return birds_; }
  // The calls since the last time this was asked.
  std::vector<BirdCall> takeCalls();

  static constexpr float kPlace = 80.f;    // side of a place, metres
  static constexpr float kWake = 170.f;    // places this near the player come alive
  static constexpr float kForget = 230.f;

  struct Flock { BirdKind kind; int count; Vec2 home; };
  bool flock(const World& w, int px, int py, Flock* out) const;  // who lives in a place

 private:
  void wakePlaces(const Sim& sim, Vec2 at);
  void live(const Sim& sim, Bird& b, const std::vector<Perch>& perches, bool night, float dt);
  void steer(const World& w, Bird& b, Vec2 to, float toY, float dt);
  void takeWing(const World& w, Bird& b, const std::vector<Perch>& perches);
  bool choosePerch(const World& w, Bird& b, const std::vector<Perch>& perches);
  bool chooseGround(const World& w, Bird& b);
  void rest(Bird& b, BirdState s, float seconds);
  void call(Bird& b, bool alarm = false);

  std::vector<Bird> birds_;
  std::vector<int64_t> awake_;
  std::vector<BirdCall> calls_;
  Rng rng_;
  Vec2 wokeAt_{-1e9f, -1e9f};
  float scan_ = 0;
};

}  // namespace wild
