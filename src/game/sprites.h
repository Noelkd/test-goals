#pragma once
// Procedural pixel-art sprite atlas: every tree, building, ship and villager is drawn in code
// at start-up (no art assets needed) and packed into one texture for batched billboard drawing.
#include <string>
#include <unordered_map>
#include <vector>

#include "raylib.h"

struct SpriteInfo {
  Rectangle uv;      // region inside the atlas texture, pixels
  float w = 0, h = 0;  // art size in atlas pixels (after trimming transparent border)
  float aspect = 1;    // w / h
};

// How a villager of one occupation is dressed and what they carry.
struct NpcLook {
  std::string id;      // sprites are named occ_<id>, occ_<id>_w1 and occ_<id>_w2
  std::string guild;   // job id of the guild
  Color cloth;         // the guild's colour
  std::string tool;    // resource id of the tool of the trade, empty = none
  bool outdoors = false;
};

class SpriteAtlas {
 public:
  bool build(const std::vector<NpcLook>& looks = {});
  bool buildFacades();  // 8x4 grid of 64 px facade / roof-tile / flat-colour tiles for the 3D buildings
  void unload();
  int find(const std::string& name) const;  // -1 when missing
  const SpriteInfo& info(int idx) const { return infos_[(size_t)idx]; }
  const std::vector<std::string>& names() const { return names_; }
  Rectangle tileUv(const std::string& name) const;  // normalised uv rect of a facade tile

  Texture2D tex{};
  Texture2D facadeTex{};
  int cols = 8, rows = 9, slotW = 96, slotH = 128;
  int tile = 64, tileCols = 8, tileRows = 4;

 private:
  std::vector<SpriteInfo> infos_;
  std::vector<std::string> names_;
  std::unordered_map<std::string, int> byName_;
};
