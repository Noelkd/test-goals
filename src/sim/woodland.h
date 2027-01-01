#pragma once
// The forests are felled and grow back.
//
// A trade with fells="20" gets so much of what it makes first out of one tree. Every town has its places in the woods
// (Sim::woods_), each of them one cell of forest. Whoever works there fells the trees of that cell and then those round it,
// and when the cell is bare the place moves on to the nearest one that is not. A felled tree leaves a stump, shoots come up
// from it, and after `grown` days it is a tree again.
//
// Which trees stand in a cell is not stored anywhere: it follows from its coordinates (stems, timber), here and in the
// renderer (WorldRenderer::plantTrees). Only cells in which something has been felled are remembered. They change at night;
// during the day they are only read, also from the worker threads.
#include <array>
#include <cstdint>
#include <unordered_map>

#include "core/rng.h"
#include "world/world.h"

class Sim;
struct Agent;

// First guesses.
struct WoodRules {
  int grown = 240;       // days until a felled tree can be felled again: two years
  int stump = 20;        // of them, the first in which there is nothing but a stump
  float begun = 0.45f;   // part of the trees at the places of work that were felled in the two years before the story begins
};

class Woodland {
 public:
  static constexpr int kStems = 6, kStages = 8;
  static constexpr int16_t kStanding = -30000;
  struct Cell {
    std::array<int16_t, kStems> felled;  // by stem: the day, or kStanding
    float cut = 0;                       // of the next tree, what has been carried home
    int changed = 0;                     // version() when it last looked different
  };
  struct Tally { int felled = 0, grown = 0, moved = 0; };

  static int stems(int cx, int cy) { return 5 + (int)(hash2(cx, cy, 5) & 1); }  // trees and bushes in a cell of forest
  static bool timber(int cx, int cy, int k) { return hashFloat(cx * 5 + k, cy * 11 + k, 4321) >= 0.22f; }  // the others are bushes and dead trees

  // Where it grows. Near the edge of a forest that may be beyond it, and then nobody sees it.
  static Vec2 at(const World& w, int cx, int cy, int k) {
    const uint64_t h = hash2(cx * 3 + k, cy * 7 + k * 13, 1234);
    const Vec2 mid = w.cellCenter(cx, cy);
    return {mid.x + ((float)(h & 0xFFFF) / 65535.f - 0.5f) * w.cell * 0.96f, mid.y + ((float)((h >> 16) & 0xFFFF) / 65535.f - 0.5f) * w.cell * 0.96f};
  }

  void found(Sim& sim);
  void night(Sim& sim);                              // before Sim::sellToMarket, which forgets how long everybody worked
  float grade(const Sim& sim, const Agent& a) const; // what a day there brings: 1, or 0 when there is no tree left
  // 0 a stump .. kStages full-grown, for a stem of the cell with this index
  int stage(int cell, int stem) const;
  static float height(int stage) { return stage >= kStages ? 1.f : 0.12f + 0.88f * (float)stage / (float)kStages; }  // part of a full-grown tree's
  int standing(const Sim& sim, int cell) const;      // trees there that can be felled
  int version() const { return version_; }
  const std::unordered_map<int, Cell>& cells() const { return cells_; }

  WoodRules rules;
  Tally tally;

 private:
  int stageOf(int16_t felled) const;
  int cellOf(const Sim& sim, const Agent& a) const;  // where they fell today: a cell with a tree, or -1
  void fell(const Sim& sim, int cell, int day);
  void movePlaces(Sim& sim);
  std::unordered_map<int, Cell> cells_;
  int version_ = 1, day_ = 0;
};
