#include "game/creature.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "game/sculpt.h"
#include "raymath.h"
#include "rlgl.h"

using namespace shaping;
using namespace myth;

namespace {

// ---------------------------------------------------------------- shapes

Color shade(Color c, float k) {
  auto m = [&](unsigned char v) { return (unsigned char)std::clamp((float)v * k, 0.f, 255.f); };
  return {m(c.r), m(c.g), m(c.b), c.a};
}

struct Bend { int a, b; float w; };  // share w of bone a, the rest of b

struct Shape : Sculptor {
  struct Slice { Ring r; Color c; Bend s; };

  // A tube through the slices, front to back and bottom to top as they come.
  void loft(const std::vector<Slice>& v, float z, int sides) {
    std::vector<Ring> rs;
    for (const Slice& s : v) rs.push_back(s.r);
    tube(rs, z, sides, [&](int i, float) { return v[(size_t)i].c; },
         [&](int i, Vert& o) { o.a = v[(size_t)i].s.a, o.b = v[(size_t)i].s.b, o.w = v[(size_t)i].s.w; });
  }
  void ball(Vector3 c, Vector3 r, int bone, Color col, int sides = 8, Color top = {0, 0, 0, 0}) {
    std::vector<Slice> v;
    const int n = std::max(4, sides * 2 / 3);
    for (int i = 0; i <= n; ++i) {
      const float a = -PI * 0.5f + PI * (float)i / (float)n, k = std::max(0.02f, std::cos(a));
      v.push_back({{c.x, c.y + std::sin(a) * r.y, r.x * k, r.z * k}, top.a ? blend(col, top, (float)i / (float)n) : col, {bone, bone, 1}});
    }
    loft(v, c.z, sides);
  }
  void box(Vector3 lo, Vector3 hi, int bone, Color col) {
    static const int f[6][4] = {{0, 2, 6, 4}, {1, 3, 7, 5}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 5, 7, 6}};
    static const Vector3 nn[6] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    for (int s = 0; s < 6; ++s) {
      int id[4];
      for (int k = 0; k < 4; ++k) {
        const int c = f[s][k];
        const Vector3 p{c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z};
        id[k] = put({p, {(p.x + p.z) * grain, (p.y + p.z * 0.3f) * grain}, col, bone, bone, 1}, nn[s]);
      }
      for (int k : {0, 1, 2, 0, 2, 3}) idx.push_back((unsigned short)id[k]);
    }
  }
  // Two sides of cloth or hide between four corners.
  void sheet(Vector3 a, Vector3 b, Vector3 c, Vector3 d, int bone, Color col) {
    const Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(d, a)));
    for (float side : {1.f, -1.f}) {
      const Vector3 m = Vector3Scale(n, side);
      int id[4], k = 0;
      for (const Vector3& p : {a, b, c, d}) id[k++] = put({Vector3Add(p, Vector3Scale(m, 0.012f)), {(p.x + p.z) * grain, p.y * grain}, side > 0 ? col : shade(col, 0.6f), bone, bone, 1}, m);
      for (int i : {0, 1, 2, 0, 2, 3}) idx.push_back((unsigned short)id[i]);
    }
  }
  void eyes(float x, float y, float z, float size, Color glow) {
    glow.a = 60;  // alpha below a half shines at night, see kCreatureFS
    for (float s : {1.f, -1.f}) ball({x, y, s * z}, {size * 0.7f, size, size}, FB_head, glow, 6);
  }
};

// ---------------------------------------------------------------- bodies on the human skeleton

struct Body {
  Color skin, cloth, trim, legs, boots;
  float chest = 1, shoulders = 1, waist = 1, belly = 0;  // against a man of the island
  float arm = 1, leg = 1, hand = 1, neck = 1;
  float hem = 0.70f;      // the tunic ends here
  bool sleeves = true, barefoot = false, claws = false;
  int sides = 10;
};

void buildTrunk(Shape& S, const Body& b) {
  const float c = b.chest, w = b.waist, s = b.shoulders;
  S.loft({{{0.f, 0.89f, 0.115f * w, 0.150f * w}, b.cloth, {FB_pelvis, FB_pelvis, 1}},
          {{b.belly * 0.05f, 0.99f, 0.115f * w + b.belly * 0.06f, 0.155f * w}, b.cloth, {FB_pelvis, FB_pelvis, 1}},
          {{b.belly * 0.06f, 1.08f, 0.108f * w + b.belly * 0.07f, 0.150f * w}, b.cloth, {FB_pelvis, FB_chest, 0.5f}},
          {{b.belly * 0.03f, 1.19f, 0.118f * c + b.belly * 0.03f, 0.162f * c}, b.cloth, {FB_chest, FB_chest, 1}},
          {{0.004f, 1.30f, 0.130f * c, 0.175f * s}, b.cloth, {FB_chest, FB_chest, 1}},
          {{0.f, 1.39f, 0.122f * c, 0.182f * s}, b.cloth, {FB_chest, FB_chest, 1}},
          {{-0.006f, 1.46f, 0.092f * c, 0.140f * s}, b.trim, {FB_chest, FB_chest, 1}},
          {{-0.006f, 1.495f, 0.066f * b.neck, 0.070f * b.neck}, b.skin, {FB_chest, FB_chest, 1}},
          {{0.f, 1.56f, 0.056f * b.neck, 0.056f * b.neck}, b.skin, {FB_head, FB_chest, 0.7f}}},
         0, b.sides + 2);
  S.loft({{{0.f, 1.035f, 0.124f * w + b.belly * 0.055f, 0.162f * w}, b.boots, {FB_pelvis, FB_pelvis, 1}},
          {{0.f, 1.080f, 0.121f * w + b.belly * 0.065f, 0.158f * w}, b.boots, {FB_pelvis, FB_pelvis, 1}}}, 0, b.sides + 2);  // belt
  if (b.hem < 0.9f) S.box({0.118f * w + b.belly * 0.10f, 1.032f, -0.03f}, {0.134f * w + b.belly * 0.115f, 1.084f, 0.03f}, FB_pelvis, {176, 142, 74, 255});
  if (b.hem < 0.9f) {  // the skirt of the tunic follows the thighs
    std::vector<Ring> rs;
    for (int i = 0; i <= 4; ++i) {
      const float t = (float)i / 4.f;
      rs.push_back({0, 1.05f + (b.hem - 1.05f) * t, (0.108f + 0.075f * std::sqrt(t)) * w + b.belly * 0.05f, (0.150f + 0.060f * std::sqrt(t)) * w});
    }
    const int n = b.sides + 2;
    S.tube(rs, 0, n, [&](int i, float) { return i == 4 ? b.trim : b.cloth; }, [&](int i, Sculptor::Vert& v) {
      const float t = std::clamp((0.97f - rs[(size_t)i].y) / 0.35f, 0.f, 1.f), z = std::clamp(v.p.z / rs[(size_t)i].side, -1.f, 1.f);
      v.a = z >= 0 ? FB_thighR : FB_thighL, v.b = FB_pelvis, v.w = t * std::min(1.f, 0.45f + 0.75f * std::fabs(z));
    });
  }
}

void buildLimbs(Shape& S, const Body& b) {
  const Color sleeve = b.sleeves ? b.cloth : b.skin;
  for (float z : {1.f, -1.f}) {
    const bool L = z < 0;
    const int arm = L ? FB_armL : FB_armR, fore = arm + 1, hand = arm + 2, thigh = L ? FB_thighL : FB_thighR, shin = thigh + 1, foot = thigh + 2;
    const float a = b.arm, g = b.leg, h = b.hand;
    const float az = z * (0.188f + 0.012f * b.shoulders);
    S.loft({{{0, 1.475f, 0.030f * a, 0.026f * a}, sleeve, {FB_chest, arm, 0.6f}}, {{0, 1.44f, 0.062f * a, 0.058f * a}, sleeve, {arm, FB_chest, 0.6f}},
            {{0, 1.33f, 0.060f * a, 0.055f * a}, sleeve, {arm, arm, 1}}, {{0, 1.21f, 0.048f * a, 0.045f * a}, sleeve, {arm, fore, 0.85f}},
            {{0, 1.15f, 0.045f * a, 0.043f * a}, b.sleeves ? b.trim : b.skin, {arm, fore, 0.5f}}, {{0.002f, 1.06f, 0.050f * a, 0.046f * a}, b.skin, {fore, fore, 1}},
            {{0, 0.94f, 0.034f * a, 0.030f * a}, b.skin, {fore, fore, 1}}, {{0, 0.90f, 0.030f * a, 0.026f * a}, b.skin, {fore, hand, 0.5f}}},
           az, b.sides - 2);
    S.loft({{{0, 0.920f, 0.028f * h, 0.020f * h}, b.skin, {fore, hand, 0.4f}}, {{0.003f, 0.875f, 0.042f * h, 0.024f * h}, b.skin, {hand, hand, 1}},
            {{0.006f, 0.820f, 0.044f * h, 0.026f * h}, b.skin, {hand, hand, 1}}, {{0.010f, 0.775f, 0.030f * h, 0.022f * h}, b.skin, {hand, hand, 1}}},
           az, 7);
    if (b.claws)
      for (int k = 0; k < 4; ++k)
        S.spike({-0.022f * h + 0.018f * h * (float)k, 0.785f, az}, {-0.030f * h + 0.024f * h * (float)k, 0.690f, az - z * 0.012f}, 0.010f, 0.001f, hand, {52, 46, 42, 255}, 4);
    const float lz = z * 0.092f * (0.6f + 0.4f * b.waist);
    S.loft({{{0, 0.96f, 0.070f * g, 0.066f * g}, b.legs, {FB_pelvis, thigh, 0.6f}}, {{0, 0.86f, 0.088f * g, 0.080f * g}, b.legs, {thigh, thigh, 1}},
            {{0.002f, 0.68f, 0.070f * g, 0.066f * g}, b.legs, {thigh, thigh, 1}}, {{0.005f, 0.52f, 0.054f * g, 0.052f * g}, b.legs, {thigh, shin, 0.6f}},
            {{0, 0.44f, 0.052f * g, 0.050f * g}, b.legs, {shin, shin, 1}}, {{-0.012f, 0.34f, 0.058f * g, 0.054f * g}, b.barefoot ? b.legs : b.boots, {shin, shin, 1}},
            {{-0.012f, 0.20f, 0.045f * g, 0.043f * g}, b.barefoot ? b.legs : b.boots, {shin, shin, 1}}, {{-0.012f, 0.075f, 0.038f * g, 0.036f * g}, b.barefoot ? b.skin : b.boots, {shin, foot, 0.5f}}},
           lz, b.sides - 2);
    const Color shoe = b.barefoot ? b.skin : b.boots;
    const float k = 0.7f + 0.3f * g;
    S.loft({{{-0.080f, 0.045f, 0.030f, 0.026f * k}, shoe, {foot, foot, 1}}, {{-0.050f, 0.052f, 0.050f, 0.040f * k}, shoe, {foot, foot, 1}}, {{0.040f, 0.046f, 0.045f, 0.046f * k}, shoe, {foot, foot, 1}},
            {{0.125f, 0.030f, 0.029f, 0.045f * k}, shoe, {foot, foot, 1}}, {{0.175f, 0.020f, 0.016f, 0.024f * k}, shoe, {foot, foot, 1}}},
           z * 0.096f, 7);
    if (b.barefoot)
      for (int t = -1; t <= 1; ++t) S.spike({0.150f, 0.022f, z * 0.096f + 0.022f * (float)t}, {0.215f, 0.008f, z * 0.100f + 0.026f * (float)t}, 0.013f, 0.002f, foot, {60, 52, 46, 255}, 4);
  }
}

void fourLids(Shape& S, float x, float y, float z, float size, Color c) {  // brows that make them look angry
  for (float s : {1.f, -1.f}) S.spike({x + 0.006f, y + size * 0.6f, s * z * 0.35f}, {x - 0.014f, y + size * 1.7f, s * z * 1.8f}, size * 0.62f, size * 0.35f, FB_head, c, 5);
}

const Color kIvory{226, 214, 184, 255}, kIron{128, 132, 140, 255}, kDark{34, 28, 26, 255}, kWood{98, 72, 48, 255}, kGold{198, 158, 74, 255};

