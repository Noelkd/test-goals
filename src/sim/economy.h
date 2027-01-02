#pragma once
// Resource catalogue + economy tuning loaded from assets/economy/economy.xml.
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// "aug", "nov-feb" or "mar-apr,sep"; bit 0 is March, the first month of the year. False if it cannot be read.
bool parseMonths(const std::string& spec, uint16_t& bits);

// Something that grows wild, and when it is picked: "blackberries", August to October.
struct WildPlant {
  std::string name;
  uint16_t months = 0x0FFF;
};

// The ship that brings what the island cannot make (sim/harbour.h), from <ship> in economy.xml.
struct ShipDef {
  int every = 7, first = 2;   // days between two visits, and the day of the first
  float dockPrice = 0.7f;     // of the price in the market, what dealers pay on the dock
  float runPrice = 0.5f;      // and what smugglers pay for what is untaxed
  float profit = 0.05f;       // of the takings, all that leaves the island
  float dues = 0.05f, repairs = 0.02f;  // of them, for the port's chest, and for hands to mend her
  int crew = 24;
  struct Store { int res = -1; float qty = 0; };
  std::vector<Store> stores;  // bought for the voyage: shares of the coin that is left
};

struct ResourceDef {
  std::string id, name, category;  // name: with what it is made of, "Silver Jewellery"
  // Many things can be made from one material or another. Each kind is a ware of its own, with its own price and stock;
  // whoever only needs "a bowl" takes any of them. In the XML the others name the first one with kind-of="...".
  std::string item, material;      // "Jewellery" and "Silver"; no material: named after what it is only
  std::string family;              // id of the first kind, or its own
  int base = -1;                   // index of the first kind, or its own
  std::vector<int> kinds;          // of the first kind: all of them, itself included
  float price = 1;
  float weight = 1;         // kg
  float nutrition = 0;      // food units per item unit (0 = not food)
  float stockPerCapita = 0; // non-food initial stock per resident
  float initialShare = 0;   // food: share of the initial food pool
  bool food = false;
  bool raw = false;         // food that people only boil for themselves when there is nothing better: corn in the granary
  bool assize = false;      // flour and bread: the price follows that of the corn, and the stallkeepers advance what it is made of (Sim::advances)
  float keeps = 0;          // days until it goes off (0 = it does not): Sim::spoil
  float cask = 0;           // barrels to one of it; they go back to the makers when it is used up (Sim::returnBarrels)
  // demand: how long one lasts a villager (0 = nobody buys it for themselves) and what share of people use it
  float lifeDays = 0, want = 0;
  float toolDays = 0;       // working days before it wears out when used as a tool of a trade
  bool needed = false;      // as a tool: without one the work stops. With any other tool it goes on by hand, slowly
  bool shared = false;      // a household has several, or a store of it, and who grows up there gets a share (sim/heirlooms.h)
  float larder = 0;         // food units it adds to the pantry (bread, pies, cheese...)
  float mug = 0;            // a drink sold in taverns: units in a mug (0 = not poured there)
  float strength = 0;       // and what one does to the head, see Agent::drunk
  // gear for a day out in the wilds (sim/outfitters.h): days out before it is worn, and how much more is found with it
  float tripDays = 0, tripFinds = 0;
  float burnHours = 0;      // of candles: how long one gives light, and how many are sold together (sim/candles.h)
  int bundle = 1;
  float lampNight = 0;      // of lamp oil: how much a street lantern burns in a night (Sim::lampRound)
  bool shopOnly = false;    // sold="shop": over the counter of the adventurers' shop, which has it made to order; no maker brings it to the market
  int second = -1;          // of clothes: what those buy instead who cannot pay for new ones; it lasts lifeDays of its own
  bool washes = false;      // clothes that go to the launderers, and last longer for it (sim/comforts.h)
  float rags = 0;           // linen rags left of one that is past mending
  struct Left { int res = -1; float qty = 0; };
  std::vector<Left> scrap;  // and what else is left of one that is worn out: old iron, copper, leather, wool, or wood for the fire (sim/clothes.h)
  bool import = false;      // comes from over the sea, and from nowhere else
  bool untaxed = false;     // and is run ashore at night, past the harbour master (sim/harbour.h)
  float mend = 0;           // part of a new one's life that mending gives back to a worn one; 0: cannot be mended (Sim::toMend)
  bool service = false;     // perishes: what is offered and not used is soon lost
  std::vector<WildPlant> plants;  // what it is when it is gathered in the wild; empty for everything else
  float patch = 0;          // how much of it one place gives before it is picked bare, and the days until all of it has grown back (sim/foraging.h)
  float regrows = 0;
  bool cooks = false;       // has to be boiled or roasted, and so takes a fire
  std::string grows;        // and where: a place of work out of doors, "wilds", "forest" or "water"
  bool inSeason(int month) const {
    for (auto& p : plants)
      if (p.months >> month & 1) return true;
    return plants.empty();
  }
  float foodValue() const { return food ? nutrition : larder; }
};

