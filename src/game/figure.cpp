#include "game/figure.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "core/rng.h"
#include "game/wares.h"
#include "raymath.h"
#include "rlgl.h"

namespace {

// ---------------------------------------------------------------- skeleton

// Where each bone turns, in the rest pose: standing straight with the arms hanging.
struct BoneDef { int parent; Vector3 pivot; };
const BoneDef kBones[FB_COUNT] = {
    {-1, {0, 0.95f, 0}}, {FB_pelvis, {0, 1.08f, 0}}, {FB_chest, {-0.01f, 1.52f, 0}},
    {FB_chest, {0, 1.42f, 0.188f}}, {FB_armR, {0, 1.155f, 0.205f}}, {FB_foreR, {0, 0.905f, 0.212f}},
    {FB_chest, {0, 1.42f, -0.188f}}, {FB_armL, {0, 1.155f, -0.205f}}, {FB_foreL, {0, 0.905f, -0.212f}},
    {FB_pelvis, {0, 0.92f, 0.088f}}, {FB_thighR, {0, 0.50f, 0.092f}}, {FB_shinR, {-0.012f, 0.085f, 0.095f}},
    {FB_pelvis, {0, 0.92f, -0.088f}}, {FB_thighL, {0, 0.50f, -0.092f}}, {FB_shinL, {-0.012f, 0.085f, -0.095f}},
};

const Vector3 kGrip{0.f, 0.845f, 0.212f};  // the middle of the right fist

Vector3 xform(const Matrix& m, Vector3 v) { return Vector3Transform(v, m); }

float ease(float t) { return t * t * (3.f - 2.f * t); }

// ---------------------------------------------------------------- mesh building

// Palette slots; a vertex names its slot and the shader looks up the colour, so one mesh serves many people.
enum Slot { S_skin = 0, S_hair, S_cloth, S_legs, S_hat, S_leather, S_accent, S_trim, S_wood, S_steel, S_dark, S_paper, S_straw, S_glow, S_red, S_blue, S_COUNT = D_END };  // from S_wood on they are the dyes of wares.h
enum Tile { T_plain = 0, T_cloth, T_leather, T_hair, T_mail, T_wood, T_straw, T_face };  // T_face + 0..7 are faces
constexpr int kTiles = 4, kTilePx = 256;

struct Ring {
  Vector3 c;
  float ra, rb;       // radii along the loft's two cross axes
  float w = 1;        // share of bone `a`
  int a = -1, b = -1; // -1: the loft's bone
  float shade = 1;
};

struct Skin { int a, b; float w; };

struct Builder {
  std::vector<float> pos, uv, uv2, nrm;
  std::vector<unsigned char> col;
  std::vector<unsigned short> idx;

  struct Vtx { Vector3 p; float u, v; Skin s; float shade; };
  using Tweak = void (*)(Vtx&, float angle, int ring);

  // A tube through the rings. Angles run from a0 to a1; 0 is the direction of axis A. Squareness 2 is an ellipse.
  template <class F>
  void loft(const std::vector<Ring>& rs, int sides, int bone, int slot, int tile, F&& tweak, Vector3 A = {1, 0, 0}, Vector3 B = {0, 0, 1},
            float sq = 2.f, float a0 = -PI, float a1 = PI, bool cap0 = false, bool cap1 = false, float flip = 1.f) {
    const int n = sides + 1, m = (int)rs.size(), base = (int)(pos.size() / 3);
    std::vector<Vtx> vs((size_t)(n * m));
    float len = 0, total = 1e-4f;
    for (int i = 1; i < m; ++i) total += Vector3Distance(rs[(size_t)i].c, rs[(size_t)i - 1].c) + std::fabs(rs[(size_t)i].ra - rs[(size_t)i - 1].ra) * 0.5f;
    for (int i = 0; i < m; ++i) {
      const Ring& r = rs[(size_t)i];
      if (i) len += Vector3Distance(r.c, rs[(size_t)i - 1].c) + std::fabs(r.ra - rs[(size_t)i - 1].ra) * 0.5f;
      for (int k = 0; k < n; ++k) {
        const float t = a0 + (a1 - a0) * (float)k / (float)sides, c = std::cos(t), s = std::sin(t);
        const float pc = std::copysign(std::pow(std::fabs(c), 2.f / sq), c), ps = std::copysign(std::pow(std::fabs(s), 2.f / sq), s);
        Vtx& v = vs[(size_t)(i * n + k)];
        v.p = Vector3Add(r.c, Vector3Add(Vector3Scale(A, pc * r.ra), Vector3Scale(B, ps * r.rb)));
        v.u = (float)k / (float)sides;
        v.v = 1.f - len / total;
        v.s = {r.a < 0 ? bone : r.a, r.b < 0 ? (r.a < 0 ? bone : r.a) : r.b, r.w};
        v.shade = r.shade;
        tweak(v, t, i);
      }
    }
    const bool closed = a1 - a0 > 2.f * PI - 0.01f;
    for (int i = 0; i < m; ++i)
      for (int k = 0; k < n; ++k) {
        const int kl = k > 0 ? k - 1 : (closed ? sides - 1 : 0), kr = k < sides ? k + 1 : (closed ? 1 : sides);
        const Vector3 dk = Vector3Subtract(vs[(size_t)(i * n + kr)].p, vs[(size_t)(i * n + kl)].p);
        const Vector3 di = Vector3Subtract(vs[(size_t)(std::min(m - 1, i + 1) * n + k)].p, vs[(size_t)(std::max(0, i - 1) * n + k)].p);
        Vector3 nn = Vector3Normalize(Vector3CrossProduct(di, dk));
        const Vector3 out = Vector3Subtract(vs[(size_t)(i * n + k)].p, rs[(size_t)i].c);
        if (Vector3Length(nn) < 0.5f) nn = Vector3Normalize(Vector3Length(out) > 1e-5f ? out : Vector3Subtract(rs[(size_t)i].c, rs[(size_t)(i ? i - 1 : 1)].c));
        else if (Vector3DotProduct(nn, out) < 0.f) nn = Vector3Negate(nn);
        put(vs[(size_t)(i * n + k)], Vector3Scale(nn, flip), slot, tile);
      }
    for (int i = 0; i + 1 < m; ++i)
      for (int k = 0; k < sides; ++k) {
        const int a = base + i * n + k;
        tri(a, a + 1, a + n + 1);
        tri(a, a + n + 1, a + n);
      }
    for (int e = 0; e < 2; ++e) {
      if (!(e ? cap1 : cap0)) continue;
      const int i = e ? m - 1 : 0;
      const Vector3 nn = Vector3Normalize(Vector3Subtract(rs[(size_t)i].c, rs[(size_t)(e ? m - 2 : 1)].c));
      const int first = (int)(pos.size() / 3);
      Vtx mid = vs[(size_t)(i * n)];
      mid.p = rs[(size_t)i].c;
      put(mid, nn, slot, tile);
      for (int k = 0; k < n; ++k) put(vs[(size_t)(i * n + k)], nn, slot, tile);
      for (int k = 0; k < sides; ++k) tri(first, first + 1 + k, first + 2 + k);
    }
  }
  void loft(const std::vector<Ring>& rs, int sides, int bone, int slot, int tile, float sq = 2.f, bool cap0 = false, bool cap1 = false) {
    loft(rs, sides, bone, slot, tile, [](Vtx&, float, int) {}, {1, 0, 0}, {0, 0, 1}, sq, -PI, PI, cap0, cap1);
  }
  void put(const Vtx& v, Vector3 n, int slot, int tile) {
    pos.insert(pos.end(), {v.p.x, v.p.y, v.p.z});
    nrm.insert(nrm.end(), {n.x, n.y, n.z});
    const float e = 1.5f / kTilePx;
    uv.insert(uv.end(), {((float)(tile % kTiles) + e + (1 - 2 * e) * std::clamp(v.u, 0.f, 1.f)) / kTiles, ((float)(tile / kTiles) + e + (1 - 2 * e) * std::clamp(v.v, 0.f, 1.f)) / kTiles});
    uv2.insert(uv2.end(), {(float)(v.s.a + 16 * v.s.b), v.s.w});
    col.insert(col.end(), {(unsigned char)slot, (unsigned char)std::clamp(v.shade * 200.f, 0.f, 255.f), 0, 255});
  }
  void tri(int a, int b, int c) { idx.insert(idx.end(), {(unsigned short)a, (unsigned short)b, (unsigned short)c}); }

  void box(Vector3 lo, Vector3 hi, int bone, int slot, int tile, float shade = 1.f) {
    const float x[2] = {lo.x, hi.x}, y[2] = {lo.y, hi.y}, z[2] = {lo.z, hi.z};
    static const int f[6][4] = {{0, 2, 6, 4}, {1, 3, 7, 5}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 5, 7, 6}};
    static const Vector3 nn[6] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    for (int s = 0; s < 6; ++s) {
      const int b0 = (int)(pos.size() / 3);
      for (int k = 0; k < 4; ++k) {
        const int c = f[s][k];
        put({{x[c & 1], y[(c >> 1) & 1], z[(c >> 2) & 1]}, (k == 1 || k == 2) ? 1.f : 0.f, k >= 2 ? 1.f : 0.f, {bone, bone, 1.f}, shade}, nn[s], slot, tile);
      }
      tri(b0, b0 + 1, b0 + 2), tri(b0, b0 + 2, b0 + 3);
    }
  }
  // round stick from p to q
  void rod(Vector3 p, Vector3 q, float r0, float r1, int bone, int slot, int tile, int sides = 6, float flat = 1.f) {
    const Vector3 d = Vector3Normalize(Vector3Subtract(q, p));
    const Vector3 a = Vector3Normalize(Vector3CrossProduct(d, std::fabs(d.y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0})), b = Vector3CrossProduct(d, a);
    loft({{p, r0, r0 * flat}, {q, r1, r1 * flat}}, sides, bone, slot, tile, [](Vtx&, float, int) {}, a, b, 2.f, -PI, PI, true, true);
  }
  void ball(Vector3 c, Vector3 r, int bone, int slot, int tile, int sides = 8, float from = -1.f, float to = 1.f) {
    std::vector<Ring> rs;
    const int n = 5;
    const float t0 = std::asin(from), t1 = std::asin(to);
    for (int i = 0; i <= n; ++i) {
      const float t = t0 + (t1 - t0) * (float)i / n;
      rs.push_back({{c.x, c.y + r.y * std::sin(t), c.z}, r.x * std::cos(t) + 1e-4f, r.z * std::cos(t) + 1e-4f});
    }
    loft(rs, sides, bone, slot, tile);
  }
  Mesh toMesh() const {
    Mesh m = {};
    m.vertexCount = (int)(pos.size() / 3);
    m.triangleCount = (int)(idx.size() / 3);
    auto copy = [](const auto& v) {
      const size_t n = v.size() * sizeof(v[0]);
      void* p = MemAlloc((unsigned)n);
      std::memcpy(p, v.data(), n);
      return p;
    };
    m.vertices = (float*)copy(pos), m.texcoords = (float*)copy(uv), m.texcoords2 = (float*)copy(uv2), m.normals = (float*)copy(nrm);
    m.colors = (unsigned char*)copy(col), m.indices = (unsigned short*)copy(idx);
    UploadMesh(&m, false);
    return m;
  }
};
using V = Builder::Vtx;

// ---------------------------------------------------------------- the texture

float noise(float x, float y, int period, uint32_t seed) {
  const int xi = (int)std::floor(x), yi = (int)std::floor(y);
  const float fx = ease(x - (float)xi), fy = ease(y - (float)yi);
  auto h = [&](int i, int j) { return hashFloat(((i % period) + period) % period, ((j % period) + period) % period, seed); };
  return (h(xi, yi) * (1 - fx) + h(xi + 1, yi) * fx) * (1 - fy) + (h(xi, yi + 1) * (1 - fx) + h(xi + 1, yi + 1) * fx) * fy;
}

// Greys to be tinted by the palette. Alpha 0 marks paint that keeps its own colour (eyes, lips).
Color tilePixel(int tile, int x, int y) {
  const float fx = (float)x, fy = (float)y;
  auto grey = [](float g) { const unsigned char c = (unsigned char)std::clamp(g * 255.f, 0.f, 255.f); return Color{c, c, c, 255}; };
  const float blotch = noise(fx / 32, fy / 32, 8, 3), fine = hashFloat(x, y, 9);
  switch (tile) {
    case T_plain: return grey(0.88f + 0.12f * blotch);
    case T_cloth: {  // a coarse weave with soft folds
      const float weave = ((x / 2 + y / 2) & 1) ? 0.05f : 0.f, fold = std::sin(fx * 0.147f + 2.2f * noise(fx / 40, fy / 80, 6, 5)) * 0.055f;
      return grey(0.80f + weave + fold + 0.11f * blotch + 0.05f * fine);
    }
    case T_leather: return grey(0.68f + 0.2f * blotch + 0.14f * noise(fx / 6, fy / 6, 43, 6) + (y % 64 < 2 ? -0.2f : 0.f));
    case T_hair: return grey(0.60f + 0.34f * noise(fx / 3, fy / 42, 86, 7) + 0.08f * fine);
    case T_mail: {
      const float a = std::sin(fx * 0.785f + ((y / 8) & 1 ? PI : 0.f)), b = std::sin(fy * 0.785f);
      return grey(0.58f + 0.30f * a * b + 0.10f * blotch);
    }
    case T_wood: return grey(0.70f + 0.25f * noise(fx / 5, fy / 60, 52, 8) + 0.05f * fine);
    case T_straw: return grey(0.72f + 0.26f * noise(fx / 2, fy / 16, 128, 12) + (y % 16 < 2 ? -0.16f : 0.f));
    default: break;
  }
  // ---- faces: u 0.5 is the nose; the front half of the head fills 80 % of the width. v runs from the crown down.
  const int f = tile - T_face;  // 0-1 young men, 2 older, 3 stubble, 4-5 young women, 6 older, 7 weathered
  const bool woman = f >= 4 && f <= 6, old = f == 2 || f == 6 || f == 7;
  const float px = std::fabs(fx - 127.5f), side = fx < 127.5f ? -1.f : 1.f;
  auto blob = [&](float cx, float cy, float rx, float ry) { const float a = (px - cx) / rx, b = (fy - cy) / ry; return std::clamp(1.f - (a * a + b * b), 0.f, 1.f); };
  Color out = grey(1.f);
  float r = 0.93f + 0.05f * blotch + 0.025f * fine, g = r, b = r;
  auto mul = [&](float k, float mr, float mg, float mb) { r *= 1 + (mr - 1) * k, g *= 1 + (mg - 1) * k, b *= 1 + (mb - 1) * k; };
  const float eyeY = 122, eyeX = 24.5f;
  mul(blob(eyeX, eyeY - 2, 19, 15), 0.80f, 0.72f, 0.70f);            // sockets
  mul(blob(0, 152, 9, 10) * 0.8f, 0.82f, 0.70f, 0.66f);              // under the nose
  mul(blob(34, 158, 20, 22) * (woman ? 0.7f : 0.45f), 1.03f, 0.84f, 0.80f);  // cheeks
  mul(blob(0, 206, 30, 10), 0.86f, 0.80f, 0.78f);                    // under the lip
  mul(std::clamp((px - 62.f) / 50.f, 0.f, 1.f) * 0.6f, 0.86f, 0.80f, 0.78f);
  if (old) {
    mul(blob(23, 166 + px * 0.25f, 3.5f, 20), 0.74f, 0.68f, 0.66f);
    for (float wy : {74.f, 84.f, 94.f}) mul(std::clamp(1.f - std::fabs(fy - wy - std::sin(px * 0.12f) * 2.f) / 1.6f, 0.f, 1.f) * (px < 38 ? 0.6f : 0.f), 0.76f, 0.70f, 0.68f);
    mul(blob(eyeX, eyeY + 11, 13, 4), 0.82f, 0.74f, 0.74f);
  }
  const bool stubble = f == 3 || f == 7;
  if (stubble && fy > 164 && px < 88) mul(std::min(1.f, (fy - 164) / 14.f) * (0.55f + 0.4f * fine) * (px < 14 && fy < 178 ? 0.4f : 1.f), 0.66f, 0.66f, 0.70f);
  // brows
  const float browY = 105 + std::max(0.f, px - 26) * 0.32f - (woman ? 2 : 0), browH = woman ? 2.4f : 4.4f;
  if (px > 9 && px < 42 && std::fabs(fy - browY) < browH) mul(0.85f, 0.40f, 0.33f, 0.30f);
  // eyes
  const float ex = (px - eyeX) / 11.5f, lidT = eyeY - 6.f * std::sqrt(std::max(0.f, 1 - ex * ex)), lidB = eyeY + 4.6f * std::sqrt(std::max(0.f, 1 - ex * ex));
  auto paint = [](float cr, float cg, float cb) { return Color{(unsigned char)cr, (unsigned char)cg, (unsigned char)cb, 0}; };
  if (std::fabs(ex) < 1.f && fy > lidT && fy < lidB) {
    const float ix = px - eyeX + side * 0.6f, iy = fy - eyeY + 0.6f, d = std::sqrt(ix * ix + iy * iy);
    if (ix > 0.6f && ix < 2.8f && iy < -0.8f && iy > -3.f) return paint(240, 240, 236);
    if (d < 2.3f) return paint(24, 20, 20);
    static const unsigned char kIris[4][3] = {{92, 62, 36}, {74, 98, 122}, {84, 98, 60}, {66, 44, 30}};
    if (d < 5.0f) return paint(kIris[f & 3][0], kIris[f & 3][1], kIris[f & 3][2]);
    const float sh = fy < lidT + 2.4f ? 0.72f : 1.f;
    return paint(212 * sh, 204 * sh, 194 * sh);
  }
  if (std::fabs(ex) < 1.12f && std::fabs(fy - lidT) < (woman ? 2.4f : 1.7f)) mul(0.9f, 0.34f, 0.26f, 0.25f);
  // nostrils and mouth
  mul(blob(5.5f, 157, 4, 2.6f), 0.35f, 0.25f, 0.25f);
  const float my = 184 + (woman ? 0.5f : 0.f) - px * px * 0.004f;
  if (px < 21) {
    const float lip = (1 - px / 21) * (woman ? 7.f : 4.6f);
    if (std::fabs(fy - my) < 1.1f) mul(1, 0.45f, 0.30f, 0.30f);
    else if (fy > my - lip * 0.8f && fy < my + lip) mul(woman ? 0.9f : 0.6f, 0.86f, 0.55f, 0.54f);
  }
  out.r = (unsigned char)std::clamp(r * 255.f, 0.f, 255.f), out.g = (unsigned char)std::clamp(g * 255.f, 0.f, 255.f), out.b = (unsigned char)std::clamp(b * 255.f, 0.f, 255.f);
  return out;
}