void buildGoblin(Shape& S, int look) {
  const Color skin = look == 1 ? Color{112, 134, 62, 255} : Color{92, 124, 66, 255};
  Body b{skin, look == 1 ? Color{104, 74, 50, 255} : Color{88, 66, 78, 255}, {62, 48, 38, 255}, {74, 62, 46, 255}, {56, 42, 32, 255}};
  if (look == 2) b.cloth = {126, 44, 40, 255}, b.trim = {186, 148, 70, 255};
  b.chest = 0.92f, b.shoulders = 0.88f, b.waist = 0.95f, b.belly = 0.6f, b.arm = 0.86f, b.leg = 0.80f, b.hand = 1.5f, b.neck = 0.8f;
  b.sleeves = false, b.barefoot = true;
  buildTrunk(S, b), buildLimbs(S, b);
  // a big flat head, all nose and ears
  const Bend H{FB_head, FB_head, 1};
  S.loft({{{0.050f, 1.545f, 0.050f, 0.045f}, skin, H}, {{0.045f, 1.565f, 0.100f, 0.085f}, skin, H}, {{0.030f, 1.610f, 0.130f, 0.120f}, skin, H}, {{0.012f, 1.670f, 0.143f, 0.142f}, skin, H},
          {{0.000f, 1.730f, 0.140f, 0.138f}, skin, H}, {{-0.010f, 1.785f, 0.110f, 0.108f}, shade(skin, 0.92f), H}, {{-0.014f, 1.815f, 0.050f, 0.050f}, shade(skin, 0.9f), H}},
         0, 12);
  S.spike({0.130f, 1.690f, 0}, {0.235f, 1.640f, 0}, 0.030f, 0.024f, FB_head, blend(skin, {170, 96, 70, 255}, 0.35f), 7);
  S.spike({0.232f, 1.642f, 0}, {0.272f, 1.600f, 0}, 0.024f, 0.006f, FB_head, blend(skin, {170, 96, 70, 255}, 0.45f), 7);
  S.box({0.140f, 1.588f, -0.062f}, {0.158f, 1.601f, 0.062f}, FB_head, kDark);  // the grin
  for (int k = -2; k <= 2; ++k) S.spike({0.154f, 1.602f, 0.024f * (float)k}, {0.160f, 1.580f, 0.024f * (float)k}, 0.008f, 0.001f, FB_head, kIvory, 4);
  S.eyes(0.136f, 1.706f, 0.058f, 0.026f, {232, 196, 52, 255});
  for (float z : {1.f, -1.f}) S.ball({0.155f, 1.706f, z * 0.058f}, {0.008f, 0.013f, 0.007f}, FB_head, kDark, 5);
  fourLids(S, 0.138f, 1.716f, 0.05f, 0.02f, shade(skin, 0.72f));
  for (float z : {1.f, -1.f}) S.ear({-0.01f, 1.690f, z * 0.125f}, {-0.075f, 1.800f, z * 0.400f}, 0.066f, Vector3Normalize({1.f, 0.f, z * 0.25f}), FB_head, skin, blend(skin, {186, 110, 92, 255}, 0.45f));
  if (look == 2) {  // the chief wears a crown of bones
    for (int k = 0; k < 7; ++k) {
      const float a = 2.f * PI * (float)k / 7.f;
      S.spike({-0.008f + 0.118f * std::cos(a), 1.775f, 0.114f * std::sin(a)}, {-0.012f + 0.150f * std::cos(a), 1.905f, 0.145f * std::sin(a)}, 0.016f, 0.003f, FB_head, kIvory, 5);
    }
  } else if (look == 1) {  // a pot for a helmet
    S.loft({{{-0.005f, 1.755f, 0.146f, 0.146f}, kIron, H}, {{-0.008f, 1.805f, 0.128f, 0.128f}, kIron, H}, {{-0.010f, 1.850f, 0.080f, 0.080f}, shade(kIron, 0.85f), H}, {{-0.010f, 1.862f, 0.010f, 0.010f}, kIron, H}}, 0, 12);
  } else {
    for (int k = -1; k <= 1; ++k) S.spike({-0.02f, 1.805f, 0.02f * (float)k}, {-0.09f, 1.915f, 0.055f * (float)k}, 0.020f, 0.003f, FB_head, kDark, 5);
  }
  S.ball({0.02f, 0.94f, 0.17f}, {0.055f, 0.07f, 0.04f}, FB_pelvis, {84, 60, 40, 255});  // the loot
}

void buildOrc(Shape& S, int look) {
  const Color skin = look == 1 ? Color{96, 104, 88, 255} : Color{84, 100, 66, 255};
  Body b{skin, {72, 54, 42, 255}, {52, 40, 34, 255}, {66, 56, 48, 255}, {48, 38, 32, 255}};
  b.chest = 1.36f, b.shoulders = 1.36f, b.waist = 1.20f, b.belly = 0.3f, b.arm = 1.52f, b.leg = 1.25f, b.hand = 1.35f, b.neck = 1.55f;
  b.sleeves = false, b.hem = 0.66f;
  buildTrunk(S, b), buildLimbs(S, b);
  const Bend H{FB_head, FB_head, 1};
  S.loft({{{0.060f, 1.530f, 0.060f, 0.060f}, skin, H}, {{0.050f, 1.552f, 0.105f, 0.092f}, skin, H}, {{0.032f, 1.600f, 0.118f, 0.100f}, skin, H}, {{0.016f, 1.655f, 0.112f, 0.090f}, skin, H},
          {{0.004f, 1.705f, 0.112f, 0.087f}, skin, H}, {{-0.010f, 1.755f, 0.096f, 0.078f}, skin, H}, {{-0.020f, 1.795f, 0.050f, 0.044f}, skin, H}},
         0, 12);
  S.ball({0.118f, 1.652f, 0}, {0.030f, 0.020f, 0.030f}, FB_head, shade(skin, 0.9f), 7);  // a flat nose
  S.box({0.134f, 1.578f, -0.052f}, {0.151f, 1.590f, 0.052f}, FB_head, kDark);
  for (float z : {1.f, -1.f}) {
    S.spike({0.138f, 1.575f, z * 0.045f}, {0.158f, 1.640f, z * 0.057f}, 0.014f, 0.003f, FB_head, kIvory, 5);
    S.ear({-0.01f, 1.665f, z * 0.080f}, {-0.050f, 1.735f, z * 0.165f}, 0.030f, Vector3Normalize({1.f, 0.f, z * 0.4f}), FB_head, skin, shade(skin, 0.7f));
    // iron on the shoulders, with spikes
    const int arm = z > 0 ? FB_armR : FB_armL;
    S.ball({0, 1.455f, z * 0.215f}, {0.110f, 0.075f, 0.095f}, arm, look == 2 ? shade(kIron, 0.75f) : Color{82, 62, 46, 255}, 9);
    for (int k = -1; k <= 1; ++k) S.spike({0.055f * (float)k, 1.505f, z * 0.235f}, {0.075f * (float)k, 1.600f, z * 0.290f}, 0.018f, 0.002f, arm, look == 2 ? kIron : kIvory, 5);
    S.loft({{{0, 1.085f, 0.082f, 0.077f}, kDark, {arm + 1, arm + 1, 1}}, {{0, 0.96f, 0.060f, 0.056f}, kDark, {arm + 1, arm + 1, 1}}}, z * 0.204f, 8);  // bracers
  }
  S.eyes(0.108f, 1.697f, 0.036f, 0.0135f, {226, 92, 36, 255});
  fourLids(S, 0.110f, 1.700f, 0.034f, 0.018f, shade(skin, 0.75f));
  // a leather harness, or the plate of a chief
  if (look == 2) {
    const Color plate = shade(kIron, 0.7f);
    S.loft({{{0.01f, 1.10f, 0.165f, 0.205f}, plate, {FB_chest, FB_pelvis, 0.7f}}, {{0.01f, 1.22f, 0.182f, 0.232f}, plate, {FB_chest, FB_chest, 1}}, {{0.01f, 1.34f, 0.190f, 0.246f}, plate, {FB_chest, FB_chest, 1}}, {{0.f, 1.43f, 0.150f, 0.215f}, shade(plate, 0.8f), {FB_chest, FB_chest, 1}}}, 0, 12);
    for (float z : {1.f, -1.f}) S.spike({-0.02f, 1.76f, z * 0.075f}, {-0.05f, 1.94f, z * 0.20f}, 0.030f, 0.003f, FB_head, kIvory, 6);
  } else {
    S.spike({0.165f, 1.40f, 0.16f}, {0.150f, 1.10f, -0.14f}, 0.022f, 0.022f, FB_chest, {44, 34, 28, 255}, 4);
    S.spike({0.165f, 1.40f, -0.16f}, {0.150f, 1.10f, 0.14f}, 0.022f, 0.022f, FB_chest, {44, 34, 28, 255}, 4);
  }
  const Color hair{26, 23, 22, 255};
  if (look != 2) {  // a topknot
    S.spike({-0.05f, 1.775f, 0}, {-0.10f, 1.875f, 0}, 0.034f, 0.026f, FB_head, hair, 6);
    S.spike({-0.10f, 1.875f, 0}, {-0.22f, 1.66f, 0}, 0.034f, 0.008f, FB_head, hair, 6);
  }
}

void buildDwarf(Shape& S, int look) {  // look 1: a woman
  static const Color kHair[3] = {{150, 74, 32, 255}, {176, 132, 70, 255}, {202, 198, 190, 255}};
  const Color skin{206, 150, 118, 255}, hair = kHair[look];
  Body b{skin, look == 0 ? Color{62, 86, 112, 255} : (look == 1 ? Color{112, 52, 50, 255} : Color{52, 74, 62, 255}), {168, 132, 66, 255}, {78, 66, 56, 255}, {64, 46, 34, 255}};
  b.chest = 1.55f, b.shoulders = 1.38f, b.waist = 1.52f, b.belly = 0.9f, b.arm = 1.50f, b.leg = 1.50f, b.hand = 1.50f, b.neck = 1.5f;
  b.hem = look == 1 ? 0.34f : 0.52f;
  buildTrunk(S, b), buildLimbs(S, b);
  const Bend H{FB_head, FB_head, 1};
  S.loft({{{0.030f, 1.535f, 0.080f, 0.080f}, skin, H}, {{0.024f, 1.590f, 0.128f, 0.118f}, skin, H}, {{0.014f, 1.650f, 0.138f, 0.124f}, skin, H}, {{0.004f, 1.715f, 0.134f, 0.120f}, skin, H},
          {{-0.006f, 1.770f, 0.105f, 0.095f}, hair, H}, {{-0.010f, 1.800f, 0.040f, 0.036f}, hair, H}},
         0, 12);
  S.ball({0.160f, 1.655f, 0}, {0.040f, 0.032f, 0.032f}, FB_head, blend(skin, {204, 96, 78, 255}, 0.4f), 8);
  for (float z : {1.f, -1.f}) {
    S.ball({0.138f, 1.698f, z * 0.050f}, {0.011f, 0.013f, 0.014f}, FB_head, {40, 40, 52, 160}, 6);
    S.spike({0.146f, 1.716f, z * 0.020f}, {0.122f, 1.728f, z * 0.088f}, 0.015f, 0.008f, FB_head, hair, 5);
    S.ball({-0.005f, 1.665f, z * 0.125f}, {0.028f, 0.038f, 0.016f}, FB_head, skin, 6);
  }
  if (look == 1) {  // two thick braids
    S.loft({{{-0.03f, 1.60f, 0.125f, 0.132f}, hair, H}, {{-0.03f, 1.72f, 0.132f, 0.130f}, hair, H}, {{-0.016f, 1.80f, 0.080f, 0.076f}, hair, H}, {{-0.012f, 1.822f, 0.010f, 0.010f}, hair, H}}, 0, 12);
    for (float z : {1.f, -1.f}) {
      for (int k = 0; k < 6; ++k) S.ball({0.055f + 0.018f * (float)k, 1.575f - 0.072f * (float)k, z * (0.128f - 0.004f * (float)k)}, {0.038f, 0.046f, 0.036f}, k < 2 ? FB_head : FB_chest, shade(hair, k & 1 ? 0.88f : 1.f), 7);
      S.ball({0.158f, 1.150f, z * 0.106f}, {0.028f, 0.018f, 0.028f}, FB_chest, kGold, 7);
    }
  } else {  // the beard, down to the belt
    S.tube({{0.150f, 1.120f, 0.012f, 0.020f}, {0.150f, 1.210f, 0.050f, 0.078f}, {0.140f, 1.330f, 0.066f, 0.118f}, {0.122f, 1.450f, 0.074f, 0.136f}, {0.095f, 1.560f, 0.080f, 0.132f}, {0.075f, 1.640f, 0.062f, 0.118f}}, 0, 12,
           [&](int i, float) { return shade(hair, i & 1 ? 0.92f : 1.f); }, [&](int i, Sculptor::Vert& v) { v.a = FB_head, v.b = FB_chest, v.w = i < 2 ? 0.f : (i == 2 ? 0.2f : (i == 3 ? 0.55f : 1.f)); });
    for (float z : {1.f, -1.f}) {
      S.spike({0.158f, 1.622f, z * 0.010f}, {0.150f, 1.560f, z * 0.125f}, 0.024f, 0.007f, FB_head, hair, 6);  // moustache
      S.ball({0.186f, 1.235f, z * 0.040f}, {0.018f, 0.022f, 0.018f}, FB_chest, kGold, 6);
    }
  }
  // iron cap; a chief has wings on it
  if (look != 1) {
    const Color iron = look == 2 ? kGold : kIron;
    S.loft({{{0.f, 1.728f, 0.146f, 0.132f}, shade(iron, 0.8f), H}, {{0.f, 1.756f, 0.145f, 0.131f}, shade(iron, 0.8f), H}, {{-0.004f, 1.800f, 0.122f, 0.110f}, iron, H}, {{-0.008f, 1.845f, 0.070f, 0.064f}, iron, H}, {{-0.008f, 1.870f, 0.012f, 0.012f}, iron, H}}, 0, 12);
    S.box({0.136f, 1.660f, -0.010f}, {0.152f, 1.750f, 0.010f}, FB_head, iron);
    if (look == 2)
      for (float z : {1.f, -1.f})
        for (int k = 0; k < 3; ++k) S.spike({-0.02f, 1.765f + 0.012f * (float)k, z * 0.125f}, {-0.11f - 0.02f * (float)k, 1.86f + 0.055f * (float)k, z * (0.21f - 0.02f * (float)k)}, 0.024f, 0.004f, FB_head, {232, 228, 216, 255}, 5);
  }
}

