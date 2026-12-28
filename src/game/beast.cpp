#include "game/beast.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "raymath.h"
#include "rlgl.h"

using namespace wild;

namespace {

// ---------------------------------------------------------------- what an animal is made of

struct Ring { float x, y, up, side; };  // a cross-section: centre, half its height and half its width
struct Leg {
  Ring top, bulge, joint, ankle;  // shoulder or hip, thigh, knee or hock, above the foot
  float z;                        // from the middle
  float foot;                     // length of the hoof or paw
};
struct Coat { Color back, belly, legs, face, dark; };  // dark: nose, hooves, claws

struct Build {
  std::vector<Ring> body, neck, head;  // from rump to chest, chest to skull, skull to nose
  Leg fore, hind;
  std::vector<Ring> tail;
  float earLen, earWide, earSpread;
  Vector2 ear, eye;       // x, y
  float eyeSide, eyeSize;
  Coat coat;
  bool hoofed;
  bool eyeshine;          // eyes glow in the dark
};

Build buildOf(Species s, bool male) {
  Build b;
  b.eyeshine = false;
  switch (s) {
    case SP_deer:
      b.body = {{-0.74f, 1.00f, 0.05f, 0.05f}, {-0.70f, 0.98f, 0.17f, 0.12f}, {-0.52f, 0.96f, 0.23f, 0.18f}, {-0.22f, 0.93f, 0.225f, 0.185f},
                {0.08f, 0.91f, 0.245f, 0.185f}, {0.34f, 0.93f, 0.265f, 0.175f}, {0.52f, 0.97f, 0.235f, 0.14f}, {0.63f, 1.01f, 0.13f, 0.08f}};
      b.neck = {{0.40f, 1.00f, 0.21f, 0.13f}, {0.54f, 1.16f, 0.155f, 0.095f}, {0.65f, 1.33f, 0.115f, 0.075f}, {0.74f, 1.51f, 0.09f, 0.065f}};
      b.head = {{0.68f, 1.545f, 0.05f, 0.045f}, {0.75f, 1.55f, 0.088f, 0.072f}, {0.85f, 1.52f, 0.080f, 0.062f}, {0.97f, 1.465f, 0.054f, 0.042f},
                {1.06f, 1.425f, 0.043f, 0.038f}, {1.10f, 1.41f, 0.018f, 0.018f}};
      b.fore = {{0.36f, 0.92f, 0.15f, 0.07f}, {0.36f, 0.72f, 0.075f, 0.048f}, {0.38f, 0.46f, 0.038f, 0.032f}, {0.375f, 0.10f, 0.024f, 0.022f}, 0.105f, 0.085f};
      b.hind = {{-0.50f, 0.96f, 0.19f, 0.09f}, {-0.45f, 0.72f, 0.125f, 0.065f}, {-0.62f, 0.47f, 0.042f, 0.032f}, {-0.575f, 0.10f, 0.026f, 0.023f}, 0.105f, 0.085f};
      b.tail = {{-0.71f, 1.06f, 0.035f, 0.04f}, {-0.78f, 0.98f, 0.035f, 0.045f}, {-0.80f, 0.88f, 0.012f, 0.015f}};
      b.ear = {0.71f, 1.60f}, b.earLen = 0.17f, b.earWide = 0.045f, b.earSpread = 1.1f;
      b.eye = {0.835f, 1.55f}, b.eyeSide = 0.058f, b.eyeSize = 0.017f;
      b.coat = {{142, 92, 54, 255}, {198, 168, 130, 255}, {112, 78, 52, 255}, {130, 90, 60, 255}, {38, 30, 28, 255}};
      if (male) b.neck[1].up = 0.185f, b.neck[2].up = 0.15f, b.neck[1].side = 0.12f, b.neck[2].side = 0.10f;  // a stag's mane
      b.hoofed = true;
      break;
    case SP_hare:
      b.body = {{-0.24f, 0.13f, 0.02f, 0.02f}, {-0.225f, 0.14f, 0.07f, 0.055f}, {-0.15f, 0.165f, 0.098f, 0.078f}, {-0.05f, 0.175f, 0.090f, 0.072f},
                {0.06f, 0.165f, 0.074f, 0.058f}, {0.13f, 0.170f, 0.062f, 0.048f}, {0.17f, 0.18f, 0.035f, 0.03f}};
      b.neck = {{0.10f, 0.18f, 0.056f, 0.044f}, {0.145f, 0.215f, 0.046f, 0.038f}, {0.18f, 0.25f, 0.040f, 0.036f}};
      b.head = {{0.155f, 0.262f, 0.024f, 0.02f}, {0.185f, 0.27f, 0.043f, 0.037f}, {0.225f, 0.264f, 0.040f, 0.034f}, {0.262f, 0.25f, 0.027f, 0.024f}, {0.28f, 0.245f, 0.010f, 0.010f}};
      b.fore = {{0.10f, 0.16f, 0.036f, 0.022f}, {0.105f, 0.11f, 0.020f, 0.016f}, {0.105f, 0.07f, 0.014f, 0.012f}, {0.11f, 0.018f, 0.012f, 0.011f}, 0.030f, 0.035f};
      b.hind = {{-0.13f, 0.15f, 0.075f, 0.034f}, {-0.09f, 0.10f, 0.050f, 0.028f}, {-0.19f, 0.06f, 0.020f, 0.015f}, {-0.16f, 0.018f, 0.015f, 0.014f}, 0.052f, 0.09f};
      b.tail = {{-0.23f, 0.17f, 0.020f, 0.02f}, {-0.255f, 0.19f, 0.028f, 0.028f}, {-0.27f, 0.215f, 0.010f, 0.01f}};
      b.ear = {0.172f, 0.30f}, b.earLen = 0.135f, b.earWide = 0.021f, b.earSpread = 0.35f;
      b.eye = {0.222f, 0.277f}, b.eyeSide = 0.032f, b.eyeSize = 0.0095f;
      b.coat = {{146, 116, 80, 255}, {214, 200, 176, 255}, {156, 128, 92, 255}, {150, 120, 84, 255}, {44, 34, 30, 255}};
      b.hoofed = false;
      break;
    case SP_fox:
      b.body = {{-0.33f, 0.345f, 0.025f, 0.025f}, {-0.31f, 0.34f, 0.075f, 0.058f}, {-0.20f, 0.335f, 0.088f, 0.070f}, {-0.05f, 0.325f, 0.082f, 0.068f},
                {0.10f, 0.32f, 0.096f, 0.074f}, {0.22f, 0.33f, 0.092f, 0.066f}, {0.28f, 0.345f, 0.05f, 0.04f}};
      b.neck = {{0.17f, 0.35f, 0.082f, 0.060f}, {0.25f, 0.41f, 0.068f, 0.056f}, {0.31f, 0.465f, 0.055f, 0.052f}};
      b.head = {{0.275f, 0.485f, 0.03f, 0.03f}, {0.315f, 0.49f, 0.056f, 0.060f}, {0.365f, 0.478f, 0.048f, 0.050f}, {0.415f, 0.455f, 0.025f, 0.024f}, {0.475f, 0.442f, 0.017f, 0.016f}, {0.49f, 0.44f, 0.007f, 0.007f}};
      b.fore = {{0.17f, 0.33f, 0.060f, 0.030f}, {0.17f, 0.25f, 0.032f, 0.022f}, {0.165f, 0.16f, 0.018f, 0.016f}, {0.17f, 0.035f, 0.015f, 0.014f}, 0.045f, 0.055f};
      b.hind = {{-0.22f, 0.33f, 0.080f, 0.036f}, {-0.19f, 0.25f, 0.052f, 0.027f}, {-0.28f, 0.155f, 0.019f, 0.015f}, {-0.255f, 0.035f, 0.015f, 0.014f}, 0.045f, 0.055f};
      b.tail = {{-0.31f, 0.37f, 0.022f, 0.022f}, {-0.42f, 0.33f, 0.048f, 0.046f}, {-0.56f, 0.27f, 0.060f, 0.056f}, {-0.67f, 0.225f, 0.042f, 0.040f}, {-0.74f, 0.20f, 0.008f, 0.008f}};
      b.ear = {0.305f, 0.525f}, b.earLen = 0.085f, b.earWide = 0.030f, b.earSpread = 0.45f;
      b.eye = {0.378f, 0.49f}, b.eyeSide = 0.036f, b.eyeSize = 0.0095f;
      b.coat = {{188, 92, 40, 255}, {226, 214, 196, 255}, {58, 42, 36, 255}, {192, 100, 48, 255}, {30, 24, 24, 255}};
      b.hoofed = false, b.eyeshine = true;
      break;
    case SP_boar:
      b.body = {{-0.62f, 0.64f, 0.05f, 0.05f}, {-0.58f, 0.62f, 0.18f, 0.12f}, {-0.40f, 0.61f, 0.245f, 0.18f}, {-0.12f, 0.62f, 0.27f, 0.205f},
                {0.14f, 0.65f, 0.30f, 0.21f}, {0.34f, 0.67f, 0.295f, 0.185f}, {0.48f, 0.65f, 0.22f, 0.14f}, {0.54f, 0.64f, 0.12f, 0.09f}};
      b.neck = {{0.30f, 0.68f, 0.27f, 0.17f}, {0.44f, 0.65f, 0.235f, 0.15f}, {0.56f, 0.62f, 0.20f, 0.13f}};
      b.head = {{0.48f, 0.63f, 0.12f, 0.09f}, {0.56f, 0.62f, 0.185f, 0.125f}, {0.68f, 0.56f, 0.145f, 0.10f}, {0.82f, 0.48f, 0.088f, 0.064f}, {0.95f, 0.415f, 0.060f, 0.052f}, {0.985f, 0.40f, 0.056f, 0.052f}, {0.99f, 0.398f, 0.01f, 0.01f}};
      b.fore = {{0.28f, 0.60f, 0.155f, 0.075f}, {0.28f, 0.42f, 0.080f, 0.052f}, {0.285f, 0.26f, 0.045f, 0.038f}, {0.285f, 0.075f, 0.030f, 0.028f}, 0.115f, 0.075f};
      b.hind = {{-0.42f, 0.60f, 0.175f, 0.085f}, {-0.38f, 0.42f, 0.105f, 0.060f}, {-0.485f, 0.27f, 0.045f, 0.036f}, {-0.455f, 0.075f, 0.030f, 0.028f}, 0.115f, 0.075f};
      b.tail = {{-0.60f, 0.74f, 0.018f, 0.018f}, {-0.66f, 0.64f, 0.013f, 0.013f}, {-0.67f, 0.50f, 0.020f, 0.02f}, {-0.67f, 0.44f, 0.006f, 0.006f}};
      b.ear = {0.55f, 0.775f}, b.earLen = 0.13f, b.earWide = 0.045f, b.earSpread = 0.55f;
      b.eye = {0.715f, 0.605f}, b.eyeSide = 0.080f, b.eyeSize = 0.013f;
      b.coat = {{112, 90, 72, 255}, {126, 106, 88, 255}, {66, 54, 46, 255}, {118, 98, 80, 255}, {48, 38, 34, 255}};
      b.hoofed = true;
      break;
    case SP_wolf:
      b.body = {{-0.57f, 0.70f, 0.05f, 0.04f}, {-0.54f, 0.69f, 0.135f, 0.095f}, {-0.38f, 0.68f, 0.165f, 0.125f}, {-0.12f, 0.66f, 0.175f, 0.135f},
                {0.14f, 0.65f, 0.195f, 0.14f}, {0.34f, 0.665f, 0.195f, 0.125f}, {0.46f, 0.69f, 0.12f, 0.085f}};
      b.neck = {{0.26f, 0.70f, 0.185f, 0.125f}, {0.40f, 0.78f, 0.160f, 0.125f}, {0.53f, 0.865f, 0.120f, 0.105f}};
      b.head = {{0.47f, 0.885f, 0.06f, 0.055f}, {0.535f, 0.895f, 0.103f, 0.098f}, {0.62f, 0.875f, 0.086f, 0.080f}, {0.69f, 0.84f, 0.054f, 0.046f}, {0.80f, 0.815f, 0.042f, 0.036f}, {0.835f, 0.81f, 0.018f, 0.018f}};
      b.fore = {{0.29f, 0.66f, 0.125f, 0.055f}, {0.29f, 0.50f, 0.060f, 0.040f}, {0.28f, 0.33f, 0.034f, 0.029f}, {0.29f, 0.065f, 0.027f, 0.025f}, 0.085f, 0.105f};
      b.hind = {{-0.40f, 0.67f, 0.150f, 0.065f}, {-0.35f, 0.50f, 0.095f, 0.050f}, {-0.51f, 0.31f, 0.035f, 0.028f}, {-0.46f, 0.065f, 0.028f, 0.025f}, 0.085f, 0.105f};
      b.tail = {{-0.54f, 0.74f, 0.035f, 0.035f}, {-0.64f, 0.64f, 0.058f, 0.055f}, {-0.70f, 0.50f, 0.062f, 0.058f}, {-0.72f, 0.36f, 0.040f, 0.038f}, {-0.72f, 0.28f, 0.008f, 0.008f}};
      b.ear = {0.515f, 0.965f}, b.earLen = 0.115f, b.earWide = 0.042f, b.earSpread = 0.35f;
      b.eye = {0.655f, 0.892f}, b.eyeSide = 0.054f, b.eyeSize = 0.013f;
      b.coat = {{138, 131, 122, 255}, {206, 198, 184, 255}, {174, 162, 144, 255}, {158, 148, 136, 255}, {40, 36, 36, 255}};
      b.hoofed = false, b.eyeshine = true;
      break;
    default:  // bear
      b.body = {{-0.92f, 0.80f, 0.08f, 0.08f}, {-0.87f, 0.78f, 0.26f, 0.21f}, {-0.64f, 0.79f, 0.36f, 0.30f}, {-0.25f, 0.78f, 0.36f, 0.325f},
                {0.12f, 0.80f, 0.37f, 0.32f}, {0.42f, 0.86f, 0.40f, 0.285f}, {0.64f, 0.84f, 0.30f, 0.22f}, {0.74f, 0.83f, 0.16f, 0.13f}};
      b.neck = {{0.42f, 0.90f, 0.34f, 0.26f}, {0.62f, 0.92f, 0.28f, 0.215f}, {0.82f, 0.95f, 0.215f, 0.185f}};
      b.head = {{0.72f, 0.97f, 0.13f, 0.12f}, {0.82f, 0.98f, 0.185f, 0.180f}, {0.94f, 0.955f, 0.155f, 0.150f}, {1.04f, 0.90f, 0.095f, 0.080f}, {1.17f, 0.865f, 0.072f, 0.064f}, {1.215f, 0.86f, 0.03f, 0.03f}};
      b.fore = {{0.44f, 0.78f, 0.23f, 0.12f}, {0.44f, 0.56f, 0.140f, 0.100f}, {0.44f, 0.36f, 0.095f, 0.080f}, {0.44f, 0.10f, 0.078f, 0.074f}, 0.205f, 0.20f};
      b.hind = {{-0.62f, 0.76f, 0.27f, 0.14f}, {-0.57f, 0.52f, 0.190f, 0.120f}, {-0.66f, 0.32f, 0.095f, 0.080f}, {-0.64f, 0.10f, 0.080f, 0.076f}, 0.205f, 0.23f};
      b.tail = {{-0.90f, 0.92f, 0.05f, 0.05f}, {-0.98f, 0.86f, 0.045f, 0.05f}, {-1.01f, 0.80f, 0.012f, 0.012f}};
      b.ear = {0.79f, 1.115f}, b.earLen = 0.10f, b.earWide = 0.062f, b.earSpread = 0.75f;
      b.eye = {1.005f, 0.985f}, b.eyeSide = 0.088f, b.eyeSize = 0.016f;
      b.coat = {{118, 82, 56, 255}, {98, 70, 50, 255}, {74, 54, 42, 255}, {124, 88, 62, 255}, {30, 25, 24, 255}};
      b.hoofed = false, b.eyeshine = true;
      break;
  }
  return b;
}

// Where each bone turns in the rest pose.
struct Skeleton { Vector3 pivot[BB_COUNT]; };
const int kParent[BB_COUNT] = {-1, BB_rump, BB_chest, BB_neck, BB_rump, BB_chest, BB_foreR, BB_kneeR, BB_chest, BB_foreL, BB_kneeL,
                               BB_rump, BB_thighR, BB_hockR, BB_rump, BB_thighL, BB_hockL};

Skeleton skeletonOf(const Build& b) {
  Skeleton s;
  auto at = [](const Ring& r, float z = 0) { return Vector3{r.x, r.y, z}; };
  s.pivot[BB_rump] = at(b.hind.top);
  const Ring& mid = b.body[b.body.size() / 2];
  s.pivot[BB_chest] = {mid.x, mid.y + mid.up * 0.4f, 0};
  s.pivot[BB_neck] = at(b.neck[0]);
  s.pivot[BB_head] = at(b.neck.back());
  s.pivot[BB_tail] = at(b.tail[0]);
  for (int side = 0; side < 2; ++side) {
    const float sg = side ? -1.f : 1.f;
    int k = side ? BB_foreL : BB_foreR;
    s.pivot[k] = {b.fore.top.x, b.fore.top.y, sg * b.fore.z}, s.pivot[k + 1] = at(b.fore.joint, sg * b.fore.z), s.pivot[k + 2] = at(b.fore.ankle, sg * b.fore.z);
    k = side ? BB_thighL : BB_thighR;
    s.pivot[k] = {b.hind.top.x, b.hind.top.y, sg * b.hind.z}, s.pivot[k + 1] = at(b.hind.joint, sg * b.hind.z), s.pivot[k + 2] = at(b.hind.ankle, sg * b.hind.z);
  }
  return s;
}

const Skeleton& skeleton(Species s) {
  static const std::vector<Skeleton> all = [] {
    std::vector<Skeleton> v;
    for (int i = 0; i < SP_COUNT; ++i) v.push_back(skeletonOf(buildOf((Species)i, false)));
    return v;
  }();
  return all[(size_t)s];
}

// ---------------------------------------------------------------- mesh building

Color blend(Color a, Color b, float t) {
  t = std::clamp(t, 0.f, 1.f);
  auto m = [&](unsigned char x, unsigned char y) { return (unsigned char)((float)x + ((float)y - (float)x) * t); };
  return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
}

struct Sculptor {
  struct Vert { Vector3 p; Vector2 uv; Color c; int a, b; float w; };
  std::vector<float> pos, nrm, uv, uv2;
  std::vector<unsigned char> col;
  std::vector<unsigned short> idx;
  float grain = 1;  // repeats of the fur texture per metre

