#include "game/sign_art.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "world/signs.h"

namespace {

using V = Vector2;
struct Ink { float r, g, b; };
constexpr Ink hex(unsigned c) { return {(float)(c >> 16 & 255), (float)(c >> 8 & 255), (float)(c & 255)}; }
Ink mul(Ink c, float k) { return {std::min(255.f, c.r * k), std::min(255.f, c.g * k), std::min(255.f, c.b * k)}; }

constexpr Ink kGold = hex(0xe8b63c), kCream = hex(0xf0e4c4), kIron = hex(0x9aa3ae), kSteel = hex(0xd3dae0), kDark = hex(0x2a2322), kOak = hex(0x9c6b3e), kRed = hex(0xb8352b),
              kGreen = hex(0x5d8f3c), kFlame = hex(0xf08a2a), kOutline = hex(0x1c1614);

// Draws in hundredths of the board, y downwards. Everything is gone over twice: first a little larger in a dark
// colour, which leaves an outline around the whole figure, then in its own colours. `in` marks details within it.
class Pen {
 public:
  Pen(int size, Ink field) : n_(size), px_((size_t)(size * size), field) {}
  bool outline = false;
  float turn = 0;  // of the figure about the middle of the board, in radians

  void c(float x, float y, float r, Ink k, bool in = false) {
    fill(x - r, y - r, x + r, y + r, k, in, [=](V p) { return std::hypot(p.x - x, p.y - y) - r; });
  }
  void e(float x, float y, float rx, float ry, float deg, Ink k, bool in = false) {
    const float a = deg * DEG2RAD, ca = std::cos(a), sa = std::sin(a), m = std::max(rx, ry);
    fill(x - m, y - m, x + m, y + m, k, in, [=](V p) {
      const float dx = p.x - x, dy = p.y - y, u = (dx * ca + dy * sa) / rx, v = (dy * ca - dx * sa) / ry, q = std::hypot(u, v), g = std::hypot(u / rx, v / ry);
      return g < 1e-5f ? -std::min(rx, ry) : q * (q - 1.f) / g;
    });
  }
  // a stroke, r0 thick on either side at its start and r1 at its end
  void l(float x0, float y0, float x1, float y1, float r0, float r1, Ink k, bool in = false) {
    const float m = std::max(r0, r1);
    fill(std::min(x0, x1) - m, std::min(y0, y1) - m, std::max(x0, x1) + m, std::max(y0, y1) + m, k, in, [=](V p) {
      const float dx = x1 - x0, dy = y1 - y0, t = std::clamp(((p.x - x0) * dx + (p.y - y0) * dy) / std::max(1e-4f, dx * dx + dy * dy), 0.f, 1.f);
      return std::hypot(p.x - x0 - dx * t, p.y - y0 - dy * t) - (r0 + (r1 - r0) * t);
    });
  }
  void path(const std::vector<V>& q, float r0, float r1, Ink k, bool in = false) {
    const float s = (r1 - r0) / (float)(q.size() - 1);
    for (size_t i = 0; i + 1 < q.size(); ++i) l(q[i].x, q[i].y, q[i + 1].x, q[i + 1].y, r0 + s * (float)i, r0 + s * (float)(i + 1), k, in);
  }
  void arc(float x, float y, float r, float from, float to, float half, Ink k, bool in = false) {  // degrees, clockwise from the right
    std::vector<V> q;
    for (int i = 0; i <= 16; ++i) {
      const float a = (from + (to - from) * (float)i / 16.f) * DEG2RAD;
      q.push_back({x + std::cos(a) * r, y + std::sin(a) * r});
    }
    path(q, half, half, k, in);
  }
  void ring(float x, float y, float r, float half, Ink k, bool in = false) {
    const float m = r + half;
    fill(x - m, y - m, x + m, y + m, k, in, [=](V p) { return std::fabs(std::hypot(p.x - x, p.y - y) - r) - half; });
  }
  void g(const std::vector<V>& q, Ink k, bool in = false) {
    V lo = q[0], hi = q[0];
    for (V p : q) lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)}, hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
    fill(lo.x, lo.y, hi.x, hi.y, k, in, [&](V p) {
      float d = 1e9f;
      bool inside = false;
      for (size_t i = 0, j = q.size() - 1; i < q.size(); j = i++) {
        const V a = q[j], b = q[i];
        const float dx = b.x - a.x, dy = b.y - a.y, t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / std::max(1e-4f, dx * dx + dy * dy), 0.f, 1.f);
        d = std::min(d, std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t));
        if ((a.y > p.y) != (b.y > p.y) && p.x < dx * (p.y - a.y) / dy + a.x) inside = !inside;
      }
      return inside ? -d : d;
    });
  }
  void box(float x0, float y0, float x1, float y1, Ink k, bool in = false) { g({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, k, in); }

  Ink& at(int x, int y) { return px_[(size_t)(y * n_ + x)]; }

 private:
  template <class F>
  void fill(float x0, float y0, float x1, float y1, Ink k, bool in, F&& sdf) {
    if (outline && in) return;
    const float grow = outline ? 2.f : 0.f, unit = 100.f / (float)n_, ca = std::cos(turn), sa = std::sin(turn);
    if (outline) k = kOutline;
    // the box around the turned shape
    const float mx = (x0 + x1) * 0.5f - 50.f, my = (y0 + y1) * 0.5f - 50.f, hx = (x1 - x0) * 0.5f + grow + unit, hy = (y1 - y0) * 0.5f + grow + unit;
    const float cx = 50.f + mx * ca - my * sa, cy = 50.f + mx * sa + my * ca, wx = std::fabs(ca) * hx + std::fabs(sa) * hy, wy = std::fabs(sa) * hx + std::fabs(ca) * hy;
    const int i0 = std::max(0, (int)((cx - wx) / unit)), i1 = std::min(n_ - 1, (int)((cx + wx) / unit)), j0 = std::max(0, (int)((cy - wy) / unit)), j1 = std::min(n_ - 1, (int)((cy + wy) / unit));
    for (int j = j0; j <= j1; ++j)
      for (int i = i0; i <= i1; ++i) {
        const float x = ((float)i + 0.5f) * unit - 50.f, y = ((float)j + 0.5f) * unit - 50.f;
        const float a = std::clamp(0.5f - (sdf(V{50.f + x * ca + y * sa, 50.f - x * sa + y * ca}) - grow) / unit, 0.f, 1.f);
        if (a <= 0.f) continue;
        Ink& q = at(i, j);
        q = {q.r + (k.r - q.r) * a, q.g + (k.g - q.g) * a, q.b + (k.b - q.b) * a};
      }
  }
  int n_;
  std::vector<Ink> px_;
};

