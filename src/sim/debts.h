#pragma once
// Small loans, and the collectors who go after those that are not paid back.
//
// The bank of a town lends villagers a few coins for a tool, for materials or over a bad month, out of the same chest
// as the loans for buildings (Planning::Vault). They pay it back in parts. Whoever cannot pay on the day gets a visit:
// a collector walks to where they are, takes what coin there is, and carries it to the town hall. Asking for money needs
// no paper, but to go in and take belongings, as from the second visit, they need a warrant from a royal official
// (sim/contracts.h). One warrant is good for the whole debt. The third time the bank wants the whole loan back, and who has not found it by the fourth loses
// home and trade, and begs until better days.
// Everything runs on the main thread: minute() after the agents have moved, night() in Sim::finishDay.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "sim/goods.h"
#include "world/world.h"

class Sim;
struct Agent;

// First guesses, all of them, for purses of about 20 coins and a maker's day of about 4. Coins and days.
struct DebtRules {
  float most = 40, badMonth = 12;      // the largest loan, and what is lent to somebody who has nothing left
  float materialDays = 3;              // of work that a loan for materials pays for
  float interest = 0.10f;              // in all
  int payEvery = 5, payments = 6;
  float keeps = 2;                     // a debtor is left this much, to eat
  float part = 0.5f;                   // the most of its money that a bank lends to villagers
  float chance = 0.35f;                // each night, that somebody who needs a loan asks for one
  float living = 0.3f;                 // the least a day somebody must earn, besides twice what the loan costs a day
  int visitAgain = 2;                  // days until the next visit
  int takesGoods = 2, callsIn = 3, takesHome = 4;  // the visit from which on belongings are taken, that at which the bank wants all of it, and that which costs home and trade
  float wareWorth = 0.5f, usedWorth = 0.25f;  // of the price today: what unsold wares count for, and things out of a house if they were new
  float sack = 8;                      // coins' worth of belongings that a collector can carry off at a time
  int noTrust = 60;                    // days without a new loan after that
  float giveFrom = 10, gift = 0.35f, giveChance = 0.02f;  // who has more than giveFrom coins gives a beggar gift, or passes by
};

class Debts {
 public:
  enum Purpose : uint8_t { Tool = 0, Materials, BadMonth };
  struct Debt {
    PersonId who = kNoPerson;
    int town = 0;                      // whose bank lent it
    uint8_t purpose = BadMonth;
    float lent = 0, left = 0, part = 0;  // left with the interest; part: of each payment
    float overdue = 0;                 // of `left`, what should have been paid by now
    int given = 0, visits = 0, nextVisit = 0;  // days; visits since they last paid on the day
    uint32_t note = 0, warrant = 0;    // in Sim::contracts; warrant 0: none yet
  };
  // A collector out after one debtor, and back to the town hall with what they got.
  struct Round {
    enum Stage : uint8_t { Seek = 0, Talk, Carry };
    int collector = -1;
    PersonId collectorWas = kNoPerson, debtor = kNoPerson;
    int town = 0;                      // whose bank gets it
    uint8_t stage = Seek;
    int tries = 0;                     // places where the debtor was not any more
    int32_t began = 0, until = 0;
    float coin = 0, worth = 0;         // worth: what the goods were taken for
    std::vector<Ware> goods;
    uint32_t warrant = 0;              // in the collector's pocket
  };
  struct Fallen {                      // lost home and trade
    PersonId who = kNoPerson;
    int day = 0, trade = -1;           // when, and what they did before
  };
  struct Tally {
    int called = 0;                    // loans the bank wanted back all at once
    int lent = 0, repaid = 0, missed = 0, visits = 0, notFound = 0, seizures = 0, unwarranted = 0, fallen = 0, risen = 0;
    double lentCoin = 0, collected = 0, goodsWorth = 0, lost = 0, alms = 0;  // unwarranted: visits that would have ended with belongings; lost: what the banks never saw again
  };

  DebtRules rules;
  std::vector<Debt> debts;
  std::vector<Round> rounds;
  std::vector<Fallen> fallen;
  Tally tally;

  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);                // paydays, new loans, and beggars who have found work again
  void settleRounds(Sim& sim);         // at midnight: whoever is still out hands in what they have
  float settleEstate(Sim& sim, PersonId who, float coin);  // pays what the dead owed as far as it goes; returns what is left

  // Pays out a loan and has the note written, by this agent or by the town. False if the bank will not, or there is nothing
  // to write on. The bank pays the writer, and adds it to the loan.
  bool lend(Sim& sim, Agent& a, Purpose why, float coin, int writer = -1, bool haveSheet = false);
  bool warranted(Sim& sim, PersonId who, int town, int writer, int second);  // a warrant is signed; the fee goes on top of the debt
  const Debt* of(PersonId who) const;
  const Fallen* fellOn(PersonId who) const;     // when they lost everything, if they still beg
  const Round* roundOf(int collector) const;
  const Round* visitTo(PersonId debtor) const;  // while the collector is talking to them
  std::string roundText(const Sim& sim, const Agent& collector) const;  // "looking for Tom Reed, who owes the bank 6 coins"
  std::string debtText(const Agent& a) const;   // "Owes the bank 8 coins for a tool, 2 overdue"; empty without a debt
  static bool collects(const Sim& sim, const Agent& a);  // it is their trade
  bool mayFall(const Sim& sim, const Agent& a) const;    // some posts and people are never put out
  void putOut(Sim& sim, Agent& a);     // takes home and trade

 private:
  bool mayLend(const Sim& sim, const Agent& a, float coin, double promised) const;
  bool needsWarrant(const Debt& d) const { return d.visits + 1 >= rules.takesGoods; }  // to do what the next visit is for
  void dispatch(Sim& sim);
  void walk(Sim& sim, Round& r, Agent& c);     // towards the debtor
  void bringBack(Sim& sim, Round& r, Agent& c);
  void collect(Sim& sim, Round& r, Agent& d);  // what the visit yields
  void deposit(Sim& sim, Round& r);
  void release(Sim& sim, Round& r);            // the collector is free again
  void beg(Sim& sim);
  Debt* find(PersonId who);
  void pay(Debt& d, float coin);               // off the books; the coin goes separately
  void close(Sim& sim, size_t i);
  float lentIn(int town) const;                // still owed there, without the interest
  std::unordered_map<PersonId, int> noLoanUntil_;
  std::vector<double> earned_;                 // interest since last night, per town
};