// ---------------------------------------------------------------- the body

enum Hat { H_bare = 0, H_cap, H_straw, H_hood, H_coif, H_kettle, H_helm, H_point, H_brim, H_kerchief, H_crown, H_COUNT };
enum Hair { R_short = 0, R_long, R_bald, R_bun };

struct BodySpec {
  int body = 0, hat = 0, hair = 0, face = 0;
  bool woman = false, beard = false, apron = false, cape = false, sword = false, pauldrons = false, boots = false, far = false;
};

const Ring kHead[] = {{{0.036f, 1.541f, 0}, 0.036f, 0.028f}, {{0.028f, 1.553f, 0}, 0.062f, 0.043f}, {{0.018f, 1.585f, 0}, 0.079f, 0.060f},
                      {{0.010f, 1.620f, 0}, 0.089f, 0.069f}, {{0.004f, 1.660f, 0}, 0.096f, 0.0745f}, {{0.000f, 1.700f, 0}, 0.100f, 0.077f},
                      {{-0.004f, 1.740f, 0}, 0.094f, 0.073f}, {{-0.007f, 1.770f, 0}, 0.070f, 0.055f}, {{-0.008f, 1.786f, 0}, 0.030f, 0.024f}};

// Radii of the skull at a height.
Ring skullAt(float y) {
  const int n = (int)(sizeof(kHead) / sizeof(kHead[0]));
  if (y <= kHead[0].c.y) return kHead[0];
  for (int i = 1; i < n; ++i)
    if (y <= kHead[i].c.y) {
      const float t = (y - kHead[i - 1].c.y) / (kHead[i].c.y - kHead[i - 1].c.y);
      return {{Lerp(kHead[i - 1].c.x, kHead[i].c.x, t), y, 0}, Lerp(kHead[i - 1].ra, kHead[i].ra, t), Lerp(kHead[i - 1].rb, kHead[i].rb, t)};
    }
  return kHead[n - 1];
}

void buildHead(Builder& B, const BodySpec& s) {
  const int sides = s.far ? 8 : 16;
  // neck
  B.loft({{{-0.008f, 1.46f, 0}, 0.058f, 0.060f, 1, FB_chest}, {{-0.004f, 1.515f, 0}, 0.048f, 0.047f, 0.5f, FB_chest, FB_head}, {{0.002f, 1.58f, 0}, 0.050f, 0.048f, 1, FB_head}},
         s.far ? 6 : 10, FB_chest, S_skin, T_plain);
  const float y0 = kHead[0].c.y, y1 = 1.786f;
  B.loft(std::vector<Ring>(std::begin(kHead), std::end(kHead)), sides, FB_head, S_skin, T_face + s.face,
         [&](V& v, float a, int) {
           const float f = std::fabs(a) / PI;  // 0 front .. 1 back
           v.u = 0.5f + std::copysign(f < 0.5f ? f * 0.8f : 0.4f + (f - 0.5f) * 0.2f, a);
           v.v = 1.f - (v.p.y - y0) / (y1 - y0);
           if (f < 0.25f && v.p.y > 1.6f && v.p.y < 1.74f) {
             if (std::fabs(v.p.y - 1.66f) < 0.02f && f > 0.05f) v.p.x -= 0.006f;  // eye sockets
             v.p.x -= 0.004f;
           }
           if (f > 0.6f) v.p.x -= 0.010f * (f - 0.6f) / 0.4f;
         },
         {1, 0, 0}, {0, 0, 1}, 2.25f, -PI, PI, true, true);
  if (!s.far) {
    // nose
    const int b0 = (int)(B.pos.size() / 3);
    const float w = s.woman ? 0.0125f : 0.0155f, out = s.woman ? 0.119f : 0.125f;
    const Vector3 top{0.0955f, 1.688f, 0}, tip{out, 1.640f, 0}, l{0.090f, 1.630f, -w}, r{0.090f, 1.630f, w}, under{0.092f, 1.627f, 0};
    auto nv = [&](Vector3 p, Vector3 n) { B.put({p, 0.5f, 0.30f, {FB_head, FB_head, 1}, 1.f}, Vector3Normalize(n), S_skin, T_plain); };
    nv(top, {1, 0.1f, -0.7f}), nv(tip, {1, 0.1f, -0.7f}), nv(l, {0.5f, 0, -1}), nv(top, {1, 0.1f, 0.7f}), nv(tip, {1, 0.1f, 0.7f}), nv(r, {0.5f, 0, 1});
    nv(l, {0.3f, -1, 0}), nv(tip, {0.3f, -1, 0}), nv(under, {0.3f, -1, 0}), nv(r, {0.3f, -1, 0});
    B.tri(b0, b0 + 1, b0 + 2), B.tri(b0 + 3, b0 + 4, b0 + 5), B.tri(b0 + 6, b0 + 7, b0 + 8), B.tri(b0 + 7, b0 + 9, b0 + 8);
    if (s.hat != H_hood && s.hat != H_coif && s.hat != H_kerchief)
      for (float z : {-1.f, 1.f}) B.ball({-0.004f, 1.655f, z * 0.077f}, {0.018f, 0.030f, 0.008f}, FB_head, S_skin, T_plain, 6);
  }

  // A cap of hair or cloth over the skull: open at the face below `brow`, down to `low` behind.
  auto shell = [&](float low, float brow, float grow, int slot, int tile, float open, float back, bool drape) {
    std::vector<Ring> rs;
    const int n = s.far ? 5 : 9;
    for (int i = 0; i <= n; ++i) {
      const float y = low + (1.800f - low) * std::sin((float)i / n * PI * 0.5f);
      Ring r = skullAt(std::min(std::max(y, 1.62f), 1.783f));
      r.c.y = y;
      r.ra += grow, r.rb += grow;
      if (i == n) r.ra = r.rb = 0.012f;
      if (y < 1.52f && drape) r.a = FB_chest;
      rs.push_back(r);
    }
    B.loft(rs, sides, FB_head, slot, tile, [&](V& v, float a, int) {
      const float f = std::fabs(a);
      const float edge = brow + (f > open * 0.7f ? (f - open * 0.7f) * -0.09f : 0.f);
      if (f < open && v.p.y < edge) {
        v.p.x *= 0.72f, v.p.z *= 0.80f;  // tucked inside the head
        v.p.y = std::max(v.p.y, 1.60f);
      } else if (f > PI * 0.5f) {
        v.p.x -= back * (f / PI - 0.5f) * 2.f;
      }
    });
  };
  const bool covered = s.hat == H_hood || s.hat == H_coif || s.hat == H_kerchief;
  if (s.hair == R_short) shell(s.woman ? 1.56f : 1.60f, 1.742f, 0.008f, S_hair, T_hair, 1.15f, 0.008f, false);
  else if (s.hair == R_long && !covered) shell(1.44f, 1.745f, 0.011f, S_hair, T_hair, 1.05f, 0.022f, true);
  else if (s.hair == R_bun && !covered) {
    shell(1.59f, 1.748f, 0.008f, S_hair, T_hair, 1.15f, 0.006f, false);
    B.ball({-0.118f, 1.70f, 0}, {0.040f, 0.042f, 0.042f}, FB_head, S_hair, T_hair, s.far ? 5 : 8);
  } else if (s.hair == R_bald && !covered) shell(1.60f, 1.79f, 0.006f, S_hair, T_hair, 1.75f, 0.004f, false);
  if (s.beard) {
    const float y[4] = {1.515f, 1.548f, 1.590f, 1.618f};
    std::vector<Ring> rs;
    for (int i = 0; i < 4; ++i) {
      Ring r = skullAt(std::max(y[i], 1.56f));
      r.c.y = y[i];
      r.ra += i == 0 ? -0.020f : 0.013f, r.rb += i == 0 ? -0.018f : 0.007f;
      if (i == 3) r.ra -= 0.006f;
      rs.push_back(r);
    }
    B.loft(rs, s.far ? 5 : 9, FB_head, S_hair, T_hair, [](V& v, float a, int i) { if (i == 3 && std::fabs(a) > 0.7f) v.p.y += 0.035f; }, {1, 0, 0}, {0, 0, 1}, 2.2f, -1.55f, 1.55f);
    B.loft({{{0.096f, 1.6215f, -0.030f}, 0.004f, 0.004f}, {{0.110f, 1.629f, 0}, 0.007f, 0.006f}, {{0.096f, 1.6215f, 0.030f}, 0.004f, 0.004f}}, 5, FB_head, S_hair, T_hair,
           [](V&, float, int) {}, {1, 0, 0}, {0, 1, 0});
  }

  auto brim = [&](float y, float r, float droop, int slot, int tile) {
    const Ring k = skullAt(std::min(y, 1.76f));
    B.loft({{{k.c.x, y, 0}, k.ra + 0.004f, k.rb + 0.004f}, {{k.c.x, y - droop * 0.4f, 0}, k.ra + r * 0.6f, k.rb + r * 0.6f}, {{k.c.x, y - droop, 0}, k.ra + r, k.rb + r}, {{k.c.x, y - droop - 0.006f, 0}, k.ra, k.rb}},
           sides, FB_head, slot, tile);
  };
  auto dome = [&](float y, float h, float grow, int slot, int tile, float topR) {
    const Ring k = skullAt(std::min(y, 1.74f));
    B.loft({{{k.c.x, y, 0}, k.ra + grow, k.rb + grow}, {{k.c.x, y + h * 0.55f, 0}, (k.ra + grow) * 0.92f, (k.rb + grow) * 0.92f}, {{k.c.x, y + h * 0.88f, 0}, (k.ra + grow) * topR, (k.rb + grow) * topR}, {{k.c.x, y + h, 0}, (k.ra + grow) * topR * 0.4f, (k.rb + grow) * topR * 0.4f}},
           sides, FB_head, slot, tile, 2.f, false, true);
  };
  switch (s.hat) {
    case H_cap: dome(1.722f, 0.085f, 0.016f, S_hat, T_cloth, 0.80f); break;
    case H_straw: brim(1.735f, 0.135f, 0.022f, S_hat, T_straw), dome(1.735f, 0.075f, 0.010f, S_hat, T_straw, 0.8f); break;
    case H_brim: brim(1.738f, 0.085f, 0.004f, S_hat, T_leather), dome(1.735f, 0.095f, 0.010f, S_hat, T_leather, 0.8f); break;
    case H_coif: shell(1.56f, 1.735f, 0.012f, S_hat, T_cloth, 1.05f, 0.006f, false); break;
    case H_kerchief: shell(1.43f, 1.735f, 0.014f, S_hat, T_cloth, 1.0f, 0.03f, true); break;
    case H_hood: {
      shell(1.47f, 1.755f, 0.024f, S_hat, T_cloth, 0.98f, 0.045f, true);
      B.loft({{{-0.005f, 1.525f, 0}, 0.088f, 0.092f}, {{-0.003f, 1.475f, 0}, 0.118f, 0.150f}, {{0.002f, 1.40f, 0}, 0.150f, 0.232f}}, sides, FB_chest, S_hat, T_cloth);
    } break;
    case H_kettle: brim(1.728f, 0.060f, 0.022f, S_steel, T_plain), dome(1.728f, 0.095f, 0.012f, S_steel, T_plain, 0.72f); break;
    case H_helm:
      dome(1.705f, 0.110f, 0.014f, S_steel, T_plain, 0.72f);
      B.box({0.103f, 1.645f, -0.009f}, {0.114f, 1.735f, 0.009f}, FB_head, S_steel, T_plain);
      B.loft({{{-0.006f, 1.53f, 0}, 0.098f, 0.092f}, {{0, 1.64f, 0}, 0.108f, 0.088f}, {{0, 1.71f, 0}, 0.112f, 0.090f}}, sides, FB_head, S_steel, T_mail, [](V&, float, int) {}, {1, 0, 0}, {0, 0, 1}, 2.f, 1.05f, 2 * PI - 1.05f);
      break;
    case H_crown: {
      const Ring k = skullAt(1.735f);
      auto band = [&](float y0, float y1, float out, int slot) {
        B.loft({{{k.c.x, y0, 0}, k.ra + out, k.rb + out}, {{k.c.x, y1, 0}, k.ra + out + 0.006f, k.rb + out + 0.006f}, {{k.c.x, y1, 0}, k.ra + out - 0.010f, k.rb + out - 0.010f}}, sides, FB_head, slot, T_plain);
      };
      band(1.722f, 1.752f, 0.018f, S_hat);
      if (!s.far)
        for (int i = 0; i < 8; ++i) {
          const float a = (float)i * PI / 4.f, x = k.c.x + (k.ra + 0.020f) * std::cos(a), z = (k.rb + 0.020f) * std::sin(a);
          B.rod({x, 1.745f, z}, {x * 1.04f, i & 1 ? 1.775f : 1.795f, z * 1.04f}, 0.013f, 0.003f, FB_head, S_hat, T_plain, 5, 1.f);
        }
    } break;
    case H_point:
      brim(1.738f, 0.110f, 0.012f, S_hat, T_cloth);
      B.loft({{{-0.004f, 1.735f, 0}, 0.106f, 0.086f}, {{-0.008f, 1.84f, 0}, 0.074f, 0.062f}, {{-0.030f, 1.94f, 0.01f}, 0.042f, 0.038f}, {{-0.085f, 2.02f, 0.02f}, 0.012f, 0.012f}}, sides, FB_head, S_hat, T_cloth, 2.f, false, true);
      break;
    default: break;
  }
}

