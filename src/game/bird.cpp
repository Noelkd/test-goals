#include "game/bird.h"

#include <algorithm>
#include <cmath>

#include "game/sculpt.h"
#include "raymath.h"
#include "rlgl.h"

using namespace shaping;
using namespace wild;

namespace {

// Lengths are shares of the body length `len`, from breast to rump. x forward, y up, z to the right.
struct Plumage {
  float len;            // metres
  float fat;            // half the thickness of the body
  float legs;           // length of the legs
  float upright;        // how far the body tilts up at rest, radians
  float span, chord;    // half the wingspan, depth of the wing
  float tail, fan;      // length and half width
  float head, beak;     // radius, length
  bool pointed;         // narrow wing tips
  Color back, belly, wing, tip, crown, bill, feet;
};

Plumage plumage(BirdKind k) {
  switch (k) {
    // somewhat larger than life, or nobody would see them
    case BI_songbird: return {0.15f, 0.27f, 0.22f, 0.45f, 1.15f, 0.62f, 0.50f, 0.13f, 0.21f, 0.15f, false, {112, 88, 62, 255}, {204, 104, 58, 255}, {92, 72, 54, 255}, {70, 56, 44, 255}, {116, 92, 66, 255}, {70, 58, 44, 255}, {96, 70, 56, 255}};
    case BI_crow: return {0.33f, 0.22f, 0.26f, 0.38f, 1.40f, 0.62f, 0.50f, 0.17f, 0.165f, 0.23f, false, {40, 41, 48, 255}, {36, 36, 42, 255}, {34, 35, 44, 255}, {26, 26, 32, 255}, {38, 39, 46, 255}, {30, 30, 32, 255}, {34, 32, 32, 255}};
    case BI_gull: return {0.36f, 0.21f, 0.24f, 0.12f, 1.75f, 0.42f, 0.34f, 0.15f, 0.155f, 0.19f, true, {168, 176, 186, 255}, {240, 240, 236, 255}, {166, 174, 184, 255}, {40, 40, 44, 255}, {244, 244, 240, 255}, {226, 172, 60, 255}, {214, 150, 110, 255}};
    case BI_owl: return {0.32f, 0.27f, 0.12f, 1.05f, 1.45f, 0.72f, 0.30f, 0.17f, 0.27f, 0.08f, false, {142, 106, 70, 255}, {216, 194, 160, 255}, {132, 98, 66, 255}, {106, 78, 54, 255}, {140, 106, 72, 255}, {196, 172, 110, 255}, {190, 168, 130, 255}};
    case BI_hen: return {0.32f, 0.33f, 0.30f, 0.12f, 0.80f, 0.55f, 0.36f, 0.12f, 0.155f, 0.14f, false, {168, 98, 52, 255}, {196, 136, 84, 255}, {150, 84, 44, 255}, {92, 56, 36, 255}, {178, 108, 58, 255}, {214, 172, 84, 255}, {218, 176, 88, 255}};
    default: return {0.36f, 0.32f, 0.42f, 0.30f, 0.80f, 0.55f, 0.0f, 0.12f, 0.150f, 0.15f, false, {150, 62, 30, 255}, {44, 40, 40, 255}, {120, 48, 28, 255}, {36, 60, 52, 255}, {214, 138, 52, 255}, {214, 172, 84, 255}, {222, 180, 84, 255}};
  }
}

struct Joints { Vector3 at[BD_COUNT]; };

Joints jointsOf(BirdKind k) {
  const Plumage p = plumage(k);
  const float L = p.len, y = (p.legs + p.fat) * L;  // middle of the body
  Joints j;
  j.at[BD_body] = {0, y, 0};
  j.at[BD_head] = {0.30f * L, y + 0.10f * L, 0};
  j.at[BD_tail] = {-0.42f * L, y + 0.02f * L, 0};
  for (int s = 0; s < 2; ++s) {
    const float sg = s ? -1.f : 1.f;
    j.at[s ? BD_wingL : BD_wingR] = {0.12f * L, y + p.fat * 0.45f * L, sg * p.fat * 0.75f * L};
    j.at[s ? BD_tipL : BD_tipR] = {0.12f * L, y + p.fat * 0.45f * L, sg * (p.fat * 0.75f + p.span * 0.46f) * L};
  }
  j.at[BD_legs] = {-0.02f * L, y, 0};
  return j;
}

// A flat piece with two sides: feathers.
void feathers(Sculptor& S, const Vector3 (&q)[4], const Color (&c)[4], int bone, float thick) {
  Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(q[1], q[0]), Vector3Subtract(q[3], q[0])));
  if (n.y < 0) n = Vector3Negate(n);
  for (int side = 0; side < 2; ++side) {
    const Vector3 nn = side ? Vector3Negate(n) : n;
    int v[4];
    for (int k = 0; k < 4; ++k) v[k] = S.put({Vector3Add(q[k], Vector3Scale(nn, thick)), {q[k].x * S.grain, q[k].z * S.grain}, side ? blend(c[k], WHITE, 0.18f) : c[k], bone, bone, 1}, nn);
    for (int i : {v[0], v[1], v[2], v[0], v[2], v[3]}) S.idx.push_back((unsigned short)i);
  }
}

