#pragma once
// Performers and those who stop to listen. Out of doors a performer has a stage (Sim::choosePitch, AT_stage): on the
// square or at a crossing. People with nothing better to do who are on the square or come past take a place in the half
// circle before them, and go on when they have had enough, when they get hungry or when their work begins. In a tavern
// the guests turn to whoever plays. Whoever liked it leaves a coin, from their own purse.
//
// Everything here runs on the main thread, once a minute (Sim::tick).
#include <cstdint>
#include <vector>

#include "world/world.h"

class Sim;
struct Agent;

struct Show {
  int performer = -1;        // index into Sim::agents
  int town = 0;
  int building = -1;         // the tavern, or -1 out of doors
  uint8_t act = 0;           // Performance (sim/jobs.h)
  Vec2 at;
  float yaw = 0;             // the way the performer faces
  int32_t from = 0, until = 0;  // sim minutes; before `from` they get ready
  std::vector<Vec2> seats;   // out of doors: the half circle, the front row first
  std::vector<int> taken;    // agent on each of them, or -1
  std::vector<int> guests;   // in a tavern: agents who listen
  float takings = 0;         // coins in the hat

  bool playing(int32_t m) const { return m >= from && m < until - kApplause; }
  bool applause(int32_t m) const { return m >= until - kApplause; }
  int listeners() const;
  static constexpr int kApplause = 2;  // minutes at the end
};

class Shows {
 public:
  std::vector<Show> now;

  void clear() { now.clear(); }
  void minute(Sim& sim);
  const Show* of(int performer) const;  // nullptr when they are not performing
  // The half circle before somebody standing at a place: the way to face for the most room, and where listeners fit.
  static float arrange(const World& w, Vec2 at, std::vector<Vec2>& seats);
  static constexpr size_t kRoom = 8;    // no show where fewer than this can stand and watch

 private:
  void begin(Sim& sim);
  void gather(Sim& sim);
  void leave(Sim& sim, Show& s, int agent, bool pleased);
  void end(Sim& sim, Show& s, bool pleased);
};
