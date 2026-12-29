#pragma once
// Low-poly 3D animals, modelled, painted and animated in code like the people in game/figure.h.
//
// Model space: x forward, y up, z to the animal's right, hooves at y = 0. Each species is one mesh for the male
// and one for the female, skinned to the same 17 bones and posed every frame from what the animal is doing.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/lighting.h"
#include "raylib.h"
#include "wild/wildlife.h"

enum BeastBone {
  BB_rump = 0, BB_chest, BB_neck, BB_head, BB_tail,
  BB_foreR, BB_kneeR, BB_hoofR, BB_foreL, BB_kneeL, BB_hoofL,        // front legs
  BB_thighR, BB_hockR, BB_pawR, BB_thighL, BB_hockL, BB_pawL,        // hind legs
  BB_COUNT
};

struct BeastPose {
  // radians. pitch lifts the nose, or swings a leg forward; yaw turns to the right; roll leans to the right
  struct Joint { float pitch = 0, yaw = 0, roll = 0; } j[BB_COUNT];
  float lift = 0, shift = 0;  // of the whole body, in shoulder heights
  bool grounded = true;       // the lowest foot touches the ground

  void blendTo(const BeastPose& to, float k);
};

BeastPose poseFor(const wild::Animal& a, float time);

class BeastRenderer {
 public:
  bool init(std::string* err);
  void unload();
  // Forgets the animals of the last frame. dt carries their poses over from it.
  void begin(const Vector3& cam, const Vector3& forward, float time, float dt);
  void add(const wild::Animal& a, const World& w, const float* floor = nullptr);  // floor: the level it stands on indoors
  void drawShadow(const SceneLight& s, int cascade);
  void draw(const SceneLight& s);
  int drawn() const { return (int)queue_.size(); }

  float radius = 600.f;  // metres at which animals are drawn

 private:
  struct Queued {
    Matrix bones[BB_COUNT];
    const Mesh* mesh = nullptr;
    float tint = 1, distance = 0;
    bool visible = true;
  };
  struct Memory { BeastPose pose; float slope = 0; bool fresh = true, seen = false; };
  void drawList(LitShader& sh, bool shadow);

  static constexpr int kLooks = 4;               // coats of a cat, dog or mouse; the others have two, female and male
  Mesh meshes_[wild::SP_ALL][kLooks] = {};
  Texture2D tex_{};
  Material mat_{};
  LitShader lit_, depth_;
  int bonesLoc_[2] = {-1, -1}, tintLoc_ = -1;
  std::vector<Queued> queue_;
  std::unordered_map<uint32_t, Memory> memory_;
  Vector3 cam_{}, fwd_{1, 0, 0};
  float time_ = 0, dt_ = 0;
};