Mesh sculptBird(BirdKind kind, bool flying) {
  const Plumage p = plumage(kind);
  const Joints J = jointsOf(kind);
  const float L = p.len, y = J.at[BD_body].y, F = p.fat;
  Sculptor S;
  S.grain = 0.9f / L;
  auto all = [](int bone) { return [bone](int, Sculptor::Vert& v) { v.a = v.b = bone, v.w = 1; }; };

  // ---- body and head
  const std::vector<Ring> body = {{-0.52f * L, y + 0.03f * L, 0.03f * L, 0.03f * L}, {-0.36f * L, y + 0.01f * L, F * 0.50f * L, F * 0.46f * L}, {-0.12f * L, y, F * 0.95f * L, F * 0.90f * L},
                                  {0.12f * L, y, F * L, F * 0.95f * L}, {0.30f * L, y + 0.04f * L, F * 0.78f * L, F * 0.72f * L}, {0.40f * L, y + 0.08f * L, F * 0.35f * L, F * 0.35f * L}};
  S.tube(body, 0, 9, [&](int i, float up) { return kind == BI_songbird && i < 2 ? blend(Color{222, 212, 194, 255}, p.back, smooth(-0.3f, 0.2f, up)) : blend(p.belly, p.back, smooth(-0.15f, 0.35f, up)); }, all(BD_body));
  const float r = p.head * L;
  const Vector3 h{J.at[BD_head].x + r * 0.55f, J.at[BD_head].y + r * (poultry(kind) ? 1.9f : 0.75f), 0};
  const std::vector<Ring> neck = {{J.at[BD_head].x - 0.08f * L, J.at[BD_head].y - 0.10f * L, F * 0.55f * L, F * 0.55f * L}, {h.x - r * 0.25f, h.y - r * 0.4f, r * 0.80f, r * 0.80f}, {h.x, h.y, r * 0.7f, r * 0.7f}};
  S.tube(neck, 0, 8, [&](int, float up) { return blend(kind == BI_rooster ? p.crown : p.belly, p.crown, smooth(-0.4f, 0.2f, up)); }, all(BD_head));
  const std::vector<Ring> skull = {{h.x - r, h.y, r * 0.15f, r * 0.15f}, {h.x - r * 0.75f, h.y, r * 0.66f, r * 0.66f}, {h.x - r * 0.1f, h.y + r * 0.03f, r, r * 0.95f}, {h.x + r * 0.6f, h.y, r * 0.74f, r * 0.70f}, {h.x + r * 0.95f, h.y - r * 0.06f, r * 0.30f, r * 0.28f}};
  S.tube(skull, 0, 9,
         [&](int i, float up) {
           if (kind == BI_owl && i >= 3) return Color{226, 208, 176, 255};
           return blend(kind == BI_rooster || kind == BI_crow || kind == BI_hen ? p.crown : p.belly, p.crown, smooth(-0.25f, 0.15f, up));
         },
         all(BD_head));
  const float bill = p.beak * L;
  S.spike({h.x + r * 0.75f, h.y - r * 0.05f, 0}, {h.x + r * 0.85f + bill, h.y - r * (kind == BI_owl ? 0.55f : 0.22f), 0}, r * 0.27f, r * 0.03f, BD_head, p.bill, 5);
  for (int s = 0; s < 2; ++s) {
    const float sg = s ? -1.f : 1.f;
    const Color eye{20, 16, 14, (unsigned char)(kind == BI_owl ? 60 : 160)};  // see the shader: an owl's shine at night
    const Vector3 e = kind == BI_owl ? Vector3{h.x + r * 0.72f, h.y + r * 0.15f, sg * r * 0.36f} : Vector3{h.x + r * 0.38f, h.y + r * 0.18f, sg * r * 0.80f};
    const Vector3 out = kind == BI_owl ? Vector3{r * 0.16f, 0, 0} : Vector3{0, 0, sg * r * 0.12f};
    S.spike(Vector3Subtract(e, out), Vector3Add(e, out), r * (kind == BI_owl ? 0.34f : 0.17f), r * (kind == BI_owl ? 0.22f : 0.10f), BD_head, eye, 6);
  }

  // ---- combs and wattles
  if (poultry(kind)) {
    const Color red{186, 38, 32, 255};
    const float k = kind == BI_rooster ? 1.f : 0.55f;
    for (int i = 0; i < 5; ++i) {
      const float x = h.x + r * (0.55f - 0.28f * (float)i);
      S.spike({x, h.y + r * 0.7f, 0}, {x - r * 0.18f, h.y + r * (1.0f + 0.75f * k), 0}, r * 0.30f, r * 0.10f, BD_head, red, 4);
    }
    S.spike({h.x + r * 0.75f, h.y - r * 0.35f, 0}, {h.x + r * 0.70f, h.y - r * (0.7f + 0.8f * k), 0}, r * 0.16f, r * 0.24f, BD_head, red, 5);
  }

  // ---- tail
  const Vector3 t = J.at[BD_tail];
  if (kind == BI_rooster) {
    // long feathers that arch up and fall
    for (int i = 0; i < 7; ++i) {
      const float a = 0.35f + 0.13f * (float)i, z = 0.035f * L * (float)(i % 3 - 1), reach = L * (0.62f - 0.03f * (float)i);
      const Vector3 p0{t.x + 0.04f * L, t.y + 0.05f * L, z}, p1{t.x - std::cos(a) * reach * 0.6f, t.y + std::sin(a) * reach * 1.25f, z * 2.f}, p2{p1.x - reach * 0.55f, p1.y + 0.02f * L, z * 3.f}, p3{p2.x - reach * 0.22f, p2.y - reach * 0.42f, z * 3.5f};
      const Color c = i & 1 ? p.tip : Color{28, 40, 44, 255};
      S.spike(p0, p1, 0.05f * L, 0.045f * L, BD_tail, c, 4);
      S.spike(p1, p2, 0.045f * L, 0.035f * L, BD_tail, c, 4);
      S.spike(p2, p3, 0.035f * L, 0.004f * L, BD_tail, c, 4);
    }
  } else {
    const float up = kind == BI_hen ? 0.30f * L : 0.f, w = p.fan * L * (flying ? 1.7f : 1.f);
    const Color c = kind == BI_gull ? p.belly : p.tip;
    feathers(S, {{t.x + 0.10f * L, t.y, 0.07f * L}, {t.x + 0.10f * L, t.y, -0.07f * L}, {t.x - p.tail * L, t.y + up, -w}, {t.x - p.tail * L, t.y + up, w}}, {p.back, p.back, c, c}, BD_tail, 0.012f * L);
  }

  // ---- wings
  for (int s = 0; s < 2; ++s) {
    const float sg = s ? -1.f : 1.f;
    if (!flying) {
      // folded along the flank, the tips over the rump
      const std::vector<Ring> wing = {{0.27f * L, y + 0.05f * L, 0.05f * L, 0.02f * L}, {0.16f * L, y + 0.05f * L, F * 0.62f * L, 0.055f * L}, {-0.14f * L, y + 0.05f * L, F * 0.60f * L, 0.055f * L},
                                      {-0.42f * L, y + 0.05f * L, F * 0.34f * L, 0.035f * L}, {-0.62f * L, y + 0.04f * L, 0.012f * L, 0.010f * L}};
      S.tube(wing, sg * F * 0.86f * L, 6, [&](int i, float) { return i >= 3 ? p.tip : p.wing; }, all(BD_body));
      continue;
    }
    const Vector3 a = J.at[s ? BD_wingL : BD_wingR], b = J.at[s ? BD_tipL : BD_tipR];
    const float c = p.chord * L, end = sg * (F * 0.75f + p.span) * L;
    const Color under = p.wing;
    feathers(S, {{a.x + c * 0.40f, a.y, a.z - sg * 0.08f * L}, {b.x + c * 0.46f, b.y, b.z}, {b.x - c * 0.52f, b.y, b.z}, {a.x - c * 0.62f, a.y, a.z - sg * 0.08f * L}}, {under, under, blend(p.wing, p.tip, 0.35f), blend(p.wing, p.tip, 0.2f)},
             s ? BD_wingL : BD_wingR, 0.016f * L);
    if (p.pointed) {
      feathers(S, {{b.x + c * 0.46f, b.y, b.z}, {b.x - c * 0.22f, b.y, end}, {b.x - c * 0.42f, b.y, end}, {b.x - c * 0.52f, b.y, b.z}}, {p.wing, p.tip, p.tip, blend(p.wing, p.tip, 0.3f)}, s ? BD_tipL : BD_tipR, 0.012f * L);
    } else {  // spread fingers
      for (int f = 0; f < 4; ++f) {
        const float x0 = b.x + c * (0.46f - 0.245f * (float)f), x1 = x0 - c * 0.245f, sweep = c * (0.05f - 0.13f * (float)f), out = b.z + (end - b.z) * (1.f - 0.09f * (float)(f * f) * 0.6f);
        feathers(S, {{x0, b.y, b.z}, {x0 + sweep, b.y, out}, {x1 + sweep + c * 0.05f, b.y, out}, {x1, b.y, b.z}}, {p.wing, p.tip, p.tip, blend(p.wing, p.tip, 0.4f)}, s ? BD_tipL : BD_tipR, 0.012f * L);
      }
    }
  }

  // ---- legs
  for (float sg : {1.f, -1.f}) {
    const float z = sg * F * 0.45f * L, thin = std::max(0.0035f, 0.018f * L);
    const Vector3 hip{-0.02f * L, y - F * 0.6f * L, z}, foot{0.0f, 0.012f * L, z};
    S.spike(hip, foot, thin * 1.7f, thin, BD_legs, p.feet, 5);
    for (float a : {-0.45f, 0.f, 0.45f, PI}) S.spike(foot, {foot.x + std::cos(a) * 0.17f * L, 0.004f * L, foot.z + std::sin(a) * 0.17f * L}, thin, thin * 0.4f, BD_legs, p.feet, 4);
  }
  return S.toMesh();
}

}  // namespace

