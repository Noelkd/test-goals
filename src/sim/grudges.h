#pragma once
// Talks that go badly, and the grudges they leave.
//
// Two people who stop for a talk (Sim::streetChats) now and then fall out, and so do buyers with the makers and porters
// they deal with, over the counter (Sim::haggle). Each of them may then bear the other a
// grudge, and as long as it lasts they refuse what that person asks of them: see Ask. That is all a grudge does.
// It fades by itself, sooner in somebody who has prayers said, and it can be prayed over for coin (soothe). In a town that has
// lost its calm talks go badly more often: see sim/comforts.h. People who share a home or are close relatives quarrel too, but nothing comes of it, so it is left out.
// What somebody does because it is their post (the watch, doctors, the bank, the guild chest, alms from the town) is
// not a favour and is never refused, and nor is what is sold over the counter of the market.
// Everything runs on the main thread. Asking is only reading a map; a grudge ends at night, in Sim::finishDay.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "sim/family.h"

class Sim;
struct Agent;

// First guesses, all of them.
struct GrudgeRules {
  float falling = 0.0016f;        // chance that a talk between two people of middling temper goes badly
  float drink = 1.5f, worry = 1.5f;  // times more in a tavern, and when one of them is hungry or has no coin
  float haggling = 12.f;          // and over a counter, where money is at stake
  float bears = 0.75f;            // chance that somebody of middling temper bears a grudge afterwards
  int least = 5, most = 20;       // days until it has faded
};

class Grudges {
 public:
  enum Over : uint8_t { Words = 0, Coin, Craft, Drink, Theft };
  // What people ask of each other in person.
  enum Ask : uint8_t { Goods = 0, Carrying, Beasts, Building, Alms, Marriage, Talking, Guarding, ASK_COUNT };
  struct Grudge {
    PersonId who = kNoPerson, against = kNoPerson;
    uint8_t over = Words;
    int since = 0, until = 0;     // days
    int32_t met = -1000;          // minute when they last passed each other in the street
    int refused = 0;              // times `who` has turned `against` away
    int soothed = -1000;          // day on which a priest last spoke to them about it
  };
  struct Quarrel {                // a talk that is going badly just now
    PersonId a = kNoPerson, b = kNoPerson;
    int32_t began = 0, until = 0; // minutes
  };
  struct Tally {
    long talks = 0;               // between people who could fall out
    int quarrels = 0, business = 0, grudges = 0, faded = 0;  // business: of the quarrels, those over a counter
    int prayed = 0, soothed = 0;  // days that prayers have taken off them, and times somebody paid to have one prayed over
    int refused[ASK_COUNT] = {};
    int without = 0;              // orders for materials that nobody else could fill either, for that hour
  };

  GrudgeRules rules;
  std::vector<Quarrel> quarrels;
  Tally tally;

  void found();
  bool talk(const Sim& sim, const Agent& a, const Agent& b, int32_t until, bool business = false);  // true if it goes badly
  void bear(PersonId who, PersonId against, uint8_t over, int day, int days);
  // A priest prays with them: so many days less. Once a day; false if there is no grudge, or that has been done today.
  bool soothe(PersonId who, PersonId against, int day, int days);
  const Grudge* against(const Sim& sim, PersonId whom, int town) const;  // the one somebody of that town bears them that will last longest
  void minute(int32_t m);         // quarrels that are over
  void night(const Sim& sim);     // grudges that have faded, or whose people have died

  bool bears(PersonId who, PersonId against) const { return !held_.empty() && held_.count(key(who, against)) > 0; }
  bool between(PersonId a, PersonId b) const { return bears(a, b) || bears(b, a); }
  // `by` asks something of `who`: true if they are turned away, which is counted.
  bool refuses(PersonId who, PersonId by, Ask what);
  void passBy(PersonId a, PersonId b, int32_t m);  // they would have stopped for a talk
  const Grudge* of(PersonId who, int* count = nullptr) const;  // the one that will last longest, and how many they bear
  const std::map<uint64_t, Grudge>& all() const { return held_; }
  std::string text(const Sim& sim, PersonId who) const;        // "Bears Tom Reed a grudge, over money"; empty without a grudge
  static const char* overText(uint8_t over);                   // "money"
  static const char* askName(uint8_t ask);
  static float temper(PersonId who);                           // 0 mild .. 1 quick to take offence; for life

 private:
  static uint64_t key(PersonId who, PersonId against) { return (uint64_t)who << 32 | against; }
  std::map<uint64_t, Grudge> held_;  // in order, so that every run is the same
};