void buildBody(Builder& B, const BodySpec& s) {
  const int sides = s.far ? 7 : 14, limb = s.far ? 5 : 9;
  const bool f = s.woman, robe = s.body == 1, mail = s.body == 2;
  const float sh = f ? 0.90f : 1.f, hip = f ? 1.05f : 1.f, waist = f ? 0.88f : 1.f;
  const int chestTile = mail ? T_mail : T_cloth, chestSlot = mail ? S_steel : S_cloth;

  // trunk
  B.loft({{{-0.004f, 0.90f, 0}, 0.108f * hip, 0.158f * hip, 1, FB_pelvis},
          {{-0.002f, 1.00f, 0}, 0.104f * hip, 0.150f * hip, 1, FB_pelvis},
          {{0.000f, 1.08f, 0}, 0.095f * waist, 0.138f * waist, 0.5f, FB_pelvis, FB_chest},
          {{0.002f, 1.18f, 0}, 0.108f * waist, 0.155f * sh * waist, 1, FB_chest},
          {{0.004f, 1.29f, 0}, 0.124f, 0.172f * sh, 1, FB_chest},
          {{0.000f, 1.38f, 0}, 0.117f, 0.180f * sh, 1, FB_chest},
          {{-0.006f, 1.445f, 0}, 0.094f, 0.160f * sh, 1, FB_chest},
          {{-0.008f, 1.485f, 0}, 0.070f, 0.092f, 1, FB_chest},
          {{-0.007f, 1.505f, 0}, 0.058f, 0.062f, 1, FB_chest}},
         sides, FB_chest, chestSlot, chestTile,
         [&](V& v, float a, int i) {
           if (f && (i == 4 || i == 3) && std::fabs(a) < 1.3f) v.p.x += (i == 4 ? 0.030f : 0.012f) * std::cos(a) * (0.75f + 0.25f * std::cos(2.f * (std::fabs(a) - 0.55f)));
         },
         {1, 0, 0}, {0, 0, 1}, 2.35f);
  if (!s.far) B.loft({{{-0.007f, 1.488f, 0}, 0.066f, 0.076f}, {{-0.006f, 1.512f, 0}, 0.060f, 0.062f}}, sides, FB_chest, S_trim, T_cloth);  // collar

  // skirt of the tunic, or the robe down to the ankles; it follows the thighs and shins
  {
    const float hem = robe ? 0.09f : (mail ? 0.66f : (f ? 0.60f : 0.70f));
    const float wide = robe ? 1.0f : 0.72f;
    std::vector<Ring> rs;
    const int n = robe ? 7 : 3;
    for (int i = 0; i <= n; ++i) {
      const float t = (float)i / n, y = Lerp(1.05f, hem, t);
      rs.push_back({{0, y, 0}, (0.098f * (f ? 0.93f : 1.f)) + wide * (0.065f * std::sqrt(t) + 0.050f * t), 0.143f * (f ? 0.92f : 1.f) + wide * (0.045f * std::sqrt(t) + 0.050f * t)});
    }
    B.loft(rs, sides, FB_pelvis, mail ? S_cloth : chestSlot, T_cloth, [&](V& v, float a, int i) {
      const float t = std::clamp((0.97f - v.p.y) / 0.35f, 0.f, 1.f), z = std::sin(a);
      const bool right = z >= 0;
      if (v.p.y > 0.46f) v.s = {right ? FB_thighR : FB_thighL, FB_pelvis, t * std::min(1.f, 0.45f + 0.75f * std::fabs(z))};
      else v.s = {right ? FB_shinR : FB_shinL, right ? FB_thighL : FB_thighR, 0.52f + 0.42f * std::fabs(z)};
      const float fold = std::sin(a * 7.f) * 0.010f * (float)i / n;
      v.p.x *= 1.f + fold * 5.f, v.p.z *= 1.f + fold * 5.f;
    });
    if (!s.far) {  // trimmed hem
      const Ring& e = rs.back();
      B.loft({{{0, e.c.y + 0.035f, 0}, e.ra + 0.003f, e.rb + 0.003f}, {{0, e.c.y - 0.004f, 0}, e.ra + 0.007f, e.rb + 0.007f}}, sides, FB_pelvis, S_trim, T_cloth, [&](V& v, float a, int) {
        const float z = std::sin(a), t = std::clamp((0.97f - e.c.y) / 0.35f, 0.f, 1.f);
        const bool right = z >= 0;
        if (e.c.y > 0.46f) v.s = {right ? FB_thighR : FB_thighL, FB_pelvis, t * std::min(1.f, 0.45f + 0.75f * std::fabs(z))};
        else v.s = {right ? FB_shinR : FB_shinL, right ? FB_thighL : FB_thighR, 0.52f + 0.42f * std::fabs(z)};
        const float fold = std::sin(a * 7.f) * 0.010f;
        v.p.x *= 1.f + fold * 5.f, v.p.z *= 1.f + fold * 5.f;
      });
    }
  }
  // belt and buckle
  const float bw = f ? 0.92f : 1.f;
  B.loft({{{0, 1.035f, 0}, 0.112f * bw, 0.156f * bw}, {{0, 1.078f, 0}, 0.108f * bw, 0.150f * bw}}, sides, FB_pelvis, S_leather, T_leather);
  if (!s.far) {
    B.box({0.104f * bw, 1.036f, -0.022f}, {0.120f * bw, 1.078f, 0.022f}, FB_pelvis, S_accent, T_plain);
    if (!s.sword) B.ball({0.055f, 0.985f, 0.150f}, {0.042f, 0.055f, 0.030f}, FB_pelvis, S_leather, T_leather, 7);  // purse
  }

  for (int side = 0; side < 2; ++side) {
    const float z = side ? -1.f : 1.f;
    const int arm = side ? FB_armL : FB_armR, fore = arm + 1, hand = arm + 2, thigh = side ? FB_thighL : FB_thighR, shin = thigh + 1, foot = thigh + 2;
    const float sz = f ? 0.93f : 1.f;
    // sleeves
    const int sleeve = mail ? S_steel : S_cloth;
    B.loft({{{-0.004f, 1.474f, z * 0.150f * sh}, 0.008f, 0.010f, 1, FB_chest},
            {{-0.003f, 1.468f, z * 0.158f * sh}, 0.034f, 0.034f, 0.8f, FB_chest, arm},
            {{0, 1.448f, z * 0.174f * sh}, 0.053f * sz, 0.050f * sz, 0.5f, FB_chest, arm},
            {{0, 1.400f, z * 0.194f * (f ? 0.97f : 1.f)}, 0.061f * sz, 0.055f * sz, 0.85f, arm, FB_chest},
            {{0, 1.32f, z * 0.201f}, 0.053f * sz, 0.048f * sz, 1, arm},
            {{0, 1.20f, z * 0.204f}, 0.046f * sz, 0.044f * sz, 0.85f, arm, fore},
            {{-0.003f, 1.155f, z * 0.205f}, 0.046f * sz, 0.043f * sz, 0.5f, arm, fore},
            {{0, 1.10f, z * 0.207f}, 0.045f * sz, 0.043f * sz, 1, fore}},
           limb, arm, sleeve, chestTile);
    if (robe) {
      B.loft({{{0, 1.12f, z * 0.206f}, 0.047f, 0.044f}, {{-0.006f, 1.02f, z * 0.208f}, 0.060f, 0.048f}, {{-0.014f, 0.925f, z * 0.210f}, 0.078f, 0.052f}}, limb, fore, S_cloth, T_cloth);
      B.loft({{{-0.013f, 0.945f, z * 0.210f}, 0.077f, 0.054f}, {{-0.014f, 0.920f, z * 0.210f}, 0.081f, 0.055f}}, limb, fore, S_trim, T_cloth);
      B.loft({{{0, 1.05f, z * 0.208f}, 0.036f, 0.034f}, {{0, 0.905f, z * 0.211f}, 0.028f, 0.024f}}, limb, fore, S_skin, T_plain);
    } else {
      const int cuff = s.boots ? S_leather : S_cloth;
      B.loft({{{0, 1.115f, z * 0.2065f}, 0.0485f * sz, 0.0465f * sz}, {{0.002f, 1.05f, z * 0.208f}, 0.044f * sz, 0.040f * sz}, {{0.001f, 0.94f, z * 0.210f}, 0.034f * sz, 0.030f * sz}}, limb, fore, cuff, s.boots ? T_leather : T_cloth);
      if (!s.far) B.loft({{{0.001f, 0.958f, z * 0.210f}, 0.038f * sz, 0.034f * sz}, {{0.001f, 0.930f, z * 0.210f}, 0.037f * sz, 0.033f * sz}}, limb, fore, S_trim, T_cloth);
      B.loft({{{0.001f, 0.95f, z * 0.210f}, 0.031f * sz, 0.027f * sz}, {{0, 0.900f, z * 0.211f}, 0.027f * sz, 0.022f * sz}}, limb, fore, S_skin, T_plain);
    }
    // hand: palm, curled fingers and thumb
    B.loft({{{0, 0.915f, z * 0.211f}, 0.027f, 0.020f, 0.5f, fore, hand}, {{0.002f, 0.880f, z * 0.212f}, 0.037f, 0.019f, 1, hand}, {{0.004f, 0.835f, z * 0.212f}, 0.041f, 0.018f, 1, hand},
            {{0.008f, 0.795f, z * 0.206f}, 0.038f, 0.017f, 1, hand}, {{0.012f, 0.768f, z * 0.190f}, 0.034f, 0.014f, 1, hand}, {{0.014f, 0.760f, z * 0.172f}, 0.028f, 0.009f, 1, hand}},
           s.far ? 5 : 8, hand, S_skin, T_plain, 2.6f, false, true);
    if (!s.far) B.rod({0.030f, 0.880f, z * 0.205f}, {0.050f, 0.815f, z * 0.186f}, 0.013f, 0.009f, hand, S_skin, T_plain, 5);
    // legs
    const float lz = z * 0.088f;
    if (robe) {  // the gown hides the thighs
      B.loft({{{0, 0.50f, lz * 1.05f}, 0.048f, 0.045f}, {{-0.012f, 0.30f, lz * 1.06f}, 0.048f, 0.045f}, {{-0.012f, 0.09f, lz * 1.08f}, 0.035f, 0.033f}}, limb, shin, S_legs, T_cloth);
    } else {
      B.loft({{{0, 0.95f, lz * 0.95f}, 0.086f, 0.082f, 0.6f, FB_pelvis, thigh}, {{0, 0.86f, lz}, 0.084f, 0.080f, 1, thigh}, {{0.002f, 0.70f, lz * 1.03f}, 0.069f, 0.066f, 1, thigh}, {{0.004f, 0.55f, lz * 1.05f}, 0.055f, 0.053f, 0.85f, thigh, shin},
              {{0.006f, 0.50f, lz * 1.05f}, 0.054f, 0.051f, 0.5f, thigh, shin}, {{0, 0.45f, lz * 1.05f}, 0.050f, 0.049f, 0.85f, shin, thigh}, {{-0.012f, 0.36f, lz * 1.06f}, 0.056f, 0.052f, 1, shin},
              {{-0.012f, 0.22f, lz * 1.08f}, 0.043f, 0.041f, 1, shin}, {{-0.012f, 0.09f, lz * 1.08f}, 0.035f, 0.033f, 1, shin}},
             limb, thigh, S_legs, T_cloth);
      if (s.boots) {
        B.loft({{{-0.008f, 0.40f, lz * 1.05f}, 0.066f, 0.062f}, {{-0.012f, 0.36f, lz * 1.06f}, 0.061f, 0.057f}, {{-0.012f, 0.20f, lz * 1.08f}, 0.049f, 0.046f}, {{-0.012f, 0.07f, lz * 1.08f}, 0.045f, 0.041f}}, limb, shin, S_leather, T_leather);
      }
    }
    // shoe: a loft from heel to toe
    const float fz = z * 0.096f;
    B.loft({{{-0.078f, 0.045f, fz}, 0.034f, 0.026f}, {{-0.060f, 0.055f, fz}, 0.055f, 0.036f}, {{-0.005f, 0.060f, fz}, 0.060f, 0.040f}, {{0.060f, 0.042f, fz * 1.03f}, 0.042f, 0.043f}, {{0.125f, 0.028f, fz * 1.05f}, 0.028f, 0.040f}, {{0.172f, 0.020f, fz * 1.05f}, 0.016f, 0.020f}},
           s.far ? 5 : 8, foot, S_leather, T_leather, [](V& v, float, int) { v.p.y = std::max(v.p.y, 0.f); }, {0, 1, 0}, {0, 0, 1}, 2.6f, -PI, PI, true, true);
    if (s.pauldrons)
      B.ball({0, 1.425f, z * 0.198f}, {0.078f, 0.075f, 0.070f}, arm, S_steel, T_plain, limb, -0.35f, 1.f);
  }

  if (s.body == 2) {  // a surcoat over the mail
    B.loft({{{0.000f, 1.03f, 0}, 0.118f, 0.160f, 1, FB_pelvis}, {{0.002f, 1.08f, 0}, 0.107f, 0.150f, 0.5f, FB_pelvis, FB_chest}, {{0.002f, 1.18f, 0}, 0.120f, 0.166f}, {{0.004f, 1.29f, 0}, 0.137f, 0.180f}, {{0.000f, 1.38f, 0}, 0.131f, 0.186f}, {{-0.006f, 1.449f, 0}, 0.105f, 0.150f}, {{-0.008f, 1.492f, 0}, 0.078f, 0.090f}}, sides, FB_chest, S_cloth, T_cloth, 2.4f);
    if (!s.far) B.loft({{{0.006f, 1.25f, 0}, 0.137f, 0.180f}, {{0.004f, 1.36f, 0}, 0.139f, 0.186f}}, 4, FB_chest, S_accent, T_cloth, [](V&, float, int) {}, {1, 0, 0}, {0, 0, 1}, 2.4f, -0.32f, 0.32f);
  }
  if (s.apron) {
    const float ax = f ? 0.022f : 0.f;
    B.loft({{{0.004f, 1.34f, 0}, 0.131f + ax, 0.165f}, {{0.002f, 1.20f, 0}, 0.123f + ax * 0.6f, 0.160f}, {{0, 1.07f, 0}, 0.119f, 0.166f}, {{0, 0.90f, 0}, 0.166f, 0.205f}, {{0, 0.66f, 0}, 0.192f, 0.226f}},
           s.far ? 4 : 8, FB_chest, S_trim, s.body == 1 ? T_cloth : T_leather,
           [](V& v, float a, int i) {
             if (i >= 2) {
               const float z = std::sin(a), t = std::clamp((0.97f - v.p.y) / 0.35f, 0.f, 1.f);
               v.s = {z >= 0 ? FB_thighR : FB_thighL, FB_pelvis, t * std::min(1.f, 0.45f + 0.75f * std::fabs(z))};
             }
             if (i < 2) v.p.z *= 0.62f;
           },
           {1, 0, 0}, {0, 0, 1}, 2.35f, -0.95f, 0.95f);
  }
  if (s.cape) {
    B.loft({{{-0.004f, 1.49f, 0}, 0.085f, 0.105f}, {{-0.006f, 1.44f, 0}, 0.120f, 0.215f}, {{-0.010f, 1.25f, 0}, 0.160f, 0.250f}, {{-0.030f, 0.95f, 0}, 0.200f, 0.270f, 0.6f, FB_pelvis, FB_chest}, {{-0.060f, 0.65f, 0}, 0.230f, 0.285f, 1, FB_pelvis}, {{-0.085f, 0.40f, 0}, 0.250f, 0.300f, 1, FB_pelvis}},
           s.far ? 6 : 14, FB_chest, S_hat, T_cloth, [](V& v, float a, int i) { v.p.x += std::sin(a * 9.f) * 0.006f * (float)i; }, {1, 0, 0}, {0, 0, 1}, 2.2f, PI * 0.5f + 0.12f, PI * 1.5f - 0.12f);
    if (!s.far) B.ball({0.085f, 1.455f, 0.085f}, {0.014f, 0.018f, 0.018f}, FB_chest, S_accent, T_plain, 6);
  }
  if (s.sword) {  // sheathed at the left hip
    B.rod({0.09f, 1.03f, -0.185f}, {-0.36f, 0.42f, -0.235f}, 0.020f, 0.012f, FB_pelvis, S_leather, T_leather, 6, 0.5f);
    B.rod({0.125f, 1.078f, -0.181f}, {0.205f, 1.186f, -0.172f}, 0.012f, 0.012f, FB_pelvis, S_dark, T_leather, 6);
    B.rod({0.055f, 1.105f, -0.180f}, {0.165f, 1.025f, -0.180f}, 0.010f, 0.010f, FB_pelvis, S_accent, T_plain, 5);
    B.ball({0.212f, 1.195f, -0.171f}, {0.019f, 0.019f, 0.019f}, FB_pelvis, S_accent, T_plain, 6);
  }
  buildHead(B, s);
}

// ---------------------------------------------------------------- tools
// The fist closes round a point near (0.01, 0.80, ±0.19). With the arm hanging, the thumb points along +x, so a
// tool that stands up when the forearm is level is modelled along +x here.

const char* const kToolNames[] = {"tools", "knives", "needles", "spindle", "loom", "nets", "cauldron", "books", "quills", "instruments", "boats", "carts", "sacks",
                                  "barrels", "baskets", "cards", "bows", "weapons", "rope", "dyestuff", "horses", "lanterns", "lamp pole", "staff", "hoe", "axe",
                                  "sickle", "scythe", "rake", "flail", "seed basket", "line", "torn net", "eel basket", "tar brush", "lute", "pipe", "tabor", "ball", "hat", "hat with coins",
                                  "mug of ale", "mug of beer", "cup of wine", "tray of ale", "tray of beer", "tray of wine", "pail", "milk pail", "stool", "flask",
                                  "spade", "climbing hooks", "backpack", "pick", "folded table"};

// A mug standing along +x with its foot at c; drink 0 ale (wood), 1 beer (pewter), 2 wine (a cup on a stem).
void buildMug(Builder& B, Vector3 c, int drink, bool handle) {
  const int R = FB_handR;
  auto up = [&](float x, float y = 0.f, float z = 0.f) { return Vector3{c.x + x, c.y + y, c.z + z}; };
  if (drink == 2) {
    B.rod(up(0.f), up(0.008f), 0.032f, 0.030f, R, S_accent, T_plain, 9);
    B.rod(up(0.008f), up(0.055f), 0.007f, 0.010f, R, S_accent, T_plain, 6);
    B.rod(up(0.055f), up(0.125f), 0.020f, 0.038f, R, S_accent, T_plain, 10);
    B.rod(up(0.124f), up(0.127f), 0.033f, 0.033f, R, S_red, T_plain, 10);
    return;
  }
  const int slot = drink ? S_steel : S_wood, tile = drink ? T_plain : T_wood;
  B.rod(up(0.f), up(0.125f), 0.045f, 0.040f, R, slot, tile, 10);
  for (float x : {0.018f, 0.100f}) B.rod(up(x), up(x + 0.010f), 0.047f, 0.046f, R, drink ? S_accent : S_dark, T_plain, 10);
  B.ball(up(0.126f), {0.014f, 0.038f, 0.038f}, R, S_paper, T_plain, 8);  // the head on it
  if (!handle) return;
  B.rod(up(0.022f, 0.038f), up(0.026f, 0.080f), 0.009f, 0.009f, R, slot, tile, 5);
  B.rod(up(0.026f, 0.080f), up(0.096f, 0.080f), 0.009f, 0.009f, R, slot, tile, 5);
  B.rod(up(0.096f, 0.080f), up(0.100f, 0.036f), 0.009f, 0.009f, R, slot, tile, 5);
}