void star(Pen& p, float x, float y, float r, int points, float inner, Ink k, bool in = false) {
  std::vector<V> q;
  for (int i = 0; i < points * 2; ++i) {
    const float a = ((float)i / (float)points - 0.5f) * PI, d = i & 1 ? r * inner : r;
    q.push_back({x + std::cos(a) * d, y + std::sin(a) * d});
  }
  p.g(q, k, in);
}

void moon(Pen& p, float x, float y, float r, Ink k) {
  std::vector<V> q;
  for (int i = 0; i <= 20; ++i) { const float a = (50.f + 260.f * (float)i / 20.f) * DEG2RAD; q.push_back({x + std::cos(a) * r, y + std::sin(a) * r}); }
  for (int i = 1; i < 20; ++i) { const float a = (292.f - 224.f * (float)i / 20.f) * DEG2RAD; q.push_back({x + r * 0.42f + std::cos(a) * r * 0.8f, y + std::sin(a) * r * 0.8f}); }
  p.g(q, k);
}

void sword(Pen& p, V tip, V pommel, Ink blade, bool curved = false) {
  const float dx = tip.x - pommel.x, dy = tip.y - pommel.y, len = std::hypot(dx, dy), ux = dx / len, uy = dy / len;
  auto at = [&](float t, float s) { return V{pommel.x + ux * t * len - uy * s, pommel.y + uy * t * len + ux * s}; };
  if (curved) {
    const float b = ux > 0 ? -1.f : 1.f;
    p.g({at(0.24f, -3), at(0.5f, -3 + b * 6), at(0.8f, -2 + b * 6), at(1, 0), at(0.8f, 4 + b * 6), at(0.5f, 3 + b * 6), at(0.24f, 3)}, blade);
  } else {
    p.g({at(0.22f, -3.2f), at(0.9f, -2.8f), at(1, 0), at(0.9f, 2.8f), at(0.22f, 3.2f)}, blade);
    const V a = at(0.25f, 0), b = at(0.9f, 0);
    p.l(a.x, a.y, b.x, b.y, 0.6f, 0.4f, mul(blade, 0.68f), true);
  }
  const V a = at(0, 0), b = at(0.22f, 0), c = at(0.23f, -10), d = at(0.23f, 10);
  p.l(a.x, a.y, b.x, b.y, 2.6f, 2.6f, hex(0x7a4a2a));
  p.l(c.x, c.y, d.x, d.y, 2.6f, 2.6f, kGold);
  p.c(a.x, a.y, 4, kGold);
}

void skull(Pen& p, float x, float y, float s, Ink bone, Ink eyes) {
  p.e(x, y, 22 * s, 20 * s, 0, bone);
  p.box(x - 12 * s, y + 10 * s, x + 12 * s, y + 29 * s, bone);
  p.e(x - 9 * s, y + 3 * s, 6.5f * s, 6 * s, 0, kDark, true), p.e(x + 9 * s, y + 3 * s, 6.5f * s, 6 * s, 0, kDark, true);
  p.c(x - 9 * s, y + 3 * s, 2.6f * s, eyes, true), p.c(x + 9 * s, y + 3 * s, 2.6f * s, eyes, true);
  p.g({{x, y + 9 * s}, {x - 3.5f * s, y + 16 * s}, {x + 3.5f * s, y + 16 * s}}, kDark, true);
  for (int i = -1; i <= 1; ++i) p.l(x + (float)i * 6 * s, y + 20 * s, x + (float)i * 6 * s, y + 29 * s, 0.9f, 0.9f, kDark, true);
}

void tankard(Pen& p, float x, float y, float s) {
  p.arc(x + 15 * s, y + 4 * s, 11 * s, -80, 80, 3 * s, hex(0xb9854a));
  p.g({{x - 17 * s, y - 14 * s}, {x + 15 * s, y - 14 * s}, {x + 18 * s, y + 24 * s}, {x - 20 * s, y + 24 * s}}, hex(0xb9854a));
  for (int i = 0; i < 3; ++i) p.l(x + (float)(i * 9 - 10) * s, y - 8 * s, x + (float)(i * 10 - 11) * s, y + 22 * s, 0.8f * s, 0.8f * s, hex(0x7c5228), true);
  p.box(x - 18.5f * s, y + 11 * s, x + 17 * s, y + 16 * s, kIron, true);
  for (int i = 0; i < 4; ++i) p.c(x + (float)(i * 10 - 16) * s, y - (i & 1 ? 19.f : 15.f) * s, 7.5f * s, hex(0xfbf4e2));
}

