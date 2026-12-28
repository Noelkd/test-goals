#pragma once
// The shape of the land: plains, rolling hills, mountain ranges, and rivers that cut valleys and gorges.
#include <vector>

#include "core/thread_pool.h"
#include "world/noise.h"
#include "world/world.h"

namespace land {

// Fills World::height. How much of the island is plain, hilly or mountainous is set by share, not by a
// level of the noise, so every seed has some of each.
// `open` gets, per cell, how plain the land is: 1 on open plains, 0 in the hills and mountains.
void raise(World& w, const Noise& n, ThreadPool& pool, std::vector<float>& open);

// Runs rivers from the high ground to the sea and carves their beds, valleys and gorges. Sets
// World::riverFlag and World::gorges. Returns how many rivers there are.
int carveRivers(World& w, const Noise& n);

// Evens out the ground under the roads, so that they climb steadily instead of over every bump.
void gradeRoads(World& w);

// Finds the summits, highest first, for World::peaks.
void findPeaks(World& w);

}  // namespace land