void buildTool(Builder& B, const std::string& t) {
  const float hy = 0.80f, hz = 0.190f;
  const int R = FB_handR, L = FB_handL;
  auto at = [&](float x, float y = 0, float z = 0) { return Vector3{0.012f + x, hy + y, hz + z}; };   // right fist
  auto lt = [&](float x, float y = 0, float z = 0) { return Vector3{0.012f + x, hy + y, -hz + z}; };  // left fist
  if (t == "tools") {  // hammer
    B.rod(at(-0.08f), at(0.27f), 0.012f, 0.013f, R, S_wood, T_wood);
    B.box(at(0.245f, -0.075f, -0.024f), at(0.295f, 0.060f, 0.024f), R, S_steel, T_plain);
  } else if (t == "mug of ale" || t == "mug of beer" || t == "cup of wine") {
    const int drink = t == "mug of ale" ? 0 : (t == "mug of beer" ? 1 : 2);
    buildMug(B, drink == 2 ? at(-0.03f, 0.f) : at(-0.055f, -0.075f), drink, true);  // the fist is round the handle
  } else if (t == "tray of ale" || t == "tray of beer" || t == "tray of wine") {
    const int drink = t == "tray of ale" ? 0 : (t == "tray of beer" ? 1 : 2);
    const Vector3 c = at(0.040f, -0.10f, -0.05f);  // on the palm, level when the forearm is
    B.rod(c, {c.x + 0.012f, c.y, c.z}, 0.185f, 0.190f, FB_handR, S_wood, T_wood, 16);
    B.rod({c.x + 0.012f, c.y, c.z}, {c.x + 0.016f, c.y, c.z}, 0.190f, 0.176f, FB_handR, S_dark, T_wood, 16);
    for (int k = 0; k < 4; ++k) {
      const float a = (float)k * PI * 0.5f + 0.6f;
      buildMug(B, {c.x + 0.015f, c.y + 0.105f * std::cos(a), c.z + 0.105f * std::sin(a)}, drink, true);
    }
  } else if (t == "flask") {  // of leather, upright in the fist, stoppered on a cord
    B.ball(at(0.f, -0.012f), {0.070f, 0.034f, 0.056f}, R, S_dark, T_plain, 10);
    B.rod(at(0.055f, -0.012f), at(0.098f, -0.012f), 0.019f, 0.014f, R, S_dark, T_plain, 8);
    B.rod(at(0.098f, -0.012f), at(0.112f, -0.012f), 0.017f, 0.017f, R, S_accent, T_plain, 8);
  } else if (t == "axe") {
    B.rod(at(-0.12f), at(0.42f), 0.013f, 0.014f, R, S_wood, T_wood);
    B.rod(at(0.37f, 0.01f), at(0.36f, -0.13f), 0.030f, 0.075f, R, S_steel, T_plain, 6, 0.22f);
  } else if (t == "knives") {
    B.rod(at(-0.05f), at(0.05f), 0.012f, 0.012f, R, S_dark, T_wood);
    B.rod(at(0.05f), at(0.22f, 0.012f), 0.020f, 0.003f, R, S_steel, T_plain, 6, 0.18f);
  } else if (t == "needles") {
    B.box(lt(-0.05f, -0.05f, -0.01f), lt(0.16f, 0.09f, 0.01f), L, S_trim, T_cloth);
    B.rod(at(-0.01f), at(0.08f), 0.003f, 0.001f, R, S_steel, T_plain, 4);
  } else if (t == "spindle") {
    B.rod(lt(-0.10f), lt(0.42f), 0.010f, 0.010f, L, S_wood, T_wood);
    B.rod(lt(0.24f), lt(0.43f), 0.045f, 0.022f, L, S_paper, T_hair, 8);
    B.rod(at(-0.01f, -0.02f), at(0.02f, -0.26f), 0.006f, 0.012f, R, S_wood, T_wood, 5);
  } else if (t == "loom" || t == "cards") {
    B.box(at(-0.09f, -0.02f, -0.02f), at(0.13f, 0.02f, 0.02f), R, S_wood, T_wood);
    B.box(lt(-0.09f, -0.02f, -0.05f), lt(0.13f, 0.01f, 0.05f), L, t == "loom" ? S_cloth : S_wood, T_cloth);
  } else if (t == "nets") {
    B.rod(at(-0.75f), at(0.95f), 0.014f, 0.012f, R, S_wood, T_wood);
    B.loft({{at(0.95f), 0.17f, 0.17f}, {at(1.00f, -0.12f), 0.14f, 0.14f}, {at(1.02f, -0.30f), 0.04f, 0.04f}}, 8, R, S_paper, T_mail);
  } else if (t == "cauldron" || t == "dyestuff") {  // ladle
    B.rod(at(0.12f), at(-0.40f), 0.009f, 0.009f, R, S_wood, T_wood);  // held downwards, into the pot
    B.ball(at(-0.43f), {0.045f, 0.028f, 0.040f}, R, t == "cauldron" ? S_steel : S_blue, T_plain, 7);
  } else if (t == "books") {
    B.box(lt(-0.10f, -0.09f, 0.00f), lt(0.13f, 0.09f, 0.045f), L, S_red, T_leather);
    B.box(lt(-0.09f, -0.095f, 0.006f), lt(0.125f, 0.095f, 0.039f), L, S_paper, T_plain);
  } else if (t == "quills") {
    B.box(lt(-0.10f, -0.08f, 0.010f), lt(0.16f, 0.08f, 0.016f), L, S_paper, T_plain);
    B.rod(at(-0.02f), at(0.20f, 0.03f), 0.003f, 0.016f, R, S_paper, T_hair, 5, 0.25f);
  } else if (t == "instruments") {  // lute
    B.ball(at(-0.02f, 0.02f, -0.12f), {0.15f, 0.05f, 0.11f}, R, S_wood, T_wood, 9);
    B.rod(at(0.10f, 0.03f, -0.14f), at(0.50f, 0.04f, -0.26f), 0.017f, 0.014f, R, S_dark, T_wood);
  } else if (t == "lute") {  // on a strap before the chest, the neck to the left
    const Vector3 body{0.20f, 1.13f, 0.10f}, neck{0.27f, 1.20f, -0.16f}, head{0.33f, 1.29f, -0.46f};
    B.ball(body, {0.075f, 0.13f, 0.18f}, FB_chest, S_wood, T_wood, 10);
    B.ball({0.262f, 1.145f, 0.08f}, {0.022f, 0.028f, 0.030f}, FB_chest, S_dark, T_plain, 8);  // the rose
    B.rod({0.25f, 1.17f, -0.05f}, neck, 0.030f, 0.021f, FB_chest, S_wood, T_wood);
    B.rod(neck, head, 0.021f, 0.017f, FB_chest, S_dark, T_wood);
    B.rod(head, {0.24f, 1.33f, -0.50f}, 0.018f, 0.012f, FB_chest, S_dark, T_wood);  // bent back
  } else if (t == "pipe") {
    B.rod({0.125f, 1.565f, 0.f}, {0.42f, 1.36f, 0.f}, 0.010f, 0.013f, FB_head, S_wood, T_wood);
    B.rod({0.42f, 1.36f, 0.f}, {0.46f, 1.33f, 0.f}, 0.013f, 0.028f, FB_head, S_wood, T_wood, 7);
  } else if (t == "tabor") {
    B.rod({0.27f, 0.90f, 0.f}, {0.30f, 1.08f, 0.f}, 0.150f, 0.150f, FB_pelvis, S_red, T_wood, 12);
    B.rod({0.301f, 1.08f, 0.f}, {0.303f, 1.092f, 0.f}, 0.156f, 0.150f, FB_pelvis, S_paper, T_plain, 12);
    B.rod({0.27f, 0.895f, 0.f}, {0.272f, 0.915f, 0.f}, 0.156f, 0.156f, FB_pelvis, S_accent, T_plain, 12);
    B.rod(at(-0.05f), at(0.26f), 0.008f, 0.010f, R, S_wood, T_wood, 5), B.rod(lt(-0.05f), lt(0.26f), 0.008f, 0.010f, L, S_wood, T_wood, 5);
  } else if (t == "ball") {
    B.ball({0, 0, 0}, {0.045f, 0.045f, 0.045f}, R, S_red, T_cloth, 8);
  } else if (t == "hat" || t == "hat with coins") {  // upside down on the ground
    B.loft({{{0, 0.01f, 0}, 0.08f, 0.09f}, {{0, 0.10f, 0}, 0.10f, 0.11f}, {{0, 0.11f, 0}, 0.19f, 0.20f}, {{0, 0.10f, 0}, 0.19f, 0.20f}}, 10, R, S_leather, T_leather, 2.f, true, false);
    B.loft({{{0, 0.105f, 0}, 0.098f, 0.108f}, {{0, 0.05f, 0}, 0.085f, 0.095f}}, 10, R, S_dark, T_leather, 2.f, false, true);
    if (t != "hat")
      for (int k = 0; k < 9; ++k) {
        const float a = 2.4f * (float)k, r = 0.020f * std::sqrt((float)k) * 1.3f, y = 0.055f + 0.006f * (float)(k % 3);
        B.rod({std::cos(a) * r, y, std::sin(a) * r}, {std::cos(a) * r + 0.001f, y + 0.006f, std::sin(a) * r}, 0.019f, 0.019f, R, S_glow, T_plain, 7);
      }
  } else if (t == "boats") {  // oar
    B.rod(at(-0.85f), at(1.00f), 0.016f, 0.015f, R, S_wood, T_wood);
    B.rod(at(-1.00f), at(-0.60f), 0.065f, 0.030f, R, S_wood, T_wood, 6, 0.2f);
  } else if (t == "sacks") {
    B.loft({{{0.24f, 0.98f, 0}, 0.09f, 0.10f}, {{0.25f, 1.06f, 0}, 0.13f, 0.16f}, {{0.24f, 1.20f, 0}, 0.12f, 0.15f}, {{0.22f, 1.30f, 0}, 0.05f, 0.05f}, {{0.22f, 1.35f, 0}, 0.07f, 0.06f}}, 9, FB_chest, S_straw, T_cloth, 2.3f, true, true);
  } else if (t == "barrels") {
    B.loft({{{0.26f, 0.99f, -0.17f}, 0.10f, 0.10f}, {{0.26f, 1.08f, 0}, 0.13f, 0.13f}, {{0.26f, 1.08f, 0}, 0.13f, 0.13f}, {{0.26f, 1.17f, 0.17f}, 0.10f, 0.10f}}, 9, FB_chest, S_wood, T_wood,
           [](V& v, float, int i) { v.p.y += i == 0 ? 0.08f : (i == 3 ? -0.10f : 0.f); }, {1, 0, 0}, {0, 1, 0}, 2.f, -PI, PI, true, true);
  } else if (t == "baskets" || t == "carts") {
    B.loft({{at(0.02f, -0.36f, 0.04f), 0.13f, 0.09f}, {at(0.02f, -0.18f, 0.04f), 0.17f, 0.12f}}, 9, R, S_straw, T_straw, 2.2f, true, false);
    B.loft({{at(0.02f, -0.20f, 0.04f), 0.15f, 0.105f}, {at(0.02f, -0.16f, 0.04f), 0.09f, 0.06f}}, 9, R, t == "carts" ? S_paper : S_red, T_hair, 2.f, false, true);
    B.loft({{at(-0.14f, -0.18f, 0.04f), 0.007f, 0.007f}, {at(-0.09f, -0.03f, 0.01f), 0.007f, 0.007f}, {at(0.02f, 0.0f, 0.f), 0.007f, 0.007f}, {at(0.12f, -0.03f, 0.01f), 0.007f, 0.007f}, {at(0.18f, -0.18f, 0.04f), 0.007f, 0.007f}}, 4, R, S_straw, T_straw);
  } else if (t == "bows") {
    std::vector<Ring> rs;
    for (int i = 0; i <= 8; ++i) {
      const float a = -1.f + 0.25f * (float)i;
      rs.push_back({lt(a * 0.72f, 0.18f * a * a - 0.0f), 0.013f * (1.1f - 0.6f * std::fabs(a)), 0.010f});
    }
    B.loft(rs, 5, L, S_wood, T_wood, [](V&, float, int) {}, {0, 1, 0}, {0, 0, 1});
    B.rod(lt(-0.72f, 0.18f), lt(0.72f, 0.18f), 0.002f, 0.002f, L, S_paper, T_plain, 3);
  } else if (t == "weapons") {  // sword
    B.rod(at(-0.09f), at(0.05f), 0.013f, 0.013f, R, S_dark, T_leather);
    B.ball(at(-0.105f), {0.020f, 0.020f, 0.020f}, R, S_accent, T_plain, 6);
    B.rod(at(0.06f, -0.095f), at(0.06f, 0.095f), 0.010f, 0.010f, R, S_accent, T_plain, 5);
    B.loft({{at(0.065f), 0.026f, 0.005f}, {at(0.65f), 0.020f, 0.004f}, {at(0.80f), 0.002f, 0.001f}}, 4, R, S_steel, T_plain, [](V&, float, int) {}, {0, 1, 0}, {0, 0, 1});
  } else if (t == "rope" || t == "horses") {
    for (int k = 0; k < 2; ++k) {
      std::vector<Ring> rs;
      for (int i = 0; i <= 8; ++i) {
        const float a = (float)i / 8 * 2 * PI;
        rs.push_back({at(0.09f * std::sin(a), -0.10f + 0.10f * std::cos(a), 0.02f * (float)k), 0.011f, 0.011f});
      }
      B.loft(rs, 4, R, t == "rope" ? S_straw : S_leather, T_straw, [](V&, float, int) {}, {0, 0, 1}, {0.7f, 0.7f, 0});
    }
  } else if (t == "lanterns") {
    B.rod(at(0), at(0, -0.10f), 0.005f, 0.005f, R, S_dark, T_plain, 4);
    B.box(at(-0.045f, -0.25f, -0.045f), at(0.045f, -0.12f, 0.045f), R, S_glow, T_plain);
    B.rod(at(0, -0.12f), at(0, -0.08f), 0.070f, 0.010f, R, S_dark, T_plain, 6);
    B.rod(at(0, -0.27f), at(0, -0.25f), 0.065f, 0.065f, R, S_dark, T_plain, 6);
  } else if (t == "lamp pole") {  // a wick on a pole, to reach the street lanterns with
    B.rod(at(-0.60f), at(1.12f), 0.014f, 0.011f, R, S_wood, T_wood);
    B.rod(at(1.10f), at(1.18f), 0.016f, 0.013f, R, S_dark, T_plain, 6);
    B.rod(at(1.17f), at(1.24f), 0.015f, 0.004f, R, S_glow, T_plain, 6);
  } else if (t == "staff") {
    B.rod(at(-0.95f), at(0.72f), 0.014f, 0.018f, R, S_wood, T_wood);
    B.ball(at(0.78f), {0.045f, 0.045f, 0.045f}, R, S_glow, T_plain, 8);
    for (int k = 0; k < 3; ++k) {
      const float a = (float)k * 2.1f;
      B.rod(at(0.69f), at(0.82f, 0.052f * std::cos(a), 0.052f * std::sin(a)), 0.012f, 0.004f, R, S_wood, T_wood, 4);
    }
  } else if (t == "sickle") {
    B.rod(at(-0.06f), at(0.08f), 0.014f, 0.013f, R, S_wood, T_wood);
    for (int k = 0; k < 6; ++k) {  // a hook of thin steel
      const float a = -0.6f + 0.55f * (float)k, b = a + 0.55f;
      B.rod(at(0.23f - 0.15f * std::cos(a), 0, -0.10f - 0.15f * std::sin(a)), at(0.23f - 0.15f * std::cos(b), 0, -0.10f - 0.15f * std::sin(b)), 0.016f - 0.002f * (float)k, 0.014f - 0.002f * (float)k, R, S_steel, T_plain, 5, 0.3f);
    }
  } else if (t == "scythe") {
    B.rod(at(-0.45f), at(1.05f), 0.015f, 0.014f, R, S_wood, T_wood);
    B.rod(at(-0.10f), at(-0.10f, 0.13f), 0.011f, 0.011f, R, S_wood, T_wood);
    B.rod(at(1.05f, 0, 0.02f), at(0.98f, 0.02f, -0.38f), 0.030f, 0.022f, R, S_steel, T_plain, 5, 0.18f);
    B.rod(at(0.98f, 0.02f, -0.38f), at(0.80f, 0.04f, -0.68f), 0.022f, 0.004f, R, S_steel, T_plain, 5, 0.18f);
  } else if (t == "rake") {
    B.rod(at(-0.75f), at(0.95f), 0.013f, 0.013f, R, S_wood, T_wood);
    B.rod(at(0.95f, 0, -0.28f), at(0.95f, 0, 0.28f), 0.014f, 0.014f, R, S_wood, T_wood);
    for (int k = 0; k < 7; ++k) B.rod(at(0.95f, 0, -0.27f + 0.09f * (float)k), at(0.94f, -0.10f, -0.27f + 0.09f * (float)k), 0.007f, 0.005f, R, S_wood, T_wood, 4);
  } else if (t == "flail") {
    B.rod(at(-0.55f), at(0.75f), 0.013f, 0.013f, R, S_wood, T_wood);
    B.rod(at(0.75f), at(0.80f, -0.05f), 0.008f, 0.008f, R, S_dark, T_plain, 4);
    B.rod(at(0.80f, -0.05f), at(1.05f, -0.50f), 0.020f, 0.024f, R, S_wood, T_wood);
  } else if (t == "line") {  // hauled in hand over hand, the wet end hanging over the side
    B.rod(at(0.02f, 0.02f), lt(0.02f, -0.02f), 0.009f, 0.009f, R, S_straw, T_straw, 5);
    B.rod(at(0.f, -0.02f), at(0.10f, -0.62f, 0.06f), 0.009f, 0.007f, R, S_straw, T_straw, 5);
  } else if (t == "torn net") {  // a piece of net over the left arm and a netting needle
    B.box(lt(-0.30f, -0.03f, -0.10f), lt(0.16f, 0.00f, 0.14f), L, S_straw, T_mail);
    B.box(lt(0.13f, -0.42f, -0.12f), lt(0.17f, 0.00f, 0.16f), L, S_straw, T_mail);
    B.rod(at(-0.04f), at(0.12f), 0.008f, 0.004f, R, S_wood, T_wood, 5);
  } else if (t == "eel basket") {  // a long trap of willow with a narrow neck
    B.loft({{at(-0.28f, -0.10f), 0.050f, 0.050f}, {at(-0.10f, -0.13f), 0.120f, 0.120f}, {at(0.30f, -0.13f), 0.130f, 0.130f}, {at(0.52f, -0.12f), 0.075f, 0.075f}, {at(0.62f, -0.12f), 0.110f, 0.110f}}, 9, R, S_straw, T_straw);
  } else if (t == "tar brush") {
    B.rod(at(-0.10f), at(0.34f), 0.012f, 0.012f, R, S_wood, T_wood);
    B.rod(at(0.33f), at(0.47f), 0.030f, 0.045f, R, S_dark, T_hair, 7);
  } else if (t == "pail") {  // hangs from the right hand by its bail
    B.rod(at(0.02f, -0.44f, 0.04f), at(0.02f, -0.18f, 0.04f), 0.105f, 0.135f, R, S_wood, T_wood, 11);
    B.rod(at(0.02f, -0.38f, 0.04f), at(0.02f, -0.355f, 0.04f), 0.114f, 0.117f, R, S_steel, T_plain, 11);
    B.rod(at(0.02f, -0.24f, 0.04f), at(0.02f, -0.215f, 0.04f), 0.130f, 0.133f, R, S_steel, T_plain, 11);
    B.rod(at(0.02f, -0.182f, 0.04f), at(0.02f, -0.174f, 0.04f), 0.120f, 0.120f, R, S_paper, T_plain, 11);  // the milk
    B.loft({{at(-0.11f, -0.18f, 0.04f), 0.006f, 0.006f}, {at(-0.08f, -0.05f, 0.02f), 0.006f, 0.006f}, {at(0.02f, 0.0f, 0.f), 0.007f, 0.007f}, {at(0.12f, -0.05f, 0.02f), 0.006f, 0.006f}, {at(0.15f, -0.18f, 0.04f), 0.006f, 0.006f}}, 4, R, S_steel, T_plain);
  } else if (t == "milk pail") {  // on the ground
    B.rod({0, 0.0f, 0}, {0, 0.26f, 0}, 0.115f, 0.145f, FB_pelvis, S_wood, T_wood, 11);
    B.rod({0, 0.05f, 0}, {0, 0.075f, 0}, 0.124f, 0.127f, FB_pelvis, S_steel, T_plain, 11);
    B.rod({0, 0.19f, 0}, {0, 0.215f, 0}, 0.140f, 0.143f, FB_pelvis, S_steel, T_plain, 11);
    B.rod({0, 0.258f, 0}, {0, 0.266f, 0}, 0.128f, 0.128f, FB_pelvis, S_paper, T_plain, 11);
  } else if (t == "stool") {
    B.rod({0, 0.24f, 0}, {0, 0.28f, 0}, 0.16f, 0.16f, FB_pelvis, S_wood, T_wood, 11);
    for (int k = 0; k < 3; ++k) {
      const float c = std::cos(2.0944f * (float)k), s = std::sin(2.0944f * (float)k);
      B.rod({0.13f * c, 0.f, 0.13f * s}, {0.08f * c, 0.25f, 0.08f * s}, 0.016f, 0.018f, FB_pelvis, S_dark, T_wood);
    }
  } else if (t == "seed basket") {
    B.rod(lt(0.02f, -0.02f, 0.02f), lt(0.02f, 0.13f, 0.02f), 0.13f, 0.17f, L, S_wood, T_wood, 9);
  } else if (t == "spade") {
    B.rod(at(-0.42f), at(0.62f), 0.015f, 0.015f, R, S_wood, T_wood);
    B.rod(at(-0.42f, 0.f, -0.06f), at(-0.42f, 0.f, 0.06f), 0.014f, 0.014f, R, S_wood, T_wood);
    B.rod(at(0.54f), at(0.66f), 0.020f, 0.024f, R, S_steel, T_plain, 6);
    B.rod(at(0.64f), at(0.90f), 0.100f, 0.070f, R, S_steel, T_plain, 6, 0.14f);
  } else if (t == "pick") {
    B.rod(at(-0.30f), at(0.46f), 0.015f, 0.017f, R, S_wood, T_wood);
    B.rod(at(0.43f, 0.02f), at(0.40f, -0.29f), 0.022f, 0.004f, R, S_steel, T_plain, 6);
    B.rod(at(0.43f, -0.02f), at(0.40f, 0.27f), 0.022f, 0.006f, R, S_steel, T_plain, 6);
  } else if (t == "folded table") {  // the two halves of the board face to face with the legs between, by a strap
    for (float z : {0.035f, 0.085f}) B.box(at(-0.36f, -0.60f, z), at(0.40f, -0.02f, z + 0.024f), R, S_wood, T_wood);
    B.box(at(-0.30f, -0.56f, 0.059f), at(0.34f, -0.50f, 0.085f), R, S_dark, T_wood);
    B.box(at(-0.30f, -0.12f, 0.059f), at(0.34f, -0.06f, 0.085f), R, S_dark, T_wood);
    for (float x : {-0.17f, 0.21f}) B.rod(at(x, -0.61f, 0.072f), at(x, -0.01f, 0.072f), 0.045f, 0.045f, R, S_leather, T_leather, 4);
    B.rod(at(-0.06f, 0.f, 0.03f), at(0.08f, 0.f, 0.03f), 0.012f, 0.012f, R, S_leather, T_leather, 5);
  } else if (t == "climbing hooks") {  // a grip across each fist, and a claw that goes on from the forearm and bends into the rock
    for (int s = 0; s < 2; ++s) {
      const int b = s ? L : R;
      auto h = [&](float x, float y) { return s ? lt(x, y) : at(x, y); };
      B.rod(h(-0.06f, 0.f), h(0.09f, 0.f), 0.013f, 0.013f, b, S_wood, T_wood);
      B.rod(h(0.075f, 0.f), h(0.055f, -0.17f), 0.012f, 0.012f, b, S_steel, T_plain, 6);
      B.rod(h(0.055f, -0.165f), h(-0.04f, -0.235f), 0.013f, 0.010f, b, S_steel, T_plain, 6);
      B.rod(h(-0.04f, -0.235f), h(-0.14f, -0.225f), 0.011f, 0.002f, b, S_steel, T_plain, 6);
    }
  } else if (t == "backpack") {
    B.ball({-0.215f, 1.23f, 0.f}, {0.105f, 0.190f, 0.150f}, FB_chest, S_wood, T_leather, 9);
    B.box({-0.32f, 1.04f, -0.135f}, {-0.135f, 1.32f, 0.135f}, FB_chest, S_wood, T_leather);
    B.box({-0.345f, 1.09f, -0.08f}, {-0.30f, 1.20f, 0.08f}, FB_chest, S_dark, T_leather);
    B.rod({-0.20f, 1.455f, -0.25f}, {-0.20f, 1.455f, 0.25f}, 0.072f, 0.072f, FB_chest, S_straw, T_cloth, 9);  // the camp roll
    for (float z : {-0.14f, 0.14f}) {
      B.rod({-0.20f, 1.455f, z - 0.012f}, {-0.20f, 1.455f, z + 0.012f}, 0.077f, 0.077f, FB_chest, S_dark, T_leather, 9);
      B.rod({-0.15f, 1.40f, z * 0.8f}, {0.05f, 1.475f, z * 0.8f}, 0.013f, 0.013f, FB_chest, S_dark, T_leather, 5);  // over the shoulders
      B.rod({0.05f, 1.475f, z * 0.8f}, {0.135f, 1.33f, z * 0.85f}, 0.013f, 0.013f, FB_chest, S_dark, T_leather, 5);
      B.rod({0.135f, 1.33f, z * 0.85f}, {0.02f, 1.14f, z * 1.28f}, 0.013f, 0.013f, FB_chest, S_dark, T_leather, 5);
    }
  } else if (t == "hoe") {
    B.rod(at(-0.80f), at(0.80f), 0.014f, 0.014f, R, S_wood, T_wood);
    B.rod(at(0.79f, 0.02f), at(0.74f, -0.17f), 0.014f, 0.060f, R, S_steel, T_plain, 6, 0.15f);
  }
}