void guildEmblem(Pen& p, int sign) {
  const Ink bronze = hex(0xc08a3e), hide = hex(0xb98552);
  switch (sign) {
    case 0:  // clerks of the town: a gate tower
      p.box(24, 38, 76, 82, hex(0xcfc4ae));
      for (int i = 0; i < 4; ++i) p.box(21 + (float)i * 16, 24, 31 + (float)i * 16, 40, hex(0xcfc4ae));
      p.box(21, 35, 79, 43, hex(0xe2d8c4));
      p.g({{39, 82}, {39, 64}, {43, 56}, {50, 53}, {57, 56}, {61, 64}, {61, 82}}, kDark, true);
      for (int i = 0; i < 3; ++i) p.l(43.5f + (float)i * 6.5f, 57, 43.5f + (float)i * 6.5f, 82, 0.9f, 0.9f, kIron, true);
      p.box(29, 50, 33, 60, kDark, true), p.box(67, 50, 71, 60, kDark, true);
      break;
    case 1: sword(p, {18, 16}, {76, 82}, kSteel), sword(p, {82, 16}, {24, 82}, kSteel); break;
    case 2:  // the watch: a lantern
      p.ring(50, 18, 6, 2, kIron);
      p.g({{33, 36}, {42, 25}, {58, 25}, {67, 36}}, hex(0x6d747e));
      p.box(35, 36, 65, 74, hex(0xffd873)), p.e(50, 58, 6, 11, 0, kFlame, true), p.e(50, 62, 3, 6, 0, hex(0xfff3c0), true);
      for (float x : {35.f, 65.f}) p.l(x, 36, x, 74, 2.2f, 2.2f, hex(0x6d747e));
      p.box(30, 73, 70, 82, hex(0x6d747e));
      break;
    case 3:  // the fire guild: a bucket under a flame
      p.g({{50, 10}, {62, 26}, {66, 40}, {58, 52}, {42, 52}, {34, 40}, {38, 30}, {44, 32}}, kFlame), p.e(50, 42, 7, 10, 0, hex(0xffdf6a), true);
      p.g({{26, 50}, {74, 50}, {67, 86}, {33, 86}}, hex(0x8fa2b4)), p.e(50, 50, 24, 5, 0, hex(0x4f93c4));
      p.l(29, 62, 71, 62, 1.6f, 1.6f, hex(0x56626e), true), p.l(32, 76, 68, 76, 1.6f, 1.6f, hex(0x56626e), true);
      break;
    case 4:  // farmers: a sickle and ears of corn
      p.arc(48, 40, 25, 150, 372, 4, kSteel), p.l(27, 53, 38, 82, 4.5f, 4.5f, kOak);
      for (int i = 0; i < 3; ++i) {
        const float x = 44.f + (float)i * 11.f, top = i == 1 ? 32.f : 40.f;
        p.l(56, 84, x, top + 10, 1.4f, 1.4f, hex(0xc99a34));
        for (int k = 0; k < 4; ++k) p.e(x - 3, top + (float)k * 6, 2.6f, 4.2f, -25, kGold), p.e(x + 3, top + (float)k * 6, 2.6f, 4.2f, 25, kGold);
      }
      break;
    case 5:  // smiths: hammer over an anvil
      p.g({{12, 48}, {32, 46}, {82, 46}, {82, 57}, {64, 62}, {62, 70}, {72, 84}, {28, 84}, {38, 70}, {36, 62}, {24, 57}}, hex(0x8b95a1));
      p.l(34, 50, 80, 50, 1, 1, kSteel, true);
      p.l(48, 32, 80, 16, 3, 3, kOak), p.g({{36, 24}, {48, 18}, {58, 38}, {46, 44}}, kIron);
      break;
    case 6:  // carpenters: a saw over an axe
      p.l(24, 84, 70, 26, 3.2f, 3.2f, kOak), p.g({{62, 20}, {74, 14}, {88, 26}, {88, 44}, {72, 36}}, kSteel);
      p.g({{16, 26}, {26, 18}, {80, 72}, {74, 82}}, hex(0xbcc5cc));
      for (int i = 0; i < 9; ++i) { const float t = (float)i / 9.f, x = 18 + 54 * t, y = 29 + 52 * t; p.g({{x, y}, {x + 5, y + 5}, {x - 0.5f, y + 6}}, hex(0xbcc5cc)); }
      p.c(20, 21, 9, kOak), p.c(20, 21, 3.4f, kDark, true);
      break;
    case 7:  // wizards
      moon(p, 44, 50, 32, hex(0xf4e3a0)), star(p, 66, 48, 15, 5, 0.42f, kGold), star(p, 72, 22, 7, 4, 0.36f, kCream), star(p, 74, 76, 6, 4, 0.36f, kCream);
      break;
    case 8: skull(p, 50, 43, 1.25f, kCream, hex(0x8fe06a)); break;
    case 9:  // explorers: a compass rose
      p.ring(50, 50, 31, 2.4f, kGold);
      star(p, 50, 50, 24, 8, 0.45f, hex(0xc99a34)), star(p, 50, 50, 39, 4, 0.22f, kCream);
      p.g({{50, 11}, {56, 44}, {50, 50}, {44, 44}}, kRed, true), p.c(50, 50, 4, kGold, true);
      break;
    case 10:  // adventurers: a sword behind a shield
      sword(p, {82, 12}, {16, 88}, kSteel);
      p.g({{28, 24}, {50, 19}, {72, 24}, {72, 50}, {65, 66}, {50, 79}, {35, 66}, {28, 50}}, kRed);
      p.g({{50, 19}, {72, 24}, {72, 50}, {50, 50}}, kGold, true), p.g({{50, 50}, {50, 79}, {35, 66}, {28, 50}}, kGold, true);
      break;
    case 11:  // bakers: a pretzel
      p.arc(36, 42, 17, 40, 300, 5.4f, hex(0xc47a34)), p.arc(64, 42, 17, 140, -120, 5.4f, hex(0xc47a34));
      p.path({{44, 27}, {52, 42}, {64, 62}, {70, 74}}, 5.2f, 4.6f, hex(0xc47a34)), p.path({{56, 27}, {48, 42}, {36, 62}, {30, 74}}, 5.2f, 4.6f, hex(0xc47a34));
      p.arc(50, 48, 30, 25, 155, 5.4f, hex(0xc47a34));
      for (V q : {V{24, 34}, V{38, 25}, V{62, 25}, V{76, 34}, V{50, 78}, V{36, 73}, V{64, 73}}) p.c(q.x, q.y, 1.7f, kCream, true);
      break;
    case 12: tankard(p, 47, 50, 1.45f); break;
    case 13:  // butchers: a cleaver and a ham
      p.g({{16, 16}, {62, 22}, {60, 48}, {14, 42}}, kSteel), p.l(61, 32, 86, 36, 4.2f, 4.2f, kOak), p.c(23, 23, 2.8f, kDark, true), p.l(16, 38, 58, 44, 1, 1, hex(0xf4f7f9), true);
      p.l(56, 68, 82, 76, 3.2f, 3.2f, kCream), p.c(84, 73, 4.2f, kCream), p.c(83, 80, 4.2f, kCream), p.e(42, 67, 23, 15, 12, hex(0xc9584c)), p.e(35, 65, 12, 8, 12, hex(0xe8958a), true), p.c(33, 65, 3, kCream, true);
      break;
    case 14:  // fishers
      p.g({{66, 50}, {88, 32}, {83, 50}, {88, 68}}, hex(0x7fb0cc)), p.g({{42, 36}, {54, 22}, {64, 40}}, hex(0x7fb0cc)), p.g({{46, 64}, {54, 76}, {60, 62}}, hex(0x7fb0cc));
      p.e(42, 50, 31, 17, 0, hex(0xa9cfe2)), p.e(42, 57, 25, 8, 0, hex(0xe4f0f4), true);
      p.arc(18, 50, 14, -62, 62, 1.1f, hex(0x47708a), true), p.c(23, 45, 3.6f, kCream, true), p.c(23, 45, 2, kDark, true);
      for (int i = 0; i < 3; ++i) p.arc(38 + (float)i * 9, 49, 6, -60, 60, 0.9f, hex(0x5f90ab), true);
      break;
    case 15:  // grocers: an apple
      p.l(50, 34, 55, 16, 2.2f, 2.2f, hex(0x7a4a2a)), p.e(68, 21, 13, 6, -20, kGreen);
      p.c(37, 53, 21, hex(0xc93a30)), p.c(63, 53, 21, hex(0xc93a30)), p.e(50, 62, 27, 24, 0, hex(0xc93a30));
      p.e(50, 35, 9, 4, 0, hex(0x7e211c), true), p.e(31, 48, 4.5f, 9, 25, hex(0xf0918a), true);
      break;
    case 16:  // innkeepers: a bed under the moon
      moon(p, 66, 25, 14, hex(0xf4e3a0)), star(p, 34, 24, 6, 4, 0.36f, kCream);
      p.box(16, 62, 84, 74, kOak), p.box(12, 42, 20, 86, kOak), p.box(80, 54, 88, 86, kOak);
      p.g({{36, 62}, {42, 50}, {80, 52}, {80, 64}, {36, 64}}, kRed), p.e(29, 57, 10, 6, 0, kCream);
      break;
    case 17:  // weavers: a shuttle with its thread, over cloth
      p.box(20, 22, 80, 58, hex(0x7f9fd6));
      for (int i = 0; i < 5; ++i) p.box(24 + (float)i * 12, 22, 28 + (float)i * 12, 58, hex(0xe8dfc4), true);
      for (int i = 0; i < 3; ++i) p.box(20, 27 + (float)i * 11, 80, 30 + (float)i * 11, hex(0x48639a), true);
      p.g({{10, 72}, {28, 62}, {72, 62}, {90, 72}, {72, 82}, {28, 82}}, kOak), p.e(50, 72, 17, 5, 0, kDark, true), p.e(50, 72, 13, 3.6f, 0, kRed, true);
      break;
    case 18:  // tailors: shears
      p.g({{45, 52}, {24, 12}, {32, 11}, {56, 48}}, kSteel), p.g({{55, 52}, {76, 12}, {68, 11}, {44, 48}}, kSteel);
      p.l(46, 54, 36, 64, 3.2f, 3.2f, hex(0x7c8792)), p.l(54, 54, 64, 64, 3.2f, 3.2f, hex(0x7c8792)), p.ring(31, 74, 10, 3.2f, hex(0x7c8792)), p.ring(69, 74, 10, 3.2f, hex(0x7c8792)), p.c(50, 50, 2.6f, kDark, true);
      break;
    case 19:  // tanners: a stretched hide
      p.g({{42, 14}, {58, 14}, {62, 26}, {84, 18}, {88, 28}, {72, 40}, {70, 58}, {86, 72}, {80, 82}, {60, 74}, {53, 88}, {47, 88}, {40, 74}, {20, 82}, {14, 72}, {30, 58}, {28, 40}, {12, 28}, {16, 18}, {38, 26}}, hide);
      p.g({{45, 26}, {55, 26}, {60, 42}, {59, 60}, {50, 72}, {41, 60}, {40, 42}}, hex(0xd6a878), true);
      break;
    case 20:  // cordwainers: a boot
      p.g({{36, 14}, {64, 14}, {62, 54}, {80, 62}, {88, 72}, {87, 80}, {34, 80}}, hex(0x9a5a30)), p.box(34, 78, 88, 85, kDark), p.box(33, 12, 67, 23, hex(0xd19a62));
      for (int i = 0; i < 3; ++i) p.l(54, 34 + (float)i * 8, 63, 32 + (float)i * 8, 1.3f, 1.3f, kCream, true);
      break;
    case 21:  // goldsmiths: a ring with a stone
      p.ring(50, 62, 21, 4.6f, kGold), p.arc(50, 62, 21, 130, 220, 1.4f, hex(0xfff0b0), true);
      p.g({{36, 24}, {44, 14}, {56, 14}, {64, 24}, {50, 42}}, hex(0x58c4d8)), p.g({{44, 24}, {50, 14}, {56, 24}, {50, 42}}, hex(0xb8eef4), true);
      break;
    case 22:  // founders: a pot on the fire
      p.g({{26, 88}, {32, 70}, {40, 78}, {50, 66}, {60, 78}, {68, 70}, {74, 88}}, kFlame);
      p.arc(50, 34, 24, 190, 350, 2.4f, kIron), p.e(50, 54, 30, 22, 0, bronze), p.box(20, 32, 80, 41, hex(0xdca650)), p.e(40, 54, 5, 11, 20, hex(0xf0cf88), true);
      break;
    case 23:  // armourers: a helmet
      p.g({{48, 24}, {56, 8}, {74, 10}, {84, 26}, {82, 44}, {72, 28}, {56, 26}}, kRed);
      p.g({{24, 50}, {27, 32}, {38, 21}, {52, 18}, {66, 24}, {74, 38}, {76, 84}, {56, 84}, {52, 72}, {30, 78}, {24, 66}}, hex(0xaab6c2));
      p.box(24, 45, 58, 51, kDark, true), p.l(26, 40, 70, 40, 1.5f, 1.5f, kGold, true);
      for (int i = 0; i < 3; ++i) p.c(33 + (float)i * 7, 62, 1.8f, kDark, true);
      break;
    case 24:  // masons: square and compasses
      p.path({{20, 56}, {50, 84}, {80, 56}}, 4, 4, hex(0xcfd3d6)), p.path({{50, 18}, {27, 74}}, 4, 1.6f, kGold), p.path({{50, 18}, {73, 74}}, 4, 1.6f, kGold), p.c(50, 17, 6.5f, kGold);
      break;
    case 25:  // chandlers: a candle
      p.e(50, 24, 7, 13, 0, kFlame), p.e(50, 28, 3.4f, 7, 0, hex(0xfff3c0), true), p.l(50, 37, 50, 44, 1.2f, 1.2f, kDark);
      p.box(41, 43, 59, 74, hex(0xf3e8c8)), p.path({{44, 44}, {44, 55}}, 2.4f, 2.8f, hex(0xfffbea), true), p.e(50, 77, 27, 6, 0, bronze), p.ring(80, 73, 6, 2.2f, bronze);
      break;
    case 26:  // merchants: a purse
      p.g({{42, 34}, {30, 18}, {42, 22}, {50, 15}, {58, 22}, {70, 18}, {58, 34}}, hex(0xa87440)), p.e(50, 60, 30, 26, 0, hex(0xa87440)), p.box(37, 32, 63, 38, kGold);
      p.c(50, 61, 14, kGold, true), p.ring(50, 61, 10, 1.2f, hex(0xa9761c), true), star(p, 50, 61, 7, 4, 0.4f, hex(0xa9761c), true);
      break;
    case 27:  // carters: a wheel
      for (int i = 0; i < 4; ++i) { const float a = (float)i * PI / 4.f, x = std::cos(a) * 32, y = std::sin(a) * 32; p.l(50 - x, 50 - y, 50 + x, 50 + y, 2.8f, 2.8f, hex(0xc89458)); }
      p.ring(50, 50, 31, 5, hex(0xc89458)), p.ring(50, 50, 36, 1.4f, kIron), p.c(50, 50, 9, hex(0xc89458)), p.c(50, 50, 3.6f, kDark, true);
      break;
    case 28:  // watermen: a boat under sail
      p.l(50, 12, 50, 66, 2, 2, kOak), p.g({{54, 16}, {80, 56}, {54, 56}}, kCream), p.g({{46, 22}, {24, 56}, {46, 56}}, hex(0xe0654a));
      p.g({{14, 62}, {86, 62}, {74, 80}, {26, 80}}, hex(0xa8703c)), p.l(18, 67, 82, 67, 1.2f, 1.2f, hex(0xe2b070), true);
      p.path({{12, 85}, {24, 81}, {37, 86}, {50, 81}, {63, 86}, {76, 81}, {88, 85}}, 2, 2, kCream);
      break;
    case 29:  // physicians: mortar and pestle
      p.l(56, 48, 74, 14, 3.4f, 5.4f, kCream), p.g({{22, 44}, {78, 44}, {70, 68}, {58, 76}, {64, 86}, {36, 86}, {42, 76}, {30, 68}}, hex(0x8fc4a4)), p.box(18, 40, 82, 48, hex(0xb4dcc2));
      p.e(50, 60, 5.5f, 11, 35, hex(0x2f6b3a), true), p.l(42, 72, 57, 51, 0.9f, 0.9f, hex(0xb4dcc2), true);
      break;
    case 30:  // priests: the sun
      star(p, 50, 50, 40, 12, 0.62f, kGold), p.c(50, 50, 20, hex(0xffe08a));
      p.c(43, 47, 2.2f, kDark, true), p.c(57, 47, 2.2f, kDark, true), p.arc(50, 51, 9, 30, 150, 1.3f, kDark, true);
      break;
    case 31:  // scriveners: quill and ink
      p.g({{34, 74}, {38, 48}, {54, 24}, {80, 10}, {78, 32}, {64, 54}, {46, 66}}, kCream), p.path({{32, 78}, {46, 54}, {74, 18}}, 1.4f, 0.8f, hex(0x9a8a6a), true);
      p.box(18, 66, 48, 88, hex(0x3e4a66)), p.box(24, 60, 42, 68, hex(0x6c7a9c)), p.l(33, 62, 36, 52, 1.6f, 1.6f, kCream);
      p.path({{56, 84}, {64, 79}, {70, 85}, {78, 79}, {86, 84}}, 1.4f, 1.4f, kCream);
      break;
    case 32:  // lawyers: scales
      p.l(50, 18, 50, 80, 2.6f, 2.6f, kGold), p.box(34, 79, 66, 86, kGold), p.l(20, 28, 80, 28, 2.4f, 2.4f, kGold), p.c(50, 18, 5, kGold);
      for (float x : {24.f, 76.f}) {
        p.l(x, 28, x - 11, 56, 0.8f, 0.8f, kCream), p.l(x, 28, x + 11, 56, 0.8f, 0.8f, kCream);
        p.g({{x - 14, 55}, {x + 14, 55}, {x + 8, 65}, {x - 8, 65}}, kGold);
      }
      break;
    case 33:  // minstrels: a lute
      p.l(56, 44, 80, 18, 3.4f, 3, hex(0x6a4428)), p.l(80, 18, 88, 28, 3, 2.4f, hex(0x6a4428)), p.e(40, 61, 26, 20, -47, hex(0xd99a4e)), p.c(44, 57, 6, kDark, true);
      for (int i = -1; i <= 1; ++i) p.l(28 + (float)i * 2.4f, 73 + (float)i * 2.4f, 78 + (float)i * 1.4f, 20 + (float)i * 1.4f, 0.5f, 0.5f, kCream, true);
      p.l(23, 68, 34, 79, 1.6f, 1.6f, hex(0x6a4428), true);
      break;
    case 34:  // servants: a broom
      p.l(80, 12, 46, 56, 2.8f, 2.8f, kOak), p.g({{40, 46}, {56, 60}, {44, 88}, {30, 84}, {16, 72}, {14, 60}}, hex(0xdcb35a)), p.l(39, 48, 54, 61, 2.6f, 2.6f, kRed);
      for (int i = 0; i < 4; ++i) p.l(40 + (float)i * 3.4f, 55 + (float)i * 2.8f, 20 + (float)i * 6, 69 + (float)i * 5, 0.8f, 0.8f, hex(0x9a7426), true);
      break;
    case 35:  // nobles: a crown
      p.g({{16, 34}, {33, 50}, {50, 22}, {67, 50}, {84, 34}, {77, 76}, {23, 76}}, kGold), p.box(23, 66, 77, 76, hex(0xf6d678), true);
      p.c(16, 32, 5, kGold), p.c(50, 20, 5.4f, kGold), p.c(84, 32, 5, kGold), p.c(50, 71, 3.4f, kRed, true), p.c(35, 71, 2.8f, hex(0x3f7fb8), true), p.c(65, 71, 2.8f, hex(0x3f7fb8), true);
      break;
    case 36:  // the Silent Hand
      p.g({{34, 56}, {66, 56}, {63, 82}, {37, 82}}, kCream), p.path({{37, 58}, {33, 30}}, 5, 4, kCream), p.path({{46, 56}, {45, 20}}, 5, 4, kCream), p.path({{55, 56}, {57, 21}}, 5, 4, kCream), p.path({{63, 58}, {69, 32}}, 4.6f, 3.8f, kCream), p.path({{37, 74}, {20, 56}}, 5, 4, kCream);
      p.g({{50, 80}, {46, 60}, {50, 54}, {54, 60}}, kRed, true), p.box(42, 60, 58, 63, kRed, true);
      break;
    case 37:  // outlaws: a bow
      p.arc(24, 50, 38, -62, 62, 3, hex(0xb07a42)), p.l(42, 17, 42, 83, 0.9f, 0.9f, kCream), p.l(16, 50, 78, 50, 1.6f, 1.6f, hex(0xd8bd8a)), p.g({{76, 42}, {92, 50}, {76, 58}}, kSteel), p.g({{10, 42}, {22, 42}, {28, 50}, {22, 58}, {10, 58}, {16, 50}}, kRed);
      break;
    case 38:  // the Red Lantern
      p.ring(50, 15, 5, 1.8f, kGold), p.box(38, 21, 62, 28, kGold), p.e(50, 50, 28, 23, 0, hex(0xd8342c)), p.e(50, 50, 15, 23, 0, hex(0xf0604a), true), p.e(50, 50, 5, 23, 0, hex(0xffa070), true), p.box(38, 71, 62, 78, kGold), p.l(50, 78, 50, 89, 1.8f, 1.8f, kRed);
      break;
    case 39:  // pirates
      sword(p, {16, 20}, {80, 86}, kSteel, true), sword(p, {84, 20}, {20, 86}, kSteel, true), skull(p, 50, 34, 0.86f, kCream, kDark);
      break;
    case 40:  // smugglers: a chest
      p.g({{18, 48}, {22, 32}, {32, 26}, {68, 26}, {78, 32}, {82, 48}}, hex(0x8a5a32)), p.box(18, 47, 82, 80, hex(0xa56c3c));
      for (float x : {30.f, 70.f}) p.box(x - 3, 27, x + 3, 80, kIron, true);
      p.l(18, 48, 82, 48, 1.6f, 1.6f, kDark, true), p.box(43, 43, 57, 58, kGold), p.c(50, 49, 2.2f, kDark, true), p.box(49, 49, 51, 55, kDark, true);
      break;
    case 41:  // swindlers: dice
      p.g({{14, 36}, {40, 24}, {52, 50}, {26, 62}}, kCream), p.box(50, 50, 80, 80, hex(0xf8f0da));
      for (V q : {V{26, 38}, V{33, 43}, V{40, 48}}) p.c(q.x, q.y, 2.8f, kRed, true);
      for (V q : {V{57, 57}, V{73, 57}, V{65, 65}, V{57, 73}, V{73, 73}}) p.c(q.x, q.y, 2.8f, kDark, true);
      break;
    case 42:  // thieves: a mask
      p.g({{12, 36}, {32, 32}, {50, 40}, {68, 32}, {88, 36}, {84, 56}, {70, 66}, {56, 60}, {50, 54}, {44, 60}, {30, 66}, {16, 56}}, hex(0x4a4058)), p.e(31, 48, 9, 5, 12, kCream, true), p.e(69, 48, 9, 5, -12, kCream, true), p.c(32, 48, 3, kDark, true), p.c(68, 48, 3, kDark, true);
      break;
    default:
      p.g({{24, 20}, {50, 14}, {76, 20}, {76, 50}, {68, 68}, {50, 84}, {32, 68}, {24, 50}}, kCream), p.g({{24, 34}, {36, 18}, {76, 58}, {68, 68}}, kGold, true);
  }
}