class Economy {
 public:
  bool load(const std::string& assetsDir, std::string& err);
  int index(std::string_view id) const;  // -1 if unknown
  int count() const { return (int)res_.size(); }
  const ResourceDef& def(int i) const { return res_[(size_t)i]; }
  const std::vector<ResourceDef>& all() const { return res_; }
  int base(int i) const { return i >= 0 && i < count() ? res_[(size_t)i].base : i; }
  bool sameItem(int a, int b) const { return a >= 0 && base(a) == base(b); }  // both are bowls, whatever they are made of
  const std::vector<int>& kindsOf(int i) const { return res_[(size_t)base(i)].kinds; }
  const std::vector<int>& foods() const { return foods_; }  // foods sorted by price per food-unit ascending, the raw ones last
  const std::vector<int>& dishes() const { return dishes_; }  // what a tavern cooks or has from the baker and the cook; raw food last
  float landed(int import) const { return res_[(size_t)import].untaxed ? ship.runPrice : ship.dockPrice; }  // what it costs off the ship, of the price in the market
  float dietShare(int food) const;                          // the part of what people eat that it is meant to be; of raw food, what is made of it
  float storeDays(int food, float days) const;              // of a store that lasts so many days, how many of them it is there for

  float mealFoodUnits = 0.5f;
  float larderCap = 6.0f;
  float buyTarget = 3.0f;
  float hungerPerMeal = 55.0f;
  float hungerHours = 16.0f;
  float thirstHours = 12.0f;
  float fatigueHours = 16.0f;
  float sleepHours = 8.0f;
  float postPay = 1.f;         // part of a guild's hourly wage that the town pays those in its service
  float reliefReserve = 0.5f;  // coins an agent keeps before buying food

  const std::vector<int>& wants() const { return wants_; }  // resources villagers use up in daily life
  int wantIndex(int res) const {  // its place in wants(), and so in Agent::wear; -1 if it is none of them
    for (size_t k = 0; k < wants_.size(); ++k)
      if (res >= 0 && wants_[k] == res) return (int)k;
    return -1;
  }
  const std::vector<int>& gear() const { return gear_; }    // what adventurers pack; Agent::kit is in this order
  int gearIndex(int res) const {
    for (size_t i = 0; i < gear_.size(); ++i)
      if (gear_[i] == res) return (int)i;
    return -1;
  }
  int livestock = -1;  // beasts for slaughter (sim/livestock.h)
  int hides = -1, skins = -1, calfskins = -1;  // of cattle; of sheep, goats and deer; of calves
  int carts = -1, horses = -1, farriery = -1, saddlery = -1, livery = -1;  // a cart, a horse, its shoes, its harness, and its keep (sim/stables.h)
  int grain = -1, straw = -1, bran = -1, barrels = -1;
  int whey = -1, ploughs = -1;  // for the hens, and for the fields (sim/teams.cpp)
  int armour = -1, bows = -1;  // what soldiers wear, and archers shoot with (sim/arms.h)
  int boats = -1;    // what a crew of fishers goes out in (sim/fishing.h)
  int hay = -1, hens = -1;  // what farms bring in beside their corn (sim/farming.h)
  std::vector<int> scraps;  // all there is in ResourceDef::scrap for the trades to use again; not wood, which is burnt
  int rags = -1, castOffs = -1;  // clothes past mending, and those that may be mended (sim/clothes.h)
  int candles = -1;  // what has burn-hours
  int lampOil = -1;  // what has lamp-night; the lanterns burn any kind of it
  int potions = -1, elixirs = -1, care = -1;  // what makes people well again (Sim::treat)
  int maps = -1, trinkets = -1;  // who has a chart walks faster in open country, and a trinket brings luck (Sim::pace, Sim::luck)
  int seals = -1;    // wax for papers and letters (sim/contracts.h)
  int linen = -1;    // for bandages
  int water = -1;    // what the water bearers bring round
  std::vector<int> fuels;  // wood of every kind, and charcoal: what is burnt under a pot
  int coinage = -1;  // new coin: what a moneyer strikes is money at once, and never a ware
  std::vector<int> imports;
  ShipDef ship;
  int haulage = -1;  // service used up carrying goods between towns
  int retail = -1;   // service used up selling goods over the counter
  int repairs = -1;  // service that makes worn things last longer: ResourceDef::mend

 private:
  std::vector<ResourceDef> res_;
  std::vector<int> foods_, dishes_;
  std::vector<int> wants_, gear_;
  std::unordered_map<std::string, int> idx_;
};
