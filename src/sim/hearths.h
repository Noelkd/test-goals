#pragma once
// The fire at home, and what it does for those who live there. It burns the firewood or charcoal that somebody of the
// house has bought (Agent::wear of both wares, which goes faster in winter: pace) or, where a maker lives, has in store.
// With nothing left to burn the hearth is out. In winter people then get cold in their own beds, which wears down their
// health; they look for a fire in the tavern, and buy wood before anything else. Halls, taverns and manors always have a fire.
#include <cstdint>
#include <vector>

class Sim;
struct Agent;

class Hearths {
 public:
  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);
  bool lit(int building) const { return building < 0 || building >= (int)out_.size() || !out_[(size_t)building]; }
  bool isFuel(int res) const { return res >= 0 && (res == wood_ || res == coal_); }
  // How fast a store of fuel goes at this time of year; 1 on average over the year.
  static float pace(int season);

  struct Tally {
    long homes = 0, out = 0;  // homes looked at, an hour each, and those without a fire
  };
  Tally winter, rest;

 private:
  void look(Sim& sim);
  void share(Sim& sim, bool stocked);
  int wood_ = -1, coal_ = -1;
  std::vector<uint8_t> out_;    // by building: somebody lives there, and there is nothing to burn
};
