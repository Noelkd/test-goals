#pragma once
// Places where people can climb: steep faces on the mountains and the walls of the gorges, each with level ground near by
// for a camp, and the ways that lead there on foot. Nobody climbs anywhere else.
#include <vector>

#include "world/world.h"

namespace climbs {

constexpr float kSteepWalk = 0.75f;   // rise over run that one still goes up on foot

// Finds the faces of the island for World::climbs. Needs the finished land, roads, buildings and caves.
void find(World& w);

// The way on foot between two places in open country, round the water and the steep ground; both ends are part of it.
// False if there is none that is shorter than `most` metres. steep: rise over run that they go up.
bool trail(const World& w, Vec2 from, Vec2 to, float most, std::vector<Vec2>& out, float steep = kSteepWalk);

// Where one can stand on level ground: metres that it rises or falls within `radius`, 99 where there is water or a house.
float uneven(const World& w, Vec2 p, float radius);

}  // namespace climbs
