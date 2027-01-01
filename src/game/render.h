#pragma once
// World renderer: heightmap terrain, water, sky, buildings, trees and animated people under one sun with
// shadow maps, plus a small batch of billboards for smoke and speech bubbles.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/beast.h"
#include "game/bird.h"
#include "game/cave_view.h"
#include "game/creature.h"
#include "game/figure.h"
#include "game/foliage.h"
#include "game/lamps.h"
#include "game/lighting.h"
#include "game/notices.h"
#include "game/shade.h"
#include "game/smooth.h"
#include "game/sprites.h"
#include "raylib.h"
#include "sim/belongings.h"
#include "sim/crowd.h"
#include "sim/sim.h"
#include "world/sightline.h"

// How far things are drawn, in metres.
struct RenderTuning {
  // Far things are drawn while they are big enough on the screen, whatever its size and the angle of view.
  float treePixels = 2.6f;       // a tree less high than this goes over into the canopy painted on the ground
  float treeFar = 6500.f;        // and none are drawn beyond this
  float landPixels = 0.7f;       // how far a coarser mesh of the ground may be off
  float gridPixels = 5.f;        // and how wide its squares may be
  float grassRadius = 110.f;     // single plants: all up to 40 m, then thinning out
  float fieldRadius = 1750.f;    // meadows and crops as a whole, see FoliageRenderer::Card
  float interiorRadius = 60.f;   // furnished rooms and the people in them; beyond, the door is shut
  float goodsRadius = 34.f;      // what lies on the shelves there
  float stallRadius = 110.f;     // and on the stalls
  float tableRadius = 170.f;     // fold-out tables on the market; what lies on them is plain blocks beyond tableNear
  float tableNear = 20.f;
  float doorRadius = 1750.f;
  float smokeRadius = 1750.f;
  float npcRadius = 1000.f;      // a person is a pixel or two there
  float bubbleRadius = 320.f;    // speech bubbles
  float terrainFar = 1750.f;
  float fogNear = 260.f;
  float landFar = 34000.f;       // ground, houses and sea seen over or through the thin air above the haze
};
// Things near and far are drawn one after the other, each with the whole depth buffer to themselves.
constexpr float kNearSceneFar = 2600.f, kFarSceneNear = 2500.f;
constexpr float kStreetsFade = 500.f, kStreetsFar = 850.f;  // from the edge of a town: its paving goes over into the plan of its streets

constexpr float kBoatDraught = -0.34f;  // the keel of a fishing boat afloat, against the water

inline float stallFoot(const World& w, const Building& b) { return w.heightAt(b.x, b.y) - 0.35f; }  // what its counter stands on

class WorldRenderer {
 public:
  bool init(SpriteAtlas* atlas, std::string* err);
  void unload();
  void setLooks(const std::vector<NpcLook>& looks) { figures_.setLooks(looks); }  // one per occupation
  void setWares(const std::vector<std::string>& ids) { wares_ = ids, figures_.setWares(ids); }  // ids of the Economy resources
  void setGuilds(std::vector<std::string> jobIds) { guilds_ = std::move(jobIds); }  // whose emblems the signs show; before setWorld
  void setWorld(const World& w);  // rebuild map texture + terrain chunks
  void rebuildBuildings();        // rebuild the 3D building meshes (after a player-built structure)
  void drawSky(const Camera3D& cam, float timeSec, float dayFactor, float hour);
  // The thing somebody points at, in the building and the room they are in (-1: out of doors, where only stalls count).
  struct ItemView {
    int building = -1;
    belongings::Thing thing;
    Vector3 corner[8]{};  // of a box round it: bit 0 x, bit 1 up, bit 2 z
  };
  bool itemAt(const Ray& ray, const Vector3& eye, float reach, int building, int room, ItemView& out) const;
  void goodsChanged() { goodsAt_ = -1, goodsTime_ = 0; }  // look again at once
  void drawWorld(const Camera3D& cam, Sim& sim, const Crowd& crowd, float timeSec, float dayFactor, bool drawPlayer, Vec2 playerPos);

  Vector3 lightAt(const Vector3& p) const { return lamps_.lightAt(light_, p, inCave_ || (world_ && world_->insideOf(p.x, p.z) >= 0)); }  // after drawWorld
  static void skyColors(float dayFactor, float hour, Color* top, Color* horizon);

  Texture2D mapTex() const { return mapTex_; }
  const std::vector<uint8_t>& mapRgb() const { return mapRgb_; }
  int mapPixels() const { return mapSize_; }
  void adoptPreview(const std::vector<uint8_t>& rgb, int size);  // show a generated map while the editor is open

