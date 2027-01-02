#include "sim/woodland.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "sim/sim.h"

namespace {
constexpr int kSearch = 160;  // cells from the town, as far as a place in the woods moves
}

int Woodland::stageOf(int16_t felled) const {
  if (felled == kStanding) return kStages;
  const int age = day_ - felled;
  if (age < rules.stump) return 0;
  return std::min(kStages, 1 + (kStages - 1) * (age - rules.stump) / std::max(1, rules.grown - rules.stump));
}

int Woodland::stage(int cell, int stem) const {
  const auto it = cells_.find(cell);
  return it == cells_.end() || stem >= kStems ? kStages : stageOf(it->second.felled[(size_t)stem]);
}

int Woodland::standing(const Sim& sim, int cell) const {
  const World& w = sim.world;
  if (cell < 0 || cell >= w.S * w.S || w.biome[(size_t)cell] != B_Forest) return 0;
  const int cx = cell % w.S, cy = cell / w.S;
  const auto it = cells_.find(cell);
  int n = 0;
  for (int k = 0; k < stems(cx, cy); ++k) n += timber(cx, cy, k) && (it == cells_.end() || stageOf(it->second.felled[(size_t)k]) >= kStages);
  return n;
}

// The cell they stand in, or else the one beside it with the most trees.
int Woodland::cellOf(const Sim& sim, const Agent& a) const {
  const World& w = sim.world;
  const int x = w.toCell(a.pitch.x), y = w.toCell(a.pitch.y);
  if (x < 0 || y < 0 || x >= w.S || y >= w.S) return -1;
  if (const int here = y * w.S + x; standing(sim, here) > 0) return here;
  int best = -1, most = 0;
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      if (x + dx < 0 || y + dy < 0 || x + dx >= w.S || y + dy >= w.S) continue;
      const int c = (y + dy) * w.S + x + dx;
      if (const int n = standing(sim, c); n > most) most = n, best = c;
    }
  return best;
}

float Woodland::grade(const Sim& sim, const Agent& a) const { return a.workB >= 0 || cellOf(sim, a) >= 0 ? 1.f : 0.f; }

void Woodland::fell(const Sim& sim, int cell, int day) {
  const int cx = cell % sim.world.S, cy = cell / sim.world.S;
  auto [it, fresh] = cells_.try_emplace(cell);
  Cell& c = it->second;
  if (fresh) c.felled.fill(kStanding);
  for (int i = 0, n = stems(cx, cy), from = (int)(hash2(cx, cy, 9961) % (uint32_t)n); i < n; ++i) {
    const int k = (from + i) % n;
    if (!timber(cx, cy, k) || stageOf(c.felled[(size_t)k]) < kStages) continue;
    c.felled[(size_t)k] = (int16_t)day;
    c.changed = version_;
    return;
  }
}

// The woodcutters were here before the story began.
void Woodland::found(Sim& sim) {
  cells_.clear(), tally = {};
  ++version_, day_ = sim.day();
  const World& w = sim.world;
  for (auto& places : sim.woods_)
    for (const Vec2& p : places) {
      const int cell = w.toCell(p.y) * w.S + w.toCell(p.x);
      for (int k = 0, n = standing(sim, cell); k < n; ++k)
        if (hashFloat(cell, k, 9962) < rules.begun) fell(sim, cell, day_ - (int)(hashFloat(cell, k, 9963) * (float)(rules.grown - 1)));
    }
  movePlaces(sim);
}

// A place where nothing is left to fell moves to the nearest piece of forest with trees on it that is not taken.
void Woodland::movePlaces(Sim& sim) {
  const World& w = sim.world;
  for (size_t t = 0; t < sim.woods_.size(); ++t) {
    std::vector<Vec2>& places = sim.woods_[t];
    std::vector<int> taken, bare;
    for (size_t i = 0; i < places.size(); ++i) {
      const int cell = w.toCell(places[i].y) * w.S + w.toCell(places[i].x);
      if (standing(sim, cell) > 0) taken.push_back(cell);
      else bare.push_back((int)i);
    }
    if (bare.empty()) continue;
    std::sort(taken.begin(), taken.end());
    const Vec2 middle = w.settlements[t].center;
    const int mx = w.toCell(middle.x), my = w.toCell(middle.y);
    std::vector<std::pair<float, int>> next;
    for (int r = 0; r <= kSearch && next.size() < bare.size() * 2; r += 20) {  // a wider ring when there are not enough
      next.clear();
      const int out = r + 20;
      const float most = (float)out * w.cell;
      for (int y = std::max(0, my - out); y <= std::min(w.S - 1, my + out); ++y)
        for (int x = std::max(0, mx - out); x <= std::min(w.S - 1, mx + out); ++x) {
          const int cell = y * w.S + x;
          if (w.biome[(size_t)cell] != B_Forest || w.hAt(x, y) < 0.4f) continue;
          const float d = dist(w.cellCenter(x, y), middle);
          if (d > most || standing(sim, cell) < 2 || std::binary_search(taken.begin(), taken.end(), cell)) continue;
          next.push_back({d, cell});
        }
    }
    std::sort(next.begin(), next.end());
    for (size_t k = 0; k < bare.size() && k < next.size(); ++k) {
      places[(size_t)bare[k]] = w.cellCenter(next[k].second % w.S, next[k].second / w.S);
      ++tally.moved;
    }
    // whoever works at such a place goes along
    for (Agent& a : sim.agents) {
      if (!a.alive || a.settlement != t || a.workAt != AT_forest || a.workB >= 0 || !a.spot) continue;
      const int place = (int)(a.spot >> 8 & 0xFFFFFFFFu);
      if (std::find(bare.begin(), bare.end(), place) == bare.end()) continue;
      sim.choosePitch(a, (uint32_t)sim.day());
      if (a.loc == LOC_work && !a.moving) a.loc = LOC_none;
    }
  }
}

void Woodland::night(Sim& sim) {
  ++version_;
  const int before = day_;
  // what has grown since last night
  for (auto it = cells_.begin(); it != cells_.end();) {
    Cell& c = it->second;
    bool rests = true;
    for (int16_t& f : c.felled) {
      if (f == kStanding) continue;
      day_ = before;
      const int was = stageOf(f);
      day_ = sim.day();
      const int now = stageOf(f);
      if (now != was) c.changed = version_;
      if (now >= kStages) f = kStanding, ++tally.grown;
      else rests = false;
    }
    // one that looks as it always did is forgotten, when everybody has had time to see it
    it = rests && c.cut <= 0 && version_ - c.changed > 30 ? cells_.erase(it) : std::next(it);
  }
  day_ = sim.day();
  for (const Agent& a : sim.agents) {
    const Occupation& oc = sim.jobs.occ(a.occ);
    if (!a.alive || oc.fells <= 0 || a.offered <= 0 || a.workB >= 0) continue;
    for (float wood = a.offered * oc.outputs[0].qty; wood > 0;) {
      const int cell = cellOf(sim, a);
      if (cell < 0) break;
      auto [it, fresh] = cells_.try_emplace(cell);
      if (fresh) it->second.felled.fill(kStanding), it->second.changed = 0;
      Cell& c = it->second;
      const float takes = std::min(wood, oc.fells - c.cut);
      wood -= takes, c.cut += takes;
      if (c.cut < oc.fells - 1e-3f) break;
      c.cut = 0;
      fell(sim, cell, day_), ++tally.felled;
    }
  }
  movePlaces(sim);
}
