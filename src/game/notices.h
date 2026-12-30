#pragma once
// The signposts by the roads and the boards on building sites: their wood, and the writing on those close by.
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "game/sprites.h"
#include "raylib.h"
#include "sim/sim.h"

class Notices {
 public:
  void init(const SpriteAtlas* atlas, const Shader& shader);  // the shader of the walls
  void clear();                                               // of the world before
  void unload();
  void refresh(const Sim& sim, const Vector3& cam);           // before the frame is drawn
  void drawShadow(const Material& depth) const { drawWood(depth); }
  void draw(const Material& walls);

 private:
  struct Notice {
    Vec2 at;
    Mesh wood{}, face{};
    Texture2D tex{};
    Planning::Board board;  // of a building site: what it said when it was painted
    bool seen = false;
  };
  void drawWood(const Material& m) const;
  void write(Notice& n, Image& im, Mesh face);
  static void wipe(Notice& n);
  static void drop(Notice& n);
  std::unordered_map<int, Notice> all_;  // signposts by their place in World::signposts, building sites by -1 - building
  const SpriteAtlas* atlas_ = nullptr;
  Material mat_{};
  double next_ = 0;
};