void buildWerewolf(Shape& S, int look) {
  const Color fur = look == 1 ? Color{112, 88, 66, 255} : (look == 2 ? Color{78, 72, 72, 255} : Color{112, 104, 98, 255}), under = blend(fur, {186, 172, 150, 255}, 0.5f), dark = shade(fur, 0.6f);
  Body b{fur, fur, fur, fur, dark};
  b.chest = 1.42f, b.shoulders = 1.36f, b.waist = 0.92f, b.arm = 1.38f, b.leg = 1.18f, b.hand = 1.55f, b.neck = 1.9f, b.hem = 1.f;
  b.sleeves = false, b.barefoot = b.claws = true;
  buildTrunk(S, b), buildLimbs(S, b);
  // torn breeches: all that is left of the villager
  for (float z : {1.f, -1.f})
    S.loft({{{0, 0.96f, 0.112f, 0.108f}, {74, 62, 52, 255}, {FB_pelvis, FB_pelvis, 1}}, {{0, 0.84f, 0.112f, 0.102f}, {74, 62, 52, 255}, {z > 0 ? FB_thighR : FB_thighL, FB_pelvis, 0.9f}}, {{0, 0.64f, 0.096f, 0.092f}, {62, 52, 44, 255}, {z > 0 ? FB_thighR : FB_thighL, FB_pelvis, 1}}}, z * 0.09f, 9);
  const Bend H{FB_head, FB_head, 1};
  // mane, skull and muzzle
  S.loft({{{-0.05f, 1.44f, 0.125f, 0.165f}, dark, {FB_chest, FB_chest, 1}}, {{-0.04f, 1.55f, 0.150f, 0.150f}, dark, {FB_head, FB_chest, 0.5f}}, {{-0.03f, 1.66f, 0.140f, 0.125f}, fur, H}, {{-0.02f, 1.76f, 0.105f, 0.095f}, fur, H}, {{-0.02f, 1.80f, 0.040f, 0.040f}, fur, H}}, 0, 11);
  S.tube({{0.02f, 1.665f, 0.090f, 0.090f}, {0.10f, 1.665f, 0.080f, 0.080f}, {0.17f, 1.645f, 0.056f, 0.052f}, {0.27f, 1.628f, 0.044f, 0.040f}, {0.315f, 1.625f, 0.030f, 0.032f}, {0.328f, 1.625f, 0.008f, 0.010f}}, 0, 9,
         [&](int i, float up) { return i >= 4 ? kDark : (up < -0.2f ? under : fur); }, [](int, Sculptor::Vert& v) { v.a = v.b = FB_head, v.w = 1; });
  S.tube({{0.08f, 1.590f, 0.026f, 0.050f}, {0.18f, 1.568f, 0.018f, 0.036f}, {0.275f, 1.560f, 0.012f, 0.022f}}, 0, 7, [&](int, float) { return under; }, [](int, Sculptor::Vert& v) { v.a = v.b = FB_head, v.w = 1; });  // jaw
  for (float z : {1.f, -1.f}) {
    for (int k = 0; k < 4; ++k) {
      const float x = 0.165f + 0.035f * (float)k, s = k == 3 ? 1.6f : 1.f;
      S.spike({x, 1.608f, z * (0.040f - 0.004f * (float)k)}, {x + 0.004f, 1.608f - 0.026f * s, z * (0.040f - 0.004f * (float)k)}, 0.007f, 0.001f, FB_head, kIvory, 4);
    }
    S.ear({-0.02f, 1.745f, z * 0.065f}, {-0.055f, 1.905f, z * 0.105f}, 0.038f, Vector3Normalize({1.f, 0.f, z * 0.5f}), FB_head, dark, {150, 108, 96, 255});
  }
  S.eyes(0.150f, 1.700f, 0.050f, 0.015f, {240, 190, 40, 255});
  fourLids(S, 0.150f, 1.704f, 0.046f, 0.015f, dark);
  S.tube({{-0.10f, 0.96f, 0.035f, 0.035f}, {-0.22f, 0.88f, 0.062f, 0.058f}, {-0.33f, 0.72f, 0.068f, 0.062f}, {-0.37f, 0.54f, 0.044f, 0.042f}, {-0.36f, 0.44f, 0.008f, 0.008f}}, 0, 8, [&](int i, float) { return i > 2 ? dark : fur; },
         [](int, Sculptor::Vert& v) { v.a = v.b = FB_pelvis, v.w = 1; });
  for (int i = 0; i < 9; ++i)  // hackles
    S.spike({-0.135f - 0.012f * (float)(i % 3), 1.20f + 0.035f * (float)i, 0.03f * (float)(i % 3 - 1)}, {-0.22f, 1.25f + 0.040f * (float)i, 0.04f * (float)(i % 3 - 1)}, 0.030f, 0.003f, FB_chest, dark, 4);
}

void buildVampire(Shape& S, int look) {
  const Color skin{186, 180, 184, 255}, hair = look == 1 ? Color{62, 34, 28, 255} : Color{24, 20, 24, 255};
  Body b{skin, {36, 32, 40, 255}, {132, 24, 34, 255}, {30, 28, 34, 255}, {22, 18, 20, 255}};
  b.shoulders = 0.98f, b.waist = 0.88f, b.chest = 0.96f, b.arm = 0.9f, b.leg = 0.92f, b.hand = 1.12f, b.neck = 0.9f, b.hem = 0.62f, b.claws = true;
  buildTrunk(S, b), buildLimbs(S, b);
  S.loft({{{0.02f, 1.12f, 0.112f, 0.075f}, {132, 24, 34, 255}, {FB_chest, FB_chest, 1}}, {{0.024f, 1.28f, 0.122f, 0.085f}, {132, 24, 34, 255}, {FB_chest, FB_chest, 1}}, {{0.018f, 1.42f, 0.112f, 0.060f}, {224, 220, 214, 255}, {FB_chest, FB_chest, 1}}}, 0, 9);
  const Bend H{FB_head, FB_head, 1};
  S.loft({{{0.046f, 1.538f, 0.030f, 0.026f}, skin, H}, {{0.034f, 1.556f, 0.058f, 0.044f}, skin, H}, {{0.018f, 1.600f, 0.080f, 0.062f}, skin, H}, {{0.006f, 1.660f, 0.094f, 0.072f}, skin, H}, {{0.f, 1.715f, 0.096f, 0.074f}, skin, H}, {{-0.006f, 1.760f, 0.076f, 0.060f}, hair, H}, {{-0.008f, 1.785f, 0.024f, 0.022f}, hair, H}}, 0, 12);
  S.spike({0.094f, 1.690f, 0}, {0.122f, 1.642f, 0}, 0.010f, 0.013f, FB_head, skin, 6);
  S.box({0.086f, 1.594f, -0.024f}, {0.099f, 1.602f, 0.024f}, FB_head, {120, 20, 26, 255});
  // hair combed back, with a peak on the brow
  S.loft({{{-0.045f, 1.57f, 0.066f, 0.076f}, hair, H}, {{-0.040f, 1.66f, 0.078f, 0.084f}, hair, H}, {{-0.022f, 1.735f, 0.092f, 0.083f}, hair, H}, {{-0.012f, 1.785f, 0.066f, 0.058f}, hair, H}, {{-0.014f, 1.802f, 0.012f, 0.012f}, hair, H}}, 0, 11);
  S.spike({0.066f, 1.768f, 0}, {0.100f, 1.722f, 0}, 0.026f, 0.003f, FB_head, hair, 5);
  for (float z : {1.f, -1.f}) {
    S.spike({0.096f, 1.596f, z * 0.013f}, {0.099f, 1.572f, z * 0.013f}, 0.005f, 0.001f, FB_head, {244, 242, 236, 255}, 4);
    S.ear({-0.004f, 1.655f, z * 0.072f}, {-0.030f, 1.740f, z * 0.108f}, 0.018f, Vector3Normalize({1.f, 0.f, z * 0.5f}), FB_head, skin, shade(skin, 0.8f));
    // the collar stands up behind the head
    S.sheet({0.055f, 1.475f, z * 0.105f}, {0.045f, 1.635f, z * 0.165f}, {-0.135f, 1.700f, z * 0.105f}, {-0.105f, 1.485f, z * 0.060f}, FB_chest, {118, 18, 28, 255});
  }
  S.sheet({-0.135f, 1.700f, 0.105f}, {-0.135f, 1.700f, -0.105f}, {-0.105f, 1.485f, -0.060f}, {-0.105f, 1.485f, 0.060f}, FB_chest, {118, 18, 28, 255});
  S.eyes(0.088f, 1.686f, 0.033f, 0.0125f, {236, 30, 24, 255});
  fourLids(S, 0.090f, 1.690f, 0.030f, 0.010f, hair);
  // the cape: panels from the shoulders to the heels, black without and red within
  const int n = 8;
  auto at = [&](int i, int row) {
    static const float kY[4] = {1.475f, 1.10f, 0.62f, 0.10f}, kR[4] = {0.135f, 0.215f, 0.290f, 0.360f};
    const float a = PI * 0.5f + PI * (float)i / (float)n, r = kR[row] * (row ? 1.f + 0.07f * (float)(i & 1) : 1.f);
    return Vector3{std::cos(a) * r * 0.78f - 0.03f, kY[row], std::sin(a) * r * (row ? 1.05f : 1.45f)};
  };
  for (int row = 0; row < 3; ++row)
    for (int i = 0; i < n; ++i) S.sheet(at(i, row), at(i, row + 1), at(i + 1, row + 1), at(i + 1, row), row == 0 ? FB_chest : FB_pelvis, {30, 24, 32, 255});
}