  int put(const Vert& v, Vector3 n) {
    pos.insert(pos.end(), {v.p.x, v.p.y, v.p.z});
    nrm.insert(nrm.end(), {n.x, n.y, n.z});
    uv.insert(uv.end(), {v.uv.x, v.uv.y});
    uv2.insert(uv2.end(), {(float)(v.a + 32 * v.b), v.w});
    col.insert(col.end(), {v.c.r, v.c.g, v.c.b, v.c.a});
    return (int)(pos.size() / 3) - 1;
  }

  // A tube of `sides` facets through the rings. paint(ring, up) with up from -1 below to 1 on top; bones(ring) skins.
  template <class Paint, class Bones>
  void tube(const std::vector<Ring>& rs, float z, int sides, Paint&& paint, Bones&& bones) {
    const int m = (int)rs.size(), n = sides + 1;
    std::vector<Vert> vs((size_t)(m * n));
    float along = 0;
    for (int i = 0; i < m; ++i) {
      const Ring &r = rs[(size_t)i], &p = rs[(size_t)std::max(0, i - 1)], &q = rs[(size_t)std::min(m - 1, i + 1)];
      if (i) along += std::hypot(r.x - p.x, r.y - p.y);
      const Vector2 d = Vector2Normalize({q.x - p.x, q.y - p.y});
      for (int k = 0; k < n; ++k) {
        const float t = 2.f * PI * (float)k / (float)sides, c = std::cos(t), s = std::sin(t);
        Vert& v = vs[(size_t)(i * n + k)];
        v.p = {r.x - d.y * c * r.up, r.y + d.x * c * r.up, z + s * r.side};
        v.uv = {along * grain, (float)k / (float)sides * std::max(1.f, std::round(6.f * r.side * grain * 0.5f + 0.5f))};
        v.c = paint(i, c);
        bones(i, v);
      }
    }
    std::vector<int> id(vs.size());
    for (int i = 0; i < m; ++i)
      for (int k = 0; k < n; ++k) {
        const Vector3 round = Vector3Subtract(vs[(size_t)(i * n + (k + 1) % sides)].p, vs[(size_t)(i * n + (k + sides - 1) % sides)].p);
        const Vector3 on = Vector3Subtract(vs[(size_t)(std::min(m - 1, i + 1) * n + k)].p, vs[(size_t)(std::max(0, i - 1) * n + k)].p);
        const Vector3 out = Vector3Subtract(vs[(size_t)(i * n + k)].p, {rs[(size_t)i].x, rs[(size_t)i].y, z});
        Vector3 nn = Vector3Normalize(Vector3CrossProduct(round, on));
        if (Vector3Length(nn) < 0.5f) nn = Vector3Normalize(out);
        if (Vector3DotProduct(nn, out) < 0) nn = Vector3Negate(nn);
        id[(size_t)(i * n + k)] = put(vs[(size_t)(i * n + k)], nn);
      }
    for (int i = 0; i + 1 < m; ++i)
      for (int k = 0; k < sides; ++k) {
        const int a = id[(size_t)(i * n + k)], b = id[(size_t)(i * n + k + 1)], c = id[(size_t)((i + 1) * n + k)], d = id[(size_t)((i + 1) * n + k + 1)];
        for (int v : {a, b, d, a, d, c}) idx.push_back((unsigned short)v);
      }
    for (int e = 0; e < 2; ++e) {  // close the ends
      const int i = e ? m - 1 : 0, first = id[(size_t)(i * n)];
      for (int k = 1; k + 1 < sides; ++k)
        for (int v : {first, first + k, first + k + 1}) idx.push_back((unsigned short)v);
    }
  }

