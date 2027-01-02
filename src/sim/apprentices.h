#pragma once
// Trades that a village or a town should have and has not, and the young people who are sent off to learn them.
//
// Which ones is in assets/economy/villages.xml: at least so many leeches in every village, a notary in every town and
// another one while papers wait. Elders (sim/elders.h) and the councils of the towns look at the same list. Whoever is
// chosen signs an indenture (Contracts::Indenture), walks to the nearest master, lives and works in their house for some
// weeks, and comes home with the trade and a first tool. They still belong to their own town all that time, so nothing
// about them moves but they themselves. The town pays the master half at the start and half at the end; bed and food are
// the master's. Back home they owe their town some weeks of work, in which they do not take up another trade.
// Everything runs on the main thread: minute() after the agents have moved, night() in Sim::finishDay.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"

class Sim;
class Jobs;
struct Agent;

// assets/economy/villages.xml. First guesses, all of them.
struct VillageRules {
  struct Trade {
    int occ = -1, village = 0, town = 0;  // so many there should be at least
    bool papers = false;                  // and another one while papers wait for more than a day
    int days = 10;                        // to learn it
  };
  std::vector<Trade> trades;
  float fee = 2;                          // coins a day of learning, to the master
  float youngest = 14, oldest = 24;       // years
  int bound = 60;                         // days of work owed to the town
  float learned = 40;                     // skill at the end
  int elders = 3, elderAge = 55, every = 7, hour = 18, comers = 20;  // so many to a village; days between two gatherings, when, and how many come
  float full = 0.75f, plot = 0.1f;        // grown people for each place in the homes, above which one is built; the price of the plot, as a part of that of the materials
  int helpers = 8, helpFrom = 16, helpUntil = 20;  // neighbours who work on it, and when
  bool load(const std::string& assetsDir, const Jobs& jobs, std::string& err);
};

class Apprentices {
 public:
  struct Training {
    enum Stage : uint8_t { Signing = 0, Going, Learning, Returning };
    PersonId who = kNoPerson, master = kNoPerson;
    int agent = -1, town = 0, village = -1;  // theirs; village -1: they live in the town
    int occ = -1, at = 0;                    // what they learn, and the master's town
    uint8_t stage = Signing;
    int since = 0, days = 10;                // since: the day they were chosen
    int learnt = 0;                          // days
    double fee = 0;                          // half of it
    uint32_t paper = 0;
    bool taught = false;                     // knows the trade
    bool tool = false;                       // and has the first tool for it in the bag
    int32_t ate = 0;                         // the last meal
  };
  struct Tally {
    int chosen = 0, sent = 0, home = 0, failed = 0, noMaster = 0, noYouth = 0;
    double fees = 0, board = 0, walked = 0;  // walked: metres to the masters
    int tools = 0, without = 0;              // first tools given, and those who came home with none
    double byMaster = 0, byTown = 0;         // what they cost
  };

  VillageRules rules;
  std::vector<Training> all;
  Tally tally;

  void found();
  void minute(Sim& sim);
  void night(Sim& sim);                      // the councils of the towns; and who has no reason to go any more
  // The trades wanted there, in the order of the file. village -1: in the town itself.
  std::vector<int> missing(const Sim& sim, int town, int village) const;
  // Sends somebody off for the first of them that can be learnt now; -1 if none.
  int send(Sim& sim, int town, int village, PersonId* who = nullptr);
  // Somebody young who would go, with a master for them. False if there is nobody, or the town cannot pay.
  bool choose(Sim& sim, int town, int village, int occ, PersonId* who);
  bool away(const Agent& a) const { return of(a) != nullptr && of(a)->stage != Training::Signing; }
  const Training* of(const Agent& a) const;
  const Training* of(PersonId who) const;
  bool bound(PersonId who, int day) const;   // still owes the town their work
  bool wantedAt(int occ) const;              // a trade that every village should have
  bool teaches(PersonId who) const;          // has somebody to teach, or on the way to them
  std::string text(const Sim& sim, const Agent& a) const;  // "learning to be a leech from Tom Reed"

 private:
  int masterFor(const Sim& sim, int town, int occ, PersonId notThis) const;
  bool walk(Sim& sim, Training& t, Agent& a, int building);
  void board(Sim& sim, Training& t, Agent& a);
  void arriveHome(Sim& sim, Training& t, Agent& a);
  void firstTool(Sim& sim, Training& t);
  std::unordered_map<PersonId, int> bound_;  // until this day
};