void buildTreant(Shape& S, int look) {
  const Color bark = look == 1 ? Color{128, 118, 104, 255} : (look == 2 ? Color{82, 66, 52, 255} : Color{104, 82, 60, 255}), deep = shade(bark, 0.62f), moss{92, 112, 54, 255};
  const Color leaf = look == 1 ? Color{128, 146, 62, 255} : (look == 2 ? Color{64, 96, 48, 255} : Color{82, 122, 52, 255});
  auto ring = [](float x, float y, float r) { return Ring{x, y, r, r * 1.12f}; };
  // the trunk, knotted; the head is the top of it
  S.loft({{ring(0, 0.86f, 0.190f), deep, {FB_pelvis, FB_pelvis, 1}}, {ring(0, 0.98f, 0.215f), bark, {FB_pelvis, FB_pelvis, 1}}, {ring(0.01f, 1.10f, 0.190f), bark, {FB_pelvis, FB_chest, 0.5f}},
          {ring(0, 1.25f, 0.205f), bark, {FB_chest, FB_chest, 1}}, {ring(-0.01f, 1.40f, 0.235f), bark, {FB_chest, FB_chest, 1}}, {ring(0, 1.50f, 0.180f), bark, {FB_chest, FB_head, 0.6f}},
          {ring(0.01f, 1.62f, 0.155f), bark, {FB_head, FB_head, 1}}, {ring(0.005f, 1.76f, 0.150f), bark, {FB_head, FB_head, 1}}, {ring(-0.01f, 1.86f, 0.170f), deep, {FB_head, FB_head, 1}}, {ring(-0.02f, 1.90f, 0.100f), deep, {FB_head, FB_head, 1}}},
         0, 11);
  Rng r = Rng::fromSeed(77 + (uint64_t)look, 5);
  for (int k = 0; k < 16; ++k) {  // ridges in the bark, moss on one side
    const float a = 2.f * PI * (float)k / 16.f + r.range(-0.15f, 0.15f), y0 = r.range(0.88f, 1.1f), y1 = y0 + r.range(0.25f, 0.45f);
    const int bone = y1 < 1.25f ? FB_pelvis : FB_chest;
    S.spike({std::cos(a) * 0.19f, y0, std::sin(a) * 0.21f}, {std::cos(a) * 0.205f, y1, std::sin(a) * 0.225f}, 0.030f, 0.014f, bone, k % 4 == 0 ? moss : deep, 4);
  }
  for (float z : {1.f, -1.f}) {
    const bool L = z < 0;
    const int arm = L ? FB_armL : FB_armR, fore = arm + 1, hand = arm + 2, thigh = L ? FB_thighL : FB_thighR, shin = thigh + 1, foot = thigh + 2;
    S.loft({{ring(0, 1.50f, 0.070f), bark, {FB_chest, arm, 0.5f}}, {ring(0, 1.42f, 0.098f), bark, {arm, FB_chest, 0.7f}}, {ring(0.01f, 1.28f, 0.070f), bark, {arm, arm, 1}}, {ring(-0.005f, 1.155f, 0.076f), deep, {arm, fore, 0.5f}},
            {ring(0.01f, 1.02f, 0.066f), bark, {fore, fore, 1}}, {ring(0, 0.89f, 0.070f), bark, {fore, hand, 0.5f}}, {ring(0, 0.80f, 0.055f), bark, {hand, hand, 1}}, {ring(0, 0.76f, 0.020f), bark, {hand, hand, 1}}}, z * 0.235f, 8);
    for (int k = 0; k < 4; ++k) {  // fingers of twig
      const float a = -0.9f + 0.6f * (float)k;
      const Vector3 p{0.05f * std::sin(a) * 1.2f, 0.80f, z * (0.235f - 0.02f)}, q{0.13f * std::sin(a), 0.66f, z * (0.235f - 0.035f)};
      S.spike(p, q, 0.022f, 0.014f, hand, bark, 5), S.spike(q, {q.x * 1.25f + 0.02f, 0.56f, q.z - z * 0.02f}, 0.014f, 0.003f, hand, deep, 4);
    }
    S.spike({-0.02f, 1.30f, z * 0.28f}, {-0.08f, 1.52f, z * 0.44f}, 0.028f, 0.006f, arm, bark, 5);
    S.ball({-0.09f, 1.55f, z * 0.45f}, {0.10f, 0.08f, 0.10f}, arm, shade(leaf, 0.8f), 7, leaf);
    S.spike({0.f, 1.06f, z * 0.27f}, {-0.05f, 1.20f, z * 0.37f}, 0.020f, 0.004f, fore, bark, 5);
    S.ball({-0.05f, 1.21f, z * 0.38f}, {0.06f, 0.05f, 0.06f}, fore, shade(leaf, 0.8f), 6, leaf);
    S.loft({{ring(0, 0.98f, 0.100f), bark, {FB_pelvis, thigh, 0.5f}}, {ring(0, 0.84f, 0.118f), bark, {thigh, thigh, 1}}, {ring(0.01f, 0.66f, 0.090f), bark, {thigh, thigh, 1}}, {ring(0.005f, 0.50f, 0.094f), deep, {thigh, shin, 0.5f}},
            {ring(-0.005f, 0.32f, 0.086f), bark, {shin, shin, 1}}, {ring(-0.01f, 0.14f, 0.104f), bark, {shin, foot, 0.4f}}, {ring(0, 0.03f, 0.140f), deep, {foot, foot, 1}}}, z * 0.115f, 9);
    for (int k = 0; k < 5; ++k) {  // roots for toes
      const float a = -1.3f + 0.65f * (float)k;
      S.spike({0.06f * std::cos(a), 0.055f, z * 0.115f + 0.07f * std::sin(a)}, {0.25f * std::cos(a), 0.012f, z * 0.115f + 0.22f * std::sin(a)}, 0.040f, 0.006f, foot, deep, 5);
    }
  }
  // the face: deep eyes, a nose like a broken branch, and a beard of moss
  for (float z : {1.f, -1.f}) S.ball({0.146f, 1.735f, z * 0.062f}, {0.022f, 0.030f, 0.032f}, FB_head, kDark, 7);
  S.eyes(0.160f, 1.735f, 0.062f, 0.017f, {236, 196, 88, 255});
  for (float z : {1.f, -1.f}) S.spike({0.158f, 1.772f, z * 0.015f}, {0.128f, 1.800f, z * 0.130f}, 0.022f, 0.012f, FB_head, deep, 5);
  S.spike({0.140f, 1.750f, 0}, {0.235f, 1.670f, 0}, 0.034f, 0.026f, FB_head, bark, 6);
  S.box({0.140f, 1.612f, -0.055f}, {0.168f, 1.630f, 0.055f}, FB_head, kDark);
  for (int k = 0; k < 11; ++k) {
    const float a = -1.05f + 0.21f * (float)k;
    S.spike({0.150f * std::cos(a), 1.600f, 0.165f * std::sin(a)}, {0.190f * std::cos(a), 1.33f + 0.10f * std::fabs(a), 0.170f * std::sin(a)}, 0.032f, 0.005f, FB_head, k & 1 ? moss : shade(moss, 0.78f), 5);
  }
  // the crown
  for (int k = 0; k < 14; ++k) {
    const float a = 2.399f * (float)k, out = k ? 0.12f + 0.27f * std::sqrt((float)k / 14.f) : 0.f, y = 2.24f - 0.45f * out + 0.05f * (float)(k % 3);
    const Vector3 tip{-0.03f + std::cos(a) * out, y, std::sin(a) * out};
    S.spike({-0.01f + std::cos(a) * 0.06f, 1.85f, std::sin(a) * 0.06f}, tip, 0.032f, 0.010f, FB_head, bark, 5);
    const float s = r.range(0.125f, 0.185f);
    S.ball(tip, {s, s * 0.72f, s}, FB_head, shade(leaf, 0.62f), 8, blend(leaf, {190, 204, 96, 255}, 0.25f));
  }
}

// ---------------------------------------------------------------- the camps

// A fishing boat of overlapping planks, the bow towards x and the keel at y = 0.
void buildBoat(Shape& S, bool sail, bool keelUp) {
  const Color plank{118, 86, 56, 255}, tar{54, 44, 38, 255}, cloth{176, 112, 78, 255};
  constexpr int kRibs = 11, kStrakes = 5;
  auto rib = [&](int i, int k, float z) {  // k = 0 at the keel .. kStrakes at the rail
    const float u = (float)i / (kRibs - 1) * 2.f - 1.f, up = (float)k / kStrakes, full = std::pow(std::max(0.f, 1.f - std::pow(std::fabs(u), 2.6f)), 0.7f);
    const float lift = 0.42f * u * u * u * u;  // bow and stern rise
    return Vector3{u * (3.35f + 0.30f * up), lift + 0.92f * std::pow(up, 1.25f) + 0.10f * u * u * up, z * (0.03f + 1.08f * full * std::pow(up, 0.55f))};
  };
  for (float z : {1.f, -1.f})
    for (int i = 0; i + 1 < kRibs; ++i)
      for (int k = 0; k < kStrakes; ++k) {
        const Color c = k < 3 ? shade(tar, 0.9f + 0.12f * (float)(k & 1)) : shade(plank, 0.88f + 0.10f * (float)((k + i) & 1));
        S.sheet(rib(i, k, z), rib(i + 1, k, z), rib(i + 1, k + 1, z), rib(i, k + 1, z), 0, c);
      }
  for (float z : {1.f, -1.f})  // the rail
    for (int i = 0; i + 1 < kRibs; ++i) S.spike(rib(i, kStrakes, z), rib(i + 1, kStrakes, z), 0.045f, 0.045f, 0, shade(plank, 1.1f), 5);
  S.spike(rib(0, 0, 0), Vector3Add(rib(0, kStrakes, 0), {0, 0.16f, 0}), 0.06f, 0.05f, 0, plank, 5), S.spike(rib(kRibs - 1, 0, 0), Vector3Add(rib(kRibs - 1, kStrakes, 0), {0.05f, 0.24f, 0}), 0.06f, 0.05f, 0, plank, 5);
  S.spike({-3.2f, 0.02f, 0}, {3.2f, 0.02f, 0}, 0.055f, 0.055f, 0, tar, 5);
  if (!keelUp) {
    S.box({-2.3f, 0.26f, -0.62f}, {2.3f, 0.30f, 0.62f}, 0, shade(plank, 0.75f));  // bottom boards
    for (int k = 0; k < 4; ++k) S.box({1.60f - 1.15f * (float)k, 0.52f, -0.86f}, {1.86f - 1.15f * (float)k, 0.57f, 0.86f}, 0, shade(plank, 1.05f));  // a bench for two
    S.ball({-2.55f, 0.72f, 0}, {0.36f, 0.18f, 0.34f}, 0, {150, 134, 98, 255}, 8);  // the nets
    S.spike({2.35f, 0.25f, 0}, {2.35f, sail ? 4.6f : 1.1f, 0}, 0.065f, 0.045f, 0, kWood, 7);
    if (sail) {
      S.spike({2.35f, 4.25f, -1.45f}, {2.35f, 4.25f, 1.45f}, 0.04f, 0.04f, 0, kWood, 5);
      auto belly = [](float v, float z) { return Vector3{2.42f + 0.42f * std::sin(v * PI) * (1.f - 0.35f * z * z), 4.22f - 2.75f * v, z * (1.42f + 0.16f * v)}; };
      for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 4; ++k) {
          const float z0 = -1.f + 0.5f * (float)i, v0 = 0.25f * (float)k;
          S.sheet(belly(v0, z0), belly(v0, z0 + 0.5f), belly(v0 + 0.25f, z0 + 0.5f), belly(v0 + 0.25f, z0), 0, shade(cloth, 0.94f + 0.08f * (float)(i & 1)));
        }
      for (float z : {1.f, -1.f}) S.spike(belly(1.f, z), {1.2f, 0.95f, z * 0.85f}, 0.012f, 0.012f, 0, {150, 130, 92, 255}, 4);
    }
    return;
  }
  // turned over on two trestles, to scrape and tar her
  for (size_t v = 0; v < S.pos.size(); v += 3) S.pos[v + 1] = 1.62f - S.pos[v + 1], S.pos[v + 2] = -S.pos[v + 2], S.nrm[v + 1] = -S.nrm[v + 1], S.nrm[v + 2] = -S.nrm[v + 2];
  for (float x : {-1.7f, 1.7f}) {
    S.box({x - 0.07f, 0.50f, -1.25f}, {x + 0.07f, 0.62f, 1.25f}, 0, kWood);
    for (float z : {1.f, -1.f})
      for (float d : {-0.28f, 0.28f}) S.spike({x + d, -0.3f, z * 1.12f}, {x, 0.56f, z * 1.05f}, 0.045f, 0.045f, 0, kWood, 5);
  }
}

