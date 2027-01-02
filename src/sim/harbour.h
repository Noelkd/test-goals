#pragma once
// The spice ship and the mint: the only trade with the world beyond the sea, and how the coin it costs is made up for.
//
// What does not grow on the island (a resource with import="true") comes by ship. She sails in every few days with as much
// as the island is short of, and everybody whose trade deals in such wares buys at the dock: those of the port come for
// it themselves, the others have it carted to them. They pay less than the price in the market and live on the
// difference. Coin they lack the stallkeepers of their town advance (Agent::slate), and most of each sale pays it back.
//
// Before she sails the master spends nearly all of the takings in the port: harbour dues, hands to unload, an evening in
// the taverns for the crew, repairs, and stores for the voyage. Only the small profit leaves the island. The moneyers
// strike as much new coin from silver as is missing, and no more (Mint).
//
// Part of her cargo nobody declares (a resource with untaxed="true"). Once it is dark the smugglers, whoever deals in it,
// fetch it off her or have it carted to them through the night, for a lower price (run-price). There are no dues on it, no
// honest stallkeeper takes what is left over, and the news of her cargo does not mention it.
//
// How often she comes, what she pays for and the profit are in <ship> in assets/economy/economy.xml. Main thread only.
#include <cstdint>
#include <string>
#include <vector>

#include "sim/family.h"
#include "sim/goods.h"
#include "world/world.h"

class Sim;
struct Agent;

class Harbour {
 public:
  enum Stage : uint8_t { Away = 0, Arriving, Moored, Leaving };
  struct Hold {                 // one ware of the cargo
    int res = -1;
    float brought = 0, left = 0;
    float price = 0;            // asked at the dock, this visit
  };
  struct Want {                 // what a dealer means to take of it
    int who = -1;
    PersonId was = kNoPerson;
    int res = -1;
    float qty = 0;
  };
  struct Load {                 // bought, and on the road to a dealer
    int who = -1;               // -1: for the market of the town
    PersonId was = kNoPerson;
    int town = 0, res = -1;
    float qty = 0;
    int32_t due = 0;
  };
  struct Tally {                // since the world began
    int visits = 0;
    double takings = 0, spent = 0, kept = 0, minted = 0;
    double untaxed = 0;         // part of the takings
    double clipped = 0;         // coins' worth of silver pared off the coin in the tills (Occupation::clips)
  };
  struct Place { Vec2 pos; float yaw = 0; bool here = false, sailing = false; };

  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);         // the ship's stores are put together all through the week; and the mint's work for tomorrow
  Place where(float minute) const;  // of the simulation
  bool open(const Sim& sim) const;  // she is selling
  std::string news(const Sim& sim) const;  // "The spice ship lies at ...", for people to tell
  void earn(double coin, bool untaxed = false) {
    purse += coin, takings += coin, tally.takings += coin;
    if (untaxed) undeclared += coin, tally.untaxed += coin;
  }
  Ware pilfer(const Sim& sim, int town, float worth, int* owner = nullptr);  // off a cart that is on its way to somebody there: so much at most, and never more than a third of the load
  bool carting(int town) const;  // is there such a cart
  float neededOf(const Sim& sim, int res) const;  // what the island would have to get to be well supplied until she comes again

  int town = -1;                // the port; -1 on an island without a town
  int dock = -1;                // building, or -1
  Vec2 berth;
  float yaw = 0;                // of the ship at her berth
  float seaward = 0, run = 0;   // direction to the open sea, and how far out she comes into sight
  Stage stage = Away;
  int32_t since = 0;            // minute at which the stage began
  int32_t dueDay = 0;           // of the next visit, if the sea is calm
  double purse = 0;             // coin aboard
  double takings = 0;           // of this visit
  double undeclared = 0;        // the part of them that the harbour master does not know of
  std::vector<Hold> hold;
  std::vector<Want> wants;
  std::vector<Load> loads;
  Tally tally;

  // the mint
  double coinage = 0;           // coins there ought to be on the island
  float quota = 0;              // that each moneyer may strike today

 private:
  void moor(Sim& sim);
  void sell(Sim& sim, bool last, bool untaxed = false);
  float pay(Sim& sim, Agent& a, float cost);  // what they can find of it, their own or on the slate
  void unload(Sim& sim, const Load& l);
  void ashore(Sim& sim, int hour);
  void serve(Sim& sim, size_t res, double coin);
  void provision(Sim& sim);
  void spend(double coin) { purse -= coin, tally.spent += coin; }
  void sail(Sim& sim);
  double left() const;          // of what is to be spent here
  void tell(Sim& sim, const std::string& text);
  std::vector<double> credit_;  // by town, what the stallkeepers will still advance this visit
  std::vector<float> stores_;   // per resource: bought for the last voyage
  bool provisioned_ = false;
  float share_ = 0;             // of the takings that she keeps
};