// A ware carried before the chest, or three of them.
void buildWare(Builder& B, const std::string& id, bool armful) {
  const std::vector<WarePart> parts = warePartsOf(id);
  float wide = 0.01f, high = 0.01f;
  for (const WarePart& p : parts) {
    if (p.kind == WarePart::Rod) wide = std::max({wide, std::fabs(p.a.x) + p.r0, std::fabs(p.b.x) + p.r1}), high = std::max({high, p.a.y, p.b.y});
    else wide = std::max(wide, std::fabs(p.a.x) + p.b.x), high = std::max(high, p.a.y + p.b.y);
  }
  const float k = std::min(1.7f, (armful ? 0.115f : 0.20f) / wide);
  for (int i = 0; i < (armful ? 3 : 1); ++i) {
    const Vector3 at{0.27f, std::max(1.02f, 1.13f - high * k * 0.5f) + (i == 2 ? high * k * 0.85f : 0.f), armful && i < 2 ? (i ? 0.10f : -0.10f) : 0.f};
    auto to = [&](const Vector3& v) { return Vector3{at.x + v.z * k, at.y + v.y * k, at.z + v.x * k}; };
    for (const WarePart& p : parts) {
      const Vector3 a = to(p.a);
      if (p.kind == WarePart::Box) B.box({a.x - p.b.z * k, a.y - p.b.y * k, a.z - p.b.x * k}, {a.x + p.b.z * k, a.y + p.b.y * k, a.z + p.b.x * k}, FB_chest, p.dye, T_plain);
      else if (p.kind == WarePart::Ball) B.ball(a, {p.b.z * k, p.b.y * k, p.b.x * k}, FB_chest, p.dye, T_plain, p.sides);
      else B.rod(a, to(p.b), p.r0 * k, p.r1 * k, FB_chest, p.dye, T_plain, p.sides);
    }
  }
}

std::vector<std::string> gWares;  // by resource; each has two models behind those of kToolNames

// ---------------------------------------------------------------- shaders

const char* kFigureVS =
    "uniform mat4 uBones[15];\n"  // already relative to the camera
    "flat out int vSlot;\n"
    "void main(){\n"
    "  int ab = int(vertexTexCoord2.x + 0.5);\n"
    "  mat4 m = uBones[ab % 16] * vertexTexCoord2.y + uBones[ab / 16] * (1.0 - vertexTexCoord2.y);\n"
    "  vec4 p = m * vec4(vertexPosition, 1.0);\n"
    "  vRel = p.xyz;\n"
    "  vNormal = mat3(m) * vertexNormal;\n"
    "  vUv = vertexTexCoord;\n"
    "  vColor = vertexColor;\n"
    "  vSlot = int(vertexColor.r * 255.0 + 0.5);\n"
    "  gl_Position = uVP * vec4(p.xyz, 1.0);\n"
    "}\n";

const char* kFigureFS =
    "flat in int vSlot;\n"
    "uniform vec3 uPal[32];\n"
    "void main(){\n"
    "  vec4 t = texture(texture0, vUv);\n"
    "  vec3 base = uPal[vSlot];\n"
    "  vec3 col = mix(t.rgb, t.rgb * base, t.a) * (vColor.g * 1.275);\n"
    "  vec3 n = normalize(vNormal);\n"
    "  if (!gl_FrontFacing && dot(n, vRel) > 0.0) n = -n;\n"
    "  vec3 l = lightOn(n, vRel);\n"
    "  if (vSlot == 9) {\n"  // steel
    "    vec3 h = normalize(uSunDir - normalize(vRel));\n"
    "    l += uSun * pow(max(dot(n, h), 0.0), 24.0) * 0.9 * shadowAt(vRel, n);\n"
    "  }\n"
    "  if (vSlot == 13) l = vec3(1.15);\n"  // glows by itself
    "  finalColor = vec4(finish(col * l, vRel), 1.0);\n"
    "}\n";

// People far away: one small mesh for everybody. The slot in vertexColor.r is 0 cloth, 1 legs, 2 skin, 3 hat or hair;
// vertexColor.g is the side a leg is on.
const char* kPlainVS =
    "layout(location=9) in vec4 at;\n"      // relative to the camera, and size
    "layout(location=10) in vec4 turn;\n"   // cos and sin of the yaw, stride, 1 for a gown
    "layout(location=11) in vec4 cloth;\n"
    "layout(location=12) in vec4 legs;\n"
    "layout(location=13) in vec4 skin;\n"
    "layout(location=14) in vec4 top;\n"
    "void main(){\n"
    "  int slot = int(vertexColor.r * 255.0 + 0.5);\n"
    "  vec3 p = vertexPosition;\n"
    "  if (slot == 1) {\n"
    "    float low = clamp(1.0 - p.y / 0.9, 0.0, 1.0);\n"
    "    if (turn.w > 0.5) p.xz *= 1.0 + 0.9 * low;\n"
    "    else if (turn.z != 0.0) p.x += sin(turn.z) * 0.28 * low * (vertexColor.g > 0.5 ? 1.0 : -1.0);\n"
    "  }\n"
    "  p *= at.w;\n"
    "  p = vec3(p.x * turn.x - p.z * turn.y, p.y, p.x * turn.y + p.z * turn.x);\n"
    "  vRel = at.xyz + p;\n"
    "  vNormal = vec3(vertexNormal.x * turn.x - vertexNormal.z * turn.y, vertexNormal.y, vertexNormal.x * turn.y + vertexNormal.z * turn.x);\n"
    "  vUv = vec2(0.0);\n"
    "  vColor = slot == 0 ? cloth : (slot == 1 ? legs : (slot == 2 ? skin : top));\n"
    "  gl_Position = uVP * vec4(vRel, 1.0);\n"
    "}\n";

const char* kPlainFS =
    "void main(){ finalColor = vec4(finish(vColor.rgb * 0.92 * lightOn(normalize(vNormal), vRel), vRel), 1.0); }\n";

Mesh plainMesh() {
  struct Part { Vector3 mid, low, high; float y0, y1; int slot, side; };  // half widths at the bottom and at the top
  static const Part kParts[] = {
      {{0, 0, 0.085f}, {0.06f, 0, 0.05f}, {0.09f, 0, 0.085f}, 0, 0.92f, 1, 1},   {{0, 0, -0.085f}, {0.06f, 0, 0.05f}, {0.09f, 0, 0.085f}, 0, 0.92f, 1, 0},
      {{0, 0, 0}, {0.11f, 0, 0.17f}, {0.11f, 0, 0.21f}, 0.88f, 1.47f, 0, 0},     {{0, 0, 0.24f}, {0.04f, 0, 0.035f}, {0.05f, 0, 0.05f}, 0.85f, 1.42f, 0, 0},
      {{0, 0, -0.24f}, {0.04f, 0, 0.035f}, {0.05f, 0, 0.05f}, 0.85f, 1.42f, 0, 0}, {{0.01f, 0, 0}, {0.06f, 0, 0.055f}, {0.10f, 0, 0.085f}, 1.45f, 1.70f, 2, 0},
      {{-0.01f, 0, 0}, {0.125f, 0, 0.11f}, {0.07f, 0, 0.065f}, 1.68f, 1.80f, 3, 0}};
  Mesh m = {};
  const int n = (int)(sizeof(kParts) / sizeof(kParts[0]));
  m.vertexCount = n * 20, m.triangleCount = n * 10;
  m.vertices = (float*)MemAlloc((unsigned)(sizeof(float) * 3 * (size_t)m.vertexCount));
  m.normals = (float*)MemAlloc((unsigned)(sizeof(float) * 3 * (size_t)m.vertexCount));
  m.colors = (unsigned char*)MemAlloc((unsigned)(4 * (size_t)m.vertexCount));
  m.indices = (unsigned short*)MemAlloc((unsigned)(sizeof(unsigned short) * 3 * (size_t)m.triangleCount));
  int v = 0, t = 0;
  for (const Part& p : kParts)
    for (int f = 0; f < 5; ++f) {  // four sides and the top
      const Vector3 nn = f == 4 ? Vector3{0, 1, 0} : Vector3{f == 0 ? 1.f : (f == 2 ? -1.f : 0.f), 0, f == 1 ? 1.f : (f == 3 ? -1.f : 0.f)};
      static const float kX[4] = {1, -1, -1, 1}, kZ[4] = {1, 1, -1, -1};
      for (int k = 0; k < 4; ++k) {
        const bool up = f == 4 || k >= 2;
        const int c = f == 4 ? k : (k == 0 || k == 3 ? (f + 3) % 4 : f);  // which corner of the box
        const Vector3& w = up ? p.high : p.low;
        const Vector3 at{p.mid.x + kX[c] * w.x, up ? p.y1 : p.y0, p.mid.z + kZ[c] * w.z};
        std::memcpy(m.vertices + (v + k) * 3, &at, 12), std::memcpy(m.normals + (v + k) * 3, &nn, 12);
        const unsigned char col[4] = {(unsigned char)p.slot, (unsigned char)(p.side * 255), 0, 255};
        std::memcpy(m.colors + (v + k) * 4, col, 4);
      }
      for (int k : {0, 1, 2, 0, 2, 3}) m.indices[t++] = (unsigned short)(v + k);
      v += 4;
    }
  UploadMesh(&m, false);
  return m;
}

Vector3 rgb(int r, int g, int b) { return {(float)r / 255.f, (float)g / 255.f, (float)b / 255.f}; }


}  // namespace

// ---------------------------------------------------------------- poses

void FigurePose::blendTo(const FigurePose& to, float k) {
  k = std::clamp(k, 0.f, 1.f);
  for (int i = 0; i < FB_COUNT; ++i) {
    j[i].swing += (to.j[i].swing - j[i].swing) * k;
    j[i].side += (to.j[i].side - j[i].side) * k;
    j[i].twist += (to.j[i].twist - j[i].twist) * k;
  }
  grounded = to.grounded;
  lift += (to.lift - lift) * k;
}

float strideAdvance(float metres, float speed) {
  const float run = std::clamp((speed - 2.2f) / 5.f, 0.f, 1.f);
  return metres * 2.f * PI / (1.45f + 2.1f * run);
}

constexpr float kThrows = 1.5f;  // a second