  // A thin cone from p to q on one bone: antlers, tusks, claws, bristles.
  void spike(Vector3 p, Vector3 q, float r0, float r1, int bone, Color c, int sides = 5) {
    const Vector3 d = Vector3Normalize(Vector3Subtract(q, p));
    const Vector3 a = Vector3Normalize(Vector3CrossProduct(d, std::fabs(d.y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0})), b = Vector3CrossProduct(d, a);
    int first = 0;
    for (int e = 0; e < 2; ++e)
      for (int k = 0; k < sides; ++k) {
        const float t = 2.f * PI * (float)k / (float)sides;
        const Vector3 n = Vector3Add(Vector3Scale(a, std::cos(t)), Vector3Scale(b, std::sin(t)));
        const int v = put({Vector3Add(e ? q : p, Vector3Scale(n, e ? r1 : r0)), {0.02f, 0.02f}, c, bone, bone, 1}, n);
        if (!e && !k) first = v;
      }
    for (int k = 0; k < sides; ++k) {
      const int k2 = (k + 1) % sides;
      for (int v : {first + k, first + k2, first + sides + k2, first + k, first + sides + k2, first + sides + k}) idx.push_back((unsigned short)v);
    }
  }

  // An ear: a leaf that opens forward and outward.
  void ear(Vector3 base, Vector3 tip, float wide, Vector3 open, int bone, Color outside, Color inside) {
    const Vector3 d = Vector3Subtract(tip, base);
    const Vector3 across = Vector3Scale(Vector3Normalize(Vector3CrossProduct(d, open)), wide);
    const Vector3 mid = Vector3Add(base, Vector3Scale(d, 0.45f)), back = Vector3Scale(Vector3Normalize(open), -wide * 0.55f);
    const Vector3 rim[4] = {Vector3Subtract(base, Vector3Scale(across, 0.6f)), Vector3Subtract(mid, across), Vector3Add(mid, across), Vector3Add(base, Vector3Scale(across, 0.6f))};
    const Vector3 deep = Vector3Add(mid, back), root = Vector3Add(base, back);
    const Vector3 t[6][3] = {{rim[0], rim[1], deep}, {rim[1], tip, deep}, {tip, rim[2], deep}, {rim[2], rim[3], deep}, {rim[3], root, deep}, {root, rim[0], deep}};
    for (int side = 0; side < 2; ++side)
      for (auto& f : t) {
        Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(f[1], f[0]), Vector3Subtract(f[2], f[0])));
        if ((Vector3DotProduct(n, open) < 0) == (side == 0)) n = Vector3Negate(n);
        const Vector3 off = Vector3Scale(n, wide * 0.04f);
        for (const Vector3& p : f) idx.push_back((unsigned short)put({Vector3Add(p, off), {p.x * grain, p.y * grain}, side ? outside : inside, bone, bone, 1}, n));
      }
  }

  Mesh toMesh() const {
    Mesh m{};
    m.vertexCount = (int)(pos.size() / 3);
    m.triangleCount = (int)(idx.size() / 3);
    auto copy = [](const auto& v) {
      using T = typename std::decay_t<decltype(v)>::value_type;
      T* p = (T*)MemAlloc((unsigned)(v.size() * sizeof(T)));
      std::memcpy(p, v.data(), v.size() * sizeof(T));
      return p;
    };
    m.vertices = copy(pos), m.normals = copy(nrm), m.texcoords = copy(uv), m.texcoords2 = copy(uv2), m.colors = copy(col), m.indices = copy(idx);
    UploadMesh(&m, false);
    return m;
  }
};

float smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

Mesh sculpt(Species s, bool male) {
  const Build b = buildOf(s, male);
  const Skeleton sk = skeletonOf(b);
  Sculptor S;
  const Coat& c = b.coat;
  const float high = kind(s).height;
  S.grain = 1.1f / std::max(0.3f, high);
  const Color saddle = blend(c.back, c.dark, s == SP_wolf ? 0.55f : (s == SP_boar ? 0.4f : 0.22f));  // darker along the spine
  auto hide = [&](float up) { return up > 0.55f ? blend(c.back, saddle, (up - 0.55f) * 2.2f) : blend(c.belly, c.back, smooth(-0.85f, -0.15f, up)); };

  // ---- trunk, neck and head
  const float x0 = sk.pivot[BB_rump].x, x1 = b.body[b.body.size() - 3].x;
  S.tube(b.body, 0, 12, [&](int i, float up) { return i >= (int)b.body.size() - 2 && s != SP_fox && s != SP_wolf ? c.back : hide(up); },
         [&](int i, Sculptor::Vert& v) { v.a = BB_chest, v.b = BB_rump, v.w = smooth(x0, x1, b.body[(size_t)i].x); });
  std::vector<Ring> neck = b.neck;
  S.tube(neck, 0, 10, [&](int, float up) { return s == SP_fox || s == SP_wolf ? blend(c.belly, c.back, smooth(-0.5f, 0.2f, up)) : (male && s == SP_deer ? blend(c.back, c.dark, 0.35f) : hide(std::max(up, -0.3f))); },
         [&](int i, Sculptor::Vert& v) {
           const float k = (float)i / (float)(neck.size() - 1);
           if (i == 0) v.a = BB_chest, v.b = BB_neck, v.w = 0.75f;
           else v.a = BB_head, v.b = BB_neck, v.w = k >= 1.f ? 0.6f : 0.f;
         });
  const int nh = (int)b.head.size();
  S.tube(b.head, 0, 9,
         [&](int i, float up) {
           if (i == nh - 1 || (s == SP_boar && i >= nh - 2)) return s == SP_boar ? Color{122, 86, 78, 255} : c.dark;  // the nose
           const Color face = blend(c.face, c.belly, (s == SP_fox || s == SP_wolf || s == SP_deer) && up < 0.1f ? smooth(0.1f, -0.5f, up) : 0.f);
           return i >= nh - 3 && s != SP_fox ? blend(face, s == SP_bear ? Color{166, 134, 100, 255} : c.dark, s == SP_bear ? 0.75f : 0.25f) : face;
         },
         [&](int, Sculptor::Vert& v) { v.a = v.b = BB_head, v.w = 1; });
  S.tube(b.tail, 0, 7,
         [&](int i, float up) {
           if (s == SP_hare) return Color{236, 230, 218, 255};
           if (s == SP_deer) return up > 0 ? c.back : Color{232, 220, 200, 255};
           if (s == SP_fox && i >= (int)b.tail.size() - 2) return Color{236, 228, 214, 255};
           return s == SP_wolf && i >= (int)b.tail.size() - 2 ? c.dark : c.back;
         },
         [&](int, Sculptor::Vert& v) { v.a = v.b = BB_tail, v.w = 1; });

  for (int side = 0; side < 2; ++side) {
    const float sg = side ? -1.f : 1.f;
    // ---- legs
    for (int hind = 0; hind < 2; ++hind) {
      const Leg& l = hind ? b.hind : b.fore;
      const int bone = hind ? (side ? BB_thighL : BB_thighR) : (side ? BB_foreL : BB_foreR);
      const Ring knee{l.joint.x + (hind ? 0.f : 0.004f), l.joint.y, l.joint.up, l.joint.side};
      auto between = [](const Ring& p, const Ring& q, float k, float fat) {
        return Ring{p.x + (q.x - p.x) * k, p.y + (q.y - p.y) * k, (p.up + (q.up - p.up) * k) * fat, (p.side + (q.side - p.side) * k) * fat};
      };
      Ring cap = l.top;  // rounded off inside the body
      cap.y += l.top.up * 0.55f, cap.up *= 0.35f, cap.side *= 0.3f;
      const std::vector<Ring> rs = {cap, l.top, l.bulge, between(l.bulge, knee, 0.6f, 0.92f), knee, between(knee, l.ankle, 0.35f, 0.88f), l.ankle, {l.ankle.x + 0.004f, l.ankle.y * 0.45f, l.ankle.up * 1.1f, l.ankle.side * 1.1f}};
      S.tube(rs, sg * l.z, 7,
             [&](int i, float) {
               if (i <= 2) return i == 2 ? blend(c.back, c.legs, 0.45f) : c.back;
               return blend(c.legs, c.dark, s == SP_boar && i > 4 ? 0.5f : 0.f);
             },
             [&](int i, Sculptor::Vert& v) {
               v.a = v.b = bone, v.w = 1;
               if (i == 4) v.b = bone + 1, v.w = 0.5f;
               else if (i == 5) v.a = v.b = bone + 1;
               else if (i == 6) v.a = bone + 1, v.b = bone + 2, v.w = 0.5f;
               else if (i == 7) v.a = v.b = bone + 2;
             });
      // ---- hooves and paws
      const float ax = l.ankle.x, h = l.ankle.y, r = l.ankle.side, f = l.foot;
      const Color toe = b.hoofed ? c.dark : c.legs;
      const std::vector<Ring> foot = b.hoofed ? std::vector<Ring>{{ax - r * 0.9f, h * 0.42f, h * 0.25f, r * 0.8f}, {ax + f * 0.15f, h * 0.36f, h * 0.36f, r * 1.25f}, {ax + f * 0.65f, h * 0.18f, h * 0.18f, r * 1.05f}}
                                              : std::vector<Ring>{{ax - r * 1.2f, h * 0.42f, h * 0.30f, r * 0.8f}, {ax + f * 0.15f, h * 0.45f, h * 0.45f, r * 1.30f}, {ax + f * 0.55f, h * 0.34f, h * 0.34f, r * 1.42f}, {ax + f * 0.80f, h * 0.18f, h * 0.16f, r * 0.9f}};
      S.tube(foot, sg * l.z, 7, [&](int, float) { return toe; }, [&](int, Sculptor::Vert& v) { v.a = v.b = bone + 2, v.w = 1; });
      if (s == SP_bear)
        for (int k = -2; k <= 2; ++k)
          S.spike({ax + f * 0.72f, h * 0.26f, sg * l.z + (float)k * r * 0.42f}, {ax + f * 1.08f, h * 0.04f, sg * l.z + (float)k * r * 0.46f}, 0.010f, 0.002f, bone + 2, {196, 184, 160, 255}, 4);
    }
    // ---- ears and eyes
    const Vector3 base{b.ear.x, b.ear.y, sg * b.eyeSide * 0.85f};
    const float lean = s == SP_hare ? -0.35f : (s == SP_boar ? -0.25f : -0.12f);
    const Vector3 up = Vector3Normalize({lean, 1.f, sg * b.earSpread});
    const Color inner = blend(c.belly, {190, 130, 116, 255}, 0.35f);
    S.ear(base, Vector3Add(base, Vector3Scale(up, b.earLen)), b.earWide, Vector3Normalize({1.f, 0.05f, sg * 0.55f}), BB_head,
          s == SP_fox ? c.dark : blend(c.back, c.dark, s == SP_hare ? 0.15f : 0.3f), inner);
    const Vector3 eye{b.eye.x, b.eye.y, sg * b.eyeSide};
    const Color pupil{22, 16, 14, (unsigned char)(b.eyeshine ? 60 : 160)};  // alpha below a half glows at night, below 200 glistens
    S.spike(Vector3Subtract(eye, {0, 0, sg * b.eyeSize * 0.8f}), Vector3Add(eye, {b.eyeSize * 0.1f, 0, sg * b.eyeSize * 0.35f}), b.eyeSize * 1.25f, b.eyeSize * 0.9f, BB_head, pupil, 6);
    S.spike(Vector3Add(eye, {b.eyeSize * 0.1f, 0, sg * b.eyeSize * 0.35f}), Vector3Add(eye, {b.eyeSize * 0.15f, 0, sg * b.eyeSize * 0.7f}), b.eyeSize * 0.9f, 0.0005f, BB_head, pupil, 6);

    // ---- weapons and finery
    const Color horn{198, 178, 142, 255}, ivory{226, 216, 190, 255};
    if (s == SP_deer && male) {
      const Vector3 root{0.735f, 1.625f, sg * 0.038f};
      const Vector3 beam[4] = {root, {0.60f, 1.80f, sg * 0.17f}, {0.60f, 2.02f, sg * 0.28f}, {0.72f, 2.22f, sg * 0.27f}};
      const float r[4] = {0.022f, 0.018f, 0.015f, 0.005f};
      for (int i = 0; i < 3; ++i) S.spike(beam[i], beam[i + 1], r[i], r[i + 1], BB_head, horn);
      S.spike({0.70f, 1.67f, sg * 0.065f}, {0.88f, 1.77f, sg * 0.11f}, 0.013f, 0.003f, BB_head, horn);  // brow tine
      S.spike(beam[1], {0.78f, 1.90f, sg * 0.24f}, 0.012f, 0.003f, BB_head, horn);
      S.spike(beam[2], {0.52f, 2.20f, sg * 0.36f}, 0.012f, 0.003f, BB_head, horn);
      S.spike(Vector3Lerp(beam[2], beam[3], 0.45f), {0.58f, 2.27f, sg * 0.20f}, 0.010f, 0.003f, BB_head, horn);
    }
    if (s == SP_boar) {
      const float k = male ? 1.f : 0.55f;
      const Vector3 p{0.86f, 0.425f, sg * 0.055f}, q{0.90f, 0.425f + 0.055f * k, sg * (0.055f + 0.045f * k)};
      S.spike(p, q, 0.014f, 0.011f, BB_head, ivory);
      S.spike(q, {0.875f, 0.425f + 0.135f * k, sg * (0.055f + 0.055f * k)}, 0.011f, 0.002f, BB_head, ivory);
    }
    if (s == SP_wolf) S.spike({0.80f, 0.80f, sg * 0.022f}, {0.803f, 0.755f, sg * 0.021f}, 0.006f, 0.001f, BB_head, ivory, 4);
  }
  if (s == SP_boar)  // bristles along the back
    for (int i = 0; i < 34; ++i) {
      const float x = -0.36f + 0.027f * (float)i, k = smooth(-0.40f, 0.20f, x);
      float top = 0.85f;
      for (size_t r = 0; r + 1 < b.body.size(); ++r)
        if (x >= b.body[r].x && x < b.body[r + 1].x) {
          const float t = (x - b.body[r].x) / (b.body[r + 1].x - b.body[r].x);
          top = (b.body[r].y + b.body[r].up) * (1 - t) + (b.body[r + 1].y + b.body[r + 1].up) * t;
        }
      S.spike({x, top - 0.03f, 0}, {x - 0.10f, top + 0.012f + (0.040f + 0.010f * (float)(i * 7 % 5)) * k, (float)(i * 5 % 3 - 1) * 0.02f}, 0.036f, 0.006f, x < x0 + 0.25f ? BB_rump : BB_chest, blend(c.dark, c.back, 0.25f), 4);
    }
  return S.toMesh();
}

