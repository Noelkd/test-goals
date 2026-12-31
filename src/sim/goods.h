#pragma once
// Goods between the bench and the buyer: every maker keeps a store of materials and finished wares, orders what runs
// short from another maker (or the market), has it fetched, and lives from what is sold. The code is in goods.cpp.
#include <cstdint>

#include "sim/family.h"

struct Ware {
  int res = -1;
  float qty = 0;
};
// What lies in the tanner's pits, one batch for each day's work.
struct Soaking {
  int res = -1;
  float qty = 0;
  int32_t ready = 0;  // the day it is lifted out
};

// Materials somebody has bought and is having fetched. The goods have left the seller's store and the coin the
// buyer's purse; the seller is paid when the goods are picked up.
struct Order {
  int town = 0;
  int buyer = -1, seller = -1;   // agents; seller -1 is the market
  PersonId buyerWas = kNoPerson, sellerWas = kNoPerson;  // a slot may have passed to somebody else by the time it arrives
  int runner = -1;               // who fetches it: a porter, or the buyer
  int res = -1;
  float qty = 0, coin = 0, fee = 0;
  int from = -1, to = -1;        // buildings
  bool forShop = false;          // for the shelves of the adventurers' shop, out of its till (sim/outfitters.h)
  uint32_t horse = 0;            // the one that is bought (sim/stables.h)
  bool picked = false;           // on the way back with it
  bool ship = false;             // bought on the dock, from the spice ship (sim/harbour.h)
  int32_t placed = 0, waitUntil = 0;
};
