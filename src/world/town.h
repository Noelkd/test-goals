#pragma once
// Medieval town plans (streets, blocks, plots) and the insides of buildings (rooms, furniture).
#include <cstdint>
#include <functional>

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

struct Spot : Plot {
  float cost = 0;
};
// Places outside the streets for a building on such ground (Ground in sim/jobs.h), the best first. Other buildings are
// not checked. `way`: the side of town (radians) where the edge of it is preferred.
std::vector<Spot> countrySpots(const World& w, const Settlement& s, float width, float depth, uint8_t ground, float way);
// A free lot for a new building in a finished town: an empty plot, or anywhere on a street, as near the square as can be, else in a yard, else at
// the edge of town; or outside, if it has to stand on other ground. `taken` may rule out places for other reasons.
bool findLot(const World& w, const Settlement& s, float width, float depth, uint8_t ground, Plot& out, const std::function<bool(Vec2)>& taken = {});

// Sets the floor level and divides the building into furnished rooms. Call once its place and size are final.
void finishBuilding(const World& w, Building& b);

bool isYard(const std::string& sprite);        // a place of work under the open sky
bool isMasonry(const std::string& sprite);     // its walls are of stone or brick, as in the table of looks in game/render.cpp; those of the others are timber, clay and plaster on a stone footing
int gearType(const std::string& name);         // the piece of furniture a trade's `gear` is, or -1
void fitOut(Building& home, const std::string& gear);  // puts it up in a house where somebody works, if it can stand there

// Lantern posts along the streets and round the square. Call once all buildings stand.
void placeLanterns(const World& w, Settlement& s);

}  // namespace town
