#include "game/lamps.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "raymath.h"
#include "rlgl.h"

namespace {

constexpr int kLitWidth = 64;       // of the texture with a pixel per tag; kWallFS in render.cpp knows it
constexpr int kMaxFlames = 2000;

const Vector3 kLantern{2.2f, 1.36f, 0.60f}, kCandle{1.55f, 0.96f, 0.44f}, kFire{2.5f, 1.22f, 0.42f};

const char* kFlameVS =
    "out float vKind;\n"
    "out float vSeed;\n"
    "void main(){\n"
    "  vRel = vertexPosition;\n"
    "  vUv = vertexTexCoord;\n"
    "  vNormal = vertexNormal;\n"
    "  vColor = vertexColor;\n"
    "  vKind = vertexNormal.x, vSeed = vertexNormal.y;\n"
    "  gl_Position = uVP * vec4(vRel, 1.0);\n"
    "}\n";

const char* kFlameFS =
    "in float vKind;\n"
    "in float vSeed;\n"
    "float hash(vec2 p){ return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }\n"
    "float noise(vec2 p){ vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y); }\n"
    "void main(){\n"
    "  vec2 q = vUv * 2.0 - 1.0;\n"
    "  vec3 col;\n"
    "  if (vKind < 0.5) {\n"
    "    float a = max(1.0 - length(q), 0.0);\n"
    "    col = vColor.rgb * a * a * (0.35 + 0.65 * a);\n"
    "  } else {\n"
    "    float y = vUv.y, t = uTime * 2.2 + vSeed;\n"
    "    float sway = (noise(vec2(q.x * 1.5 + vSeed, y * 2.2 - t)) - 0.5) * 1.1 * y + (noise(vec2(q.x * 4.0, y * 5.0 - t * 1.9)) - 0.5) * 0.5 * y;\n"
    "    float w = 0.62 * pow(max(1.0 - y, 0.0), 0.75) * smoothstep(-0.08, 0.16, y);\n"
    "    float in_ = 1.0 - abs(q.x + sway) / max(w, 0.001);\n"
    "    if (in_ <= 0.0) discard;\n"
    "    col = vColor.rgb * mix(vec3(0.75, 0.22, 0.04), vec3(1.0, 0.78, 0.38), smoothstep(0.0, 0.75, in_ - 0.3 * y)) * smoothstep(0.0, 0.25, in_);\n"
    "  }\n"
    "  finalColor = vec4(col * (1.0 - airBetween(vRel)), 1.0);\n"
    "}\n";

float smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

}  // namespace

bool upstairsShown(const Building& b, const Vector3& cam) {
  return b.twoFloors() && dist({b.x, b.y}, {cam.x, cam.z}) < 0.5f * std::sqrt(b.w * b.w + b.d * b.d) + 9.f;
}

std::vector<RoomLamp> lampsInside(const Building& b) {
  std::vector<RoomLamp> out;
  const bool forge = b.spriteName == "forge" || b.spriteName == "grand_forge";
  std::vector<int> candles(b.rooms.size(), 0);
  auto wanted = [&](int r) {
    const Room& m = b.rooms[(size_t)r];
    return std::clamp((int)std::lround((m.u1 - m.u0) * (m.v1 - m.v0) / 22.f), 1, 6);
  };
  for (auto& f : b.furniture) {
    const int r = f.room;
    if (f.type == FU_hearth) out.push_back({forge ? LampKind::Forge : LampKind::Hearth, r, f.u, f.v, 0.62f});
    if (f.type == FU_altar)
      for (int side = -1; side <= 1; side += 2) out.push_back({LampKind::Candle, r, f.u + side * 0.7f, f.v, 1.47f, true}), ++candles[(size_t)r];
    const float top = f.type == FU_table ? 0.79f : (f.type == FU_desk ? 0.80f : (f.type == FU_counter ? 1.01f : (f.type == FU_workbench ? 0.92f : 0.f)));
    if (top <= 0.f || candles[(size_t)r] >= wanted(r)) continue;
    ++candles[(size_t)r];
    out.push_back({LampKind::Candle, r, f.u + 0.03f, f.v + (f.d > 0.55f ? -0.17f : 0.f), top + 0.20f});
  }
  // what the furniture has no room for hangs from the ceiling
  for (int r = 0; r < (int)b.rooms.size(); ++r) {
    const Room& m = b.rooms[(size_t)r];
    const int n = m.type == RM_chamber || m.type == RM_cell ? (candles[(size_t)r] ? 0 : 1) : wanted(r) - candles[(size_t)r];
    const bool alongU = m.u1 - m.u0 > m.v1 - m.v0;
    for (int k = 0; k < n; ++k) {
      const float t = ((float)k + 0.5f) / (float)n;
      out.push_back({LampKind::Hanging, r, alongU ? Lerp(m.u0, m.u1, t) : (m.u0 + m.u1) * 0.5f, alongU ? (m.v0 + m.v1) * 0.5f : Lerp(m.v0, m.v1, t), std::min(ceilingHeight(b, m.floor) - 0.52f, 2.75f)});
    }
  }
  return out;
}

