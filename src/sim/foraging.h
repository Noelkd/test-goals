#pragma once
// Food from the woods, the hedges and the shore for those who cannot buy any. What grows wild, and when, is written down
// with the wares in assets/economy/economy.xml (plants="..."). The fruiterers pick the same plants for the market: that
// is ordinary work, a set of tasks in assets/jobs/16_grocers.xml.
//
// A bush that has been picked is bare for some days. Each ware gives patch="12" of it at one place (a cell of the map) and all of that
// has grown back after regrows="10" days. Whoever finds a place nearly bare goes on to the next. Only places where something
// has been taken are remembered; they change on the main thread, and the workers only read them.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;

class Foraging {
 public:
  // Somebody with an empty larder and no coin, out in their own time.
  struct Trip {
    int who = -1;
    PersonId was = kNoPerson;  // the slot may have passed to somebody else
    int res = -1;              // what they are after
    int32_t began = 0, until = 0;  // until: done picking; 0 while they are still on their way
  };
  void minute(Sim& sim);
  void settle(Sim& sim);  // midnight: whoever is still out comes home
  void clear() { trips.clear(), fed = 0, outings = 0, taken_.clear(), bare = 0; }
  const Trip* of(const Agent& a) const;
  std::string text(const Sim& sim, const Agent& a) const;  // "gathering blackberries for the pot"; empty unless they are out for it

  void night(const Sim& sim);                                    // it grows back
  float left(const Sim& sim, const Agent& a, int res) const;  // 1 as much as they can pick .. 0 bare
  float left(const Sim& sim, Vec2 at, int res) const;
  void book(const Sim& sim, Agent& a);                           // what they have gathered since the last time is gone from where they stand
  int plantOf(const Sim& sim, const Agent& a) const;             // the ware with a patch that they are after today, or -1

  std::vector<Trip> trips;
  long bare = 0;     // times somebody had to go on to another place
  int outings = 0;   // since the world began
  double fed = 0;    // food units brought home on them

 private:
  void sendOut(Sim& sim);
  void finish(Sim& sim, const Trip& t, bool full);
  void take(const Sim& sim, Vec2 at, int res, float qty);
  std::unordered_map<uint64_t, float> taken_;  // by cell and ware
};
