#pragma once
// Cattle rustlers, and the sellswords farmers hire against them.
//
// A rustler (an occupation with rustles="true") goes out after dark, alone or with others of the trade, to a herd whose
// keeper is asleep. They drive off real beasts of that herd, as many as the crooked butcher they work for can pay and use, and bring them to
// his shop: from there on it is a Drive like any other (sim/livestock.h), marked as stolen. He pays about half the price.
//
// The watch does nothing about it unless a watchman sees them. Then the beasts go back to the farm, and the rustlers pay a
// fine and lie low for a while. If nobody saw them, the keeper finds out in the morning, walks to the Adventurers' Hall and
// posts a request. Sellswords, the lowest rank of that guild first, take it and stand guard by the herd from dusk to dawn, for coin
// paid each evening. Rustlers look for herds without a guard. When they come upon one after all, most slink off, and some fight.
//
// Everything runs on the main thread. While somebody is out for this, Agent::fetching keeps their daily round waiting.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "sim/livestock.h"
#include "world/world.h"

class Sim;
struct Agent;

// First guesses, all of them. Coins and days.
struct RustlerRules {
  float content = 30;                  // coins, with which a rustler stays at home most nights
  float pays = 0.5f;                   // of the market's price, for stolen beasts
  float crooked = 0.3f;                // the part of the butchers who buy them; every town has one
  int gang = 3;                        // of them at most go together
  float sees = 30;                     // metres at which a watchman notices them
  float again = 0.4f;                  // of the way it seems to a herd where it went well before
  float scouted = 0.6f;                // chance that they know of a guard before they set out
  float bold = 0.45f;                  // chance that a gang which is a match for the guards fights
  float herdsEach = 8;                 // herds without a guard that one rustler lives from
  float tempted = 0.12f;               // chance a night that hunger drives somebody to it, in a town with room for one more
  int layLow = 10;                     // days after they were caught or beaten
  float fine = 0.5f;                   // of their coin, to the town
  float haste = 0.3f;                  // more is offered after every evening on which nobody came
  int nights = 5;                      // that a farmer wants a guard for; from the start again whenever rustlers come back
  float nightPay = 2.5f, worthPay = 0.02f, purse = 0.25f;  // coins a night, more for a great loss, and at most this part of the farmer's coin
};

class Rustlers {
 public:
  struct Member { int agent = -1; PersonId was = kNoPerson; };
  struct Raid {
    enum Stage : uint8_t { Creeping = 0, Fighting, Gathering, Driving };
    std::vector<Member> gang;          // the first drives the beasts
    int town = 0;
    uint32_t herd = 0;
    int butcher = -1;
    PersonId butcherWas = kNoPerson;
    uint8_t stage = Creeping;
    Vec2 at;
    int32_t began = 0, until = 0;
    uint32_t beast = 0;                // the first of those they took: finds the Drive again
    float fee = 0;                     // what the butcher pays for them
  };
  // A farmer's notice in the Adventurers' Hall.
  struct Request {
    uint32_t herd = 0;
    int town = 0, keeper = -1;
    PersonId keeperWas = kNoPerson;
    int day = 0;                       // when the beasts were found gone
    int beasts = 0;
    float worth = 0;                   // of what was taken
    int nights = 0;                    // still wanted
    int unpaid = 0;                    // evenings in a row without the coin, or without anybody to send
    bool posted = false;
    int32_t set = 0, until = 0;        // the walk to the hall: when it began, and the talk there
  };
  struct Guard {
    Member who;
    uint32_t herd = 0;
    int town = 0;
    int32_t from = 0, until = 0;       // minutes of the watch
    int32_t turn = 0;                  // when they walk round to the other side
    bool there = false;
    float pay = 0;
  };
  struct Tally {
    int raids = 0, stolen = 0, caught = 0, saved = 0, frightened = 0, fights = 0, beaten = 0, guardsBeaten = 0, killed = 0, requests = 0, nights = 0, recruits = 0;
    double sold = 0, wages = 0;        // paid by butchers; paid by farmers
  };

  void found();
  void minute(Sim& sim);
  void settle(Sim& sim);               // midnight, after the drives have come in: rustlers go home, guards stay

  void struckDown(Sim& sim, int agent);  // whoever drove stolen beasts: they go home

  const Raid* raidOf(const Agent& a) const;
  const Guard* guardOf(const Agent& a) const;
  const Request* requestOf(uint32_t herd) const;
  bool robbed(int keeper) const;       // their beasts were taken, and they look for a guard or have one
  bool guarded(uint32_t herd) const;   // tonight, by somebody hired
  bool onWatch(const Agent& a) const;  // stands by the herd
  bool fighting(const Agent& a) const;
  std::string text(const Sim& sim, const Agent& a) const;  // "guarding the cattle of Tom Reed"; empty unless they are out for this
  static bool crooked(const Sim& sim, const Agent& butcher);

  RustlerRules rules;
  std::vector<Raid> raids;
  std::vector<Request> requests;
  std::vector<Guard> guards;
  Tally tally;

 private:
  void plan(Sim& sim);
  void step(Sim& sim, Raid& r, bool& over);
  void meetGuards(Sim& sim, Raid& r, bool& over);
  void fight(Sim& sim, Raid& r, bool& over);
  bool driveOff(Sim& sim, Raid& r);
  bool seen(Sim& sim, Raid& r);
  int handBack(Sim& sim, Raid& r);
  void share(Sim& sim, Raid& r);
  void disband(Sim& sim, Raid& r);
  void farmers(Sim& sim);
  void hire(Sim& sim);
  void recruit(Sim& sim);
  void tempt(Sim& sim);
  void keepWatch(Sim& sim);
  void tell(Sim& sim, const std::string& text);
  Request* find(uint32_t herd);
  std::unordered_map<PersonId, int> lowUntil_;
};
