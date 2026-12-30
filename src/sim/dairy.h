#pragma once
// Milk, from the udder to the door.
//
// The cows and goats give their milk every day (StockDef::milk, sim/livestock.h). Dairymaids (an occupation with
// dairy="milks") go out to the herds at dawn, about kAnimals beasts each, pay the keeper a small fee and own the milk.
// They sell it to cheesemongers, to the market, and to the milkmen.
//
// A milkman (dairy="delivers") fetches milk from the farms in the morning and walks his round: the households that have
// milk from him every day or two. With that done he knocks at other doors and asks whether they need any, and once more
// towards evening, when people are back from work. Who says yes may become a regular. A round outlives the man: whoever takes up the trade next in that town takes it over.
//
// Everything here runs on the main thread. While somebody is out, Agent::fetching keeps their daily round waiting.
#include <cstdint>
#include <string>
#include <vector>

#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;

enum DairyWork : uint8_t { DW_none = 0, DW_milks, DW_delivers };

class Dairy {
 public:
  static constexpr int kAnimals = 20;      // that one maid milks in a morning, and kMostAnimals where there are too few maids
  static constexpr int kMostAnimals = 26;
  static constexpr int kRegulars = 90;     // households on one round
  static constexpr float kFee = 0.30f;     // of the milk's price, to the keeper of the herd
  static constexpr float kDoorPrice = 1.3f;  // of the market's price, for milk brought to the house

  // A maid's morning.
  struct Milking {
    struct Stop { uint32_t herd = 0; int animals = 0; };
    int maid = -1;
    PersonId maidWas = kNoPerson;
    std::vector<Stop> stops;
    size_t at = 0;
    bool out = false, done = false;
    int32_t began = 0, until = 0;          // until: when she has finished with this herd; 0 on the way
  };

  struct Regular {
    int home = -1;                         // building
    int unpaid = 0;                        // visits in a row when nobody had the coin
  };
  struct Round {
    enum Stage : uint8_t { Rest = 0, Fetch, Deliver, Ask };
    int town = 0, milkman = -1;            // agent, or -1 while nobody walks it
    PersonId milkmanWas = kNoPerson;
    std::vector<Regular> regulars;         // in the order of the walk
    Stage stage = Rest;
    int32_t doneOn = -1;                   // the day it was last walked
    int32_t eveningOn = -1;                // and the day he last went out again to ask
    int32_t began = 0, until = 0;          // until: when he is done at this place; 0 on the way
    int to = -1;                           // building he goes to
    std::vector<int> today;                // homes still to be served today
    std::vector<int> farmsSeen;            // where he has been for milk
    int missed = -1;                       // the home where the milk ran out: first in line tomorrow
  };

  struct Tally {
    double milked = 0, spilt = 0;          // spilt: nobody came to milk
    double fees = 0, delivered = 0, takings = 0;
    int visits = 0, knocks = 0, nobodyIn = 0, sales = 0, won = 0, lost = 0;  // knocks: at doors that are not on a round; sales: of these, how many bought
  };

  void found(Sim& sim);                    // a new island: the rounds are walked already
  void minute(Sim& sim);
  void settle(Sim& sim);                   // midnight: everybody comes home
  void night(Sim& sim);                    // who milks and who delivers from now on

  std::string workText(const Sim& sim, const Agent& a) const;  // "milking the cows of Tom Reed"; empty unless they are out for this
  const Milking* milkingOf(int agent) const;
  const Round* roundOf(int agent) const;
  bool milkingNow(int agent) const;        // beside a beast, with the pail under it
  bool atDoor(int agent) const;
  int maidsWanted(const Sim& sim, int town) const;

  std::vector<Milking> milkings;           // of today
  std::vector<Round> rounds;
  Tally today, yesterday, all;

 private:
  static void walk(Sim& sim, Agent& a, int building, Vec2 at);  // building -1: to that place out of doors
  void shareHerds(Sim& sim);
  void milk(Sim& sim, Milking& k, Agent& maid);
  void goOn(Sim& sim, Milking& k, Agent& maid);
  void setOut(Sim& sim, Round& r, Agent& man);
  bool toFarm(Sim& sim, Round& r, Agent& man);
  void load(Sim& sim, Round& r, Agent& man);
  void nextDoor(Sim& sim, Round& r, Agent& man);
  void serve(Sim& sim, Round& r, Agent& man);
  void knock(Sim& sim, Round& r, Agent& man);
  float sell(Sim& sim, Agent& man, int home, float least);  // tops up everybody there who drinks milk
  void finish(Sim& sim, Round& r);
  void order(const Sim& sim, Round& r) const;
  void countHomes(const Sim& sim);
  float wanted(const Sim& sim, int home) const;             // milk that would fill their jugs
  int drinkers(const Sim& sim, int home) const;
  bool onRound(int home) const;

  int32_t sharedOn_ = -1;
  std::vector<std::vector<int>> livesAt_;  // building -> agents, this morning
  std::vector<int32_t> askAgain_;          // building -> no knocking before this hour, counted from the first day
};
