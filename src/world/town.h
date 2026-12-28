#pragma once
// Medieval town plans (streets, blocks, plots) and the insides of buildings (rooms, furniture).
#include <cstdint>

#include "core/rng.h"
#include "world/world.h"

namespace town {

// Lays out a settlement: an irregular outline, main streets leaving towards `gates` (radians), blocks
// split by crooked lanes, and the street graph. Fills streets, lanes, blocks, frontages and the plaza outline.
void planStreets(World& w, Settlement& s, const std::vector<float>& gates, Rng& rng);

// Shortest ways between all street nodes, so that a walk costs one lookup per node.
void buildRoutes(Settlement& s);

struct Plot {
  Vec2 pos;
  float rot = 0;
};
// Can a w x d building stand on this frontage with its left edge `t` metres along it?
// Only streets, block edges and ground are checked, not other buildings.
bool plotOnFrontage(const World& w, const Settlement& s, const Frontage& f, float t, float width, float depth, Plot& out);
// True when a w x d rectangle keeps clear of every street and stands on dry town ground.
bool clearOfStreets(const World& w, const Settlement& s, const Plot& p, float width, float depth);

bool rectsOverlap(const Building& a, const Building& b, float pad);

// Sets the floor level and divides the building into furnished rooms. Call once its place and size are final.
void finishBuilding(const World& w, Building& b);

// Lantern posts along the streets and round the square. Call once all buildings stand.
void placeLanterns(const World& w, Settlement& s);

}  // namespace town
