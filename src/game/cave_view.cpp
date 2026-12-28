#include "game/cave_view.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "raymath.h"
#include "rlgl.h"

namespace {

const char* kCaveVS =
    "void main(){\n"
    "  vRel = vertexPosition - uCam;\n"
    "  vUv = vertexTexCoord;\n"  // x: how much daylight gets here, y: metres below the hillside
    "  vNormal = vertexNormal;\n"
    "  vColor = vertexColor;\n"  // alpha 0: rock; 1: shines in its colour
    "  gl_Position = uVP * vec4(vRel, 1.0);\n"
    "}\n";

const char* kCaveFS =
    "uniform sampler2D detail0;\n"
    "void main(){\n"
    "  if (vUv.y < -0.12) discard;\n"  // where the vault would stand out of the hill
    "  vec3 n = normalize(vNormal);\n"
    "  if (vColor.a > 0.5) { finalColor = vec4(finish(vColor.rgb * (0.65 + 0.35 * n.y), vRel), 1.0); return; }\n"
    "  vec3 p = vRel + mod(uCam, 64.0), k = pow(abs(n), vec3(4.0));\n"
    "  k /= k.x + k.y + k.z;\n"
    "  float fine = k.x * texture(detail0, p.zy * 0.25).g + k.y * texture(detail0, p.xz * 0.25).g + k.z * texture(detail0, p.xy * 0.25).g;\n"
    "  float wide = k.x * texture(detail0, p.zy * 0.0625).g + k.y * texture(detail0, p.xz * 0.0625).g + k.z * texture(detail0, p.xy * 0.0625).g;\n"
    "  float trodden = smoothstep(0.70, 0.92, n.y);\n"
    "  fine = mix(fine, texture(detail0, p.xz * 0.25).b, trodden * 0.8);\n"
    "  vec3 base = mix(vec3(0.44, 0.42, 0.40), vec3(0.42, 0.36, 0.28), trodden) * vColor.rgb * (0.35 + 0.80 * fine + 0.45 * wide);\n"
    "  vec3 l = uInside * (0.8 + 0.3 * n.y) + lampsOn(n, vRel, 0.35);\n"
    "  if (vUv.x > 0.003) {\n"
    "    float d = max(dot(n, uSunDir), 0.0);\n"
    "    l += vUv.x * (mix(uGround, uSky, n.y * 0.5 + 0.5) + (d > 0.0 ? uSun * d * shadowAt(vRel, n) : vec3(0.0)));\n"
    "  }\n"
    "  finalColor = vec4(finish(base * l, vRel), 1.0);\n"
    "}\n";

float noise3(float x, float y, float z) {
  const int xi = (int)std::floor(x), yi = (int)std::floor(y), zi = (int)std::floor(z);
  auto s = [](float t) { return t * t * (3 - 2 * t); };
  const float u = s(x - (float)xi), v = s(y - (float)yi), w = s(z - (float)zi);
  auto layer = [&](int k) {
    const uint64_t seed = 5100 + (uint64_t)(uint32_t)k * 7919;
    const float a = hashFloat(xi, yi, seed), b = hashFloat(xi + 1, yi, seed), c = hashFloat(xi, yi + 1, seed), d = hashFloat(xi + 1, yi + 1, seed);
    return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v;
  };
  return layer(zi) * (1 - w) + layer(zi + 1) * w;
}

float dayAt(float way) { return way < 0.f ? 1.f : std::exp(-way / 7.f); }

struct Shape {  // triangles being put together
  std::vector<float> pos, nor, uv;
  std::vector<unsigned char> col;
  std::vector<unsigned short> idx;
  int vertex(Vector3 p, Vector3 n, float day, float below, Color c) {
    pos.insert(pos.end(), {p.x, p.y, p.z});
    nor.insert(nor.end(), {n.x, n.y, n.z});
    uv.insert(uv.end(), {day, below});
    col.insert(col.end(), {c.r, c.g, c.b, c.a});
    return (int)pos.size() / 3 - 1;
  }
  void triangle(int a, int b, int c) { idx.insert(idx.end(), {(unsigned short)a, (unsigned short)b, (unsigned short)c}); }
  // A lump: a ball pushed out of shape; `top` < 1 flattens it.
  void lump(Vector3 at, float r, float top, float rough, float day, float below, Color c, float seed) {
    const int rings = 6, sides = 9, first = (int)pos.size() / 3;
    for (int i = 0; i <= rings; ++i)
      for (int j = 0; j <= sides; ++j) {
        const float a = PI * (float)i / (float)rings, b = 2.f * PI * (float)(j % sides) / (float)sides;
        const Vector3 n{std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)};
        const float k = r * (1.f - rough + 2.f * rough * noise3(n.x * 1.6f + seed, n.y * 1.6f, n.z * 1.6f));
        vertex({at.x + n.x * k, at.y + n.y * k * top, at.z + n.z * k}, n, day, below, c);
      }
    for (int i = 0; i < rings; ++i)
      for (int j = 0; j < sides; ++j) {
        const int a = first + i * (sides + 1) + j, b = a + sides + 1;
        triangle(a, a + 1, b), triangle(a + 1, b + 1, b);
      }
  }
};

}  // namespace

