#pragma once
// The fishers' boats and weirs: where they lie, who goes out in them, and where they are at any minute.
// The fishing year itself is written down as tasks in assets/jobs/15_fishmongers.xml; Sim::planWork hands it out.
//
// In a town by the sea fishers belong to the crew of a boat, which does everything together: goes out, mends its nets
// while the sea is too rough, and hauls the boat up for tarring when it has been afloat for long enough. Elsewhere they
// work by themselves along the river and at the weirs in it.
#include <cstdint>
#include <vector>

#include "world/world.h"

struct Boat {
  static constexpr int kCrew = 6, kSeats = 8;
  static constexpr float kPace = 3.f;       // metres a sim minute, so a real second: she looks right to somebody watching
  static constexpr float kDaysAfloat = 24;  // days at sea after which the hull is foul and leaking
  enum Stage : uint8_t { Ashore = 0, Outward, Fishing, Homeward };
  struct Place { Vec2 pos; float yaw = 0; Stage stage = Ashore; };

  int settlement = 0;
  Vec2 beach;                // where she lies when she is drawn up
  float seaward = 0;         // direction from there to the open sea
  std::vector<int> crew;     // indices into Sim::agents; the place in it is the seat
  float foul = 0;            // 0 freshly tarred .. 1 has to come out of the water
  float tarred = 0;          // how much of that work is done
  bool laidUp = false;       // keel up on the beach until it is
  // A crew owns its boat. When the old one is past mending they put their coin together for the next (Sim::buyBoats).
  bool have = true;          // there is one
  float hull = 0;            // 0 new .. 1 broken up; the days afloat that she lasts are the tool-days of the ware "boats"
  double kitty = 0;          // coin put by
  bool asked = false;        // the shipwrights know that they want one
  int since = -1;            // the day from which they have been without
  std::vector<float> ready;  // of the gear aboard, by task: the day until which it is good (Task::readies)
  // today
  int16_t task = -1;         // of the whole crew
  bool sails = false;        // today's task is out at sea
  bool out = false;          // and somebody went aboard
  Vec2 ground;               // where they fish
  int leave = 0, land = 0;   // minute of the day

  Place where(float minuteOfDay) const;
  Vec2 seat(const Place& at, int i) const;
};

struct Weir {                // a fence of stakes and wattle that leads the fish into baskets
  int settlement = 0;
  Vec2 bank;                 // the end on dry land
  float across = 0;          // direction in which it runs out into the river
};

class Fishery {
 public:
  // shores: places at the water's edge near each town, nearest first
  void build(const World& w, const std::vector<std::vector<Vec2>>& shores);
  bool bySea(int settlement) const { return settlement >= 0 && settlement < (int)landings_.size() && !landings_[(size_t)settlement].empty(); }
  int addBoat(int settlement, bool have);  // index of a new place for a boat on the beach of that town, or -1 if there is no more room. have: with a boat in it
  bool groundFor(const World& w, const Boat& b, uint64_t key, Vec2& out) const;  // a place to fish within easy reach
  const std::vector<int>& weirsOf(int settlement) const { return weirsOf_[(size_t)settlement]; }

  double held() const;       // coin in the kitties
  struct Tally { int bought = 0, fromMaker = 0, broken = 0; double paid = 0; };

  Tally tally;
  std::vector<Boat> boats;
  std::vector<Weir> weirs;

 private:
  struct Landing { Vec2 beach; float seaward; };
  std::vector<std::vector<Landing>> landings_;  // by town
  std::vector<int> taken_;                      // by town: how many of them have a boat
  std::vector<std::vector<int>> weirsOf_;
};
