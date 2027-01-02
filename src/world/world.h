#pragma once
// World data model: terrain grids, settlements, buildings, roads, street graphs.
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/xml.h"
#include "world/caves.h"

struct Vec2 {
  float x = 0, y = 0;
  Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
  Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
  Vec2 operator*(float s) const { return {x * s, y * s}; }
};
inline float dist2(const Vec2& a, const Vec2& b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }
inline float dist(const Vec2& a, const Vec2& b) { return std::sqrt(dist2(a, b)); }

// All distances in the world model are metres; grid cells are `World::cell` metres.
struct WorldParams {
  uint32_t seed = 20260214;
  int size = 1088;              // cells along each side
  float cellMeters = 35.f;      // metres per cell (1088 * 35 m = 38.1 km per side ~ 1450 km2)
  int cityCount = 1;
  int townCount = 5;
  float islandRadius = 0.93f;   // 0..1 of half-size; larger = bigger island
  float coastRoughness = 0.55f;
  float mountains = 0.6f;       // 0..1 mountain height / prevalence
  float forestCoverage = 0.45f; // share of eligible countryside that is forest
  float farmBelt = 0.6f;        // how strongly the land around settlements is farmed
  int riverCount = 6;
  float riverWidth = 2.2f;      // cells (channel half-width at the mouth)
  float roadNetwork = 0.7f;     // extra town-town links (0..1)
  int cityPopulation = 4200;
  int townPopulationMin = 950;
  int townPopulationMax = 1550;
  int villagePeople = 180;      // farm workers to a village; 0: the farms stand around the towns
  float minTownSpacing = 0.13f; // fraction of world size
  float initialFoodDays = 40.f;
  float initialGoodsDays = 60.f;

  std::string toXml() const;
  static WorldParams fromXml(const xml::Node& n, WorldParams base);
  bool save(const std::string& path) const;
  bool load(const std::string& path);
};

enum Biome : uint8_t { B_Sea = 0, B_Beach, B_Grass, B_Forest, B_Farm, B_Road, B_River, B_Town, B_Rock, B_Mountain, B_COUNT };
inline const char* biomeName(uint8_t b) {
  static const char* names[B_COUNT] = {"Sea", "Beach", "Grass", "Forest", "Farm", "Road", "River", "Town", "Rock", "Mountain"};
  return b < B_COUNT ? names[b] : "?";
}

struct RoadEdge {
  int a = 0, b = 0;
  std::vector<Vec2> pts;
  float length = 0;
  bool bridge = false;
};

enum BuildingKind : uint8_t { BK_home = 0, BK_workplace, BK_guildhall, BK_public, BK_farmhouse, BK_stall };

enum RoomType : uint8_t {
  RM_hall = 0, RM_kitchen, RM_chamber, RM_shop, RM_workroom, RM_store, RM_office, RM_council,
  RM_taproom, RM_nave, RM_ward, RM_dormitory, RM_cell, RM_landing, RM_COUNT
};
enum FurnitureType : uint8_t {
  FU_bed = 0, FU_table, FU_bench, FU_chest, FU_hearth, FU_barrel, FU_shelf, FU_counter, FU_workbench, FU_sack, FU_desk, FU_altar,
  FU_still, FU_vat, FU_oven, FU_loom, FU_manger,  // tools of a trade too big to carry
  FU_press,  // of a printer
  FU_vault,  // of the bank, in the town hall; what lies in it is drawn by game/gold_view.cpp
  // out of doors
  FU_adit, FU_rockface, FU_spoil, FU_cart, FU_blocks, FU_timber, FU_clamp, FU_kiln, FU_scaffold, FU_hull, FU_tenter, FU_dummy, FU_fence, FU_pans, FU_ropewalk, FU_claypit
};
// The insides of a building are measured in its own frame: u along the front, v towards the street
// (the front door is at u = 0, v = +d/2).
struct Room {
  uint8_t type = RM_hall;
  float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
  int floor = 0;  // 0 the ground floor, 1 upstairs
};
struct Partition {  // a wall between rooms, with a doorway from gap0 to gap1 along it (none if equal)
  float u0 = 0, v0 = 0, u1 = 0, v1 = 0, gap0 = 0, gap1 = 0;
  int floor = 0;
};
// One straight flight along a side wall, climbing from v1, near the street, back to v0. Above it, and above the
// place in front of its foot, the upper floor is open. Without stairs (v1 == v0) there is no upper floor.
struct Stairs {
  float u0 = 0, u1 = 0, v0 = 0, v1 = 0;
  int side = 1;  // which end of the front it is at: 1 where u is positive
  float inner() const { return side > 0 ? u0 : u1; }  // the edge with the banister
  float mid() const { return (u0 + u1) * 0.5f; }
  bool holds(const Vec2& l) const { return v1 > v0 && l.x >= u0 && l.x <= u1 && l.y >= v0 && l.y <= v1; }
  float climbed(const Vec2& l) const { return (v1 - l.y) / (v1 - v0); }  // 0 at the foot .. 1 at the top
};
struct Furniture {
  uint8_t type = FU_table, room = 0;
  float u = 0, v = 0, w = 1, d = 1;
};

