#pragma once
// Outcrops of white quartz in the hills. In some of them runs gold, the others only look as if it did: whoever wants to know
// has to walk there and dig (sim/goldfields.h). World::lodes holds both.
#include "world/world.h"

namespace lodes {

constexpr float kFurthest = 9500.f;  // metres on foot from a town, with a cart
constexpr float kCartSteep = 0.5f;   // rise over run that a cart is still pulled up

// Finds the outcrops of the island for World::lodes. Needs the finished land, roads, buildings, caves and climbing places.
void lay(World& w);

// "in the hills north of Ashfall"
std::string whereabouts(const World& w, const Lode& l, const Settlement& from);

}  // namespace lodes