// A trader of the high seas, 25 m long, with a castle at each end and three masts. x ahead, y = 0 the waterline.
void buildShip(Shape& S, bool sail) {
  const Color plank{126, 88, 54, 255}, dark{72, 50, 34, 255}, tar{46, 38, 34, 255}, deck{160, 128, 86, 255}, cloth{226, 212, 180, 255}, red{150, 48, 38, 255}, cord{92, 76, 54, 255};
  constexpr int kRibs = 19, kStrakes = 9;
  constexpr float kLong = 11.5f, kBeam = 3.5f, kDeep = 1.35f, kBoard = 2.2f;
  auto rail = [](float u) { return kBoard + (u > 0.f ? 1.5f * std::pow(u, 3.f) : 1.7f * std::pow(-u, 2.4f)); };  // the sheer
  auto rib = [&](int i, int k, float z) {
    const float u = (float)i / (kRibs - 1) * 2.f - 1.f, up = (float)k / kStrakes;
    const float full = u > 0.f ? std::pow(std::max(0.f, 1.f - std::pow(u, 2.6f)), 0.75f) : 1.f - 0.42f * std::pow(-u, 3.f);  // sharp ahead, a broad stern
    const float low = -kDeep + 1.5f * std::pow(std::fabs(u), 5.f);
    const float wide = std::pow(up, 0.42f) * (1.f - 0.13f * up * up);  // rounded, and drawn in above
    return Vector3{u * (kLong - 1.1f + 1.1f * up), low + (rail(u) - low) * up, z * kBeam * std::max(0.02f, full) * wide};
  };
  for (float z : {1.f, -1.f})
    for (int i = 0; i + 1 < kRibs; ++i)
      for (int k = 0; k < kStrakes; ++k) {
        const float y = rib(i, k, z).y;
        const Color c = y < -0.15f ? tar : (k == kStrakes - 1 ? red : shade(k == kStrakes - 3 ? dark : plank, 0.88f + 0.12f * (float)((k * 3 + i) & 1)));
        S.sheet(rib(i, k, z), rib(i + 1, k, z), rib(i + 1, k + 1, z), rib(i, k + 1, z), 0, c);
      }
  for (float z : {1.f, -1.f})
    for (int i = 0; i + 1 < kRibs; ++i) S.spike(rib(i, kStrakes, z), rib(i + 1, kStrakes, z), 0.10f, 0.10f, 0, dark, 6), S.spike(rib(i, 6, z), rib(i + 1, 6, z), 0.08f, 0.08f, 0, dark, 5);
  for (int k = 0; k < kStrakes; ++k) S.sheet(rib(0, k, 1.f), rib(0, k + 1, 1.f), rib(0, k + 1, -1.f), rib(0, k, -1.f), 0, rib(0, k, 1).y < -0.15f ? tar : shade(plank, 0.8f + 0.1f * (float)(k & 1)));  // the stern
  // decks: the waist, and the two castles
  auto floorAt = [&](int from, int to, float y, Color c) {
    for (int i = from; i < to; ++i) {
      const float a = std::fabs(rib(i, 7, 1).z) - 0.06f, b = std::fabs(rib(i + 1, 7, 1).z) - 0.06f;
      S.sheet({rib(i, 7, 1).x, y, a}, {rib(i + 1, 7, 1).x, y, b}, {rib(i + 1, 7, 1).x, y, -b}, {rib(i, 7, 1).x, y, -a}, 0, shade(c, 0.94f + 0.08f * (float)(i & 1)));
    }
  };
  floorAt(0, kRibs - 1, 1.25f, deck);
  auto castle = [&](int from, int to, float low, float y, bool astern) {
    floorAt(from, to, y, deck);
    for (float z : {1.f, -1.f})
      for (int i = from; i < to; ++i) {
        const float a = z * std::fabs(rib(i, 7, 1).z), b = z * std::fabs(rib(i + 1, 7, 1).z), xa = rib(i, 7, 1).x, xb = rib(i + 1, 7, 1).x;
        S.sheet({xa, low, a}, {xb, low, b}, {xb, y, b}, {xa, y, a}, 0, shade(plank, 1.05f - 0.1f * (float)(i & 1)));
        S.spike({xa, y, a}, {xa, y + 0.9f, a}, 0.05f, 0.05f, 0, dark, 5);
        S.spike({xa, y + 0.9f, a}, {xb, y + 0.9f, b}, 0.06f, 0.06f, 0, red, 5);
        if (astern && i % 2 == 0) S.box({xa + 0.35f, low + 0.75f, a > 0 ? a - 0.02f : a - 0.06f}, {xa + 0.85f, low + 1.35f, a > 0 ? a + 0.06f : a + 0.02f}, 0, {214, 176, 92, 255});
      }
    const int inner = astern ? to : from, outer = astern ? from : to;
    for (int e : {inner, outer}) {
      const float w = std::fabs(rib(e, 7, 1).z), x = rib(e, 7, 1).x;
      S.sheet({x, low, w}, {x, low, -w}, {x, y, -w}, {x, y, w}, 0, shade(plank, 0.92f));
      S.spike({x, y + 0.9f, w}, {x, y + 0.9f, -w}, 0.06f, 0.06f, 0, red, 5);
    }
    if (astern) S.box({rib(inner, 7, 1).x - 0.03f, 1.25f, -0.45f}, {rib(inner, 7, 1).x + 0.05f, 2.95f, 0.45f}, 0, dark);  // the cabin door
  };
  castle(0, 6, 1.25f, 3.75f, true);
  castle(14, 17, 1.25f, 3.35f, false);
  S.box({-0.9f, 1.25f, -1.0f}, {1.5f, 1.55f, 1.0f}, 0, dark);  // the hatch
  for (int k = 0; k < 4; ++k) S.box({-0.75f + 0.55f * (float)k, 1.55f, -0.9f}, {-0.35f + 0.55f * (float)k, 1.60f, 0.9f}, 0, plank);
  S.spike({9.6f, 3.4f, 0}, {15.2f, 5.9f, 0}, 0.17f, 0.08f, 0, kWood, 8);  // the bowsprit
  S.box({-11.4f, -1.4f, -0.09f}, {-10.5f, 2.3f, 0.09f}, 0, dark);         // the rudder
  struct Mast { float x, top, yard, width, drop; };
  for (const Mast& m : {Mast{0.6f, 17.5f, 14.2f, 5.2f, 8.6f}, Mast{7.2f, 13.5f, 11.4f, 3.7f, 5.6f}, Mast{-7.4f, 12.0f, 10.2f, 2.8f, 4.0f}}) {
    S.spike({m.x, 0.4f, 0}, {m.x, m.top, 0}, 0.24f, 0.09f, 0, kWood, 9);
    S.spike({m.x + 0.22f, m.yard, -m.width}, {m.x + 0.22f, m.yard, m.width}, 0.10f, 0.10f, 0, shade(kWood, 0.85f), 6);
    S.loft({{{m.x, m.yard + 0.9f, 0.30f, 0.30f}, dark, {0, 0, 1}}, {{m.x, m.yard + 1.7f, 0.55f, 0.55f}, plank, {0, 0, 1}}}, 0, 9);  // the crow's nest
    S.sheet({m.x, m.top, 0}, {m.x, m.top - 0.75f, 0}, {m.x - 2.1f, m.top - 0.55f, 0.25f}, {m.x - 2.1f, m.top - 0.2f, 0.25f}, 0, red);  // a pennant
    const float side = kBeam * 0.93f;
    for (float z : {1.f, -1.f})
      for (int k = 0; k < 4; ++k) S.spike({m.x - 0.5f - 0.55f * (float)k, 2.3f, z * side * (std::fabs(m.x) > 5.f ? 0.82f : 1.f)}, {m.x, m.yard + 0.8f, 0}, 0.025f, 0.02f, 0, cord, 3);
    if (!sail) {  // furled along the yard
      for (int k = 0; k < 8; ++k) {
        const float z = m.width * (-0.92f + 0.23f * ((float)k + 0.5f));
        S.ball({m.x + 0.24f, m.yard - 0.20f, z}, {0.22f, 0.20f, m.width * 0.13f}, 0, shade(cloth, 0.92f + 0.06f * (float)(k & 1)), 7);
      }
      continue;
    }
    auto belly = [&](float v, float z) { return Vector3{m.x + 0.35f + 1.5f * std::sin(v * PI * 0.85f) * (1.f - 0.45f * z * z), m.yard - 0.1f - m.drop * v, z * m.width * (0.94f + 0.08f * v)}; };
    for (int i = 0; i < 8; ++i)
      for (int k = 0; k < 6; ++k) {
        const float z0 = -1.f + 0.25f * (float)i, v0 = (float)k / 6.f;
        S.sheet(belly(v0, z0), belly(v0, z0 + 0.25f), belly(v0 + 1.f / 6.f, z0 + 0.25f), belly(v0 + 1.f / 6.f, z0), 0, m.x > 0.f && m.x < 1.f && (i == 2 || i == 5) ? red : shade(cloth, 0.95f + 0.05f * (float)(i & 1)));
      }
    for (float z : {1.f, -1.f}) S.spike(belly(1.f, z), {m.x - 2.2f, 2.4f, z * side * 0.9f}, 0.025f, 0.025f, 0, cord, 3);
  }
  S.spike({15.0f, 5.8f, 0}, {7.2f, 13.0f, 0}, 0.025f, 0.025f, 0, cord, 3), S.spike({7.2f, 13.0f, 0}, {0.6f, 16.8f, 0}, 0.025f, 0.025f, 0, cord, 3), S.spike({0.6f, 16.8f, 0}, {-7.4f, 11.6f, 0}, 0.025f, 0.025f, 0, cord, 3);
}

