#pragma once
// Gold: how it is found, dug, brought home, smelted, kept and struck into coin.
//
//  1. A town, or one of its villages, sends adventurers to look at an outcrop (World::lodes) that nobody has tried. They dig
//     there for some hours, and tell the town when they are back whether there is gold in it.
//  2. The town then puts together a caravan: miners, an overseer, a cook, guards and a carter. It buys a pick for each miner and
//     the tents on the market, and keeps them for the next time; the carter brings a cart, or the town has to buy one. They fetch
//     food from the market, load the cart at the gate, and walk to the place. They pitch camp and dig, for a week at the most.
//  3. When enough ore lies in the camp the town posts a job to fetch it. A carter takes it, brings the camp more food, and
//     carts the ore to the mint. What is left at the end the caravan brings home itself.
//  4. The mint is a building of its own, which a town raises when gold has been found. Moneyers and smiths smelt the ore
//     into bars there, and carry them to the vault of the bank (Planning::Vault::bars), in the town hall.
//  5. A town that cannot pay the full wages of its people has bars fetched from the vault and struck into coin.
//  6. Of the bars it can spare it sells some on the market, where goldsmiths buy them (the ware "gold").
//
// Bandits know about all this. They creep up on a camp at night, or wait beside the way for a cart with ore.
//
// Where a company goes in open country it follows Company::trail, and so do the people one sees (sim/crowd.h). Everything
// runs on the main thread. While somebody is out for this, Agent::fetching keeps their daily round waiting.
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/belongings.h"
#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;

// First guesses, all of them. Coins, days, and minutes of work; ore by weight, about as much as a miner breaks in an hour.
struct GoldRules {
  int every = 3;                       // days between two parties of scouts from a town
  size_t scouts = 2;
  int search = 170;                    // minutes at an outcrop, until they know
  float scoutPay = 6, finder = 25;     // a day; and for the news of gold, between them
  float peopleEach = 350;              // of a town, for each miner
  int leastMiners = 3, mostMiners = 6;
  float minerPay = 5, overseerPay = 7, cookPay = 5, guardPay = 6, carterPay = 7, minterPay = 6;  // a day
  int days = 7, food = 4;              // that they stay at most, and for how many they take food along
  int rest = 3;                        // between two caravans of a town
  float digs = 8;                      // ore that a good miner breaks in a day
  float load = 60;                     // ore in a cart
  float perBar = 10;                   // ore to a bar
  float coins = 60;                    // struck from a bar
  int smelting = 40, striking = 12;    // minutes for a bar
  float coal = 0.5f;                   // for a bar
  float spare = 0.5f;                  // the part of its treasury that a town puts into a caravan at most
  float wageDays = 3;                  // of what is missing for full wages, that it has struck at a time
  float raid = 0.16f, ambush = 0.16f;  // chance a night in camp, and on the way of a cart
  size_t gang = 4;
  float grabs = 12;                    // ore that one of them carries off
  float quiet = 0.5f;                  // of the price of the gold in it, that a smelter who asks no questions pays for stolen ore
  float crooked = 0.3f;                // the part of the smelters who do; every town that has any has one
  float keeps = 2;                     // bars that stay in a vault; of the others the goldsmiths may buy
  float smithDays = 10;                // of gold for all goldsmiths, up to which the towns sell them bars
  int layLow = 8;                      // days after they were beaten
};

