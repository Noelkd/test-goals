#pragma once
// Jobs, guilds, ranks, structures and production recipes loaded from assets/jobs/*.xml.
// Everything here is hot-reloadable.
#include <string>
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

struct JobDef {
  std::string id, name, guildId, guildName, colour, description, commissionItem;
  std::string guildHallSprite = "guild_hall";
  float commissionQty = 2, commissionStanding = 8, commissionCost = 0;
  float populationShare = 0;
  float baseWage = 6;
  bool civic = false;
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

  std::vector<JobDef> jobs;
  std::string signature;  // changes whenever the loaded files change (for hot reload detection)
};
