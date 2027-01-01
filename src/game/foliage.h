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

enum Plant { PL_oak = 0, PL_pine, PL_birch, PL_dead, PL_bush, PL_rock, PL_grass, PL_corn, PL_green_corn, PL_stump, PL_COUNT };  // stump: of a felled tree, seen from near by only

class FoliageRenderer {
 public:
  static constexpr int kVariants = 3;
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

  // Woods seen from afar: a tree is one picture that faces the camera, taken from three heights at start-up. They are
  // sown once for a square of ground like the cards of a field, and take over from add() at kFlat. Each is drawn as
  // long as it is big enough on the screen: up to `perMetre` metres away for each metre of its height.
#ifdef TEST_GOALS_MOBILE
  static constexpr float kFlat = 130.f, kFlatBlend = 30.f;
#else
  static constexpr float kFlat = 420.f, kFlatBlend = 60.f;
#endif
  static Card treeCard(Plant p, const Vector3& at, float height, float tint, uint32_t variant) {  // `at` from the field's origin
    return {at.x, at.y, at.z, height, (float)(variant % 997) / 997.f, 0, tint, (float)(p * kVariants + (int)(variant % kVariants))};
  }
  void drawWoods(const SceneLight& s, const std::vector<const Field*>& woods, float perMetre);

 private:
  // full detail within kNear, then a dissolve into the simple shape
#ifdef TEST_GOALS_MOBILE
  static constexpr float kNear = 40.f, kBlend = 12.f;
#else
  static constexpr float kNear = 200.f, kBlend = 25.f;
#endif
  struct Instance { float x, y, z, scale, c, s, tint, sway; };
  struct Shape {
    Mesh mesh{};
    std::vector<Instance> at[3];  // within the first shadow map, within the second, further off
    unsigned int vbo = 0;
    int room = 0, count[3] = {};
  };
  void drawAll(int parts, bool shadow);
  std::vector<Shape> shapes_;     // [plant * kVariants + variant] near, then the same again for far
  bool paintPictures(std::string* err);
  Texture2D tex_{}, pictures_{};
  LitShader lit_, depth_, field_, wood_;
  int fieldAt_ = -1, fieldReach_ = -1, woodAt_ = -1, woodPer_ = -1;
  Vector3 cam_{};
};