// ---------------------------------------------------------------- shaders

const char* kBeastVS =
    "uniform mat4 uBones[17];\n"  // already relative to the camera
    "void main(){\n"
    "  int ab = int(vertexTexCoord2.x + 0.5);\n"
    "  mat4 m = uBones[ab % 32] * vertexTexCoord2.y + uBones[ab / 32] * (1.0 - vertexTexCoord2.y);\n"
    "  vec4 p = m * vec4(vertexPosition, 1.0);\n"
    "  vRel = p.xyz;\n"
    "  vNormal = mat3(m) * vertexNormal;\n"
    "  vUv = vertexTexCoord;\n"
    "  vColor = vertexColor;\n"
    "  gl_Position = uVP * vec4(p.xyz, 1.0);\n"
    "}\n";

const char* kBeastFS =
    "uniform float uTint;\n"
    "void main(){\n"
    "  vec3 n = normalize(vNormal);\n"
    "  if (vColor.a < 0.9) {\n"  // an eye
    "    vec3 h = normalize(uSunDir - normalize(vRel));\n"
    "    vec3 col = vColor.rgb * lightOn(n, vRel) + uSun * pow(max(dot(n, h), 0.0), 20.0);\n"
    "    if (vColor.a < 0.5) col = mix(col, vec3(0.95, 0.72, 0.28), uNight * 0.85);\n"
    "    finalColor = vec4(finish(col, vRel), 1.0);\n"
    "    return;\n"
    "  }\n"
    "  float fur = texture(texture0, vUv).r;\n"
    "  vec3 col = vColor.rgb * uTint * (0.62 + 0.76 * fur);\n"
    "  finalColor = vec4(finish(col * lightOn(n, vRel), vRel), 1.0);\n"
    "}\n";

}  // namespace

