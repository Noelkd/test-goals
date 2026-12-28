#include "game/render.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/rng.h"

namespace {

const char* kTerrainVS =
    "#version 330\n"
    "layout(location=0) in vec3 vertexPosition;\n"
    "layout(location=1) in vec2 vertexTexCoord;\n"
    "uniform mat4 matModel;\n"
    "uniform mat4 matVP;\n"
    "out vec2 fragTexCoord;\n"
    "out vec3 fragWorld;\n"
    "void main(){\n"
    "  vec4 wp = matModel * vec4(vertexPosition, 1.0);\n"
    "  fragWorld = wp.xyz;\n"
    "  fragTexCoord = vertexTexCoord;\n"
    "  gl_Position = matVP * wp;\n"
    "}\n";

const char* kTerrainFS =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "in vec3 fragWorld;\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D detail0;\n"
    "uniform vec4 colDiffuse;\n"
    "uniform vec3 fogColor;\n"
    "uniform vec2 fogRange;\n"
    "uniform vec3 lightColor;\n"
    "uniform vec3 camPos;\n"
    "out vec4 finalColor;\n"
    "void main(){\n"
    "  vec3 base = texture(texture0, fragTexCoord).rgb;\n"
    "  float d1 = texture(detail0, fragWorld.xz * 0.031).r;\n"
    "  float d2 = texture(detail0, fragWorld.xz * 0.16).g;\n"
    "  float detail = 0.80 + 0.42 * (d1 * 0.55 + d2 * 0.45);\n"
    "  vec3 col = base * detail * lightColor * colDiffuse.rgb;\n"
    "  float dist = length(fragWorld - camPos);\n"
    "  float fog = clamp((dist - fogRange.x) / max(1.0, fogRange.y - fogRange.x), 0.0, 1.0);\n"
    "  col = mix(col, fogColor, fog * fog * 0.94);\n"
    "  finalColor = vec4(col, 1.0);\n"
    "}\n";

const char* kWaterVS =
    "#version 330\n"
    "layout(location=0) in vec3 vertexPosition;\n"
    "layout(location=1) in vec2 vertexTexCoord;\n"
    "uniform mat4 matModel;\n"
    "uniform mat4 matVP;\n"
    "out vec3 fragWorld;\n"
    "void main(){\n"
    "  vec4 wp = matModel * vec4(vertexPosition, 1.0);\n"
    "  fragWorld = wp.xyz;\n"
    "  gl_Position = matVP * wp;\n"
    "}\n";

const char* kWaterFS =
    "#version 330\n"
    "in vec3 fragWorld;\n"
    "uniform sampler2D detail0;\n"
    "uniform vec3 fogColor;\n"
    "uniform vec2 fogRange;\n"
    "uniform vec3 lightColor;\n"
    "uniform vec3 camPos;\n"
    "uniform float uTime;\n"
    "out vec4 finalColor;\n"
    "void main(){\n"
    "  vec2 uv1 = fragWorld.xz * 0.013 + vec2(uTime * 0.012, uTime * 0.007);\n"
    "  vec2 uv2 = fragWorld.xz * 0.041 - vec2(uTime * 0.009, uTime * 0.015);\n"
    "  float w1 = texture(detail0, uv1).r;\n"
    "  float w2 = texture(detail0, uv2).g;\n"
    "  float wave = clamp(0.5 + (w1 - 0.5) * 0.9 + (w2 - 0.5) * 0.5, 0.0, 1.0);\n"
    "  vec3 deep = vec3(0.055, 0.20, 0.36);\n"
    "  vec3 shallow = vec3(0.16, 0.44, 0.62);\n"
    "  vec3 col = mix(deep, shallow, wave) * lightColor;\n"
    "  float dist = length(fragWorld - camPos);\n"
    "  float fog = clamp((dist - fogRange.x) / max(1.0, fogRange.y - fogRange.x), 0.0, 1.0);\n"
    "  col = mix(col, fogColor, fog * 0.95);\n"
    "  float spark = smoothstep(0.86, 0.98, w2) * 0.35;\n"
    "  col += vec3(spark) * lightColor;\n"
    "  finalColor = vec4(col, 0.88);\n"
    "}\n";

const char* kSpriteVS =
    "#version 330\n"
    "layout(location=0) in vec3 vertexPosition;\n"
    "layout(location=1) in vec2 vertexTexCoord;\n"
    "layout(location=3) in vec4 vertexColor;\n"
    "uniform mat4 matVP;\n"
    "out vec2 fragTexCoord;\n"
    "out vec4 fragColor;\n"
    "out vec3 fragWorld;\n"
    "void main(){\n"
    "  fragTexCoord = vertexTexCoord;\n"
    "  fragColor = vertexColor;\n"
    "  fragWorld = vertexPosition;\n"
    "  gl_Position = matVP * vec4(vertexPosition, 1.0);\n"
    "}\n";

const char* kSpriteFS =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "in vec4 fragColor;\n"
    "in vec3 fragWorld;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec3 fogColor;\n"
    "uniform vec2 fogRange;\n"
    "uniform vec3 lightColor;\n"
    "uniform vec3 camPos;\n"
    "out vec4 finalColor;\n"
    "void main(){\n"
    "  vec4 t = texture(texture0, fragTexCoord);\n"
    "  if (t.a < 0.45) discard;\n"
    "  vec3 col = t.rgb * fragColor.rgb * lightColor;\n"
    "  float dist = length(fragWorld - camPos);\n"
    "  float fog = clamp((dist - fogRange.x) / max(1.0, fogRange.y - fogRange.x), 0.0, 1.0);\n"
    "  col = mix(col, fogColor, fog * fog * 0.92);\n"
    "  finalColor = vec4(col, 1.0);\n"
    "}\n";

float tileNoise(float x, float y, int period, uint32_t seed) {
  int xi = (int)std::floor(x), yi = (int)std::floor(y);
  float fx = x - xi, fy = y - yi;
  auto h = [&](int ix, int iy) {
    ix = ((ix % period) + period) % period;
    iy = ((iy % period) + period) % period;
    return hashFloat(ix, iy, seed);
  };
  float u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
  return (h(xi, yi) * (1 - u) + h(xi + 1, yi) * u) * (1 - v) + (h(xi, yi + 1) * (1 - u) + h(xi + 1, yi + 1) * u) * v;
}

inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline void setU(int loc, const void* v, int type) { rlSetUniform(loc, v, type, 1); }

struct Billboard {
  float x, y, z;  // base position (metres, y world up)
  float w, h;
  int sprite;
  unsigned char r, g, b;
};

}  // namespace

// ---------------------------------------------------------------- palette helpers

