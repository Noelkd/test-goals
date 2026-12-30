#pragma once
// Where the lights of a building are: its hearths, and every place that holds a candle.
#include <vector>

#include "world/world.h"

enum class LampKind : uint8_t { Candle, Hanging, Hearth, Forge };

// In the building's frame; y is above the floor of its room.
struct RoomLamp {
  LampKind kind = LampKind::Candle;
  int room = 0;
  float u = 0, v = 0, y = 1;    // of the fire; of the dish that a candle stands in
  bool always = false;          // the candles on an altar are never put out
  int16_t furniture = -1;       // what it stands on
  bool candle() const { return kind == LampKind::Candle || kind == LampKind::Hanging; }
};
// The same places in the same order for as long as the rooms and the furniture stay what they are.
std::vector<RoomLamp> lampsInside(const Building& b);

constexpr float kDish = 0.02f;          // how thick the dish is
constexpr float kCandleTall = 0.15f;    // a new one
// Drawn in steps, so that its model is not made anew every minute: 0 gone .. 1 new.
constexpr int kCandleSteps = 24;
inline float stepOfCandle(float left) {
  const float n = left * (float)kCandleSteps;
  const int whole = (int)n;
  return (float)(whole + (n > (float)whole)) / (float)kCandleSteps;
}
