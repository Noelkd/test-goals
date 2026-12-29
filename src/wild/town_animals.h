#pragma once
// The cats, dogs and mice around the player, walking in real time like the people of sim/crowd.h.
//
// Sim::pets says which there are and whose they are; this shows what they do. Dogs run after their owner, in their very
// footsteps, wait before the door while the owner is at work or in the tavern, and sleep at home. Cats sleep by day,
// at home or on the doorstep, and prowl the streets at night, where they go after mice. Mice keep to the foot of a wall and
// bolt for their hole from cats, and from feet that come too near. Nobody can hurt a pet.
//
// Animals stay on the ground floor. How they look is in game/beast.cpp.
#include <cstdint>
#include <vector>

#include "core/rng.h"
#include "sim/crowd.h"
#include "sim/pets.h"
#include "wild/wildlife.h"

namespace wild {

struct TownAnimal {
  uint32_t pet = 0;            // Pet::id
  Animal a;                    // where it is and what it does, for the renderer
  int building = -1;           // whose rooms it is in, or -1 outdoors
  bool hidden = false;         // a mouse in its hole, or in the player's pocket

  static constexpr int kNobody = -1, kPlayer = -2;
  int leader = kNobody;        // whom it follows now: kPlayer or an agent
  std::vector<Vec2> route;
  size_t next = 0;
  float pace = 0;              // metres per second it means to go
  Vec2 lead;                   // the last footstep of its leader on the route
  bool trailing = false;       // the route ends where its leader walks
  bool homing = false;         // on the way home
  int waitsAt = -1;            // the building before which it waits
  Mood rest = MD_sit;          // once it has arrived
  double until = 0;            // it stays where it is
  double still = 0;            // since when it has not moved
  double meetAgain = 0;        // it stops for the player, but not all the time
  uint32_t prey = 0;           // the mouse it is after
  double look = 0;             // when it looks round again
};

class TownAnimals {
 public:
  void reset(const Sim& sim, const Crowd& crowd);
  // minutes of the simulation, so real seconds at normal speed. Call it every frame, after Crowd::update.
  void update(Sim& sim, const Crowd& crowd, float minutes);
  const std::vector<TownAnimal>& all() const { return all_; }
  const TownAnimal* find(uint32_t pet) const;
  // The one the player looks at and could stroke. *score: the lower the better, comparable to scoreOf() somebody else.
  const TownAnimal* inFront(const Sim& sim, float* score = nullptr) const;
  static float scoreOf(const Player& pl, Vec2 at);
  void greet(uint32_t pet, Vec2 by);   // it sits down and looks up at somebody

  static bool prowls(const Pet& p, float hour);  // a cat's time to be out and about
  static constexpr float kReach = 3.f;
  static constexpr float kWake = 190.f;      // outdoors; cats and dogs this near the player are alive
  static constexpr float kWakeMouse = 55.f;
  static constexpr float kWakeInside = 45.f;
  static constexpr float kRange = 90.f;      // metres a cat goes from home

  bool outdoors(const Sim& sim, const Pet& p) const;   // a pet cat that is out now

 private:
  struct Leader { bool any = false; Vec2 pos; float yaw = 0; int building = -1, floor = 0; bool lost = false; };
  int leaderOf(const Sim& sim, const Crowd& crowd, const Pet& p, int home) const;
  Leader where(const Sim& sim, const Crowd& crowd, int leader) const;
  void place(const Sim& sim, const Crowd& crowd, const Pet& p, TownAnimal& t) const;
  void sync(const Sim& sim, const Crowd& crowd, bool fresh);
  void way(const Sim& sim, TownAnimal& t, int town, Vec2 to, int into) const;
  void think(Sim& sim, const Crowd& crowd, TownAnimal& t, const Pet& p, float minutes);
  void follow(const Sim& sim, TownAnimal& t, const Pet& p, const Leader& l, float minutes);
  void potter(const Sim& sim, TownAnimal& t, const Pet& p, int home);
  void prowl(const Sim& sim, TownAnimal& t, int town, Vec2 base, float range);
  void mouse(const Sim& sim, const Crowd& crowd, TownAnimal& t, const Pet& p);
  bool hunt(Sim& sim, TownAnimal& t);
  void walk(const Sim& sim, TownAnimal& t, float minutes);
  void stay(TownAnimal& t, Mood m, double lasts);
  static bool nearBy(const World& w, Vec2 p, float radius);

  std::vector<TownAnimal> all_;
  std::vector<uint32_t> eaten_;
  double clock_ = 0;
  int32_t minute_ = -1;
  Vec2 from_{-1e9f, -1e9f}, player_{-1e9f, -1e9f};
  float playerPace_ = 0;
  Rng rng_;
};

Species speciesOf(uint8_t petKind);

}  // namespace wild
