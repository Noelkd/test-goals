#pragma once
// Jobs, guilds, ranks, structures and production recipes loaded from assets/jobs/*.xml.
// Everything here is hot-reloadable.
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Economy;

struct StructureDef {
  std::string id, name, sprite;
  float width = 10, depth = 8, height = 8;
  int capacity = 3;
  float costCoin = 0;
  struct Cost { int res = -1; float qty = 0; };
  std::vector<Cost> cost;
  int minRank = 0;            // guild rank needed before this structure is available
  bool guildHall = false;     // this structure is the guild's hall
  bool publicBuilding = false;
  // Places of work beyond the guild's first workshop. A town raises them by itself when enough people need one.
  float lasts = 0;            // days of work until it is dug out (sim/mines.h); 0: for ever
  int hands = 0;              // workers a town needs before it raises this one; 0: goes up with the guild (and can be commissioned)
  uint8_t ground = 0;         // Ground: where it stands
  std::string like;           // counts as another building of that id: a grand forge is a forge
  std::string said;           // "at the brewhouse"
};
enum Ground : uint8_t { GR_street = 0, GR_edge, GR_water, GR_woods, GR_hills };  // on a street, at the edge of town, by the water...

struct Recipe {
  std::string id, name, structure, verb;
  struct Item {
    int res = -1;
    float qty = 0;
    std::vector<std::pair<int, float>> instead;  // other wares that do as well, and how much of them; of an output, see `picks`
    bool resold = false;                         // bought and sold again as it is, by a dealer: in the inputs and the outputs
    bool side = false;   // belongs to Occupation::sideIn or sideOut; the quantity is an average, for whoever plans ahead
    bool leaves = false; // comes off with the work: nobody works for its sake, and what there is no room for is thrown away
    bool picks = false;  // the maker chooses the material, and what comes of it is made of that: with the nth choice of the input goes the nth of the output
    std::pair<int, float> choice(int k) const { return k <= 0 || k > (int)instead.size() ? std::pair<int, float>{res, qty} : instead[(size_t)k - 1]; }
    bool soaks = false;  // it has to lie for Occupation::soakDays before it is done
    bool given = false;  // comes with the beasts the butcher buys, not from his work (sim/livestock.h)
  };
  std::vector<Item> inputs, outputs;
  float perDay = 1;  // output multiplier per 8-hour workday (inputs and outputs are both scaled by it)
};

struct RankDef {
  std::string name;
  float standing = 0;   // guild standing required
  float fee = 0;        // coin cost to be promoted
  float skill = 0;      // skill required
  std::string requiresStructure;  // structure that must exist in the settlement to hold this rank
};

struct GuildDef {
  std::string id, name;
  float joinFee = 0;
  std::vector<RankDef> ranks;
};

// A notice on the guild's jobs board: deliver `qty` of a trade ware for coin and standing.
struct BoardPosting {
  std::string id, title, description;
  int res = -1;       // economy resource index
  int qty = 1;
  float rewardCoin = 0, rewardStanding = 0;
  int minRank = 0;
};

// Where a trade is carried on. Only `workshop` needs a building of the guild's own: home trades (spinning,
// weaving, sewing...) and outdoor ones (fishing, felling, portering...) need nothing but their tool.
// gate: where the roads leave the town; road: along them; wilds: hills, woods and shores around; doors: from one house
// door to the next; patients: at the bedside of the sick, in their homes; household: in one of the big houses; churchyard: beside the temple;
// stage: on the square or at a crossing, where there is room for a crowd.
enum WorkAt : uint8_t { AT_workshop = 0, AT_home, AT_water, AT_forest, AT_market, AT_street, AT_tavern, AT_temple, AT_healer, AT_hall,
                        AT_gate, AT_road, AT_wilds, AT_doors, AT_household, AT_churchyard, AT_patients, AT_stage, AT_COUNT };
const char* workAtText(uint8_t at);  // "at home", "by the water"...
const char* workAtId(uint8_t at);    // "home", "water"... as written in the XML
// Trades without a building of their own to go to stand at a pitch out of doors.
inline bool atPitch(uint8_t at) { return at == AT_water || at == AT_forest || at == AT_market || at == AT_street || at == AT_gate || at == AT_road || at == AT_wilds || at == AT_doors || at == AT_churchyard || at == AT_stage; }