// The field each emblem is painted on, dark or light enough to show it.
unsigned guildField(int sign) {
  static const unsigned k[signs::kGuilds + 1] = {
      0x2f4f86, 0x8c2f2a, 0x27406c, 0x74271f, 0x3f6b34, 0x6e3420, 0x2f5a4a, 0x3a2f78, 0x3c3350, 0x1f5c5c, 0x2b4a3a,  // government .. adventurer
      0x2f4a7a, 0x2f5a36, 0xdcc79a, 0x1f4468, 0xe2d3a4, 0x26325e, 0x6a3a2a, 0x6a2f62, 0x33512f, 0xd8c08c, 0x4a2350,   // bakers .. goldsmiths
      0x33373f, 0x2a3f66, 0x5a2f2a, 0x4a2f5a, 0x1f5a50, 0x3a5232, 0x2a6a94, 0x34465c, 0x2c5aa0, 0x7a3a30, 0x3a2f4a,   // founders .. lawyers
      0x7a2f52, 0x44603f, 0x6e2238, 0x1f1c24, 0x4a5a2c, 0x3a1a2a, 0x24262c, 0x35525c, 0x3f5f3a, 0xb09a5c, 0x3a5a7a};  // musicians .. thieves, no emblem
  return k[std::clamp(sign, 0, signs::kGuilds)];
}