// The inside of a vault: `along` its front from the middle, `in` from the back wall towards the room. It is open to the room.
struct VaultFrame {
  Vec2 mid{}, side{}, out{};  // in the frame of the building
  float half = 0, deep = 0;   // half its width; from the wall to the front
  Vec2 at(float along, float in) const { return {mid.x + side.x * along + out.x * (in - deep * 0.5f), mid.y + side.y * along + out.y * (in - deep * 0.5f)}; }
};
inline VaultFrame vaultFrame(const Furniture& f, const Room& r) {
  const bool alongU = f.w > f.d;
  const float s = alongU ? (f.v < (r.v0 + r.v1) * 0.5f ? 1.f : -1.f) : (f.u < (r.u0 + r.u1) * 0.5f ? 1.f : -1.f);
  return {{f.u, f.v}, alongU ? Vec2{1, 0} : Vec2{0, 1}, alongU ? Vec2{0, s} : Vec2{s, 0}, (alongU ? f.w : f.d) * 0.5f, alongU ? f.d : f.w};
}
constexpr float kVaultShelf[3] = {0.14f, 0.70f, 1.26f};  // metres above the floor
constexpr float kVaultTop = 1.86f;

struct Building {
  int id = 0;
  std::string spriteName;
  std::string structureId, name;
  float x = 0, y = 0;          // world metres (centre)
  float rot = 0;               // radians; front door faces (cos rot, sin rot)
  float w = 10, d = 8, h = 8;  // metres
  int settlement = 0;
  int village = -1;            // of World::villages, when it stands in one or on its land
  int job = -1;
  int capacity = 0;
  uint8_t kind = BK_home;
  bool solid = true;
  bool yard = false;           // an open-air place of work: one walks in anywhere, and only the furniture is in the way
  bool playerBuilt = false;
  float progress = 1;          // how much of it is seen to stand, while it is being built (sim/planning.h)
  uint32_t livery = 0;         // 0xRRGGBB: the colours of the noble house that lives there, 0 = none
  int doorNode = -1;           // settlement street-graph node
  int16_t stallRes = -1;       // resource sold here when kind == BK_stall
  float doorX = 0, doorY = 0;
  float baseY = 0, floorY = 0;       // foot of the walls, level of the floor
  Stairs stairs;
  std::vector<Room> rooms;           // empty when there is no inside; rooms[0] is behind the front door
  std::vector<Partition> partitions;
  std::vector<Furniture> furniture;

  bool twoFloors() const { return stairs.v1 > stairs.v0; }
  Vec2 toWorld(float u, float v) const { return {x - std::sin(rot) * u + std::cos(rot) * v, y + std::cos(rot) * u + std::sin(rot) * v}; }
  Vec2 toLocal(float wx, float wy) const {  // returns {u, v}
    const float dx = wx - x, dy = wy - y;
    return {-dx * std::sin(rot) + dy * std::cos(rot), dx * std::cos(rot) + dy * std::sin(rot)};
  }
};
inline float doorHalf(const Building& b) { return b.w < 8.f ? 0.7f : (b.w < 12.f ? 0.85f : 1.1f); }
constexpr float kSlab = 0.25f;  // from a ceiling to the floor above it
// Height of the rooms on a floor; halls and churches are taller than houses.
inline float ceilingHeight(const Building& b, int floor = 0) {
  const bool house = b.kind == BK_home || b.kind == BK_farmhouse;
  if (floor == 0) return house ? 2.55f : std::fmin(b.h * 0.8f, 3.3f);
  return house ? std::fmin(std::fmax(b.h * 0.34f, 2.3f), 2.7f) : std::fmin(std::fmax(b.h * 0.3f, 2.6f), 3.2f);
}
inline float floorLevel(const Building& b, int floor) { return floor > 0 ? b.floorY + ceilingHeight(b) + kSlab : b.floorY; }
// The eaves of a building with rooms.
inline float wallTop(const Building& b) { const int top = b.twoFloors() ? 1 : 0; return floorLevel(b, top) + ceilingHeight(b, top) + kSlab; }
// Which floor somebody is on after moving to (u, v): halfway up the stairs they change floors, anywhere else they stay.
inline int floorAfter(const Building& b, const Vec2& l, int floor) { return b.stairs.holds(l) ? (b.stairs.climbed(l) > 0.5f ? 1 : 0) : floor; }
std::string roomName(const Building& b, int room);
// Does a body of this radius at (u, v) touch the walls, or the furniture, of a building with rooms?
bool blockedInside(const Building& b, const Vec2& l, float radius, bool furniture = true, int floor = 0);
bool blockedInYard(const Building& b, const Vec2& l, float radius);  // the same for an open-air place of work

