#pragma once
// Who runs the taverns, what is poured in them and how long people stay.
//
// Every tavern has a keeper, who lives upstairs with the family, and most in the towns have bartenders besides. The
// keeper buys ale, beer and wine like any maker buys materials (Sim::materialsOf), so the drinks lie in the keeper's own
// store. Whoever serves fills a tray at the barrel, goes from guest to guest, and gives a mug to those who asked for one;
// the guest pays the keeper, who leaves the server a share.
//
// What somebody drinks goes to their head (Agent::drunk). Nobody gets up on the stroke of the hour: whoever wants to
// leave a tavern finishes the mug first and stays a while longer, each a different while, and the more they have had the
// likelier they are to have one more (Sim::lingers).
//
// Alcoholics (Agent::alcoholic, sim/habit.h) order like everybody else, but down to their last coin. They also have a flask
// filled here, from the same barrel and for the same money, and drink from that wherever they are.
//
// Everything here runs on the main thread, once a minute (Sim::tick), except lingers() and goesDown().
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

#include "sim/jobs.h"
#include "world/world.h"

class Sim;
struct Agent;
struct ResourceDef;

struct TavernRules {
  float share = 0.2f;        // of what a mug costs, for the one who brings it when that is not the keeper
  float markup = 2.0f;       // a mug, against what the drink in it costs at the market
  int tray = 4;              // mugs carried at a time
  int guestsPerServer = 14;  // a tavern with room for more has another bartender
  int least = 14, most = 26; // minutes a mug lasts
  int patience = 40;         // minutes until somebody who asked in vain gives up
  int jitter = 50;           // minutes at most that people take to get up and go
  float soberUp = 0.1f;      // drunk, a minute
  int closes = 23 * 60 + 45; // the last are sent home
};

class Taverns {
 public:
  struct House {
    int building = -1, town = 0;
    int village = -1;
    std::vector<int> drinks;             // resources poured here
    std::vector<Recipe::Item> daily;     // what a day of trade takes, for the keeper's orders; same order as drinks
    std::vector<float> poured;           // today, in units
    Vec2 bar;                            // where the trays are filled
    int keeper = -1;                     // index into Sim::agents, -1 for the moment
    int servers = 0;                     // bartenders besides
    float takings = 0;                   // coin today
  };
  TavernRules rules;
  std::vector<House> houses;

  void found(Sim& sim);                  // in a new world, once everybody has a home and a trade
  void night(Sim& sim);                  // finds keepers for those that lost theirs, and moves them in
  void minute(Sim& sim);
  void leaves(Agent& a);                 // gives up the trade
  const House* houseOf(const Agent& a) const;  // where they are on the staff
  bool runs(const Agent& a) const;       // is the keeper of one
  const House* at(int building) const;   // nullptr if it is no tavern
  void fillFlask(Sim& sim, House& h, Agent& a);  // as far as barrel and purse go
  static void goesDown(const ResourceDef& drink, Agent& a);  // a mug of it
  std::string titleOf(const Sim& sim, const Agent& a) const;  // "Innkeeper", "Ale Master" or "Bartender"; empty for others
  static float mugPrice(const Sim& sim, int town, int res);

  // Guests (by agent) whom the player still sees on the way in: they are not served before they have come. Set by the game.
  std::unordered_set<int> onTheWay;
  long mugs = 0;                         // since the beginning

 private:
  void staff(Sim& sim, bool founding);
  void moveIn(Sim& sim, bool founding);
  void serve(Sim& sim, House& h, Agent& s, std::vector<Agent*>& asking, bool helps, int32_t m);
  void pour(Sim& sim, House& h, Agent& s, Agent& g, int32_t m);
  void putBack(Sim& sim, Agent& s);
  std::vector<int> of_;                  // building -> index into houses, or -1
};
