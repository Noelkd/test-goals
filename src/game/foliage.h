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

enum Plant { PL_oak = 0, PL_pine, PL_birch, PL_dead, PL_bush, PL_rock, PL_grass, PL_corn, PL_green_corn, PL_COUNT };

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

  // Crops and meadows seen from afar: upright cards a few metres wide, sown once for a square of ground. They grow
  // where the single plants of add() thin out, so the two never leave a gap.
  struct Card { float x, y, z, height, ax, az, tint, kind; };  // from the field's origin; half the width along the ground; Card::kindOf()
  static float kindOf(Plant p, float random) { return (p == PL_corn ? 1.f : (p == PL_green_corn ? 2.f : 0.f)) + 0.98f * random; }
  struct Field {
    unsigned int vao = 0, vbo = 0;
    int count = 0;
    Vector3 origin{};
    float low = 0, high = 0;  // heights in the world
  };
  static Field sow(const std::vector<Card>& cards, const Vector3& origin);
  static void clear(Field& f);
  void drawFields(const SceneLight& s, const std::vector<const Field*>& fields, float reach);

 private:
  static constexpr int kVariants = 3;
  static constexpr float kNear = 200.f, kBlend = 25.f;  // full detail within this distance, then a dissolve into the simple shape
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
  LitShader lit_, depth_, field_;
  int fieldAt_ = -1, fieldReach_ = -1;
  Vector3 cam_{};
};
