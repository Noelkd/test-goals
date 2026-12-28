#pragma once
// 3D sprite renderer: heightmap terrain chunks, water, sky gradient, day/night light,
// and a single batched billboard pass for buildings, trees, NPCs and the player sprite.
#include <array>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/sprites.h"
#include "raylib.h"
#include "sim/crowd.h"
#include "sim/sim.h"

struct RenderTuning {
  float treeRadius = 300.f;      // individual tree sprites within this distance (metres)
  float buildingRadius = 1000.f;
  float npcRadius = 190.f;
  float terrainFar = 1750.f;
  float fov = 68.f;
};

class WorldRenderer {
 public:
  bool init(SpriteAtlas* atlas, std::string* err);
  void unload();
  void setWorld(const World& w, const Jobs* jobs = nullptr);  // rebuild map texture + terrain chunks
  void rebuildBuildings();        // rebuild the 3D building meshes (after a player-built structure)
  void drawSky(int screenW, int screenH, float dayFactor, float hour);
  void drawWorld(const Camera3D& cam, const Sim& sim, const Crowd& crowd, float timeSec, float dayFactor, bool drawPlayerSprite, Vec2 playerPos);

  static void skyColors(float dayFactor, float hour, Color* top, Color* horizon);
  static Color fogColorFor(float dayFactor, float hour);
  static void lightFor(float dayFactor, float hour, float* mul3);

  Texture2D mapTex() const { return mapTex_; }
  const std::vector<uint8_t>& mapRgb() const { return mapRgb_; }
  int mapPixels() const { return mapSize_; }
  void adoptPreview(const std::vector<uint8_t>& rgb, int size);  // show a generated map while the editor is open

  int spritesDrawn = 0, chunksDrawn = 0, treesDrawn = 0, buildingsDrawn = 0, npcsDrawn = 0;
  RenderTuning tune;

 private:
  struct Chunk {
    Mesh mesh{};
    float cx = 0, cz = 0, radius = 0;
  };
  bool buildTerrain();
  void buildMapTexture();
  bool buildBuildings();
  bool buildSpriteMesh();
  struct ZoneMesh {
    Mesh wall{}, roof{};
    float cx = 0, cz = 0, radius = 0;
    int count = 0;
  };
  std::vector<ZoneMesh> zones_;
  std::vector<ZoneMesh> streets_;   // paving of the lanes and squares (in `wall`)
  std::vector<Mesh> near_;          // insides of the buildings around the camera, and shut doors further off
  Vector3 nearAt_{1e9f, 0, 0};      // camera position near_ was built for
  void buildStreets();
  void buildNear(const Vector3& cam);
  Mesh spriteMesh_{};
  Material spriteMat_{}, wallMat_{}, roofMat_{}, paveMat_{};
  Texture2D roofTex_{}, paveTex_{};
  static constexpr int kMaxSpriteQuads = 12000;  // 48 000 verts, still under the 16-bit index limit
  const char* terrainVS_ = nullptr;
  const char* terrainFS_ = nullptr;
  SpriteAtlas* atlas_ = nullptr;
  const World* world_ = nullptr;
  std::vector<Chunk> chunks_;
  std::vector<uint8_t> mapRgb_;
  int mapSize_ = 0;
  Texture2D mapTex_{}, groundTex_{}, detailTex_{};
  Mesh waterMesh_{};
  Shader terrainShader_{}, waterShader_{}, spriteShader_{};
  Material terrainMat_{}, waterMat_{};
  int tVP_ = -1, tFogCol_ = -1, tFogRange_ = -1, tLight_ = -1, tCam_ = -1, tDetail_ = -1;
  int wVP_ = -1, wFogCol_ = -1, wFogRange_ = -1, wLight_ = -1, wCam_ = -1, wTime_ = -1, wDetail_ = -1;
  int sVP_ = -1, sFogCol_ = -1, sFogRange_ = -1, sLight_ = -1, sCam_ = -1, sTex_ = -1;
  std::unordered_map<std::string, int> spriteIndex_;
  std::vector<int> npcSprite_;                    // idle sprite per job index (sized from jobs.count())
  int idxOak_ = -1, idxPine_ = -1, idxBirch_ = -1, idxDead_ = -1, idxBush_ = -1, idxPlayer_ = -1;
  int idxSmoke_[2] = {-1, -1};
  int idxBubble_ = -1, idxBubbleDots_[3] = {-1, -1, -1};
  std::vector<std::array<int, 2>> workSprite_;    // animated work frames per job (0/1), -1 = none
  bool spriteCapWarned_ = false;
  bool ready_ = false;
};