// What performers do before a crowd (sim/shows.h).
enum Performance : uint8_t { PF_none = 0, PF_lute, PF_pipe, PF_drum, PF_juggle, PF_story, PF_COUNT };

enum TavernRole : uint8_t { TR_none = 0, TR_keeper, TR_server };

// Where work is done: in the first of `sites` the town has, otherwise `at`.
struct WorkPlace {
  uint8_t at = AT_workshop;
  std::vector<int> sites;  // index into Jobs::sites
};
// A kind of building people work in: a structure of some guild, or one every town has (tavern, temple, healer, well, dock).
struct Site {
  std::string id, said;       // "brewers_workshop", "at the brewhouse"
  int guild = -1, structure = -1;
};
enum ShiftKind : uint8_t { SHIFT_day = 0, SHIFT_early, SHIFT_late, SHIFT_night, SHIFT_rota, SHIFT_lamps, SHIFT_tavern };  // lamps: at dusk and at dawn

// The land a farm has. The three arable fields take turns: fallow, winter corn, spring corn, and fallow again.
// Fishers go out on the sea with a boat, to the bank of a river, or to a weir in it (sim/fishing.h).
enum LandUse : uint8_t { LU_fallow = 0, LU_winter_corn, LU_spring_corn, LU_garden, LU_meadow, LU_sea, LU_river, LU_weir, LU_COUNT, LU_none = 255 };
enum LandStep : uint8_t { LS_none = 0, LS_plough, LS_sow, LS_weed, LS_reap, LS_thresh, LS_tar, LS_stack, LS_muck, LS_ditch, LS_mend, LS_COUNT };  // tar: a boat's hull; stack: hay, for the farm's own stack
// Work on a farm for whoever has nothing more urgent to do. It is never finished, but what is done of it counts.
inline bool fillsTheDay(uint8_t step) { return step == LS_none || (step >= LS_stack && step < LS_COUNT); }
enum Water : uint8_t { WA_any = 0, WA_sea, WA_river };

// Something a trade does at certain times of the year. A trade without tasks does the same thing every day.
// Every night each worker gets one task of their trade for the next day (Sim::planWork).
struct Task {
  std::string id, name;       // "reap_winter_corn", "reaping the winter corn"
  std::string tool;           // what is in their hands and how it is used, for the renderer (FigureRenderer)
  uint16_t months = 0x0FFF;   // bit 0 is March, the first month of the year; bit 11 February
  uint8_t on = LU_none;       // done outdoors on this land of the farm, or this water; LU_none: at the usual place of work
  uint8_t step = LS_none;     // what it does to the land, the crop or the boat
  uint8_t by = WA_any;        // only in towns by the sea, or only in the others
  int often = 1;              // how readily it is picked among the tasks of the month
  float days = 0;             // for a step: days of work a year it takes for each worker of the farm, or for a boat each of its crew
  float yield = 0;            // sowing: what a field sown by one worker will bring in
  float seed = 0;             // and the corn that goes into it
  bool rush = false;          // all hands, until it is done
  int fromHour = -1, toHour = -1;  // working hours, when they are not those of the shift
  bool ownOutputs = false;    // makes `outputs` instead of what the trade usually makes (which may be nothing)
  std::vector<Recipe::Item> outputs;  // per 8-hour day
  bool ownInputs = false;     // needs `inputs` instead of the trade's
  std::vector<Recipe::Item> inputs;
  std::vector<Recipe::Item> laysUp;   // per 8-hour day: a harvest that goes into the cellar and is sold all through the year (sim/cellars.h)
  std::vector<Recipe::Item> sows;     // seed for that, over the year, for each worker
  bool moves = false;         // done at `place` instead of where the trade usually works
  WorkPlace place;
  std::string siteSpec;       // as written, until Jobs::load has read every guild
  bool trip = false;          // a day out in the wilds: what they carry in their pack counts, and wears (sim/outfitters.h)
  // Work that gets the gear ready for other work: bait on the lines, nets steeped in bark. Without it the others bring in less.
  std::vector<std::string> readies;  // ids of those tasks; empty for most
  float lasts = 0;            // days a day of it holds for everybody who did it
  float without = 1;          // part of a catch that is left when it has not been done
  std::vector<int> needs;     // index of the tasks that ready this one
  bool picksByPrice(const Economy& econ) const;  // one of several wares they could bring in or make, and so whichever sells
  bool always() const { return fillsTheDay(step) && (on == LU_none || on < LU_sea); }  // never runs out, and needs no calm water
  bool gathers() const { return name.find("{plant}") != std::string::npos; }  // picks what grows wild
};