// ---- what the alehouses are named after; m is the main colour
void legs(Pen& p, std::initializer_list<float> xs, float y0, float y1, float r0, float r1, Ink m) {
  for (float x : xs) p.l(x, y0, x - 1, y1, r0, r1, m);
}

void tavernCharge(Pen& p, int charge, Ink m) {
  using namespace signs;
  const bool black = m.r + m.g + m.b < 200.f;
  const Ink d = mul(m, black ? 1.7f : 0.72f), eye = black ? kCream : kDark;
  switch (charge) {
    case Lamb: {
      legs(p, {40, 49, 64, 72}, 60, 82, 3.4f, 2.8f, d);
      p.e(80, 52, 5, 8, -30, m), p.e(56, 51, 23, 15, 0, m);
      for (int i = 0; i < 10; ++i) { const float a = (float)i * 0.628f; p.c(56 + std::cos(a) * 20, 51 + std::sin(a) * 12, 6, m); }
      for (V q : {V{46, 48}, V{57, 45}, V{67, 50}, V{51, 57}, V{62, 58}}) p.arc(q.x, q.y, 4, 20, 200, 1, d, true);
      p.e(37, 36, 7, 3.4f, 25, d), p.l(31, 38, 20, 46, 8, 5, d), p.c(32, 33, 6.4f, m), p.c(26, 40, 1.8f, eye, true);
      break;
    }
    case Boar:
      for (int i = 0; i < 7; ++i) p.g({{32 + (float)i * 6, 38}, {36 + (float)i * 6, 24 + std::fabs((float)i - 1.5f) * 1.6f}, {40 + (float)i * 6, 38}}, d);
      legs(p, {38, 47, 66, 74}, 58, 80, 4.6f, 2.8f, d);
      p.path({{79, 48}, {87, 43}, {84, 37}}, 1.6f, 1.2f, d), p.e(58, 50, 24, 15, 4, m), p.c(42, 47, 15, m), p.l(34, 50, 15, 60, 11, 5.4f, m), p.g({{34, 40}, {38, 27}, {44, 38}}, d);
      p.path({{22, 63}, {17, 57}, {18, 50}}, 2, 1, kCream), p.c(28, 48, 2, eye, true), p.c(13, 60, 1.4f, eye, true);
      break;
    case Hart:
      for (float s : {0.f, 7.f}) p.path({{31 + s, 34}, {30 + s * 1.7f, 22}, {24 + s * 3.4f, 12}}, 1.8f, 1.2f, kCream), p.l(30 + s * 1.6f, 24, 20 + s * 3.4f, 21, 1.5f, 1, kCream), p.l(29 + s * 2, 19, 34 + s * 2, 11, 1.5f, 1, kCream);
      legs(p, {44, 51, 70, 77}, 60, 87, 3, 1.8f, d);
      p.l(80, 52, 86, 47, 3, 2, kCream), p.e(61, 55, 21, 11, -4, m), p.l(46, 54, 35, 38, 8, 5.4f, m), p.l(34, 37, 20, 43, 5.4f, 3, m), p.e(43, 34, 6, 2.6f, -20, d), p.c(30, 37, 1.6f, eye, true);
      break;
    case Anchor:
      p.ring(50, 19, 7, 2.6f, m), p.l(50, 27, 50, 80, 3.4f, 3.8f, m), p.l(31, 34, 69, 34, 3, 3, d);
      p.arc(50, 50, 31, 15, 165, 3.6f, m), p.g({{88, 60}, {70, 58}, {85, 44}}, m), p.g({{12, 60}, {30, 58}, {15, 44}}, m);
      p.path({{57, 22}, {66, 28}, {60, 42}, {44, 52}, {40, 66}, {52, 74}}, 1.5f, 1.5f, kCream);
      break;
    case Plough:
      p.l(12, 46, 72, 56, 3.4f, 3.8f, m), p.path({{52, 66}, {70, 48}, {88, 26}}, 3, 2.6f, m), p.path({{60, 68}, {76, 54}, {92, 38}}, 2.8f, 2.4f, d);
      p.l(36, 50, 32, 70, 2, 1.4f, kSteel), p.g({{20, 78}, {48, 56}, {66, 62}, {70, 76}, {46, 82}}, kSteel), p.ring(20, 62, 9, 2.4f, d), p.l(20, 50, 20, 62, 2, 2, d);
      p.path({{10, 88}, {30, 86}, {50, 89}, {70, 86}, {90, 88}}, 1.8f, 1.8f, hex(0x7a5230));
      break;
    case Goose:
      for (float x : {52.f, 62.f}) p.l(x, 66, x, 82, 1.8f, 1.8f, kFlame), p.g({{x + 2, 80}, {x - 9, 86}, {x + 4, 86}}, kFlame);
      p.g({{70, 48}, {92, 38}, {84, 60}}, m), p.e(58, 56, 24, 14, 6, m), p.path({{42, 56}, {33, 46}, {31, 34}, {34, 24}}, 8, 4.6f, m), p.c(33, 22, 6.4f, m), p.g({{29, 18}, {13, 24}, {29, 27}}, kFlame);
      p.e(64, 53, 15, 7, 10, d, true), p.e(62, 50, 14, 5.4f, 10, m, true), p.c(31, 21, 1.6f, eye, true);
      break;
    case Friar:
      p.g({{34, 44}, {66, 44}, {80, 88}, {20, 88}}, m), p.e(50, 34, 20, 19, 0, d), p.e(50, 33, 13, 14, 0, hex(0xe6b48e));
      p.arc(50, 30, 12.5f, 188, 352, 3, hex(0x6a4226), true), p.arc(50, 38, 8, 20, 160, 2, hex(0x8a5a36), true), p.c(45, 32, 1.6f, kDark, true), p.c(55, 32, 1.6f, kDark, true), p.c(50, 36, 2.4f, hex(0xd87a62), true), p.arc(50, 37, 4, 30, 150, 0.9f, kDark, true);
      p.l(32, 66, 48, 61, 5.4f, 4.6f, d), p.l(68, 66, 52, 61, 5.4f, 4.6f, d), p.c(50, 60, 5, hex(0xe6b48e)), p.l(27, 73, 73, 73, 1.6f, 1.6f, kCream, true), p.l(57, 73, 59, 86, 1.4f, 1.4f, kCream, true);
      break;
    case Bell:
      p.ring(50, 17, 6, 2.6f, d), p.c(50, 80, 6, d), p.g({{41, 23}, {59, 23}, {66, 32}, {69, 54}, {82, 74}, {18, 74}, {31, 54}, {34, 32}}, m), p.l(21, 72, 79, 72, 3.6f, 3.6f, m);
      p.l(32, 52, 68, 52, 1.4f, 1.4f, d, true), p.l(26, 64, 74, 64, 1.4f, 1.4f, d, true), p.path({{42, 30}, {39, 48}}, 1.8f, 1.8f, mul(m, 1.25f), true);
      break;
    case Bear:
      legs(p, {36, 48, 68, 78}, 56, 80, 6.6f, 5, d);
      p.e(60, 47, 24, 15, 0, m), p.c(43, 44, 15, m), p.c(33, 28, 4.6f, d), p.c(27, 38, 11, m), p.l(22, 41, 12, 45, 6, 3.8f, d), p.c(23, 36, 1.9f, eye, true), p.c(9.5f, 43.5f, 2.2f, kDark);
      p.path({{33, 45}, {38, 52}}, 2, 2, kRed, true);
      break;
    case Barrel:
      p.g({{30, 16}, {70, 16}, {79, 34}, {82, 50}, {79, 66}, {70, 84}, {30, 84}, {21, 66}, {18, 50}, {21, 34}}, m), p.e(50, 17, 20, 5, 0, d);
      for (int i = -2; i <= 2; ++i) { const float x = (float)i; p.path({{50 + x * 8, 24}, {50 + x * 12, 50}, {50 + x * 8, 83}}, 0.8f, 0.8f, d, true); }
      p.arc(50, -26, 60, 63.5f, 116.5f, 2, kIron, true), p.arc(50, 14, 60, 63.5f, 116.5f, 2, kIron, true), p.c(50, 52, 4, kDark, true);
      break;
    case Wheatsheaf:
      for (int i = -3; i <= 3; ++i) {
        const float t = (float)i, x = 50 + t * 11, y = 18 + std::fabs(t) * 4.5f;
        p.l(50 + t * 2, 58, x, y + 8, 1.6f, 1.4f, d), p.l(50 + t * 2, 58, 50 + t * 7, 86, 1.8f, 1.8f, m);
        for (int k = 0; k < 4; ++k) { const float s = (float)k * 6, cx = x - t * 1.6f * (float)k; p.e(cx - 2.6f, y + s, 2.5f, 4.2f, -22, m), p.e(cx + 2.6f, y + s, 2.5f, 4.2f, 22, m); }
      }
      p.l(41, 58, 59, 58, 3.6f, 3.6f, kRed);
      break;
    default:  // Heron
      p.l(54, 58, 52, 88, 1.6f, 1.6f, kFlame), p.path({{60, 58}, {68, 70}, {60, 78}}, 1.6f, 1.4f, kFlame);
      p.g({{66, 42}, {90, 62}, {62, 60}}, d), p.e(58, 50, 18, 11, 24, m), p.path({{46, 46}, {36, 40}, {38, 30}, {43, 24}, {40, 17}}, 5, 3.2f, m), p.c(39, 17, 5, m), p.g({{36, 13}, {9, 21}, {37, 21}}, kGold);
      p.path({{41, 13}, {52, 14}, {59, 20}}, 1.6f, 0.8f, black ? d : kDark), p.e(62, 51, 13, 5, 26, d, true), p.c(37, 16, 1.4f, eye, true);
      break;
  }
}