// ---------------------------------------------------------------- poses

void BeastPose::blendTo(const BeastPose& to, float k) {
  k = std::clamp(k, 0.f, 1.f);
  for (int i = 0; i < BB_COUNT; ++i) {
    j[i].pitch += (to.j[i].pitch - j[i].pitch) * k;
    j[i].yaw += (to.j[i].yaw - j[i].yaw) * k;
    j[i].roll += (to.j[i].roll - j[i].roll) * k;
  }
  lift += (to.lift - lift) * k;
  shift += (to.shift - shift) * k;
  grounded = to.grounded;
}

BeastPose poseFor(const Animal& a, float time) {
  BeastPose p;
  auto& j = p.j;
  const Species s = a.species;
  const float t = time + (float)(a.id % 991) * 0.63f, breathe = std::sin(t * 2.f);
  const bool deer = s == SP_deer, hare = s == SP_hare, dog = s == SP_wolf || s == SP_fox, bear = s == SP_bear;
  // legs as (upper, joint, foot): a front knee bends back, a hock folds forward
  auto fore = [&](bool left, float up, float knee, float foot) {
    const int k = left ? BB_foreL : BB_foreR;
    j[k].pitch = up, j[k + 1].pitch = -knee, j[k + 2].pitch = -foot;
  };
  auto hind = [&](bool left, float up, float hock, float foot) {
    const int k = left ? BB_thighL : BB_thighR;
    j[k].pitch = up, j[k + 1].pitch = -hock, j[k + 2].pitch = foot;
  };

  if (a.mood == MD_dead) {  // on its side
    const float k = std::min(1.f, a.deadFor / 0.55f), fall = k * k;
    p.grounded = false;
    j[BB_rump].roll = 1.5f * fall;
    j[BB_neck] = {0.25f * fall, 0.f, 0.f};
    j[BB_head].pitch = 0.2f * fall;
    fore(false, 0.35f * fall, 0.5f * fall, 0.3f * fall), fore(true, 0.05f * fall, 0.2f * fall, 0.2f * fall);
    hind(false, -0.10f * fall, 0.2f * fall, 0.f), hind(true, -0.35f * fall, 0.1f * fall, 0.f);
    return p;
  }

  // ---- at rest
  j[BB_chest].pitch = 0.008f * breathe;
  j[BB_tail].pitch = dog ? 0.05f * breathe : 0.f;
  j[BB_tail].yaw = (dog ? 0.18f : 0.10f) * std::sin(t * 1.3f);
  if (a.mood == MD_graze) {
    // down to the grass, now and then a little to the side
    const float chew = 0.06f * std::sin(t * 6.f), wander = 0.30f * std::sin(t * 0.37f);
    if (deer) j[BB_chest].pitch = -0.16f, j[BB_neck] = {-1.62f, wander * 0.5f, 0}, j[BB_head] = {0.50f + chew, wander * 0.5f, 0}, fore(false, 0.24f, 0, 0), fore(true, -0.14f, 0, 0);
    else if (hare) j[BB_neck] = {-0.45f, wander, 0}, j[BB_head] = {-0.10f + chew, 0, 0};
    else if (dog) j[BB_chest].pitch = -0.10f, j[BB_neck] = {-1.05f, wander, 0}, j[BB_head] = {0.30f + 0.5f * chew, 0, 0};
    else if (bear) j[BB_chest].pitch = -0.06f, j[BB_neck] = {-0.72f, wander, 0}, j[BB_head] = {0.10f + chew, 0, 0};
    else j[BB_chest].pitch = -0.05f, j[BB_neck] = {-0.42f, wander * 0.6f, 0}, j[BB_head] = {0.12f + chew, 0, 0};
  } else if (a.mood == MD_alert) {
    j[BB_neck] = {deer ? 0.12f : 0.18f, 0.35f * std::sin(t * 0.6f), 0};
    j[BB_head].pitch = -0.10f;
    if (hare) j[BB_rump].pitch = 0.55f, hind(false, -0.45f, 0, 0), hind(true, -0.45f, 0, 0), fore(false, -0.35f, 0.3f, 0), fore(true, -0.35f, 0.3f, 0), j[BB_head].pitch = -0.6f;
  } else if (a.mood == MD_warn) {
    if (bear) {  // up on the hind legs
      const float up = std::min(1.f, a.moodFor / 0.7f), k = up * up * (3.f - 2.f * up), sway = 0.05f * std::sin(t * 2.2f);
      j[BB_rump] = {1.10f * k, sway, 0};
      hind(false, -1.02f * k, 0.05f * k, 0.f), hind(true, -1.02f * k, 0.05f * k, 0.f);
      j[BB_chest].pitch = 0.18f * k;
      j[BB_neck].pitch = -0.55f * k, j[BB_head] = {-0.55f * k, 2.f * sway, 0};
      fore(false, -0.55f * k + sway, 0.75f * k, 0.5f * k), fore(true, -0.65f * k - sway, 0.85f * k, 0.5f * k);
    } else {  // head down, pawing the ground
      const float paw = std::max(0.f, std::sin(t * 5.f));
      j[BB_chest].pitch = -0.10f, j[BB_neck].pitch = -0.22f, j[BB_head] = {-0.10f + 0.10f * std::sin(t * 9.f), 0, 0};
      fore(false, 0.15f + 0.35f * std::sin(t * 5.f + 1.2f), 0.8f * paw, 0.4f * paw);
    }
  } else if (a.mood == MD_hunt && dog) {  // stalking low, hackles up
    j[BB_neck].pitch = -0.42f, j[BB_head].pitch = 0.30f, j[BB_tail].pitch = -0.55f;
    j[BB_chest].pitch = -0.05f;
  }

  // ---- on the move
  const float leg = kind(s).height * a.size, brisk = a.speed / std::sqrt(leg * 9.81f);  // 1 is a fast trot for any size
  const float go = std::clamp(a.speed / 0.4f, 0.f, 1.f), gallop = hare ? 1.f : smooth(1.0f, 1.55f, brisk), q = a.stride;
  if (go > 0.f) {
    const float reach = (0.34f + 0.16f * std::min(1.f, brisk)) * (bear ? 0.85f : 1.f), wide = hare ? 0.95f : 0.80f;
    // when each foot sets off: one after the other at a walk, in diagonal pairs at a trot, front and back at a gallop
    const float trot = smooth(0.45f, 0.75f, brisk) * PI * 0.5f;
    const float walkAt[4] = {PI * 0.5f + trot, PI * 1.5f + trot, 0.f + PI, 0.f};  // front right, front left, hind right, hind left
    const float runAt[4] = {PI * 0.95f, PI * 1.18f, 0.f, 0.22f};
    for (int f = 0; f < 4; ++f) {
      const bool front = f < 2, left = f & 1;
      auto swing = [&](float at, float amp, float fold, float* up, float* bend) {
        const float ph = q + at;
        *up = amp * std::sin(ph);
        *bend = fold * std::pow(std::max(0.f, std::cos(ph + 0.25f)), 1.4f);  // folded while it comes forward
      };
      float u0, b0, u1, b1;
      swing(walkAt[f], reach, 0.75f, &u0, &b0);
      swing(runAt[f], wide, 1.35f, &u1, &b1);
      const float u = (u0 + (u1 - u0) * gallop) * go, k = (b0 + (b1 - b0) * gallop) * go;
      if (front) fore(left, u, k, k * 0.6f);
      else hind(left, u * 0.92f, k * 0.75f, k * 0.5f - std::min(0.f, u) * 0.3f);
    }
    const float beat = std::sin(q), g = gallop * go, w = (1.f - gallop) * go;
    j[BB_rump].pitch += g * (hare ? 0.26f : 0.12f) * std::cos(q + 0.4f);
    j[BB_chest].pitch += g * (hare ? -0.42f : -0.20f) * std::cos(q);  // the back bends and stretches
    j[BB_rump].yaw += w * 0.05f * beat, j[BB_rump].roll += w * 0.03f * beat * (bear ? 2.f : 1.f);
    p.lift = g * (hare ? 0.30f : 0.10f) * std::max(0.f, std::sin(q * 1.f + 2.2f));
    if (a.mood == MD_graze || a.mood == MD_roam) {
      j[BB_neck].pitch += w * ((deer ? -0.30f : -0.15f) + 0.05f * std::sin(2.f * q));
      j[BB_head].pitch += w * 0.10f;
    }
    j[BB_neck].pitch += g * (deer ? -0.35f : (hare ? 0.f : -0.18f)) - g * 0.10f * std::cos(q);
    j[BB_head].pitch += g * (deer ? 0.20f : 0.10f);
    if (deer && a.mood == MD_flee) j[BB_tail].pitch = -1.5f;  // the white flag
    if (dog) j[BB_tail].pitch = -0.6f * std::max(g, 0.4f * go);
  }

  // ---- blows
  const combat::Fighter& f = a.f;
  const combat::Weapon& wp = combat::weapon(f.weapon);
  const float side = f.dir == combat::DIR_right ? 1.f : (f.dir == combat::DIR_left ? -1.f : 0.f);
  if (f.phase == combat::PH_windup || f.phase == combat::PH_swing || f.phase == combat::PH_recover) {
    // back: 1 fully drawn back; out: 1 fully thrown forward
    float back = 0, out = 0;
    if (f.phase == combat::PH_windup) back = smooth(0.f, wp.windup, f.t);
    else if (f.phase == combat::PH_swing) out = smooth(0.f, wp.swing * 0.45f, f.t), back = 1.f - out;
    else out = 1.f - smooth(0.f, wp.recover, f.t);
    if (bear) {
      const float up = std::max(back, 0.55f * out) * (side == 0 ? 1.f : 0.75f);
      j[BB_rump] = {0.95f * up, 0.25f * side * (back - out), 0};
      hind(false, -0.85f * up, 0.05f, 0.f), hind(true, -0.85f * up, 0.05f, 0.f);
      j[BB_neck].pitch = -0.45f * up, j[BB_head].pitch = -0.35f * up;
      const bool r = side >= 0, l = side <= 0;  // from above with both paws
      fore(false, r ? 0.95f * back + 0.75f * out : -0.2f, r ? 0.9f * back : 0.6f * up, 0.f);
      fore(true, l ? 0.95f * back + 0.75f * out : -0.2f, l ? 0.9f * back : 0.6f * up, 0.f);
      if (r) j[BB_foreR].roll = -0.7f * back * (side != 0 ? 1.f : 0.3f) + 0.6f * out * side;
      if (l) j[BB_foreL].roll = 0.7f * back * (side != 0 ? 1.f : 0.3f) + 0.6f * out * side;
    } else if (s == SP_boar) {
      j[BB_neck].pitch = -0.50f * back + 0.42f * out;  // hooks upward
      j[BB_head].pitch = -0.30f * back + 0.40f * out;
      j[BB_chest].pitch += -0.10f * back + 0.12f * out;
    } else {
      // crouches, then leaps with the head to one side
      j[BB_rump].pitch = -0.06f * back + 0.30f * out;
      j[BB_chest].pitch = -0.16f * back + 0.10f * out;
      j[BB_neck] = {-0.20f * back - 0.10f * out, side * (0.75f * back - 0.55f * out), 0};
      j[BB_head] = {0.30f * back - 0.15f * out, side * 0.2f * back, side * 0.35f * out};
      if (out > 0.f) fore(false, 0.95f * out, 0.5f * out, 0.f), fore(true, 0.80f * out, 0.5f * out, 0.f), hind(false, -0.55f * out, 0, 0), hind(true, -0.65f * out, 0, 0);
      p.shift = -0.12f * back + 0.18f * out;
    }
  } else if (f.phase == combat::PH_stagger) {
    const float k = 1.f - std::min(1.f, f.t / std::max(0.05f, f.stagger));
    j[BB_neck].yaw += 0.7f * k, j[BB_neck].pitch += 0.25f * k, j[BB_chest].yaw += 0.2f * k, j[BB_rump].roll += 0.14f * k;
    p.shift = -0.10f * k;
  }
  return p;
}

