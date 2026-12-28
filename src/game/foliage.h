#pragma once
// Trees, bushes, rocks, grass and standing corn: low-poly meshes with leaves cut out of a painted texture,
// all built in code and drawn with instancing.
#include <cstdint>
#include <string>
#include <vector>

#include "game/lighting.h"
#include "raylib.h"

// Uploads an atlas of power-of-two tiles with mipmaps that never mix two tiles, and frees the image.
Texture2D loadTiledTexture(Image& im, bool cutout);

enum Plant { PL_oak = 0, PL_pine, PL_birch, PL_dead, PL_bush, PL_rock, PL_grass, PL_corn, PL_COUNT };

class FoliageRenderer {
 public:
  bool init(std::string* err);
  void unload();

  void begin(const Vector3& cam);
  // `height` in metres; `variant` picks one of a few shapes, `tint` darkens or lightens.
  void add(Plant p, const Vector3& base, float height, float yaw, float tint, uint32_t variant);
  void upload();  // after the last add
  void drawShadow(const SceneLight& s, int cascade);
  void draw(const SceneLight& s);

 private:
  static constexpr int kVariants = 3;
  static constexpr float kNear = 200.f;  // full detail within this distance
  struct Instance { float x, y, z, scale, c, s, tint, sway; };
  struct Shape {
    Mesh mesh{};
    std::vector<Instance> at[3];  // within the first shadow map, within the second, further off
    unsigned int vbo = 0;
    int room = 0, count[3] = {};
  };
  void drawAll(int parts, bool shadow);
  std::vector<Shape> shapes_;     // [plant * kVariants + variant] near, then the same again for far
  Texture2D tex_{};
  LitShader lit_, depth_;
  Vector3 cam_{};
};