  // People in a fight, by agent index (-1: the player); set before drawWorld.
  struct FightPose {
    Vector3 hand{};     // where the right hand should be: x ahead, y up, z to the right
    float turn = 0;     // of the shoulders
    float yaw = 0;
    Vector3 grip{};     // set by drawWorld: where the hand really is in the world
    bool drawn = false;
  };
  std::unordered_map<int, FightPose> fighting;
  struct Downed { int agent; Vec2 pos; float yaw; int floor = 0; };
  std::vector<Downed> downed;  // lying on the ground, dead or knocked out

  BeastRenderer beasts;  // wild animals; whoever owns them adds them before drawWorld
  BirdRenderer birds;     // likewise
  CreatureRenderer creatures;  // goblins and their like, with their camps; likewise
  std::vector<Vec2> camps;     // no trees or boulders within kCampRoom of these; set before the first drawWorld
  static constexpr float kCampRoom = 16.f;
  float minuteOfDay = 0;       // with the part of the minute that has gone by, for the boats; set before drawWorld
  std::vector<Vector3> fires;  // open fires, set before drawWorld
  std::vector<wild::Perch> perches;  // tops of the trees and bushes around the camera, from the last drawWorld

  int spritesDrawn = 0, chunksDrawn = 0, treesDrawn = 0, buildingsDrawn = 0, npcsDrawn = 0;
  int woodsDrawn = 0, squaresSeen = 0, goodsDrawn = 0;  // goods: triangles
  RenderTuning tune;
  SmoothScene smooth;

