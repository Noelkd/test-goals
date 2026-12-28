#pragma once
// Draws the caves near the camera: rock walls made from Cave::hollow, boulders around the mouth, dripstone, and
// glowing mushrooms, the only light in there besides the lantern the player carries.
#include <unordered_map>
#include <vector>

#include "game/lamps.h"
#include "game/lighting.h"
#include "raylib.h"
#include "world/world.h"

class CaveRenderer {
 public:
  static constexpr int kMouths = 4;         // holes in the hillside that the terrain shader cuts at once
  static constexpr float kReach = 900.f;    // metres from which a mouth is open to be looked into

  bool init(std::string* err);
  void unload();
  void setWorld(const World& w);
  void update(const Vector3& cam);          // makes what has come near, forgets what is far
  void light(Lamps& lamps, const Vector3& cam) const;  // the mushrooms, between Lamps::update and Lamps::finish
  void draw(const SceneLight& s, const Vector3& cam) const;
  void setMouths(const LitShader& terrain, const Vector3& cam) const;
  bool mouthWithin(float x, float z, float radius) const;  // an open one

  static Vector3 dark() { return {0.050f, 0.056f, 0.072f}; }  // what one can see of the walls without any light

 private:
  struct Glow { Vector3 at; float size; Color tint; };
  struct Built {
    Mesh rock{};
    std::vector<Glow> glows;
  };
  void build(const Cave& c, Built& out) const;
  const World* world_ = nullptr;
  std::unordered_map<int, Built> built_;
  LitShader shader_;
  Material mat_{};
};