bool CaveRenderer::init(std::string* err) {
  if (!shader_.load(kCaveVS, kCaveFS)) {
    if (err) *err = "cave shader failed";
    return false;
  }
  const int detail = 14;  // bound by drawWorld
  SetShaderValue(shader_.sh, shader_.loc("detail0"), &detail, SHADER_UNIFORM_INT);
  mat_ = LoadMaterialDefault();
  mat_.shader = shader_.sh;
  return true;
}

void CaveRenderer::unload() {
  for (auto& [id, b] : built_) UnloadMesh(b.rock);
  built_.clear();
  if (mat_.maps) MemFree(mat_.maps);
  mat_ = {};
  shader_.unload();
}

void CaveRenderer::setWorld(const World& w) {
  for (auto& [id, b] : built_) UnloadMesh(b.rock);
  built_.clear();
  world_ = &w;
}

void CaveRenderer::update(const Vector3& cam) {
  if (!world_) return;
  int next = -1;
  float nearest = kReach;
  for (int i = 0; i < (int)world_->caves.size(); ++i) {
    const Cave& c = world_->caves[(size_t)i];
    const float d = std::hypot(c.mouthX - cam.x, c.mouthY - cam.z);
    auto it = built_.find(i);
    if (it != built_.end() && d > kReach * 1.3f) UnloadMesh(it->second.rock), built_.erase(it);
    else if (it == built_.end() && d < nearest) nearest = d, next = i;
  }
  if (next >= 0 && (int)built_.size() < kMouths) build(world_->caves[(size_t)next], built_[next]);  // one in a frame
}

bool CaveRenderer::mouthWithin(float x, float z, float radius) const {
  return std::any_of(built_.begin(), built_.end(), [&](const auto& b) {
    const Cave& c = world_->caves[(size_t)b.first];
    return std::hypot(c.mouthX - x, c.mouthY - z) < radius + 16.f;
  });
}

void CaveRenderer::setMouths(const LitShader& terrain, const Vector3& cam) const {
  float at[kMouths * 4] = {}, dir[kMouths * 4] = {};
  int n = 0;
  for (const auto& [id, b] : built_) {
    if (n == kMouths) break;
    const Cave& c = world_->caves[(size_t)id];
    const Cave::Node &out = c.nodes[0], &in = c.nodes[1];
    const float a[4] = {c.mouthX - cam.x, out.floor - cam.y, c.mouthY - cam.z, 0.f}, d[4] = {c.dirX, c.dirY, in.r, in.high};
    std::copy(a, a + 4, at + n * 4);
    std::copy(d, d + 4, dir + n * 4);
    ++n;
  }
  rlSetUniform(terrain.loc("uMouths"), &n, SHADER_UNIFORM_INT, 1);
  rlSetUniform(terrain.loc("uMouthAt"), at, SHADER_UNIFORM_VEC4, kMouths);
  rlSetUniform(terrain.loc("uMouthDir"), dir, SHADER_UNIFORM_VEC4, kMouths);
}