void buildProp(Shape& S, CampProp what) {
  const Color rock{122, 120, 116, 255}, hide{136, 110, 82, 255}, ash{52, 48, 46, 255};
  S.grain = 1.3f;
  switch (what) {
    case CampProp::Hearth: {
      for (int k = 0; k < 9; ++k) {
        const float a = 2.f * PI * (float)k / 9.f;
        S.ball({std::cos(a) * 0.72f, 0.08f, std::sin(a) * 0.72f}, {0.17f, 0.15f, 0.18f}, 0, shade(rock, 0.8f + 0.06f * (float)(k % 4)), 6);
      }
      S.ball({0, 0.02f, 0}, {0.60f, 0.06f, 0.60f}, 0, ash, 9);
      for (int k = 0; k < 5; ++k) {
        const float a = 1.257f * (float)k;
        S.spike({std::cos(a) * 0.48f, 0.05f, std::sin(a) * 0.48f}, {-std::cos(a) * 0.05f, 0.42f, -std::sin(a) * 0.05f}, 0.055f, 0.045f, 0, k & 1 ? ash : kWood, 6);
      }
    } break;
    case CampProp::HideTent: case CampProp::WarTent: {
      const bool war = what == CampProp::WarTent;
      const int n = war ? 9 : 7;
      const float R = war ? 1.85f : 1.45f, H = war ? 2.75f : 1.95f;
      const Color skin = war ? Color{112, 66, 52, 255} : hide;
      auto foot = [&](int i) {
        const float a = 0.42f + (2.f * PI - 0.84f) * (float)i / (float)n;  // open towards x
        return Vector3{std::cos(a) * R, 0.f, std::sin(a) * R};
      };
      auto up = [&](Vector3 p, float k) { return Vector3{p.x * (1 - k), H * k, p.z * (1 - k)}; };
      for (int i = 0; i < n; ++i) {
        const Color c = shade(skin, 0.86f + 0.09f * (float)(i * 5 % 4));
        S.sheet(up(foot(i), 0.f), up(foot(i), 0.5f), up(foot(i + 1), 0.5f), up(foot(i + 1), 0.f), 0, c);
        S.sheet(up(foot(i), 0.5f), up(foot(i), 0.93f), up(foot(i + 1), 0.93f), up(foot(i + 1), 0.5f), 0, shade(c, 0.92f));
        if (war) S.sheet(up(foot(i), 0.36f), up(foot(i), 0.43f), up(foot(i + 1), 0.43f), up(foot(i + 1), 0.36f), 0, {34, 28, 26, 255});
      }
      for (int i = 0; i <= n; ++i) S.spike(foot(i), Vector3Scale(Vector3Add(up(foot(i), 1.08f), {0, 0, 0}), 1.f), 0.035f, 0.022f, 0, kWood, 5);
      if (war)
        for (float z : {1.f, -1.f}) S.spike({1.72f, 0, z * 0.80f}, {1.95f, 1.35f, z * 0.95f}, 0.06f, 0.015f, 0, kIvory, 6);  // tusks at the door
    } break;
    case CampProp::FirePit: case CampProp::FirePitLaid: {  // dug out, with the earth thrown up around it
      const Color earth{98, 74, 50, 255};
      S.ball({0, -0.015f, 0}, {0.50f, 0.05f, 0.50f}, 0, ash, 12);
      for (int k = 0; k < 14; ++k) {
        const float a = 2.f * PI * (float)k / 14.f, big = 0.85f + 0.10f * (float)(k * 5 % 4);
        S.ball({std::cos(a) * 0.60f, 0.02f, std::sin(a) * 0.60f}, {0.17f * big, 0.11f * big, 0.17f * big}, 0, shade(earth, 0.80f + 0.08f * (float)(k * 3 % 4)), 6);
      }
      S.ball({-0.15f, 0.04f, 1.02f}, {0.40f, 0.20f, 0.28f}, 0, shade(earth, 0.9f), 8);  // what came out of it
      for (int k = 0; k < 6; ++k) S.ball({-0.55f + 0.20f * (float)k, 0.05f, 1.18f + 0.08f * (float)(k & 1)}, {0.09f, 0.06f, 0.08f}, 0, shade(earth, 1.05f), 5);
      if (what == CampProp::FirePitLaid)
        for (int k = 0; k < 7; ++k) {
          const float a = 0.898f * (float)k;
          S.spike({std::cos(a) * 0.40f, 0.03f, std::sin(a) * 0.40f}, {-std::cos(a) * 0.06f, 0.36f, -std::sin(a) * 0.06f}, 0.045f, 0.035f, 0, k & 1 ? shade(kWood, 0.7f) : kWood, 6);
        }
    } break;
    case CampProp::Flames:
      for (int k = 0; k < 9; ++k) {
        const float a = 2.4f * (float)k, r = k < 6 ? 0.17f : 0.06f, h = k < 6 ? 0.30f + 0.05f * (float)(k % 3) : 0.46f + 0.05f * (float)(k % 3);
        S.spike({std::cos(a) * r, 0.02f, std::sin(a) * r}, {std::cos(a + 0.8f) * r * 0.7f, h, std::sin(a + 0.8f) * r * 0.7f}, 0.085f, 0.004f, 0, k < 6 ? Color{236, 92, 22, 50} : Color{255, 186, 60, 50}, 6);
      }
      break;
    case CampProp::Pot: {  // on a tripod over the pit
      for (int k = 0; k < 3; ++k) {
        const float a = 0.5f + 2.094f * (float)k;
        S.spike({std::cos(a) * 0.72f, 0.f, std::sin(a) * 0.72f}, {-std::cos(a) * 0.05f, 1.34f, -std::sin(a) * 0.05f}, 0.024f, 0.018f, 0, kWood, 5);
      }
      S.spike({0, 1.27f, 0}, {0, 0.88f, 0}, 0.007f, 0.007f, 0, kIron, 4);
      S.loft({{{0, 0.50f, 0.06f, 0.06f}, shade(kIron, 0.45f), {0, 0, 1}}, {{0, 0.54f, 0.16f, 0.16f}, shade(kIron, 0.5f), {0, 0, 1}}, {{0, 0.66f, 0.20f, 0.20f}, shade(kIron, 0.5f), {0, 0, 1}}, {{0, 0.78f, 0.165f, 0.165f}, shade(kIron, 0.55f), {0, 0, 1}},
              {{0, 0.80f, 0.185f, 0.185f}, shade(kIron, 0.6f), {0, 0, 1}}, {{0, 0.785f, 0.15f, 0.15f}, {150, 104, 58, 255}, {0, 0, 1}}, {{0, 0.785f, 0.01f, 0.01f}, {164, 118, 66, 255}, {0, 0, 1}}}, 0, 12);
      for (float z : {-0.17f, 0.17f}) S.spike({0, 0.79f, z}, {0, 0.90f, 0}, 0.008f, 0.008f, 0, kIron, 4);
    } break;
    case CampProp::CanvasTent: {  // a ridge tent, open towards x
      const Color canvas{196, 180, 146, 255};
      const float L = 1.25f, W = 1.05f, H = 1.45f;
      for (float z : {1.f, -1.f})
        for (int k = 0; k < 3; ++k) {
          const float a = -L + 2.f * L * (float)k / 3.f, b = a + 2.f * L / 3.f, sag = 0.05f;
          S.sheet({a, H, 0}, {a, H * 0.48f, z * (W * 0.52f - sag)}, {b, H * 0.48f, z * (W * 0.52f - sag)}, {b, H, 0}, 0, shade(canvas, 0.94f + 0.05f * (float)(k & 1)));
          S.sheet({a, H * 0.48f, z * (W * 0.52f - sag)}, {a, -0.10f, z * W}, {b, -0.10f, z * W}, {b, H * 0.48f, z * (W * 0.52f - sag)}, 0, shade(canvas, 0.88f + 0.05f * (float)(k & 1)));
        }
      for (float z : {1.f, -1.f}) S.sheet({-L, H, 0}, {-L, -0.10f, 0}, {-L - 0.22f, -0.10f, z * W * 0.55f}, {-L, H * 0.50f, z * W * 0.50f}, 0, shade(canvas, 0.8f)), S.sheet({-L, H * 0.50f, z * W * 0.50f}, {-L - 0.22f, -0.10f, z * W * 0.55f}, {-L, -0.10f, z * W}, {-L, H * 0.45f, z * W * 0.53f}, 0, shade(canvas, 0.78f));
      for (float z : {1.f, -1.f}) S.sheet({L, H * 0.92f, z * 0.07f}, {L + 0.02f, H * 0.45f, z * W * 0.54f}, {L + 0.34f, -0.08f, z * W * 1.18f}, {L + 0.10f, H * 0.30f, z * W * 0.72f}, 0, shade(canvas, 1.02f));  // the flaps, tied back
      for (float x : {L, -L}) {
        S.spike({x, -0.2f, 0}, {x, H + 0.13f, 0}, 0.030f, 0.024f, 0, kWood, 6);
        const float o = x > 0 ? 1.f : -1.f;
        for (float z : {0.55f, -0.55f}) S.spike({x, H + 0.03f, 0}, {x + o * 1.05f, -0.02f, z}, 0.009f, 0.009f, 0, {186, 164, 116, 255}, 4), S.spike({x + o * 1.02f, 0.14f, z}, {x + o * 1.12f, -0.12f, z}, 0.022f, 0.012f, 0, kWood, 5);
      }
      S.spike({-L, H + 0.02f, 0}, {L, H + 0.02f, 0}, 0.026f, 0.026f, 0, kWood, 6);
      for (float z : {1.f, -1.f})
        for (float x : {-0.9f, 0.f, 0.9f}) S.spike({x, 0.10f, z * (W + 0.03f)}, {x, -0.12f, z * (W + 0.08f)}, 0.020f, 0.012f, 0, kWood, 5);
    } break;
    case CampProp::CanvasDown: {  // laid out, with the poles on it
      const Color canvas{196, 180, 146, 255};
      const float h[4][3] = {{0.03f, 0.09f, 0.04f}, {0.12f, 0.24f, 0.08f}, {0.07f, 0.34f, 0.13f}, {0.04f, 0.10f, 0.03f}};
      for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 2; ++k) {
          const float x = -1.25f + 0.83f * (float)i, z = -0.95f + 0.95f * (float)k;
          S.sheet({x, h[i][k], z}, {x, h[i][k + 1], z + 0.95f}, {x + 0.83f, h[i + 1][k + 1], z + 0.95f}, {x + 0.83f, h[i + 1][k], z}, 0, shade(canvas, 0.86f + 0.06f * (float)((i + k) & 1)));
        }
      for (float z : {0.35f, -0.45f}) S.spike({-1.0f, 0.34f, z}, {0.9f, 0.30f, z + 0.25f}, 0.028f, 0.022f, 0, kWood, 6);
    } break;
    case CampProp::CampRoll: {  // spread out along x, the pillow end at 0
      const Color wool{124, 74, 58, 255}, straw{186, 168, 124, 255};
      S.box({-0.18f, -0.03f, -0.36f}, {1.86f, 0.05f, 0.36f}, 0, straw);
      S.box({0.55f, 0.04f, -0.38f}, {1.88f, 0.09f, 0.38f}, 0, wool);
      S.box({0.50f, 0.05f, -0.385f}, {0.72f, 0.105f, 0.385f}, 0, shade(wool, 1.25f));  // the blanket, turned back
      S.ball({0.02f, 0.10f, 0}, {0.15f, 0.07f, 0.26f}, 0, shade(straw, 1.1f), 7);
    } break;
    case CampProp::RopeLine: S.spike({0, 0, 0}, {1, 0, 0}, 0.017f, 0.017f, 0, {206, 180, 122, 255}, 5); break;
    case CampProp::Stake:
      S.spike({0, -0.25f, 0}, {-0.12f, 0.42f, 0}, 0.030f, 0.040f, 0, kIron, 6);
      for (float y : {0.16f, 0.21f, 0.26f}) S.ball({-0.07f, y, 0}, {0.065f, 0.028f, 0.065f}, 0, {206, 180, 122, 255}, 7);
      break;
    case CampProp::Totem: {
      S.spike({0, -0.2f, 0}, {0, 2.5f, 0}, 0.085f, 0.060f, 0, kWood, 7);
      for (int k = 0; k < 3; ++k) {  // skulls
        const float y = 1.15f + 0.55f * (float)k;
        S.ball({0.09f, y, 0}, {0.12f, 0.12f, 0.11f}, 0, kIvory, 8), S.box({0.14f, y - 0.13f, -0.055f}, {0.21f, y - 0.03f, 0.055f}, 0, kIvory);
        for (float z : {1.f, -1.f}) S.ball({0.185f, y + 0.012f, z * 0.045f}, {0.025f, 0.030f, 0.028f}, 0, kDark, 6);
      }
      for (float z : {1.f, -1.f}) S.spike({0, 2.35f, 0}, {-0.05f, 2.80f, z * 0.55f}, 0.05f, 0.006f, 0, kIvory, 6);
      S.sheet({-0.03f, 2.18f, 0.07f}, {-0.03f, 2.18f, 0.72f}, {-0.05f, 1.45f, 0.58f}, {-0.03f, 1.60f, 0.07f}, 0, {132, 34, 28, 255});
    } break;
    case CampProp::Hold: {  // a dwarf hall: stone front, turf roof, half in the ground
      const Color wall{132, 128, 122, 255}, turf{88, 104, 56, 255};
      const float R = 2.1f;
      std::vector<Ring> rs;
      S.box({-2.3f, -2.4f, -R}, {1.4f, 1.30f, R}, 0, wall);  // the cellar shows on a slope
      for (int k = 0; k < 6; ++k) {  // courses of the front
        const float y = -0.05f + 0.24f * (float)k;
        for (int i = -3; i < 3; ++i) {
          const float z0 = ((float)i + (k & 1 ? 0.5f : 0.f)) * 0.70f;
          if (std::fabs(z0 + 0.35f) < 0.85f || z0 + 0.68f > R + 0.1f || z0 < -R - 0.1f) continue;
          S.box({1.38f, y, z0 + 0.01f}, {1.47f + 0.02f * (float)((i + k) & 1), y + 0.225f, z0 + 0.68f}, 0, shade(wall, 0.86f + 0.07f * (float)((i * 3 + k * 5 + 30) % 4)));
        }
      }
      for (float z : {1.f, -1.f}) {
        S.sheet({1.75f, 1.18f, z * (R + 0.35f)}, {1.75f, 2.55f, 0}, {-2.5f, 2.55f, 0}, {-2.5f, 1.18f, z * (R + 0.35f)}, 0, turf);
        S.box({1.42f, -0.1f, z > 0 ? 0.52f : -0.74f}, {1.66f, 1.62f, z > 0 ? 0.74f : -0.52f}, 0, shade(wall, 0.72f));
        S.spike({1.80f, 1.12f, z * (R + 0.40f)}, {1.80f, 2.62f, 0}, 0.075f, 0.075f, 0, kWood, 5);
        for (float x : {1.40f, -2.30f}) {
          const Vector3 eave{x, 1.28f, z * R}, ridge{x, 2.46f, 0}, middle{x, 1.28f, 0};
          x * z > 0 ? S.sheet(eave, middle, ridge, ridge, 0, shade(wall, 0.9f)) : S.sheet(eave, ridge, middle, middle, 0, shade(wall, 0.9f));
        }
      }
      S.box({1.42f, 1.60f, -0.80f}, {1.70f, 1.84f, 0.80f}, 0, shade(wall, 0.66f));
      S.box({1.44f, -0.1f, -0.52f}, {1.54f, 1.60f, 0.52f}, 0, {92, 62, 38, 255});
      for (float y : {0.30f, 1.20f}) S.box({1.53f, y, -0.50f}, {1.565f, y + 0.09f, 0.50f}, 0, kIron);
      S.ball({1.58f, 0.78f, 0.34f}, {0.04f, 0.05f, 0.05f}, 0, kGold, 7);
      S.box({-1.5f, 2.2f, 0.55f}, {-0.9f, 3.15f, 1.15f}, 0, shade(wall, 0.8f));  // chimney
    } break;
    case CampProp::Anvil:
      S.loft({{{0, 0.f, 0.30f, 0.30f}, kWood, {0, 0, 1}}, {{0, 0.52f, 0.27f, 0.27f}, kWood, {0, 0, 1}}}, 0, 9);
      S.box({-0.12f, 0.52f, -0.10f}, {0.12f, 0.66f, 0.10f}, 0, shade(kIron, 0.6f)), S.box({-0.26f, 0.66f, -0.12f}, {0.24f, 0.82f, 0.12f}, 0, shade(kIron, 0.7f));
      S.spike({0.24f, 0.75f, 0}, {0.52f, 0.79f, 0}, 0.075f, 0.010f, 0, shade(kIron, 0.7f), 7);
      break;
    case CampProp::Stump:
      S.loft({{{0, -0.12f, 0.25f, 0.25f}, shade(kWood, 0.8f), {0, 0, 1}}, {{0, 0.30f, 0.21f, 0.21f}, kWood, {0, 0, 1}}, {{0, 0.36f, 0.20f, 0.20f}, {166, 132, 88, 255}, {0, 0, 1}}, {{0, 0.365f, 0.02f, 0.02f}, {176, 142, 96, 255}, {0, 0, 1}}}, 0, 9);
      break;
    case CampProp::Outcrop: case CampProp::OutcropGold: {  // white quartz, which breaks in slabs; with gold in the cracks
      const Color quartz{214, 208, 196, 255};
      static const float kLump[9][6] = {{0.0f, 0.55f, 0.0f, 0.85f, 1.30f, 0.75f}, {0.75f, 0.35f, 0.25f, 0.70f, 0.85f, 0.65f}, {-0.70f, 0.40f, 0.35f, 0.65f, 1.05f, 0.60f}, {0.15f, 0.30f, -0.80f, 0.75f, 0.90f, 0.55f}, {-0.35f, 0.25f, 0.95f, 0.60f, 0.60f, 0.55f},
                                        {-1.15f, 0.10f, -0.45f, 0.60f, 0.55f, 0.60f}, {1.25f, 0.05f, -0.40f, 0.60f, 0.50f, 0.65f}, {0.75f, 0.05f, 1.10f, 0.55f, 0.45f, 0.50f}, {-0.45f, 0.10f, -1.15f, 0.50f, 0.50f, 0.45f}};
      for (int k = 0; k < 9; ++k) {
        const float* q = kLump[k];
        S.ball({q[0], q[1], q[2]}, {q[3], q[4], q[5]}, 0, k == 5 || k == 8 ? rock : shade(quartz, 0.84f + 0.05f * (float)(k * 3 % 4)), 5 + k % 3);
        if (what == CampProp::Outcrop || k == 5 || k == 8) continue;
        for (int v = 0; v < (k < 4 ? 4 : 2); ++v) {  // veins that wander over the stone
          float turn = 1.7f * (float)v + 0.9f * (float)k, up = 1.05f;
          auto at = [&] { return Vector3{q[0] + 0.95f * q[3] * std::cos(up) * std::cos(turn), q[1] + 0.95f * q[4] * std::sin(up), q[2] + 0.95f * q[5] * std::cos(up) * std::sin(turn)}; };
          Vector3 last = at();
          for (int n = 0; n < 5; ++n) {
            turn += 0.22f * (float)((n * 7 + v * 5 + k) % 5 - 2), up -= 0.24f;
            const Vector3 next = at();
            const float w = 0.030f + 0.014f * (float)((n + v) % 3);
            S.spike(last, next, w, w * 0.8f, 0, n % 2 ? Color{238, 190, 70, 255} : Color{214, 160, 48, 255}, 5);
            last = next;
          }
        }
      }
      for (int k = 0; k < 14; ++k) {  // what has fallen off
        const float a = 1.7f * (float)k, r = 1.55f + 0.13f * (float)(k * 7 % 9), s = 0.10f + 0.035f * (float)(k * 5 % 4);
        S.ball({std::cos(a) * r, 0.02f, std::sin(a) * r}, {s * 1.2f, s * 0.8f, s}, 0, k % 3 ? shade(quartz, 0.85f) : rock, 5);
      }
    } break;
    case CampProp::OreHeap:  // about a metre and a half across
      for (int k = 0; k < 46; ++k) {
        const float u = (float)k / 45.f, a = 2.4f * (float)k, r = 0.80f * std::sqrt(u), s = 0.13f + 0.03f * (float)(k * 5 % 4);
        const Color c = k % 5 == 2 ? Color{222, 172, 62, 255} : k % 3 ? Color{188, 180, 166, 255} : rock;
        S.ball({std::cos(a) * r, 0.50f * (1.f - u) + 0.03f, std::sin(a) * r}, {s * 1.15f, s * 0.85f, s}, 0, shade(c, 0.88f + 0.05f * (float)(k % 4)), 5);
      }
      break;
    case CampProp::GoldBar: {  // 22 cm along x, narrower at the top
      const Color gold{255, 206, 74, 255};
      S.box({-0.110f, 0.f, -0.040f}, {0.110f, 0.026f, 0.040f}, 0, shade(gold, 0.88f));
      S.box({-0.098f, 0.026f, -0.030f}, {0.098f, 0.052f, 0.030f}, 0, gold);
    } break;
    case CampProp::Cart: {  // two wheels, the shafts ahead along x; the axle is at 0
      const Color plank{138, 104, 66, 255};
      for (float z : {-0.78f, 0.78f}) {
        for (int k = 0; k < 14; ++k) {
          const float a = 0.4488f * (float)k, b = a + 0.4488f;
          S.spike({std::cos(a) * 0.55f, 0.58f + std::sin(a) * 0.55f, z}, {std::cos(b) * 0.55f, 0.58f + std::sin(b) * 0.55f, z}, 0.045f, 0.045f, 0, shade(kWood, 0.8f), 5);
          if (k % 2 == 0) S.spike({0, 0.58f, z}, {std::cos(a) * 0.54f, 0.58f + std::sin(a) * 0.54f, z}, 0.028f, 0.022f, 0, kWood, 5);
        }
        S.spike({0, 0.58f, z - 0.10f}, {0, 0.58f, z + 0.10f}, 0.085f, 0.085f, 0, shade(kWood, 0.7f), 8);
      }
      S.spike({0, 0.58f, -0.80f}, {0, 0.58f, 0.80f}, 0.045f, 0.045f, 0, kIron, 6);
      for (int k = 0; k < 5; ++k) S.box({-1.05f, 0.70f, -0.62f + 0.25f * (float)k}, {1.05f, 0.75f, -0.385f + 0.25f * (float)k}, 0, shade(plank, 0.92f + 0.05f * (float)(k % 3)));
      for (float z : {-0.64f, 0.60f})
        for (int k = 0; k < 2; ++k) S.box({-1.08f, 0.80f + 0.20f * (float)k, z}, {1.08f, 0.96f + 0.20f * (float)k, z + 0.04f}, 0, shade(plank, 0.95f + 0.08f * (float)k));
      for (float x : {-1.08f, 1.04f}) S.box({x, 0.78f, -0.62f}, {x + 0.04f, 1.10f, 0.62f}, 0, shade(plank, 0.9f));
      for (float x : {-1.0f, 0.f, 1.0f})
        for (float z : {-0.66f, 0.66f}) S.spike({x, 0.66f, z}, {x, 1.24f, z}, 0.030f, 0.026f, 0, kWood, 5);
      for (float z : {-0.46f, 0.46f}) S.spike({0.95f, 0.70f, z}, {3.15f, 0.92f, z}, 0.040f, 0.030f, 0, kWood, 6);
      S.spike({3.05f, 0.93f, -0.50f}, {3.05f, 0.93f, 0.50f}, 0.045f, 0.045f, 0, shade(kWood, 0.8f), 6);
    } break;
    case CampProp::CartLoad:  // ore, in the cart
      for (int k = 0; k < 60; ++k) {
        const float x = -0.90f + 0.20f * (float)(k % 10), z = -0.45f + 0.18f * (float)(k / 10), up = 1.f - 0.55f * (x * x + 2.f * z * z), s = 0.13f + 0.025f * (float)(k * 7 % 4);
        const Color c = k % 6 == 2 ? Color{222, 172, 62, 255} : k % 3 ? Color{188, 180, 166, 255} : rock;
        S.ball({x, 0.82f + 0.30f * std::max(0.f, up), z}, {s, s * 0.85f, s}, 0, shade(c, 0.88f + 0.05f * (float)(k % 4)), 5);
      }
      break;
    case CampProp::CartSacks:  // food, tents and tools
      for (int k = 0; k < 7; ++k) {
        const float x = -0.72f + 0.48f * (float)(k % 4), z = k < 4 ? -0.28f : 0.28f;
        S.ball({x, 0.96f, z}, {0.28f, 0.23f, 0.26f}, 0, k % 3 ? Color{186, 162, 118, 255} : Color{168, 128, 84, 255}, 8);
        S.ball({x, 1.18f, z}, {0.07f, 0.08f, 0.07f}, 0, {150, 126, 88, 255}, 6);
      }
      S.spike({-1.0f, 1.24f, 0.05f}, {1.15f, 1.24f, 0.05f}, 0.11f, 0.11f, 0, {196, 180, 146, 255}, 8);
      break;
    case CampProp::Plough: {  // whoever holds it is at 0, and the yoke lies on the necks of two oxen ahead along x
      const Color ash{150, 116, 74, 255};
      for (float z : {-1.f, 1.f}) S.spike({1.45f, 0.14f, 0.05f * z}, {0.48f, 0.94f, 0.25f * z}, 0.034f, 0.024f, 0, ash, 6);  // the stilts
      S.spike({0.95f, 0.56f, -0.15f}, {0.95f, 0.56f, 0.15f}, 0.018f, 0.018f, 0, ash, 5);
      S.spike({1.05f, 0.08f, 0}, {1.95f, 0.06f, 0}, 0.065f, 0.055f, 0, shade(kWood, 0.8f), 6);    // the sole
      S.spike({1.90f, 0.07f, 0}, {2.28f, -0.04f, 0}, 0.085f, 0.012f, 0, shade(kIron, 0.8f), 6);  // the share
      S.spike({1.35f, 0.12f, 0.06f}, {1.95f, 0.30f, 0.20f}, 0.030f, 0.090f, 0, shade(kWood, 0.9f), 6);  // turns the sod over
      S.spike({1.30f, 0.20f, 0}, {1.75f, 0.58f, 0}, 0.050f, 0.050f, 0, ash, 6);
      S.spike({1.65f, 0.56f, 0}, {4.30f, 1.16f, 0}, 0.055f, 0.040f, 0, ash, 7);                    // the beam
      S.spike({2.12f, 0.66f, 0}, {2.26f, 0.00f, 0}, 0.026f, 0.018f, 0, kIron, 5);                // the coulter
      S.spike({4.30f, 1.24f, -0.98f}, {4.30f, 1.24f, 0.98f}, 0.060f, 0.060f, 0, kWood, 7);        // the yoke
      for (float z : {-0.80f, -0.34f, 0.34f, 0.80f}) S.spike({4.30f, 1.24f, z}, {4.34f, 0.74f, z * 0.92f + (z > 0 ? 0.045f : -0.045f)}, 0.020f, 0.016f, 0, ash, 5);
    } break;
    case CampProp::Boat: buildBoat(S, false, false); break;
    case CampProp::BoatSailing: buildBoat(S, true, false); break;
    case CampProp::BoatKeelUp: buildBoat(S, false, true); break;
    case CampProp::Ship: buildShip(S, false); break;
    case CampProp::ShipSailing: buildShip(S, true); break;
    case CampProp::Cargo: {  // casks, sacks of pepper, and chests of silk, on a patch of 5 x 3 metres
      auto cask = [&](float x, float z) {
        const Color stave{132, 92, 54, 255};
        S.loft({{{x, 0.f, 0.27f, 0.27f}, stave, {0, 0, 1}}, {{x, 0.42f, 0.34f, 0.34f}, shade(stave, 1.1f), {0, 0, 1}}, {{x, 0.84f, 0.27f, 0.27f}, stave, {0, 0, 1}}, {{x, 0.845f, 0.02f, 0.02f}, shade(stave, 0.8f), {0, 0, 1}}}, z, 10);
        for (float y : {0.16f, 0.66f}) S.loft({{{x, y, 0.315f, 0.315f}, kIron, {0, 0, 1}}, {{x, y + 0.05f, 0.322f, 0.322f}, kIron, {0, 0, 1}}}, z, 10);
      };
      for (int k = 0; k < 4; ++k) cask(-2.0f + 0.72f * (float)k, -1.0f + 0.10f * (float)(k & 1));
      for (int k = 0; k < 7; ++k) {
        const float x = -1.9f + 0.62f * (float)(k % 4), z = 0.35f + 0.55f * (float)(k / 4), y = 0.24f;
        S.ball({x, y, z}, {0.34f, 0.27f, 0.27f}, 0, k % 3 ? Color{186, 162, 118, 255} : Color{168, 128, 84, 255}, 8);
        S.ball({x, y + 0.27f, z}, {0.08f, 0.09f, 0.08f}, 0, {150, 126, 88, 255}, 6);
      }
      for (int k = 0; k < 3; ++k) {
        const float x = 1.15f + (k == 1 ? 0.95f : 0.05f * (float)k), z = k == 2 ? 0.75f : -0.75f;
        S.box({x, 0.f, z - 0.30f}, {x + 0.85f, 0.50f, z + 0.30f}, 0, k == 1 ? Color{112, 52, 40, 255} : Color{104, 74, 46, 255});
        for (float b : {0.12f, 0.68f}) S.box({x + b, -0.005f, z - 0.31f}, {x + b + 0.05f, 0.51f, z + 0.31f}, 0, kIron);
        S.box({x + 0.38f, 0.30f, z + 0.29f}, {x + 0.48f, 0.42f, z + 0.325f}, 0, kGold);
      }
    } break;
    case CampProp::Floats:  // the corks of a drift net, from the boat along -x
      for (int k = 0; k < 22; ++k) {
        const float x = -3.6f - 1.1f * (float)k, z = 0.9f * std::sin((float)k * 0.42f);
        S.ball({x, 0.02f, z}, {0.13f, 0.09f, 0.13f}, 0, k == 21 ? Color{176, 62, 44, 255} : Color{186, 156, 108, 255}, 6);
        if (k) S.spike({x + 1.1f, 0.03f, 0.9f * std::sin((float)(k - 1) * 0.42f)}, {x, 0.03f, z}, 0.014f, 0.014f, 0, {140, 122, 86, 255}, 4);
      }
      break;
    case CampProp::NetRack: {  // nets hung up to dry and to be mended, along z
      const Color net{128, 112, 80, 255};
      for (int k = -2; k <= 2; ++k) S.spike({0, -0.5f, 1.5f * (float)k}, {0.03f, 1.75f, 1.5f * (float)k}, 0.05f, 0.04f, 0, kWood, 6);
      S.spike({0.02f, 1.68f, -3.3f}, {0.02f, 1.68f, 3.3f}, 0.035f, 0.035f, 0, kWood, 5);
      for (int k = 0; k < 11; ++k) {  // folds, with gaps between them, of cords
        const float z = -3.05f + 0.55f * (float)k, low = 0.30f + 0.22f * (float)((k * 5) % 4) / 3.f, out = 0.10f + 0.10f * (float)(k & 1);
        for (int c = 0; c < 5; ++c) S.spike({0.02f, 1.68f, z + 0.10f * (float)c}, {out, low, z + 0.10f * (float)c + 0.05f}, 0.009f, 0.007f, 0, shade(net, 0.9f + 0.05f * (float)c), 3);
        for (int r = 0; r < 6; ++r) {
          const float t = 0.12f + 0.16f * (float)r, y = 1.68f + (low - 1.68f) * t;
          S.spike({0.02f + out * t, y, z}, {0.02f + out * t, y - 0.03f, z + 0.46f}, 0.007f, 0.007f, 0, net, 3);
        }
        S.ball({out, low, z + 0.22f}, {0.05f, 0.04f, 0.05f}, 0, {168, 140, 96, 255}, 5);  // a float
      }
    } break;
    case CampProp::FishRack: {  // split cod drying in the wind
      for (float x : {-0.55f, 0.55f})
        for (int k = -1; k <= 1; ++k) S.spike({x, -0.4f, 1.7f * (float)k}, {x * 0.75f, 2.0f, 1.7f * (float)k}, 0.05f, 0.04f, 0, kWood, 6);
      for (float y : {1.25f, 1.85f})
        for (float x : {-0.45f, 0.45f}) {
          S.spike({x, y, -2.0f}, {x, y, 2.0f}, 0.028f, 0.028f, 0, kWood, 5);
          for (int k = 0; k < 9; ++k) {
            const float z = -1.80f + 0.44f * (float)k;
            S.loft({{{x, y - 0.46f, 0.008f, 0.03f}, {150, 148, 138, 255}, {0, 0, 1}}, {{x, y - 0.26f, 0.018f, 0.085f}, {204, 192, 160, 255}, {0, 0, 1}}, {{x, y - 0.02f, 0.010f, 0.035f}, {184, 172, 142, 255}, {0, 0, 1}}}, z, 6);
          }
        }
    } break;
    case CampProp::Weir: {  // from the bank along x: stakes and wattle, and baskets where it lets the water through
      const Color wattle{120, 98, 68, 255};
      auto line = [](int k) { return Vector3{0.6f + 0.95f * (float)k, 0, k % 8 < 4 ? 0.55f * (float)(k % 8) : 0.55f * (float)(8 - k % 8)}; };
      for (int k = 0; k <= 24; ++k) {
        const Vector3 p = line(k);
        S.spike({p.x, -2.2f, p.z}, {p.x + 0.03f, 0.75f + 0.12f * (float)(k * 7 % 3), p.z}, 0.055f, 0.045f, 0, shade(kWood, 0.8f), 5);
        if (k == 24 || k % 8 == 3) continue;
        for (int r = 0; r < 9; ++r) {
          const float y = -0.42f + 0.115f * (float)r, bulge = (r + k) & 1 ? 0.05f : -0.05f;
          S.spike({p.x, y, p.z + bulge}, {line(k + 1).x, y + 0.02f, line(k + 1).z + bulge}, 0.062f, 0.062f, 0, shade(wattle, 0.85f + 0.08f * (float)(r % 3)), 4);
        }
      }
      for (int k = 3; k < 24; k += 8) {
        const Vector3 p = line(k);
        S.loft({{{p.x + 0.12f, 0.05f, 0.34f, 0.34f}, wattle, {0, 0, 1}}, {{p.x + 0.50f, 0.03f, 0.26f, 0.26f}, wattle, {0, 0, 1}}, {{p.x + 0.86f, 0.0f, 0.34f, 0.34f}, wattle, {0, 0, 1}}}, p.z + 0.3f, 8);
      }
    } break;
    default:  // a standing stone
      S.loft({{{0, -0.4f, 0.42f, 0.30f}, shade(rock, 0.8f), {0, 0, 1}}, {{0.02f, 0.5f, 0.40f, 0.28f}, rock, {0, 0, 1}}, {{0.05f, 1.5f, 0.32f, 0.22f}, rock, {0, 0, 1}}, {{0.08f, 2.05f, 0.18f, 0.13f}, {118, 128, 92, 255}, {0, 0, 1}}, {{0.09f, 2.12f, 0.02f, 0.02f}, {112, 128, 82, 255}, {0, 0, 1}}}, 0, 7);
      break;
  }
}

