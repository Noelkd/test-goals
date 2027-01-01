#include "game/foliage.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/rng.h"
#include "raymath.h"
#include "rlgl.h"

namespace {

constexpr int kCols = 4, kRows = 4, kCell = 256;
enum Cell { C_oak = 0, C_pine, C_birch, C_bush, C_bark, C_birchBark, C_grass, C_corn, C_green_corn };
constexpr int kInstPos = 9, kInstTurn = 10;  // vertex attributes per plant

// ---------------------------------------------------------------- the texture

struct Paint {
  Color* px;
  int ox, oy;
  void dot(int x, int y, Color c) {
    if (x >= 0 && y >= 0 && x < kCell && y < kCell) px[(oy + y) * kCols * kCell + ox + x] = c;
  }
  // a leaf: pointed at both ends, lighter on one half, with a rib
  void leaf(float x, float y, float a, float len, float wide, Color c) {
    const float ca = std::cos(a), sa = std::sin(a);
    for (float t = 0; t <= len; t += 0.6f)
      for (float q = -wide; q <= wide; q += 0.6f) {
        const float u = t / len, w = wide * std::sin(std::pow(u, 0.75f) * PI);
        if (std::fabs(q) > w) continue;
        const float k = std::fabs(q) < 0.5f ? 0.78f : (q < 0 ? 1.08f : 0.92f);
        dot((int)(x + ca * t - sa * q), (int)(y + sa * t + ca * q), shade(c, k));
      }
  }
  static Color shade(Color c, float k) {
    auto f = [&](unsigned char v) { return (unsigned char)std::clamp((float)v * k, 0.f, 255.f); };
    return {f(c.r), f(c.g), f(c.b), 255};
  }
  void stick(float x0, float y0, float x1, float y1, float r0, float r1, Color c) {
    const float len = std::hypot(x1 - x0, y1 - y0);
    for (float t = 0; t <= len; t += 0.5f) {
      const float k = t / std::max(len, 1.f), r = r0 + (r1 - r0) * k;
      for (float q = -r; q <= r; q += 0.5f) dot((int)(x0 + (x1 - x0) * k - (y1 - y0) / len * q), (int)(y0 + (y1 - y0) * k + (x1 - x0) / len * q), shade(c, 1.f - 0.25f * q / std::max(r, 0.5f)));
    }
  }
};

Color mixc(Color a, Color b, float t) {
  auto f = [&](unsigned char x, unsigned char y) { return (unsigned char)(x + (y - x) * t); };
  return {f(a.r, b.r), f(a.g, b.g), f(a.b, b.b), 255};
}

void paintCells(Image& im) {
  Color* all = (Color*)im.data;
  Rng rng = Rng::fromSeed(90210, 4);
  auto cell = [&](int c) { return Paint{all, (c % kCols) * kCell, (c / kCols) * kCell}; };
  struct Leafy { int cell; Color dark, light, twig; float len, wide; int n; float spread; };
  // empty pixels carry the colour of the leaves, so that no pale rim shows when they are blurred
  auto ground = [&](int c, Color col) {
    Paint p = cell(c);
    for (int y = 0; y < kCell; ++y)
      for (int x = 0; x < kCell; ++x) p.dot(x, y, Color{col.r, col.g, col.b, 0});
  };
  for (const Leafy& l : {Leafy{C_oak, {52, 70, 32, 255}, {112, 128, 62, 255}, {74, 58, 42, 255}, 25, 7.5f, 430, 118},
                         Leafy{C_birch, {88, 104, 46, 255}, {158, 160, 84, 255}, {96, 80, 62, 255}, 17, 6.0f, 420, 116},
                         Leafy{C_bush, {58, 78, 42, 255}, {120, 132, 74, 255}, {82, 64, 46, 255}, 20, 5.0f, 470, 120}}) {
    ground(l.cell, mixc(l.dark, l.light, 0.35f));
    Paint p = cell(l.cell);
    for (int k = 0; k < 9; ++k) {
      const float a = (float)k / 9 * 2 * PI + rng.f();
      p.stick(128, 128, 128 + std::cos(a) * 92, 128 + std::sin(a) * 92, 2.2f, 0.7f, l.twig);
    }
    for (int k = 0; k < l.n; ++k) {
      const float a = rng.f() * 2 * PI, lump = 0.80f + 0.20f * std::sin(a * 5.f + 1.f), r = std::sqrt(rng.f()) * (l.spread - l.len * 0.7f) * lump, late = (float)k / (float)l.n;
      const Color c = mixc(l.dark, l.light, std::clamp(late * 0.85f + rng.range(-0.25f, 0.2f), 0.f, 1.f));
      p.leaf(128 + std::cos(a) * r, 128 + std::sin(a) * r, a + rng.range(-1.1f, 1.1f), l.len * rng.range(0.7f, 1.15f), l.wide * rng.range(0.8f, 1.1f), c);
    }
  }
  {  // a spray of pine: the branch runs from the bottom to the top of the cell
    ground(C_pine, {48, 66, 46, 255});
    Paint p = cell(C_pine);
    p.stick(128, 255, 128, 14, 4, 1, {82, 62, 46, 255});
    for (int k = 0; k < 40; ++k) {
      const float t = (float)k / 40, y = 246 - 226 * t, side = k & 1 ? 1.f : -1.f, len = (112 * std::pow(1.f - t, 0.75f) + 12) * rng.range(0.8f, 1.05f), a = -PI * 0.5f + side * rng.range(0.85f, 1.15f);
      const float x1 = 128 + std::cos(a) * len, y1 = y + std::sin(a) * len;
      p.stick(128, y, x1, y1, 1.6f, 0.6f, {78, 62, 44, 255});
      for (float q = 0.05f; q < 1.f; q += 2.6f / len)
        for (float s : {-1.f, 1.f}) {
          const float b = a + s * rng.range(0.4f, 0.85f), nl = rng.range(9.f, 16.f), bx = 128 + (x1 - 128) * q, by = y + (y1 - y) * q;
          p.stick(bx, by, bx + std::cos(b) * nl, by + std::sin(b) * nl, 0.9f, 0.5f, mixc({38, 58, 42, 255}, {92, 112, 74, 255}, rng.f() * (0.4f + 0.6f * q)));
        }
    }
  }
  {
    Paint bark = cell(C_bark), birch = cell(C_birchBark);
    for (int y = 0; y < kCell; ++y)
      for (int x = 0; x < kCell; ++x) {
        const float g = hashFloat(x / 5, y / 26, 1) * 0.28f + hashFloat((x + 2) / 3, y / 13, 2) * 0.22f + hashFloat(x, y, 3) * 0.10f, crack = std::fabs(std::sin(x * 0.196f + 1.7f * std::sin(y * 0.0245f * 2.f))) < 0.22f ? 0.24f : 0.f;
        const unsigned char v = (unsigned char)std::clamp((0.50f + g - crack) * 255.f, 0.f, 255.f);
        bark.dot(x, y, {v, v, v, 255});
        const unsigned char w = (unsigned char)(214 + 34 * hashFloat(x / 9, y / 3, 5));
        birch.dot(x, y, {w, (unsigned char)(w - 5), (unsigned char)(w - 14), 255});
      }
    for (int k = 0; k < 60; ++k) {
      const float x = rng.f() * kCell, y = rng.f() * kCell, len = rng.range(8, 44);
      birch.stick(x, y, x + len, y + rng.range(-2, 2), rng.range(0.7f, 2.6f), 0.5f, {66, 60, 56, 255});
    }
  }
  for (int c : {(int)C_grass, (int)C_corn, (int)C_green_corn}) {
    const bool corn = c != C_grass, green = c == C_green_corn;
    const Color dark = green ? Color{70, 92, 44, 255} : corn ? Color{146, 118, 58, 255} : Color{72, 86, 40, 255}, light = green ? Color{138, 156, 76, 255} : corn ? Color{214, 184, 106, 255} : Color{142, 144, 78, 255};
    ground(c, mixc(dark, light, 0.4f));
    Paint p = cell(c);
    for (int k = 0; k < (corn ? 34 : 70); ++k) {
      const float x = rng.range(26, 230), h = corn ? rng.range(170, 226) : rng.range(70, 235) * (1.f - std::fabs(x - 128) / 210.f), lean = rng.range(-0.22f, 0.22f) + (x - 128) * 0.0016f;
      const Color col = mixc(dark, light, std::clamp((float)k / (corn ? 34.f : 70.f) + rng.range(-0.3f, 0.2f), 0.f, 1.f));
      float px = x, py = 255;
      for (int i = 1; i <= 10; ++i) {
        const float t = (float)i / 10, nx = x + lean * h * t * t * (corn ? 0.5f : 1.4f), ny = 255 - h * t;
        p.stick(px, py, nx, ny, (corn ? 1.5f : 2.6f) * (1.05f - t) + 0.6f, (corn ? 1.5f : 2.6f) * (1.05f - t) + 0.4f, col);
        px = nx, py = ny;
      }
      if (corn)
        for (int i = 0; i < 9; ++i) p.leaf(px, py + (float)i * 4.f - 6.f, -PI * 0.5f + (i & 1 ? 0.5f : -0.5f), 11, 2.6f, light);
    }
  }
}

// ---------------------------------------------------------------- meshes, one unit tall

struct Shaper {
  std::vector<float> pos, uv, nrm;
  std::vector<unsigned char> col;
  std::vector<unsigned short> idx;

