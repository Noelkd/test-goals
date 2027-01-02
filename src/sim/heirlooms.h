#pragma once
// What passes from one hand to the next: the belongings of the dead, what the young set up house with, and used tools.
//
// Nothing that somebody owned is gone with them. What the dead leave (Sim::familyNight) goes to those of the family who lack
// it: husband or wife first, then the children. What none of them needs is put by for the young ones who are not grown up yet.
// The rest is sold to the dealers in used things in their town, and the coin is shared out with theirs. The tool of a trade
// that somebody gives up is sold there as well.
// Whoever grows up gets what was put by for them, half of what the household has several or a store of (ResourceDef::shared),
// and buys the rest as they can pay for it. Movers take everything along. Strangers from over the sea bring what they can carry.
//
// Every night people look at what the dealers have before they go to the market: those who cannot pay for a new one, and after
// some days everybody. What nobody wants for a month is taken apart for what is left of it (ResourceDef::scrap).
//
// Without a loom nobody weaves, and without a boat nobody rows (ResourceDef::needed). Such a tool the stallkeepers let people
// have on the slate, and they pay it off from what they sell.
//
// Everything runs on the main thread.
#include <cstdint>
#include <map>
#include <set>
#include <vector>

#include "sim/family.h"

class Sim;
struct Agent;

// First guesses, all of them.
struct HeirloomRules {
  float pays = 0.45f, asks = 0.55f;   // of the price of a new one and what is left of its life: what dealers pay, and ask for
  float leastLeft = 0.08f;            // of its life, under which a thing is not worth keeping
  float lasting = 300, soon = 2;      // things that last fewer days than that are put by only for those who are grown up in so many years
  int choosy = 10;                    // days a thing has to lie there before people buy it who could pay for a new one
  int keeps = 30, keepsNeeded = 120;  // days until it is taken apart; the second for looms, boats and presses
  float carries = 3, carriesTool = 10;  // kg, the heaviest thing and the heaviest tool a stranger has in the bundle
  float shared = 0.5f;                // of the fullest store at home, for somebody who grows up there
};

class Heirlooms {
 public:
  struct Thing {
    int res = -1;
    float left = 0;                   // of its life, 1 new
    bool mended = false;
  };
  struct Used {
    Thing thing;
    int since = 0;                    // the day it came in
  };
  struct Tally {
    int estates = 0, inherited = 0, putBy = 0, sold = 0;  // things of the dead: taken into use by the family, kept for the young, sold
    int given = 0, shared = 0, landed = 0;                // to those who set up for themselves: put by for them, from the stores at home, brought from over the sea
    int tools = 0, bought = 0, apart = 0;                 // tools of trades that were given up; used things bought; taken apart
    int onSlate = 0;                                      // big tools that the stallkeepers let somebody have
    double paid = 0, taken = 0;                           // coin: to those who sold, and from those who bought
  };

  void found(Sim& sim);
  void night(Sim& sim);                                   // after Sim::wearOut
  // Somebody has died. Takes all they had; what the family has no use for is sold, and the coin is added to what they had.
  void leave(Sim& sim, Agent& a);
  void leave(Sim& sim, PersonId id);                      // the same for somebody without a place as a villager yet
  // Somebody gives up their place to live elsewhere: they find it all again in settle().
  void pack(Sim& sim, Agent& a);
  void landed(Sim& sim, PersonId id);                     // a stranger from over the sea
  void gone(PersonId id);                                 // left the island, with everything
  // They take a place as a villager. Fills Agent::wear and the tool from what is theirs; the rest they have to buy.
  void settle(Sim& sim, Agent& a);
  // The tool of their trade, to a dealer, because they take up another. Call it before Agent::occ changes.
  void sellTool(Sim& sim, Agent& a);
  // False for a trade that cannot be done without its tool, when there is none to be had in that town.
  bool toolToHand(const Sim& sim, int town, int occ) const;

  HeirloomRules rules;
  Tally tally;
  std::vector<std::vector<Used>> dealers;                 // by town
  std::map<PersonId, std::vector<Thing>> kept;            // for those who are not grown up, or on the move

 private:
  std::vector<Thing> strip(Sim& sim, Agent& a) const;     // all they have, but what belongs to the post
  bool take(Sim& sim, Agent& a, const Thing& t) const;    // if it is what they lack
  void pass(Sim& sim, PersonId from, std::vector<Thing>& things);  // to the family; what is left over stays in `things`
  float sell(Sim& sim, int town, const Thing& t);         // the coin for it
  void buyTool(Sim& sim, Agent& a);                       // one that they cannot work without, new
  std::set<PersonId> strangers_;                          // who have not yet settled
};
