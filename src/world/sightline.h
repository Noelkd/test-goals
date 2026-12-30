#pragma once
// What can be seen from a place, and how far off it is. The land is looked at in squares, from the eye outwards:
// each square of high ground hides what lies lower behind it. The answer holds for all directions, so turning the
// head costs nothing, and it is only worked out again after a few steps.
#include <cstdint>
#include <vector>

#include "world/world.h"

class Sightline {
 public:
  static constexpr int kSquare = 8;       // cells along the side of a square
  static constexpr float kStep = 2.f;     // metres one can walk before looking again
  static constexpr float kTall = 24.f;    // what may stand on the ground: trees and houses

  struct Square {
    int x = 0, y = 0;
    float dist = 0;   // from the eye to its nearest point, along the ground
    float top = 0;    // of its highest ground
  };

  void setWorld(const World& w);
  // Looks around from here, as far as `reach` metres. True if anything was worked out anew.
  bool look(float x, float height, float y, float reach);

  const std::vector<Square>& seen() const { return seen_; }  // the squares in sight, the nearest first
  bool sees(int x, int y) const { return x >= 0 && y >= 0 && x < n_ && y < n_ && mark_[(size_t)y * n_ + x]; }
  bool seesAny(float x, float y, float radius) const;  // anything of the ground around this place
  int across() const { return n_; }
  float size() const { return size_; }    // of a square, metres
  float low(int x, int y) const { return low_[(size_t)y * n_ + x]; }
  float high(int x, int y) const { return high_[(size_t)y * n_ + x]; }

 private:
  int n_ = 0;
  float size_ = 1, atX_ = 1e9f, atY_ = 0, atH_ = 0, reach_ = 0;
  std::vector<float> low_, high_;
  std::vector<uint8_t> mark_;
  std::vector<Square> seen_;
};