  int vert(Vector3 p, Vector3 n, float u, float v, int cell, Vector3 c, float sway) {
    const float e = 1.f / kCell;
    pos.insert(pos.end(), {p.x, p.y, p.z});
    nrm.insert(nrm.end(), {n.x, n.y, n.z});
    uv.insert(uv.end(), {((float)(cell % kCols) + e + (1 - 2 * e) * u) / kCols, ((float)(cell / kCols) + e + (1 - 2 * e) * v) / kRows});
    auto b = [](float f) { return (unsigned char)std::clamp(f * 255.f, 0.f, 255.f); };
    col.insert(col.end(), {b(c.x), b(c.y), b(c.z), b(sway)});  // alpha: how much it moves in the wind
    return (int)(pos.size() / 3) - 1;
  }
  void quad(int a, int b, int c, int d) {
    for (int i : {a, b, c, a, c, d}) idx.push_back((unsigned short)i);
  }
  void limb(Vector3 p, Vector3 q, float r0, float r1, int sides, int cell, Vector3 c) {
    const Vector3 d = Vector3Normalize(Vector3Subtract(q, p));
    const Vector3 a = Vector3Normalize(Vector3CrossProduct(d, std::fabs(d.x) < 0.8f ? Vector3{1, 0, 0} : Vector3{0, 0, 1})), b = Vector3CrossProduct(d, a);
    const float len = std::clamp(Vector3Distance(p, q) * 1.6f, 0.2f, 1.f);
    int prev0 = 0, prev1 = 0;
    for (int i = 0; i <= sides; ++i) {
      const float t = (float)i / (float)sides * 2 * PI;
      const Vector3 n = Vector3Add(Vector3Scale(a, std::cos(t)), Vector3Scale(b, std::sin(t)));
      const int v0 = vert(Vector3Add(p, Vector3Scale(n, r0)), n, (float)i / (float)sides, 1.f, cell, c, 0), v1 = vert(Vector3Add(q, Vector3Scale(n, r1)), n, (float)i / (float)sides, 1.f - len, cell, c, 0);
      if (i) quad(prev0, v0, v1, prev1);
      prev0 = v0, prev1 = v1;
    }
  }
  // a square of leaves facing roughly away from the middle of the crown
  void card(Vector3 at, Vector3 centre, float size, int cell, Vector3 c, Rng& rng) {
    const Vector3 out = Vector3Normalize(Vector3Add(Vector3Subtract(at, centre), {0, 0.02f, 0}));
    // mostly upright: cards lying flat would be seen edge-on from the ground
    const Vector3 face = Vector3Normalize({out.x + rng.range(-0.6f, 0.6f), out.y * 0.35f + rng.range(-0.25f, 0.25f), out.z + rng.range(-0.6f, 0.6f)});
    const float spin = rng.f() * 2 * PI;
    const Vector3 a0 = Vector3Normalize(Vector3CrossProduct(face, std::fabs(face.y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0})), b0 = Vector3CrossProduct(face, a0);
    const Vector3 a = Vector3Add(Vector3Scale(a0, std::cos(spin) * size * 0.5f), Vector3Scale(b0, std::sin(spin) * size * 0.5f));
    const Vector3 b = Vector3Add(Vector3Scale(a0, -std::sin(spin) * size * 0.5f), Vector3Scale(b0, std::cos(spin) * size * 0.5f));
    int v[4];
    for (int k = 0; k < 4; ++k) {
      const float sa = (k == 1 || k == 2) ? 1.f : -1.f, sb = k >= 2 ? 1.f : -1.f;
      const Vector3 p = Vector3Add(at, Vector3Add(Vector3Scale(a, sa), Vector3Scale(b, sb)));
      v[k] = vert(p, Vector3Normalize(Vector3Add(Vector3Normalize(Vector3Subtract(p, centre)), {0, 0.35f, 0})), sa * 0.5f + 0.5f, 0.5f - sb * 0.5f, cell, c, 0.6f);
    }
    quad(v[0], v[1], v[2], v[3]);
  }
  void crown(Vector3 centre, Vector3 r, int n, float size, int cell, Rng& rng) {
    for (int k = 0; k < n; ++k) {
      const float y = 1.f - 2.f * ((float)k + 0.5f) / (float)n, a = (float)k * 2.39996f + rng.f() * 0.6f, q = std::sqrt(std::max(0.f, 1 - y * y)), in = rng.range(0.55f, 0.98f);
      const Vector3 at{centre.x + r.x * q * std::cos(a) * in, centre.y + r.y * y * in, centre.z + r.z * q * std::sin(a) * in};
      const float light = 0.62f + 0.24f * (y * 0.5f + 0.5f) + 0.22f * (in - 0.55f) / 0.43f;  // the inside and the underside are dim
      card(at, centre, size * rng.range(0.85f, 1.15f), cell, {light, light, light}, rng);
    }
  }
  Mesh toMesh() const {
    Mesh m = {};
    m.vertexCount = (int)(pos.size() / 3), m.triangleCount = (int)(idx.size() / 3);
    auto copy = [](const auto& v) {
      const size_t n = v.size() * sizeof(v[0]);
      void* p = MemAlloc((unsigned)n);
      std::memcpy(p, v.data(), n);
      return p;
    };
    m.vertices = (float*)copy(pos), m.texcoords = (float*)copy(uv), m.normals = (float*)copy(nrm), m.colors = (unsigned char*)copy(col), m.indices = (unsigned short*)copy(idx);
    UploadMesh(&m, false);
    return m;
  }
};

void shapePlant(Shaper& S, int plant, int variant, bool far) {
  Rng rng = Rng::fromSeed((uint64_t)(plant * 31 + variant + 5), 6);
  const Vector3 brown{0.62f, 0.50f, 0.40f}, grey{0.62f, 0.58f, 0.53f}, white{1, 1, 1};
  const float bend = rng.range(-0.03f, 0.03f), bend2 = rng.range(-0.03f, 0.03f);
  auto boughs = [&](float from, float to, int n, float reach, float rise, float r, Vector3 c, int cell) {
    for (int k = 0; k < n; ++k) {
      const float a = (float)k / (float)n * 2 * PI + rng.f(), y = from + (to - from) * ((float)k + 0.5f) / (float)n;
      const Vector3 p{bend * y, y, bend2 * y}, q{std::cos(a) * reach, y + rise * rng.range(0.8f, 1.2f), std::sin(a) * reach};
      S.limb(p, q, r, r * 0.35f, 4, cell, c);
      if (plant == PL_dead) {
        for (int j = 0; j < 2; ++j) {
          const Vector3 m = Vector3Lerp(p, q, 0.5f + 0.4f * (float)j);
          const float b = a + (j ? 0.8f : -0.9f);
          S.limb(m, {m.x + std::cos(b) * reach * 0.5f, m.y + rise * 0.6f, m.z + std::sin(b) * reach * 0.5f}, r * 0.45f, r * 0.1f, 3, cell, c);
        }
      }
    }
  };
  switch (plant) {
    case PL_oak: {
      const Vector3 mid{bend * 0.5f, 0.66f, bend2 * 0.5f};
      S.limb({0, -0.03f, 0}, {bend * 0.12f, 0.07f, bend2 * 0.12f}, 0.050f, 0.031f, far ? 4 : 8, C_bark, brown);
      S.limb({bend * 0.12f, 0.07f, bend2 * 0.12f}, {bend * 0.5f, 0.52f, bend2 * 0.5f}, 0.031f, 0.020f, far ? 4 : 8, C_bark, brown);
      if (!far) boughs(0.30f, 0.50f, 6, 0.22f, 0.22f, 0.014f, brown, C_bark);
      S.crown(mid, {0.33f, 0.29f, 0.33f}, far ? 15 : 74, far ? 0.44f : 0.25f, C_oak, rng);
    } break;
    case PL_birch: {
      const Vector3 mid{bend, 0.64f, bend2};
      S.limb({0, -0.03f, 0}, {bend, 0.88f, bend2}, 0.018f, 0.005f, far ? 3 : 7, C_birchBark, white);
      if (!far) boughs(0.38f, 0.75f, 6, 0.15f, 0.12f, 0.006f, white, C_birchBark);
      S.crown(mid, {0.19f, 0.34f, 0.19f}, far ? 13 : 60, far ? 0.32f : 0.18f, C_birch, rng);
    } break;
    case PL_pine: {
      S.limb({0, -0.03f, 0}, {0, 0.95f, 0}, 0.024f, 0.004f, far ? 3 : 7, C_bark, {0.56f, 0.44f, 0.35f});
      const int layers = far ? 7 : 11, per = far ? 5 : 7;
      for (int i = 0; i < layers; ++i) {
        const float t = (float)i / (float)(layers - 1), y = 0.27f + 0.67f * std::pow(t, 0.9f), reach = (0.205f * std::pow(1.f - t, 0.8f) + 0.030f) * (far ? 1.1f : 1.f);
        for (int k = 0; k < per; ++k) {
          const float a = ((float)k + 0.5f * (float)(i & 1)) / (float)per * 2 * PI + rng.range(-0.2f, 0.2f), len = reach * rng.range(0.85f, 1.15f), ca = std::cos(a), sa = std::sin(a), w = len * (far ? 0.80f : 0.56f);
          const float droop = len * (0.72f - 0.10f * t), sh = 0.72f + 0.28f * t;
          const Vector3 n = Vector3Normalize({ca, 0.6f, sa});
          const Vector3 q[4] = {{-sa * w, y - 0.008f, ca * w}, {sa * w, y - 0.008f, -ca * w}, {ca * len + sa * w, y - droop, sa * len - ca * w}, {ca * len - sa * w, y - droop, sa * len + ca * w}};
          int v[4];
          for (int j = 0; j < 4; ++j) v[j] = S.vert(q[j], n, (j == 0 || j == 3) ? 0.f : 1.f, j < 2 ? 1.f : 0.f, C_pine, Vector3Scale(white, j < 2 ? sh * 0.62f : sh), j < 2 ? 0.05f : 0.4f);
          S.quad(v[0], v[1], v[2], v[3]);
        }
      }
      for (int k = 0; k < 2; ++k) {  // the tip
        const float a = (float)k * PI * 0.5f, w = 0.035f;
        int v[4];
        for (int j = 0; j < 4; ++j) v[j] = S.vert({std::cos(a) * ((j == 0 || j == 3) ? -w : w), j < 2 ? 0.90f : 1.f, std::sin(a) * ((j == 0 || j == 3) ? -w : w)}, {0, 1, 0}, (j == 0 || j == 3) ? 0.3f : 0.7f, j < 2 ? 0.5f : 0.f, C_pine, white, 0.4f);
        S.quad(v[0], v[1], v[2], v[3]);
      }
    } break;
    case PL_dead:
      S.limb({0, -0.03f, 0}, {bend, 0.45f, bend2}, 0.040f, 0.026f, far ? 4 : 7, C_bark, grey);
      S.limb({bend, 0.45f, bend2}, {bend * 3.f, 0.95f, bend2 * 2.f}, 0.026f, 0.004f, far ? 4 : 6, C_bark, grey);
      boughs(0.30f, 0.80f, far ? 4 : 7, 0.24f, 0.20f, 0.013f, grey, C_bark);
      break;
    case PL_stump: {  // a short bole, cut across
      const int n = far ? 5 : 9;
      S.limb({0, -0.20f, 0}, {0, 0.30f, 0}, 0.72f, 0.50f, n, C_bark, brown);
      S.limb({0, 0.30f, 0}, {0, 1.f, 0}, 0.50f, 0.46f, n, C_bark, brown);
      const Vector3 wood{1.9f, 1.55f, 1.05f};  // over the grain of the bark, so that the fresh cut is pale
      const int mid = S.vert({0, 1.f, 0}, {0, 1, 0}, 0.5f, 0.5f, C_bark, wood, 0);
      int last = -1;
      for (int i = 0; i <= n; ++i) {
        const float a = (float)i / (float)n * 2 * PI;
        const int v = S.vert({std::cos(a) * 0.46f, 1.f, std::sin(a) * 0.46f}, {0, 1, 0}, 0.5f + 0.1f * std::cos(a), 0.5f + 0.1f * std::sin(a), C_bark, wood, 0);
        if (i)
          for (int q : {mid, v, last}) S.idx.push_back((unsigned short)q);
        last = v;
      }
    } break;
    case PL_bush:
      S.crown({0, 0.40f, 0}, {0.52f, 0.46f, 0.52f}, far ? 8 : 26, far ? 0.95f : 0.62f, C_bush, rng);
      break;
    case PL_rock: {
      const int n = far ? 5 : 8, m = far ? 3 : 5;
      std::vector<Vector3> p;
      for (int j = 0; j <= m; ++j)
        for (int i = 0; i < n; ++i) {
          const float v = (float)j / (float)m * PI * 0.5f, a = (float)i / (float)n * 2 * PI, k = 0.80f + 0.30f * hashFloat(j < m ? i : 0, j, (uint64_t)variant + 40);
          p.push_back({std::cos(a) * std::cos(v) * 0.75f * k, -0.10f + 1.05f * std::sin(v) * k, std::sin(a) * std::cos(v) * 0.60f * k});
        }
      for (int j = 0; j < m; ++j)
        for (int i = 0; i < n; ++i) {  // flat facets
          const Vector3 a = p[(size_t)(j * n + i)], b = p[(size_t)(j * n + (i + 1) % n)], c = p[(size_t)((j + 1) * n + (i + 1) % n)], d = p[(size_t)((j + 1) * n + i)];
          Vector3 nn = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(c, a), Vector3Subtract(b, d)));
          if (Vector3DotProduct(nn, Vector3Add(a, c)) < 0) nn = Vector3Negate(nn);
          const Vector3 col{0.80f, 0.78f, 0.74f};
          S.quad(S.vert(a, nn, 0, 1, C_bark, col, 0), S.vert(b, nn, 0.6f, 1, C_bark, col, 0), S.vert(c, nn, 0.6f, 0.4f, C_bark, col, 0), S.vert(d, nn, 0, 0.4f, C_bark, col, 0));
        }
    } break;
    case PL_grass:
    case PL_corn:
    case PL_green_corn: {
      const bool corn = plant != PL_grass;
      const int cell = plant == PL_corn ? C_corn : (plant == PL_grass ? C_grass : C_green_corn);
      const int n = far ? 2 : 3;
      for (int k = 0; k < n; ++k) {
        const float a = ((float)k + rng.f() * 0.4f) / (float)n * PI, w = corn ? 0.62f : 0.85f, off = corn ? 0.f : rng.range(-0.15f, 0.15f);
        int v[4];
        for (int j = 0; j < 4; ++j) {
          const float s = (j == 0 || j == 3) ? -w : w;
          v[j] = S.vert({std::cos(a) * s - std::sin(a) * off, j < 2 ? -0.04f : 1.f, std::sin(a) * s + std::cos(a) * off}, {0, 1, 0}, s < 0 ? 0.f : 1.f, j < 2 ? 1.f : 0.f, cell, Vector3Scale(white, j < 2 ? 0.62f : 1.f), j < 2 ? 0.f : 1.f);
        }
        S.quad(v[0], v[1], v[2], v[3]);
      }
    } break;
    default: break;
  }
}

