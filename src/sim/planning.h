#pragma once
// Town planning: new buildings after the island is made, and the bank that lends the money for them.
//
// Guilds, rich villagers, lords, the town itself and the player ask for a building. The council in the town hall grants
// one request a night in each town while it has builders for it, and assigns a lot. The price is put aside at once, from
// the client's own money and often a loan; it buys materials at the market and pays the builders, who work on the lot day
// by day until the building stands. All coin comes from somewhere and goes somewhere.
// Everything runs on the main thread: night() in Sim::finishDay, minute() after the agents have moved.
#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;
struct StructureDef;

// First guesses, all of them, for purses of about 20 coins and a day's living of about 4. Coins and days.
struct PlanningRules {
  float dues = 0.005f, duesFree = 15, purseKept = 200, firstDues = 10, loanDues = 4;   // a guild short of money takes this part of what each member has above duesFree, nightly; firstDues times as much for a building the town has none of, loanDues times while it owes the bank
  float dayPay = 8;                                      // a builder's wage for each day's work on a lot, where they have no small jobs to live on
  float workPerArea = 0.5f, yardWork = 0.15f;            // days of work per square metre of a building, and of an open yard
  float lotFee = 0.05f;                                  // of the price, to the town; a greedy lord doubles it
  float ownPart = 0.25f, interest = 0.10f;               // the least a client pays themselves; the interest on a loan, in all
  int loanDays = 60, patience = 10;                      // paid back in so many days; missed payments before the bank takes the building
  float reserve = 0.2f;                                  // part of the savings a bank never lends
  float saveAbove = 40, savePart = 0.1f, saveFloor = 10;   // villagers put by savePart of what they have above the first, and fetch it below the last
  float saversShare = 0.6f;                              // of the interest earned
  float rent = 0.8f;                                     // a day, from everybody who lives or works in a building somebody owns
  // what goes into a building besides its timber and iron: by the square metre of wall, and of ground under the roof
  float stoneWall = 0.026f, footing = 0.008f, lime = 0.02f, glass = 0.002f;  // footing: the stone under a wall of timber
  float tiles = 0.07f, nails = 0.04f, cames = 0.75f;     // cames: lead to hold a unit of glass
  float spare = 0.1f;                                    // on the price of the materials, should they get dearer; what is over goes back
  float crowded = 0.75f;                                 // grown people per place in the homes of a town, above which houses are wanted
};

class Planning {
 public:
  enum Client : uint8_t { Guild = 0, Town, Noble, Villager, Player, Bank };
  enum Stage : uint8_t { Asked = 0, Building_, Standing };
  // One building, from the request on. Those that somebody owns are kept when they stand, for the rent.
  struct Works {
    int id = 0, town = 0, village = -1;    // village: where a house goes up, if not in the town
    int guild = -1;                        // guild: whose trade it is for, -1 for a house
    std::string structure, name;           // structure id; "house_large" for a house
    uint8_t client = Guild, stage = Asked;
    PersonId person = kNoPerson;           // a villager or lord who asked, or their heir
    float w = 10, d = 8;
    uint8_t ground = 0;
    int building = -1;
    int asked = 0, started = 0, finished = 0, idle = 0;  // days; idle: how many in a row nobody worked or nothing came
    float need = 1, done = 0, seen = 0;    // days of work; seen: how much was done the night before
    struct Item {
      int res = 0;
      float qty = 0, bought = 0;
      float from = 0, to = 1;              // the part of the work it is used in: tiles once the walls stand, glass at the end
      float reach() const { return qty <= 0 || bought >= qty * 0.999f ? 1.f : from + (to - from) * bought / qty; }  // how far the work can go with what is there
    };
    std::vector<Item> materials;
    double price = 0, purse = 0;           // agreed, and what is left of it
    int hands = 0;                         // builders at work there just now
    bool refit = false;                    // a building that stood there before, fitted out for another trade
    bool remedy = false;                   // for a ware that is dear: the town digs deeper into its purse (sim/remedies.h)
    bool family = false;                   // a home in a village that the neighbours build, for the family that lives in it (sim/elders.h)
    float stocked() const {                // how far it can go with all of them
      float least = 1;
      for (auto& m : materials) least = std::min(least, m.reach());
      return least;
    }
    float progress() const { return need > 0 ? std::min(1.f, done / need) : 1.f; }
  };
  struct Loan {
    int works = 0;                         // what it was for
    double left = 0, daily = 0, interestShare = 0;  // interestShare: how much of each payment is interest
    int missed = 0;
  };
  struct Vault {                           // the bank of a town
    double coin = 0, lent = 0;             // in the chest; earned back so far is not in `lent`
    float bars = 0;                        // of gold, which are the town's (sim/goldfields.h)
    std::unordered_map<PersonId, double> savings;
    double saved = 0;                      // the sum of them
    std::vector<Loan> loans;
    int bannedUntil = -1;                  // no loan for the player before this day
  };
  struct Note {                            // what the player is told
    std::string text;
    int level = 0;                         // 0 good, 1 a warning, 2 bad
  };
  enum class Reply : uint8_t { Yes, Unknown, Enough, NoLot, NoMoney, NoLoan, Waiting };