// ---------------------------------------------------------------- renderer

bool BeastRenderer::init(std::string* err) {
  if (!lit_.load(kBeastVS, kBeastFS) || !depth_.load(kBeastVS, "")) {
    if (err) *err = "animal shader failed";
    return false;
  }
  bonesLoc_[0] = lit_.loc("uBones"), bonesLoc_[1] = depth_.loc("uBones"), tintLoc_ = lit_.loc("uTint");
  // fur: short strokes along the body, tiling
  const int n = 128;
  std::vector<float> v((size_t)(n * n), 0.5f);
  for (int i = 0; i < 2600; ++i) {
    const uint64_t h = hash64((uint64_t)i * 7919 + 5);
    const int x = (int)(h % n), y = (int)((h >> 12) % n), length = 6 + (int)((h >> 24) % 14);
    const float shade = (float)((h >> 36) & 255) / 255.f;
    for (int k = 0; k < length; ++k) {
      float& c = v[(size_t)(((y + k / 6) % n) * n + (x + k) % n)];
      c += (shade - c) * 0.55f * (1.f - (float)k / (float)length);
    }
  }
  Image im = GenImageColor(n, n, WHITE);
  for (int i = 0; i < n * n; ++i) {
    const unsigned char g = (unsigned char)std::clamp(v[(size_t)i] * 255.f, 0.f, 255.f);
    ((Color*)im.data)[i] = {g, g, g, 255};
  }
  ImageMipmaps(&im);
  tex_ = LoadTextureFromImage(im);
  SetTextureFilter(tex_, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(tex_, TEXTURE_WRAP_REPEAT);
  UnloadImage(im);
  mat_ = LoadMaterialDefault();
  mat_.maps[MATERIAL_MAP_DIFFUSE].texture = tex_;
  for (int s = 0; s < SP_COUNT; ++s)
    for (int m = 0; m < 2; ++m) meshes_[s][m] = sculpt((Species)s, m == 1);
  return true;
}

void BeastRenderer::unload() {
  for (auto& s : meshes_)
    for (Mesh& m : s) {
      if (m.vaoId || m.vertices) UnloadMesh(m);
      m = {};
    }
  if (tex_.id) UnloadTexture(tex_);
  tex_ = {};
  if (mat_.maps) MemFree(mat_.maps);
  mat_ = {};
  lit_.unload();
  depth_.unload();
}

void BeastRenderer::begin(const Vector3& cam, const Vector3& forward, float time, float dt) {
  cam_ = cam, fwd_ = forward, time_ = time, dt_ = dt;
  queue_.clear();
  for (auto it = memory_.begin(); it != memory_.end();) {
    if (!it->second.seen) it = memory_.erase(it);
    else it->second.seen = false, ++it;
  }
}

void BeastRenderer::add(const Animal& a, const World& w) {
  const float dx = a.f.pos.x - cam_.x, dz = a.f.pos.y - cam_.z, d = std::sqrt(dx * dx + dz * dz);
  // a hare cannot be made out as far away as a bear
  const float far = std::min(radius, 70.f + 260.f * kind(a.species).height);
  if (d > far) return;
  Memory& mem = memory_[a.id];
  const BeastPose want = poseFor(a, time_);
  const bool quick = a.f.phase == combat::PH_windup || a.f.phase == combat::PH_swing || a.speed > 1.f;
  if (mem.fresh || a.mood == MD_dead) mem.pose = want;
  else mem.pose.blendTo(want, dt_ * (quick ? 20.f : 6.f));

  const float c = std::cos(a.f.yaw), s = std::sin(a.f.yaw), half = kind(a.species).bodyHalf * a.size;
  const float front = w.surfaceAt(a.f.pos.x + c * half, a.f.pos.y + s * half), rear = w.surfaceAt(a.f.pos.x - c * half, a.f.pos.y - s * half);
  const float slope = std::atan2(front - rear, 2.f * half);
  mem.slope += (slope - mem.slope) * (mem.fresh ? 1.f : std::min(1.f, dt_ * 10.f));
  mem.fresh = false;
  mem.seen = true;

  Queued q;
  q.mesh = &meshes_[a.species][a.male ? 1 : 0];
  q.distance = d;
  q.visible = d < 5.f || dx * fwd_.x + dz * fwd_.z > -2.f;
  q.tint = 0.86f + 0.28f * (float)(hash64(a.id) & 255) / 255.f;

  // ---- bones
  const Skeleton& sk = skeleton(a.species);
  for (int b = 0; b < BB_COUNT; ++b) {
    const Vector3 v = sk.pivot[b];
    const BeastPose::Joint& o = mem.pose.j[b];
    const Matrix turn = MatrixMultiply(MatrixMultiply(MatrixRotateX(o.roll), MatrixRotateZ(o.pitch)), MatrixRotateY(-o.yaw));
    const Matrix m = MatrixMultiply(MatrixMultiply(MatrixTranslate(-v.x, -v.y, -v.z), turn), MatrixTranslate(v.x, v.y, v.z));
    q.bones[b] = kParent[b] < 0 ? m : MatrixMultiply(m, q.bones[kParent[b]]);
  }
  const float high = kind(a.species).height;
  float up = mem.pose.lift * high;
  if (mem.pose.grounded) {
    float low = 1e9f;
    for (int b : {BB_hoofR, BB_hoofL, BB_pawR, BB_pawL}) low = std::min(low, Vector3Transform({sk.pivot[b].x + 0.04f * high, 0, sk.pivot[b].z}, q.bones[b]).y);
    up -= low;
  } else {  // lying on its flank
    up = -(sk.pivot[BB_rump].y - 0.17f * high) * std::min(1.f, a.deadFor / 0.55f);
  }
  const float ground = (front + rear) * 0.5f;
  Matrix place = MatrixMultiply(MatrixTranslate(mem.pose.shift * high, up, 0), MatrixScale(a.size, a.size, a.size));
  place = MatrixMultiply(MatrixMultiply(place, MatrixRotateZ(mem.slope)), MatrixRotateY(-a.f.yaw));
  place = MatrixMultiply(place, MatrixTranslate(dx, ground - cam_.y - 0.01f, dz));
  for (Matrix& b : q.bones) b = MatrixMultiply(b, place);
  queue_.push_back(q);
}

void BeastRenderer::drawList(LitShader& sh, bool shadow) {
  mat_.shader = sh.sh;
  for (const Queued& q : queue_) {
    if (!shadow && !q.visible) continue;
    rlEnableShader(sh.sh.id);  // DrawMesh leaves no shader bound
    rlSetUniformMatrices(bonesLoc_[shadow ? 1 : 0], q.bones, BB_COUNT);
    if (!shadow) rlSetUniform(tintLoc_, &q.tint, SHADER_UNIFORM_FLOAT, 1);
    DrawMesh(*q.mesh, mat_, MatrixIdentity());
  }
}

void BeastRenderer::drawShadow(const SceneLight& s, int cascade) {
  if (queue_.empty()) return;
  depth_.use(s, cascade);
  drawList(depth_, true);
}

void BeastRenderer::draw(const SceneLight& s) {
  if (queue_.empty()) return;
  lit_.use(s);
  drawList(lit_, false);
}
