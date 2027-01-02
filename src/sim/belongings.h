#pragma once
// Where the things lie that people own, make and sell: on shelves and tables, in chests, on the counters of the stalls.
//
// There is no second list of them. Everything is worked out from Agent::wear, Agent::store, the purse and the stock of
// the market whenever somebody looks, so what is taken, sold or worn out is gone from its place, and what is bought is
// back on it. A thing keeps its place while others come and go.
#include <cstdint>
#include <string>
#include <vector>

#include "sim/family.h"
#include "sim/goods.h"

class Sim;
struct FoldTable;
struct Vec2;
struct Building;
struct Furniture;

namespace belongings {

enum class Kept : uint8_t {
  Table,   // food, some of it on the table and the rest on the shelves
  Shelf,
  Chest,
  Wall,
  Floor,   // under a table, or on top of a shelf
  Hearth,  // the first pot hangs over the fire, the others stand on the floor
  Bed,     // the covers
  Nowhere  // stands in the yard, or is seen anyway: carts, boats, the furniture itself; and services
};
Kept keptAt(const Sim& sim, int res);
bool standsOpen(const Building& b, const Furniture& f);  // a chest in a home or a bedroom, not one in an office

struct Thing {
  enum Kind : uint8_t { Owned = 0, Store, Coin, OnSale, Paper, Book, Candle, Spare, Loaf };  // Candle: in its holder; Spare: a bundle that a hall or a shop has put by; Loaf: bread out of somebody's larder
  uint8_t kind = Owned;
  bool there = false;      // false: its place is empty, for it is worn out, sold, taken or on its way home
  int16_t res = -1;        // Economy resource; -1 for coin, a contract or a book of them
  int32_t owner = -1;      // agent; -1 for what the workshop, the market or an office has
  int16_t want = -1;       // Owned: index into Economy::wants and Agent::wear
  int16_t unit = 0;        // Store, OnSale: the nth of its kind that has a place here; Candle: which of Candles::House::sticks
  int8_t room = -1;        // Candle: some hang from the ceiling, on no furniture
  float left = 1;          // Candle: 1 new .. 0 burnt down; of a bundle of candles, the part that is there
  uint32_t paper = 0;      // Paper: Contracts::Lying::key
  Kept at = Kept::Nowhere;
  int16_t furniture = -1;  // of Building::furniture, -1 for the counter of a stall
  uint8_t floor = 0;
  float u = 0, y = 0, v = 0;  // of its foot, in the frame of the building; y from the floor of the room
  float turn = 0;          // about the upright, radians; 0 looks along +v
  float size = 1;          // a smaller pot stands on a bigger one
  int32_t table = -1;      // lies on the fold-out table of this agent, in whose frame (FoldTable::frame) its place is then given
};

// All there is to see in a building.
struct Inside {
  int building = -1;
  int table = -1;                // agent: these things lie on their fold-out table
  std::vector<Thing> things;     // also those that are not there
  uint8_t level = 0;             // how full the barrels and sacks are, 0 .. 8
  std::vector<uint8_t> covers;   // per bed: whether it has its bedding
  int unseen = 0;                // things that found no place, for want of furniture
  uint64_t look = 0;             // changes when something here does
};
std::vector<Inside> lookInto(const Sim& sim, const std::vector<int>& buildings);  // one pass over the agents for all of them
// What a seller has laid out on the market (sim/tables.h): of their own, which is then not at home, or from the stock of the
// market. `building` is where it goes back to in the evening: their home, or a stall. All else here works for these things too.
Inside onTable(const Sim& sim, const ::FoldTable& t);
bool standsAt(const Sim& sim, int building, const Thing& t, Vec2* at, float* y);  // its foot in the world; false when the table is gone

// Takes one thing away from its owner, or as much of it as there is. Nothing (res -1, qty 0) if it is not there any
// more. Coin comes back as qty with res -1, a contract as qty 1 (it is then lost, see Contracts), and a book stays where
// it is. The owner will want to buy another.
Ware take(Sim& sim, int building, const Thing& t);
// Puts back what take() gave. False, and nothing changes, if the place has been filled meanwhile, or its owner is dead or
// has moved out.
bool putBack(Sim& sim, int building, const Thing& t, const Ware& w);

// Whose it is.
struct Owner {
  enum Kind : uint8_t { Nobody = 0, Person, Workshop, Market, Office };
  uint8_t kind = Nobody;
  int agent = -1;                // whom take() takes it from: the owner, or whoever has the most of it in the workshop
  std::string name;              // "Tom Reed", "the bakery", "the market of Ashford"
};
Owner ownerOf(const Sim& sim, int building, const Thing& t);
// Whether somebody may help themselves to it: the owner, their husband or wife, parents and children under the same roof,
// and in a workshop whoever keeps their wares there. Anybody else steals it.
bool mayTake(const Sim& sim, PersonId who, int building, const Thing& t);

// The two tags that every owned thing has. As a rule both name the same: whoever owns it. A theft only changes who it is
// sold by, so the two differ, and that is how stolen goods are known. A fence who buys it puts their own name on both.
// Nothing is written down for the many things whose tags agree: see tagsOf. Stolen ones are in Taken and Thefts::Theft.
struct Tags {
  std::string ownedBy, soldBy;
  PersonId owner = kNoPerson, seller = kNoPerson;  // nobody in particular: a workshop, the market, an office
  bool stolen() const { return owner != seller || ownedBy != soldBy; }
  void steal(const std::string& thief, PersonId who) { soldBy = thief, seller = who; }
  void fence(const std::string& name, PersonId who) { ownedBy = soldBy = name, owner = seller = who; }
};
Tags tagsOf(const Sim& sim, int building, const Thing& t);

float condition(const Sim& sim, const Thing& t);           // 1 new .. 0 worn out; what is for sale is new
float worth(const Sim& sim, int town, const Ware& w);      // about what it would fetch in that town
float weight(const Sim& sim, const Ware& w, uint8_t kind);  // kg

// Something that the player has taken and still has, or has bought although it was stolen.
struct Taken {
  int building = -1;
  Thing thing;                   // as it lay there
  Ware ware;                     // what take() gave
  std::string name;
  bool stolen = false;           // by the player
  Tags tags;
  uint32_t lot = 0;              // it lay on the market as what another thief had sold there: Thefts::Theft::id
};
std::string nameOf(const Sim& sim, const Thing& t);        // "Loan note of Tom Reed"

}  // namespace belongings