  PlanningRules rules;
  std::vector<Works> works;                // the oldest first
  std::vector<Vault> banks;                // one per settlement
  std::vector<Note> notes;                 // for whoever shows them, who empties the list
  std::vector<double> purses;              // of the guilds: settlement * guilds + guild
  int revision = 0;                        // goes up when a building has changed that was there before
  int raised = 0;                          // buildings finished since the island was made
  int loansMade = 0, seized = 0;
  double lentInAll = 0;
  struct Tally {                           // since the island was made, for the headless run
    std::vector<double> bought;            // by resource: what went into buildings
    std::vector<int> lacking;              // by resource: nights on which a lot got less of it than it asked for
    int days = 0, done = 0, idle = 0;      // from the lot to the last day's work, over so many that were finished; nights on which a lot had come no further
    double timber = 0;                     // out of the trees that stood on the lots
    double toppedUp = 0;                   // coin put in later, as materials had become dearer
  } tally;

  void found(Sim& sim);                    // when a world has been made and peopled
  void minute(Sim& sim);                   // the work on the lots
  void night(Sim& sim);

  // What a building costs all in all: builders, materials at today's prices, and the lot. An empty structure is a house.
  double priceOf(const Sim& sim, int town, int guild, const std::string& structure) const;
  // The player asks for a building in a town and gets the lot at once. With `loan` the bank pays all but ownPart.
  Reply playerAsks(Sim& sim, int town, int guild, const std::string& structure, bool loan, std::string* msg);
  // A plot in a village for a family of it, given by the elders. No builders are paid: the neighbours do the work.
  Reply eldersAsk(Sim& sim, int town, int village, PersonId who);
  double priceAmongNeighbours(const Sim& sim, int town) const;  // the materials, with a little to spare, and the plot
  const Works* raising(int village) const;  // what is built like that there now, or nullptr
  float lendAHand(int building, float days);  // some work on it, as far as the materials reach; how much it came to
  void townAsks(Sim& sim, int town, int guild, const std::string& structure);  // unless it has asked already
  // Both return the id of the works, or 0. Turning a building over starts at once and is paid from the treasury.
  int remedyAsks(Sim& sim, int town, int guild, const std::string& structure);
  int turnOver(Sim& sim, int building, int guild, const std::string& structure);
  bool mayTurnOver(int building) const;    // nobody else's, and no money owed on it
  const Loan* playerLoan(int town) const;
  bool playerRepays(Sim& sim, int town);   // all that is left
  bool playerSaves(Sim& sim, int town, double coin);  // puts coin in the bank; a negative sum takes it out
  double playerSavings(const Sim& sim, int town) const;

  const Works* siteAt(int building) const; // the works going on there, or nullptr
  bool busyAt(int building) const;         // a lot with materials for somebody to work with, and pay
  const Works* ownerOf(int building) const;  // of a building that pays rent, or nullptr
  std::string clientName(const Sim& sim, const Works& k) const;  // "the Bakers' Company", "Anna Reed", "you"
  // What is painted on the board by a building site.
  struct Board {
    std::string what, client, builders;    // "a Bakehouse", "the Bakers' Company", "Tom Reed and 3 others"; no builders: empty
    int guild = -1;                        // whose emblem it bears
    bool operator==(const Board& o) const { return what == o.what && client == o.client && builders == o.builders && guild == o.guild; }
  };
  Board board(const Sim& sim, const Works& k) const;
  void shareInterest(int town, double earned);  // the savers' part of it
  int sitesIn(int town) const;
  static int mostSites(const Sim& sim, int town);    // that its council lets go on at a time
  double closeSavings(PersonId id);        // everything somebody had put by, when they die
  void moveIn(Sim& sim, int town, int village, int home, const std::vector<PersonId>& notThese = {});  // a couple or two from the most crowded homes there, with their children
  void placeBuilders(Sim& sim);            // sends them to the lots, a few to each

 private:
  friend class Leases;
  bool describe(const Sim& sim, Works& k) const;     // size, work and materials from the structure
  double goods(const Sim& sim, const Works& k) const;  // its materials, at today's prices and with a little to spare
  double labour(const Works& k) const { return (double)k.need * rules.dayPay; }
  double available(const Sim& sim, const Works& k) const;  // what the client could pay themselves
  void charge(Sim& sim, const Works& k, double coin);      // takes it from them, or gives it if negative
  Reply grant(Sim& sim, Works& k, bool wantsLoan);
  void open(Sim& sim, Works& k, const Vec2& at, float rot);
  void clearOut(Sim& sim, int building);   // nobody is left inside
  void finish(Sim& sim, Works& k);
  void buy(Sim& sim, Works& k);
  void useTimber(Sim& sim, Works& k, float wood);
  void topUp(Sim& sim, Works& k, double need);
  void collect(Sim& sim);                  // dues, rent, savings and what is owed
  void wishes(Sim& sim, int town);         // who asks for something tonight
  void hire(Sim& sim, int town);
  bool wanted(int town, int guild, const std::string& structure) const;  // asked for or being built
  Works& ask(Sim& sim, int town, uint8_t client, int guild, const std::string& structure, PersonId person);
  int next_ = 1;
};