struct StreetNode {
  Vec2 p;
  std::vector<int> adj;
};

struct TownBlock {
  std::vector<Vec2> p;      // corners; the inside lies to the left of each side
  std::vector<float> half;  // half the width of the street along each side
};
struct StreetLane {
  Vec2 a, b;
  float half = 2;
};
struct Frontage {  // a side of a block where buildings can face the street
  Vec2 a, b;
  float half = 2, dist = 0;  // dist: from the square
  int block = 0;
  bool square = false;      // looks onto the market square
};

// A lot in a street where nothing stands yet: the next building goes up on one (town::findLot).
struct EmptyPlot {
  Vec2 pos;
  float rot = 0, w = 9, d = 12;  // like a building
};

struct StreetLantern {
  Vec2 pos;            // the post
  Vec2 stand;          // where the lamplighter stands to reach it
  bool lit = false;
  bool dry = false;    // there was no oil to fill it with tonight
};

// A town, or one of the villages around it (World::villages). A village has streets, homes, a tavern, a well and a
// stall of its own; its people count as the town's, whose lord, bank, guild halls and market serve them too.
struct Settlement {
  int id = 0;                // its place in World::settlements, or in World::villages
  std::string name;
  bool isCity = false, isPort = false;
  Vec2 center;
  float radius = 150;        // built-up radius, metres
  int population = 0;        // of a town: with the people of its villages
  int villagers = 0;         // how many of them live there
  float flattenHeight = 0;   // target terrain height at centre
  std::vector<int> jobCounts;      // residents per guild
  std::vector<int> occCounts;      // residents per occupation
  std::vector<int> structureCount; // workplaces built per job
  std::vector<int> guildHall;      // building index per job, or -1
  std::vector<int> taverns;        // building indices
  std::vector<int> marketStalls;   // building indices of the plaza market stalls
  std::vector<StreetNode> streets;  // walking graph; node 0 is the middle of the square
  std::vector<uint16_t> hop;        // hop[from * n + to]: next node on the shortest way
  std::vector<StreetLane> lanes;
  std::vector<TownBlock> blocks;
  std::vector<Frontage> frontages;
  std::vector<Vec2> square;         // outline of the market square
  std::vector<Vec2> trees;          // garden and churchyard trees
  std::vector<StreetLantern> lanterns;  // in the order of a walk past all of them
  Vec2 plaza, port, dock, spawn;
  std::vector<float> marketStock;  // per resource
  // Emergent market state, per resource. The price asked is def.price * priceMul.
  std::vector<float> priceMul;     // 1 = list price; rises when stock runs short of demand
  std::vector<float> demandToday, demandAvg;  // units asked for today / smoothed per day
  std::vector<float> supplyToday, supplyAvg;  // units brought to market
  double marketCoin = 0, treasury = 0, taxRevenue = 0, reliefPaid = 0;
  // The town pays its people out of what it has (Sim::budget).
  float payPart = 1;               // of the full wage that is paid today
  double wagesDue = 0, wagesPaid = 0;  // today: at the full wage, and really
  double incomeAvg = -1;           // coins a day that come in, less all other spending; -1 before the first night
  double treasuryWas = 0;          // last night
  double foodProducedToday = 0, foodConsumedToday = 0;
  float empties = 0;               // barrels drunk or eaten empty today, until the makers fetch them (Sim::returnBarrels)
  int reliefToday = 0, births = 0, deaths = 0;
  float safety = 60;  // 0..100 public order (army/police/fire work)
  Vec2 gateHint;
  std::vector<EmptyPlot> plots;
  // of a village
  int town = -1;               // it belongs to; -1 for a town
  std::vector<Vec2> way;       // the lane from its last house to the first of the town
  int outNode = 0, townNode = 0;  // the ends of the lane in both street graphs
};

