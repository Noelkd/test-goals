#pragma once
// Jobs, guilds, ranks, structures and production recipes loaded from assets/jobs/*.xml.
// Everything here is hot-reloadable.
#include <cstdint>
#include <string>
#include <string_view>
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
};

struct Recipe {
  std::string id, name, structure, verb;
  struct Item { int res = -1; float qty = 0; };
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
enum WorkAt : uint8_t { AT_workshop = 0, AT_home, AT_water, AT_forest, AT_market, AT_street, AT_tavern, AT_temple, AT_healer, AT_hall, AT_COUNT };
const char* workAtText(uint8_t at);  // "at home", "by the water"...
enum ShiftKind : uint8_t { SHIFT_day = 0, SHIFT_early, SHIFT_late, SHIFT_night, SHIFT_rota, SHIFT_lamps };  // lamps: at dusk and at dawn

// A job a villager can hold. Guilds (JobDef) group any number of them.
struct Occupation {
  std::string id, name;
  int guild = 0;               // index of the JobDef it belongs to
  uint8_t at = AT_workshop;
  uint8_t shift = SHIFT_day;
  int tool = -1;               // resource worn out by the work, -1 = bare hands
  std::vector<Recipe::Item> inputs, outputs;  // per 8-hour day
  float loot = 0;              // coin taken from the market's tills per day (thieves, bandits...)
  float share = 0;             // starting share of the population
  int8_t sex = -1;             // 1 only women do it, 0 only men, -1 anybody (from its name)
  bool celibate = false;       // monks, nuns and priests do not marry
  int perTown = 0, perCity = 0;  // posts every town, or city, has whatever its size
  std::vector<std::string> aka;  // other names for the same trade
};

struct JobDef {
  std::string id, name, guildId, guildName, colour, description, commissionItem;
  std::string guildHallSprite = "guild_hall";
  float commissionQty = 2, commissionStanding = 8, commissionCost = 0;
  float populationShare = 0;
  float baseWage = 6;
  bool civic = false;
  bool appointed = false;   // office holders and the watch: nobody drifts in or out of these posts
  bool closed = false;      // the player cannot join at the hall
  bool underworld = false;  // unsavoury trades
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

  int occIndex(std::string_view id) const;  // by id, name or alias; -1 unknown
  int occCount() const { return (int)occs.size(); }
  const Occupation& occ(int i) const { return occs[(size_t)i]; }

  std::vector<JobDef> jobs;
  std::vector<Occupation> occs;  // grouped by guild, in guild order
  std::string signature;  // changes whenever the loaded files change (for hot reload detection)
};