const char* kPlantVS =
    "layout(location=9) in vec4 plantAt;\n"     // relative to the camera, and height
    "layout(location=10) in vec4 plantTurn;\n"  // cos and sin of the yaw, tint, strength of the wind
    "uniform float uTime;\n"
    "flat out float vPart;\n"  // see kPlantFS
    "void main(){\n"
    "  vPart = floor(plantTurn.w + 0.5);\n"
    "  float sway = plantTurn.w - vPart;\n"
    "  vec3 p = vertexPosition * plantAt.w;\n"
    "  p = vec3(p.x * plantTurn.x - p.z * plantTurn.y, p.y, p.x * plantTurn.y + p.z * plantTurn.x);\n"
    "  vec2 w = plantAt.xz + mod(uCam.xz, 1024.0);\n"
    "  float gust = sin(uTime * 1.3 + w.x * 0.11 + w.y * 0.07) + 0.5 * sin(uTime * 2.9 + w.x * 0.31 + p.x * 2.0);\n"
    "  p.xz += vec2(0.8, 0.5) * gust * vertexColor.a * sway;\n"
    "  vRel = plantAt.xyz + p;\n"
    "  vNormal = vec3(vertexNormal.x * plantTurn.x - vertexNormal.z * plantTurn.y, vertexNormal.y, vertexNormal.x * plantTurn.y + vertexNormal.z * plantTurn.x);\n"
    "  vUv = vertexTexCoord;\n"
    "  vColor = vec4(vertexColor.rgb * plantTurn.z, vertexColor.a);\n"
    "  gl_Position = uVP * vec4(vRel, 1.0);\n"
    "}\n";