Vector3 jugglerBall(float time, int k) {
  // from hand to hand and back; the hands throw in turn
  const float u = time * kThrows / 2.f + (float)k / 3.f * 1.f, v = (u - std::floor(u)) * 2.f;
  const bool back = v >= 1.f;
  const float w = back ? v - 1.f : v, side = back ? -1.f : 1.f;  // starts at the right hand
  const float held = 0.22f, f = std::max(0.f, (w - held) / (1.f - held));
  return {0.40f, 1.10f + (f > 0.f ? 4.f * 0.62f * f * (1.f - f) : -0.05f * std::sin(w / held * PI)), side * (0.21f - 0.42f * f)};
}

FigurePose poseFor(const FigureMotion& m) {
  FigurePose p;
  auto& j = p.j;
  const float t = m.time, breathe = std::sin(t * 1.7f);
  // standing: weight a little to one side, arms loose
  const float sway = std::sin(t * 0.43f);
  j[FB_chest].swing = 0.02f + 0.012f * breathe;
  j[FB_pelvis].side = 0.02f * sway;
  j[FB_chest].side = -0.03f * sway;
  j[FB_head].twist = 0.35f * std::sin(t * 0.31f) * std::sin(t * 0.17f + 1.f);
  for (int s = 0; s < 2; ++s) {
    const int arm = s ? FB_armL : FB_armR, th = s ? FB_thighL : FB_thighR;
    j[arm] = {0.04f + 0.02f * breathe, 0.10f, 0.f};
    j[arm + 1].swing = 0.22f;
    j[th] = {0.02f, 0.06f, 0.08f};
    j[th + 1].swing = -0.05f;
    j[th + 2].swing = 0.03f;
  }
  // arms: swing at the shoulder, elbow, out to the side
  auto arm = [&](bool left, float swing, float elbow, float side = 0.10f, float twist = 0.f, float wrist = 0.f) {
    const int a = left ? FB_armL : FB_armR;
    j[a] = {swing, side, twist};
    j[a + 1].swing = elbow;
    j[a + 2].swing = wrist;
  };
  auto carryPose = [&] {
    if (m.carry == 1) arm(false, 0.18f + 0.04f * std::sin(m.stride), 1.42f, 0.22f);
    else if (m.carry == 2) arm(false, 0.05f + 0.10f * std::sin(m.stride), 0.12f, 0.20f);
    else if (m.carry == 4) arm(false, 0.22f, 1.35f, 0.03f, 0.05f);
    else if (m.carry == 3) arm(false, 0.50f, 1.35f, 0.02f, 0.45f), arm(true, 0.50f, 1.35f, 0.02f, 0.45f), j[FB_chest].swing = -0.06f;
  };
  switch (m.act) {
    case FigureAct::Walk: {
      const float run = std::clamp((m.speed - 2.2f) / 5.f, 0.f, 1.f), a = Lerp(0.44f, 0.86f, run), ph = m.stride;
      for (int s = 0; s < 2; ++s) {
        const int th = s ? FB_thighL : FB_thighR;
        const float q = ph + (s ? PI : 0.f), sn = std::sin(q), cs = std::cos(q);
        j[th] = {a * sn + 0.10f * run + 0.05f, 0.015f, 0.03f};
        j[th + 1].swing = -(0.10f + 0.12f * run + Lerp(0.85f, 1.45f, run) * std::pow(std::max(0.f, std::cos(q + 0.35f)), 1.5f));  // bent while it comes forward
        j[th + 2].swing = std::clamp(-(j[th].swing + j[th + 1].swing), -0.45f, 0.25f) - 0.35f * std::max(0.f, -cs) * std::max(0.f, -sn);  // flat on the ground, then off the toes
        arm(s, -Lerp(0.36f, 0.80f, run) * sn + 0.04f, Lerp(0.30f, 1.45f, run) - 0.14f * sn, 0.09f + 0.05f * run);
      }
      j[FB_pelvis] = {0.02f + 0.12f * run, 0.035f * std::sin(ph), 0.10f * std::sin(ph)};
      j[FB_chest] = {0.02f + 0.10f * run, -0.03f * std::sin(ph), -0.20f * std::sin(ph)};
      j[FB_head] = {-0.02f - 0.16f * run, 0.f, 0.08f * std::sin(ph)};
      carryPose();
    } break;
    case FigureAct::Talk: {
      const float g = ease(0.5f + 0.5f * std::sin(t * 0.9f)), w = std::sin(t * 3.7f);
      arm(false, 0.30f + 0.45f * g, 0.75f + 0.75f * g + 0.14f * w, 0.16f, -0.15f * w);
      arm(true, 0.12f + 0.25f * (1.f - g), 0.45f + 0.7f * (1.f - g), 0.12f, 0.f);
      j[FB_head].swing = 0.05f * std::sin(t * 2.9f);
      j[FB_head].twist = 0.10f * std::sin(t * 0.8f);
      if (m.carry == 1 || m.carry >= 3) carryPose();
    } break;
    case FigureAct::Scold: {  // a finger in the other's face, a fist on the hip
      const float jab = ease(std::clamp(0.5f + 0.9f * std::sin(t * 6.5f), 0.f, 1.f));
      arm(false, 1.05f + 0.30f * jab, 0.95f - 0.60f * jab, 0.10f, 0.f);
      arm(true, -0.25f, 1.55f, 0.55f, 0.35f);
      j[FB_head].swing = 0.10f + 0.10f * jab;
      j[FB_head].twist = 0.16f * std::sin(t * 2.3f);
      if (m.carry == 1 || m.carry == 3) carryPose();
    } break;
    case FigureAct::Eat: {
      const float g = ease(std::clamp(std::sin(t * 1.5f) * 1.4f + 0.4f, 0.f, 1.f));
      arm(false, 0.45f + 0.55f * g, 1.35f + 0.85f * g, 0.10f, 0.55f);
      arm(true, 0.42f, 1.25f, 0.06f, 0.45f);
      j[FB_head].swing = 0.20f - 0.10f * g;
    } break;
    case FigureAct::Reap: {
      const float c = t * 0.55f - std::floor(t * 0.55f), cut = c < 0.45f ? ease(c / 0.45f) : 1.f - ease((c - 0.45f) / 0.55f);  // out to the right, then drawn in
      arm(false, 1.05f - 0.15f * cut, 0.35f + 0.45f * cut, 0.55f - 0.50f * cut, 0.2f, -0.30f);
      arm(true, 1.15f, 0.40f + 0.12f * cut, 0.05f, 0.25f);  // holds the stalks
      j[FB_pelvis].swing = 0.42f, j[FB_chest] = {0.52f, 0.f, 0.22f - 0.34f * cut};
      j[FB_head] = {-0.20f, 0.f, 0.f};
      j[FB_thighL].swing = 0.62f, j[FB_shinL].swing = -0.62f, j[FB_thighR].swing = 0.16f, j[FB_shinR].swing = -0.52f;
    } break;
    case FigureAct::Mow: {
      const float s = std::sin(t * 1.9f);
      arm(false, 0.62f, 0.28f, 0.16f, 0.25f, -0.85f), arm(true, 0.78f, 0.55f, 0.10f, 0.45f);
      j[FB_pelvis] = {0.14f, 0.f, 0.18f * s}, j[FB_chest] = {0.24f, 0.f, 0.60f * s}, j[FB_head] = {0.16f, 0.f, -0.35f * s};
      j[FB_thighL] = {0.26f, 0.10f, 0.f}, j[FB_shinL].swing = -0.24f, j[FB_thighR] = {0.02f, 0.10f, 0.f}, j[FB_shinR].swing = -0.18f;
    } break;
    case FigureAct::Thresh: {
      const float c = t * 0.75f - std::floor(t * 0.75f), up = c < 0.5f ? ease(c / 0.5f) : (c < 0.68f ? 1.f - ease((c - 0.5f) / 0.18f) : 0.f);
      arm(false, 0.72f + 1.35f * up, 0.45f + 0.75f * up, 0.02f, 0.35f, -0.95f + 0.75f * up);
      arm(true, 0.95f + 1.05f * up, 0.45f + 0.75f * up, 0.0f, 0.50f);
      j[FB_pelvis].swing = 0.16f - 0.12f * up, j[FB_chest].swing = 0.26f - 0.30f * up, j[FB_head].swing = 0.16f;
      j[FB_thighL].swing = 0.26f, j[FB_shinL].swing = -0.26f, j[FB_thighR].swing = -0.08f, j[FB_shinR].swing = -0.14f;
    } break;
    case FigureAct::Rake: {
      const float s = 0.5f + 0.5f * std::sin(t * 2.0f);  // reach out, draw in
      arm(false, 0.62f + 0.40f * s, 0.95f - 0.60f * s, 0.04f, 0.35f, -1.25f + 0.15f * s), arm(true, 0.90f + 0.35f * s, 0.95f - 0.55f * s, 0.02f, 0.45f);
      j[FB_pelvis].swing = 0.10f + 0.08f * s, j[FB_chest] = {0.14f + 0.16f * s, 0.f, -0.10f}, j[FB_head].swing = 0.14f;
      j[FB_thighL].swing = 0.30f, j[FB_shinL].swing = -0.26f, j[FB_thighR].swing = -0.10f, j[FB_shinR].swing = -0.16f;
    } break;
    case FigureAct::Sow: {
      const float c = t * 0.5f - std::floor(t * 0.5f), cast = c < 0.4f ? 0.f : (c < 0.62f ? ease((c - 0.4f) / 0.22f) : 1.f - ease((c - 0.62f) / 0.38f));  // into the basket, and a wide throw
      arm(false, 0.45f + 0.35f * cast, 1.35f - 0.95f * cast, 0.05f + 0.75f * cast, 0.70f - 0.95f * cast);
      arm(true, 0.35f, 1.35f, 0.06f, 0.35f);
      j[FB_chest] = {0.06f, 0.f, 0.32f * cast - 0.12f}, j[FB_head].swing = 0.10f;
    } break;
    case FigureAct::Row: {
      const float s = std::sin(t * 2.6f), c = std::cos(t * 2.6f);  // lean in, pull, lift the blade
      arm(false, 0.85f + 0.32f * s, 0.75f - 0.55f * s, 0.05f, 0.18f, 0.12f * c), arm(true, 0.85f + 0.32f * s, 0.75f - 0.55f * s, 0.05f, 0.18f, 0.12f * c);
      j[FB_pelvis].swing = 0.05f + 0.10f * s, j[FB_chest] = {0.12f + 0.24f * s, 0.f, 0.f}, j[FB_head] = {-0.10f, 0.f, 0.f};
    } break;
    case FigureAct::Haul: {
      const float q = t * 2.2f, r = 0.5f + 0.5f * std::sin(q), l = 1.f - r;  // hand over hand
      arm(false, 0.55f + 0.50f * r, 1.25f - 0.80f * r, 0.04f, 0.30f), arm(true, 0.55f + 0.50f * l, 1.25f - 0.80f * l, 0.04f, 0.30f);
      j[FB_pelvis].swing = 0.14f, j[FB_chest] = {0.30f, 0.f, 0.14f * std::sin(q)}, j[FB_head] = {0.18f, 0.f, 0.f};
      j[FB_thighL].swing = 0.40f, j[FB_shinL].swing = -0.44f, j[FB_thighR].swing = -0.04f, j[FB_shinR].swing = -0.30f;
    } break;
    case FigureAct::Strum: {
      const float s = std::sin(t * 9.f), l = std::sin(t * 1.3f);
      arm(false, 0.18f, 1.45f + 0.10f * s, 0.16f, 0.55f + 0.10f * s, 0.f);
      arm(true, 0.62f, 1.30f + 0.06f * l, 0.38f, -0.10f + 0.05f * l, 0.f);
      j[FB_pelvis].side = 0.03f * std::sin(t * 2.2f), j[FB_chest].side = -0.05f * std::sin(t * 2.2f);
      j[FB_head] = {0.10f + 0.05f * std::sin(t * 4.4f), 0.08f * l, -0.12f};
    } break;
    case FigureAct::Pipe: {
      const float s = std::sin(t * 7.f);
      arm(false, 0.95f, 1.45f + 0.02f * s, 0.02f, 0.50f), arm(true, 0.80f, 1.55f - 0.02f * s, 0.02f, 0.50f);
      j[FB_pelvis].side = 0.04f * std::sin(t * 2.6f), j[FB_chest] = {-0.03f, -0.06f * std::sin(t * 2.6f), 0.08f * std::sin(t * 1.3f)};
      j[FB_head] = {0.04f, 0.f, 0.f};
    } break;
    case FigureAct::Drum: {
      const float r = std::pow(0.5f + 0.5f * std::sin(t * 8.5f), 2.f), l = std::pow(0.5f - 0.5f * std::sin(t * 8.5f), 2.f);
      arm(false, 0.12f + 0.10f * r, 1.25f + 0.35f * r, 0.12f, 0.35f, -0.25f), arm(true, 0.12f + 0.10f * l, 1.25f + 0.35f * l, 0.12f, 0.35f, -0.25f);
      j[FB_chest] = {0.04f, 0.04f * std::sin(t * 4.2f), 0.f}, j[FB_head] = {0.10f + 0.06f * std::sin(t * 8.5f), 0.f, 0.f};
    } break;
    case FigureAct::Juggle: {
      const float a = t * kThrows * PI, r = std::sin(a), l = -r;
      arm(false, 0.22f + 0.05f * r, 1.42f + 0.16f * r, 0.06f, 0.05f), arm(true, 0.22f + 0.05f * l, 1.42f + 0.16f * l, 0.06f, 0.05f);
      j[FB_head] = {-0.22f, 0.f, 0.04f * r}, j[FB_chest].swing = -0.03f;
    } break;
    case FigureAct::Tell: {
      const float g = ease(0.5f + 0.5f * std::sin(t * 0.8f)), h = ease(0.5f + 0.5f * std::sin(t * 0.53f + 1.f)), w = std::sin(t * 3.1f);
      arm(false, 0.45f + 1.05f * g, 0.70f + 0.35f * (1.f - g) + 0.10f * w, 0.25f + 0.35f * g, -0.15f);
      arm(true, 0.35f + 0.80f * h, 0.80f + 0.30f * (1.f - h) - 0.10f * w, 0.25f + 0.45f * h, -0.15f);
      j[FB_pelvis].swing = 0.05f * g, j[FB_chest] = {0.10f * h, 0.f, 0.30f * std::sin(t * 0.45f)};
      j[FB_head] = {0.05f * std::sin(t * 2.9f), 0.f, 0.35f * std::sin(t * 0.45f)};
    } break;
    case FigureAct::Clap: {
      const float c = std::pow(0.5f + 0.5f * std::sin(t * 13.f), 2.f);
      arm(false, 0.80f, 1.25f, 0.02f + 0.03f * c, 0.42f - 0.30f * c), arm(true, 0.80f, 1.25f, 0.02f + 0.03f * c, 0.42f - 0.30f * c);
      j[FB_head].twist = 0.f;
    } break;
    case FigureAct::Drink: {
      const float c = std::fmod(t, 8.f), up = c < 0.9f ? ease(c / 0.9f) : (c < 2.6f ? 1.f : (c < 3.5f ? 1.f - ease((c - 2.6f) / 0.9f) : 0.f));
      arm(false, 0.18f + 0.80f * up, 1.42f + 0.74f * up, 0.20f - 0.10f * up, 0.10f + 0.32f * up, -0.75f * up);
      arm(true, 0.06f, 0.35f, 0.10f);
      j[FB_head] = {-0.16f * up, 0.f, (1.f - up) * 0.30f * std::sin(t * 0.31f)};
    } break;
    case FigureAct::Call:
      arm(false, 2.35f + 0.10f * std::sin(t * 6.f), 0.45f + 0.20f * std::sin(t * 6.f), 0.18f, 0.f, 0.f);
      j[FB_head] = {-0.10f, 0.f, 0.20f * std::sin(t * 0.8f)};
      break;
    case FigureAct::Beg: {
      const float s = std::sin(t * 0.7f);
      arm(false, 0.95f + 0.05f * s, 0.45f, 0.02f, 0.10f, 0.f), arm(true, 0.35f, 1.55f, 0.02f, 0.55f);
      for (int th : {FB_thighL, FB_thighR}) j[th].swing = 0.06f, j[th + 1].swing = -1.52f, j[th + 2].swing = -0.9f;
      j[FB_pelvis].swing = 0.04f, j[FB_chest] = {0.24f + 0.03f * s, 0.f, 0.f}, j[FB_head] = {-0.14f, 0.f, 0.25f * std::sin(t * 0.31f)};
    } break;
    case FigureAct::Milk: {
      const float s = std::sin(t * 5.2f);  // one hand draws while the other lets go
      arm(false, 0.80f + 0.05f * s, 0.42f + 0.10f * s, 0.02f, 0.22f, 0.f), arm(true, 0.80f - 0.05f * s, 0.42f - 0.10f * s, 0.02f, 0.22f, 0.f);
      j[FB_thighL].swing = 1.72f, j[FB_shinL].swing = -1.62f, j[FB_thighR].swing = 1.72f, j[FB_shinR].swing = -1.62f;
      j[FB_thighL].side = j[FB_thighR].side = 0.30f;
      j[FB_pelvis].swing = 0.10f, j[FB_chest] = {0.30f, 0.f, 0.f}, j[FB_head] = {0.12f, 0.f, 0.22f};
    } break;
    case FigureAct::Climb: {  // one hand and the other foot go up, take hold, and pull
      for (int s = 0; s < 2; ++s) {
        const float c = std::sin(m.stride + (s ? PI : 0.f)), up = 0.5f + 0.5f * c, off = std::max(0.f, std::cos(m.stride + (s ? PI : 0.f)));  // off: on its way
        arm(s, 1.75f + 0.95f * up - 0.10f * off, 0.95f - 0.75f * up + 0.25f * off, 0.16f, 0.f, 0.10f - 0.45f * off);
        const int th = s ? FB_thighR : FB_thighL;  // the other side
        j[th] = {0.42f + 0.95f * up, 0.34f, 0.42f};
        j[th + 1].swing = -(0.70f + 0.85f * up) - 0.15f * off;
        j[th + 2].swing = 0.20f;
      }
      j[FB_pelvis] = {0.02f, 0.07f * std::sin(m.stride), 0.f}, j[FB_chest] = {0.04f, -0.09f * std::sin(m.stride), 0.10f * std::sin(m.stride)};
      j[FB_head] = {-0.42f, 0.f, 0.20f * std::sin(t * 0.7f)};
    } break;
    case FigureAct::Dig: {
      const float c = t * 0.42f - std::floor(t * 0.42f), in = c < 0.22f ? ease(c / 0.22f) : (c < 0.42f ? 1.f : (c < 0.62f ? 1.f - ease((c - 0.42f) / 0.20f) : 0.f)), cast = c > 0.45f && c < 0.95f ? std::sin((c - 0.45f) / 0.50f * PI) : 0.f;
      arm(false, 0.62f - 0.10f * in + 0.35f * cast, 0.75f - 0.25f * in, 0.06f, 0.20f, -1.55f + 0.55f * cast), arm(true, 0.80f + 0.35f * cast, 0.62f - 0.20f * in, 0.04f, 0.42f);
      j[FB_pelvis] = {0.20f + 0.10f * in, 0.f, 0.f}, j[FB_chest] = {0.34f + 0.16f * in - 0.20f * cast, 0.f, 0.55f * cast}, j[FB_head] = {0.12f, 0.f, -0.20f * cast};
      j[FB_thighL].swing = 0.50f + 0.10f * in, j[FB_shinL].swing = -0.62f, j[FB_thighR].swing = -0.02f, j[FB_shinR].swing = -0.42f;
    } break;
    case FigureAct::Reach:
      arm(false, 1.75f + 0.04f * std::sin(t * 2.1f), 0.25f, 0.10f, 0.f, -0.55f);
      j[FB_head].swing = -0.30f, j[FB_chest].swing = -0.05f;
      break;
    case FigureAct::Pray:
      arm(false, 0.62f, 1.75f, -0.02f, 0.62f), arm(true, 0.62f, 1.75f, -0.02f, 0.62f);
      j[FB_head].swing = 0.42f, j[FB_head].twist = 0, j[FB_chest].swing = 0.08f;
      break;
    case FigureAct::Lie:
      p.grounded = false;
      j[FB_head] = {0.25f, 0.f, 0.25f};
      break;
    case FigureAct::Hammer: {
      const float c = t * 0.95f - std::floor(t * 0.95f), up = c < 0.62f ? ease(c / 0.62f) : (c < 0.78f ? 1.f - ease((c - 0.62f) / 0.16f) : 0.f);
      arm(false, 0.62f + 1.35f * up, 0.75f + 0.95f * up, 0.14f, 0.12f, -0.25f + 0.25f * up);
      arm(true, 0.55f, 0.95f, 0.10f, 0.35f);
      j[FB_pelvis].swing = 0.10f, j[FB_chest] = {0.26f - 0.20f * up, 0.f, 0.16f * up - 0.06f};
      j[FB_head] = {0.22f, 0.f, 0.f};
      j[FB_thighL].swing = 0.34f, j[FB_shinL].swing = -0.30f, j[FB_thighR].swing = -0.12f, j[FB_shinR].swing = -0.16f;
    } break;
    case FigureAct::Chop: {
      const float c = t * 0.62f - std::floor(t * 0.62f), up = c < 0.5f ? ease(c / 0.5f) : (c < 0.72f ? 1.f - ease((c - 0.5f) / 0.22f) : 0.f);
      arm(false, 0.70f + 1.10f * up, 0.35f + 0.65f * up, 0.02f, 0.35f, -1.45f + 1.05f * up);
      arm(true, 0.95f + 0.85f * up, 0.30f + 0.75f * up, 0.0f, 0.50f);
      j[FB_pelvis].swing = 0.22f - 0.14f * up, j[FB_chest] = {0.34f - 0.30f * up, 0.f, -0.12f};
      j[FB_head] = {0.10f, 0.f, 0.f};
      j[FB_thighL].swing = 0.36f, j[FB_shinL].swing = -0.42f, j[FB_thighR].swing = -0.05f, j[FB_shinR].swing = -0.30f;
    } break;
    case FigureAct::Stir: {
      const float a = t * 2.4f;
      arm(false, 0.72f + 0.16f * std::sin(a), 0.92f + 0.20f * std::cos(a), 0.10f, 0.30f + 0.18f * std::cos(a), -0.15f);
      arm(true, 0.50f, 1.05f, 0.08f, 0.30f);
      j[FB_chest] = {0.16f, 0.f, 0.05f * std::sin(a)}, j[FB_head] = {0.30f, 0.f, 0.f};
    } break;
    case FigureAct::Fine: {
      const float a = std::sin(t * 4.2f), b = std::sin(t * 1.1f);
      arm(false, 0.52f + 0.05f * a, 1.52f + 0.10f * a, 0.04f, 0.50f + 0.08f * b);
      arm(true, 0.52f, 1.48f, 0.04f, 0.42f);
      j[FB_chest].swing = 0.10f, j[FB_head] = {0.40f, 0.05f * b, 0.f};
    } break;
    case FigureAct::Drill: {  // guard, cut from the right shoulder, recover
      const float c = t * 0.55f - std::floor(t * 0.55f), up = c < 0.35f ? ease(c / 0.35f) : (c < 0.47f ? 1.f - ease((c - 0.35f) / 0.12f) : 0.f), cut = c > 0.40f && c < 0.75f ? std::sin((c - 0.40f) / 0.35f * PI) : 0.f;
      arm(false, 0.70f + 1.50f * up, 0.95f + 0.85f * up - 0.55f * cut, 0.15f + 0.25f * up, 0.15f + 0.65f * cut - 0.35f * up, -0.35f * cut);
      arm(true, 0.45f, 1.30f, 0.15f, 0.30f);
      j[FB_pelvis] = {0.08f, 0.f, -0.25f * cut + 0.20f * up}, j[FB_chest] = {0.06f + 0.14f * cut, 0.f, -0.40f * cut + 0.35f * up}, j[FB_head] = {0.f, 0.f, 0.30f * cut - 0.35f * up};
      j[FB_thighL].swing = 0.42f, j[FB_shinL].swing = -0.45f, j[FB_thighR].swing = -0.22f, j[FB_shinR].swing = -0.32f;
      j[FB_footL].swing = 0.05f, j[FB_footR].swing = 0.35f;
    } break;
    case FigureAct::Shoot: {  // lay an arrow on, draw it to the cheek, aim, let go
      const float c = t * 0.22f - std::floor(t * 0.22f), d = c < 0.25f ? 0.f : (c < 0.50f ? ease((c - 0.25f) / 0.25f) : (c < 0.74f ? 1.f : std::max(0.f, 1.f - (c - 0.74f) / 0.03f)));
      const float up = c < 0.25f ? ease(c / 0.25f) : (c < 0.82f ? 1.f : 1.f - ease((c - 0.82f) / 0.18f));
      arm(true, 0.55f + 0.95f * up, 0.55f - 0.50f * up, 0.10f + 0.25f * up);
      arm(false, 0.60f + 0.75f * up, 1.00f - 0.55f * up + 1.65f * d, 0.05f + 0.75f * d, 0.45f - 0.45f * d);
      j[FB_pelvis] = {0.f, 0.f, 0.30f}, j[FB_chest] = {-0.02f, 0.f, 0.15f + 0.20f * up}, j[FB_head] = {0.04f, 0.f, -0.40f - 0.15f * up};
      j[FB_thighL].swing = 0.28f, j[FB_shinL].swing = -0.12f, j[FB_thighR].swing = -0.22f, j[FB_shinR].swing = -0.08f;
      j[FB_footL].swing = -0.10f, j[FB_footR].swing = 0.25f;
    } break;
    default: carryPose(); break;
  }
  if (m.legs == 1) {
    for (int s = 0; s < 2; ++s) {
      const int th = s ? FB_thighL : FB_thighR;
      j[th] = {2.02f + 0.12f * (float)s, 0.20f, 0.10f}, j[th + 1].swing = -2.10f + 0.20f * (float)s, j[th + 2].swing = 0.08f;
    }
    j[FB_pelvis].swing = -0.10f, j[FB_chest].swing += 0.26f;
    if (m.act == FigureAct::Stand) arm(false, 0.95f, 0.45f + 0.03f * breathe, 0.10f, 0.22f), arm(true, 0.98f, 0.48f, 0.10f, 0.22f);  // the hands to the fire
  } else if (m.legs == 2) {
    for (int th : {FB_thighL, FB_thighR}) j[th].swing = 0.10f, j[th + 1].swing = -1.56f, j[th + 2].swing = -0.9f;
    j[FB_pelvis].swing = 0.06f;
  }
  if (m.drunk > 0.f) {  // unsteady: the whole body goes round over the feet, the head after it
    const float d = m.drunk;
    j[FB_pelvis].side += 0.085f * d * std::sin(t * 1.15f), j[FB_pelvis].swing += 0.050f * d * std::sin(t * 0.83f + 1.f);
    j[FB_chest].side -= 0.050f * d * std::sin(t * 1.15f - 0.6f);
    j[FB_head].side += 0.140f * d * std::sin(t * 0.95f - 1.0f), j[FB_head].swing += 0.12f * d;
  }
  return p;
}