// A face that adventurers climb (world/climbs.h). They walk from the camp along `way`, whose end is a few steps from the
// face, up it (or down, into a gorge) in a straight line, and look round at `beyond`.
struct ClimbSite {
  bool gorge = false;        // the camp is at the top, and they go down first
  Vec2 foot, top;
  float rise = 0;            // metres
  Vec2 camp;                 // the middle of level ground, where the fire is
  std::vector<Vec2> way;
  Vec2 beyond;
};

// White quartz that breaks through the ground in the hills (world/lodes.h).
struct Lode {
  Vec2 at;
  float gold = 0;            // ore that can be dug out of it; 0: it only looks as if there were any
  Vec2 camp;                 // the middle of level ground near by
};

// By a road, with an arm for each place one comes to that way (world/signposts.h).
struct SignArm {
  Vec2 dir;                  // along the road
  std::string place;
  float metres = 0;          // by road
};
struct Signpost {
  Vec2 pos;
  std::vector<SignArm> arms;  // the nearest place first
};

struct World {
  WorldParams params;
  int S = 0;           // cells per side
  float cell = 32.f;   // metres per cell
  std::vector<float> height;
  std::vector<uint8_t> biome, owner, roadFlag, bridgeFlag, riverFlag, farmCrop;
  std::vector<Settlement> settlements;
  std::vector<Settlement> villages;
  std::vector<Building> buildings;
  std::vector<RoadEdge> roads;
  int cityIndex = -1, portIndex = -1;
  std::vector<Vec2> peaks;   // summits, the highest first
  std::vector<Cave> caves;
  std::vector<ClimbSite> climbs;
  std::vector<Lode> lodes;
  std::vector<Signpost> signposts;
  std::vector<Vec2> gorges;  // places on the bed of a river that runs in a gorge

  // spatial index over buildings (buckets of bgBucket cells)
  int bgBucket = 8, bgW = 0;
  std::vector<std::vector<int>> bgrid;

  float worldSizeMeters() const { return S * cell; }
  float hAt(int x, int y) const {
    if (x < 0 || y < 0 || x >= S || y >= S) return -20.f;
    return height[(size_t)y * S + x];
  }
  float hClamp(int x, int y) const {
    x = x < 0 ? 0 : (x >= S ? S - 1 : x);
    y = y < 0 ? 0 : (y >= S ? S - 1 : y);
    return height[(size_t)y * S + x];
  }
  // Bilinear terrain height in metres at world position (metres).
  float heightAt(float wx, float wy) const;
  // Height of the drawn ground (the triangles of the terrain mesh), and of what one stands on:
  // the floor or the stairs inside a building, the ground outside. `floor` is the one they are on, here and below:
  // 0 on the ground floor and outdoors, 1 upstairs.
  float surfaceAt(float wx, float wy) const;
  float pierLength(const Building& dock) const;  // from the edge of a dock to where a ship floats; 0 = no such water near
  float groundAt(float wx, float wy, int floor = 0) const;
  // For somebody at height y, who may be in a cave under the hill: the ground they stand on, or would fall to.
  // `cave` gets the cave when there is rock overhead, else -1.
  float standingAt(float wx, float wy, float y, int floor = 0, int* cave = nullptr) const;
  // Rock in the way of somebody at height y who wants to go there: the walls of a cave, or a hillside too steep to climb.
  bool rockAt(float wx, float wy, float y, float radius) const;
  int caveNear(float wx, float wy, float margin = 0.f) const;  // the cave under this place, or -1
  bool atCaveMouth(float wx, float wy, float radius) const;    // where nothing may grow
  // The building whose rooms contain the point, or -1; the room is written to *room.
  int insideOf(float wx, float wy, int* room = nullptr, int floor = 0) const;
  // The floor of somebody who has moved here from close by, where they were on `floor`.
  int floorAt(float wx, float wy, int floor) const;
  bool onStairs(float wx, float wy) const;
  // Walls, furniture and closed buildings stop somebody of this radius from standing here.
  bool blocked(float wx, float wy, float radius, bool furniture = true, int floor = 0) const;
  bool clearLine(Vec2 a, Vec2 b) const;  // nothing in the way of somebody walking straight from a to b
  void straighten(std::vector<Vec2>& way, size_t from = 0) const;  // leaves out corners after `from` that can be cut
  // A free place to stand in a room; the same key always gives the same place.
  Vec2 roomSpot(const Building& b, int room, uint32_t key) const;
  // Appends the way from one point to another in or just outside a building with rooms: through the
  // front door, the doorways between the rooms and the stairs, ending at `to`. There is a point just inside each
  // end of the stairs, so that floorAt() at every point keeps track of the floor.
  void indoorRoute(const Building& b, Vec2 from, Vec2 to, std::vector<Vec2>& out, int fromFloor = 0, int toFloor = 0) const;
  // Analytic-ish slope 0..1 at cell.
  float slopeAt(int x, int y) const;
  Vec2 cellCenter(int x, int y) const { return {(x + 0.5f) * cell, (y + 0.5f) * cell}; }
  int toCell(float meters) const { return (int)std::floor(meters / cell); }
  uint8_t biomeAtCell(int x, int y) const {
    if (x < 0 || y < 0 || x >= S || y >= S) return B_Sea;
    return biome[(size_t)y * S + x];
  }
  uint8_t biomeAt(float wx, float wy) const { return biomeAtCell(toCell(wx), toCell(wy)); }
  bool isWaterCell(int x, int y) const {
    if (x < 0 || y < 0 || x >= S || y >= S) return true;
    size_t i = (size_t)y * S + x;
    return biome[i] == B_Sea || biome[i] == B_River || biome[i] == B_Rock || biome[i] == B_Mountain;
  }
  bool isSeaCoord(int x, int y) const { return x < 0 || y < 0 || x >= S || y >= S || biome[(size_t)y * S + x] == B_Sea; }

