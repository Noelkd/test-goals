#pragma once
// Procedural sprite atlas: smoke, speech bubbles and other billboards, and the painted walls of the 3D
// buildings, drawn in code at start-up (no art assets needed).
#include <string>
#include <unordered_map>
#include <vector>

#include "raylib.h"

struct SpriteInfo {
  Rectangle uv;      // region inside the atlas texture, pixels
  float w = 0, h = 0;  // art size in atlas pixels (after trimming transparent border)
  float aspect = 1;    // w / h
};

class SpriteAtlas {
 public:
  bool build();
  bool buildFacades();  // 8x4 grid of facade and flat-colour tiles for the 3D buildings, and the shop signs below it
  void unload();
  int find(const std::string& name) const;  // -1 when missing
  const SpriteInfo& info(int idx) const { return infos_[(size_t)idx]; }
  const std::vector<std::string>& names() const { return names_; }
  Rectangle tileUv(const std::string& name) const;  // normalised uv rect of a facade tile
  Rectangle signUv(int sign) const;                 // the same for the picture on a sign (world/signs.h)

  Texture2D tex{};
  Texture2D facadeTex{};
  int cols = 8, rows = 9, slotW = 96, slotH = 128;
  int tile = 256, tileCols = 8, tileRows = 4, signTile = 128;

 private:
  std::vector<SpriteInfo> infos_;
  std::vector<std::string> names_;
  std::unordered_map<std::string, int> byName_;
};