void figureBones(const FigurePose& p, Matrix out[FB_COUNT]) {
  auto local = [&](int b) {
    const FigureJoint& a = p.j[b];
    const bool trunk = b <= FB_head;
    const bool left = (b >= FB_armL && b <= FB_handL) || b >= FB_thighL;
    const float mirror = left ? -1.f : 1.f;
    // raymath's MatrixMultiply(a, b) applies a first
    const Matrix sw = MatrixRotateZ(trunk ? -a.swing : a.swing), sd = MatrixRotateX(trunk ? a.side : -a.side * mirror), tw = MatrixRotateY(trunk ? -a.twist : a.twist * mirror);
    return MatrixMultiply(MatrixMultiply(sw, sd), tw);
  };
  for (int b = 0; b < FB_COUNT; ++b) {
    const Vector3 v = kBones[b].pivot;
    Matrix m = MatrixMultiply(MatrixMultiply(MatrixTranslate(-v.x, -v.y, -v.z), local(b)), MatrixTranslate(v.x, v.y, v.z));
    out[b] = kBones[b].parent < 0 ? m : MatrixMultiply(m, out[kBones[b].parent]);
  }
  float up = p.lift;
  if (p.grounded) {
    float low = 1e9f;
    for (int s = 0; s < 2; ++s)
      for (float x : {-0.075f, 0.15f}) low = std::min(low, xform(out[s ? FB_footL : FB_footR], {x, 0.f, s ? -0.096f : 0.096f}).y);
    up = -low;
  }
  for (int b = 0; b < FB_COUNT; ++b) out[b].m13 += up;
}

void poseSwordArm(FigurePose& p, Vector3 hand, float turn, bool standing) {
  auto& j = p.j;
  j[FB_pelvis].twist = 0.3f * turn;
  j[FB_chest] = {0.10f, 0.f, 0.7f * turn};
  j[FB_head] = {0.f, 0.f, -0.9f * turn};  // eyes on the enemy
  j[FB_armL] = {0.45f, 0.15f, 0.30f}, j[FB_foreL].swing = 1.30f, j[FB_handL].swing = 0;
  if (standing) {  // one foot forward, knees bent
    j[FB_thighL] = {0.42f, 0.06f, 0.f}, j[FB_shinL].swing = -0.45f, j[FB_footL].swing = 0.05f;
    j[FB_thighR] = {-0.22f, 0.10f, 0.25f}, j[FB_shinR].swing = -0.32f, j[FB_footR].swing = 0.35f;
  }
  // The elbow is bent until the hand is as far from the shoulder as the target, the shoulder raises the arm to
  // the right height, and its twist turns it to the right side.
  Matrix bones[FB_COUNT];
  figureBones(p, bones);
  const Vector3 s = kBones[FB_armR].pivot, e = kBones[FB_foreR].pivot;
  const Vector3 to = Vector3Subtract(Vector3Transform(hand, MatrixInvert(bones[FB_chest])), s);
  const float d = std::max(0.05f, Vector3Length(to)), upper = s.y - e.y, fore = e.y - kGrip.y;
  const float bend = std::acos(std::clamp((d * d - upper * upper - fore * fore) / (2.f * upper * fore), -0.85f, 0.998f));
  const float hx = fore * std::sin(bend), hy = upper + fore * std::cos(bend);  // the hand below the shoulder, arm hanging
  j[FB_foreR] = {bend, 0.f, 0.f};
  j[FB_armR] = {std::acos(std::clamp(-to.y / d, -1.f, 1.f)) - std::atan2(hx, hy), 0.f, -std::atan2(to.z, to.x)};
  j[FB_handR] = {};
}

// ---------------------------------------------------------------- renderer

bool FigureRenderer::init(std::string* err) {
  const std::string none;
  if (!lit_.load(kFigureVS, kFigureFS) || !depth_.load(kFigureVS, none) || !plainShader_.load(kPlainVS, kPlainFS)) {
    if (err) *err = "figure shader compilation failed";
    return false;
  }
  plainMesh_ = plainMesh();
  bonesLoc_[0] = lit_.loc("uBones"), bonesLoc_[1] = depth_.loc("uBones"), palLoc_ = lit_.loc("uPal");
  const int px = kTiles * kTilePx;
  Image im = GenImageColor(px, px, WHITE);
  Color* c = (Color*)im.data;
  for (int y = 0; y < px; ++y)
    for (int x = 0; x < px; ++x) {
      const int tile = (y / kTilePx) * kTiles + x / kTilePx;
      if (tile < T_face + 8) c[y * px + x] = tilePixel(tile, x % kTilePx, y % kTilePx);
    }
  ImageMipmaps(&im);
  tex_ = LoadTextureFromImage(im);
  SetTextureFilter(tex_, TEXTURE_FILTER_TRILINEAR);
  UnloadImage(im);
  mat_ = LoadMaterialDefault();
  mat_.maps[MATERIAL_MAP_DIFFUSE].texture = tex_;
  for (const char* t : kToolNames) {
    Builder b;
    buildTool(b, t);
    if (std::string(t) == "lanterns") lanternTool_ = (int)tools_.size();
    if (std::string(t) == "backpack") packTool_ = (int)tools_.size();
    tools_.push_back(b.toMesh());
  }
  setLooks({});
  return true;
}

void FigureRenderer::setWares(const std::vector<std::string>& ids) {
  for (size_t i = std::size(kToolNames); i < tools_.size(); ++i) UnloadMesh(tools_[i]);
  tools_.resize(std::size(kToolNames));
  gWares = ids;
  for (const std::string& id : ids)
    for (bool armful : {false, true}) {
      Builder b;
      buildWare(b, id, armful);
      tools_.push_back(b.toMesh());
    }
}

int FigureRenderer::wareIndex(int res, bool armful) {
  return res >= 0 && res < (int)gWares.size() ? (int)std::size(kToolNames) + res * 2 + armful : -1;
}

void FigureRenderer::unload() {
  for (auto& [k, m] : bodies_) UnloadMesh(m);
  bodies_.clear();
  for (auto& m : tools_) UnloadMesh(m);
  tools_.clear();
  if (tex_.id) UnloadTexture(tex_);
  tex_ = {};
  if (mat_.maps) MemFree(mat_.maps);
  mat_ = {};
  lit_.unload();
  depth_.unload();
  if (plainVbo_) rlUnloadVertexBuffer(plainVbo_);
  UnloadMesh(plainMesh_);
  plainMesh_ = {}, plainVbo_ = 0, plainRoom_ = 0;
  plainShader_.unload();
}

int FigureRenderer::toolIndex(const std::string& name) {
  for (size_t i = 0; i < std::size(kToolNames); ++i)
    if (name == kToolNames[i]) return (int)i;
  return -1;
}

FigureAct FigureRenderer::toolUse(const std::string& tool) {
  if (tool == "nets" || tool == "boats" || tool == "hoe" || tool == "axe" || tool == "pick") return FigureAct::Chop;
  if (tool == "barrels" || tool == "sacks") return FigureAct::Stand;
  if (tool == "cauldron" || tool == "dyestuff" || tool == "loom" || tool == "presses" || tool.empty()) return FigureAct::Stir;
  if (tool == "tools" || tool == "knives") return FigureAct::Hammer;
  if (tool == "weapons") return FigureAct::Drill;
  if (tool == "bows") return FigureAct::Shoot;
  if (tool == "staff" || tool == "baskets" || tool == "carts" || tool == "lanterns" || tool == "horses" || tool == "rope") return FigureAct::Talk;
  if (tool == "sickle") return FigureAct::Reap;
  if (tool == "scythe") return FigureAct::Mow;
  if (tool == "flail") return FigureAct::Thresh;
  if (tool == "rake") return FigureAct::Rake;
  if (tool == "spade") return FigureAct::Dig;
  if (tool == "seed basket") return FigureAct::Sow;
  if (tool == "line" || tool == "eel basket") return FigureAct::Haul;
  if (tool == "tar brush") return FigureAct::Stir;
  return FigureAct::Fine;
}

