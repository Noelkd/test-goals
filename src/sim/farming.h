#pragma once
// The farms around the towns: who works which land, how far the work on it has come, and what is in the barn.
// The year's work itself is written down as tasks in assets/jobs/05_farm.xml; Sim::planWork hands it out.
#include <algorithm>
#include <cstdint>
#include <vector>

#include "sim/jobs.h"
#include "sim/livestock.h"
#include "world/world.h"

// What a cell of farmland looks like today.
enum FieldLook : uint8_t { FL_none = 0, FL_fallow, FL_ploughed, FL_sprout, FL_green, FL_ripe, FL_stubble, FL_garden, FL_meadow, FL_hay, FL_COUNT };

// How far the work on a field has come, 0..1 of what it needs. The first cells of a field are always the first done.
struct Field {
  float ploughed = 0, sown = 0, weeded = 0, reaped = 0;
  float stand = 0;         // corn that a complete harvest would bring in
  float dunged = 0;        // since it last lay fallow. The corn after it gets the most of it, the spring corn of the next year the rest
  std::vector<int> cells;  // of World, nearest to the farm first
  bool borrowed = false;   // the cells belong to neighbours, who say what they look like
};

struct Farm {
  int building = -1, settlement = 0;
  Field arable[3];         // see Farmland::fieldOf
  std::vector<int> garden, meadow;
  float barn = 0;          // corn in the sheaf, still to be threshed
  float seed = 0;          // and the best of it, kept back for sowing
  float stack = 0;         // hay, made in June and July and sold until the next
  float hens = 0;          // the layers; the hands look after them beside their work
  float chicks = 0, pullets = 0;  // hatched since March; and grown, for the flock and for sale over the year
  float spent = 0;                // old layers, and those there is no place for: they go to market for the pot
  int hands = 0;           // who work its fields
  // what the ploughing is done with, and what keeps the land in heart (sim/teams.cpp)
  std::vector<Beast> oxen;     // two to a plough; steers from the cowherds
  std::vector<float> ploughs;  // 1 new .. 0 worn out
  float oxCare = 1;            // how well the oxen have been fed of late, 0..1
  float dung = 0;              // cartloads on the heap, from the herds and the oxen that stand here
  float ditches = 0;           // 1 all clear .. 0 silted up
  int ploughman = -1;          // agent who walks behind the first of the ploughs today
  float pull() const;          // what the teams do of a full day's ploughing
  size_t teams() const { return std::min(ploughs.size(), oxen.size() / 2); }
};

class Farmland {
 public:
  // Shares out the fields around each town among its farmsteads: every piece of land goes to the nearest one.
  void share(const World& w, const std::vector<int>& farmsteads);
  void begin(int farm, int hands, float yieldPerHand, float seedPerHand);  // corn in the field and in the barn as they are on the first day
  void settle(const std::vector<Task>& year, int dayOfYear);  // every field as far as its work usually is on that day
  void newYear();                                      // on the first of March every field moves on to its next use
  void paint(int month);                               // refreshes look()

  int farmAt(int building) const { return building >= 0 && building < (int)farmOf_.size() ? farmOf_[(size_t)building] : -1; }
  int places(int settlement) const { return settlement < (int)places_.size() ? places_[(size_t)settlement] : 0; }  // for how many hands there is room
  Field& fieldOf(Farm& f, uint8_t landUse) const { return f.arable[(landUse + 3 - turn_) % 3]; }
  const Field& fieldOf(const Farm& f, uint8_t landUse) const { return f.arable[(landUse + 3 - turn_) % 3]; }
  // The cell being worked for this step, or -1 if the farm has no such land.
  // ahead: for those who find no room on it, the next one.
  // The land somebody with this task works on, and in `start` the piece where the work has got to: the first to go to.
  const std::vector<int>& landFor(const Farm& f, const Task& t, uint32_t salt, size_t* start) const;

  FieldLook look(int cell) const { return cell >= 0 && cell < (int)look_.size() ? (FieldLook)look_[(size_t)cell] : FL_none; }
  const std::vector<uint8_t>& looks() const { return look_; }
  int version() const { return version_; }  // changes whenever a look does

  std::vector<Farm> farms;
  struct Tally {
    double ploughed = 0, hoed = 0;       // days of ploughing with a team, and by hand for want of one
    double dung = 0, carted = 0, mended = 0;  // loads that fell, and that came on the fields; days of service given back to the tools
    double oxHay = 0, oxHungry = 0;           // hay they had in winter; and days on which one of them went without
    int oxenBought = 0, oxenSwapped = 0, oxenDied = 0, ploughsBought = 0, ploughsWorn = 0;
  } tally;

 private:
  int turn_ = 0;  // years gone by, modulo 3
  int version_ = 0;
  std::vector<int> farmOf_;    // per building
  std::vector<int> places_;    // per settlement
  std::vector<uint8_t> look_;  // per cell
};
