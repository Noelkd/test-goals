#pragma once
// What the small services of everyday life do for those who pay for them (Agent::wear of each), and mourning.
//
// Washed clothes last longer, and those who used to have them washed and no longer do wear theirs out sooner. Somebody who has
// help with the house is less tired, and a shave lifts the spirits. Prayers make nobody well, but whoever is unwell mends a
// little sooner with them (medicine does far more), gets over a death in the family a little sooner, and forgets a grudge sooner
// (Grudges::night). A town where hardly anybody has prayers said any more slowly gets quarrelsome: calm.
//
// Everything happens once a night on the main thread, in Sim::finishDay; otherwise it is only read.
#include <cstdint>
#include <map>
#include <vector>

#include "sim/family.h"

class Sim;
struct Agent;

// First guesses, all of them.
struct ComfortRules {
  float washed = 0.85f, unwashed = 1.15f;  // how fast clothes wear: with laundry, and for those who have run out of it
  float rested = 6.f, shaved = 2.f;        // of fatigue, and of belonging, a night
  float unwell = 90.f, mends = 4.f;        // below this health prayers give so much a night. A doctor's care gives up to 28
  float loss = 6.f, grief = 3.f, consoled = 1.5f;  // of belonging: when one of the family dies, and each night of mourning without and with prayers
  int mourning = 4;                        // days of it, a year of anybody's life (FamilyRules::daysPerYear), and about one less with prayers
  float enough = 0.6f;                     // part of those who want prayers that must have them for a town to be calm
  float settles = 0.05f;                   // how far calm moves to that in a day
  float quarrels = 0.5f;                   // how much more often a talk goes badly in a town without any calm
};

class Comforts {
 public:
  void found(Sim& sim);
  void night(Sim& sim);   // after Sim::familyNight, before Grudges::night

  bool prays(const Agent& a) const { return has(a, prayers_); }        // has had prayers said of late
  bool mourns(PersonId who) const { return !grief_.empty() && grief_.count(who) > 0; }
  float calm(int town) const { return town >= 0 && town < (int)calm_.size() ? calm_[(size_t)town] : 1.f; }  // 0 .. 1
  float quarrelsome(int town) const { return 1.f + rules.quarrels * (1.f - calm(town)); }
  float wearPace(const Agent& a, size_t want) const;  // of something they own

  struct Tally { int mourners = 0; long consoled = 0, washed = 0, unwashed = 0; };  // washed and unwashed: last night

  ComfortRules rules;
  Tally tally;

 private:
  static bool has(const Agent& a, int k);
  void look(Sim& sim);
  void bereave(Sim& sim);
  float covered(const Sim& sim, int town) const;
  int prayers_ = -1, laundry_ = -1, housework_ = -1, shaves_ = -1;  // indices of Economy::wants
  std::vector<uint8_t> washes_;       // by want: goes into the wash
  std::vector<float> calm_;           // by town
  std::map<PersonId, int32_t> grief_; // the day until which they mourn
};
