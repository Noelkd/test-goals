#pragma once
// Low-poly goblins, orcs, dwarves, werewolves, vampires and treants, and the camps they live in. (Unicorns are drawn
// with the animals, game/beast.h.)
//
// A creature is a mesh of its own on the skeleton of the people in game/figure.h, in the same model space, so it walks,
// works and fights with their poses. Every vertex carries its colour, as with the animals.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/figure.h"
#include "game/lighting.h"
#include "myth/realm.h"
#include "raylib.h"

enum class CampProp : uint8_t { Hearth = 0, HideTent, WarTent, Totem, Hold, Anvil, Stump, Stone,
  Boat, BoatSailing, BoatKeelUp, Floats, NetRack, FishRack, Weir,  // of the fishers, see game/fishing_view.cpp
  FirePit, FirePitLaid, Flames, Pot, CanvasTent, CanvasDown, CampRoll, RopeLine, Stake,  // of adventurers, see game/camp_view.cpp
  Outcrop, OutcropGold, OreHeap, Cart, CartLoad, CartSacks, GoldBar, Plough,  // of those who dig for gold, see game/gold_view.cpp; and a plough with its yoke, see game/horse_view.cpp
  Ship, ShipSailing, Cargo, COUNT };                          // the spice ship, moored and under sail, and what she unloads

class CreatureRenderer {
 public:
  struct Creature {
    uint32_t id = 0;            // remembers its pose from frame to frame
    uint8_t race = 0;           // myth::Race, but no unicorn
    bool chief = false, woman = false;
    uint32_t seed = 0;
    Vector3 pos{};              // of the feet
    float yaw = 0;
    FigureAct act = FigureAct::Stand;
    bool sitting = false;
    float down = 0;             // 0 upright .. 1 flat on the back
    bool fighting = false;
    Vector3 hand{};             // then the right hand is here: model space, x ahead
    float turn = 0;             // and the shoulders go round with it
  };

  bool init(std::string* err);
  void unload();
  void begin(const Vector3& cam, const Vector3& forward, float time, float dt);
  // Returns whether it is drawn, and then where the grip of the right hand is.
  bool add(const Creature& c, Vector3* grip);
  void prop(CampProp what, const Vector3& pos, float yaw, float scale = 1.f, float reach = 0.f);  // reach: metres, if further than radius
  void span(CampProp what, const Vector3& from, const Vector3& to);  // something one metre long, along x, drawn out from one point to another
  void drawShadow(const SceneLight& s, int cascade);
  void draw(const SceneLight& s);
  static float scaleOf(uint8_t race, uint32_t seed);

  float radius = 700.f;         // metres at which they are drawn

 private:
  struct Queued {
    Matrix bones[FB_COUNT];
    const Mesh* mesh = nullptr;
    float tint = 1, distance = 0;
    int boneCount = FB_COUNT;
    bool visible = true;
  };
  struct Memory { FigurePose pose; float x = 0, z = 0, yaw = 0, stride = 0, speed = 0; bool fresh = true, seen = false; };
  void drawList(LitShader& sh, bool shadow);

  static constexpr int kLooks = 3;  // two of the common sort, and the chief
  Mesh meshes_[myth::RC_COUNT][kLooks] = {};
  Mesh props_[(int)CampProp::COUNT] = {};
  Texture2D tex_{};
  Material mat_{};
  LitShader lit_, depth_;
  int bonesLoc_[2] = {-1, -1}, tintLoc_ = -1;
  std::vector<Queued> queue_;
  std::unordered_map<uint32_t, Memory> memory_;
  Vector3 cam_{}, fwd_{1, 0, 0};
  float time_ = 0, dt_ = 0;
};