  void buildSpatialIndex();
  void spatialAdd(int buildingIdx);
  void buildingsNear(float wx, float wy, float radius, std::vector<int>& out) const;
  // Nearest solid building whose footprint contains (wx,wy) expanded by pad; -1 if none.
  int buildingAt(float wx, float wy, float pad = 0.0f) const;
  int countStructures(int settlement, const std::string& structureId) const;
  // Public buildings use structureId "temple", "tavern", "healer", "well", "market".
  const Building* findPublic(int settlement, const std::string& structureId, int village = -1) const;
  const Building* findGuildHall(int settlement, int job) const;
  Settlement* settlementNear(float wx, float wy, float margin) const;  // the town; near a village the one it belongs to
  // Everywhere people live: the towns first, then the villages. A place is a town and a village of it, or -1 for the town itself.
  std::vector<const Settlement*> places() const;
  const Settlement& place(int town, int village) const { return village >= 0 ? villages[(size_t)village] : settlements[(size_t)town]; }
  int villageNear(int town, const Vec2& p) const;  // the village of this town that p lies closest to, or -1 for the town
  int villageAt(float wx, float wy) const;         // the village one is in or just outside, or -1
  // The way from a street corner to another along the streets, over the lanes when they are in different places.
  bool way(int town, int fromVillage, int fromNode, int toVillage, int toNode, std::vector<Vec2>& out) const;
  float distToSettlement(int s, float wx, float wy) const;
  // Nearest point on any road polyline to p; returns squared distance and writes the point.
  float nearestRoadPoint(const Vec2& p, Vec2* out, int* edgeIdx = nullptr) const;
};

struct WorldStats {
  int population = 0, buildings = 0, towns = 0, villages = 0, cityPop = 0, portTown = -1;
  double forestPct = 0, farmPct = 0, landKm2 = 0, roadKm = 0, riverCells = 0;
  double initialFoodUnits = 0;
  int foodDays = 0;
  double genMs = 0;
  std::vector<double> initialStock;  // per resource
  std::string summary() const;
};

// Paints the S*S map (RGB, 3 bytes per cell) used for the terrain texture, minimap and previews.
// ground: the colours underfoot, for the 3D terrain; otherwise a map with squares and roofs drawn on it
void paintMap(const World& w, std::vector<uint8_t>& rgb, bool ground = false);
// Nearest-neighbour downscale to outW x outH.
void downscaleRgb(const std::vector<uint8_t>& src, int sw, int sh, std::vector<uint8_t>& dst, int dw, int dh);
// Writes a binary PPM (P6).
bool writePpm(const std::string& path, const std::vector<uint8_t>& rgb, int w, int h);