// A job a villager can hold. Guilds (JobDef) group any number of them.
struct Occupation {
  std::string id, name;
  int guild = 0;               // index of the JobDef it belongs to
  uint8_t at = AT_workshop;    // where, when the town has none of `sites`
  std::vector<int> sites;      // the buildings it is done in, the best first
  std::string siteSpec;
  uint8_t later = AT_COUNT;    // where the work goes on from eleven o'clock, if not in the same place all day
  std::string gear;            // what they put up in their own house to work there: "still", "oven", "loom"
  uint8_t shift = SHIFT_day;
  uint8_t performs = PF_none;
  uint8_t tavern = TR_none;    // on the staff of a tavern (sim/taverns.h)
  uint8_t herd = 255;          // the animals they keep: a StockKind (sim/livestock.h), 255 for none. The herd gives the outputs
  uint8_t dairy = 0;           // DairyWork (sim/dairy.h): milks the herds, or takes milk round to the houses
  bool shop = false;           // keeps the adventurers' shop (sim/outfitters.h)
  bool rustles = false;        // drives off other people's beasts at night (sim/rustlers.h)
  uint8_t steals = 0;          // Steals (sim/theft.h): takes things from the stalls of the market, out of people's homes, or off the carts that bring up what the ship has landed
  bool fences = false;         // buys from thieves what they have taken, and sells it on with the rest (sim/theft.h)
  float clips = 0;             // coins that go for one of what they make: silver pared off the town's coin
  std::vector<int> kit;        // gear they pack for a day out, what matters most first: index into Economy::gear()
  // Something they make when it is ordered and not otherwise.
  struct Bespoke { int res = -1; float days = 0; std::vector<Recipe::Item> inputs; };  // for one of them
  std::vector<Bespoke> makes;
  const Bespoke* bespoke(int res) const {
    for (auto& b : makes)
      if (b.res == res) return &b;
    return nullptr;
  }
  bool assize = false;         // mills or bakes the town's corn: sells at the price the town sets, and has the corn or the flour advanced (Sim::advances)
  bool horse = false;          // needs one: pulls a cart, rides, or simply has one (sim/stables.h)
  int tool = -1;               // resource worn out by the work, -1 = bare hands
  std::vector<Recipe::Item> inputs, outputs;  // per 8-hour day
  std::vector<Recipe::Item> sideIn, sideOut;  // finer work they do instead whenever they get the materials; per 8-hour day of it
  std::vector<Recipe::Item> meanIn, meanOut;  // inputs and outputs, with an equal part of every choice where there is one (Recipe::Item::picks)
  int choices = 1;             // materials to choose from
  int soakDays = 0;            // what they make lies in the pits, in the vat or on the shelf for so long before it can be sold (Agent::pits)
  float water = 0;             // buckets a day: from the water bearer, or else they go to the well themselves (Sim::carriesWater)
  // Of what they make, that which comes in only at some time of the year and is laid up (sim/cellars.h).
  struct Kept {
    int res = -1;
    float aDay = 0;            // of it in `outputs`: what is sold, on average over the year
    uint16_t picked = 0, sown = 0;  // the months (bits as in Task::months)
    float seed = 0;            // kept back for the next year, for each worker
  };
  std::vector<Kept> keeps;
  std::vector<Recipe::Item> finds;            // comes to light now and then, whole: the chance in a day
  float hens = 0;              // that each of them keeps at the farmstead (Sim::sellFromFarm)
  bool oldClothes = false;     // buys them at the door of whoever has new ones, and sorts them (sim/clothes.h)
  bool digs = false;           // takes what it makes out of the ground at the first of `sites` (sim/mines.h)
  int unearths = -1;           // this ware they find in old graves and hidden places and nowhere else (sim/hoards.h)
  float fells = 0;             // takes trees for it: how much of what it makes first is in one (sim/woodland.h)
  bool hunts = false;          // lives on the wild animals: they give the outputs (sim/hunting.h)
  bool onlyAtSite = false;     // cannot be done in a town without one of `sites`
  std::vector<int> wares;      // all they may have to sell: outputs, those of the tasks, finds, the rags and scrap of who buys old clothes, and what the farm has beside its corn
  std::vector<int> deals;     // sold for others, out of the stock of the market: what a shopkeeper has on the table
  bool table = false;         // brings a fold-out table to the market, there being something to lay on it (sim/tables.h)
  bool uses(int res) const;    // as a material, some day or other
  bool imports = false;        // deals in what comes over the sea
  bool begs = false;           // lives on what passers-by give (Debts)
  bool collects = false;       // sent after those who owe the bank (Debts)
  struct Worn {
    int res = -1, want = -1;   // want: index into Economy::wants() of the thing, whatever it is made of
    float days = 1;            // of service that it lasts
  };
  std::vector<Worn> wears;     // on duty, such as armour: whoever holds the post needs it (sim/arms.h)
  int onCall = 0;              // hours of duty in a shift; the rest of it they are free, and paid, until they are wanted. 0: works all shift
  float loot = 0;              // coins that they take from somebody at a time, more or less (thieves, bandits...; sim/theft.h)
  float share = 0;             // starting share of the population
  int8_t sex = -1;             // 1 only women do it, 0 only men, -1 anybody (from its name)
  bool celibate = false;       // monks, nuns and priests do not marry
  int perTown = 0, perCity = 0;  // posts every town, or city, has whatever its size
  std::vector<std::string> aka;  // other names for the same trade
  std::vector<Task> tasks;     // the year's work; empty = the same every day
  bool steady = false;         // works on whatever is in store, and leaves plenty and want to the market's prices
  uint16_t leaveMonths = 0x0FFF;  // when people give up this trade for another (bits as in Task::months)
  bool worksLand() const {     // ploughs, sows and reaps the fields of a farm
    for (auto& t : tasks)
      if (t.step >= LS_plough && t.step <= LS_thresh) return true;
    return false;
  }
  bool robs() const { return loot > 0 || steals; }
  bool forges() const { return loot > 0 && at == AT_home; }  // writes what the coin is taken with
  bool sails() const {         // goes out in a boat, where there is a sea
    for (auto& t : tasks)
      if (t.on == LU_sea) return true;
    return false;
  }
};