Ink ownColour(int charge) {
  static const unsigned k[signs::kCharges] = {0xf0e6d0, 0xb0764e, 0xcf8c4c, 0x9aa3ae, 0xa8733f, 0xf4f0e6, 0xa26e44, 0xd69c42, 0xb27a48, 0xb07a42, 0xe2b244, 0x8fa8bc};
  return hex(k[charge]);
}

struct Coat { Ink field, figure; bool own; };
Coat mannerCoat(int manner) {
  switch (manner) {
    case signs::Golden: return {hex(0x1f3d7a), hex(0xf0bc3c), false};
    case signs::Black: return {hex(0xe6d3a0), hex(0x2c282c), false};
    case signs::White: return {hex(0x2a5c3c), hex(0xf6f2e8), false};
    case signs::Red: return {hex(0xecdcae), hex(0xc0342a), false};
    case signs::Silver: return {hex(0x6e1f2c), hex(0xc6d0d8), false};
    case signs::Blue: return {hex(0xf0d890), hex(0x2f62b0), false};
    case signs::Merry: return {hex(0x3f7a44), {}, true};
    case signs::Crooked: return {hex(0x3c4a5c), {}, true};
    case signs::Old: return {hex(0x4c5a4a), {}, true};
    case signs::Laughing: return {hex(0x3f82ac), {}, true};
    case signs::Sleeping: return {hex(0x2a3878), {}, true};
    default: return {hex(0x7c2a2c), {}, true};
  }
}

