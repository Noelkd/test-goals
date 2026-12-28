#pragma once
// Low-poly birds for wild/birds.h, made in code. Each kind has two meshes, one with folded wings and one in flight.
#include <vector>

#include "game/lighting.h"
#include "raylib.h"
#include "wild/birds.h"

enum BirdBone { BD_body = 0, BD_head, BD_tail, BD_wingR, BD_tipR, BD_wingL, BD_tipL, BD_legs, BD_COUNT };

class BirdRenderer {
 public:
  bool init(std::string* err);
  void unload();
  void begin(const Vector3& cam, const Vector3& forward, float time);
  void add(const wild::Bird& b);
  void drawShadow(const SceneLight& s, int cascade);
  void draw(const SceneLight& s);
  int drawn() const { return (int)queue_.size(); }

 private:
  struct Queued {
    Matrix bones[BD_COUNT];
    const Mesh* mesh = nullptr;
    float tint = 1, distance = 0;
    bool visible = true;
  };
  void drawList(LitShader& sh, bool shadow);

  Mesh meshes_[wild::BI_COUNT][2] = {};  // [1]: in flight
  Texture2D tex_{};
  Material mat_{};
  LitShader lit_, depth_;
  int bonesLoc_[2] = {-1, -1}, tintLoc_ = -1;
  std::vector<Queued> queue_;
  Vector3 cam_{}, fwd_{1, 0, 0};
  float time_ = 0;
};