void CaveRenderer::light(Lamps& lamps, const Vector3& cam) const {
  for (const auto& [id, b] : built_)
    for (const Glow& g : b.glows)
      if (Vector3Distance(g.at, cam) < 60.f)
        lamps.glow(Vector3Add(g.at, {0, 0.5f, 0}), Vector3Scale({(float)g.tint.r / 255.f, (float)g.tint.g / 255.f, (float)g.tint.b / 255.f}, 0.55f * g.size), 7.f + 4.f * g.size);
}

void CaveRenderer::draw(const SceneLight& s, const Vector3& cam) const {
  if (built_.empty()) return;
  SceneLight here = s;
  here.inside = dark();
  shader_.use(here, -1, true);
  for (const auto& [id, b] : built_) DrawMesh(b.rock, mat_, MatrixIdentity());
}

// Naive surface nets: one corner in every cell that the surface of the rock passes through, joined across the edges.
void CaveRenderer::build(const Cave& c, Built& out) const {
  const World& w = *world_;
  Shape m;
  const uint64_t seed = hash2((int)c.mouthX, (int)c.mouthY, 6262);
  Rng r = Rng::fromSeed(seed, 5);

  struct Spike { float x, z, base, tip, r; };  // dripstone, from the ground up or from the vault down
  std::vector<Spike> spikes;
  for (const Cave::Node& n : c.nodes) {
    if (n.r < 5.f) continue;
    for (int k = 0; k < (int)(n.r * 2.6f); ++k) {
      const float a = r.range(0.f, 2 * PI), d = n.r * std::sqrt(r.range(0.05f, 0.85f)), x = n.x + std::cos(a) * d, z = n.y + std::sin(a) * d;
      const Cave::Spot s = c.at(x, z);
      if (!s.in || s.roof - s.floor < 2.5f) continue;
      const float long_ = r.range(0.7f, 2.4f);
      spikes.push_back({x, z, s.roof + 0.4f, s.roof - long_, r.range(0.25f, 0.5f)});
      if (s.gap < 1.5f) spikes.push_back({x, z, s.floor - 0.3f, s.floor + long_ * 0.8f, r.range(0.3f, 0.6f)});  // out of the way
    }
  }
  float lo = 1e9f, hi = -1e9f;
  for (const Cave::Node& n : c.nodes) lo = std::min(lo, n.floor), hi = std::max(hi, n.floor + n.high);
  lo -= 1.2f, hi += 1.8f;

  for (float cell = 0.6f;; cell *= 1.25f) {
    m = {};
    const float x0 = c.midX - c.reach - 2.f, z0 = c.midY - c.reach - 2.f;
    const int nx = (int)((2.f * c.reach + 4.f) / cell) + 1, nh = (int)((hi - lo) / cell) + 2;
    std::vector<float> field((size_t)nx * nx * nh, -1.f), way((size_t)nx * nx, 0.f);
    auto id = [&](int i, int h, int k) { return ((size_t)k * nx + (size_t)i) * (size_t)nh + (size_t)h; };
    for (int k = 0; k < nx; ++k)
      for (int i = 0; i < nx; ++i) {
        const float x = x0 + (float)i * cell, z = z0 + (float)k * cell;
        const Cave::Spot s = c.at(x, z);
        way[(size_t)k * nx + (size_t)i] = s.way;
        if (s.gap < -1.8f) continue;
        const float rough = std::clamp((s.way - 5.f) / 9.f, 0.f, 1.f);  // the mouth keeps the shape the terrain shader cuts
        const float ground = s.floor + rough * 0.12f * (noise3(x * 0.8f, 3.f, z * 0.8f) - 0.5f);
        for (int h = 0; h < nh; ++h) {
          const float y = lo + (float)h * cell;
          float v = c.hollow(x, y, z) + rough * (0.26f * noise3(x * 0.33f, y * 0.33f, z * 0.33f) + 0.12f * noise3(x * 0.9f, y * 0.9f, z * 0.9f) - 0.10f);
          v = std::min(v, (y - ground) * 0.4f);
          for (const Spike& q : spikes) {
            const float dx = x - q.x, dz = z - q.z;
            if (std::fabs(dx) > 1.3f || std::fabs(dz) > 1.3f) continue;
            const float t = (y - q.base) / (q.tip - q.base);  // 0 at the root, 1 at the tip
            if (t > -0.2f && t < 1.5f) v = std::min(v, (std::sqrt(dx * dx + dz * dz) - q.r * (1.15f - t)) * 0.4f);
          }
          field[id(i, h, k)] = v;
        }
      }
    std::vector<int> corner(field.size(), -1);
    for (int k = 0; k + 1 < nx; ++k)
      for (int i = 0; i + 1 < nx; ++i)
        for (int h = 0; h + 1 < nh; ++h) {
          float v[8];
          int inside = 0;
          for (int q = 0; q < 8; ++q) v[q] = field[id(i + (q & 1), h + (q >> 1 & 1), k + (q >> 2))], inside += v[q] > 0.f;
          if (inside == 0 || inside == 8) continue;
          Vector3 sum{};
          int cuts = 0;
          for (int a = 0; a < 8; ++a)
            for (int bit = 1; bit < 8; bit <<= 1) {
              const int b = a | bit;
              if (b == a || (v[a] > 0.f) == (v[b] > 0.f)) continue;
              const float t = v[a] / (v[a] - v[b]);
              sum.x += (float)(a & 1) + (bit == 1 ? t : 0.f), sum.y += (float)(a >> 1 & 1) + (bit == 2 ? t : 0.f), sum.z += (float)(a >> 2) + (bit == 4 ? t : 0.f);
              ++cuts;
            }
          sum = Vector3Scale(sum, 1.f / (float)cuts);
          const Vector3 p{x0 + ((float)i + sum.x) * cell, lo + ((float)h + sum.y) * cell, z0 + ((float)k + sum.z) * cell};
          const Vector3 n = Vector3Normalize({v[1] + v[3] + v[5] + v[7] - v[0] - v[2] - v[4] - v[6], v[2] + v[3] + v[6] + v[7] - v[0] - v[1] - v[4] - v[5],
                                              v[4] + v[5] + v[6] + v[7] - v[0] - v[1] - v[2] - v[3]});
          const float tint = 0.86f + 0.28f * noise3(p.x * 0.12f, p.y * 0.3f, p.z * 0.12f);
          const unsigned char g = (unsigned char)std::min(255.f, 215.f * tint);
          corner[id(i, h, k)] = m.vertex(p, n, dayAt(way[(size_t)k * nx + (size_t)i]), w.surfaceAt(p.x, p.z) - p.y, {g, g, g, 0});
        }
    auto quad = [&](int a, int b, int c2, int d) {
      if (a < 0 || b < 0 || c2 < 0 || d < 0) return;
      m.triangle(a, b, c2), m.triangle(a, c2, d);
    };
    if (m.pos.size() / 3 > 60000) continue;  // too fine for 16-bit indices
    for (int k = 1; k + 1 < nx; ++k)
      for (int i = 1; i + 1 < nx; ++i)
        for (int h = 1; h + 1 < nh; ++h) {
          const bool in = field[id(i, h, k)] > 0.f;
          if (in != (field[id(i + 1, h, k)] > 0.f)) quad(corner[id(i, h, k)], corner[id(i, h - 1, k)], corner[id(i, h - 1, k - 1)], corner[id(i, h, k - 1)]);
          if (in != (field[id(i, h + 1, k)] > 0.f)) quad(corner[id(i, h, k)], corner[id(i - 1, h, k)], corner[id(i - 1, h, k - 1)], corner[id(i, h, k - 1)]);
          if (in != (field[id(i, h, k + 1)] > 0.f)) quad(corner[id(i, h, k)], corner[id(i - 1, h, k)], corner[id(i - 1, h - 1, k)], corner[id(i, h - 1, k)]);
        }
    break;
  }

  // boulders that frame the mouth
  const Cave::Node& gate = c.nodes[0];
  for (int k = 0; k < 11; ++k) {
    const float a = PI * ((float)k / 10.f), side = std::cos(a) * (gate.r + 0.75f), up = std::sin(a) * (gate.high + 0.35f);
    // where the edge of the hole is, at this height up the slope
    float along = -1.f;
    while (along < 13.f && w.surfaceAt(c.mouthX + c.dirX * along - c.dirY * side, c.mouthY + c.dirY * along + c.dirX * side) < gate.floor + up - 0.2f) along += 0.2f;
    const float size = r.range(0.65f, 1.15f) * (k == 0 || k == 10 ? 1.35f : 1.f);
    m.lump({c.mouthX + c.dirX * along - c.dirY * side, gate.floor + up + 0.1f, c.mouthY + c.dirY * along + c.dirX * side}, size, 0.8f, 0.4f, 1.f, 1.f, {225, 222, 215, 0}, (float)k * 3.1f);
  }

  // mushrooms at the foot of the walls
  for (const Cave::Node& n : c.nodes) {
    if (n.way < 24.f) continue;
    const int groups = n.r > 5.f ? 3 : (r.chance(0.5f) ? 1 : 0);
    const float turn = r.range(0.f, 2 * PI);
    const Color tint = r.chance(0.65f) ? Color{70, 205, 190, 255} : Color{128, 120, 235, 255};
    for (int g = 0; g < groups; ++g) {
      const float a = turn + 2 * PI * (float)g / (float)groups + r.range(-0.5f, 0.5f);
      float d = 0;
      while (c.at(n.x + std::cos(a) * (d + 0.25f), n.y + std::sin(a) * (d + 0.25f)).gap > 0.75f && d < 14.f) d += 0.25f;
      if (d >= 14.f) continue;  // that way leads on
      const Vector3 at{n.x + std::cos(a) * d, c.at(n.x + std::cos(a) * d, n.y + std::sin(a) * d).floor, n.y + std::sin(a) * d};
      const float size = n.r > 5.f ? r.range(0.8f, 1.2f) : 0.6f;
      out.glows.push_back({at, size, tint});
      for (int k = 0; k < 7; ++k) {
        const float x = at.x + r.range(-0.6f, 0.6f) * size, z = at.z + r.range(-0.6f, 0.6f) * size, high = r.range(0.12f, 0.42f) * size, cap = high * r.range(0.38f, 0.6f);
        m.lump({x, at.y + high * 0.45f, z}, high * 0.16f, 3.2f, 0.05f, 0.f, 1.f, {(unsigned char)(tint.r / 2), (unsigned char)(tint.g / 2), (unsigned char)(tint.b / 2), 255}, 1.f);
        m.lump({x, at.y + high, z}, cap, 0.45f, 0.08f, 0.f, 1.f, tint, (float)k);
      }
    }
  }

  Mesh& mesh = out.rock;
  mesh = {};
  mesh.vertexCount = (int)m.pos.size() / 3, mesh.triangleCount = (int)m.idx.size() / 3;
  auto keep = [](const auto& v) {
    using T = typename std::decay_t<decltype(v)>::value_type;
    T* p = (T*)MemAlloc((unsigned int)(v.size() * sizeof(T)));
    std::copy(v.begin(), v.end(), p);
    return p;
  };
  mesh.vertices = keep(m.pos), mesh.normals = keep(m.nor), mesh.texcoords = keep(m.uv), mesh.colors = keep(m.col), mesh.indices = keep(m.idx);
  UploadMesh(&mesh, false);
}