// What tells the merry, the laughing, the sleeping and the drunken ones apart.
void mannerToken(Pen& p, int manner) {
  if (manner == signs::Merry)
    for (V q : {V{13, 13}, V{87, 13}, V{13, 87}, V{87, 87}}) {
      for (int i = 0; i < 5; ++i) p.c(q.x + std::cos((float)i * 1.2566f) * 4.2f, q.y + std::sin((float)i * 1.2566f) * 4.2f, 3.4f, hex(0xf2788a));
      p.c(q.x, q.y, 2.8f, kGold, true);
    }
  else if (manner == signs::Laughing) {
    star(p, 84, 17, 14, 10, 0.66f, kGold), p.c(84, 17, 8, hex(0xffe08a), true);
    p.c(81, 15, 1.2f, kDark, true), p.c(87, 15, 1.2f, kDark, true), p.arc(84, 17, 4.4f, 10, 170, 1, kDark, true);
  } else if (manner == signs::Sleeping) moon(p, 83, 17, 9, hex(0xf4e3a0)), star(p, 13, 14, 5, 4, 0.36f, kCream), star(p, 66, 11, 3.6f, 4, 0.36f, kCream);
  else if (manner == signs::Drunken) tankard(p, 84, 82, 0.42f);
}

}  // namespace