// As for the animals, but eyes glow in their own colour.
const char* kCreatureFS =
    "uniform float uTint;\n"
    "void main(){\n"
    "  vec3 n = normalize(vNormal);\n"
    "  if (vColor.a < 0.9) {\n"
    "    vec3 col = vColor.rgb * lightOn(n, vRel);\n"
    "    if (vColor.a < 0.5) col = mix(col, vColor.rgb * 1.5, 0.25 + uNight * 0.7);\n"
    "    finalColor = vec4(finish(col, vRel), 1.0);\n"
    "    return;\n"
    "  }\n"
    "  float grain = texture(texture0, vUv).r;\n"
    "  vec3 col = vColor.rgb * uTint * (0.74 + 0.52 * grain);\n"
    "  finalColor = vec4(finish(col * lightOn(n, vRel), vRel), 1.0);\n"
    "}\n";

float turnTowards(float from, float to, float k) { return from + std::remainder(to - from, 2.f * PI) * std::clamp(k, 0.f, 1.f); }

}  // namespace

float CreatureRenderer::scaleOf(uint8_t race, uint32_t seed) {
  static const float kScale[RC_COUNT] = {0.68f, 1.12f, 0.76f, 1.16f, 1.02f, 1.f, 2.45f};
  return kScale[race] * (0.95f + 0.10f * (float)(hash64(seed + 3) & 255) / 255.f);
}