struct JobDef {
  std::string id, name, guildId, guildName, colour, description, commissionItem;
  std::string guildHallSprite = "guild_hall";
  float commissionQty = 2, commissionStanding = 8, commissionCost = 0;
  float populationShare = 0;
  float baseWage = 6;
  bool civic = false;
  bool appointed = false;   // office holders and the watch: nobody drifts in or out of these posts
  bool roams = false;       // explorers and adventurers keep hours of their own (Sim::inShift)
  bool closed = false;      // the player cannot join at the hall
  bool underworld = false;  // unsavoury trades
  bool worksInHall = false; // the hall is the working building itself: the town hall, the watch house, the fire station
  bool steady = false;      // see Occupation: what its trades are unless they say otherwise
  uint16_t leaveMonths = 0x0FFF;
  std::string agentProgram;  // shared GOAL program to use when the guild has none of its own
  int occFirst = 0, occCount = 0;  // its occupations: Jobs::occs[occFirst .. occFirst + occCount)
  std::vector<Recipe> recipes;
  std::vector<StructureDef> structures;
  std::vector<BoardPosting> board;
  GuildDef guild;

  const StructureDef* structure(const std::string& sid) const;
  const Recipe* recipe(const std::string& rid) const;
  const StructureDef* guildHall() const;
  const BoardPosting* posting(const std::string& pid) const;
};

class Jobs {
 public:
  bool load(const std::string& assetsDir, const Economy& econ, std::string& err);
  int count() const { return (int)jobs.size(); }
  int index(std::string_view id) const;
  const JobDef& at(int i) const { return jobs[(size_t)i]; }

  int begging() const;                      // the trade of those who have none; -1 if there is none
  int occIndex(std::string_view id) const;  // by id, name or alias; -1 unknown
  int occCount() const { return (int)occs.size(); }
  const Occupation& occ(int i) const { return occs[(size_t)i]; }
  const std::string& likeOf(const std::string& structureId) const;  // the building it counts as, or ""
  int siteOf(const std::string& structureId) const;  // the kind of workplace such a building is, or -1

  std::vector<JobDef> jobs;
  std::vector<Occupation> occs;  // grouped by guild, in guild order
  std::vector<Site> sites;       // every kind of building that some trade works in
 private:
  bool findSites(std::string& err);
  std::unordered_map<std::string, std::string> like_;

 public:
  std::string signature;  // changes whenever the loaded files change (for hot reload detection)
};
