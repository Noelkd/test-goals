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
  float crop = 1.f;  // share of the sprite shown, from the top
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

  // cobbles for the streets
  Image pimg = GenImageColor(128, 128, Color{112, 104, 94, 255});
  for (int row = 0; row < 8; ++row)
    for (int k = 0; k < 8; ++k) {
      const int x = k * 16 + ((row & 1) ? 8 : 0), y = row * 16, sh = 132 + (int)(hashFloat(k, row, 61) * 44);
      const Color c{(unsigned char)(sh + 6), (unsigned char)sh, (unsigned char)(sh - 12), 255};
      const int wd = 12 + (int)(hashFloat(k, row, 62) * 3), ht = 12 + (int)(hashFloat(k, row, 63) * 3);
      for (int yy = 0; yy < ht; ++yy)
        for (int xx = 0; xx < wd; ++xx) {
          if ((xx == 0 || xx == wd - 1) && (yy < 2 || yy > ht - 3)) continue;
          ImageDrawPixel(&pimg, (x + xx + 1) % 128, (y + yy + 1) % 128, c);
        }
    }
  ImageMipmaps(&pimg);
  paveTex_ = LoadTextureFromImage(pimg);
  SetTextureFilter(paveTex_, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(paveTex_, TEXTURE_WRAP_REPEAT);
  UnloadImage(pimg);
  paveMat_ = LoadMaterialDefault();
  paveMat_.shader = spriteShader_;
  paveMat_.maps[MATERIAL_MAP_DIFFUSE].texture = paveTex_;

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
  if (groundTex_.id) UnloadTexture(groundTex_);
  groundTex_ = {};
  if (detailTex_.id) UnloadTexture(detailTex_);
  detailTex_ = {};
  if (terrainShader_.id) UnloadShader(terrainShader_);
  if (waterShader_.id) UnloadShader(waterShader_);
  for (auto& z : zones_) {
    if (z.wall.vboId) UnloadMesh(z.wall);
    if (z.roof.vboId) UnloadMesh(z.roof);
  }
  zones_.clear();
  for (auto& z : streets_)
    if (z.wall.vboId) UnloadMesh(z.wall);
  streets_.clear();
  for (auto& m : near_)
    if (m.vboId) UnloadMesh(m);
  near_.clear();
  if (paveTex_.id) UnloadTexture(paveTex_);
  paveTex_ = {};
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
  if (paveMat_.maps) dropMat(paveMat_);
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
  // one idle and two working sprites per occupation, sized by the XML tables
  const int occs = jobs ? jobs->occCount() : 0;
  npcSprite_.assign((size_t)occs, -1);
  workSprite_.assign((size_t)occs, std::array<int, 2>{-1, -1});
  for (int o = 0; o < occs; ++o) {
    // a few guilds wear a uniform; everybody else is dressed by trade
    std::string base = "occ_" + jobs->occ(o).id;
    if (atlas_->find(base) < 0) base = "npc_" + jobs->at(jobs->occ(o).guild).id;
    if (atlas_->find(base) < 0) base = "npc_farm";
    npcSprite_[(size_t)o] = atlas_->find(base);
    workSprite_[(size_t)o] = {atlas_->find(base + "_w1"), atlas_->find(base + "_w2")};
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
  auto hillshade = [&](std::vector<uint8_t>& rgb) {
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
  };
  std::vector<uint8_t> rgb;
  paintMap(w, rgb, true);
  hillshade(rgb);
  if (groundTex_.id) UnloadTexture(groundTex_);
  groundTex_ = LoadTextureFromImage(Image{rgb.data(), S, S, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8});
  SetTextureFilter(groundTex_, TEXTURE_FILTER_BILINEAR);
  SetTextureWrap(groundTex_, TEXTURE_WRAP_CLAMP);
  paintMap(w, rgb);
  hillshade(rgb);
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
  bool full() const { return v.size() / 3 > 58000; }  // the indices are 16 bit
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
  const Rectangle tWood = A->tileUv("wood_plain"), tStone = A->tileUv("stone_plain"), tWater = A->tileUv("water"), tSail = A->tileUv("sail"), tFlat = A->tileUv("flat");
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
  const bool open = !b.rooms.empty();
  const float yF = open ? b.floorY - 0.02f : y0;  // the walls stand on a stone footing level with the floor
  const float topY = yF + H;
  const bool isForge = b.spriteName == "forge" || b.spriteName == "grand_forge" || b.spriteName == "engine_house";
  const bool isOpenShop = b.spriteName == "workshop" || b.spriteName == "sawmill";  // timber yard workshops stand open-fronted
  const bool isStore = b.spriteName == "granary";
  // The upper floors of the better houses jut out over the street.
  const bool house = b.kind == BK_home;
  const float jetty = open && house && b.spriteName != "house_small" ? 0.45f : 0.f;
  const float hdF = hd + jetty;
  if (open) {
    boxSides(-hw, hw, -hd, hd, b.baseY, yF, tStone, Color{150, 146, 140, 255});
    const float dw = doorHalf(b), dTop = yF + 2.15f, yM = yF + std::min(std::max(2.7f, ceilingHeight(b) + 0.1f), H * 0.62f);
    auto part = [&](float u0, float u1, float s0, float s1, float ya, float yb, float t0, float t1, float v) {
      const Rectangle t{tFront.x + tFront.width * s0, tFront.y + tFront.height * t0, tFront.width * (s1 - s0), tFront.height * (t1 - t0)};
      wm.quad(P(u0, ya, v), P(u1, ya, v), P(u1, yb, v), P(u0, yb, v), t, white);
    };
    part(-hw, -dw, 0.f, 0.34f, yF, yM, 0.56f, 1.f, hd);
    part(dw, hw, 0.69f, 1.f, yF, yM, 0.56f, 1.f, hd);
    wm.quad(P(-dw, dTop, hd), P(dw, dTop, hd), P(dw, yM, hd), P(-dw, yM, hd), tWood, Color{170, 150, 130, 255});
    part(-hw, hw, 0.f, 1.f, yM, topY, 0.f, 0.56f, hdF);
    if (jetty > 0.f) {
      wm.quad(P(-hw, yM, hd), P(hw, yM, hd), P(hw, yM, hdF), P(-hw, yM, hdF), tWood, Color{120, 96, 74, 255});
      for (int side = -1; side <= 1; side += 2) wm.quad(P(side * hw, yM, hd), P(side * hw, yM, hdF), P(side * hw, topY, hdF), P(side * hw, topY, hd), tSide, white);
      for (float bu = -hw + 0.3f; bu < hw; bu += 1.1f) boxSides(bu - 0.09f, bu + 0.09f, hd, hdF + 0.06f, yM - 0.2f, yM, tWood, Color{120, 96, 74, 255});
    }
    // door frame and step
    for (int side = -1; side <= 1; side += 2) boxSides(side * (dw + 0.08f) - 0.08f, side * (dw + 0.08f) + 0.08f, hd - 0.05f, hd + 0.07f, yF, dTop + 0.14f, tWood, Color{110, 84, 62, 255});
    boxSides(-dw - 0.16f, dw + 0.16f, hd - 0.05f, hd + 0.07f, dTop, dTop + 0.16f, tWood, Color{110, 84, 62, 255});
    boxSides(-dw - 0.2f, dw + 0.2f, hd, hd + 0.55f, b.baseY, yF - 0.12f, tStone, white);
    boxTop(-dw - 0.2f, dw + 0.2f, hd, hd + 0.55f, yF - 0.12f, tStone, white);
  } else {
    wm.quad(P(-hw, yF, hd), P(hw, yF, hd), P(hw, topY, hd), P(-hw, topY, hd), tFront, white);
  }
  wm.quad(P(hw, yF, -hd), P(-hw, yF, -hd), P(-hw, topY, -hd), P(hw, topY, -hd), tSide, white);
  wm.quad(P(-hw, yF, -hd), P(-hw, yF, hd), P(-hw, topY, hd), P(-hw, topY, -hd), tSide, white);
  wm.quad(P(hw, yF, hd), P(hw, yF, -hd), P(hw, topY, -hd), P(hw, topY, hd), tSide, white);
  const float o = 0.45f, ou = house ? 0.02f : o;  // terraced roofs meet edge to edge
  if (sp.roofType == 0) {  // gable roof, ridge along the width
    const float rh = std::min(hw, hd) * 1.1f * sp.roofH + 1.2f;
    const float ridgeY = topY + rh, mv = jetty * 0.5f;
    const float slope = std::sqrt((hd + o) * (hd + o) + rh * rh);
    const float ru = (2.f * (hw + ou)) / 2.6f, rv = slope / 2.6f;
    rm.quad(P(-hw - ou, topY, hdF + o), P(hw + ou, topY, hdF + o), P(hw + ou, ridgeY, mv), P(-hw - ou, ridgeY, mv), {0, 0, 1, 1}, sp.roof, ru, rv);
    rm.quad(P(hw + ou, topY, -hd - o), P(-hw - ou, topY, -hd - o), P(-hw - ou, ridgeY, mv), P(hw + ou, ridgeY, mv), {0, 0, 1, 1}, sp.roof, ru, rv);
    wm.tri(P(-hw, topY, hdF), P(-hw, topY, -hd), P(-hw, ridgeY, mv), tSide, white);
    wm.tri(P(hw, topY, -hd), P(hw, topY, hdF), P(hw, ridgeY, mv), tSide, white);
    if (house) {
      const float cu = (b.id & 1 ? 1.f : -1.f) * (hw - 0.8f), cv = -hd * 0.35f;
      boxSides(cu - 0.35f, cu + 0.35f, cv - 0.35f, cv + 0.35f, topY, ridgeY + 0.9f, tStone, Color{150, 140, 130, 255});
      boxTop(cu - 0.35f, cu + 0.35f, cv - 0.35f, cv + 0.35f, ridgeY + 0.9f, tFlat, Color{40, 36, 34, 255});
    }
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
    const float au = hw * 0.62f, av = hd + 0.75f;
    boxSides(au - 0.4f, au + 0.4f, av - 0.35f, av + 0.35f, gy, y0 + 0.95f, tWood, Color{130, 100, 72, 255});
    boxSides(au - 0.7f, au + 0.7f, av - 0.24f, av + 0.24f, y0 + 0.95f, y0 + 1.3f, tFlat, Color{84, 88, 98, 255});
    boxTop(au - 0.7f, au + 0.7f, av - 0.24f, av + 0.24f, y0 + 1.3f, tFlat, Color{116, 120, 130, 255});
    boxSides(-hw + 0.3f, -hw + 1.5f, hd + 0.05f, hd + 0.9f, gy, y0 + 0.9f, tFlat, Color{52, 50, 54, 255});  // coal
    boxTop(-hw + 0.3f, -hw + 1.5f, hd + 0.05f, hd + 0.9f, y0 + 0.9f, tFlat, Color{60, 58, 62, 255});
  }
  if (isOpenShop) {
    // a trestle against the wall, and timber beside it
    const float bu = hw * 0.62f, bv = hd + 0.5f;
    boxSides(bu - 1.1f, bu + 1.1f, bv - 0.32f, bv + 0.32f, y0 + 1.2f, y0 + 1.32f, tWood, Color{196, 158, 106, 255});
    boxTop(bu - 1.1f, bu + 1.1f, bv - 0.32f, bv + 0.32f, y0 + 1.32f, tWood, Color{210, 172, 120, 255});
    for (int side = -1; side <= 1; side += 2) boxSides(bu + side * 0.9f - 0.1f, bu + side * 0.9f + 0.1f, bv - 0.25f, bv + 0.25f, gy, y0 + 1.2f, tWood, Color{120, 92, 66, 255});
    for (int k = 0; k < 3; ++k) {
      const float lv = hd + 0.05f + (float)(k % 2) * 0.42f, ly = y0 + 0.2f + (float)(k / 2) * 0.4f;
      boxSides(-hw + 0.3f, -hw + 2.1f, lv, lv + 0.4f, ly, ly + 0.4f, tWood, Color{156, 120, 82, 255});
      boxTop(-hw + 0.3f, -hw + 2.1f, lv, lv + 0.4f, ly + 0.4f, tWood, Color{170, 134, 94, 255});
    }
  }
  if (isStore) {
    // sacks by the wall and a hoist beam
    for (int k = 0; k < 3; ++k) {
      const float su = -hw + 0.4f + (float)k * 0.9f;
      boxSides(su, su + 0.75f, hd + 0.05f, hd + 0.7f, gy, y0 + 1.f, tFlat, Color{214, 198, 160, 255});
      boxTop(su, su + 0.75f, hd + 0.05f, hd + 0.7f, y0 + 1.f, tFlat, Color{224, 208, 170, 255});
    }
    boxSides(hw - 0.5f, hw - 0.2f, hd - 0.2f, hd + 2.2f, topY - 0.3f, topY, tWood, Color{120, 94, 68, 255});
    boxSides(hw - 0.45f, hw - 0.25f, hd + 2.0f, hd + 2.2f, y0 + 2.2f, topY - 0.3f, tFlat, Color{96, 82, 64, 255});
  }
  if (b.kind == BK_workplace || b.kind == BK_guildhall) {
    // hanging trade sign beside the door, coloured by guild
    static const Color kJobCol[11] = {{214, 196, 128, 255}, {176, 70, 58, 255}, {84, 110, 170, 255}, {204, 110, 62, 255}, {130, 160, 92, 255},
                                      {168, 140, 110, 255}, {164, 128, 86, 255}, {120, 104, 190, 255}, {96, 110, 96, 255}, {86, 142, 124, 255}, {196, 134, 78, 255}};
    const Color jc = kJobCol[((b.job % 11) + 11) % 11];
    const float su = doorHalf(b) + 0.55f, sTop = yF + 3.1f;
    boxSides(su - 0.06f, su + 0.06f, hd, hd + 1.15f, sTop - 0.1f, sTop, tWood, Color{120, 92, 66, 255});
    boxSides(su - 0.04f, su + 0.04f, hd + 0.25f, hd + 1.1f, sTop - 0.85f, sTop - 0.12f, tFlat, jc);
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
  std::vector<std::vector<const Building*>> byTown((size_t)nS);
  for (const Building& b : w.buildings)
    if (b.settlement >= 0 && b.settlement < nS) byTown[(size_t)b.settlement].push_back(&b);
  for (int s = 0; s < nS; ++s) {
    MB wall, roof;
    int count = 0;
    const Settlement& st = w.settlements[(size_t)s];
    auto flush = [&] {
      ZoneMesh z;
      z.wall = wall.toMesh();
      z.roof = roof.toMesh();
      z.cx = st.center.x;
      z.cz = st.center.y;
      z.radius = st.radius * 6.0f + 260.f;
      z.count = count;
      zones_.push_back(z);
      wall = MB{}, roof = MB{}, count = 0;
      wall.atlas = roof.atlas = atlas_;
    };
    wall.atlas = roof.atlas = atlas_;
    for (const Building* b : byTown[(size_t)s]) {
      addBuilding(wall, roof, w, *b, w.heightAt(b->x, b->y) - 0.35f);
      ++count;
      if (wall.full() || roof.full()) flush();
    }
    if (count) flush();
  }
  buildStreets();
  nearAt_ = {1e9f, 0, 0};
  return true;
}

// Cobbled lanes and squares, laid on the drawn ground.
void WorldRenderer::buildStreets() {
  for (auto& z : streets_)
    if (z.wall.vboId) UnloadMesh(z.wall);
  streets_.clear();
  const World& w = *world_;
  for (auto& s : w.settlements) {
    MB m;
    ZoneMesh z;
    z.cx = s.center.x, z.cz = s.center.y, z.radius = s.radius * 1.2f;
    auto vert = [&](float x, float y, Color c) { return m.vert(x, w.surfaceAt(x, y) + 0.07f, y, x / 4.f, y / 4.f, c); };
    auto flush = [&] {
      z.wall = m.toMesh();
      streets_.push_back(z);
      m = MB{};
    };
    const Color mid{226, 220, 208, 255}, edge{176, 166, 148, 255};
    for (auto& l : s.lanes) {
      const float len = dist(l.a, l.b);
      const Vec2 d = (l.b - l.a) * (1.f / std::max(0.01f, len)), n{-d.y, d.x};
      const int k = std::max(1, (int)std::ceil(len / 4.f));
      int prev[3] = {0, 0, 0};
      for (int i = 0; i <= k; ++i) {
        const Vec2 c = l.a + d * (len * (float)i / (float)k);
        const int cur[3] = {vert(c.x - n.x * l.half, c.y - n.y * l.half, edge), vert(c.x, c.y, mid), vert(c.x + n.x * l.half, c.y + n.y * l.half, edge)};
        if (i > 0)
          for (int q = 0; q < 2; ++q) m.quadIdx(prev[q], prev[q + 1], cur[q + 1], cur[q]);
        std::copy(cur, cur + 3, prev);
      }
      for (const Vec2& c : {l.a, l.b}) {  // round off corners and junctions
        const int o = vert(c.x, c.y, mid);
        int last = -1;
        for (int i = 0; i <= 10; ++i) {
          const float a = (float)i * 0.6283185f;
          const int v = vert(c.x + std::cos(a) * l.half, c.y + std::sin(a) * l.half, edge);
          if (last >= 0) m.idx.push_back((unsigned short)o), m.idx.push_back((unsigned short)last), m.idx.push_back((unsigned short)v);
          last = v;
        }
      }
      if (m.full()) flush();
    }
    const size_t n = s.square.size();
    const int rings = 10;
    for (size_t i = 0; i < n; ++i) {
      const Vec2 a = s.square[i] - s.plaza, b = s.square[(i + 1) % n] - s.plaza;
      const int cols = std::max(1, (int)(dist(a, b) / 6.f));
      for (int q = 0; q < rings; ++q)
        for (int c = 0; c < cols; ++c) {
          auto at = [&](int qq, int cc) {
            const Vec2 e = s.plaza + (a + (b - a) * ((float)cc / (float)cols)) * ((float)qq / (float)rings);
            return vert(e.x, e.y, mid);
          };
          const int v0 = at(q, c), v1 = at(q, c + 1), v2 = at(q + 1, c + 1), v3 = at(q + 1, c);
          m.quadIdx(v0, v1, v2, v3);
        }
      if (m.full()) flush();
    }
    if (!m.idx.empty()) flush();
  }
}

namespace {

// Floors, plaster, partitions and furniture of one building.
void addInterior(MB& m, const Building& b) {
  const SpriteAtlas* A = m.atlas;
  const Rectangle tFlat = A->tileUv("flat"), tWood = A->tileUv("wood_plain"), tStone = A->tileUv("stone_plain");
  const float hw = b.w * 0.5f - 0.2f, hd = b.d * 0.5f - 0.2f, y0 = b.floorY, y1 = y0 + ceilingHeight(b), dw = doorHalf(b);
  const bool stone = b.kind == BK_guildhall || b.spriteName == "temple" || b.spriteName == "forge" || b.spriteName == "grand_forge" || b.spriteName == "jail";
  auto P = [&](float u, float y, float v) {
    const Vec2 q = b.toWorld(u, v);
    return Vector3{q.x, y, q.y};
  };
  auto shade = [](Color c, float f) { return Color{(unsigned char)std::min(255.f, c.r * f), (unsigned char)std::min(255.f, c.g * f), (unsigned char)std::min(255.f, c.b * f), 255}; };
  auto box = [&](float u0, float u1, float v0, float v1, float ya, float yb, Rectangle t, Color c, bool top = true) {
    m.quad(P(u0, ya, v1), P(u1, ya, v1), P(u1, yb, v1), P(u0, yb, v1), t, c);
    m.quad(P(u1, ya, v0), P(u0, ya, v0), P(u0, yb, v0), P(u1, yb, v0), t, c);
    m.quad(P(u0, ya, v0), P(u0, ya, v1), P(u0, yb, v1), P(u0, yb, v0), t, shade(c, 0.86f));
    m.quad(P(u1, ya, v1), P(u1, ya, v0), P(u1, yb, v0), P(u1, yb, v1), t, shade(c, 0.86f));
    if (top) m.quad(P(u0, yb, v1), P(u1, yb, v1), P(u1, yb, v0), P(u0, yb, v0), t, shade(c, 1.12f));
  };
  auto wallU = [&](float u0, float u1, float v, float ya, float yb, Color c) { m.quad(P(u0, ya, v), P(u1, ya, v), P(u1, yb, v), P(u0, yb, v), tFlat, c); };
  auto wallV = [&](float v0, float v1, float u, float ya, float yb, Color c) { m.quad(P(u, ya, v0), P(u, ya, v1), P(u, yb, v1), P(u, yb, v0), tFlat, c); };
  const Color plaster = stone ? Color{176, 170, 160, 255} : Color{222, 208, 180, 255}, beam{104, 80, 60, 255};

  // floor and ceiling in boards or flags of about two metres
  const int nu = std::max(1, (int)(hw)), nv = std::max(1, (int)(hd));
  for (int i = 0; i < nu; ++i)
    for (int j = 0; j < nv; ++j) {
      const float u0 = -hw + 2 * hw * i / nu, u1 = -hw + 2 * hw * (i + 1) / nu, v0 = -hd + 2 * hd * j / nv, v1 = -hd + 2 * hd * (j + 1) / nv;
      m.quad(P(u0, y0, v1), P(u1, y0, v1), P(u1, y0, v0), P(u0, y0, v0), stone ? tStone : tWood, stone ? Color{200, 196, 190, 255} : Color{214, 190, 160, 255});
    }
  m.quad(P(-hw, y1, hd), P(hw, y1, hd), P(hw, y1, -hd), P(-hw, y1, -hd), tFlat, Color{150, 126, 98, 255});
  for (float v = -hd + 0.8f; v < hd; v += 1.5f) box(-hw, hw, v - 0.09f, v + 0.09f, y1 - 0.17f, y1, tFlat, beam, false);
  // outer walls from inside
  wallU(-hw, hw, -hd, y0, y1, shade(plaster, 0.94f));
  wallV(-hd, hd, -hw, y0, y1, shade(plaster, 0.88f));
  wallV(-hd, hd, hw, y0, y1, shade(plaster, 0.88f));
  wallU(-hw, -dw, hd, y0, y1, plaster);
  wallU(dw, hw, hd, y0, y1, plaster);
  wallU(-dw, dw, hd, y0 + 2.15f, y1, plaster);
  m.quad(P(-dw, y0, hd + 0.25f), P(dw, y0, hd + 0.25f), P(dw, y0, hd), P(-dw, y0, hd), tStone, Color{170, 160, 150, 255});  // threshold
  for (int side = -1; side <= 1; side += 2) {
    wallV(hd, hd + 0.2f, side * dw, y0, y0 + 2.15f, beam);
    const float wu = side * (dw + hw) * 0.5f, ww = std::min(0.45f, (hw - dw) * 0.3f);  // window by the door
    wallU(wu - ww - 0.08f, wu + ww + 0.08f, hd - 0.015f, y0 + 0.97f, y0 + 1.93f, beam);
    wallU(wu - ww, wu + ww, hd - 0.03f, y0 + 1.05f, y0 + 1.85f, Color{236, 232, 206, 255});
    wallU(wu - 0.03f, wu + 0.03f, hd - 0.04f, y0 + 1.05f, y0 + 1.85f, beam);
  }
  box(-dw - 0.05f, -dw + 0.01f, hd - 2.f * dw, hd, y0 + 0.02f, y0 + 2.1f, tWood, Color{190, 150, 112, 255});  // the door, standing open
  // walls between the rooms
  for (auto& p : b.partitions) {
    const bool alongU = p.v0 == p.v1;
    const float a = alongU ? p.u0 : p.v0, z = alongU ? p.u1 : p.v1, at = alongU ? p.v0 : p.u0;
    auto piece = [&](float s0, float s1, float ya, float yb, Color c, float half) {
      if (s1 - s0 < 0.01f) return;
      if (alongU) box(s0, s1, at - half, at + half, ya, yb, tFlat, c, false);
      else box(at - half, at + half, s0, s1, ya, yb, tFlat, c, false);
    };
    const Color c = shade(plaster, 0.97f);
    if (p.gap1 <= p.gap0) {
      piece(a, z, y0, y1, c, 0.07f);
      continue;
    }
    piece(a, p.gap0, y0, y1, c, 0.07f);
    piece(p.gap1, z, y0, y1, c, 0.07f);
    piece(p.gap0, p.gap1, y0 + 2.05f, y1, c, 0.07f);
    piece(p.gap0 - 0.09f, p.gap0, y0, y0 + 2.12f, beam, 0.1f);
    piece(p.gap1, p.gap1 + 0.09f, y0, y0 + 2.12f, beam, 0.1f);
    piece(p.gap0 - 0.09f, p.gap1 + 0.09f, y0 + 2.05f, y0 + 2.16f, beam, 0.1f);
  }
  const Color oak{150, 112, 78, 255}, pale{186, 148, 104, 255};
  int k = 0;
  for (auto& f : b.furniture) {
    ++k;
    const float u0 = f.u - f.w * 0.5f, u1 = f.u + f.w * 0.5f, v0 = f.v - f.d * 0.5f, v1 = f.v + f.d * 0.5f;
    auto legs = [&](float h) {
      for (int i = 0; i < 4; ++i) {
        const float cu = i & 1 ? u1 - 0.07f : u0 + 0.07f, cv = i & 2 ? v1 - 0.07f : v0 + 0.07f;
        box(cu - 0.05f, cu + 0.05f, cv - 0.05f, cv + 0.05f, y0, y0 + h, tFlat, oak, false);
      }
    };
    switch (f.type) {
      case FU_bed: {
        const Room& r = b.rooms[f.room];
        const bool back = f.v < (r.v0 + r.v1) * 0.5f;  // head to the nearer wall
        static const Color kCover[5] = {{150, 70, 62, 255}, {84, 104, 134, 255}, {108, 124, 78, 255}, {158, 124, 74, 255}, {120, 88, 118, 255}};
        box(u0, u1, v0, v1, y0, y0 + 0.36f, tFlat, oak);
        const float hv0 = back ? v0 + 0.05f : v1 - 0.45f, cv0 = back ? v0 + 0.55f : v0 + 0.04f;
        box(u0 + 0.05f, u1 - 0.05f, hv0, hv0 + 0.4f, y0 + 0.36f, y0 + 0.5f, tFlat, Color{232, 224, 204, 255});
        box(u0 + 0.02f, u1 - 0.02f, cv0, cv0 + f.d - 0.59f, y0 + 0.36f, y0 + 0.56f, tFlat, kCover[(b.id + k) % 5]);
        box(u0, u1, back ? v0 : v1 - 0.05f, back ? v0 + 0.05f : v1, y0, y0 + 0.85f, tFlat, oak);
      } break;
      case FU_table:
        legs(0.72f);
        box(u0, u1, v0, v1, y0 + 0.72f, y0 + 0.79f, tFlat, pale);
        box(f.u - 0.3f, f.u - 0.08f, f.v - 0.1f, f.v + 0.12f, y0 + 0.79f, y0 + 0.84f, tFlat, Color{198, 170, 128, 255});
        box(f.u + 0.15f, f.u + 0.25f, f.v - 0.05f, f.v + 0.05f, y0 + 0.79f, y0 + 0.95f, tFlat, Color{120, 110, 100, 255});
        break;
      case FU_bench:
        legs(0.42f);
        box(u0, u1, v0, v1, y0 + 0.42f, y0 + 0.48f, tFlat, oak);
        break;
      case FU_chest:
        box(u0, u1, v0, v1, y0, y0 + 0.52f, tFlat, oak);
        box(u0 - 0.01f, u1 + 0.01f, v0 - 0.01f, v1 + 0.01f, y0 + 0.32f, y0 + 0.36f, tFlat, Color{84, 84, 90, 255});
        break;
      case FU_hearth: {
        box(u0, u1, v0, v1, y0, y0 + 0.3f, tStone, Color{170, 160, 150, 255});
        const float iu = f.w > f.d ? 0.3f : 0.12f, iv = f.w > f.d ? 0.12f : 0.3f;
        box(u0 + iu, u1 - iu, v0 + iv, v1 - iv, y0 + 0.3f, y0 + 0.5f, tFlat, Color{255, 140, 50, 255});
        box(u0 + iu * 1.7f, u1 - iu * 1.7f, v0 + iv * 1.4f, v1 - iv * 1.4f, y0 + 0.5f, y0 + 0.68f, tFlat, Color{255, 214, 110, 255});
        box(u0, u1, v0, v1, y0 + 1.5f, y1, tStone, Color{150, 142, 134, 255}, false);  // hood
      } break;
      case FU_barrel:
        box(u0 + 0.04f, u1 - 0.04f, v0 + 0.04f, v1 - 0.04f, y0, y0 + 0.85f, tWood, Color{220, 180, 140, 255});
        box(u0 + 0.02f, u1 - 0.02f, v0 + 0.02f, v1 - 0.02f, y0 + 0.2f, y0 + 0.26f, tFlat, Color{90, 90, 96, 255}, false);
        box(u0 + 0.02f, u1 - 0.02f, v0 + 0.02f, v1 - 0.02f, y0 + 0.6f, y0 + 0.66f, tFlat, Color{90, 90, 96, 255}, false);
        break;
      case FU_sack: box(u0 + 0.06f, u1 - 0.06f, v0 + 0.06f, v1 - 0.06f, y0, y0 + 0.62f, tFlat, Color{206, 188, 148, 255}); break;
      case FU_shelf: {
        static const Color kWare[5] = {{176, 84, 66, 255}, {104, 132, 96, 255}, {196, 164, 96, 255}, {106, 120, 150, 255}, {214, 200, 172, 255}};
        for (int s = 0; s < 4; ++s) box(u0, u1, v0, v1, y0 + 0.12f + 0.5f * s, y0 + 0.16f + 0.5f * s, tFlat, oak);
        const bool alongU = f.w > f.d;
        const int n = (int)((alongU ? f.w : f.d) / 0.28f);
        for (int s = 0; s < 3; ++s)
          for (int q = 0; q < n; ++q) {
            if (hashFloat(b.id * 13 + k, s * 17 + q, 404) < 0.35f) continue;
            const float c = (alongU ? u0 : v0) + 0.16f + 0.28f * q, h = 0.16f + 0.16f * hashFloat(b.id + k, s * 5 + q, 405);
            const float cu = alongU ? c : f.u, cv = alongU ? f.v : c;
            box(cu - 0.09f, cu + 0.09f, cv - 0.09f, cv + 0.09f, y0 + 0.16f + 0.5f * s, y0 + 0.16f + 0.5f * s + h, tFlat, kWare[(q + s + k) % 5]);
          }
      } break;
      case FU_counter:
        box(u0, u1, v0, v1, y0, y0 + 0.95f, tWood, Color{216, 178, 138, 255});
        box(u0 - 0.04f, u1 + 0.04f, v0 - 0.04f, v1 + 0.04f, y0 + 0.95f, y0 + 1.01f, tFlat, pale);
        break;
      case FU_workbench:
        legs(0.8f);
        box(u0, u1, v0, v1, y0 + 0.8f, y0 + 0.92f, tFlat, pale);
        box(f.u - 0.35f, f.u - 0.05f, f.v - 0.06f, f.v + 0.04f, y0 + 0.92f, y0 + 0.98f, tFlat, Color{96, 100, 110, 255});
        box(f.u + 0.1f, f.u + 0.34f, f.v - 0.12f, f.v + 0.12f, y0 + 0.92f, y0 + 1.1f, tFlat, Color{170, 116, 78, 255});
        break;
      case FU_desk:
        legs(0.74f);
        box(u0, u1, v0, v1, y0 + 0.74f, y0 + 0.8f, tFlat, oak);
        box(f.u - 0.2f, f.u + 0.1f, f.v - 0.14f, f.v + 0.14f, y0 + 0.8f, y0 + 0.83f, tFlat, Color{238, 230, 208, 255});
        break;
      case FU_altar:
        box(u0, u1, v0, v1, y0, y0 + 1.f, tStone, Color{255, 255, 255, 255});
        box(u0 - 0.03f, u1 + 0.03f, v0 - 0.03f, v1 + 0.03f, y0 + 1.f, y0 + 1.04f, tFlat, Color{236, 230, 216, 255});
        for (int side = -1; side <= 1; side += 2) box(f.u + side * 0.7f - 0.04f, f.u + side * 0.7f + 0.04f, f.v - 0.04f, f.v + 0.04f, y0 + 1.04f, y0 + 1.4f, tFlat, Color{250, 226, 150, 255});
        break;
      default: break;
    }
  }
}

}  // namespace

void WorldRenderer::buildNear(const Vector3& cam) {
  const float dx = cam.x - nearAt_.x, dz = cam.z - nearAt_.z;
  if (dx * dx + dz * dz < 16.f) return;
  nearAt_ = cam;
  for (auto& m : near_)
    if (m.vboId) UnloadMesh(m);
  near_.clear();
  std::vector<int> ids;
  world_->buildingsNear(cam.x, cam.z, 420.f, ids);
  MB m;
  m.atlas = atlas_;
  const Rectangle tWood = atlas_->tileUv("wood_plain");
  for (int bi : ids) {
    const Building& b = world_->buildings[(size_t)bi];
    if (b.rooms.empty()) continue;
    const float d = dist({b.x, b.y}, {cam.x, cam.z});
    if (d < 36.f) {
      addInterior(m, b);
    } else {  // too far to see in: the door is shut
      const float w = doorHalf(b), v = b.d * 0.5f - 0.04f, y = b.floorY - 0.02f;
      const Vec2 p = b.toWorld(-w, v), q = b.toWorld(w, v);
      m.quad({p.x, y, p.y}, {q.x, y, q.y}, {q.x, y + 2.16f, q.y}, {p.x, y + 2.16f, p.y}, tWood, Color{190, 150, 112, 255});
    }
    if (m.full()) {
      near_.push_back(m.toMesh());
      m = MB{};
      m.atlas = atlas_;
    }
  }
  if (!m.idx.empty()) near_.push_back(m.toMesh());
}

void WorldRenderer::rebuildBuildings() { buildBuildings(); }

// ---------------------------------------------------------------- world draw

void WorldRenderer::drawWorld(const Camera3D& cam, const Sim& sim, const Crowd& crowd, float timeSec, float dayFactor, bool drawPlayerSprite, Vec2 playerPos) {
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
  // indoors, fire and candles keep the dark away
  float inLight[3] = {light[0], light[1], light[2]};
  if (w.insideOf(cam.position.x, cam.position.z) >= 0) {
    static const float kFire[3] = {0.86f, 0.70f, 0.50f};
    for (int i = 0; i < 3; ++i) inLight[i] = std::max(light[i], kFire[i]);
  }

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
    terrainMat_.maps[MATERIAL_MAP_DIFFUSE].texture = groundTex_;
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
    b.crop = 1.f;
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

  // garden trees in the towns
  for (auto& s : w.settlements) {
    if (dist(s.center, {camx, camz}) > s.radius * 1.3f + tune.treeRadius || idxOak_ < 0) continue;
    for (auto& t : s.trees) {
      const float r = hashFloat((int)(t.x * 7.f), (int)(t.y * 7.f), 919);
      const int sp = r < 0.6f ? idxOak_ : (r < 0.8f && idxBirch_ >= 0 ? idxBirch_ : (idxBush_ >= 0 ? idxBush_ : idxOak_));
      const float hgt = sp == idxBush_ ? 2.f : 4.6f + 3.f * r;
      const int sh = 225 + (int)(30 * r);
      if (lamp(w.surfaceAt(t.x, t.y) - 0.15f, hgt, hgt * atlas_->info(sp).aspect, sp, t.x, t.y, sh, sh, sh, tune.treeRadius, 0.3f)) ++treesDrawn;
    }
  }

  // NPCs
  {
    for (auto& body : crowd.bodies()) {
      const Agent& a = sim.agents[(size_t)body.agent];
      if (!a.alive) continue;
      const float px = body.pos.x, pz = body.pos.y;
      float dx = px - camx, dz = pz - camz;
      float d2 = dx * dx + dz * dz;
      if (d2 > tune.npcRadius * tune.npcRadius) continue;
      if (a.inCombat && a.lying) continue;  // knocked out in a fight: drawn by App::drawCombat3D()
      if (body.arrived && a.activity == ACT_sleep && !body.lying) continue;
      const bool indoors = body.building >= 0;
      if (indoors && d2 > 40.f * 40.f) continue;  // hidden by the walls
      if (a.occ >= npcSprite_.size()) continue;
      int sp = npcSprite_[a.occ];
      if (sp < 0) continue;
      if (body.arrived && a.activity == ACT_work && a.loc == LOC_work) {
        // working figures swing their tools: two frames, each worker a little out of phase
        const int fr = (int)(timeSec * 2.6f + a.id * 0.53f) & 1;
        if (workSprite_[a.occ][(size_t)fr] >= 0) sp = workSprite_[a.occ][(size_t)fr];
      }
      const SpriteInfo& si = atlas_->info(sp);
      float hgt = 1.78f;
      float bob = body.walking ? std::fabs(std::sin(timeSec * 7.f + a.id * 0.7f)) * 0.08f : 0.f;
      static const float tints[6] = {1.0f, 0.92f, 1.06f, 0.86f, 1.0f, 0.96f};
      float am = tints[a.spriteSet % 6];
      int rr = (int)(255 * std::min(1.f, am + 0.02f)), gg = std::min(255, (int)(246 * am)), bl = std::min(255, (int)(236 * am));
      float ground = indoors ? w.buildings[(size_t)body.building].floorY : w.surfaceAt(px, pz) - 0.02f;
      if (body.lying) {  // tucked in: only the head shows above the covers
        const float crop = 0.24f;
        if (lamp(ground + 0.46f, hgt * crop, hgt * si.aspect, sp, px, pz, rr, gg, bl, 60.f, 0.6f)) bb.back().crop = crop, ++npcsDrawn;
        continue;
      }
      if (lamp(ground + bob, hgt, hgt * si.aspect, sp, px, pz, rr, gg, bl, tune.npcRadius + 10.f, 0.6f)) ++npcsDrawn;
      // speech bubble while chatting; both speakers of a conversation share one colour
      if (idxBubble_ >= 0 && body.chatWith >= 0) {
        static const unsigned char kChatCol[12][3] = {{255, 122, 122}, {255, 176, 84}, {250, 226, 104}, {150, 226, 120}, {96, 214, 190}, {110, 180, 255},
                                                      {154, 148, 255}, {226, 134, 255}, {255, 140, 190}, {190, 210, 120}, {130, 200, 150}, {240, 160, 90}};
        const uint32_t lo = std::min<uint32_t>(a.id, (uint32_t)body.chatWith), hi = std::max<uint32_t>(a.id, (uint32_t)body.chatWith);
        const uint32_t pp = (lo * 2654435761u) ^ (hi * 40503u + 12345u);
        const unsigned char* cc = kChatCol[pp % 12u];
        const SpriteInfo& bs = atlas_->info(idxBubble_);
        const float bh = 0.82f, bw = bh * bs.aspect;
        const float by = ground + hgt + 0.16f;
        lamp(by, bh, bw, idxBubble_, px, pz, cc[0], cc[1], cc[2], tune.npcRadius + 10.f, 0.f);
        if (idxBubbleDots_[0] >= 0) {
          // typing dots, placed in the bubble's pixel frame so they sit exactly on its face; nudged toward the camera
          const float tx = cam.position.x - px, tz = cam.position.z - pz;
          const float tl = std::sqrt(tx * tx + tz * tz) + 1e-3f;
          const int df = (int)(timeSec * 3.6f + a.id * 0.41f) % 3;
          const SpriteInfo& ds = atlas_->info(idxBubbleDots_[df]);
          const float unit = bh / std::max(1.f, bs.uv.height);
          const float dh = ds.uv.height * unit, dw = ds.uv.width * unit;
          const float dTopFromBubbleTop = (ds.uv.y - bs.uv.y) * unit;   // dots row offset from the bubble top
          const float dCenterY = (by + bh) - dTopFromBubbleTop - dh * 0.5f;
          lamp(dCenterY - dh * 0.5f, dh, dw, idxBubbleDots_[df], px + tx / tl * 0.09f, pz + tz / tl * 0.09f, 255, 255, 255, tune.npcRadius + 10.f, 0.f);
        }
      }
    }
  }

  // player sprite (third person)
  if (drawPlayerSprite && idxPlayer_ >= 0) {
    const SpriteInfo& si = atlas_->info(idxPlayer_);
    float hgt = 1.86f;
    lamp(sim.player.y - 0.02f, hgt, hgt * si.aspect, idxPlayer_, playerPos.x, playerPos.y, 255, 255, 255, 30.f, 0.f);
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

  // ---- 3D buildings: wall and roof meshes per settlement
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
    buildNear(cam.position);
    for (auto& z : streets_) {
      const float dx = z.cx - camx, dz = z.cz - camz, lim = tune.buildingRadius * 0.7f + z.radius;
      if (dx * dx + dz * dz < lim * lim) DrawMesh(z.wall, paveMat_, MatrixIdentity());
    }
    rlEnableShader(spriteShader_.id);  // DrawMesh leaves no shader bound
    setU(sLight_, inLight, SHADER_UNIFORM_VEC3);
    for (auto& m : near_) DrawMesh(m, wallMat_, MatrixIdentity());
    rlEnableShader(spriteShader_.id);
    setU(sLight_, light, SHADER_UNIFORM_VEC3);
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
        const float v0 = si.uv.y / ah, v1 = (si.uv.y + si.uv.height * b.crop) / ah;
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
      setU(sLight_, inLight, SHADER_UNIFORM_VEC3);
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