bool CreatureRenderer::init(std::string* err) {
  if (!lit_.load(kBeastVS, kCreatureFS) || !depth_.load(kBeastVS, "")) {
    if (err) *err = "creature shader failed";
    return false;
  }
  bonesLoc_[0] = lit_.loc("uBones"), bonesLoc_[1] = depth_.loc("uBones"), tintLoc_ = lit_.loc("uTint");
  tex_ = strokesTexture();
  mat_ = LoadMaterialDefault();
  mat_.maps[MATERIAL_MAP_DIFFUSE].texture = tex_;
  static void (*const kBuild[RC_COUNT])(Shape&, int) = {buildGoblin, buildOrc, buildDwarf, buildWerewolf, buildVampire, nullptr, buildTreant};
  for (int r = 0; r < RC_COUNT; ++r)
    for (int l = 0; l < kLooks && kBuild[r]; ++l) {
      Shape s;
      s.grain = r == RC_treant ? 2.6f : 1.4f;
      kBuild[r](s, l);
      meshes_[r][l] = s.toMesh();
    }
  for (int p = 0; p < (int)CampProp::COUNT; ++p) {
    Shape s;
    buildProp(s, (CampProp)p);
    props_[p] = s.toMesh();
  }
  return true;
}

void CreatureRenderer::unload() {
  auto drop = [](Mesh& m) {
    if (m.vaoId || m.vertices) UnloadMesh(m);
    m = {};
  };
  for (auto& r : meshes_)
    for (Mesh& m : r) drop(m);
  for (Mesh& m : props_) drop(m);
  if (tex_.id) UnloadTexture(tex_);
  tex_ = {};
  if (mat_.maps) MemFree(mat_.maps);
  mat_ = {};
  lit_.unload();
  depth_.unload();
}

void CreatureRenderer::begin(const Vector3& cam, const Vector3& forward, float time, float dt) {
  cam_ = cam, fwd_ = forward, time_ = time, dt_ = dt;
  queue_.clear();
  for (auto it = memory_.begin(); it != memory_.end();) {
    if (!it->second.seen) it = memory_.erase(it);
    else it->second.seen = false, ++it;
  }
}

bool CreatureRenderer::add(const Creature& c, Vector3* grip) {
  const Vector3 at = Vector3Subtract(c.pos, cam_);
  const float d = std::sqrt(at.x * at.x + at.z * at.z);
  if (d > radius || c.race >= RC_COUNT || !meshes_[c.race][0].vertexCount) return false;
  const float scale = scaleOf(c.race, c.seed);
  Memory& m = memory_[c.id];
  const float step = std::hypot(c.pos.x - m.x, c.pos.z - m.z);
  const bool jumped = m.fresh || step > 4.f;
  if (m.fresh) m.yaw = c.yaw;
  if (dt_ > 0.f) m.speed += ((jumped ? 0.f : std::min(step / dt_, 9.f)) - m.speed) * std::min(1.f, dt_ * 12.f);
  m.x = c.pos.x, m.z = c.pos.z;
  const float pace = m.speed / scale;  // as a man of the island would see it
  const bool walks = m.speed > 0.2f && c.down <= 0.f;
  if (walks && !jumped) m.stride = std::fmod(m.stride + strideAdvance(step / scale, std::max(1.f, pace)), 2.f * PI);
  m.yaw = turnTowards(m.yaw, c.yaw, dt_ * 10.f);

  FigureMotion mo;
  mo.act = walks ? FigureAct::Walk : (c.down > 0.f ? FigureAct::Lie : c.act);
  mo.time = (time_ + (float)(c.seed % 997) * 0.77f) * (c.race == RC_treant ? 0.4f : 1.f);
  mo.stride = m.stride;
  mo.speed = std::max(1.2f, std::min(pace, 7.f));
  FigurePose want = poseFor(mo);
  auto& j = want.j;
  if (c.down <= 0.f) {
    if (c.sitting && !walks)
      for (int s = 0; s < 2; ++s) {
        const int t = s ? FB_thighL : FB_thighR;
        j[t] = {1.42f, 0.22f, 0.f}, j[t + 1].swing = -1.35f, j[t + 2].swing = 0.f;
      }
    if (c.race == RC_werewolf) {  // stooped, the arms hanging in front
      const float low = walks ? 0.25f : 0.38f;
      j[FB_pelvis].swing += low * 0.5f, j[FB_chest].swing += low, j[FB_head].swing -= low * 1.35f;
      for (int s = 0; s < 2; ++s) {
        const int t = s ? FB_thighL : FB_thighR, a = s ? FB_armL : FB_armR;
        j[t].swing += 0.30f, j[t + 1].swing -= 0.55f, j[t + 2].swing += 0.20f;
        j[a].swing += 0.35f, j[a].side += 0.18f, j[a + 1].swing += 0.35f;
      }
    } else if (c.race == RC_goblin) {
      j[FB_chest].swing += 0.18f, j[FB_head].swing -= 0.18f;
      for (int s = 0; s < 2 && !c.sitting; ++s) j[s ? FB_thighL : FB_thighR].swing += 0.18f, j[(s ? FB_thighL : FB_thighR) + 1].swing -= 0.32f, j[(s ? FB_thighL : FB_thighR) + 2].swing += 0.14f;
    } else if (c.race == RC_dwarf || c.race == RC_orc) {
      for (int s = 0; s < 2; ++s) j[s ? FB_armL : FB_armR].side += 0.16f;
    }
  }
  if (m.fresh) m.pose = want;
  else m.pose.blendTo(want, dt_ * (walks ? 18.f : 9.f));
  m.fresh = false, m.seen = true;

  Queued q;
  FigurePose pose = m.pose;
  if (c.fighting && c.down <= 0.f) poseSwordArm(pose, c.hand, c.turn, !walks);
  figureBones(pose, q.bones);
  q.mesh = &meshes_[c.race][c.race == RC_dwarf ? (c.chief ? 2 : (c.woman ? 1 : 0)) : (c.race == RC_treant || c.race == RC_werewolf || c.race == RC_vampire ? (int)(hash64(c.seed) % 3) : (c.chief ? 2 : (int)(hash64(c.seed) & 1)))];
  q.distance = d;
  q.visible = d < 8.f || at.x * fwd_.x + at.z * fwd_.z > -4.f;
  q.tint = 0.90f + 0.20f * (float)(hash64(c.seed + 1) & 255) / 255.f;
  Matrix place = MatrixScale(scale, scale, scale);
  if (c.down > 0.f) place = MatrixMultiply(MatrixMultiply(place, MatrixRotateZ(c.down * PI * 0.5f)), MatrixTranslate(0, c.down * 0.16f * scale, 0));
  place = MatrixMultiply(MatrixMultiply(place, MatrixRotateY(-m.yaw)), MatrixTranslate(at.x, at.y, at.z));
  for (Matrix& b : q.bones) b = MatrixMultiply(b, place);
  queue_.push_back(q);
  if (grip) *grip = Vector3Add(Vector3Transform({0.f, 0.845f, 0.2f}, q.bones[FB_handR]), cam_);
  return q.visible;
}

void CreatureRenderer::prop(CampProp what, const Vector3& pos, float yaw, float scale, float reach) {
  const Vector3 at = Vector3Subtract(pos, cam_);
  const float d = std::sqrt(at.x * at.x + at.z * at.z);
  if (d > std::max(radius, reach)) return;
  Queued q;
  q.mesh = &props_[(int)what];
  q.boneCount = 1;
  q.distance = d;
  q.visible = d < 8.f || at.x * fwd_.x + at.z * fwd_.z > -4.f;
  q.bones[0] = MatrixMultiply(MatrixMultiply(MatrixScale(scale, scale, scale), MatrixRotateY(-yaw)), MatrixTranslate(at.x, at.y, at.z));
  queue_.push_back(q);
}

void CreatureRenderer::span(CampProp what, const Vector3& from, const Vector3& to) {
  const Vector3 at = Vector3Subtract(from, cam_), d = Vector3Subtract(to, from);
  const float away = std::sqrt(at.x * at.x + at.z * at.z), len = Vector3Length(d);
  if (away > radius || len < 1e-3f) return;
  const Vector3 x = Vector3Scale(d, 1.f / len), z = Vector3Normalize(Vector3CrossProduct(x, std::fabs(x.y) > 0.98f ? Vector3{1, 0, 0} : Vector3{0, 1, 0})), y = Vector3CrossProduct(z, x);
  Queued q;
  q.mesh = &props_[(int)what];
  q.boneCount = 1;
  q.distance = away;
  q.visible = away < 8.f || at.x * fwd_.x + at.z * fwd_.z > -4.f;
  Matrix m = MatrixIdentity();
  m.m0 = d.x, m.m1 = d.y, m.m2 = d.z, m.m4 = y.x, m.m5 = y.y, m.m6 = y.z, m.m8 = z.x, m.m9 = z.y, m.m10 = z.z, m.m12 = at.x, m.m13 = at.y, m.m14 = at.z;
  q.bones[0] = m;
  queue_.push_back(q);
}

void CreatureRenderer::drawList(LitShader& sh, bool shadow) {
  mat_.shader = sh.sh;
  for (const Queued& q : queue_) {
    if (!shadow && !q.visible) continue;
    rlEnableShader(sh.sh.id);  // DrawMesh leaves no shader bound
    rlSetUniformMatrices(bonesLoc_[shadow ? 1 : 0], q.bones, q.boneCount);
    if (!shadow) rlSetUniform(tintLoc_, &q.tint, SHADER_UNIFORM_FLOAT, 1);
    DrawMesh(*q.mesh, mat_, MatrixIdentity());
  }
}

void CreatureRenderer::drawShadow(const SceneLight& s, int cascade) {
  if (queue_.empty()) return;
  depth_.use(s, cascade);
  drawList(depth_, true);
}

void CreatureRenderer::draw(const SceneLight& s) {
  if (queue_.empty()) return;
  lit_.use(s);
  drawList(lit_, false);
}