bool Lamps::init(std::string* err) {
  if (!shader_.load(kFlameVS, kFlameFS)) {
    if (err) *err = "flame shader failed";
    return false;
  }
  mat_ = LoadMaterialDefault();
  mat_.shader = shader_.sh;
  const int V = kMaxFlames * 4;
  mesh_.vertexCount = V, mesh_.triangleCount = kMaxFlames * 2;
  mesh_.vertices = (float*)MemAlloc(sizeof(float) * 3 * V);
  mesh_.normals = (float*)MemAlloc(sizeof(float) * 3 * V);
  mesh_.texcoords = (float*)MemAlloc(sizeof(float) * 2 * V);
  mesh_.colors = (unsigned char*)MemAlloc(4 * V);
  mesh_.indices = (unsigned short*)MemAlloc(sizeof(unsigned short) * 6 * kMaxFlames);
  for (int i = 0; i < kMaxFlames; ++i) {
    static const int k[6] = {0, 1, 2, 0, 2, 3};
    static const float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    for (int j = 0; j < 6; ++j) mesh_.indices[i * 6 + j] = (unsigned short)(i * 4 + k[j]);
    std::copy(uv, uv + 8, mesh_.texcoords + i * 8);
  }
  UploadMesh(&mesh_, true);
  glow_.assign((size_t)kGlowSize * kGlowSize * 4, 0.f);
  glowTex_.id = rlLoadTexture(glow_.data(), kGlowSize, kGlowSize, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
  glowTex_.width = glowTex_.height = kGlowSize, glowTex_.mipmaps = 1, glowTex_.format = PIXELFORMAT_UNCOMPRESSED_R32G32B32A32;
  SetTextureFilter(glowTex_, TEXTURE_FILTER_BILINEAR);
  SetTextureWrap(glowTex_, TEXTURE_WRAP_CLAMP);
  return glowTex_.id != 0;
}

void Lamps::unload() {
  if (mesh_.vboId) UnloadMesh(mesh_);
  mesh_ = {};
  if (mat_.maps) MemFree(mat_.maps);
  mat_ = {};
  shader_.unload();
  for (Texture2D* t : {&litTex_, &glowTex_}) {
    if (t->id) UnloadTexture(*t);
    *t = {};
  }
}

void Lamps::setWorld(const World& w) {
  world_ = &w;
  int tags = (int)w.buildings.size() * 2 + 1;
  firstLantern_.clear();
  for (auto& s : w.settlements) {
    firstLantern_.push_back(tags);
    tags += (int)s.lanterns.size();
  }
  if ((int)lit_.size() == tags) return;
  lit_.assign((size_t)tags, 0.f);
  lit_[0] = 1.f;
  lastUp_.assign(w.buildings.size() * 2, INT32_MIN / 2);
  minute_ = -1;
  if (litTex_.id) UnloadTexture(litTex_);
  const int rows = tags / kLitWidth + 1;
  litPixels_.assign((size_t)rows * kLitWidth, 0);
  litTex_.id = rlLoadTexture(litPixels_.data(), kLitWidth, rows, RL_PIXELFORMAT_UNCOMPRESSED_GRAYSCALE, 1);
  litTex_.width = kLitWidth, litTex_.height = rows, litTex_.mipmaps = 1, litTex_.format = PIXELFORMAT_UNCOMPRESSED_GRAYSCALE;
  SetTextureFilter(litTex_, TEXTURE_FILTER_POINT);
}

float Lamps::flicker(float seed, float depth) const {
  const float t = time_ + seed * 7.31f;
  return 1.f + depth * (0.5f * std::sin(t * 9.1f) + 0.3f * std::sin(t * 14.7f + 1.3f) + 0.35f * std::sin(t * 3.7f + seed));
}

void Lamps::update(const Sim& sim, const Crowd& crowd, const Vector3& cam, int camBuilding, int camFloor, const SceneLight& s, float dt) {
  const World& w = *world_;
  cam_ = cam, time_ = s.time, dark_ = s.night;
  out_.clear(), in_.clear(), flames_.clear();
  const float cell = kGlowSpan / kGlowSize;
  glowMid_ = {std::floor(cam.x / cell) * cell, std::floor(cam.z / cell) * cell};

  // who is up, and where
  const bool jumped = minute_ < 0 || std::abs(sim.minute() - minute_) > 60;
  if (sim.minute() != minute_) {
    minute_ = sim.minute();
    if (jumped) std::fill(lastUp_.begin(), lastUp_.end(), INT32_MIN / 2);
    const bool evening = sim.hour() >= 17 || sim.hour() < 8;
    auto up = [&](int building, int floor) { lastUp_[(size_t)buildingTag(building, floor) - 1] = minute_; };
    body_.assign(sim.agents.size(), 0);
    for (auto& b : crowd.bodies()) {
      body_[(size_t)b.agent] = 1;
      if (b.building >= 0 && !b.lying) up(b.building, b.floor);
    }
    for (size_t i = 0; i < sim.agents.size(); ++i) {
      const Agent& a = sim.agents[i];
      if (!a.alive || a.activity == ACT_sleep) continue;
      if (!body_[i] && a.room >= 0 && a.locBuilding >= 0) up(a.locBuilding, sim.floorOf(a));
      if (!evening || a.homeB < 0) continue;
      up(a.homeB, 0);  // a light is left on for those still out
      if (sim.hour() >= 17 && hash2(a.homeB, 0, 7304) % 5 < 2) up(a.homeB, 1);  // and in some houses in the bedroom
    }
  }
  const float k = jumped ? 1.f : std::min(1.f, dt * 2.2f);
  for (size_t i = 0; i < lastUp_.size(); ++i) {
    const int linger = (int)(hash2((int)i, 0, 7303) % 50);  // not every house goes dark at the same stroke of the clock
    lit_[i + 1] += ((minute_ - lastUp_[i] <= linger ? 1.f : 0.f) - lit_[i + 1]) * k;
  }
  for (auto& t : w.settlements)
    for (size_t i = 0; i < t.lanterns.size(); ++i) {
      float& l = lit_[(size_t)lanternTag(t.id, (int)i)];
      l += ((t.lanterns[i].lit ? 1.f : 0.f) - l) * k;
    }

  // ---- outdoors
  constexpr float kSeen = 1750.f;  // as far as the houses, see RenderTuning
  for (auto& t : w.settlements) {
    if (dist(t.center, {cam.x, cam.z}) > t.radius * 1.6f + kSeen) continue;
    for (size_t i = 0; i < t.lanterns.size(); ++i) {
      const float on = lit_[(size_t)lanternTag(t.id, (int)i)];
      if (on < 0.01f) continue;
      const Vec2 at = t.lanterns[i].pos;
      const float d = dist(at, {cam.x, cam.z});
      if (d > kSeen) continue;
      const float seed = hashFloat((int)i, t.id, 7301), f = flicker(seed * 40.f, 0.05f) * on;
      Lamp l;
      l.pos = {at.x, w.surfaceAt(at.x, at.y) + kLanternHeight, at.y};
      l.col = Vector3Scale(kLantern, f * smooth(0.f, 0.15f, dark_));
      l.reach = 16.f;
      l.rank = d;
      if (d < 150.f) out_.push_back(l);
      const float wide = std::max(1.5f, d * 0.021f), haze = (0.25f + 0.45f * dark_) * f * smooth(kSeen, kSeen * 0.75f, d);
      flames_.push_back({l.pos, Vector3Scale({1.0f, 0.62f, 0.27f}, haze), wide, wide, 0.f, seed});
      if (d < 45.f) flames_.push_back({Vector3Add(l.pos, {0, -0.02f, 0}), {f, f, f}, 0.10f, 0.19f, 1.f, seed * 90.f});
    }
  }

  // ---- indoors, and what falls out into the street
  std::vector<int> ids;
  w.buildingsNear(cam.x, cam.z, 150.f, ids);
  for (int bi : ids) {
    const Building& b = w.buildings[(size_t)bi];
    if (b.rooms.empty()) continue;
    const float d = dist({b.x, b.y}, {cam.x, cam.z}), out = std::max(lit_[(size_t)buildingTag(bi)], 0.45f * lit_[(size_t)buildingTag(bi, 1)]);
    if (out > 0.02f && dark_ > 0.05f) {  // through the windows and the door
      const Vec2 p = b.toWorld(0.f, b.d * 0.5f + 1.3f);
      Lamp l;
      l.pos = {p.x, b.floorY + 1.4f, p.y};
      l.col = Vector3Scale({1.15f, 0.70f, 0.32f}, out * dark_);
      l.reach = 3.f + b.w * 0.42f;
      splat(l, 1.f);
    }
    if (d > 64.f) continue;  // no room further off is drawn
    int n = 0;
    const bool upstairs = upstairsShown(b, cam);
    for (const RoomLamp& r : lampsInside(b)) {
      const Room& m = b.rooms[(size_t)r.room];
      if (m.floor > 0 && !upstairs) continue;
      const float on = lit_[(size_t)buildingTag(bi, m.floor)], y0 = floorLevel(b, m.floor);
      const Vec2 p = b.toWorld(r.u, r.v), mid = b.toWorld((m.u0 + m.u1) * 0.5f, (m.v0 + m.v1) * 0.5f);
      const float seed = hashFloat(bi, n++, 7302);
      const bool fire = r.kind == LampKind::Hearth || r.kind == LampKind::Forge;
      // a fire is banked when nobody is up; candles are put out, and by day most are not needed
      const float level = fire ? 0.16f + 0.84f * on : std::max(on, r.always ? 0.8f : 0.f) * (0.30f + 0.70f * dark_);
      const float f = level * flicker(seed * 40.f, fire ? 0.13f : 0.06f);
      if (level < 0.01f) continue;
      Lamp l;
      l.pos = {p.x, y0 + r.y + (fire ? 0.25f : 0.05f), p.y};
      l.col = Vector3Scale(fire ? kFire : kCandle, f * (r.kind == LampKind::Forge ? 1.35f : 1.f));
      l.reach = r.always ? 12.f : (fire ? 10.f : 8.5f);
      l.building = bi;
      l.room = {std::cos(b.rot), std::sin(b.rot), (m.u1 - m.u0) * 0.5f, (m.v1 - m.v0) * 0.5f};
      l.at = {mid.x, mid.y, y0, y0 + ceilingHeight(b, m.floor)};
      const bool here = bi == camBuilding && m.floor == camFloor;
      l.rank = dist(p, {cam.x, cam.z}) * (here ? 0.25f : 1.f) + (here ? 0.f : 3.f);
      in_.push_back(l);
      if (fire) {
        const float big = r.kind == LampKind::Forge ? 1.35f : 1.f;
        for (int q = -1; q <= 1; ++q) {
          const Vec2 c = b.toWorld(r.u + (float)q * 0.21f * big, r.v);
          const float h = (q ? 0.42f : 0.62f) * big * (0.35f + 0.65f * on);
          flames_.push_back({{c.x, y0 + 0.46f + h * 0.5f, c.y}, Vector3Scale({1, 1, 1}, 0.5f + 0.5f * on), 0.34f * big, h, 1.f, seed * 90.f + (float)q * 3.f});
        }
        flames_.push_back({l.pos, Vector3Scale({0.62f, 0.28f, 0.08f}, 0.5f * f), 1.9f * big, 1.6f * big, 0.f, seed});
      } else {
        const Vector3 at{p.x, y0 + r.y, p.y};
        flames_.push_back({at, Vector3Scale({1, 1, 1}, std::min(1.f, std::max(on, r.always ? 1.f : 0.f) * 1.2f)), 0.055f, 0.12f, 1.f, seed * 90.f});
        flames_.push_back({at, Vector3Scale({0.75f, 0.45f, 0.17f}, 0.55f * f), 0.75f, 0.75f, 0.f, seed});
      }
    }
  }
}

Lamps::Lamp Lamps::underground(const Vector3& at, const Vector3& col, float reach) const {
  Lamp l;
  l.pos = at, l.col = col, l.reach = reach;
  l.room = {1.f, 0.f, 1000.f, 1000.f};  // no walls to keep it in
  l.at = {at.x, at.z, at.y - 1000.f, at.y + 1000.f};
  l.rank = Vector3Distance(at, cam_);
  return l;
}

void Lamps::torch(const Vector3& at) { in_.push_back(underground(at, Vector3Scale(kLantern, 1.25f * flicker(3.f, 0.05f)), 19.f)); }

void Lamps::glow(const Vector3& at, const Vector3& col, float reach) { in_.push_back(underground(at, col, reach)); }

void Lamps::carry(const Vector3& flame) {
  const float seed = std::fmod(std::fabs(flame.x + flame.z) * 0.01f, 1.f);
  Lamp l;
  l.pos = flame;
  l.col = Vector3Scale(kLantern, 0.62f * flicker(3.f, 0.06f) * smooth(0.f, 0.5f, dark_));
  l.reach = 10.f;
  l.rank = Vector3Distance(flame, cam_);
  out_.push_back(l);
  const float wide = std::max(0.9f, l.rank * 0.012f);
  flames_.push_back({flame, Vector3Scale({0.62f, 0.38f, 0.16f}, 0.2f + 0.8f * dark_), wide, wide, 0.f, seed});
}

// Adds a lamp to the glow map. `share` is the part of its light that is not cast by the shaders themselves.
void Lamps::splat(const Lamp& l, float share) {
  const float cell = kGlowSpan / kGlowSize;
  const float cx = (l.pos.x - glowMid_.x) / cell + kGlowSize * 0.5f, cz = (l.pos.z - glowMid_.y) / cell + kGlowSize * 0.5f, r = l.reach / cell;
  for (int z = std::max(0, (int)(cz - r)); z <= std::min(kGlowSize - 1, (int)(cz + r)); ++z)
    for (int x = std::max(0, (int)(cx - r)); x <= std::min(kGlowSize - 1, (int)(cx + r)); ++x) {
      const float dx = ((float)x + 0.5f - cx) * cell, dz = ((float)z + 0.5f - cz) * cell, d2 = dx * dx + dz * dz + 4.f;
      const float k = 1.f - d2 / (l.reach * l.reach + 4.f);
      if (k <= 0.f) continue;
      const float e = share * k * k / (1.f + 25.f * d2 / (l.reach * l.reach));
      float* p = &glow_[((size_t)z * kGlowSize + (size_t)x) * 4];
      const Vector3 c = Vector3Scale(l.col, e);
      p[0] += c.x, p[1] += c.y, p[2] += c.z;
      p[3] += (c.x + c.y + c.z) * (l.pos.y - cam_.y - 1.f);
    }
}

void Lamps::finish(SceneLight& s, const Vector3& forward) {
  constexpr float kNear = 48.f;  // beyond this the glow map does for every street lantern

  auto nearer = [](const Lamp& a, const Lamp& b) { return a.rank < b.rank; };
  for (int set = 0; set < 2; ++set) {
    std::vector<Lamp>& v = set ? in_ : out_;
    // light that falls only behind the camera costs time and is never seen
    std::erase_if(v, [&](const Lamp& l) { return Vector3DotProduct(Vector3Subtract(l.pos, s.cam), forward) < -l.reach; });
    std::sort(v.begin(), v.end(), nearer);
    int n = std::min(kLamps, (int)v.size());
    // towards the last of them a lamp is handed over to the glow map, so that none is seen to go out
    const float reach = (int)v.size() > kLamps ? std::min(kNear, v[kLamps].rank) : kNear;
    while (!set && n > 0 && v[(size_t)n - 1].rank >= reach) --n;
    for (int i = 0; i < n; ++i) {
      const Lamp& l = v[(size_t)i];
      const float own = set ? 1.f : 1.f - smooth(0.7f, 1.f, l.rank / reach);
      const int k = set * kLamps + i;
      const Vector3 rel = Vector3Subtract(l.pos, s.cam);
      s.lampPos[k] = {rel.x, rel.y, rel.z, l.reach};
      s.lampCol[k] = Vector3Scale(l.col, own);
      s.lampRoom[k] = l.room;
      s.lampAt[k] = {l.at.x - s.cam.x, l.at.y - s.cam.z, l.at.z - s.cam.y, l.at.w - s.cam.y};
      if (own < 1.f) splat(l, 1.f - own);
    }
    if (!set)
      for (size_t i = (size_t)n; i < v.size(); ++i) splat(v[i], 1.f);
    s.lampCount[set] = n;
  }
  s.glowAt = {glowMid_.x - s.cam.x, glowMid_.y - s.cam.z};
  rlUpdateTexture(glowTex_.id, 0, 0, kGlowSize, kGlowSize, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, glow_.data());
  std::fill(glow_.begin(), glow_.end(), 0.f);
  bool changed = false;
  for (size_t i = 0; i < lit_.size(); ++i) {
    const unsigned char c = (unsigned char)(std::clamp(lit_[i], 0.f, 1.f) * 255.f + 0.5f);
    changed |= litPixels_[i] != c;
    litPixels_[i] = c;
  }
  if (changed) rlUpdateTexture(litTex_.id, 0, 0, litTex_.width, litTex_.height, RL_PIXELFORMAT_UNCOMPRESSED_GRAYSCALE, litPixels_.data());
}

void Lamps::bindTextures() const {
  rlActiveTextureSlot(kLitSlot);
  rlEnableTexture(litTex_.id);
  rlActiveTextureSlot(kGlowSlot);
  rlEnableTexture(glowTex_.id);
  rlActiveTextureSlot(0);
}

void Lamps::draw(const SceneLight& s, const Vector3& right, const Vector3& up) {
  const int n = std::min(kMaxFlames, (int)flames_.size());
  if (n == 0) return;
  for (int i = 0; i < n; ++i) {
    const Flame& f = flames_[(size_t)i];
    Vector3 c = Vector3Subtract(f.pos, s.cam);
    const float d = Vector3Length(c);
    if (f.kind < 0.5f) c = Vector3Scale(c, std::max(0.f, 1.f - std::min(0.35f, d * 0.3f) / std::max(d, 0.01f)));  // in front of what it hangs on
    const Vector3 rx = Vector3Scale(right, f.w * 0.5f), uy = Vector3Scale(f.kind < 0.5f ? up : Vector3{0, 1, 0}, f.h * 0.5f);
    const Vector3 p[4] = {Vector3Subtract(Vector3Subtract(c, rx), uy), Vector3Subtract(Vector3Add(c, rx), uy), Vector3Add(Vector3Add(c, rx), uy), Vector3Add(Vector3Subtract(c, rx), uy)};
    for (int k = 0; k < 4; ++k) {
      float *v = &mesh_.vertices[(i * 4 + k) * 3], *nr = &mesh_.normals[(i * 4 + k) * 3];
      v[0] = p[k].x, v[1] = p[k].y, v[2] = p[k].z;
      nr[0] = f.kind, nr[1] = f.seed, nr[2] = 0;
      unsigned char* q = &mesh_.colors[(i * 4 + k) * 4];
      q[0] = (unsigned char)(std::clamp(f.col.x, 0.f, 1.f) * 255), q[1] = (unsigned char)(std::clamp(f.col.y, 0.f, 1.f) * 255);
      q[2] = (unsigned char)(std::clamp(f.col.z, 0.f, 1.f) * 255), q[3] = 255;
    }
  }
  UpdateMeshBuffer(mesh_, 0, mesh_.vertices, n * 12 * (int)sizeof(float), 0);
  UpdateMeshBuffer(mesh_, 2, mesh_.normals, n * 12 * (int)sizeof(float), 0);
  UpdateMeshBuffer(mesh_, 3, mesh_.colors, n * 16, 0);
  mesh_.triangleCount = n * 2;
  rlDrawRenderBatchActive();
  rlDisableDepthMask();
  rlSetBlendMode(RL_BLEND_ADDITIVE);
  shader_.use(s);
  DrawMesh(mesh_, mat_, MatrixIdentity());
  rlSetBlendMode(RL_BLEND_ALPHA);
  rlEnableDepthMask();
}

Vector3 Lamps::lightAt(const SceneLight& s, const Vector3& p, bool indoors) const {
  Vector3 l = indoors ? s.inside : Vector3Add(Vector3Lerp(s.ground, s.sky, 0.6f), Vector3Scale(s.sun, 0.45f));
  const Vector3 rel = Vector3Subtract(p, s.cam);
  const int a = indoors ? kLamps : 0, b = a + s.lampCount[indoors ? 1 : 0];
  for (int i = a; i < b; ++i) {
    const Vector4& q = s.lampPos[i];
    if (indoors && (rel.y < s.lampAt[i].z || rel.y > s.lampAt[i].w)) continue;  // on another floor
    const float d2 = Vector3DistanceSqr(rel, {q.x, q.y, q.z}), k = 1.f - d2 / (q.w * q.w);
    if (k > 0.f) l = Vector3Add(l, Vector3Scale(s.lampCol[i], 0.6f * k * k / (1.f + 25.f * d2 / (q.w * q.w))));
  }
  return l;
}
