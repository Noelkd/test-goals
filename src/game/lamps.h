#pragma once
// Everything that burns: street lanterns, candles, hearths, forges, and the lights people carry.
//
// The nearest lamps light each surface properly (SceneLight::lampPos). The light of all the others, and what
// falls out of windows, is drawn into the glow map, a small picture of the ground around the camera.
// Which houses have a light on follows from who is at home and awake; street lanterns are lit by lamplighters.
#include <vector>

#include "game/lighting.h"
#include "raylib.h"
#include "sim/crowd.h"
#include "sim/sim.h"

enum class LampKind : uint8_t { Candle, Hanging, Hearth, Forge };

// A light inside a building, in the building's frame; y is above the floor of its room.
struct RoomLamp {
  LampKind kind = LampKind::Candle;
  int room = 0;
  float u = 0, v = 0, y = 1;
  bool always = false;  // the candles on an altar are never put out
};
std::vector<RoomLamp> lampsInside(const Building& b);
// From outside nobody sees the upper rooms: they are drawn and lit only for somebody who is in the building or about to be.
bool upstairsShown(const Building& b, const Vector3& cam);

class Lamps {
 public:
  static constexpr float kLanternHeight = 2.72f;  // of the flame above the foot of the post

  bool init(std::string* err);
  void unload();
  void setWorld(const World& w);
  // Numbers by which wall vertices name what they belong to; the shader looks up how brightly it is lit.
  static int buildingTag(int building, int floor = 0) { return building * 2 + floor + 1; }
  int lanternTag(int settlement, int lantern) const { return firstLantern_[(size_t)settlement] + lantern; }

  // Each frame: update, then carry for every light in somebody's hand, then finish before anything is drawn.
  void update(const Sim& sim, const Crowd& crowd, const Vector3& cam, int camBuilding, int camFloor, const SceneLight& s, float dt);
  void carry(const Vector3& flame);
  void torch(const Vector3& at);    // the lantern of whoever explores a cave
  void glow(const Vector3& at, const Vector3& col, float reach);  // a light in a cave without a flame
  void finish(SceneLight& s, const Vector3& forward);
  void bindTextures() const;
  void draw(const SceneLight& s, const Vector3& right, const Vector3& up);  // flames and the haze round them
  Vector3 lightAt(const SceneLight& s, const Vector3& p, bool indoors) const;  // for things drawn without a lit shader

 private:
  struct Lamp {
    Vector3 pos, col;
    float reach = 8;
    int building = -1;
    Vector4 room{};
    Vector4 at{};
    float rank = 0;    // distance from the camera, less for the floor it is on
  };
  struct Flame {
    Vector3 pos, col;
    float w = 1, h = 1;
    float kind = 0;    // 0 haze, 1 flame
    float seed = 0;
  };
  Lamp underground(const Vector3& at, const Vector3& col, float reach) const;
  float flicker(float seed, float depth) const;
  void splat(const Lamp& l, float share);

  std::vector<float> lit_;          // by tag: 0 out .. 1 burning
  std::vector<char> body_;          // agents who are bodies
  std::vector<int32_t> lastUp_;     // when somebody was last up, by tag less one
  std::vector<int> firstLantern_;
  int32_t minute_ = -1;
  const World* world_ = nullptr;
  std::vector<Lamp> out_, in_;
  std::vector<Flame> flames_;
  std::vector<float> glow_;         // kGlowSize squared, rgba
  std::vector<unsigned char> litPixels_;
  Vector3 cam_{};
  Vector2 glowMid_{};
  float time_ = 0, dark_ = 0;
  Texture2D litTex_{}, glowTex_{};
  Mesh mesh_{};
  Material mat_{};
  LitShader shader_;
};