void WorldRenderer::skyColors(float dayFactor, float hour, Color* top, Color* horizon) {
  Color topDay{74, 132, 206, 255}, topNight{8, 11, 24, 255}, horDay{176, 206, 232, 255}, horNight{18, 24, 44, 255};
  auto mixc = [](Color a, Color b, float t) {
    auto m = [&](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
    return Color{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
  };
  Color tp = mixc(topNight, topDay, dayFactor), ho = mixc(horNight, horDay, dayFactor);
  float dusk = 0.f;
  if (hour > 4.5f && hour < 7.5f) dusk = 1.f - std::fabs(hour - 6.f) / 1.6f;
  if (hour > 17.5f && hour < 20.5f) dusk = 1.f - std::fabs(hour - 19.f) / 1.6f;
  dusk = clampf(dusk, 0.f, 1.f);
  ho = mixc(ho, Color{236, 150, 92, 255}, dusk * 0.6f);
  tp = mixc(tp, Color{92, 96, 148, 255}, dusk * 0.4f);
  *top = tp;
  *horizon = ho;
}

Color WorldRenderer::fogColorFor(float dayFactor, float hour) {
  Color top, hor;
  skyColors(dayFactor, hour, &top, &hor);
  return hor;
}

void WorldRenderer::lightFor(float dayFactor, float hour, float* m) {
  float base = 0.34f + 0.66f * dayFactor;
  m[0] = base;
  m[1] = base;
  m[2] = base * (0.92f + 0.08f * dayFactor) + 0.06f;
  float dusk = 0.f;
  if (hour > 4.5f && hour < 7.5f) dusk = 1.f - std::fabs(hour - 6.f) / 1.6f;
  if (hour > 17.5f && hour < 20.5f) dusk = 1.f - std::fabs(hour - 19.f) / 1.6f;
  dusk = clampf(dusk, 0.f, 1.f);
  m[0] = std::min(1.15f, m[0] + dusk * 0.14f);
  m[1] = std::min(1.05f, m[1] + dusk * 0.02f);
  m[2] = std::max(0.25f, m[2] - dusk * 0.10f);
}

// ---------------------------------------------------------------- init / unload

bool WorldRenderer::init(SpriteAtlas* atlas, std::string* err) {
  atlas_ = atlas;
  if (!atlas_ || atlas_->tex.id == 0) {
    if (err) *err = "sprite atlas not built";
    return false;
  }
  Image dimg = GenImageColor(256, 256, WHITE);
  for (int y = 0; y < 256; ++y)
    for (int x = 0; x < 256; ++x) {
      float r = tileNoise(x / 32.f, y / 32.f, 8, 11) * 0.6f + tileNoise(x / 12.f, y / 12.f, 22, 12) * 0.4f;
      float g = tileNoise(x / 16.f, y / 16.f, 16, 21) * 0.55f + tileNoise(x / 6.f, y / 6.f, 42, 22) * 0.45f;
      float b = tileNoise(x / 8.f, y / 8.f, 32, 31) * 0.5f + tileNoise(x / 4.f, y / 4.f, 64, 32) * 0.5f;
      Color px{(unsigned char)(clampf(r, 0, 1) * 255), (unsigned char)(clampf(g, 0, 1) * 255), (unsigned char)(clampf(b, 0, 1) * 255), 255};
      ImageDrawPixel(&dimg, x, y, px);
    }
  detailTex_ = LoadTextureFromImage(dimg);
  SetTextureFilter(detailTex_, TEXTURE_FILTER_BILINEAR);
  SetTextureWrap(detailTex_, TEXTURE_WRAP_REPEAT);
  UnloadImage(dimg);

  terrainShader_ = LoadShaderFromMemory(kTerrainVS, kTerrainFS);
  waterShader_ = LoadShaderFromMemory(kWaterVS, kWaterFS);
  spriteShader_ = LoadShaderFromMemory(kSpriteVS, kSpriteFS);
  if (!terrainShader_.id || !waterShader_.id || !spriteShader_.id) {
    if (err) *err = "shader compilation failed";
    return false;
  }
  tVP_ = GetShaderLocation(terrainShader_, "matVP");
  tFogCol_ = GetShaderLocation(terrainShader_, "fogColor");
  tFogRange_ = GetShaderLocation(terrainShader_, "fogRange");
  tLight_ = GetShaderLocation(terrainShader_, "lightColor");
  tCam_ = GetShaderLocation(terrainShader_, "camPos");
  tDetail_ = GetShaderLocation(terrainShader_, "detail0");
  int one = 1;
  SetShaderValue(terrainShader_, tDetail_, &one, SHADER_UNIFORM_INT);

  wVP_ = GetShaderLocation(waterShader_, "matVP");
  wFogCol_ = GetShaderLocation(waterShader_, "fogColor");
  wFogRange_ = GetShaderLocation(waterShader_, "fogRange");
  wLight_ = GetShaderLocation(waterShader_, "lightColor");
  wCam_ = GetShaderLocation(waterShader_, "camPos");
  wTime_ = GetShaderLocation(waterShader_, "uTime");
  wDetail_ = GetShaderLocation(waterShader_, "detail0");
  SetShaderValue(waterShader_, wDetail_, &one, SHADER_UNIFORM_INT);

  sVP_ = GetShaderLocation(spriteShader_, "matVP");
  sFogCol_ = GetShaderLocation(spriteShader_, "fogColor");
  sFogRange_ = GetShaderLocation(spriteShader_, "fogRange");
  sLight_ = GetShaderLocation(spriteShader_, "lightColor");
  sCam_ = GetShaderLocation(spriteShader_, "camPos");
  sTex_ = GetShaderLocation(spriteShader_, "texture0");
  SetShaderValue(spriteShader_, sTex_, &one, SHADER_UNIFORM_INT);

  terrainMat_ = LoadMaterialDefault();
  terrainMat_.shader = terrainShader_;
  waterMat_ = LoadMaterialDefault();
  waterMat_.shader = waterShader_;
  if (!buildSpriteMesh()) {
    if (err) *err = "sprite/facade mesh setup failed";
    return false;
  }
  ready_ = true;
  return true;
}

bool WorldRenderer::buildSpriteMesh() {
  if (!atlas_ || atlas_->tex.id == 0) return false;
  if (!atlas_->facadeTex.id) atlas_->buildFacades();
  // grey shingle tile for the 3D roofs (tinted per building through vertex colour)
  Image rimg = GenImageColor(64, 64, Color{205, 205, 205, 255});
  for (int row = 0; row < 8; ++row) {
    int y = row * 8, off = (row & 1) ? 0 : 8;
    ImageDrawRectangle(&rimg, 0, y, 64, 1, Color{120, 120, 120, 255});
    for (int x = off - 16; x < 64; x += 16) {
      int sh = 184 + (int)(hashFloat(x + 100, row, 5) * 36);
      ImageDrawRectangle(&rimg, x + 1, y + 1, 14, 7, Color{(unsigned char)sh, (unsigned char)sh, (unsigned char)sh, 255});
      ImageDrawRectangle(&rimg, x, y + 1, 1, 7, Color{120, 120, 120, 255});
    }
  }
  roofTex_ = LoadTextureFromImage(rimg);
  SetTextureFilter(roofTex_, TEXTURE_FILTER_BILINEAR);
  SetTextureWrap(roofTex_, TEXTURE_WRAP_REPEAT);
  UnloadImage(rimg);

  spriteMat_ = LoadMaterialDefault();
  spriteMat_.shader = spriteShader_;
  spriteMat_.maps[MATERIAL_MAP_DIFFUSE].texture = atlas_->tex;
  wallMat_ = LoadMaterialDefault();
  wallMat_.shader = spriteShader_;
  wallMat_.maps[MATERIAL_MAP_DIFFUSE].texture = atlas_->facadeTex;
  roofMat_ = LoadMaterialDefault();
  roofMat_.shader = spriteShader_;
  roofMat_.maps[MATERIAL_MAP_DIFFUSE].texture = roofTex_;

  const int maxV = kMaxSpriteQuads * 4;
  spriteMesh_ = {};
  spriteMesh_.vertexCount = maxV;
  spriteMesh_.triangleCount = kMaxSpriteQuads * 2;
  spriteMesh_.vertices = (float*)MemAlloc(sizeof(float) * 3 * (size_t)maxV);
  spriteMesh_.texcoords = (float*)MemAlloc(sizeof(float) * 2 * (size_t)maxV);
  spriteMesh_.colors = (unsigned char*)MemAlloc(4 * (size_t)maxV);
  spriteMesh_.indices = (unsigned short*)MemAlloc(sizeof(unsigned short) * 6 * (size_t)kMaxSpriteQuads);
  for (int i = 0; i < kMaxSpriteQuads; ++i) {
    unsigned short b = (unsigned short)(i * 4);
    unsigned short* ix = &spriteMesh_.indices[i * 6];
    ix[0] = b; ix[1] = (unsigned short)(b + 1); ix[2] = (unsigned short)(b + 2);
    ix[3] = b; ix[4] = (unsigned short)(b + 2); ix[5] = (unsigned short)(b + 3);
  }
  UploadMesh(&spriteMesh_, true);
  return true;
}

void WorldRenderer::unload() {
  for (auto& c : chunks_)
    if (c.mesh.vboId) UnloadMesh(c.mesh);
  chunks_.clear();
  if (waterMesh_.vboId) UnloadMesh(waterMesh_);
  waterMesh_ = {};
  if (mapTex_.id) UnloadTexture(mapTex_);
  mapTex_ = {};
  if (detailTex_.id) UnloadTexture(detailTex_);
  detailTex_ = {};
  if (terrainShader_.id) UnloadShader(terrainShader_);
  if (waterShader_.id) UnloadShader(waterShader_);
  for (auto& z : zones_) {
    if (z.wall.vboId) UnloadMesh(z.wall);
    if (z.roof.vboId) UnloadMesh(z.roof);
  }
  zones_.clear();
  if (spriteMesh_.vboId) UnloadMesh(spriteMesh_);
  spriteMesh_ = {};
  if (roofTex_.id) UnloadTexture(roofTex_);
  roofTex_ = {};
  // Textures and shaders are unloaded above/below. UnloadMaterial would also free the shader's location
  // table, which these materials share, so release only the maps they own.
  auto dropMat = [](Material& m) {
    MemFree(m.maps);
    m = {};
  };
  if (spriteMat_.maps) dropMat(spriteMat_);
  if (wallMat_.maps) dropMat(wallMat_);
  if (roofMat_.maps) dropMat(roofMat_);
  if (spriteShader_.id) UnloadShader(spriteShader_);
  ready_ = false;
}

// ---------------------------------------------------------------- world textures & terrain

void WorldRenderer::setWorld(const World& w, const Jobs* jobs) {
  world_ = &w;
  buildMapTexture();
  buildTerrain();
  spriteIndex_.clear();
  spriteCapWarned_ = false;
  // Capacities follow the XML job table instead of a hard-coded 16.
  int jobCount = jobs ? jobs->count() : 0;
  if (jobCount == 0 && !w.settlements.empty()) jobCount = (int)w.settlements[0].jobCounts.size();
  npcSprite_.assign((size_t)jobCount, -1);
  workSprite_.assign((size_t)jobCount, std::array<int, 2>{-1, -1});
  if (jobs) {
    for (int j = 0; j < jobs->count(); ++j) {
      const std::string& id = jobs->at(j).id;
      npcSprite_[(size_t)j] = atlas_->find("npc_" + id);
      workSprite_[(size_t)j][0] = atlas_->find("npc_" + id + "_w1");
      workSprite_[(size_t)j][1] = atlas_->find("npc_" + id + "_w2");
      if (npcSprite_[(size_t)j] < 0)
        std::fprintf(stderr, "[render] warning: sprite atlas has no npc_%s for job '%s' (using fallback)\n", id.c_str(), id.c_str());
    }
  }
  idxOak_ = atlas_->find("tree_oak");
  idxPine_ = atlas_->find("tree_pine");
  idxBirch_ = atlas_->find("tree_birch");
  idxDead_ = atlas_->find("tree_dead");
  idxBush_ = atlas_->find("bush");
  idxPlayer_ = atlas_->find("npc_player");
  idxSmoke_[0] = atlas_->find("smoke1");
  idxSmoke_[1] = atlas_->find("smoke2");
  idxBubble_ = atlas_->find("bubble");
  idxBubbleDots_[0] = atlas_->find("bubble_d1");
  idxBubbleDots_[1] = atlas_->find("bubble_d2");
  idxBubbleDots_[2] = atlas_->find("bubble_d3");
  rebuildBuildings();
}

void WorldRenderer::adoptPreview(const std::vector<uint8_t>& rgb, int size) {
  if (rgb.empty() || size <= 0) return;
  mapRgb_ = rgb;
  mapSize_ = size;
  if (mapTex_.id) UnloadTexture(mapTex_);
  Image img = {};
  img.data = mapRgb_.data();
  img.width = size;
  img.height = size;
  img.mipmaps = 1;
  img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8;
  mapTex_ = LoadTextureFromImage(img);
  SetTextureFilter(mapTex_, TEXTURE_FILTER_BILINEAR);
  SetTextureWrap(mapTex_, TEXTURE_WRAP_CLAMP);
}

void WorldRenderer::buildMapTexture() {
  if (!world_) return;
  const World& w = *world_;
  const int S = w.S;
  std::vector<uint8_t> rgb;
  paintMap(w, rgb);
  const float sx = -0.52f, sy = 0.74f, sz = -0.42f;
  for (int y = 0; y < S; ++y)
    for (int x = 0; x < S; ++x) {
      size_t i = (size_t)y * S + x;
      if (w.biome[i] == B_Sea) continue;
      float hl = w.hClamp(x - 1, y), hr = w.hClamp(x + 1, y), hu = w.hClamp(x, y - 1), hd = w.hClamp(x, y + 1);
      float nx = (hl - hr) / (2 * w.cell), nz = (hu - hd) / (2 * w.cell), ny = 1.0f;
      float len = std::sqrt(nx * nx + ny * ny + nz * nz);
      nx /= len;
      ny /= len;
      nz /= len;
      float s = nx * sx + ny * sy + nz * sz;
      float f = clampf(0.80f + 0.55f * s, 0.56f, 1.20f);
      for (int k = 0; k < 3; ++k) rgb[i * 3 + k] = (uint8_t)std::min(255.f, rgb[i * 3 + k] * f);
    }
  adoptPreview(rgb, S);
}

bool WorldRenderer::buildTerrain() {
  if (!world_) return false;
  for (auto& c : chunks_)
    if (c.mesh.vboId) UnloadMesh(c.mesh);
  chunks_.clear();
  const World& w = *world_;
  const int S = w.S;
  const float cell = w.cell;
  const int cc = 136;
  const int nSide = (S + cc - 1) / cc;
  for (int cy = 0; cy < nSide; ++cy)
    for (int cx = 0; cx < nSide; ++cx) {
      int x0 = cx * cc, y0 = cy * cc;
      int x1 = std::min(S, x0 + cc), y1 = std::min(S, y0 + cc);
      int wv = x1 - x0 + 1, hv = y1 - y0 + 1;
      Mesh m = {};
      m.vertexCount = wv * hv;
      m.triangleCount = (x1 - x0) * (y1 - y0) * 2;
      m.vertices = (float*)MemAlloc(sizeof(float) * 3 * (size_t)m.vertexCount);
      m.texcoords = (float*)MemAlloc(sizeof(float) * 2 * (size_t)m.vertexCount);
      m.indices = (unsigned short*)MemAlloc(sizeof(unsigned short) * 3 * (size_t)m.triangleCount);
      int vi = 0;
      for (int j = 0; j < hv; ++j)
        for (int i = 0; i < wv; ++i) {
          int gx = x0 + i, gy = y0 + j;
          float h = 0.25f * (w.hClamp(gx - 1, gy - 1) + w.hClamp(gx, gy - 1) + w.hClamp(gx - 1, gy) + w.hClamp(gx, gy));
          m.vertices[vi * 3 + 0] = gx * cell;
          m.vertices[vi * 3 + 1] = h;
          m.vertices[vi * 3 + 2] = gy * cell;
          m.texcoords[vi * 2 + 0] = (float)gx / (float)(S - 1);
          m.texcoords[vi * 2 + 1] = (float)gy / (float)(S - 1);
          ++vi;
        }
      int ti = 0;
      for (int j = 0; j < hv - 1; ++j)
        for (int i = 0; i < wv - 1; ++i) {
          unsigned short a = (unsigned short)(j * wv + i);
          unsigned short b = (unsigned short)(a + 1);
          unsigned short c = (unsigned short)(a + wv);
          unsigned short d = (unsigned short)(c + 1);
          m.indices[ti++] = a;
          m.indices[ti++] = c;
          m.indices[ti++] = b;
          m.indices[ti++] = b;
          m.indices[ti++] = c;
          m.indices[ti++] = d;
        }
      UploadMesh(&m, false);
      Chunk ch;
      ch.mesh = m;
      ch.cx = (x0 + x1) * 0.5f * cell;
      ch.cz = (y0 + y1) * 0.5f * cell;
      ch.radius = 0.5f * std::sqrt(std::pow((x1 - x0) * cell, 2.f) + std::pow((y1 - y0) * cell, 2.f));
      chunks_.push_back(ch);
    }
  if (waterMesh_.vboId) UnloadMesh(waterMesh_);
  waterMesh_ = {};
  float W = S * cell;
  float pad = 12000.f;
  float verts[] = {-pad, 0, -pad, W + pad, 0, -pad, W + pad, 0, W + pad, -pad, 0, W + pad};
  float uvs[] = {0, 0, 1, 0, 1, 1, 0, 1};
  unsigned short idx[] = {0, 1, 2, 0, 2, 3};
  waterMesh_.vertexCount = 4;
  waterMesh_.triangleCount = 2;
  waterMesh_.vertices = (float*)MemAlloc(sizeof(verts));
  waterMesh_.texcoords = (float*)MemAlloc(sizeof(uvs));
  waterMesh_.indices = (unsigned short*)MemAlloc(sizeof(idx));
  std::memcpy(waterMesh_.vertices, verts, sizeof(verts));
  std::memcpy(waterMesh_.texcoords, uvs, sizeof(uvs));
  std::memcpy(waterMesh_.indices, idx, sizeof(idx));
  UploadMesh(&waterMesh_, false);
  return true;
}

// ---------------------------------------------------------------- sky

void WorldRenderer::drawSky(int screenW, int screenH, float dayFactor, float hour) {
  Color top, hor;
  skyColors(dayFactor, hour, &top, &hor);
  int split = (int)(screenH * 0.62f);
  DrawRectangleGradientV(0, 0, screenW, split, top, hor);
  DrawRectangleGradientV(0, split, screenW, screenH - split, hor, hor);
  if (dayFactor < 0.45f) {
    float a = clampf((0.45f - dayFactor) / 0.45f, 0.f, 1.f);
    for (int i = 0; i < 160; ++i) {
      float fx = hashFloat(i, 1, 77), fy = hashFloat(i, 2, 77);
      if (fy > 0.62f) continue;
      int x = (int)(fx * screenW), y = (int)(fy * split);
      unsigned char c = (unsigned char)(120 + 135 * hashFloat(i, 3, 77));
      DrawPixel(x, y, Color{c, c, c, (unsigned char)(a * 230)});
      if (i % 9 == 0) DrawPixel(x + 1, y, Color{c, c, c, (unsigned char)(a * 150)});
    }
  }
  float sunT = (hour - 6.f) / 12.f;
  if (sunT > -0.08f && sunT < 1.08f) {
    float x = screenW * (0.08f + 0.84f * clampf(sunT, 0.f, 1.f));
    float y = split * (1.02f - std::sin(clampf(sunT, 0.f, 1.f) * 3.14159f) * 0.86f);
    DrawCircle((int)x, (int)y, 78, Color{255, 200, 120, 22});
    DrawCircle((int)x, (int)y, 46, Color{255, 214, 150, 48});
    DrawCircle((int)x, (int)y, 26, Color{255, 240, 200, 235});
  } else {
    float mt = ((hour < 6.f ? hour + 24.f : hour) - 18.f) / 12.f;
    float x = screenW * (0.08f + 0.84f * clampf(mt, 0.f, 1.f));
    float y = split * (1.02f - std::sin(clampf(mt, 0.f, 1.f) * 3.14159f) * 0.80f);
    DrawCircle((int)x, (int)y, 30, Color{200, 210, 235, 26});
    DrawCircle((int)x, (int)y, 17, Color{226, 232, 246, 235});
    DrawCircle((int)(x + 6), (int)(y - 4), 14, Color{22, 28, 48, 255});
  }
}

// ---------------------------------------------------------------- 3D buildings

namespace {

struct MB {
  const SpriteAtlas* atlas = nullptr;
  std::vector<float> v, uv;
  std::vector<unsigned char> col;
  std::vector<unsigned short> idx;

  int vert(float x, float y, float z, float u, float w, Color c) {
    v.push_back(x); v.push_back(y); v.push_back(z);
    uv.push_back(u); uv.push_back(w);
    col.push_back(c.r); col.push_back(c.g); col.push_back(c.b); col.push_back(255);
    return (int)(v.size() / 3) - 1;
  }
  void quadIdx(int a, int b, int c, int d) {
    idx.push_back((unsigned short)a); idx.push_back((unsigned short)b); idx.push_back((unsigned short)c);
    idx.push_back((unsigned short)a); idx.push_back((unsigned short)c); idx.push_back((unsigned short)d);
  }
  // textured quad: p0 bottom-left, p1 bottom-right, p2 top-right, p3 top-left; t.y is the top edge
  void quad(Vector3 p0, Vector3 p1, Vector3 p2, Vector3 p3, Rectangle t, Color c, float ru = 1.f, float rv = 1.f) {
    int a = vert(p0.x, p0.y, p0.z, t.x, t.y + t.height * rv, c);
    int b = vert(p1.x, p1.y, p1.z, t.x + t.width * ru, t.y + t.height * rv, c);
    int cc = vert(p2.x, p2.y, p2.z, t.x + t.width * ru, t.y, c);
    int d = vert(p3.x, p3.y, p3.z, t.x, t.y, c);
    quadIdx(a, b, cc, d);
  }
  void tri(Vector3 p0, Vector3 p1, Vector3 p2, Rectangle t, Color c) {
    int a = vert(p0.x, p0.y, p0.z, t.x, t.y + t.height, c);
    int b = vert(p1.x, p1.y, p1.z, t.x + t.width, t.y + t.height, c);
    int cc = vert(p2.x, p2.y, p2.z, t.x + t.width * 0.5f, t.y, c);
    idx.push_back((unsigned short)a); idx.push_back((unsigned short)b); idx.push_back((unsigned short)cc);
  }
  Mesh toMesh() {
    Mesh m = {};
    if (idx.empty()) return m;
    m.vertexCount = (int)(v.size() / 3);
    m.triangleCount = (int)(idx.size() / 3);
    m.vertices = (float*)MemAlloc(v.size() * sizeof(float));
    m.texcoords = (float*)MemAlloc(uv.size() * sizeof(float));
    m.colors = (unsigned char*)MemAlloc(col.size());
    m.indices = (unsigned short*)MemAlloc(idx.size() * sizeof(unsigned short));
    std::memcpy(m.vertices, v.data(), v.size() * sizeof(float));
    std::memcpy(m.texcoords, uv.data(), uv.size() * sizeof(float));
    std::memcpy(m.colors, col.data(), col.size());
    std::memcpy(m.indices, idx.data(), idx.size() * sizeof(unsigned short));
    UploadMesh(&m, false);
    return m;
  }
};

struct BSpec {
  const char* side;
  const char* front;
  Color roof;
  int roofType;  // 0 gable, 1 pyramid, 2 parapet
  float roofH;
  float tall;
};

struct BEntry { const char* name; const char* side; const char* front; int r, g, b; int type; float roofH; float tall; };
static const BEntry kB[] = {
    //                 sprite              side          front             roof rgb     type roofH  tall
    {"house_small", "plaster", "plaster_front", 150, 74, 60, 0, 0.62f, 1.00f},
    {"house_medium", "timberframe", "timberframe_front", 126, 96, 68, 0, 0.62f, 1.00f},
    {"house_large", "stone", "stone_front", 92, 100, 116, 0, 0.58f, 1.00f},
    {"tenement", "brick", "brick_front", 92, 100, 116, 0, 0.50f, 1.16f},
    {"farmhouse", "plaster", "plaster_front", 170, 142, 90, 0, 0.68f, 0.95f},
    {"tavern", "timberframe", "timberframe_front", 150, 74, 60, 0, 0.60f, 1.00f},
    {"healer", "whitewash", "whitewash_front", 78, 110, 82, 0, 0.58f, 1.00f},
    {"temple", "stone", "stone_front", 190, 150, 66, 1, 0.50f, 1.18f},
    {"town_hall", "stone", "stone_front", 92, 100, 116, 1, 0.46f, 1.15f},
    {"courthouse", "stone", "stone_front", 92, 100, 116, 0, 0.45f, 1.10f},
    {"chancery", "plaster", "plaster_front", 108, 84, 140, 0, 0.58f, 1.05f},
    {"guild_hall", "stone", "stone_front", 108, 84, 140, 0, 0.50f, 1.16f},
    {"guild_hall_smith", "stone", "stone_front", 58, 52, 64, 0, 0.55f, 1.10f},
    {"guild_hall_timber", "timberframe", "timberframe_front", 126, 96, 68, 0, 0.60f, 1.10f},
    {"forge", "darkstone", "darkstone_front", 58, 52, 64, 0, 0.50f, 0.95f},
    {"grand_forge", "darkstone", "darkstone_front", 58, 52, 64, 0, 0.45f, 1.10f},
    {"workshop", "wood", "wood_front", 126, 96, 68, 0, 0.55f, 0.95f},
    {"sawmill", "wood", "wood_front", 126, 96, 68, 0, 0.55f, 1.00f},
    {"granary", "stone", "stone_front", 170, 142, 90, 0, 0.70f, 1.05f},
    {"wizard_tower", "arcane", "arcane_front", 108, 84, 140, 1, 0.50f, 1.90f},
    {"library", "stone", "stone_front", 92, 100, 116, 0, 0.50f, 1.10f},
    {"academy", "whitewash", "whitewash_front", 108, 84, 140, 0, 0.50f, 1.15f},
    {"crypt", "darkstone", "darkstone_front", 58, 52, 64, 1, 0.55f, 0.90f},
    {"ossuary", "darkstone", "darkstone_front", 126, 96, 68, 0, 0.55f, 0.95f},
    {"dark_spire", "arcane", "arcane_front", 58, 52, 64, 1, 0.45f, 2.00f},
    {"watchtower", "stone", "stone_front", 92, 100, 116, 1, 0.50f, 1.60f},
    {"citadel", "stone", "stone_front", 92, 100, 116, 2, 0.00f, 1.20f},
    {"barracks", "stone", "stone_front", 150, 74, 60, 0, 0.50f, 1.00f},
    {"armory", "stone", "stone_front", 92, 100, 116, 0, 0.50f, 1.00f},
    {"watch_house", "stone", "stone_front", 92, 100, 116, 0, 0.55f, 1.00f},
    {"jail", "darkstone", "darkstone_front", 58, 52, 64, 2, 0.00f, 0.95f},
    {"fire_station", "brick", "brick_front", 150, 74, 60, 0, 0.50f, 1.00f},
    {"engine_house", "wood", "wood_front", 150, 74, 60, 0, 0.55f, 0.95f},
    {"lodge", "wood", "wood_front", 78, 110, 82, 0, 0.60f, 0.95f},
    {"map_room", "whitewash", "whitewash_front", 92, 100, 116, 0, 0.58f, 1.00f},
    {"adventurers_hall", "wood", "wood_front", 190, 150, 66, 0, 0.55f, 1.05f},
    {"trophy_hall", "stone", "stone_front", 190, 150, 66, 0, 0.50f, 1.10f},
    {"lighthouse", "whitewash", "whitewash_front", 150, 74, 60, 1, 0.50f, 2.30f},
    {"ship", "wood", "wood_front", 126, 96, 68, 0, 0.00f, 1.00f},
    // default houses
    {"house", "plaster", "plaster_front", 150, 74, 60, 0, 0.62f, 1.00f},
};

BSpec specFor(const std::string& sp) {
  for (const BEntry& e : kB)
    if (sp == e.name) return BSpec{e.side, e.front, Color{(unsigned char)e.r, (unsigned char)e.g, (unsigned char)e.b, 255}, e.type, e.roofH, e.tall};
  return BSpec{"plaster", "plaster_front", Color{150, 74, 60, 255}, 0, 0.62f, 1.0f};
}

void addBuilding(MB& wm, MB& rm, const World& w, const Building& b, float ground) {
  const SpriteAtlas* A = wm.atlas;
  BSpec sp = specFor(b.spriteName);
  const std::string& id = b.structureId;
  const float fx = std::cos(b.rot), fz = std::sin(b.rot);
  const float px = -fz, pz = fx;
  const float hw = b.w * 0.5f, hd = b.d * 0.5f;
  const float y0 = ground;
  const Rectangle tSide = A->tileUv(sp.side), tFront = A->tileUv(sp.front);
  const Rectangle tWood = A->tileUv("wood"), tStone = A->tileUv("stone"), tWater = A->tileUv("water"), tSail = A->tileUv("sail"), tFlat = A->tileUv("flat");
  const Color white{255, 255, 255, 255};
  auto P = [&](float u, float y, float v) { return Vector3{b.x + px * u + fx * v, y, b.y + pz * u + fz * v}; };
  auto boxSides = [&](float u0, float u1, float v0, float v1, float ya, float yb, Rectangle t, Color c) {
    wm.quad(P(u0, ya, v1), P(u1, ya, v1), P(u1, yb, v1), P(u0, yb, v1), t, c);
    wm.quad(P(u1, ya, v0), P(u0, ya, v0), P(u0, yb, v0), P(u1, yb, v0), t, c);
    wm.quad(P(u0, ya, v0), P(u0, ya, v1), P(u0, yb, v1), P(u0, yb, v0), t, c);
    wm.quad(P(u1, ya, v1), P(u1, ya, v0), P(u1, yb, v0), P(u1, yb, v1), t, c);
  };
  auto boxTop = [&](float u0, float u1, float v0, float v1, float y, Rectangle t, Color c) {
    wm.quad(P(u0, y, v1), P(u1, y, v1), P(u1, y, v0), P(u0, y, v0), t, c);
  };

  if (id == "training_yard") {
    const float f = 0.35f, fh = 1.6f;
    boxSides(-hw, hw, hd - f, hd, y0, y0 + fh, tWood, white);
    boxSides(-hw, hw, -hd, -hd + f, y0, y0 + fh, tWood, white);
    boxSides(-hw, -hw + f, -hd, hd, y0, y0 + fh, tWood, white);
    boxSides(hw - f, hw, -hd, hd, y0, y0 + fh, tWood, white);
    boxSides(-0.5f, 0.5f, -0.4f, 0.4f, y0, y0 + 2.2f, tWood, white);   // practice post
    boxSides(-1.2f, 1.2f, -0.2f, 0.2f, y0 + 1.5f, y0 + 1.75f, tWood, white);
    return;
  }
  if (id == "cistern") {
    boxSides(-hw, hw, -hd, hd, y0, y0 + 1.7f, tStone, white);
    boxTop(-hw + 0.25f, hw - 0.25f, -hd + 0.25f, hd - 0.25f, y0 + 1.62f, tWater, white);
    return;
  }
  if (id == "well" || b.spriteName == "well") {
    boxSides(-0.9f, 0.9f, -0.9f, 0.9f, y0, y0 + 1.1f, tStone, white);
    boxTop(-0.7f, 0.7f, -0.7f, 0.7f, y0 + 1.08f, tWater, white);
    boxSides(-0.12f, 0.12f, -0.12f, 0.12f, y0 + 1.1f, y0 + 2.9f, tWood, white);
    rm.quad(P(-1.3f, y0 + 2.9f, 1.0f), P(1.3f, y0 + 2.9f, 1.0f), P(1.3f, y0 + 3.5f, -1.0f), P(-1.3f, y0 + 3.5f, -1.0f), {0, 0, 1, 1}, sp.roof, 1.2f, 1.f);
    return;
  }
  if (id == "dock") {
    const float y = std::max(y0 + 1.0f, 0.9f);
    boxSides(-hw, hw, -hd, hd, y - 0.45f, y, tWood, white);
    boxTop(-hw, hw, -hd, hd, y, tWood, white);
    for (int i = 0; i < 4; ++i) {
      float u = (i & 1 ? 1.f : -1.f) * (hw - 0.4f), v = (i & 2 ? 1.f : -1.f) * (hd - 0.4f);
      boxSides(u - 0.25f, u + 0.25f, v - 0.25f, v + 0.25f, -2.5f, y + 0.9f, tWood, white);
    }
    return;
  }
  if (id == "ship" || b.spriteName == "ship") {
    const float y = std::max(y0, 0.2f);
    boxSides(-hw, hw, -hd, hd, y - 0.6f, y + 1.3f, tWood, white);
    boxTop(-hw, hw, -hd, hd, y + 1.3f, tWood, white);
    boxSides(-0.25f, 0.25f, -0.25f, 0.25f, y, y + 15.f, tWood, white);   // mast
    rm.quad(P(-4.2f, y + 3.2f, 0.3f), P(4.2f, y + 3.2f, 0.3f), P(4.2f, y + 12.2f, 0.3f), P(-4.2f, y + 12.2f, 0.3f), tSail, white, 1.f, 1.f);
    rm.quad(P(0.f, y + 15.0f, 0.25f), P(0.f, y + 15.0f, -2.2f), P(0.f, y + 16.4f, -2.2f), P(0.f, y + 16.4f, 0.25f), tFlat, Color{206, 166, 70, 255});
    return;
  }
  if (b.spriteName.rfind("stall", 0) == 0) {
    Color aw = b.spriteName == "stall_gold" ? Color{206, 166, 70, 255} : (b.spriteName == "stall_green" ? Color{86, 130, 92, 255} : Color{170, 70, 60, 255});
    for (int i = 0; i < 4; ++i) {
      float u = (i & 1 ? 1.f : -1.f) * (hw - 0.2f), v = (i & 2 ? 1.f : -1.f) * (hd - 0.2f);
      boxSides(u - 0.13f, u + 0.13f, v - 0.13f, v + 0.13f, y0, y0 + 2.5f, tWood, white);
    }
    boxSides(-hw, hw, -hd, -hd + 0.7f, y0, y0 + 0.95f, tWood, white);   // counter
    rm.quad(P(-hw - 0.45f, y0 + 2.55f, hd + 0.55f), P(hw + 0.45f, y0 + 2.55f, hd + 0.55f), P(hw + 0.45f, y0 + 3.25f, -hd - 0.3f), P(-hw - 0.45f, y0 + 3.25f, -hd - 0.3f), {0, 0, 1, 1}, aw, 3.f, 1.5f);
    // wares on the counter and a board painted in the colour of the goods sold
    static const Color kResCol[12] = {{226, 196, 110, 255}, {110, 160, 80, 255}, {150, 170, 190, 255}, {196, 96, 90, 255}, {150, 120, 90, 255},
                                      {110, 110, 120, 255}, {176, 140, 96, 255}, {120, 150, 180, 255}, {140, 110, 180, 255}, {90, 100, 96, 255},
                                      {120, 160, 130, 255}, {200, 150, 90, 255}};
    const Color rc = kResCol[(b.stallRes >= 0 ? b.stallRes : 0) % 12];
    for (int k = 0; k < 3; ++k) {
      const float gu = -1.6f + (float)k * 1.25f;
      boxSides(gu, gu + 0.9f, -hd + 0.08f, -hd + 0.62f, y0 + 0.95f, y0 + 1.3f, tFlat, rc);
    }
    wm.quad(P(-1.9f, y0 + 2.05f, hd - 0.02f), P(1.9f, y0 + 2.05f, hd - 0.02f), P(1.9f, y0 + 2.5f, hd - 0.02f), P(-1.9f, y0 + 2.5f, hd - 0.02f), tFlat, rc);
    return;
  }
  if (b.spriteName == "windmill") {
    const float yt = y0 + b.h * 1.3f, hwT = hw * 0.6f, hdT = hd * 0.6f;
    wm.quad(P(-hw, y0, hd), P(hw, y0, hd), P(hwT, yt, hdT), P(-hwT, yt, hdT), tFront, white);
    wm.quad(P(hw, y0, -hd), P(-hw, y0, -hd), P(-hwT, yt, -hdT), P(hwT, yt, -hdT), tSide, white);
    wm.quad(P(-hw, y0, -hd), P(-hw, y0, hd), P(-hwT, yt, hdT), P(-hwT, yt, -hdT), tSide, white);
    wm.quad(P(hw, y0, hd), P(hw, y0, -hd), P(hwT, yt, -hdT), P(hwT, yt, hdT), tSide, white);
    Vector3 apex = P(0, yt + b.h * 0.55f, 0);
    rm.tri(P(-hwT, yt, hdT), P(hwT, yt, hdT), apex, {0, 0, 1, 1}, sp.roof);
    rm.tri(P(hwT, yt, -hdT), P(-hwT, yt, -hdT), apex, {0, 0, 1, 1}, sp.roof);
    rm.tri(P(-hwT, yt, -hdT), P(-hwT, yt, hdT), apex, {0, 0, 1, 1}, sp.roof);
    rm.tri(P(hwT, yt, hdT), P(hwT, yt, -hdT), apex, {0, 0, 1, 1}, sp.roof);
    // four sails in an X on the front face
    const float sy = yt + 0.7f, hub = hdT + 1.0f, L = hw + 3.6f, across = 0.45f;
    for (int k = 0; k < 2; ++k) {
      float a = (k == 0) ? 1.f : -1.f;
      float u1 = 0.7071f, y1 = a * 0.7071f, u2 = -a * 0.7071f, y2 = 0.7071f;
      rm.quad(P(-u1 * L - u2 * across, sy - y1 * L - y2 * across, hub), P(u1 * L - u2 * across, sy + y1 * L - y2 * across, hub),
              P(u1 * L + u2 * across, sy + y1 * L + y2 * across, hub), P(-u1 * L + u2 * across, sy - y1 * L + y2 * across, hub),
              {0, 0, 1, 1}, Color{236, 230, 214, 255}, 1.f, 1.f);
      rm.quad(P(-u1 * L - u2 * 0.12f - u2 * across * 0.f, sy - y1 * L - y2 * 0.12f, hub + 0.05f), P(u1 * L - u2 * 0.12f, sy + y1 * L - y2 * 0.12f, hub + 0.05f),
              P(u1 * L + u2 * 0.12f, sy + y1 * L + y2 * 0.12f, hub + 0.05f), P(-u1 * L + u2 * 0.12f, sy - y1 * L + y2 * 0.12f, hub + 0.05f),
              {0, 0, 1, 1}, Color{92, 66, 46, 255});
    }
    return;
  }

  // ---- generic block: four walls + roof
  const float H = b.h * sp.tall;
  const float topY = y0 + H;
  const bool isForge = b.spriteName == "forge" || b.spriteName == "grand_forge" || b.spriteName == "engine_house";
  const bool isOpenShop = b.spriteName == "workshop" || b.spriteName == "sawmill";  // timber yard workshops stand open-fronted
  const bool isStore = b.spriteName == "granary";
  if (isOpenShop) {
    // dark recessed interior, corner posts and a front bench instead of a solid facade
    wm.quad(P(-hw + 0.4f, y0, hd - 3.0f), P(hw - 0.4f, y0, hd - 3.0f), P(hw - 0.4f, topY - 0.3f, hd - 3.0f), P(-hw + 0.4f, topY - 0.3f, hd - 3.0f), tWood, Color{96, 78, 62, 255});
    boxSides(-hw, -hw + 0.5f, hd - 3.0f, hd, y0, topY, tSide, white);
    boxSides(hw - 0.5f, hw, hd - 3.0f, hd, y0, topY, tSide, white);
    boxTop(-hw, hw, hd - 3.0f, hd, topY - 0.15f, tWood, Color{110, 88, 66, 255});
    // front beam over the opening
    boxSides(-hw, hw, hd - 0.35f, hd, topY - 0.55f, topY, tWood, white);
    // bench along one side
    boxSides(-hw + 0.8f, hw - 3.6f, hd - 1.0f, hd - 0.25f, y0, y0 + 1.05f, tWood, white);
  } else {
    wm.quad(P(-hw, y0, hd), P(hw, y0, hd), P(hw, topY, hd), P(-hw, topY, hd), tFront, white);
  }
  wm.quad(P(hw, y0, -hd), P(-hw, y0, -hd), P(-hw, topY, -hd), P(hw, topY, -hd), tSide, white);
  wm.quad(P(-hw, y0, -hd), P(-hw, y0, hd), P(-hw, topY, hd), P(-hw, topY, -hd), tSide, white);
  wm.quad(P(hw, y0, hd), P(hw, y0, -hd), P(hw, topY, -hd), P(hw, topY, hd), tSide, white);
  const float o = 0.45f;
  if (sp.roofType == 0) {  // gable roof, ridge along the width
    const float rh = std::min(hw, hd) * 1.1f * sp.roofH + 1.2f;
    const float ridgeY = topY + rh;
    const float slope = std::sqrt((hd + o) * (hd + o) + rh * rh);
    const float ru = (2.f * (hw + o)) / 2.6f, rv = slope / 2.6f;
    rm.quad(P(-hw - o, topY, hd + o), P(hw + o, topY, hd + o), P(hw + o, ridgeY, 0), P(-hw - o, ridgeY, 0), {0, 0, 1, 1}, sp.roof, ru, rv);
    rm.quad(P(hw + o, topY, -hd - o), P(-hw - o, topY, -hd - o), P(-hw - o, ridgeY, 0), P(hw + o, ridgeY, 0), {0, 0, 1, 1}, sp.roof, ru, rv);
    wm.tri(P(-hw, topY, hd), P(-hw, topY, -hd), P(-hw, ridgeY, 0), tSide, white);
    wm.tri(P(hw, topY, -hd), P(hw, topY, hd), P(hw, ridgeY, 0), tSide, white);
  } else if (sp.roofType == 1) {  // pyramid / spire roof
    const float rh = std::min(hw, hd) * sp.roofH * 1.7f + 1.6f;
    Vector3 apex = P(0, topY + rh, 0);
    const float ru = std::max(1.f, (hw + o) / 1.8f), rv = std::max(1.f, (hd + o) / 1.8f);
    rm.quad(P(-hw - o, topY, hd + o), P(hw + o, topY, hd + o), apex, apex, {0, 0, 1, 1}, sp.roof, ru, rv);
    rm.quad(P(hw + o, topY, -hd - o), P(-hw - o, topY, -hd - o), apex, apex, {0, 0, 1, 1}, sp.roof, ru, rv);
    rm.quad(P(-hw - o, topY, -hd - o), P(-hw - o, topY, hd + o), apex, apex, {0, 0, 1, 1}, sp.roof, rv, ru);
    rm.quad(P(hw + o, topY, hd + o), P(hw + o, topY, -hd - o), apex, apex, {0, 0, 1, 1}, sp.roof, rv, ru);
  } else {  // parapet (flat roof with a low wall)
    const float ph = 0.95f, t = 0.38f;
    boxSides(-hw, hw, hd - t, hd, topY, topY + ph, tSide, white);
    boxSides(-hw, hw, -hd, -hd + t, topY, topY + ph, tSide, white);
    boxSides(-hw, -hw + t, -hd, hd, topY, topY + ph, tSide, white);
    boxSides(hw - t, hw, -hd, hd, topY, topY + ph, tSide, white);
    boxTop(-hw + t, hw - t, -hd + t, hd - t, topY + 0.2f, tStone, white);
  }

  // ---- workshop dressing: the trade should read from the street
  const float rhG = sp.roofType == 0 ? std::min(hw, hd) * 1.1f * sp.roofH + 1.2f : 3.5f;
  const float gy = w.heightAt(b.x, b.y) - 0.3f;
  if (isForge) {
    // stone chimney with a dark cap, a glowing furnace mouth and an anvil in the yard
    const float cu = -hw * 0.58f, cv = -hd * 0.55f, cTop = topY + rhG + 3.2f;
    boxSides(cu - 0.95f, cu + 0.95f, cv - 0.95f, cv + 0.95f, y0, cTop, tStone, Color{112, 104, 98, 255});
    boxSides(cu - 1.15f, cu + 1.15f, cv - 1.15f, cv + 1.15f, cTop, cTop + 0.55f, tStone, Color{70, 64, 62, 255});
    const float fv = hd + 0.07f, fu = hw * 0.12f;
    wm.quad(P(fu - 1.75f, y0, fv), P(fu + 1.75f, y0, fv), P(fu + 1.75f, y0 + 2.9f, fv), P(fu - 1.75f, y0 + 2.9f, fv), tStone, Color{46, 42, 42, 255});
    wm.quad(P(fu - 1.2f, y0 + 0.15f, fv + 0.03f), P(fu + 1.2f, y0 + 0.15f, fv + 0.03f), P(fu + 1.2f, y0 + 2.3f, fv + 0.03f), P(fu - 1.2f, y0 + 2.3f, fv + 0.03f), tFlat, Color{232, 104, 34, 255});
    wm.quad(P(fu - 0.75f, y0 + 0.25f, fv + 0.05f), P(fu + 0.75f, y0 + 0.25f, fv + 0.05f), P(fu + 0.75f, y0 + 1.55f, fv + 0.05f), P(fu - 0.75f, y0 + 1.55f, fv + 0.05f), tFlat, Color{255, 214, 110, 255});
    boxTop(fu - 2.2f, fu + 2.2f, hd + 0.3f, hd + 3.4f, gy + 0.06f, tFlat, Color{214, 128, 60, 255});  // hearth light on the cobbles
    const float au = hw * 0.55f, av = hd + 2.9f;
    boxSides(au - 0.45f, au + 0.45f, av - 0.45f, av + 0.45f, y0, y0 + 0.75f, tWood, Color{130, 100, 72, 255});
    boxSides(au - 0.75f, au + 0.75f, av - 0.28f, av + 0.28f, y0 + 0.75f, y0 + 1.1f, tFlat, Color{84, 88, 98, 255});
    boxSides(au - 0.95f, au + 0.5f, av - 0.2f, av + 0.2f, y0 + 1.1f, y0 + 1.36f, tFlat, Color{108, 112, 122, 255});
    // coal heap and a crate
    boxSides(-hw - 1.6f, -hw - 0.5f, hd + 0.6f, hd + 1.7f, y0, y0 + 0.8f, tFlat, Color{52, 50, 54, 255});
  }
  if (isOpenShop) {
    // trestle bench with work in progress in front of the opening; logs for the sawmill
    const float bu = hw * 0.25f, bv = hd + 1.2f;
    boxSides(bu - 2.0f, bu + 2.0f, bv - 0.35f, bv + 0.35f, y0 + 0.9f, y0 + 1.08f, tWood, Color{196, 158, 106, 255});
    boxSides(bu - 1.8f, bu - 1.55f, bv - 0.28f, bv + 0.28f, y0, y0 + 0.9f, tWood, Color{120, 92, 66, 255});
    boxSides(bu + 1.55f, bu + 1.8f, bv - 0.28f, bv + 0.28f, y0, y0 + 0.9f, tWood, Color{120, 92, 66, 255});
    boxTop(bu - 2.6f, bu + 2.6f, hd + 0.4f, hd + 3.0f, gy + 0.05f, tFlat, Color{222, 196, 150, 255});  // sawdust
    for (int k = 0; k < 3; ++k) {
      const float lu = -hw - 2.4f, lv = hd - 0.4f + (float)(k % 2) * 0.75f, ly = y0 + (float)(k / 2) * 0.72f;
      boxSides(lu, lu + 1.6f, lv, lv + 0.68f, ly, ly + 0.68f, tWood, Color{156, 120, 82, 255});
    }
  }
  if (isStore) {
    // loading platform, sacks and a hoist beam
    boxSides(-hw - 0.6f, hw + 0.6f, hd, hd + 2.0f, y0, y0 + 0.55f, tWood, Color{150, 122, 90, 255});
    boxTop(-hw - 0.6f, hw + 0.6f, hd, hd + 2.0f, y0 + 0.55f, tWood, Color{170, 140, 104, 255});
    for (int k = 0; k < 4; ++k) {
      const float su = -hw + 0.8f + (float)k * 1.1f, sv = hd + 0.5f + (float)(k & 1) * 0.8f;
      boxSides(su, su + 0.75f, sv, sv + 0.7f, y0 + 0.55f, y0 + 1.3f, tFlat, Color{214, 198, 160, 255});
    }
    boxSides(hw - 0.5f, hw - 0.2f, hd - 0.2f, hd + 2.2f, topY - 0.3f, topY, tWood, Color{120, 94, 68, 255});
    boxSides(hw - 0.45f, hw - 0.25f, hd + 2.0f, hd + 2.2f, y0 + 2.2f, topY - 0.3f, tFlat, Color{96, 82, 64, 255});
  }
  if (b.kind == BK_workplace || b.kind == BK_guildhall) {
    // hanging trade sign beside the door, coloured by guild
    static const Color kJobCol[11] = {{214, 196, 128, 255}, {176, 70, 58, 255}, {84, 110, 170, 255}, {204, 110, 62, 255}, {130, 160, 92, 255},
                                      {168, 140, 110, 255}, {164, 128, 86, 255}, {120, 104, 190, 255}, {96, 110, 96, 255}, {86, 142, 124, 255}, {196, 134, 78, 255}};
    const Color jc = kJobCol[((b.job % 11) + 11) % 11];
    const float su = hw + 0.9f, sv = hd + 0.9f, sTop = y0 + 3.5f;
    boxSides(su - 0.14f, su + 0.14f, sv - 0.14f, sv + 0.14f, y0, sTop, tWood, Color{120, 92, 66, 255});
    boxSides(su - 1.15f, su + 0.14f, sv - 0.09f, sv + 0.09f, sTop - 0.2f, sTop, tWood, Color{120, 92, 66, 255});
    wm.quad(P(su - 1.1f, sTop - 1.02f, sv + 0.02f), P(su - 0.1f, sTop - 1.02f, sv + 0.02f), P(su - 0.1f, sTop - 0.3f, sv + 0.02f), P(su - 1.1f, sTop - 0.3f, sv + 0.02f), tFlat, jc);
    wm.quad(P(su - 1.1f, sTop - 1.02f, sv - 0.02f), P(su - 0.1f, sTop - 1.02f, sv - 0.02f), P(su - 0.1f, sTop - 0.3f, sv - 0.02f), P(su - 1.1f, sTop - 0.3f, sv - 0.02f), tFlat, jc);
  }
}

}  // namespace

bool WorldRenderer::buildBuildings() {
  for (auto& z : zones_) {
    if (z.wall.vboId) UnloadMesh(z.wall);
    if (z.roof.vboId) UnloadMesh(z.roof);
  }
  zones_.clear();
  if (!world_ || !atlas_) return false;
  const World& w = *world_;
  const int nS = (int)w.settlements.size();
  std::vector<MB> wallMB((size_t)nS), roofMB((size_t)nS);
  for (int s = 0; s < nS; ++s) {
    wallMB[(size_t)s].atlas = atlas_;
    roofMB[(size_t)s].atlas = atlas_;
  }
  for (const Building& b : w.buildings) {
    if (b.settlement < 0 || b.settlement >= nS) continue;
    float ground = w.heightAt(b.x, b.y) - 0.35f;
    addBuilding(wallMB[(size_t)b.settlement], roofMB[(size_t)b.settlement], w, b, ground);
  }
  for (int s = 0; s < nS; ++s) {
    ZoneMesh z;
    z.wall = wallMB[(size_t)s].toMesh();
    z.roof = roofMB[(size_t)s].toMesh();
    const Settlement& st = w.settlements[(size_t)s];
    z.cx = st.center.x;
    z.cz = st.center.y;
    z.radius = st.radius * 6.0f + 260.f;
    for (const Building& b : w.buildings)
      if (b.settlement == s) ++z.count;
    zones_.push_back(z);
  }
  return true;
}

void WorldRenderer::rebuildBuildings() { buildBuildings(); }

// ---------------------------------------------------------------- world draw

void WorldRenderer::drawWorld(const Camera3D& cam, const Sim& sim, float timeSec, float dayFactor, bool drawPlayerSprite, Vec2 playerPos) {
  if (!ready_ || !world_) return;
  const World& w = *world_;
  spritesDrawn = chunksDrawn = treesDrawn = buildingsDrawn = npcsDrawn = 0;

  Matrix matView = MatrixLookAt(cam.position, cam.target, cam.up);
  float aspect = (float)GetScreenWidth() / (float)std::max(1, GetScreenHeight());
  Matrix matProj = MatrixPerspective(cam.fovy * DEG2RAD, aspect, 0.4f, 4000.f);
  Matrix matVP = MatrixMultiply(matView, matProj);  // raymath composition order: view then projection
  Color fog = fogColorFor(dayFactor, sim.hour() + sim.minuteOfHour() / 60.f);
  float fog3[3] = {fog.r / 255.f, fog.g / 255.f, fog.b / 255.f};
  float light[3];
  lightFor(dayFactor, sim.hour() + sim.minuteOfHour() / 60.f, light);
  float camPos[3] = {cam.position.x, cam.position.y, cam.position.z};

  Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
  Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, Vector3{0, 1, 0}));

  rlDrawRenderBatchActive();
  rlDisableBackfaceCulling();
  rlDisableDepthMask();

  // ---- terrain
  {
    float tr[2] = {tune.buildingRadius * 0.5f, tune.terrainFar};
    rlEnableShader(terrainShader_.id);
    rlSetUniformMatrix(tVP_, matVP);
    setU(tFogCol_, fog3, SHADER_UNIFORM_VEC3);
    setU(tFogRange_, tr, SHADER_UNIFORM_VEC2);
    setU(tLight_, light, SHADER_UNIFORM_VEC3);
    setU(tCam_, camPos, SHADER_UNIFORM_VEC3);
    terrainMat_.maps[MATERIAL_MAP_DIFFUSE].texture = mapTex_;
    terrainMat_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    rlEnableDepthMask();
    for (auto& ch : chunks_) {
      float dx = ch.cx - cam.position.x, dz = ch.cz - cam.position.z;
      float d2 = dx * dx + dz * dz;
      float lim = tune.terrainFar + ch.radius;
      if (d2 > lim * lim) continue;
      if (dx * fwd.x + dz * fwd.z < -ch.radius * 1.2f) continue;
      rlActiveTextureSlot(1);
      rlEnableTexture(detailTex_.id);
      rlActiveTextureSlot(0);
      DrawMesh(ch.mesh, terrainMat_, MatrixIdentity());
      ++chunksDrawn;
    }
    rlDisableDepthMask();
  }

  // ---- water
  {
    float wr[2] = {tune.buildingRadius * 0.5f, tune.terrainFar * 1.15f};
    rlEnableShader(waterShader_.id);
    rlSetUniformMatrix(wVP_, matVP);
    setU(wFogCol_, fog3, SHADER_UNIFORM_VEC3);
    setU(wFogRange_, wr, SHADER_UNIFORM_VEC2);
    setU(wLight_, light, SHADER_UNIFORM_VEC3);
    setU(wCam_, camPos, SHADER_UNIFORM_VEC3);
    setU(wTime_, &timeSec, SHADER_UNIFORM_FLOAT);
    rlActiveTextureSlot(1);
    rlEnableTexture(detailTex_.id);
    rlActiveTextureSlot(0);
    rlEnableDepthMask();
    DrawMesh(waterMesh_, waterMat_, MatrixIdentity());
    rlDisableDepthMask();
  }

  // ---- billboards
  std::vector<Billboard> bb;
  bb.reserve(4096);
  const float camx = cam.position.x, camz = cam.position.z;
  auto lamp = [&](float base, float height, float width, int sprite, float dx, float dz, int rr, int gg, int bl, float limit, float fwdBias) {
    float ddx = dx - camx, ddz = dz - camz;
    float d2 = ddx * ddx + ddz * ddz;
    if (d2 > limit * limit) return false;
    if (fwdBias > 0.f && ddx * fwd.x + ddz * fwd.z < -width * fwdBias) return false;
    Billboard b;
    b.x = dx;
    b.y = base;
    b.z = dz;
    b.w = width;
    b.h = height;
    b.sprite = sprite;
    b.r = (unsigned char)rr;
    b.g = (unsigned char)gg;
    b.b = (unsigned char)bl;
    bb.push_back(b);
    return true;
  };

  // trees & clutter: iterate the cells inside the tree radius
  {
    int c0x = std::max(0, w.toCell(camx - tune.treeRadius)), c1x = std::min(w.S - 1, w.toCell(camx + tune.treeRadius));
    int c0y = std::max(0, w.toCell(camz - tune.treeRadius)), c1y = std::min(w.S - 1, w.toCell(camz + tune.treeRadius));
    float r2 = tune.treeRadius * tune.treeRadius;
    for (int cy = c0y; cy <= c1y; ++cy)
      for (int cx = c0x; cx <= c1x; ++cx) {
        size_t i = (size_t)cy * w.S + cx;
        uint8_t bio = w.biome[i];
        if (bio != B_Forest && bio != B_Grass && bio != B_Farm) continue;
        Vec2 cc = w.cellCenter(cx, cy);
        float ddx = cc.x - camx, ddz = cc.y - camz;
        if (ddx * ddx + ddz * ddz > r2) continue;
        int n = 0;
        if (bio == B_Forest) n = 2 + (int)(hash2(cx, cy, 5) & 1);
        else if (bio == B_Grass && hashFloat(cx / 3, cy / 3, 91) > 0.86f) n = 1;
        else if (bio == B_Farm && hashFloat(cx, cy, 71) > 0.93f) n = 1;
        for (int k = 0; k < n; ++k) {
          uint64_t hs = hash2(cx * 3 + k, cy * 7 + k * 13, 1234);
          float jx = ((hs & 0xFFFF) / 65535.f - 0.5f) * w.cell * 0.86f;
          float jz = (((hs >> 16) & 0xFFFF) / 65535.f - 0.5f) * w.cell * 0.86f;
          float px = cc.x + jx, pz = cc.y + jz;
          if (w.biomeAt(px, pz) != bio) continue;
          float r = hashFloat(cx * 5 + k, cy * 11 + k, 4321);
          int sp = idxOak_;
          if (bio == B_Farm || bio == B_Grass) {
            sp = hashFloat(cx + k, cy, 88) < 0.75f ? idxBush_ : idxOak_;
          } else {
            float h = w.hClamp(cx, cy);
            if (r < 0.42f) sp = idxOak_;
            else if (r < 0.74f) sp = idxPine_;
            else if (r < 0.90f) sp = idxBirch_;
            else if (r < 0.96f) sp = idxOak_;
            else sp = idxDead_;
            if (h > 80.f && r < 0.8f) sp = idxPine_;
          }
          if (sp < 0) continue;
          const SpriteInfo& si = atlas_->info(sp);
          float amb = 0.86f + 0.26f * hashFloat(cx * 7 + k, cy * 3 + k, 777);
          float hgt = (sp == idxBush_ ? 2.2f : 9.5f) + 5.5f * r;
          float ground = w.heightAt(px, pz) - 0.25f;
          if (ground < -0.4f) continue;
          if (lamp(ground, hgt, hgt * si.aspect, sp, px, pz, (int)(255 * amb), (int)(255 * amb), (int)(252 * amb), tune.treeRadius + 30.f, 0.3f)) ++treesDrawn;
        }
      }
  }

  // NPCs
  {
    const int jobCount = sim.jobs.count();
    for (auto& a : sim.agents) {
      if (!a.alive) continue;
      float dx = a.x - camx, dz = a.y - camz;
      float d2 = dx * dx + dz * dz;
      if (d2 > tune.npcRadius * tune.npcRadius) continue;
      if (a.activity == ACT_sleep) continue;
      const int jb = std::min<int>(a.job, jobCount - 1);
      int sp = -1;
      if (a.job < npcSprite_.size()) sp = npcSprite_[a.job];
      if (sp < 0) {
        sp = atlas_->find("npc_" + sim.jobs.at(jb).id);
        if (sp < 0) sp = atlas_->find("npc_farm");
        if (a.job < npcSprite_.size()) npcSprite_[a.job] = sp;
      }
      if (sp < 0) continue;
      if (a.activity == ACT_work && a.loc == LOC_work && jb < (int)workSprite_.size()) {
        // working figures swing their tools: two frames, each worker a little out of phase
        if (workSprite_[(size_t)jb][0] < 0) {
          workSprite_[(size_t)jb][0] = atlas_->find("npc_" + sim.jobs.at(jb).id + "_w1");
          workSprite_[(size_t)jb][1] = atlas_->find("npc_" + sim.jobs.at(jb).id + "_w2");
        }
        int fr = (int)(timeSec * 2.6f + a.id * 0.53f) & 1;
        if (workSprite_[(size_t)jb][fr] >= 0) sp = workSprite_[(size_t)jb][fr];
      }
      const SpriteInfo& si = atlas_->info(sp);
      float hgt = 1.78f;
      float bob = (a.activity == ACT_walk) ? std::fabs(std::sin(timeSec * 7.f + a.id * 0.7f)) * 0.08f : 0.f;
      static const float tints[6] = {1.0f, 0.92f, 1.06f, 0.86f, 1.0f, 0.96f};
      float am = tints[a.spriteSet % 6];
      int rr = (int)(255 * std::min(1.f, am + 0.02f)), gg = (int)(246 * am), bl = (int)(236 * am);
      float ground = w.heightAt(a.x, a.y) - 0.02f;
      if (lamp(ground + bob, hgt, hgt * si.aspect, sp, a.x, a.y, rr, gg, bl, tune.npcRadius + 10.f, 0.6f)) ++npcsDrawn;
      // speech bubble while chatting; both speakers of a conversation share one colour
      if (idxBubble_ >= 0 && a.chatUntil > sim.minute() && a.chatWith != 0) {
        static const unsigned char kChatCol[12][3] = {{255, 122, 122}, {255, 176, 84}, {250, 226, 104}, {150, 226, 120}, {96, 214, 190}, {110, 180, 255},
                                                      {154, 148, 255}, {226, 134, 255}, {255, 140, 190}, {190, 210, 120}, {130, 200, 150}, {240, 160, 90}};
        const uint32_t lo = std::min<uint32_t>(a.id, a.chatWith), hi = std::max<uint32_t>(a.id, a.chatWith);
        const uint32_t pp = (lo * 2654435761u) ^ (hi * 40503u + 12345u);
        const unsigned char* cc = kChatCol[pp % 12u];
        const SpriteInfo& bs = atlas_->info(idxBubble_);
        const float bh = 0.82f, bw = bh * bs.aspect;
        const float by = ground + hgt + 0.16f;
        lamp(by, bh, bw, idxBubble_, a.x, a.y, cc[0], cc[1], cc[2], tune.npcRadius + 10.f, 0.f);
        if (idxBubbleDots_[0] >= 0) {
          // typing dots, placed in the bubble's pixel frame so they sit exactly on its face; nudged toward the camera
          const float tx = cam.position.x - a.x, tz = cam.position.z - a.y;
          const float tl = std::sqrt(tx * tx + tz * tz) + 1e-3f;
          const int df = (int)(timeSec * 3.6f + a.id * 0.41f) % 3;
          const SpriteInfo& ds = atlas_->info(idxBubbleDots_[df]);
          const float px = bh / std::max(1.f, bs.uv.height);
          const float dh = ds.uv.height * px, dw = ds.uv.width * px;
          const float dTopFromBubbleTop = (ds.uv.y - bs.uv.y) * px;   // dots row offset from the bubble top
          const float dCenterY = (by + bh) - dTopFromBubbleTop - dh * 0.5f;
          lamp(dCenterY - dh * 0.5f, dh, dw, idxBubbleDots_[df], a.x + tx / tl * 0.09f, a.y + tz / tl * 0.09f, 255, 255, 255, tune.npcRadius + 10.f, 0.f);
        }
      }
    }
  }

  // player sprite (third person)
  if (drawPlayerSprite && idxPlayer_ >= 0) {
    const SpriteInfo& si = atlas_->info(idxPlayer_);
    float hgt = 1.86f;
    lamp(w.heightAt(playerPos.x, playerPos.y) - 0.02f, hgt, hgt * si.aspect, idxPlayer_, playerPos.x, playerPos.y, 255, 255, 255, 30.f, 0.f);
  }

  // smoke drifting from forge and engine-house chimneys
  if (idxSmoke_[0] >= 0) {
    std::vector<int> nbx;
    w.buildingsNear(camx, camz, 420.f, nbx);
    for (int bi : nbx) {
      const Building& b = w.buildings[(size_t)bi];
      if (b.spriteName != "forge" && b.spriteName != "grand_forge" && b.spriteName != "engine_house") continue;
      const float fx = std::cos(b.rot), fz = std::sin(b.rot);
      const float px = -fz, pz = fx;
      const float cu = -b.w * 0.29f, cv = -b.d * 0.27f;  // chimney position in the building frame
      const float cxw = b.x + px * cu + fx * cv, czw = b.y + pz * cu + fz * cv;
      const float baseY = w.heightAt(b.x, b.y) - 0.35f + b.h * 1.0f + 5.2f;
      for (int k = 0; k < 3; ++k) {
        float ph = hashFloat(bi * 7 + k, 3, 99);
        float t = std::fmod(timeSec * 0.16f + ph, 1.f);
        float sz = 1.3f + t * 3.4f;
        int shade = 236 - (int)(t * 70);
        int fr = ((int)(timeSec * 3.f + k) + k) & 1;
        lamp(baseY + t * 10.5f, sz, sz, idxSmoke_[fr >= 0 ? fr : 0], cxw + (ph - 0.5f) * 1.2f + t * 2.2f, czw + (ph - 0.5f) * 0.8f - t * 0.8f, shade, shade, shade + 4,
             440.f, 0.f);
      }
    }
  }

  // ---- 3D buildings: one wall mesh + one roof mesh per settlement
  {
    float br[2] = {tune.buildingRadius * 0.55f, tune.terrainFar};
    rlEnableShader(spriteShader_.id);
    rlSetUniformMatrix(sVP_, matVP);
    setU(sFogCol_, fog3, SHADER_UNIFORM_VEC3);
    setU(sFogRange_, br, SHADER_UNIFORM_VEC2);
    setU(sLight_, light, SHADER_UNIFORM_VEC3);
    setU(sCam_, camPos, SHADER_UNIFORM_VEC3);
    rlEnableDepthTest();
    rlEnableDepthMask();
    for (auto& z : zones_) {
      float dx = z.cx - camx, dz = z.cz - camz;
      float lim = tune.buildingRadius + z.radius;
      if (dx * dx + dz * dz > lim * lim) continue;
      if (dx * fwd.x + dz * fwd.z < -z.radius) continue;
      if (z.wall.vboId) DrawMesh(z.wall, wallMat_, MatrixIdentity());
      if (z.roof.vboId) DrawMesh(z.roof, roofMat_, MatrixIdentity());
      buildingsDrawn += z.count;
    }
    rlDisableDepthMask();
  }

  // ---- sprites (trees, NPCs, player): one dynamic mesh drawn with the sprite shader
  {
    if (bb.size() > (size_t)kMaxSpriteQuads && !spriteCapWarned_) {
      spriteCapWarned_ = true;
      std::fprintf(stderr, "[render] warning: sprite quad cap %d hit (%zu billboards); some sprites are truncated\n", kMaxSpriteQuads,
                   bb.size());
    }
    const int n = (int)std::min<size_t>(bb.size(), (size_t)kMaxSpriteQuads);
    if (n > 0) {
      std::vector<float> v((size_t)n * 12), uv((size_t)n * 8);
      std::vector<unsigned char> col((size_t)n * 16);
      const float aw = (float)atlas_->tex.width, ah = (float)atlas_->tex.height;
      for (int i = 0; i < n; ++i) {
        const Billboard& b = bb[(size_t)i];
        const SpriteInfo& si = atlas_->info(b.sprite);
        const float u0 = si.uv.x / aw, u1 = (si.uv.x + si.uv.width) / aw;
        const float v0 = si.uv.y / ah, v1 = (si.uv.y + si.uv.height) / ah;
        const float hw = b.w * 0.5f, rx = right.x * hw, rz = right.z * hw;
        const float y0 = b.y, y1 = b.y + b.h;
        float* p = &v[(size_t)i * 12];
        p[0] = b.x - rx; p[1] = y0; p[2] = b.z - rz;
        p[3] = b.x - rx; p[4] = y1; p[5] = b.z - rz;
        p[6] = b.x + rx; p[7] = y1; p[8] = b.z + rz;
        p[9] = b.x + rx; p[10] = y0; p[11] = b.z + rz;
        float* q = &uv[(size_t)i * 8];
        q[0] = u0; q[1] = v1; q[2] = u0; q[3] = v0; q[4] = u1; q[5] = v0; q[6] = u1; q[7] = v1;
        for (int k = 0; k < 16; k += 4) {
          unsigned char* c = &col[(size_t)i * 16 + k];
          c[0] = b.r; c[1] = b.g; c[2] = b.b; c[3] = 255;
        }
        ++spritesDrawn;
      }
      UpdateMeshBuffer(spriteMesh_, 0, v.data(), (int)(v.size() * sizeof(float)), 0);
      UpdateMeshBuffer(spriteMesh_, 1, uv.data(), (int)(uv.size() * sizeof(float)), 0);
      UpdateMeshBuffer(spriteMesh_, 3, col.data(), (int)col.size(), 0);
      spriteMesh_.vertexCount = n * 4;
      spriteMesh_.triangleCount = n * 2;
      rlEnableShader(spriteShader_.id);
      rlSetUniformMatrix(sVP_, matVP);
      setU(sFogCol_, fog3, SHADER_UNIFORM_VEC3);
      float sr[2] = {tune.npcRadius * 1.15f, tune.npcRadius * 2.6f};
      setU(sFogRange_, sr, SHADER_UNIFORM_VEC2);
      setU(sLight_, light, SHADER_UNIFORM_VEC3);
      setU(sCam_, camPos, SHADER_UNIFORM_VEC3);
      DrawMesh(spriteMesh_, spriteMat_, MatrixIdentity());
      rlDisableShader();
    }
  }
  static int traceFrame = 0;
  if (std::getenv("TEST_GOALS_TRACE") && (++traceFrame % 120) == 0)
    std::fprintf(stderr, "[trace] draw: chunks=%d buildings=%d sprites=%d trees=%d npcs=%d billboards=%zu\n", chunksDrawn, buildingsDrawn, spritesDrawn, treesDrawn, npcsDrawn, bb.size());
  rlEnableDepthTest();
  rlEnableDepthMask();
  rlEnableBackfaceCulling();
}
