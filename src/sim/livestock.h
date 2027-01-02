#pragma once
// The cattle, sheep, goats and mares of the farms, every one of them, and the way they go to the butcher.
//
// Each herd has a keeper (an occupation with herd="..." in assets/jobs/05_farm.xml) and stands where the keeper works that
// day. A herd that nobody has looked after for some nights goes wild. Young are born in spring and grown by the next,
// if there is a male in the herd or at a farm near by; a keeper without one gets one from another herd. A keeper keeps the best females for breeding and sells the rest over
// the year, evenly, as the corn is threshed. Cows and goats give milk every day, which dairymaids come for (sim/dairy.h);
// sheep are shorn in June and July.
//
// Butchers buy whole animals. Those who share a shambles share a beast, and a drover walks it in from the farm (Drive).
// In the butcher's store it is so many units of the resource "livestock", which his work turns into meat, tallow and horn.
// The hide comes off as soon as the beast is in: a cattle hide, the skin of a sheep or a goat, or that of a calf. Some bull
// calves are sold young, as veal, because vellum is made of their skins. Of a beast that dies on the farm the keeper sells the hide. Horses go to dealers instead (sim/stables.h). The animals one sees around the player are in wild/herds.h.
#include <cstdint>
#include <string>
#include <vector>

#include "sim/belongings.h"
#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;
class Economy;

enum StockKind : uint8_t { SK_cattle = 0, SK_sheep, SK_goats, SK_horses, SK_COUNT, SK_none = 255 };

struct StockDef {
  const char *id, *one, *many, *female, *male, *young;  // "cattle", "a cow", "cattle", "cow", "bull", "calf"
  int breeders;       // females that one keeper keeps for breeding
  float young_;       // a year from each of them
  float units;        // of livestock in a grown one
  float milk, wool;   // a day from each breeding female; a year from each grown animal
};
const StockDef& stock(uint8_t kind);

struct Beast {
  uint32_t id = 0;       // for good, and never 0
  int32_t born = 0;      // day; before the first day for most of those the world begins with
  uint8_t coat = 0;
  bool male = false;
  bool keep = false;     // for breeding; the others are sold once they are grown
};

struct Herd {
  uint32_t id = 0;
  uint8_t kind = SK_cattle;
  int town = 0, farm = -1;         // the building it belongs to
  int keeper = -1;                 // agent, or -1 while nobody looks after it
  PersonId keeperWas = kNoPerson;  // their slot may have passed to somebody else
  float due = 0;                   // how many the keeper is ready to sell by now
  float care = 0.85f;              // how well it has been looked after and fed of late, 0..1
  std::vector<Beast> beasts;
  float milk = 0;                  // that nobody has come for yet today
  float fresh = 0;                 // that they gave in all today,
  int milkers = 0;                 // from so many females
  int alone = 0;                   // nights in a row without a keeper
  Vec2 roams;                      // where it is, once it has gone wild
};

// Beasts on their way to the butcher. Whoever drives them pays on leaving the farm with the coin of the buyers.
struct Drive {
  struct Share { int buyer = -1; PersonId buyerWas = kNoPerson; float units = 0; };
  int town = 0, driver = -1;       // a drover, or one of the buyers
  uint8_t kind = SK_cattle;
  int keeper = -1;
  PersonId keeperWas = kNoPerson;
  std::vector<Beast> beasts;
  std::vector<Share> shares;
  float coin = 0, fee = 0;
  int from = -1, to = -1;          // buildings
  bool picked = false;
  bool stolen = false;             // by rustlers (sim/rustlers.h): no coin for the keeper, and the fee is what the butcher pays them
  belongings::Tags tags;           // of stolen ones: the keeper owns them, and the rustler has them to sell
  int32_t placed = 0, waitUntil = 0;
};

class Livestock {
 public:
  static constexpr int kGrown = 110;  // days until they are grown

  void found(Sim& sim);               // a new island
  void night(Sim& sim);               // milk, wool, births and deaths; before the market buys what the makers have

  int ageOf(const Beast& b, int day) const { return day - b.born; }
  bool grown(const Beast& b, int day) const { return ageOf(b, day) >= kGrown; }
  int forSale(const Herd& h, int day) const;              // grown and not kept for breeding
  static int daysToSpread(int dayOfYear);                 // until the next young are grown
  static int vealAge(const Herd& h, const Beast& b);      // days at which a calf goes to the butcher; 0 for one that is reared
  bool veal(const Herd& h, const Beast& b, int day) const;  // is one of those, and old enough
  float unitsOf(uint8_t kind, const Beast& b, int day) const;  // of livestock in it
  struct Skin { int res = -1; float qty = 0; };
  static Skin skinOf(const Economy& e, uint8_t kind, bool grown);  // what it leaves: a hide, a skin or a calfskin
  const Herd* herdOf(const Sim& sim, const Agent& a) const;
  const Drive* driveOf(const Agent& a) const;
  std::vector<int> heads() const;                         // by kind, all over the island
  static constexpr int kGoesWild = 4;  // nights without a keeper, and then the beasts are off
  int headsOf(int town, uint8_t kind) const;
  uint32_t nextId() { return ++last_; }                  // for a beast that never was in a herd here

  std::vector<Herd> herds;
  std::vector<Herd> wild;             // nobody's any more: no farm, no keeper, nothing for the market. They have young, and wander
  std::vector<Drive> drives;
  int died = 0;                       // on the farms, since the world began; their hides went to the keepers
  int siresFetched = 0;               // males that a herd without one got from another
  bool sired(const Sim& sim, const Herd& h) const;  // there is a grown male in it, or at a farm near by

 private:
  Beast add(int32_t born, bool male, bool keep);
  void assign(Sim& sim);
  void goWild(Sim& sim);
  void fetchSire(Sim& sim, Herd& h);
  uint32_t last_ = 0, lastHerd_ = 0;
};

std::string countBeasts(uint8_t kind, int n);  // "a cow", "3 sheep"
std::string describe(uint8_t kind, const std::vector<Beast>& beasts, int day);  // "2 cattle and a calf"