void FigureRenderer::setLooks(const std::vector<NpcLook>& looks) {
  outfits_.clear(), plainCoats_.clear();
  Outfit pl;  // the player: a traveller with a cloak and a sword
  pl.cloth = rgb(62, 96, 112), pl.legs = rgb(84, 70, 56), pl.hatCol = rgb(70, 54, 42), pl.accent = rgb(206, 168, 92), pl.trim = rgb(150, 124, 80);
  pl.cape = pl.sword = pl.boots = true, pl.tool = -1;
  outfits_.push_back(pl);
  child_ = Outfit();
  child_.hat = H_bare, child_.legs = rgb(104, 88, 64), child_.hatCol = rgb(112, 78, 50), child_.accent = rgb(150, 124, 80), child_.trim = rgb(120, 98, 70);
  static const Vector3 kLegs[6] = {rgb(84, 74, 64), rgb(104, 88, 64), rgb(66, 62, 70), rgb(96, 68, 52), rgb(70, 80, 66), rgb(112, 98, 80)};
  static const Vector3 kHats[7] = {rgb(196, 180, 150), rgb(112, 78, 50), rgb(66, 58, 54), rgb(138, 62, 52), rgb(74, 92, 116), rgb(92, 108, 70), rgb(176, 148, 96)};
  for (const NpcLook& l : looks) {
    Outfit o;
    o.look = l;
    uint64_t h = 1469598103934665603ull;  // the same on every platform, unlike std::hash
    for (char ch : l.id) h = (h ^ (unsigned char)ch) * 1099511628211ull;
    h = hash64(h);
    const float shade = 0.72f + 0.30f * (float)(h & 255u) / 255.f;
    o.cloth = Vector3Scale(rgb(l.cloth.r, l.cloth.g, l.cloth.b), shade);
    o.legs = kLegs[(h >> 8) % 6], o.hatCol = kHats[(h >> 16) % 7];
    o.accent = rgb(196, 160, 86);
    o.trim = Vector3Scale(o.cloth, 0.66f);
    static const int kHat[6] = {H_cap, H_bare, H_hood, H_coif, H_brim, H_cap};
    o.hat = kHat[(h >> 32) % 6];
    if (l.guild == "farm" || (l.outdoors && o.hat == H_bare)) o.hat = H_straw, o.hatCol = rgb(206, 178, 112);
    if (o.hat == H_coif) o.hatCol = rgb(196, 186, 168);
    if (((h >> 40) % 5) < 1 || l.guild == "clergy" || l.guild == "lawyers" || l.guild == "physicians" || l.guild == "scriveners") o.body = 1;
    const std::string& t = l.tool;
    o.apron = o.body == 0 && (t == "tools" || t == "knives" || t == "cauldron");
    if (o.apron) o.trim = rgb(96, 70, 50);
    o.boots = l.outdoors || ((h >> 44) & 1);
    std::string tool = t;
    if (l.guild == "farm") tool = "hoe";
    if (l.guild == "clergy") o.hat = t == "quills" ? H_bare : H_hood, o.hatCol = Vector3Scale(o.cloth, 0.8f);
    if (l.guild == "army") o.body = 2, o.hat = H_kettle, o.sword = o.pauldrons = o.boots = true, o.apron = false, tool = "weapons", o.cloth = rgb(132, 52, 46);
    if (l.id == "archer") o.pauldrons = false, tool = "bows", o.cloth = rgb(74, 92, 58);  // a quilted jack
    if (l.id == "house_knight") o.body = 2, o.hat = H_bare, o.sword = o.pauldrons = o.boots = true, o.apron = false;
    if (l.guild == "police") o.body = 2, o.hat = H_helm, o.sword = o.boots = true, o.apron = false, tool = "weapons", o.cloth = rgb(62, 82, 126);
    else if (l.guild == "fire") o.body = 0, o.hat = H_kettle, o.boots = true, o.apron = false, tool = "axe", o.cloth = rgb(158, 74, 50);
    else if (l.guild == "wizard") o.body = 1, o.hat = H_point, o.apron = false, tool = "staff", o.cloth = rgb(82, 70, 134), o.hatCol = rgb(70, 60, 120), o.trim = rgb(176, 150, 84);
    else if (l.guild == "necromancer") o.body = 1, o.hat = H_hood, o.apron = false, tool = "staff", o.cloth = rgb(58, 62, 54), o.hatCol = rgb(44, 47, 43), o.trim = rgb(96, 122, 78);
    else if (l.guild == "explorer") o.body = 0, o.hat = H_brim, o.cape = o.boots = true, o.apron = false, o.cloth = rgb(76, 116, 100), o.hatCol = rgb(98, 82, 56);
    else if (l.guild == "adventurer") o.body = 2, o.hat = H_bare, o.sword = o.pauldrons = o.boots = o.cape = true, o.apron = false, tool = "weapons", o.cloth = rgb(134, 96, 62), o.hatCol = rgb(96, 60, 46);
    if (l.id == "lamplighter") o.body = 0, o.hat = H_brim, o.cape = o.boots = true, o.apron = false, tool = "lamp pole", o.cloth = rgb(92, 84, 72), o.hatCol = rgb(52, 46, 42);
    if (l.id == "outfitter") o.body = 0, o.sword = o.pauldrons = o.cape = false, o.apron = true, tool.clear(), o.cloth = rgb(112, 92, 70), o.trim = rgb(96, 70, 50);
    if (l.id == "cattle_rustler") o.body = 0, o.hat = H_hood, o.cape = o.boots = true, o.apron = false, o.cloth = rgb(66, 60, 56), o.hatCol = rgb(50, 46, 44);
    if (l.id == "beggar") o.body = 0, o.hat = H_hood, o.boots = o.apron = false, tool.clear(), o.cloth = rgb(98, 86, 70), o.legs = rgb(82, 72, 60), o.hatCol = rgb(84, 74, 62), o.trim = rgb(70, 60, 50);
    o.tool = toolIndex(tool);
    o.work = l.guild == "nobility" && tool.empty() ? (l.id == "house_knight" ? FigureAct::Stand : FigureAct::Talk) : toolUse(tool);
    if (tool == "nets" || tool == "boats" || tool == "hoe" || tool == "staff" || tool == "lamp pole") o.carry = 1;
    else if (tool == "baskets" || tool == "carts" || tool == "lanterns" || tool == "rope" || tool == "horses") o.carry = 2;
    else if (tool == "sacks" || tool == "barrels") o.carry = 3;
    outfits_.push_back(o);
    if (o.body == 2) o.body = 0, o.pauldrons = false, o.hat = o.hat == H_kettle ? H_coif : o.hat;
    plainCoats_.push_back(o);
  }
}

const Mesh* FigureRenderer::bodyFor(const Outfit& o, bool woman, int hair, int face, bool far) {
  BodySpec s;
  s.woman = woman;
  s.body = o.body == 0 && woman ? 1 : o.body;  // women wear gowns
  s.hat = o.hat;
  if (woman && (s.hat == H_cap || s.hat == H_brim)) s.hat = H_kerchief;
  s.hair = woman ? (hair & 1 ? R_long : R_bun) : (hair == 3 ? R_bald : (hair == 2 ? R_long : R_short));
  s.beard = !woman && (hair == 1 || hair == 3 || face == 2);
  s.face = face;
  s.apron = o.apron, s.cape = o.cape, s.sword = o.sword, s.pauldrons = o.pauldrons, s.boots = o.boots, s.far = far;
  if (far) s.face = woman ? 4 : 0;
  const uint32_t key = (uint32_t)(s.body | s.hat << 2 | s.hair << 6 | s.face << 8 | s.woman << 12 | s.beard << 13 | s.apron << 14 | s.cape << 15 | s.sword << 16 | s.pauldrons << 17 | s.boots << 18 | s.far << 19);
  auto it = bodies_.find(key);
  if (it == bodies_.end()) {
    Builder b;
    buildBody(b, s);
    it = bodies_.emplace(key, b.toMesh()).first;
  }
  return &it->second;
}

FigureRenderer::Dress FigureRenderer::dress(const Person& p) const {
  const Outfit& o = worn(p);
  const uint64_t h = hash64(p.seed * 2654435761ull + 17);
  const bool player = p.look < 0, child = !player && p.age < kGrownUp;
  Dress d;
  d.woman = !player && p.woman;
  const int age = p.age < 30.f ? 0 : (p.age < 50.f ? 1 : 2);
  d.hair = player ? 0 : (int)((h >> 4) & 3);
  if (d.hair == 3 && p.age < 35.f) d.hair = 0;  // no bald boys
  d.face = player ? 3 : (d.woman ? 4 + age : (age == 1 && (h >> 8 & 1) ? 7 : age));
  static const Vector3 kSkin[5] = {rgb(226, 178, 146), rgb(210, 160, 126), rgb(190, 138, 104), rgb(158, 108, 78), rgb(112, 76, 56)};
  static const Vector3 kHair[6] = {rgb(38, 34, 34), rgb(54, 42, 36), rgb(92, 62, 40), rgb(120, 58, 36), rgb(136, 92, 52), rgb(178, 142, 86)};
  const float tone = std::clamp(p.skin, 0.f, 3.999f);
  const float grey = std::clamp((p.age - 42.f - (float)((h >> 20) % 10)) / 14.f, 0.f, 1.f);
  d.pal[S_skin] = player ? kSkin[1] : Vector3Lerp(kSkin[(int)tone], kSkin[(int)tone + 1], tone - std::floor(tone));
  d.pal[S_hair] = player ? kHair[2] : Vector3Lerp(kHair[std::clamp(p.hair, 0, 5)], rgb(142, 138, 134), grey);
  const float wear = player ? 1.f : 0.86f + 0.24f * (float)((h >> 24) & 63) / 63.f;  // nobody's clothes are quite the same
  d.pal[S_cloth] = p.livery ? Vector3Scale(rgb((p.livery >> 16) & 255, (p.livery >> 8) & 255, p.livery & 255), 0.94f + 0.12f * (wear - 0.86f)) : Vector3Scale(child ? Vector3Lerp(outfit(p.look).cloth, rgb(178, 158, 126), 0.45f) : o.cloth, wear), d.pal[S_legs] = o.legs, d.pal[S_hat] = o.hatCol;
  d.pal[S_leather] = rgb(88, 62, 44), d.pal[S_accent] = o.accent, d.pal[S_trim] = o.trim;
  if (!p.livery && !player)
    for (int s : {S_cloth, S_legs, S_trim}) d.pal[s] = Vector3Lerp(d.pal[s], rgb(132, 122, 106), 0.65f * p.shabby * p.shabby);
  d.scale = player ? 1.02f : (d.woman ? 0.94f : 1.f) * p.build;
  if (child) d.scale = p.build * (0.44f + 0.034f * p.age);  // a metre or less at three, nearly grown at fourteen
  return d;
}

void FigureRenderer::addPlain(const Person& p, float stride) {
  if (!p.visible) return;
  const Outfit& o = worn(p);
  const Dress d = dress(p);
  const bool gown = d.woman || o.body == 1;
  const Vector3 at = Vector3Subtract(p.pos, cam_);
  auto col = [](const Vector3& v) {
    auto b = [](float f) { return (unsigned char)std::clamp(f * 255.f, 0.f, 255.f); };
    return Color{b(v.x), b(v.y), b(v.z), 255};
  };
  plain_.push_back({at.x, at.y, at.z, d.scale, std::cos(p.yaw), std::sin(p.yaw), stride, gown ? 1.f : 0.f, col(d.pal[S_cloth]), col(d.pal[gown ? S_cloth : S_legs]),
                    col(d.pal[S_skin]), col(d.pal[o.hat ? S_hat : S_hair])});
}

Vector3 FigureRenderer::add(const Person& p) {
  const Outfit& o = worn(p);
  const Dress d = dress(p);
  Queued q;
  q.body = bodyFor(o, d.woman, d.hair, d.face, p.distance > kSimple);
  const int tool = p.lantern ? lanternTool_ : (p.toolInHand ? (p.tool >= 0 ? p.tool : o.tool) : -1);
  q.tool = tool >= 0 && p.distance < 160.f ? &tools_[(size_t)tool] : nullptr;
  q.pack = p.pack && p.distance < 160.f ? &tools_[(size_t)packTool_] : nullptr;
  q.visible = p.visible, q.indoors = p.indoors, q.distance = p.distance;
  std::copy(std::begin(d.pal), std::end(d.pal), q.pal);

  figureBones(p.pose, q.bones);
  if (p.lying && !p.sprawled)  // only the head shows above the covers: fold the rest away at the neck
    for (int b = 0; b < FB_COUNT; ++b)
      if (b != FB_head) q.bones[b] = MatrixMultiply(q.bones[b], MatrixMultiply(MatrixTranslate(0, -1.55f, 0), MatrixMultiply(MatrixScale(0.02f, 0.02f, 0.02f), MatrixTranslate(0, 1.55f, 0))));
  if (p.look >= 0 && p.age < kGrownUp) {  // the head is nearly full-grown long before the rest
    const float big = 1.f + 0.4f * (1.f - p.age / kGrownUp);
    q.bones[FB_head] = MatrixMultiply(MatrixMultiply(MatrixTranslate(0, -1.5f, 0), MatrixMultiply(MatrixScale(big, big, big), MatrixTranslate(0, 1.5f, 0))), q.bones[FB_head]);
  }
  const float scale = d.scale;
  const float c = std::cos(p.yaw), s = std::sin(p.yaw);
  Matrix w = {};
  w.m15 = 1;
  const Vector3 at = Vector3Subtract(p.pos, cam_);
  if (p.lying) {  // on the back, head at `pos`, feet towards `yaw`: up becomes -forward, forward becomes up
    w.m4 = -c * scale, w.m6 = -s * scale;  // y
    w.m1 = scale;                          // x
    w.m8 = -s * scale, w.m10 = c * scale;  // z
    w.m12 = at.x + c * 1.66f * scale, w.m13 = at.y, w.m14 = at.z + s * 1.66f * scale;
  } else {
    const float lc = std::cos(p.lean), ls = std::sin(p.lean);
    w.m0 = c * lc * scale, w.m1 = -ls * scale, w.m2 = s * lc * scale;
    w.m4 = c * ls * scale, w.m5 = lc * scale, w.m6 = s * ls * scale;
    w.m8 = -s * scale, w.m10 = c * scale;
    w.m12 = at.x, w.m13 = at.y, w.m14 = at.z;
  }
  for (Matrix& b : q.bones) b = MatrixMultiply(b, w);
  people_.push_back(q);
  return Vector3Add(xform(q.bones[FB_handR], kGrip), cam_);
}

void FigureRenderer::addProp(int tool, Vector3 pos, const Person& near) {
  if (tool < 0) return;
  Queued q;
  const Dress d = dress(near);
  std::copy(std::begin(d.pal), std::end(d.pal), q.pal);
  q.body = &tools_[(size_t)tool];
  q.visible = near.visible, q.indoors = near.indoors, q.distance = near.distance;
  const Vector3 at = Vector3Subtract(pos, cam_);
  for (Matrix& b : q.bones) b = MatrixTranslate(at.x, at.y, at.z);
  people_.push_back(q);
}

void FigureRenderer::drawList(LitShader& sh, int cascade) {
  const bool shadow = cascade >= 0;
  mat_.shader = sh.sh;
  for (const Queued& q : people_) {
#ifdef TEST_GOALS_MOBILE
    if (shadow ? q.distance > ShadowMaps::radius(0) + 2.f : !q.visible) continue;
#else
    if (shadow ? q.distance > ShadowMaps::radius(cascade) * 1.5f + 10.f : !q.visible) continue;
#endif
    rlEnableShader(sh.sh.id);  // DrawMesh leaves no shader bound
    rlSetUniformMatrices(bonesLoc_[shadow ? 1 : 0], q.bones, FB_COUNT);
    if (!shadow) {
      const Vector3 in = q.indoors ? inside_ : Vector3{0, 0, 0};
      rlSetUniform(palLoc_, q.pal, SHADER_UNIFORM_VEC3, 8);
      rlSetUniform(insideLoc_, &in, SHADER_UNIFORM_VEC3, 1);
    }
    DrawMesh(*q.body, mat_, MatrixIdentity());
    if (q.tool) DrawMesh(*q.tool, mat_, MatrixIdentity());
    if (q.pack) DrawMesh(*q.pack, mat_, MatrixIdentity());
  }
}

void FigureRenderer::drawShadow(const SceneLight& s, int cascade) {
  depth_.use(s, cascade);
  drawList(depth_, cascade);
}

void FigureRenderer::draw(const SceneLight& s) {
  lit_.use(s);
  insideLoc_ = lit_.inside, inside_ = s.inside;
  Vector3 pal[S_COUNT] = {};
  for (int i = S_wood; i < S_COUNT; ++i) pal[i] = dyeColor(i);
  rlSetUniform(palLoc_, pal, SHADER_UNIFORM_VEC3, S_COUNT);
  drawList(lit_);

  if (plain_.empty()) return;
  rlEnableVertexArray(plainMesh_.vaoId);
  if ((int)plain_.size() > plainRoom_) {
    plainRoom_ = (int)plain_.size() * 3 / 2 + 64;
    if (plainVbo_) rlUnloadVertexBuffer(plainVbo_);
    plainVbo_ = rlLoadVertexBuffer(nullptr, plainRoom_ * (int)sizeof(Plain), true);
    for (unsigned int k = 0; k < 6; ++k) {
      if (k < 2) rlSetVertexAttribute(9 + k, 4, RL_FLOAT, false, (int)sizeof(Plain), (int)k * 16);
      else rlSetVertexAttribute(9 + k, 4, RL_UNSIGNED_BYTE, true, (int)sizeof(Plain), 32 + (int)(k - 2) * 4);
      rlEnableVertexAttribute(9 + k);
      rlSetVertexAttributeDivisor(9 + k, 1);
    }
  }
  rlUpdateVertexBuffer(plainVbo_, plain_.data(), (int)(plain_.size() * sizeof(Plain)), 0);
  plainShader_.use(s);
  rlEnableVertexArray(plainMesh_.vaoId);
  rlDrawVertexArrayElementsInstanced(0, plainMesh_.triangleCount * 3, nullptr, (int)plain_.size());
  rlDisableVertexArray();
  rlDisableShader();
}
