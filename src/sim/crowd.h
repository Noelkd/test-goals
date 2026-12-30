#pragma once
// The people one can see around the player, walking in real time.
//
// The simulation moves an agent a whole minute's walk (up to 87 m) in one tick, and a minute lasts one real
// second, so Agent::x, y jump and cannot be drawn or fought. The crowd gives everybody near the player a
// body that walks after its agent at a human pace, through the streets, doors and rooms. It only reads the
// simulation: villagers keep their hours however long the walk looks. When an agent has been to several places
// in the meantime, the body finishes the walk it is on and then heads for wherever the agent is by then.
//
// People give each other room: walkers keep to the right, step round whoever is in the way and queue behind
// slower ones; those standing about shuffle apart. In a crush (a doorway, a narrow lane) they need less and less
// room until they are through, so nobody is ever stuck.
//
// Anything that happens face to face (drawing, talking, fighting) should use bodies, not Agent::x, y.
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "sim/children.h"
#include "world/world.h"

class FoldTables;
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
  bool quarrel = false;         // and it is going badly

  // the walk they are on
  std::vector<Vec2> route;
  int next = 0;
  Vec2 place;                   // the end of their last walk; they may stand a little beside it if it is taken
  float squeeze = 0;            // 0 at ease .. 1 pressing through a crush without minding others
  int noWayRound = -1;          // the point of the route to which a house bars the way: they go straight there
  int outFrom = 0, outTo = 0;   // while next is after outFrom and before outTo they are out in the streets
  bool toInside = false;        // the walk ends in a building
  int face = -1;                // the point of the route that is reached over a rock face, on hooks and rope (sim/expeditions.h)
  float faceYaw = 0, facePace = 1;  // the way they look while they climb it, and metres on the map in a minute
  bool climbing() const { return walking && face >= 0 && next == face; }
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
  const Children& children() const { return children_; }
  const Body* bodyOf(int agent) const;  // nullptr when that agent is not nearby
  // The closest body, or nullptr. building: only people inside that building, or with -1 only people outdoors.
  // floor: only people on that floor, or with -1 on any.
  static constexpr int kAnywhere = -2;
  const Body* nearest(Vec2 p, float maxDist, float* distOut = nullptr, int building = kAnywhere, int floor = -1) const;

  static constexpr float kElbowRoom = 0.7f;     // distance walkers like to keep from others, centre to centre
  static constexpr float kStandingRoom = 0.65f; // the same for people standing about
  static constexpr float kPlayerRoom = 1.f;     // and for anybody near the player
  static constexpr float kCareRadius = 110.f;   // further from the player than this nobody notices who overlaps
  static constexpr float kBeside = 2.5f;        // how far from their place somebody may stand and still be there
  static constexpr float kLateLighter = 4.4f;  // a lamplighter who has fallen behind their round runs, and so does a watchman who is called
  static float pace(uint32_t agentId);  // metres per sim minute, so per real second at normal speed

 private:
  void sync(const Sim& sim);                    // once per tick: who is here and where they are heading
  void enter(const Sim& sim, int agent, Vec2 at, int floor);
  void plan(const Sim& sim, Body& b);
  void walk(const Sim& sim, Body& b, float minutes);
  void chats(const Sim& sim);
  Vec2 standingSpot(const Sim& sim, const Agent& a) const;

  // personal space
  struct Around {        // what the people around somebody make them do
    Vec2 push{0, 0};     // away from those who are too close
    float side = 0;      // step to the right (+) or left (-) of the way they are going
    float slow = 1;      // share of their pace that a slower one in front leaves them
    bool any = false;
  };
  void buildGrid();
  Around lookAround(const Body& b, float room, bool going, Vec2 dir) const;
  bool canStand(const World& w, const Body& b, Vec2 p);
  void roundTables(const World& w, Body& b, Vec2 was, float metres);  // nobody walks through a table on the market
  const Building* houseAt(const World& w, Vec2 p);  // the one whose walls somebody there would touch, or nullptr
  void slideAlongHouse(const World& w, Body& b, Vec2 was, float metres, float minutes);
  void shuffle(const World& w, Body& b, float metres);
  bool stepAround(const World& w, Body& b, float metres, float minutes, bool exact);  // false: nobody in the way
  std::vector<int> cellStart_, cellBody_, cellOf_;  // bodies_ on their feet by grid cell (hashed)
  std::unordered_map<int64_t, std::vector<int>> houses_;  // solid buildings by 8 m square, filled in as needed
  size_t housesFor_ = 0;                                  // how many buildings there were then
  const FoldTables* tables_ = nullptr;              // of the market, set by update() and reset()
  Body player_;                                     // where the player stands

  std::vector<Body> bodies_;
  Children children_;
  std::vector<int> slot_;    // agent -> index into bodies_, or -1
  std::vector<Vec2> last_;   // where every agent was at the last tick
  std::vector<uint8_t> lastFloor_;
  std::vector<uint32_t> who_;   // who that was (Agent::person)
  double clock_ = 0;         // sim minutes since the reset
  int32_t minute_ = -1;      // sim minute of the last sync
};