void paintSign(Image& im, int ox, int oy, int size, int sign) {
  const bool tavern = sign >= signs::kFirstTavern;
  const int manner = tavern ? (sign - signs::kFirstTavern) / signs::kCharges : -1, charge = tavern ? (sign - signs::kFirstTavern) % signs::kCharges : -1;
  const Coat coat = tavern ? mannerCoat(manner) : Coat{hex(guildField(sign)), {}, false};
  Pen pen(size, coat.field);
  if (manner == signs::Crooked) pen.turn = 0.30f;
  for (int pass = 0; pass < 2; ++pass) {
    pen.outline = pass == 0;
    if (tavern) tavernCharge(pen, charge, coat.own ? ownColour(charge) : coat.figure);
    else guildEmblem(pen, sign);
  }
  pen.turn = 0;
  for (int pass = 0; pass < 2; ++pass) pen.outline = pass == 0, mannerToken(pen, manner);

  // a wooden rim with a painted line inside it, and paint that has seen some weather
  const float worn = manner == signs::Old ? 1.f : 0.f, light = coat.field.r + coat.field.g + coat.field.b;
  const Ink line = light > 420.f ? hex(0x6e2a22) : hex(0xd8b050);
  const uint32_t seed = (uint32_t)sign * 977u + 5u;
  auto noise = [&](float x, float y, uint32_t s) {
    const int i = (int)std::floor(x), j = (int)std::floor(y);
    const float fx = x - (float)i, fy = y - (float)j;
    return (hashFloat(i, j, s) * (1 - fx) + hashFloat(i + 1, j, s) * fx) * (1 - fy) + (hashFloat(i, j + 1, s) * (1 - fx) + hashFloat(i + 1, j + 1, s) * fx) * fy;
  };
  auto* out = (Color*)im.data;
  for (int j = 0; j < size; ++j)
    for (int i = 0; i < size; ++i) {
      const float x = ((float)i + 0.5f) * 100.f / (float)size, y = ((float)j + 0.5f) * 100.f / (float)size, edge = std::min(std::min(x, y), std::min(100.f - x, 100.f - y));
      Ink c = pen.at(i, j);
      const bool bare = (c.r == coat.field.r && c.g == coat.field.g && c.b == coat.field.b);
      const float grain = noise(x * 0.9f, y * 0.06f, seed), blotch = noise(x * 0.09f, y * 0.09f, seed + 1);
      if (bare && edge > 5.8f && edge < 7.4f) c = line;
      float k = 0.90f + 0.10f * grain + 0.08f * blotch;
      if (worn > 0.f) {
        const float grey = (c.r + c.g + c.b) / 3.f;
        c = {c.r * 0.72f + grey * 0.14f + 18, c.g * 0.72f + grey * 0.14f + 15, c.b * 0.72f + grey * 0.14f + 11};
        if (noise(x * 0.5f, y * 0.16f, seed + 2) + 0.35f * grain > 0.98f) c = hex(0x8c7354);  // the wood shows through
      }
      if (edge < 4.6f) c = hex(0x6b4a30), k = 0.8f + 0.35f * noise(x * (x < 5 || x > 95 ? 1.4f : 0.1f), y * (x < 5 || x > 95 ? 0.1f : 1.4f), seed + 3);
      if (edge > 4.f && edge < 5.2f) k *= 0.6f;
      auto b = [&](float v) { return (unsigned char)std::clamp(v * k, 0.f, 255.f); };
      out[(size_t)(oy + j) * (size_t)im.width + (size_t)(ox + i)] = {b(c.r), b(c.g), b(c.b), 255};
    }
}
