#pragma once
// Old graves and lost treasure: where trinkets come out of the ground, and how much is left there.
//
// A trade with unearths="trinkets" in assets/jobs finds that ware in one of these places and nowhere else:
//   Barrow      one of the places in the wilds round a town (Sim::wilds_). Most have nothing in them.
//   Rock        behind a climbing place (World::climbs), where the parties of sim/expeditions.h look.
//   Churchyard  the graves beside the temple of a town. Some of the dead are buried with a trinket of theirs,
//               and that is all that ever goes back into the ground.
// Whoever is after treasure goes to a place that still has some. When all round a town are empty nobody goes out to look any more.
//
// What a place holds is shared out in the morning among those who search there, so that nobody finds what is not there, and counted
// at night. During the day the places are only read, also from the worker threads; the parties take theirs at once, on the main thread.
#include <cstdint>
#include <string>
#include <vector>

class Sim;
struct Agent;

// First guesses. Numbers of trinkets.
struct HoardRules {
  float barrows = 0.08f;                  // of the places in the wilds, those with something in them
  float leastB = 10, mostB = 40;          // in one of them
  float leastR = 20, mostR = 80;          // behind a rock face
  float graves = 0.08f;                   // in a churchyard when the story begins, for each inhabitant
  float buried = 0.5f;                    // of the dead who had a trinket, those who take it with them
};

class Hoards {
 public:
  enum Kind : uint8_t { Barrow = 0, Rock, Churchyard };
  struct Hoard {
    uint8_t kind = Barrow;
    int town = -1, place = 0;             // place: in the wilds of the town, or index into World::climbs (which belong to no town)
    float had = 0, left = 0;
    float each = 0;                       // for everybody who searches there today
  };
  struct Tally {
    double found = 0, buried = 0;
    int emptied = 0;                      // barrows and rocks
  };

  void found(Sim& sim);                   // after Sim::findPitches
  void plan(Sim& sim);                    // the end of Sim::planWork: who searches where tomorrow
  void night(Sim& sim);
  void bury(Sim& sim, const Agent& a);    // the dead, with what they had on them

  float share(const Agent& a) const;      // what they may still find today
  float takeRock(int climb, float most);  // for a party; what there was of it
  float atRock(int climb) const;
  float atBarrow(int town, int place) const;
  bool wilds(int town) const { return town >= 0 && town < (int)open_.size() && open_[(size_t)town]; }  // is there anything left to look for round a town?
  bool anyFor(const Sim& sim, int town, int occ) const;  // would somebody of this trade find something?
  double left() const;

  HoardRules rules;
  std::vector<Hoard> hoards;              // the barrows of every town, then the rocks, then a churchyard for every town
  Tally tally;

 private:
  void look(Sim& sim, bool tell);
  std::vector<size_t> barrows_;           // by town: where theirs begin
  size_t rocks_ = 0, yards_ = 0;
  std::vector<char> open_;                // by town
};
