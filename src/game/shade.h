#pragma once
// The shade that mountains throw over the land, and that of drifting clouds, for everything in sight.
//
// The shadow maps end 170 m from the camera. Beyond, and on top of them, a map of the land around the camera holds
// for each place the height up to which it lies in the shade. It is swept away from the sun, a part per frame, and
// the new map is faded in over the old one, so that the shade creeps instead of jumping.
#include <vector>

#include "game/lighting.h"
#include "raylib.h"
#include "world/world.h"

class LandShade {
 public:
  bool init();
  void unload();
  void setWorld(const World& w);
  // Goes on with the map and tells the light where to look; before anything is drawn.
  void update(SceneLight& s);
  void bindTextures() const;

 private:
  static constexpr int kSize = 512;       // of the map, in texels
  static constexpr int kCells = 2;        // a texel is this many cells wide
  static constexpr int kRowsPerFrame = 128;
  struct Job {
    int x = 0, y = 0;                     // the first cell of the map
    Vector3 sun{};
    int row = 0;                          // rows that are done
  };
  void start(const SceneLight& s);
  void sweep(int rows);
  void finish();

  const World* world_ = nullptr;
  Texture2D tex_[2]{}, clouds_{};
  Vector2 origin_[2]{};                   // of the two maps, metres
  int newer_ = 1;
  Job job_;
  bool busy_ = false, valid_ = false;
  float fade_ = 1, lastTime_ = 0;
  Vector3 doneSun_{};
  std::vector<float> ground_, shade_;     // of the job
};
