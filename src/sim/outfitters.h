#pragma once
// The adventurers' shop, and the gear people carry out into the wilds.
//
// Gear is every ware with trip-days="..." in assets/economy/economy.xml. An occupation with kit="..." packs it before a day
// out (a task with trip="true"): with better gear they find more, with a lantern they stay out after dark, and with a food
// pack they eat on the way. It wears with every such day (Agent::kit), and also with every night a sellsword guards a herd.
//
// There is one shop, in the Adventurers' Hall of the city. An occupation with shop="true" keeps it, but shelves and till belong to the
// guild, so both outlive the keeper. How much of a ware it likes to have follows from how often it is asked for. What it runs
// short of it buys from a maker who has it, or orders: some trades make a thing only when it is ordered (<makes> in assets/jobs).
// The shop pays for the materials ahead, the maker sends for what is not in their own store, works on it, and is paid the rest when
// it is fetched. People of the city come to the shop; the other towns are sent what they ask for, for sale in their market.
//
// Everything runs on the main thread, except tripFactor and eatsFromPack, which only look at one agent.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "sim/goods.h"
#include "world/world.h"

class Sim;
struct Agent;

// First guesses, all of them, for purses of about 20 coins. Coins and days.
struct ShopRules {
  float till = 300;                    // that the shop opens with
  float pays = 0.8f;                   // of the price, to whoever makes a thing
  float stockDays = 10;                // of trade that it likes to have on the shelves
  float mostWork = 2;                  // days of work given to one maker at a time
  int patience = 4;                    // days after which an order that nobody can fill is taken back
  float wage = 3.5f, share = 0.02f;    // the keeper's day, and their part of what the till holds beyond its need
  float guild = 0.1f;                  // and the part of it that goes to the chest of the adventurers' guild
  float over = 1.15f;                  // the shop asks at least so much of what a thing cost
  float bare = 0.5f;                   // what is found without any gear, of a usual day; the gear's trip-finds are added to it
  int lanternUntil = 20;               // o'clock, for those who have a light
};

class Outfitters {
 public:
  struct Shelf {
    float have = 0;
    float asked = 0;                   // a day, on average
    float today = 0;
    float cost = 0;                    // what one costs the shop, with somebody to fetch it
    int sold = 0, missed = 0, unmade = 0;        // since the shop opened
  };
  struct Shop {
    int town = -1, building = -1;      // -1: the island has no shop
    int keeper = -1;
    PersonId keeperWas = kNoPerson;
    double till = 0;
    std::vector<Shelf> shelves;        // in the order of Economy::gear()
  };
  // Something a maker has been asked to make.
  struct Commission {
    enum Stage : uint8_t { Gathering = 0, Making, Ready };
    int gear = -1, qty = 0;
    int maker = -1;
    PersonId makerWas = kNoPerson;
    uint8_t stage = Gathering;
    float ahead = 0, rest = 0;         // paid for materials, and still to be paid
    int32_t placed = 0;
  };
  struct Visit {
    int who = -1;
    PersonId was = kNoPerson;
    int32_t began = 0, until = 0;      // until: when they have been served; 0 on the way
  };
  struct Tally {
    int visits = 0, sold = 0, shipped = 0, ordered = 0, made = 0, givenUp = 0, trips = 0;
    double takings = 0, paid = 0;      // paid: to the makers
  };

  void found(Sim& sim);
  void refit(Sim& sim);                // the list of gear was edited while the game runs
  void minute(Sim& sim);
  void settle(Sim& sim);               // midnight: customers go home
  void night(Sim& sim);                // wear, the keeper's pay, and what goes to the other towns. Before Sim::settlePrices

  void receive(Sim& sim, const Order& o);  // goods for the shelves have arrived
  bool hired(const Agent& a) const;    // has something to make for the shop
  bool open(const Sim& sim) const;     // the keeper is behind the counter
  std::string text(const Sim& sim, const Agent& a) const;  // "off to buy gear for the road"; empty unless they are
  std::string makingText(const Sim& sim, const Agent& a) const;  // "2 spades for the adventurers' shop"; empty unless they have such an order
  const Visit* visitOf(int agent) const;
  double held() const;                 // coin in the till
  float price(const Sim& sim, int gear) const; // over the counter: as in the market, but never below what it cost
  int target(const Sim& sim, int gear) const;  // how many the shop likes to have

  static bool carries(const Agent& a, int gear);
  static void use(Agent& a, int gear, float days);
  static int gearOf(const Sim& sim, const char* res);          // index into Economy::gear(), -1 if there is no such gear
  float tripFactor(const Sim& sim, const Agent& a) const;      // what they find on a day out, of what is usual
  bool staysLate(const Sim& sim, const Agent& a) const;        // out on a trip, with a light
  bool eatsFromPack(const Sim& sim, Agent& a) const;           // a meal; false without a food pack
  std::string kitText(const Sim& sim, const Agent& a) const;   // "a rope, a spade"

  ShopRules rules;
  Shop shop;
  std::vector<Commission> commissions;
  std::vector<Visit> visits;
  Tally tally;

 private:
  void assign(Sim& sim);
  void restock(Sim& sim);
  bool buyReady(Sim& sim, int gear, int qty);
  void commission(Sim& sim, int gear, int qty);
  void gather(Sim& sim, Commission& c);
  bool send(Sim& sim, Order o);        // finds somebody to fetch it for the shop
  void invite(Sim& sim);
  void serve(Sim& sim, Agent& a);
  void finish(Sim& sim, const Visit& v);
  float coming(const Sim& sim, int gear) const;
  void costs(int gear, float each);
  int lanterns_ = -1, pack_ = -1;      // gear
  std::unordered_map<PersonId, int> cameOn_;  // day of the last visit
};