class Goldfields {
 public:
  enum Role : uint8_t { Scout = 0, Miner, Overseer, Cook, Guard, Carter };
  enum Deed : uint8_t { Walks = 0, Waits, Fetches, Brings, Searches, Pitches, Lays, Mines, Oversees, Watches, Cooks, Gathers, Sits, Eats, Sleeps, Loads, Packs };
  struct Member {
    int agent = -1;
    PersonId was = kNoPerson;
    uint8_t role = Scout, deed = Waits;
    int32_t next = 0;                  // when they set off, or have done what they are at
    int turn = 0;                      // the place where a guard stands
  };
  // What is known about one of World::lodes.
  struct Claim {
    enum Known : uint8_t { Untried = 0, Barren, Gold, Spent };
    uint8_t known = Untried;
    int town = -1;                     // whose gold it is
    int village = -1;                  // whose people sent the scouts, or -1 for the town
    int foundOn = 0;
    float left = 0;                    // ore in the rock
    float heap = 0;                    // dug, and lying in the camp
  };
  // What the town has bought for its caravans: in its store (House::kit), or out with a company.
  struct Kit {
    int picks = 0, tents = 0, carts = 0;
    float worn[3] = {0, 0, 0};         // of the next one of each that falls to pieces
  };
  // People on the way: scouts, a caravan, or a carter with a guard.
  struct Company {
    enum Kind : uint8_t { Scouts = 0, Caravan, Pickup };
    enum Stage : uint8_t { Meeting = 0, Going, Setting, Working, Packing, Returning, Delivering };
    uint32_t id = 0;
    uint8_t kind = Scouts, stage = Meeting;
    int town = 0, village = -1, lode = 0;
    std::vector<Member> who;           // the first leads, and has the cart
    Kit kit;                           // of the town's; without a cart in it the carter has brought their own
    int32_t began = 0, since = 0;
    std::vector<Vec2> trail;           // from the gate to the middle of the camp
    int stall = -1;                    // where they fetch the food
    int sacks = 0;                     // brought to the cart
    float food = 0;                    // meals on the cart, or in the camp
    float ore = 0;                     // on the cart
    double purse = 0;                  // for their pay and the food, from the town
    int homeOn = 0;                    // the day on which a caravan packs up
    int paidOn = -1;                   // the last day for which they had their pay
    float set = 0;                     // of the camp, 0 .. 1
    bool lit = false;
    float worked = 0;                  // minutes: at the outcrop, or loading
    bool cart() const { return kind != Scouts; }
    bool camped() const { return kind == Caravan && stage >= Setting && stage <= Packing; }
  };
  // The town looks for somebody to fetch ore from a camp.
  struct Job { int town = 0, lode = 0, posted = 0; float pay = 0; };
  struct Raid {
    enum Stage : uint8_t { Creeping = 0, Hiding, Fighting, Fleeing };
    std::vector<Member> gang;
    int town = 0, lode = 0;
    uint32_t company = 0;
    bool camp = true;                  // else they wait for a cart
    uint8_t stage = Creeping;
    std::vector<Vec2> trail;           // from the gate to where they hide
    int32_t since = 0;
    float ore = 0;
    belongings::Tags tags;             // of the ore: the town owns it, and the one who leads them has it to sell
  };
  // Stolen ore on its way to becoming gold. A bandit has it at home, and takes it to a smelter who keeps quiet; then it is his.
  struct Loot {
    Member who;                        // who has it
    int town = 0;
    float ore = 0;
    belongings::Tags tags;
    bool bought = false;               // by the smelter, who has it in the furnace
    Member to;                         // whom the bandit goes to; agent -1 while it lies at home
    int32_t since = 0, until = 0;      // when they set out, and the talk there
  };
  // Somebody at work in the mint.
  struct Minting {
    enum Step : uint8_t { ToMint = 0, ToVault, Smelting, Striking, Bringing };
    int town = 0, agent = -1;
    PersonId was = kNoPerson;
    bool strikes = false;              // coin from bars; else bars from ore
    uint8_t step = ToMint;
    int32_t since = 0, next = 0;
    float bars = 0;                    // in their hands, or on the bench
    double coin = 0;                   // struck, and not yet in the town's chest
  };
  struct House {                       // what a town has to do with gold
    int mint = -1;                     // the building, or -1
    float ore = 0;                     // waiting to be smelted
    float bars = 0;                    // asked from the vault, to be struck
    int scoutOn = 1, caravanOn = 0;    // not before these days
    int turn = 0;                      // whether the town or which of its villages sends the next scouts
    Kit kit;                           // in store
    bool asked[3] = {};                // the market knows that it wants more of them
    int lackedOn = -1;                 // the day from which it has been waiting for some of it
    int wanting = 0;                   // days in a row on which it found nobody to send
  };
  struct Tally {
    int picks = 0, tents = 0, carts = 0, ownCarts = 0, waited = 0;  // bought by the towns; carters who brought theirs; days on which something could not be had
    int noCoal = 0;                    // mornings on which ore lay at a mint for want of charcoal
    double kit = 0;                    // coin for it
    int parties = 0, barren = 0, found = 0, recruits = 0, caravans = 0, people = 0, nights = 0, pickups = 0, raids = 0, beaten = 0, robbed = 0, killed = 0;
    double dug = 0, home = 0, stolen = 0, loot = 0, bars = 0, struck = 0, coin = 0, paid = 0, sold = 0, fenced = 0;  // loot: gold that came of stolen ore, fenced: coins that bandits got for it; struck: bars; coin: made of them; sold: bars, to the goldsmiths
  };

  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);                // pay for the day, and what the town wants from its vault. Before Sim::budget

  const Company* of(const Agent& a) const;
  const Member* memberOf(const Agent& a) const;
  const Raid* raidOf(const Agent& a) const;
  const Minting* mintingOf(const Agent& a) const;
  const Loot* lootOf(const Agent& a) const;  // stolen ore that they are out to sell
  void struckDown(Sim& sim, int agent);      // what they had of it goes back to the town
  static bool crooked(const Sim& sim, const Agent& smelter);
  bool hasCoal(const Sim& sim, int town) const;
  bool out(const Agent& a) const { return of(a) || raidOf(a) || lootOf(a); }  // away from the town, so nobody may change their trade
  bool fighting(const Agent& a) const;
  bool inPlace(const Agent& a) const;  // does something in the camp, and looks that way (Agent::yaw)
  bool sociable(const Agent& a) const; // sits by the fire
  const std::vector<Vec2>* trailOf(const Agent& a) const;  // which they follow just now, or nullptr
  // The way for somebody near a trail from one place to another along it; false when `from` is too far from it.
  static bool route(const std::vector<Vec2>& trail, Vec2 from, Vec2 to, std::vector<Vec2>& way);
  std::string text(const Sim& sim, const Agent& a) const;  // "digging for gold"; empty unless they are out for it
  double held() const;                 // coin in purses, and just struck
  static int tents(const Company& c) { return ((int)c.who.size() + 1) / 2; }
  static Vec2 tentAt(const World& w, const Company& c, int k);     // it opens to the fire
  static Vec2 cartAt(const World& w, const Company& c, float* yaw = nullptr);  // while it stands: in the camp, or at the gate
  static Vec2 placeAt(const World& w, const Company& c, size_t member, uint8_t deed, float* yaw = nullptr);

  GoldRules rules;
  std::vector<Claim> claims;           // like World::lodes
  std::vector<Company> companies;
  std::vector<Job> jobs;
  std::vector<Raid> raids;
  std::vector<Loot> loot;
  std::vector<Minting> mintings;
  std::vector<House> houses;           // like World::settlements
  Tally tally;

 private:
  const std::vector<Vec2>* trailTo(Sim& sim, int town, int village, int lode);
  void sendScouts(Sim& sim, int town);
  void sendCaravan(Sim& sim, int town);
  void postJobs(Sim& sim);
  void takeJobs(Sim& sim);
  double kitCost(const Sim& sim, int town, const Kit& need) const;  // of what the town does not have yet
  bool outfit(Sim& sim, int town, const Kit& need);                 // buys it; false if it is not all to be had today
  void giveBack(Sim& sim, Company& c, bool lost);
  void recruit(Sim& sim, int town);
  Company& set(Sim& sim, uint8_t kind, int town, int village, int lode, const std::vector<Vec2>& trail);
  void join(Sim& sim, Company& c, Agent& a, uint8_t role);
  float payOf(uint8_t role) const;
  void pay(Sim& sim, Company& c);
  void walkTo(Sim& sim, const std::vector<Vec2>& trail, Agent& a, Vec2 to);
  void enter(Sim& sim, Company& c, uint8_t stage);
  void step(Sim& sim, Company& c, bool& over);
  void load(Sim& sim, Company& c, bool all);
  void camp(Sim& sim, Company& c);
  void buyFood(Sim& sim, Company& c, float meals);
  void disband(Sim& sim, Company& c, bool home);
  void planRaids(Sim& sim);
  void lieInWait(Sim& sim, const Company& c, bool camp);
  void step(Sim& sim, Raid& r, bool& over);
  void step(Sim& sim, Loot& l, bool& over);
  void fight(Sim& sim, Raid& r, Company& c);
  void mint(Sim& sim, int hour);
  void sellBars(Sim& sim);
  void step(Sim& sim, Minting& k, bool& over);
  void tell(Sim& sim, const std::string& text);
  Company* find(uint32_t id);
  std::map<std::pair<int, int>, std::vector<Vec2>> trails_;  // from a town, or a village (-1 - its number), to a lode: empty if there is none
  std::unordered_map<PersonId, int> lowUntil_;
  uint32_t next_ = 1;
  int32_t last_ = -1;
};
