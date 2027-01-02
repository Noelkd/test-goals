#pragma once
// What the towns do about goods that stay dear, short of setting prices: find a place for the people who make them.
//
// Every night a town looks at its market. Where a ware has been dear for a while because too few hands make it, and not
// for want of materials, the town turns a workshop that stands mostly empty over to that trade, or has a new one built
// if there is none to spare. When the builders are done it finds a few people who live badly from what they do now, and
// gives them their first tool. Neither the list prices nor what a day's work brings change.
#include <cstdint>
#include <string>
#include <vector>

class Sim;
struct Agent;
struct StructureDef;
struct Building;

// First guesses, all of them.
struct RemedyRules {
  bool reuse = true, build = true;  // turn over what stands empty; put up something new
  float dear = 1.3f;                // times the list price: too much
  int patience = 14;                // days it may stay so before the town steps in
  int rest = 10;                    // days a town waits between two such buildings
  int least = 2;                    // people who are wanted before a new building goes up for them
  int atOnce = 2;                   // under way in one town at a time
  int hands = 4;                    // the most people it finds for one
  float enough = 1.1f;              // what the makers should be able to turn out, of what is asked for
  float empty = 0.34f;              // part of the places taken in a workshop that is still to spare
  float spend = 0.35f;              // part of its treasury a town puts into one at most
  float refit = 0.25f;              // work and materials to turn a building over, of what a new one takes
  float dwarfStone = 1.3f;          // the price of stone, times the list price, that brings the dwarves down with some
  float toolPart = 0.1f;            // by how much a ware gets dearer when the tools of those who make it cost twice the usual
};

class Remedies {
 public:
  struct Shop {
    int works = 0, building = -1;  // Planning::Works::id while it is being built
    int town = 0, occ = -1, res = -1, hands = 0;
    int since = 0, opened = -1;    // days
    bool reused = false, filled = false;  // filled: there was room in a workshop of the kind, and only the people were missing
  };
  RemedyRules rules;
  std::vector<Shop> shops;
  struct Tally { int reused = 0, built = 0, filled = 0, refused = 0, found = 0, tools = 0; } tally;

  void found(Sim& sim);
  void night(Sim& sim);                            // after Planning::night
  bool keeps(int building) const;                  // one of these: not to be turned over again
  // Where a trade that has no kind of building of its own works, if its town opened one for it. In the order they opened.
  void placesOf(int town, int occ, std::vector<int>* out) const;
  int tradeFor(const Sim& sim, int town, int res, int* hands) const;  // who should make more of it, and how many of them; -1: that is not what is wrong
  int toSpare(const Sim& sim, int town, const StructureDef& sd) const;  // a building to turn over, or -1

  // Workshops of a town that stand mostly empty, and how many of those could be turned over tonight.
  int standEmpty(const Sim& sim, int town, int* spare) const;

 private:
  bool mostlyEmpty(const Sim& sim, const Building& b) const;
  bool canSpare(const Sim& sim, const Building& b) const;
  int roomFor(const Sim& sim, int town, int occ) const;  // free places in the workshops its people would go to
  void staff(Sim& sim, Shop& s);
  std::vector<uint16_t> dearFor_;  // days, by town and resource
  std::vector<int> last_;          // day of the latest, by town
};
