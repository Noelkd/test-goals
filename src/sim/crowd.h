#pragma once
// The people one can see around the player, walking in real time.
//
// The simulation moves an agent a whole minute's walk (up to 87 m) in one tick, and a minute lasts one real
// second, so Agent::x, y jump and cannot be drawn or fought. The crowd gives everybody near the player a
// body that walks after its agent at a human pace, through the streets, doors and rooms. It only reads the
// simulation: villagers keep their hours however long the walk looks. When an agent has been to several places
// in the meantime, the body finishes the walk it is on and then heads for wherever the agent is by then.
//
// Anything that happens face to face (drawing, talking, fighting) should use bodies, not Agent::x, y.
#include <cstdint>
#include <vector>

#include "world/world.h"

class Sim;
struct Agent;

struct Body {
  int agent = -1;               // index into Sim::agents
  Vec2 pos;
  float yaw = 0;                // direction they walk in or face
  bool walking = false;
  bool arrived = false;         // at the very place where the agent is: what the agent does can be seen
  bool lying = false;           // in bed
  bool held = false;            // moved by somebody else (a fight), see Crowd::hold()
  int building = -1, room = -1; // the rooms they are in, -1 outdoors
  int floor = 0;                // 1 upstairs, 0 on the ground floor and outdoors; it changes halfway up the stairs
  int chatWith = -1;            // agent index of the one they are talking to, or -1

  // the walk they are on
  std::vector<Vec2> route;
  int next = 0;
  int outFrom = 0, outTo = 0;   // while next is after outFrom and before outTo they are out in the streets
  bool settingOff = false;      // about to leave: not everybody walks out on the same stroke of the clock
  double waitUntil = 0;         // they stay where they are for a moment after a walk
  double chatUntil = 0, chatAgainAt = 0;
};

class Crowd {
 public:
  float radius = 220.f;  // agents within this distance of the player get a body

  // Somebody whose agent is held in a talk without a partner (Agent::chatUntil is set, chatWith is 0: the player)
  // stands still and faces Agent::chatYaw; update(sim, 0) turns them while the game is paused.
  // Walk everybody on by this much sim time (a minute is a real second at normal speed). Call it every frame.
  void update(const Sim& sim, float minutes);
  // Take over somebody's body, frame by frame, until letGo(): then they walk on from where they were left.
  void hold(const Sim& sim, int agent, Vec2 pos, float yaw, bool walking, int floor);
  void letGo(int agent);
  // Put everybody straight where their agents are: after a new world, a teleport or a jump in time.
  void reset(const Sim& sim);

  const std::vector<Body>& bodies() const { return bodies_; }
  const Body* bodyOf(int agent) const;  // nullptr when that agent is not nearby
  // The closest body, or nullptr. building: only people inside that building, or with -1 only people outdoors.
  // floor: only people on that floor, or with -1 on any.
  static constexpr int kAnywhere = -2;
  const Body* nearest(Vec2 p, float maxDist, float* distOut = nullptr, int building = kAnywhere, int floor = -1) const;

  static constexpr float kLateLighter = 4.4f;  // a lamplighter who has fallen behind their round runs
  static float pace(uint32_t agentId);  // metres per sim minute, so per real second at normal speed

 private:
  void sync(const Sim& sim);                    // once per tick: who is here and where they are heading
  void enter(const Sim& sim, int agent, Vec2 at, int floor);
  void plan(const Sim& sim, Body& b);
  void walk(const Sim& sim, Body& b, float minutes);
  void chats(const Sim& sim);
  Vec2 standingSpot(const Sim& sim, const Agent& a) const;

  std::vector<Body> bodies_;
  std::vector<int> slot_;    // agent -> index into bodies_, or -1
  std::vector<Vec2> last_;   // where every agent was at the last tick
  std::vector<uint8_t> lastFloor_;
  double clock_ = 0;         // sim minutes since the reset
  int32_t minute_ = -1;      // sim minute of the last sync
};