 private:
  static constexpr int kLandLevels = 4;  // each with half the points of the one before along a side
  struct Chunk {
    Mesh mesh[kLandLevels]{};
    float off[kLandLevels] = {};         // how far the ground of a level is from the true one, metres
    float cx = 0, cz = 0, radius = 0, top = 0;
  };
  // How somebody on screen has been moving, to carry their pose from frame to frame.
  struct Motion {
    float x = 0, y = 0, z = 0, yaw = 0, face = 0, stride = 0, speed = 0;
    bool seen = false;
    FigurePose pose;
  };
  void drawSailors(const Sim& sim, const Camera3D& cam, float timeSec);  // aboard the spice ship
  void drawCrews(const Sim& sim, const Camera3D& cam, float timeSec, float night);  // the fishers out at sea
  Vector3 addFighter(FigureRenderer::Person& p, FightPose& f, const Motion& a);
  void animate(Motion& a, FigureRenderer::Person& p, FigureMotion m, float yaw, float dt, bool walking = false);
  void buildDetailTexture();
  bool buildTerrain();
  void buildMapTexture();
  void refreshWoods(const Woodland& woods);    // what has been felled, and what has grown back
  void refreshFarmland(const Farmland& land);  // the fields as they are today
  uint8_t fieldLook(size_t cell) const { return cell < looks_.size() ? looks_[cell] : (uint8_t)FL_none; }
  bool buildBuildings();
  bool buildSpriteMesh();
  struct ZoneMesh {
    Mesh wall{}, roof{};
    Mesh block{};         // the same houses as plain blocks, for the far land
    float cx = 0, cz = 0, radius = 0;
    int count = 0;
    bool earth = false;  // of a street: trodden, not paved
  };
  std::vector<ZoneMesh> zones_;
  std::vector<ZoneMesh> streets_;   // paving of the lanes and squares (in `wall`)
  std::vector<Mesh> near_;          // insides of the buildings around the camera
  std::vector<Mesh> shut_;          // doors too far off to see in through
  std::vector<std::pair<int, bool>> nearLit_;  // the houses in near_, and whether the hearth burns there
  Vector3 nearAt_{1e9f, 0, 0};      // camera position near_ was built for
  void buildStreets();
  struct Goods {                    // the things in a building, or on a stall
    std::vector<Mesh> mesh;
    uint64_t look = 0;              // Inside::look when it was made
    bool upper = false;
  };
  std::unordered_map<int, Goods> goods_;
  std::vector<belongings::Inside> insides_;  // of the buildings around the camera, the nearest first
  std::vector<std::string> wares_;
  int32_t goodsAt_ = -1;
  double goodsTime_ = 0;
  Vec2 goodsFrom_{1e9f, 0};
  struct TableView {                // a fold-out table on the market
    Goods wares;
    Mesh wood{};                    // with its cloth
    Building frame;
    float ground = 0;
    Color cloth{};
    belongings::Inside in;
    bool rough = false, built = false;
  };
  std::unordered_map<int, TableView> tables_;  // by the agent who sells there
  void refreshTables(const Sim& sim, const Vector3& cam, bool look);
  static void drop(TableView& t);
  void refreshGoods(const Sim& sim, const Vector3& cam);
  void clearGoods();
  struct Plan {                     // the streets of a place, for the distance
    Mesh sheet{};
    Texture2D tex{};
    float cx = 0, cz = 0, radius = 0;
  };
  std::vector<Plan> plans_;
  const World* plansOf_ = nullptr;
  size_t planLanes_ = 0;
  void drawPlans();
  void dropPlans();
  Color paveMean_{}, earthMean_{};  // what the pavings look like when their stones are too small to see
  float roofMean_ = 0.7f;
  std::vector<uint8_t> stores_;     // Sim::storeLevels, looked up now and then
  int32_t storesAt_ = -1;
  void refreshStores(const Sim& sim, const Vector3& cam);  // goods come and go: the insides around the camera are built anew
  void buildNear(const Sim& sim, const Vector3& cam);
  Mesh spriteMesh_{};
  Material spriteMat_{}, wallMat_{}, roofMat_{}, paveMat_{}, earthMat_{}, planMat_{};
  Texture2D roofTex_{}, paveTex_{}, earthTex_{};
  static constexpr int kMaxSpriteQuads = 12000;  // 48 000 verts, still under the 16-bit index limit
  SpriteAtlas* atlas_ = nullptr;
  std::vector<std::string> guilds_;
  const World* world_ = nullptr;
  std::vector<Chunk> chunks_;
  std::vector<uint8_t> mapRgb_;
  int mapSize_ = 0;
  Texture2D mapTex_{}, groundTex_{}, splatTex_{}, detailTex_{}, canopyTex_{};
  Mesh waterMesh_{};
  LitShader mouthShader_;           // the terrain, with the mouths of caves cut out
  CaveRenderer caves_;
  bool inCave_ = false;
  LitShader terrainShader_, waterShader_, wallShader_, planShader_, spriteShader_, depthShader_;
  Shader skyShader_{};
  Material terrainMat_{}, waterMat_{};
  int wTopSky_ = -1;
  ShadowMaps shadows_;
  FigureRenderer figures_;
  FoliageRenderer foliage_;
  Lamps lamps_;
  Notices notices_;
  SceneLight light_;                // of the frame being drawn
  struct Planted { Plant kind; float x, y, z, height, tint; uint64_t key; };
  struct Patch {                    // the plants on a square of ground
    std::vector<Planted> plants;
    float low = 0, high = 0;        // from the lowest root to the highest top
    void add(const Planted& t);
  };
  using PatchMap = std::unordered_map<int64_t, Patch>;
  PatchMap trees_, tufts_;          // around the camera: trees, bushes and boulders; grass, corn and stones
  void plantTrees(Patch& out, int px, int py) const;
  void plantTufts(Patch& out, int px, int py) const;
  std::unordered_map<int64_t, FoliageRenderer::Field> fields_;  // the same ground from afar, by square
  FoliageRenderer::Field sowField(int px, int py) const;
  // What is in sight, and how big a metre is on the screen a metre away.
  Sightline sight_;
  LandShade shade_;
  float pixels_ = 1000;
  // The woods beyond the single trees: squares of kGrove x kGrove patches, sown when they come into sight.
  static constexpr int kGrove = 2;
  std::unordered_map<int64_t, FoliageRenderer::Field> groves_;
  size_t groveHouses_ = 0;      // buildings that stood when they were sown
  std::vector<int64_t> growGroves(const Vector3& cam, float reach, ThreadPool& pool);  // the ones in sight, all around
  void clearGroves();
  static Planted gardenTree(const World& w, const Vec2& at);
  std::vector<uint8_t> looks_;  // of the fields, as they are drawn (FieldLook per cell)
  const Woodland* woods_ = nullptr;
  int woodsSeen_ = 0;           // Woodland::version() when trees_, groves_ and canopyTex_ were last brought up to date
  int looksVersion_ = -1;
  void growFields(const Vector3& cam);
  void clearFields();
  std::vector<int> smoky_;          // buildings with a smoking chimney
  std::unordered_map<uint32_t, Motion> motion_;
  Motion playerMotion_;
  float lastTime_ = 0;
  int idxSmoke_[2] = {-1, -1};
  int idxBubbleMug_ = -1, idxBubble_ = -1, idxBubbleDots_[3] = {-1, -1, -1};
  bool spriteCapWarned_ = false;
  bool ready_ = false;
};
