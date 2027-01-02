#pragma once
// What is brought in once a year and has to last until the next time: vegetables, fruit, flax, hay, honey, willow...
//
// A task with lays-up="vegetables:6" (assets/jobs) brings in so much for a day's work, in the months of that task and in no others.
// It does not go to market but into the cellars, lofts and ricks of those in a town who follow the trade, and they bring out of them, day by
// day, as much as leaves enough until the next harvest. So the stalls have about the same all year, and what the island eats in
// winter was picked in summer. Some of it rots on the way: fruit sooner than roots, hay and honey not at all.
//
// Of what has to be sown (sows="vegetables:7", for each grower a year) the best is kept back as seed. Where there is not enough
// of it the growers buy some on the market, and what was not sown does not come up.
//
// During the day everybody only notes what they have picked (Agent::picked). The rest happens at night, on the main thread.
#include <cstdint>
#include <vector>

#include "sim/goods.h"

class Sim;
struct Agent;
struct Occupation;

// First guesses.
struct CellarRules {
  float rots = 0.12f;       // of what goes off at all: this, divided by the days that it keeps in the open, is lost each night
  float seedShare = 0.25f;  // of a day's pickings, until there is enough to sow again
  float pace = 0.8f;        // work an average hand gets done in a day
  float full = 1.1f;        // of a year's sales: more than that there is no room for, and it stays in the field
  float unsold = 6.f;       // days of sales that a grower has on hand before they leave the rest in the cellar
};

class Cellars {
 public:
  struct Store {            // of one ware, of everybody in one trade in one town
    float laid = 0;         // ready to eat or to sell
    float seed = 0;
    float sown = 1;         // of this year's crop, 0 .. 1: what comes up
  };
  struct Tally { double picked = 0, sold = 0, rotted = 0, sown = 0, bought = 0; };  // in units, of all wares together; bought: seed

  void found(Sim& sim) { settle(sim); }
  void settle(Sim& sim);    // as full as they usually are on this day of the year
  void night(Sim& sim);     // before Sim::sellToMarket
  float comesUp(const Sim& sim, const Agent& a, size_t ware) const;  // of what a full crop would give; ware: index into Occupation::keeps
  std::vector<Ware> at(const Sim& sim, int building) const;  // the share of those who work there
  const Store& of(const Sim& sim, int town, int occ, size_t ware) const;
  Store& of(const Sim& sim, int town, int occ, size_t ware) { return const_cast<Store&>(static_cast<const Cellars*>(this)->of(sim, town, occ, ware)); }
  double inStore(const Sim& sim, int res) const;  // on the whole island

  CellarRules rules;
  std::vector<Tally> tally; // by resource

 private:
  float usual(const Sim& sim, const Occupation& oc, size_t ware, int dayOfYear) const;  // for each grower
  std::vector<std::vector<Store>> stores_;  // town * trades + trade -> by ware
};