const char* kPlantFS =
    // Two shapes of one plant share the pixels while one dissolves into the other: n > 0 has the first n of every 16, n < 0 the rest.
    "flat in float vPart;\n"
    "const float kDither[16] = float[16](0., 8., 2., 10., 12., 4., 14., 6., 3., 11., 1., 9., 15., 7., 13., 5.);\n"
    "void main(){\n"
    "  vec4 t = texture(texture0, vUv);\n"
    "  if (t.a < 0.5) discard;\n"
    "  if (vPart != 0.0) {\n"
    "    ivec2 q = ivec2(gl_FragCoord.xy) & 3;\n"
    "    float k = kDither[q.y * 4 + q.x];\n"
    "    if (vPart > 0.0 ? k >= vPart : k < -vPart) discard;\n"
    "  }\n"
    "  vec3 n = normalize(vNormal);\n"
    "  float leaf = step(0.02, vColor.a);\n"
    "  float d = mix(max(dot(n, uSunDir), 0.0), dot(n, uSunDir) * 0.45 + 0.55, leaf);\n"  // light passes through leaves
    "  vec3 l = mix(uGround, uSky, n.y * 0.5 + 0.5) + uSun * max(d, 0.0) * shadowAt(vRel, n * (1.0 + 3.0 * leaf)) + lampsOn(n, vRel, 0.6);\n"
    "  finalColor = vec4(finish(t.rgb * vColor.rgb * l, vRel), 1.0);\n"
    "}\n";

