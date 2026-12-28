#pragma once
// Caves: passages and chambers under the hills, dug by the world generator into slopes that can be reached on foot.
//
// The height map knows only one level for each place, so a cave is kept beside it: a graph of round places (`nodes`)
// joined by passages (`links`). Everything else follows from the hollow they enclose, `Cave::hollow`: the renderer makes
// the rock walls from it, the terrain shader cuts the mouth out of the hillside with it, and people walk by it.
// Who is in a cave and who is on the hill above it is told by their height, see World::standingAt.
#include <string>
#include <vector>

struct World;

struct Cave {
  struct Node {
    float x = 0, y = 0;  // world metres, as Vec2
    float floor = 0;     // level of the ground
    float r = 2;         // half the width
    float high = 3;      // from the floor to the top of the vault
    float way = 0;       // metres from the mouth, along the passages
  };
  struct Link { int a = 0, b = 0; };
  std::string name;
  std::vector<Node> nodes;  // [0] is just outside the mouth, [1] inside, straight on
  std::vector<Link> links;
  float mouthX = 0, mouthY = 0;  // where the floor meets the hillside
  float dirX = 1, dirY = 0;      // from there into the hill
  float midX = 0, midY = 0, reach = 0;  // a circle around all of it

  struct Spot {
    bool in = false;     // within the walls, as seen from above
    float floor = 0, roof = 0;
    float gap = -1e9f;   // metres to the nearest wall, at the floor
    float way = 0;       // from the mouth
  };
  Spot at(float x, float y) const;
  // Above 0 in the open, below 0 in the rock; about 1 in the middle of a passage.
  float hollow(float x, float h, float y) const;
};

namespace caves {
// Digs the caves of the island into World::caves. Needs the finished land, roads and buildings.
void dig(World& w);
}  // namespace caves