bool BirdRenderer::init(std::string* err) {
  if (!lit_.load(kBeastVS, kBeastFS) || !depth_.load(kBeastVS, "")) {
    if (err) *err = "bird shader failed";
    return false;
  }
  bonesLoc_[0] = lit_.loc("uBones"), bonesLoc_[1] = depth_.loc("uBones"), tintLoc_ = lit_.loc("uTint");
  // plumage: faint rows of feathers
  const int n = 64;
  Image im = GenImageColor(n, n, WHITE);
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      const int row = x / 8, fx = x % 8, fy = (y + (row & 1) * 4) % 8;
      const float edge = std::hypot((float)fx - 7.f, (float)fy - 3.5f) > 6.5f ? 0.80f : 1.f;
      const unsigned char g = (unsigned char)(std::clamp(edge * (0.50f + 0.06f * hashFloat(row, (y + (row & 1) * 4) / 8, 12)), 0.f, 1.f) * 255.f);
      ((Color*)im.data)[y * n + x] = {g, g, g, 255};
    }
  ImageMipmaps(&im);
  tex_ = LoadTextureFromImage(im);
  SetTextureFilter(tex_, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(tex_, TEXTURE_WRAP_REPEAT);
  UnloadImage(im);
  mat_ = LoadMaterialDefault();
  mat_.maps[MATERIAL_MAP_DIFFUSE].texture = tex_;
  for (int k = 0; k < BI_COUNT; ++k)
    for (int f = 0; f < 2; ++f) meshes_[k][f] = sculptBird((BirdKind)k, f == 1);
  return true;
}