// A card of a field, made from the vertex number alone.
const char* kFieldVS =
    "layout(location=9) in vec4 cardAt;\n"     // relative to the origin of the field, and height
    "layout(location=10) in vec4 cardTurn;\n"  // half its width along the ground, tint, 0..1 grass, 1..2 corn, 2..3 green corn
    "uniform vec3 uFieldAt;\n"                 // the origin relative to the camera
    "uniform float uTime, uReach;\n"
    "flat out float vPart;\n"
    "void main(){\n"
    "  vPart = 0.0;\n"
    "  int i = gl_VertexID;\n"
    "  vec2 k = vec2(i == 1 || i == 2 || i == 4 ? 1.0 : 0.0, i == 2 || i == 4 || i == 5 ? 1.0 : 0.0);\n"
    "  bool corn = cardTurn.w >= 1.0;\n"
    "  float own = fract(cardTurn.w);\n"
    "  vec3 at = uFieldAt + cardAt.xyz;\n"
    "  float from = corn ? 55.0 + 30.0 * own : 42.0 + 48.0 * own;\n"  // grows where the single plants thin out
    "  float far = length(at.xz);\n"
    "  float up = cardAt.w * smoothstep(from, from + 20.0, far) * (1.0 - smoothstep(uReach * 0.82, uReach, far));\n"  // sinks into the ground at the edge of sight
    "  vec2 w = at.xz + mod(uCam.xz, 1024.0);\n"
    "  float gust = sin(uTime * 1.3 + w.x * 0.11 + w.y * 0.07) + 0.5 * sin(uTime * 2.9 + w.x * 0.31);\n"
    "  vRel = at + vec3(cardTurn.x * (k.x * 2.0 - 1.0), k.y * up - 0.04, cardTurn.y * (k.x * 2.0 - 1.0));\n"
    "  vRel.xz += vec2(0.8, 0.5) * gust * k.y * 0.06;\n"
    "  vNormal = vec3(0.0, 1.0, 0.0);\n"
    "  vec2 uv = mix(vec2(0.004), vec2(0.996), vec2(own < 0.5 ? k.x : 1.0 - k.x, 1.0 - k.y));\n"
    "  vUv = (uv + vec2(cardTurn.w >= 2.0 ? YOUNG : (corn ? CORN : GRASS))) / GRID;\n"
    "  vColor = vec4(vec3(cardTurn.z * mix(0.62, 1.0, k.y)), 1.0);\n"
    "  gl_Position = up < 0.02 ? vec4(2.0, 2.0, 2.0, 1.0) : uVP * vec4(vRel, 1.0);\n"
    "}\n";

const char* kPlantDepthFS =
    "void main(){\n"
    "  if (texture(texture0, vUv).a < 0.5) discard;\n"
    "  finalColor = vec4(1.0);\n"
    "}\n";

// ---------------------------------------------------------------- pictures of trees, for the woods far away

constexpr int kPictures = 8, kPicture = 128;  // along each side of the atlas, and pixels of one
constexpr int kPitches = 3;
constexpr float kPitch[kPitches] = {8.f, 32.f, 62.f};  // degrees above the tree
// What a picture shows of a plant one metre high: the height of its middle, and half its side.
Vector2 pictureOf(int plant) { return plant == PL_bush ? Vector2{0.42f, 0.92f} : (plant == PL_rock ? Vector2{0.42f, 0.86f} : Vector2{0.52f, 0.62f}); }

const char* kPictureVS =
    "#version 330\n"
    "layout(location=0) in vec3 vertexPosition;\n"
    "layout(location=1) in vec2 vertexTexCoord;\n"
    "layout(location=3) in vec4 vertexColor;\n"
    "uniform vec3 uRight, uUp, uTowards;\n"
    "uniform vec2 uFrame;\n"
    "out vec2 vUv;\n"
    "out vec4 vColor;\n"
    "void main(){\n"
    "  vec3 p = vertexPosition - vec3(0.0, uFrame.x, 0.0);\n"
    "  vUv = vertexTexCoord, vColor = vertexColor;\n"
    "  gl_Position = vec4(dot(p, uRight) / uFrame.y, dot(p, uUp) / uFrame.y, -dot(p, uTowards) * 0.25, 1.0);\n"
    "}\n";
const char* kPictureFS =
    "#version 330\n"
    "in vec2 vUv;\n"
    "in vec4 vColor;\n"
    "uniform sampler2D texture0;\n"
    "out vec4 finalColor;\n"
    "void main(){\n"
    "  vec4 t = texture(texture0, vUv);\n"
    "  if (t.a < 0.5) discard;\n"
    "  finalColor = vec4(t.rgb * vColor.rgb, 1.0);\n"
    "}\n";

