#include "game/lettering.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/rng.h"

namespace lettering {
namespace {

// The strokes of each letter: pairs of hexadecimal x and y, y downwards from 0 to c (12), a space between strokes.
struct Glyph { char c; int w; const char* strokes; };
const Glyph kGlyphs[] = {
    {'A', 8, "0c408c 1878"}, {'B', 7, "000c 004061644606 46787a5c0c"}, {'C', 8, "82603003093c6c8a"}, {'D', 8, "000c 005083895c0c"},
    {'E', 6, "60000c6c 0656"}, {'F', 6, "60000c 0656"}, {'G', 8, "82603003093c5c8a8757"}, {'H', 7, "000c 707c 0676"}, {'I', 1, "000c"},
    {'J', 5, "505a3c1c0a"}, {'K', 7, "000c 7007 347c"}, {'L', 6, "000c6c"}, {'M', 8, "0c0048808c"}, {'N', 8, "0c008c80"},
    {'O', 9, "306093996c3c090330"}, {'P', 7, "0c005072745707"}, {'Q', 9, "306093996c3c090330 689c"}, {'R', 7, "0c005072745707 377c"},
    {'S', 7, "72502002042656787a5c2c0a"}, {'T', 8, "0080 404c"}, {'U', 8, "00092c6c8980"}, {'V', 8, "004c80"}, {'W', 10, "002c528ca0"},
    {'X', 8, "008c 800c"}, {'Y', 8, "004680 464c"}, {'Z', 8, "00800c8c"}, {'0', 7, "205073795c2c090320"}, {'1', 3, "02303c"},
    {'2', 7, "03205072740c7c"}, {'3', 7, "02205072745636 56787a5c2c0a"}, {'4', 7, "5c500878"}, {'5', 7, "70000555777a5c2c0a"},
    {'6', 7, "602003092c5c7a78562608"}, {'7', 7, "00703c"}, {'8', 7, "205072745626040220 26080a2c5c7a7856"}, {'9', 7, "1c5c7973502002042656 74"},
    {'\'', 1, "1003"}, {',', 1, "1b0e"}, {'.', 1, "0b0c"}, {'-', 4, "0747"}};
constexpr float kGap = 2.9f, kSpace = 4.2f, kHigh = 12.f;

const Glyph* glyph(char c) {
  const char up = (char)std::toupper((unsigned char)c);
  for (const Glyph& g : kGlyphs)
    if (g.c == up) return &g;
  return nullptr;
}
int hexOf(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

Color blend(Color a, Color b, float t) {
  auto m = [&](unsigned char p, unsigned char q) { return (unsigned char)std::lround((float)p + ((float)q - (float)p) * t); };
  return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
}

}  // namespace

float width(const std::string& text, float height) {
  float w = 0;
  for (char c : text) {
    const Glyph* g = glyph(c);
    w += g ? (float)g->w + kGap : kSpace;
  }
  return std::max(0.f, w - kGap) * height / kHigh;
}

void paint(Image& im, const std::string& text, float x, float y, float height, Color c) {
  const float k = height / kHigh;
  const int pad = (int)std::ceil(2.5f * k) + 1, W = (int)std::ceil(width(text, height)) + 2 * pad, H = (int)std::ceil(height + 2.f * k) + 2 * pad;
  const int x0 = (int)std::floor(x) - pad, y0 = (int)std::floor(y) - pad;
  std::vector<float> ink((size_t)W * (size_t)H, 0.f);  // where strokes meet the paint is no thicker
  auto stroke = [&](float ax, float ay, float bx, float by, float half) {
    const float m = half + 1.f, dx = bx - ax, dy = by - ay, l2 = std::max(1e-4f, dx * dx + dy * dy);
    for (int j = std::max(0, (int)(std::min(ay, by) - m)); j <= std::min(H - 1, (int)(std::max(ay, by) + m)); ++j)
      for (int i = std::max(0, (int)(std::min(ax, bx) - m)); i <= std::min(W - 1, (int)(std::max(ax, bx) + m)); ++i) {
        const float px = (float)i + 0.5f, py = (float)j + 0.5f, t = std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.f, 1.f);
        float& q = ink[(size_t)j * (size_t)W + (size_t)i];
        q = std::max(q, std::clamp(half + 0.5f - std::hypot(px - ax - dx * t, py - ay - dy * t), 0.f, 1.f));
      }
  };
  float at = x - (float)x0;
  const float top = y - (float)y0;
  for (char ch : text) {
    const Glyph* g = glyph(ch);
    if (!g) {
      at += kSpace * k;
      continue;
    }
    std::vector<Vector2> line;
    auto put = [&] {
      for (size_t i = 0; i + 1 < line.size(); ++i) {
        const Vector2 a = line[i], b = line[i + 1];
        const float steep = std::fabs(b.y - a.y) / std::max(1e-3f, std::hypot(b.x - a.x, b.y - a.y));  // a broad brush: upright strokes are the thick ones
        stroke(at + a.x * k, top + a.y * k, at + b.x * k, top + b.y * k, (0.55f + 0.4f * steep) * k);
      }
      for (int end = 0; end < 2 && line.size() > 1; ++end) {  // serifs
        const Vector2 a = end ? line.back() : line.front(), b = end ? line[line.size() - 2] : line[1];
        if ((a.y == 0.f || a.y == kHigh) && std::fabs(b.y - a.y) > 4.f) stroke(at + (a.x - 1.3f) * k, top + a.y * k, at + (a.x + 1.3f) * k, top + a.y * k, 0.45f * k);
      }
      line.clear();
    };
    for (const char* s = g->strokes; *s;) {
      if (*s == ' ') {
        put(), ++s;
        continue;
      }
      line.push_back({(float)hexOf(s[0]), (float)hexOf(s[1])}), s += 2;
    }
    put();
    at += ((float)g->w + kGap) * k;
  }
  auto* out = (Color*)im.data;
  for (int j = 0; j < H; ++j)
    for (int i = 0; i < W; ++i) {
      const int px = x0 + i, py = y0 + j;
      const float q = ink[(size_t)j * (size_t)W + (size_t)i];
      if (q <= 0.f || px < 0 || py < 0 || px >= im.width || py >= im.height) continue;
      Color& to = out[(size_t)py * (size_t)im.width + (size_t)px];
      to = blend(to, c, q * (0.82f + 0.18f * hashFloat(px / 2, py / 2, 31)));  // weathered
    }
}

void plank(Image& im, int x, int y, int w, int h, Color c, unsigned seed) {
  auto* out = (Color*)im.data;
  auto smooth = [&](float u, float v) {
    const int i = (int)std::floor(u), j = (int)std::floor(v);
    const float fx = u - (float)i, fy = v - (float)j;
    return (hashFloat(i, j, seed) * (1 - fx) + hashFloat(i + 1, j, seed) * fx) * (1 - fy) + (hashFloat(i, j + 1, seed) * (1 - fx) + hashFloat(i + 1, j + 1, seed) * fx) * fy;
  };
  for (int j = 0; j < h; ++j)
    for (int i = 0; i < w; ++i) {
      const int edge = std::min(std::min(i, w - 1 - i), std::min(j, h - 1 - j));
      float k = 0.84f + 0.2f * smooth((float)i * 0.02f, (float)j * 0.45f) + 0.08f * smooth((float)i * 0.01f, (float)j * 0.05f);
      if (edge < 3) k *= 0.62f;
      auto b = [&](unsigned char v) { return (unsigned char)std::clamp((float)v * k, 0.f, 255.f); };
      out[(size_t)(y + j) * (size_t)im.width + (size_t)(x + i)] = {b(c.r), b(c.g), b(c.b), 255};
    }
}

}  // namespace lettering
