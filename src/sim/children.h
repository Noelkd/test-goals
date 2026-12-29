#pragma once
// The children near the player. They have no agent, so nothing in the simulation depends on what they do here: by day
// they play in the street before their homes, with those of the neighbours, at noon they go in to eat, and at dusk
// they go in for the night. Crowd owns and moves them, and everything here only reads the simulation.
#include <cstdint>
#include <set>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Body;

struct Child {
  PersonId id = kNoPerson;
  Vec2 pos;
  float yaw = 0;
  bool walking = false;
  bool abed = false;      // not to be seen
  bool talking = false;   // sits out the chase with the others
  int building = -1;      // their home while they are in it, on the ground floor; -1 outdoors

  int home = -1;
  Vec2 spot;              // where the children of these houses play
  std::vector<Vec2> route;
  size_t next = 0;
  float speed = 1.2f;     // metres per sim minute
  double until = 0;       // they stay where they are until then
};

class Children {
 public:
  static constexpr float kRadius = 110.f;      // of the player: their homes, not they themselves
  static constexpr float kYoungest = 3.f;      // smaller ones stay in the cradle
  static constexpr float kWalk = 1.2f, kRun = 3.f;
  static constexpr int kGroup = 6;             // more do not play together
  static constexpr float kPlayground = 7.f;    // how far from the spot they run

  void reset(const Sim& sim);
  void update(const Sim& sim, const std::vector<Body>& people, float minutes);
  const std::vector<Child>& all() const { return all_; }
  const Child* nearest(Vec2 p, float maxDist, int building, float* distOut = nullptr) const;
  // Should they be out in the streets at this hour?
  static bool outAt(const Sim& sim, PersonId id, float hour);

 private:
  void sync(const Sim& sim, bool fresh);
  void group(const Sim& sim, int town);
  Vec2 step(const World& w, int home) const;   // the street before the door
  Vec2 roomSpot(const Sim& sim, const Child& c, uint32_t key) const;
  void decide(const Sim& sim, Child& c);
  void walk(const Sim& sim, Child& c, float minutes);

  std::vector<Child> all_;
  std::unordered_map<int, Vec2> spots_;         // by home, for today
  std::set<int> grouped_;                       // the towns shared out today
  Vec2 from_;                                   // where the player was at the last sync
  int32_t minute_ = -1;
  int day_ = -1;
  double clock_ = 0;
  uint32_t dice_ = 0;
};