const char* kWoodVS =
    "layout(location=9) in vec4 cardAt;\n"     // relative to the origin of the wood, and height
    "layout(location=10) in vec4 cardTurn;\n"  // a random number, nothing, tint, plant and variant
    "uniform vec3 uFieldAt;\n"
    "uniform float uPerMetre;\n"
    "flat out float vPart;\n"
    "flat out vec3 vRight, vUp, vTowards;\n"
    "out vec2 vQ;\n"
    "void main(){\n"
    "  int i = gl_VertexID;\n"
    "  vQ = vec2(i == 1 || i == 2 || i == 4 ? 1.0 : -1.0, i == 2 || i == 4 || i == 5 ? 1.0 : -1.0);\n"
    "  vec3 foot = uFieldAt + cardAt.xyz;\n"
    "  float far = length(foot.xz), reach = cardAt.w * uPerMetre;\n"
    "  float share = floor((FLAT + BLEND - far) / BLEND * 16.0 + 0.5);\n"  // as in FoliageRenderer::add
    "  vPart = share <= 0.0 ? 0.0 : -share;\n"
    "  float grow = clamp((reach - far) / (reach * 0.15), 0.0, 1.0);\n"
    "  int kind = int(cardTurn.w + 0.5), plant = kind / 3;\n"
    "  vec2 frame = plant == BUSH ? vec2(0.42, 0.92) : (plant == ROCK ? vec2(0.42, 0.86) : vec2(0.52, 0.62));\n"  // as pictureOf()
    "  float h = cardAt.w * grow;\n"
    "  vec3 mid = foot + vec3(0.0, frame.x * h, 0.0);\n"
    "  vTowards = -normalize(mid);\n"
    "  vRight = normalize(vec3(vTowards.z, 0.0, -vTowards.x));\n"
    "  vUp = cross(vTowards, vRight);\n"
    "  float angle = degrees(asin(vTowards.y)) + (cardTurn.x - 0.5) * 14.0;\n"  // not all of them change their picture at once
    "  int cell = kind * 3 + (angle < 20.0 ? 0 : (angle < 47.0 ? 1 : 2));\n"
    "  float turned = cardTurn.x < 0.5 ? 1.0 : -1.0;\n"  // half of them in mirror image
    "  vUv = (vec2(cell % 8, cell / 8) + 0.5 + vec2(vQ.x * turned, -vQ.y) * 0.496) / 8.0;\n"
    "  vRel = mid + (vRight * vQ.x + vUp * vQ.y) * frame.y * h;\n"
    "  vNormal = vec3(plant == ROCK || plant == DEAD ? 0.0 : 1.0, 0.0, 0.0);\n"
    "  vColor = vec4(vec3(cardTurn.z), 1.0);\n"
    "  gl_Position = share >= 16.0 || grow <= 0.0 ? vec4(2.0, 2.0, 2.0, 1.0) : uVP * vec4(vRel, 1.0);\n"
    "}\n";
const char* kWoodFS =
    "flat in float vPart;\n"
    "flat in vec3 vRight, vUp, vTowards;\n"
    "in vec2 vQ;\n"
    "const float kDither[16] = float[16](0., 8., 2., 10., 12., 4., 14., 6., 3., 11., 1., 9., 15., 7., 13., 5.);\n"
    "void main(){\n"
    "  vec4 t = texture(texture0, vUv, -0.7);\n"
    "  if (t.a < 0.5) discard;\n"
    "  if (vPart != 0.0) {\n"
    "    ivec2 q = ivec2(gl_FragCoord.xy) & 3;\n"
    "    if (kDither[q.y * 4 + q.x] < -vPart) discard;\n"
    "  }\n"
    // the crown is lit like a ball
    "  vec2 b = vQ * 1.15;\n"
    "  vec3 n = normalize(vRight * b.x + vUp * b.y + vTowards * sqrt(max(1.0 - dot(b, b), 0.05)) + vec3(0.0, 0.3, 0.0));\n"
    "  float d = mix(max(dot(n, uSunDir), 0.0) * 0.6, dot(n, uSunDir) * 0.50 + 0.44, vNormal.x);\n"
    "  vec3 l = mix(uGround, uSky, n.y * 0.5 + 0.5) + uSun * max(d, 0.0) * farShade(vRel);\n"
    "  finalColor = vec4(finish(t.rgb * vColor.rgb * l, vRel), 1.0);\n"
    "}\n";

}  // namespace

