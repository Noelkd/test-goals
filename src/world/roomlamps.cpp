#include "world/roomlamps.h"

#include <algorithm>
#include <cmath>

std::vector<RoomLamp> lampsInside(const Building& b) {
  std::vector<RoomLamp> out;
  if (b.rooms.empty()) return out;
  const bool forge = b.spriteName == "forge" || b.spriteName == "grand_forge";
  std::vector<int> candles(b.rooms.size(), 0);
  auto wanted = [&](int r) {
    const Room& m = b.rooms[(size_t)r];
    return std::clamp((int)std::lround((m.u1 - m.u0) * (m.v1 - m.v0) / 22.f), 1, 6);
  };
  for (size_t i = 0; i < b.furniture.size(); ++i) {
    const Furniture& f = b.furniture[i];
    const int r = f.room;
    const int16_t on = (int16_t)i;
    if (f.type == FU_hearth) out.push_back({forge ? LampKind::Forge : LampKind::Hearth, r, f.u, f.v, 0.62f, false, on});
    if (f.type == FU_altar)
      for (int side = -1; side <= 1; side += 2) out.push_back({LampKind::Candle, r, f.u + (float)side * 0.7f, f.v, 1.04f, true, on}), ++candles[(size_t)r];
    const float top = f.type == FU_table ? 0.79f : (f.type == FU_desk ? 0.80f : (f.type == FU_counter ? 1.01f : (f.type == FU_workbench ? 0.92f : 0.f)));
    if (top <= 0.f || candles[(size_t)r] >= wanted(r)) continue;
    ++candles[(size_t)r];
    out.push_back({LampKind::Candle, r, f.u + 0.03f, f.v + (f.d > 0.55f ? -0.17f : 0.f), top, false, on});
  }
  // what the furniture has no room for hangs from the ceiling
  for (int r = 0; r < (int)b.rooms.size(); ++r) {
    const Room& m = b.rooms[(size_t)r];
    const int n = m.type == RM_chamber || m.type == RM_cell ? (candles[(size_t)r] ? 0 : 1) : wanted(r) - candles[(size_t)r];
    const bool alongU = m.u1 - m.u0 > m.v1 - m.v0;
    for (int k = 0; k < n; ++k) {
      const float t = ((float)k + 0.5f) / (float)n;
      out.push_back({LampKind::Hanging, r, alongU ? m.u0 + (m.u1 - m.u0) * t : (m.u0 + m.u1) * 0.5f, alongU ? (m.v0 + m.v1) * 0.5f : m.v0 + (m.v1 - m.v0) * t,
                     std::min(ceilingHeight(b, m.floor) - 0.62f, 2.55f), false, -1});
    }
  }
  return out;
}
