#pragma once
// The fire at home, and what it does for those who live there. It burns the firewood or charcoal that somebody of the
// house has bought (Agent::wear of both wares, which goes faster in winter: pace) or, where a maker lives, has in store.
// With nothing left to burn the hearth is out. In winter people then get cold in their own beds, which wears down their
// health; they look for a fire in the tavern, and buy wood before anything else. Halls, taverns and manors always have a fire.
// Building work is what keeps the draught out. Where most of the house have had none done for years (Agent::wear again), more
// wood goes up the chimney, and in winter it takes longer to get warm.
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
  bool sound(int building) const { return building < 0 || building >= (int)draughty_.size() || !draughty_[(size_t)building]; }
  bool isFuel(int res) const { return res >= 0 && (res == wood_ || res == coal_); }
  // How fast a store of fuel goes at this time of year; 1 on average over the year.
  static float pace(int season);
  float pace(int season, int building) const { return pace(season) * (sound(building) ? 1.f : 1.25f); }  // in this home

  struct Tally {
    long homes = 0, out = 0;  // homes looked at, an hour each, and those without a fire
    long draughty = 0;        // and those in need of a mason
  };
  Tally winter, rest;

 private:
  void look(Sim& sim);
  void share(Sim& sim, bool stocked);
  int wood_ = -1, coal_ = -1;
  std::vector<uint8_t> out_;    // by building: somebody lives there, and there is nothing to burn
  std::vector<uint8_t> draughty_;  // likewise: nobody has seen to the walls and the roof for too long
};