Texture2D loadTiledTexture(Image& im, bool cutout) {
  int levels = 1;
  size_t total = (size_t)im.width * (size_t)im.height;
  for (int w = im.width, h = im.height; w > 1 || h > 1;) {
    w = std::max(1, w / 2), h = std::max(1, h / 2);
    total += (size_t)w * (size_t)h;
    ++levels;
  }
  std::vector<Color> px(total);
  std::memcpy(px.data(), im.data, (size_t)im.width * (size_t)im.height * 4);
  const Color* src = px.data();
  Color* dst = px.data() + (size_t)im.width * (size_t)im.height;
  for (int w = im.width, h = im.height, l = 1; l < levels; ++l) {
    const int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
    for (int y = 0; y < nh; ++y)
      for (int x = 0; x < nw; ++x) {
        int s[4] = {};
        for (int k = 0; k < 4; ++k) {
          const Color& c = src[std::min(h - 1, y * 2 + k / 2) * w + std::min(w - 1, x * 2 + (k & 1))];
          s[0] += c.r, s[1] += c.g, s[2] += c.b, s[3] += c.a;
        }
        // leaves must not thin out with distance
        const int a = cutout ? std::min(255, (int)((float)s[3] * 0.25f * 1.12f)) : s[3] / 4;
        dst[y * nw + x] = {(unsigned char)(s[0] / 4), (unsigned char)(s[1] / 4), (unsigned char)(s[2] / 4), (unsigned char)a};
      }
    src = dst, dst += (size_t)nw * (size_t)nh, w = nw, h = nh;
  }
  Texture2D t{rlLoadTexture(px.data(), im.width, im.height, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, levels), im.width, im.height, levels, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  UnloadImage(im);
  im = {};
  return t;
}

// ---------------------------------------------------------------- renderer

bool FoliageRenderer::init(std::string* err) {
  if (!lit_.load(kPlantVS, kPlantFS) || !depth_.load(kPlantVS, kPlantDepthFS)) {
    if (err) *err = "plant shader compilation failed";
    return false;
  }
  std::string fieldVS = kFieldVS;
  auto fill = [&](const std::string& name, int a, int b) {
    fieldVS.replace(fieldVS.find(name), name.size(), "vec2(" + std::to_string(a) + ".0, " + std::to_string(b) + ".0)");
  };
  fill("YOUNG", C_green_corn % kCols, C_green_corn / kCols);
  fill("CORN", C_corn % kCols, C_corn / kCols), fill("GRASS", C_grass % kCols, C_grass / kCols), fill("GRID", kCols, kRows);
  if (!field_.load(fieldVS, kPlantFS)) {
    if (err) *err = "field shader compilation failed";
    return false;
  }
  fieldAt_ = field_.loc("uFieldAt"), fieldReach_ = field_.loc("uReach");
  Image im = GenImageColor(kCols * kCell, kRows * kCell, BLANK);
  paintCells(im);
  tex_ = loadTiledTexture(im, true);
  SetTextureWrap(tex_, TEXTURE_WRAP_CLAMP);
  for (int far = 0; far < 2; ++far)
    for (int p = 0; p < PL_COUNT; ++p)
      for (int v = 0; v < kVariants; ++v) {
        Shaper s;
        shapePlant(s, p, v, far != 0);
        Shape sh;
        sh.mesh = s.toMesh();
        shapes_.push_back(std::move(sh));
      }
  return paintPictures(err);
}

// Takes the pictures of all trees, bushes and boulders, at twice the size they are kept in.
bool FoliageRenderer::paintPictures(std::string* err) {
  std::string vs = kWoodVS;
  for (const auto& [name, value] : {std::pair<const char*, std::string>{"FLAT", std::to_string(kFlat)}, {"BLEND", std::to_string(kFlatBlend)}, {"BUSH", std::to_string(PL_bush)}, {"ROCK", std::to_string(PL_rock)}, {"DEAD", std::to_string(PL_dead)}})
    for (size_t at; (at = vs.find(name)) != std::string::npos;) vs.replace(at, std::strlen(name), value);
  Shader camera = LoadShaderFromMemory(kPictureVS, kPictureFS);
  const int big = kPictures * kPicture * 2;
  RenderTexture2D target = LoadRenderTexture(big, big);
  if (!wood_.load(vs, kWoodFS) || !camera.id || !target.id) {
    if (err) *err = "cannot take the pictures of the trees";
    return false;
  }
  woodAt_ = wood_.loc("uFieldAt"), woodPer_ = wood_.loc("uPerMetre");
  rlDrawRenderBatchActive();
  rlEnableFramebuffer(target.id);
  rlViewport(0, 0, big, big);
  rlClearColor(0, 0, 0, 0);
  rlEnableDepthTest();
  rlEnableDepthMask();
  rlClearScreenBuffers();
  rlDisableBackfaceCulling();
  rlDisableColorBlend();
  rlEnableShader(camera.id);
  auto set = [&](const char* name, const Vector3& v) { rlSetUniform(GetShaderLocation(camera, name), &v, SHADER_UNIFORM_VEC3, 1); };
  set("uRight", {1, 0, 0});
  rlActiveTextureSlot(0);
  rlEnableTexture(tex_.id);
  auto cellOf = [](int plant, int variant, int pitch) { return (plant * kVariants + variant) * kPitches + pitch; };
  for (int p = 0; p <= PL_rock; ++p)
    for (int v = 0; v < kVariants; ++v)
      for (int k = 0; k < kPitches; ++k) {
        const int cell = cellOf(p, v, k);
        const float c = std::cos(kPitch[k] * DEG2RAD), s = std::sin(kPitch[k] * DEG2RAD);
        const Vector2 frame = pictureOf(p);
        set("uTowards", {0, s, c}), set("uUp", {0, c, -s});
        rlSetUniform(GetShaderLocation(camera, "uFrame"), &frame, SHADER_UNIFORM_VEC2, 1);
        rlViewport((cell % kPictures) * kPicture * 2, (cell / kPictures) * kPicture * 2, kPicture * 2, kPicture * 2);
        const Mesh& m = shapes_[(size_t)((PL_COUNT + p) * kVariants + v)].mesh;  // the simple shape, which they follow on
        rlEnableVertexArray(m.vaoId);
        rlDrawVertexArrayElements(0, m.triangleCount * 3, nullptr);
      }
  rlDisableVertexArray();
  rlDisableTexture();
  rlDisableShader();
  rlEnableColorBlend();
  rlEnableBackfaceCulling();
  rlDisableDepthTest();
  rlDisableFramebuffer();
  rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
  Image shot = LoadImageFromTexture(target.texture);  // its first row is the bottom of the picture
  UnloadRenderTexture(target);
  UnloadShader(camera);
  const Color* px = (const Color*)shot.data;
  Image im = GenImageColor(big / 2, big / 2, BLANK);
  Color* out = (Color*)im.data;
  for (int cell = 0; cell < kPictures * kPictures; ++cell) {
    const int x0 = (cell % kPictures) * kPicture, y0 = (cell / kPictures) * kPicture;
    long all[4] = {};
    for (int pass = 0; pass < 2; ++pass)
      for (int y = 0; y < kPicture; ++y)
        for (int x = 0; x < kPicture; ++x) {
          int sum[3] = {}, n = 0;
          for (int q = 0; q < 4; ++q) {
            const Color& c = px[(size_t)(y0 * 2 + (kPicture - 1 - y) * 2 + q / 2) * big + (size_t)(x0 + x) * 2 + (q & 1)];
            if (c.a) sum[0] += c.r, sum[1] += c.g, sum[2] += c.b, ++n;
          }
          if (pass == 0) {
            all[0] += sum[0], all[1] += sum[1], all[2] += sum[2], all[3] += n;
            continue;
          }
          // empty pixels carry the colour of the tree, so that no dark rim shows when they are blurred
          auto mean = [&](int c) { return (unsigned char)(n ? sum[c] / n : (all[3] ? all[c] / all[3] : 0)); };
          out[(size_t)(y0 + y) * im.width + x0 + x] = {mean(0), mean(1), mean(2), (unsigned char)(n * 255 / 4)};
        }
  }
  UnloadImage(shot);
  pictures_ = loadTiledTexture(im, true);
  SetTextureWrap(pictures_, TEXTURE_WRAP_CLAMP);
  return pictures_.id != 0;
}

void FoliageRenderer::unload() {
  for (Shape& s : shapes_) {
    if (s.vbo) rlUnloadVertexBuffer(s.vbo);
    UnloadMesh(s.mesh);
  }
  shapes_.clear();
  if (tex_.id) UnloadTexture(tex_);
  if (pictures_.id) UnloadTexture(pictures_);
  tex_ = pictures_ = {};
  wood_.unload();
  lit_.unload();
  depth_.unload();
  field_.unload();
}

void FoliageRenderer::begin(const Vector3& cam) {
  cam_ = cam;
  for (Shape& s : shapes_)
    for (auto& l : s.at) l.clear();
}

void FoliageRenderer::add(Plant p, const Vector3& base, float height, float yaw, float tint, uint32_t variant) {
  const float x = base.x - cam_.x, y = base.y - cam_.y, z = base.z - cam_.z, d = std::sqrt(x * x + z * z);
  static const float kSway[PL_COUNT] = {0.05f, 0.05f, 0.07f, 0, 0.025f, 0, 0.05f, 0.07f, 0.07f, 0};
  const int part = d < ShadowMaps::radius(0) + height ? 0 : (d < ShadowMaps::radius(1) + height ? 1 : 2);
  auto put = [&](bool far, int share) {  // share: of the pixels, see kPlantFS
    Shape& s = shapes_[(size_t)((far ? PL_COUNT * kVariants : 0) + p * kVariants + (int)(variant % kVariants))];
    s.at[part].push_back({x, y, z, height, std::cos(yaw), std::sin(yaw), tint, kSway[p] + (float)share});
  };
  const int share = (int)std::lround((kNear + kBlend - d) / kBlend * 16.f);
  if (share >= 16) return put(false, 0);
  if (share <= 0) {
    const int left = (int)std::floor((kFlat + kFlatBlend - d) / kFlatBlend * 16.f + 0.5f);  // the pictures of drawWoods() take over
    if (left > 0) put(true, left >= 16 ? 0 : left);
    return;
  }
  put(false, share), put(true, -share);
}

void FoliageRenderer::upload() {
  std::vector<Instance> all;
  for (Shape& s : shapes_) {
    all.clear();
    for (int k = 0; k < 3; ++k) {
      all.insert(all.end(), s.at[k].begin(), s.at[k].end());
      s.count[k] = (int)all.size();
    }
    if (all.empty()) continue;
    if ((int)all.size() > s.room) {
      s.room = (int)all.size() * 3 / 2 + 16;
      if (s.vbo) rlUnloadVertexBuffer(s.vbo);
      rlEnableVertexArray(s.mesh.vaoId);
      s.vbo = rlLoadVertexBuffer(nullptr, s.room * (int)sizeof(Instance), true);
      for (int k = 0; k < 2; ++k) {
        const unsigned int loc = (unsigned int)(k ? kInstTurn : kInstPos);
        rlSetVertexAttribute(loc, 4, RL_FLOAT, false, (int)sizeof(Instance), k * 16);
        rlEnableVertexAttribute(loc);
        rlSetVertexAttributeDivisor(loc, 1);
      }
      rlDisableVertexArray();
    }
    rlUpdateVertexBuffer(s.vbo, all.data(), (int)(all.size() * sizeof(Instance)), 0);
  }
}

void FoliageRenderer::drawAll(int parts, bool shadow) {
  rlActiveTextureSlot(0);
  rlEnableTexture(tex_.id);
  for (size_t i = 0; i < shapes_.size(); ++i) {
    const Shape& s = shapes_[i];
    const int n = s.count[parts - 1], plant = (int)(i / kVariants) % PL_COUNT;
    if (n == 0 || (shadow && plant == PL_grass)) continue;
    rlEnableVertexArray(s.mesh.vaoId);
    rlDrawVertexArrayElementsInstanced(0, s.mesh.triangleCount * 3, nullptr, n);
  }
  rlDisableVertexArray();
  rlDisableTexture();
  rlDisableShader();
}

void FoliageRenderer::drawShadow(const SceneLight& s, int cascade) {
  depth_.use(s, cascade);
  drawAll(cascade + 1, true);
}

void FoliageRenderer::draw(const SceneLight& s) {
  lit_.use(s);
  drawAll(3, false);
}

// ---------------------------------------------------------------- fields

FoliageRenderer::Field FoliageRenderer::sow(const std::vector<Card>& cards, const Vector3& origin) {
  Field f;
  f.origin = origin, f.count = (int)cards.size();
  if (cards.empty()) return f;
  f.low = f.high = origin.y + cards[0].y;
  for (const Card& c : cards) f.low = std::min(f.low, origin.y + c.y), f.high = std::max(f.high, origin.y + c.y + c.height);
  f.vao = rlLoadVertexArray();
  rlEnableVertexArray(f.vao);
  f.vbo = rlLoadVertexBuffer(cards.data(), (int)(cards.size() * sizeof(Card)), false);
  for (int k = 0; k < 2; ++k) {
    const unsigned int loc = (unsigned int)(k ? kInstTurn : kInstPos);
    rlSetVertexAttribute(loc, 4, RL_FLOAT, false, (int)sizeof(Card), k * 16);
    rlEnableVertexAttribute(loc);
    rlSetVertexAttributeDivisor(loc, 1);
  }
  rlDisableVertexArray();
  return f;
}

void FoliageRenderer::clear(Field& f) {
  if (f.vbo) rlUnloadVertexBuffer(f.vbo);
  if (f.vao) rlUnloadVertexArray(f.vao);
  f = {};
}

void FoliageRenderer::drawFields(const SceneLight& s, const std::vector<const Field*>& fields, float reach) {
  field_.use(s);
  rlSetUniform(fieldReach_, &reach, SHADER_UNIFORM_FLOAT, 1);
  rlActiveTextureSlot(0);
  rlEnableTexture(tex_.id);
  for (const Field* f : fields) {
    const Vector3 at = Vector3Subtract(f->origin, s.cam);
    rlSetUniform(fieldAt_, &at, SHADER_UNIFORM_VEC3, 1);
    rlEnableVertexArray(f->vao);
    rlDrawVertexArrayInstanced(0, 6, f->count);
  }
  rlDisableVertexArray();
  rlDisableTexture();
  rlDisableShader();
}

void FoliageRenderer::drawWoods(const SceneLight& s, const std::vector<const Field*>& woods, float perMetre) {
  if (woods.empty()) return;
  wood_.use(s);
  rlSetUniform(woodPer_, &perMetre, SHADER_UNIFORM_FLOAT, 1);
  rlActiveTextureSlot(0);
  rlEnableTexture(pictures_.id);
  for (const Field* f : woods) {
    const Vector3 at = Vector3Subtract(f->origin, s.cam);
    rlSetUniform(woodAt_, &at, SHADER_UNIFORM_VEC3, 1);
    rlEnableVertexArray(f->vao);
    rlDrawVertexArrayInstanced(0, 6, f->count);
  }
  rlDisableVertexArray();
  rlDisableTexture();
  rlDisableShader();
}
