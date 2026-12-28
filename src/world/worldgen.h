#pragma once
// Procedural island generator: terrain, rivers, 1 city + N towns (one is the port town),
// forests, farm belts, roads, buildings, population allocation and initial stocks.
#include <atomic>

#include "core/rng.h"
#include "core/thread_pool.h"
#include "core/util.h"
#include "sim/economy.h"
#include "sim/jobs.h"
#include "world/world.h"

struct WorldGenHooks {
  // Optional callback invoked with a short status line (used by the editor UI).
  std::function<void(const std::string&)> status;
};

bool generateWorld(const WorldParams& p, World& w, const Jobs& jobs, const Economy& econ, ThreadPool& pool, util::Log& log,
                   std::atomic<int>* progress, WorldStats* statsOut, const WorldGenHooks* hooks = nullptr);

// Exposed for tests / tooling.
void allocatePopulation(World& w, const Jobs& jobs, const Economy& econ, Rng& rng, util::Log& log);
void initMarkets(World& w, const Jobs& jobs, const Economy& econ, WorldStats* statsOut);
