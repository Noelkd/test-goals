#pragma once
// Sunlight, sky light, fog and shadow maps shared by everything drawn in the world.
//
// The shaders work with positions relative to the camera: the island is 38 km wide, and a float that far from
// the origin is too coarse for small details.
#include <string>

#include "raylib.h"

constexpr int kShadowCascades = 2;

struct SceneLight {
  Vector3 cam{};
  Matrix viewProj{};               // camera-relative world to clip space
  Matrix shadowProj[kShadowCascades]{};
  Vector3 sunDir{0, 1, 0};         // towards the sun, or the moon at night
  Vector3 sun{}, sky{}, ground{};  // direct light, and ambient light from above and below
  Vector3 fog{};
  float fogNear = 0, fogFar = 1;
  Vector3 inside{};                // least light indoors: fire and candles
  float night = 0;                 // 0 day .. 1 night: windows are lit
  float time = 0;

  static SceneLight forHour(float hour, float dayFactor);
};

// A shader that includes the common lighting code, with the locations of the shared uniforms.
struct LitShader {
  Shader sh{};
  int vp = -1, cam = -1, sunDir = -1, sun = -1, sky = -1, ground = -1, fog = -1, fogRange = -1, inside = -1, night = -1, time = -1, shadow = -1;

  // `vs` and `fs` are the parts after the common code; an empty `fs` makes a depth-only shader.
  bool load(const std::string& vs, const std::string& fs);
  void unload();
  // Sets the shared uniforms. `cascade` >= 0 draws from the sun's side into that shadow map.
  void use(const SceneLight& s, int cascade = -1, bool indoors = false) const;
  int loc(const char* name) const { return GetShaderLocation(sh, name); }
};

class ShadowMaps {
 public:
  bool init(int size = 2048);
  void unload();
  bool ready() const { return fbo_[0] != 0; }
  void aim(SceneLight& s) const;         // fits the cascades around the camera
  void begin(int cascade) const;         // bind for drawing
  void end(int screenW, int screenH) const;
  void bindTextures() const;             // to the slots the lit shaders read
  static float radius(int cascade) { return cascade == 0 ? 28.f : 170.f; }

 private:
  unsigned int fbo_[kShadowCascades] = {}, tex_[kShadowCascades] = {};
  int size_ = 0;
};