void BirdRenderer::unload() {
  for (auto& k : meshes_)
    for (Mesh& m : k) {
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

void BirdRenderer::begin(const Vector3& cam, const Vector3& forward, float time) {
  cam_ = cam, fwd_ = forward, time_ = time;
  queue_.clear();
}

void BirdRenderer::add(const Bird& b) {
  const Plumage p = plumage(b.kind);
  const float dx = b.pos.x - cam_.x, dy = b.y - cam_.y, dz = b.pos.y - cam_.z, d = std::sqrt(dx * dx + dy * dy + dz * dz);
  if (d > 50.f + 280.f * p.len * p.span) return;  // a speck
  const bool air = b.state == BS_fly || b.state == BS_soar, wings = air || (poultry(b.kind) && b.flapping > 0.5f);
  const float t = time_ + (float)(b.id % 977) * 0.71f;

  struct Turn { float pitch = 0, yaw = 0, roll = 0; } j[BD_COUNT];
  float bob = 0;
  bool legs = true;
  if (wings) {
    const float beat = std::sin(b.flap), amp = b.flapping * (b.kind == BI_gull ? 0.60f : 0.85f), glide = (1.f - b.flapping) * (b.kind == BI_gull ? 0.10f : 0.16f);
    const float up = glide + amp * beat, tip = -0.35f * (1.f - b.flapping) * (b.kind == BI_gull ? 0.6f : -0.2f) + amp * 0.85f * std::sin(b.flap - 1.1f);
    j[BD_wingR].roll = -up, j[BD_tipR].roll = -tip;  // to roll right is to drop the right wing
    j[BD_wingL].roll = up, j[BD_tipL].roll = tip;
    j[BD_body].pitch = std::clamp(b.climb * 0.12f, -0.5f, 0.6f) + (air && b.speed < 4.f ? 0.5f : 0.f);  // brakes with the body upright
    j[BD_body].roll = b.bank;
    j[BD_head].pitch = -j[BD_body].pitch * 0.7f;
    bob = -0.10f * p.len * beat * b.flapping;
    legs = !air || b.speed < 4.f;
  } else {
    j[BD_body].pitch = p.upright;
    j[BD_head].pitch = -p.upright * 0.92f;
    // quick turns of the head, still in between
    const float look = std::floor(t * 1.1f);
    j[BD_head].yaw = (hashFloat((int)look, (int)(b.id & 1023), 3) - 0.5f) * (b.kind == BI_owl ? 2.8f : 1.5f);
    if (b.state == BS_ground && !b.afloat && b.speed == 0.f && b.sinceCall > 0.8f && hashFloat((int)std::floor(t * 0.45f), (int)(b.id & 1023), 9) < 0.6f) {
      const float peck = std::pow(std::max(0.f, std::sin(t * 7.f)), 2.f);  // at the ground
      j[BD_body].pitch = -0.55f - 0.15f * peck, j[BD_head].pitch = -0.50f - 0.45f * peck, j[BD_head].yaw = 0;
    }
    if (b.speed > 0.f) {
      if (b.kind == BI_songbird) bob = 0.35f * p.len * std::fabs(std::sin(t * 9.f));  // hops
      else j[BD_head].pitch += 0.18f * std::sin(t * 11.f), j[BD_body].roll = 0.07f * std::sin(t * 9.f), j[BD_legs].pitch = 0.35f * std::sin(t * 9.f);
    }
    if (b.state == BS_sleep) j[BD_head].yaw = 0.f, j[BD_head].pitch = -p.upright - 0.35f;
    if (b.state == BS_sleep || b.afloat) bob = -(p.legs + 0.04f) * p.len + (b.afloat ? 0.02f * std::sin(t * 1.7f) : 0.f), legs = false;  // sits on its feet
  }
  if (b.sinceCall < 0.7f) {  // throws up its head
    const float k = std::sin(std::min(1.f, b.sinceCall / 0.7f) * PI);
    j[BD_head].pitch += (b.kind == BI_rooster ? 0.75f : 0.40f) * k, j[BD_head].yaw *= 1.f - k;
    if (b.kind == BI_rooster && !wings) j[BD_body].pitch += 0.35f * k;
  }

  Queued q;
  q.mesh = &meshes_[b.kind][wings ? 1 : 0];
  q.distance = d;
  q.visible = d < 3.f || dx * fwd_.x + dy * fwd_.y + dz * fwd_.z > -1.f;
  q.tint = 0.90f + 0.20f * (float)(hash64(b.id) & 255) / 255.f;
  static const int kUp[BD_COUNT] = {-1, BD_body, BD_body, BD_body, BD_wingR, BD_body, BD_wingL, -1};
  const Joints J = jointsOf(b.kind);
  for (int k = 0; k < BD_COUNT; ++k) {
    const Vector3 v = J.at[k];
    const Matrix turn = MatrixMultiply(MatrixMultiply(MatrixRotateX(j[k].roll), MatrixRotateZ(j[k].pitch)), MatrixRotateY(-j[k].yaw));
    const Matrix m = MatrixMultiply(MatrixMultiply(MatrixTranslate(-v.x, -v.y, -v.z), turn), MatrixTranslate(v.x, v.y, v.z));
    q.bones[k] = kUp[k] < 0 ? m : MatrixMultiply(m, q.bones[kUp[k]]);
  }
  if (!legs) q.bones[BD_legs] = MatrixMultiply(MatrixMultiply(MatrixTranslate(-J.at[BD_legs].x, -J.at[BD_legs].y, 0), MatrixScale(0.01f, 0.01f, 0.01f)), MatrixTranslate(J.at[BD_legs].x, J.at[BD_legs].y, 0));  // tucked away
  const float size = 0.94f + 0.12f * (float)(hash64(b.id + 7) & 255) / 255.f;
  Matrix place = MatrixMultiply(MatrixScale(size, size, size), MatrixRotateY(-b.yaw));
  place = MatrixMultiply(place, MatrixTranslate(dx, dy + bob, dz));
  for (Matrix& m : q.bones) m = MatrixMultiply(m, place);
  queue_.push_back(q);
}

void BirdRenderer::drawList(LitShader& sh, bool shadow) {
  mat_.shader = sh.sh;
  for (const Queued& q : queue_) {
    if (shadow ? q.distance > 45.f : !q.visible) continue;
    rlEnableShader(sh.sh.id);  // DrawMesh leaves no shader bound
    rlSetUniformMatrices(bonesLoc_[shadow ? 1 : 0], q.bones, BD_COUNT);
    if (!shadow) rlSetUniform(tintLoc_, &q.tint, SHADER_UNIFORM_FLOAT, 1);
    DrawMesh(*q.mesh, mat_, MatrixIdentity());
  }
}

void BirdRenderer::drawShadow(const SceneLight& s, int cascade) {
  if (queue_.empty()) return;
  depth_.use(s, cascade);
  drawList(depth_, true);
}

void BirdRenderer::draw(const SceneLight& s) {
  if (queue_.empty()) return;
  lit_.use(s);
  drawList(lit_, false);
}
