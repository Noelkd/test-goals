#pragma once
// Sunlight, sky light, fog and shadow maps shared by everything drawn in the world.
//
// The shaders work with positions relative to the camera: the island is 38 km wide, and a float that far from
// the origin is too coarse for small details.
#include <string>

#include "raylib.h"

constexpr int kShadowCascades = 2;
constexpr int kLamps = 16;           // lamps that light each surface properly, outdoors and again indoors
constexpr float kGlowSpan = 256.f;   // metres covered by the glow map, which holds the light of all the others
constexpr int kGlowSize = 128;
constexpr int kLitSlot = 10, kGlowSlot = 11;  // texture slots
constexpr int kShadeSlot = 5, kCloudSlot = 8;   // game/shade.h: 5 and 6 are the shade of the mountains

struct SceneLight {
  Vector3 cam{};
  Matrix viewProj{};               // camera-relative world to clip space
  Matrix shadowProj[kShadowCascades]{};
  Vector3 sunDir{0, 1, 0};         // towards the sun, or the moon at night
  Vector3 sun{}, sky{}, ground{};  // direct light, and ambient light from above and below
  Vector3 fog{};
  float fogNear = 0, fogFar = 1;
  Vector3 inside{};                // what daylight or moonlight there is indoors
  Vector3 dusk{};                  // the colour of the sky around a low sun
  Vector3 mist{};                  // strength, level of the ground, height
  // Lamps: the first kLamps are outdoors, the others indoors. `lampRoom` keeps those in their room: cosine and
  // sine of the building's turn, half its width and depth, with the middle, the floor and the ceiling in `lampAt`.
  Vector4 lampPos[2 * kLamps]{};   // position from the camera, and reach
  Vector3 lampCol[2 * kLamps]{};
  Vector4 lampRoom[2 * kLamps]{};
  Vector4 lampAt[2 * kLamps]{};
  int lampCount[2]{};
  Vector2 glowAt{};                // middle of the glow map from the camera
  // The shade of mountains and clouds (game/shade.h).
  Vector4 shadeAt{};               // where the camera is on the older and on the newer shade map
  Vector4 shadeBy{};               // map widths per metre, share of the newer map, strength of the clouds, sky widths per metre
  Vector2 cloudAt{};               // where the camera is on the picture of the clouds
  float night = 0;                 // 0 day .. 1 night: windows are lit
  float time = 0;

  static SceneLight forHour(float hour, float dayFactor);
};

// How much haze a line of sight between two heights goes through, against one that stays near the sea; as in the shaders.
float airThickness(float from, float to);

// A shader that includes the common lighting code, with the locations of the shared uniforms.
struct LitShader {
  Shader sh{};
  int vp = -1, cam = -1, sunDir = -1, sun = -1, sky = -1, ground = -1, fog = -1, fogRange = -1, inside = -1, night = -1, time = -1, shadow = -1;
  int dusk = -1, mist = -1, lampPos = -1, lampCol = -1, lampRoom = -1, lampAt = -1, lampCount = -1, glowAt = -1, shadeAt = -1, shadeBy = -1, cloudAt = -1;

  // `vs` and `fs` are the parts after the common code; an empty `fs` makes a depth-only shader.
  bool load(const std::string& vs, const std::string& fs);
  void unload();
  // Sets the shared uniforms. `cascade` >= 0 draws from the sun's side into that shadow map.
  void use(const SceneLight& s, int cascade = -1, bool indoors = false) const;
  int loc(const char* name) const { return GetShaderLocation(sh, name); }
};

class ShadowMaps {
 public:
#ifdef TEST_GOALS_MOBILE
  bool init(int size = 1024);
#else
  bool init(int size = 2048);
#endif
  void unload();
  bool ready() const { return fbo_[0] != 0; }
  void aim(SceneLight& s) const;         // fits the cascades around the camera
  void begin(int cascade) const;         // bind for drawing
  void end(int screenW, int screenH) const;
  void bindTextures() const;             // to the slots the lit shaders read
#ifdef TEST_GOALS_MOBILE
  static float radius(int cascade) { return cascade == 0 ? 20.f : 80.f; }
#else
  static float radius(int cascade) { return cascade == 0 ? 28.f : 170.f; }
#endif

 private:
  unsigned int fbo_[kShadowCascades] = {}, tex_[kShadowCascades] = {};
  int size_ = 0;
};
