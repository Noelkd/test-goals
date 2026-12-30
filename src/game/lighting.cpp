#include "game/lighting.h"

#include <algorithm>
#include <cmath>

#include "raymath.h"
#include "rlgl.h"

namespace {

constexpr int kShadowSlot = 12;  // above the 12 slots DrawMesh may bind

const char* kCommonVS =
    "#version 330\n"
    "layout(location=0) in vec3 vertexPosition;\n"
    "layout(location=1) in vec2 vertexTexCoord;\n"
    "layout(location=2) in vec3 vertexNormal;\n"
    "layout(location=3) in vec4 vertexColor;\n"
    "layout(location=5) in vec2 vertexTexCoord2;\n"
    "uniform mat4 uVP;\n"
    "uniform vec3 uCam;\n"
    "out vec3 vRel;\n"  // position relative to the camera
    "out vec2 vUv;\n"
    "out vec3 vNormal;\n"
    "out vec4 vColor;\n";

const char* kCommonFS =
    "#version 330\n"
    "in vec3 vRel;\n"
    "in vec2 vUv;\n"
    "in vec3 vNormal;\n"
    "in vec4 vColor;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec3 uCam, uSunDir, uSun, uSky, uGround, uFog, uInside;\n"
    "uniform vec2 uFogRange;\n"
    "uniform float uNight, uTime;\n"
    "uniform vec3 uDusk, uMist;\n"
    "uniform vec4 uLampPos[32], uLampRoom[32];\n"
    "uniform vec3 uLampCol[32];\n"
    "uniform vec4 uLampAt[32];\n"
    "uniform vec2 uGlowAt;\n"
    "uniform ivec2 uLampCount;\n"
    "uniform sampler2D uGlowMap;\n"
    "uniform mat4 uShadow[2];\n"
    "uniform sampler2D uShadowMap0;\n"
    "uniform sampler2D uShadowMap1;\n"
    "uniform sampler2D uShade0, uShade1, uClouds;\n"
    "uniform vec4 uShadeAt, uShadeBy;\n"
    "uniform vec2 uCloudAt;\n"
    "out vec4 finalColor;\n"
    "float tapShadow(sampler2D map, vec3 p, float bias){\n"
    "  vec2 px = 1.0 / vec2(textureSize(map, 0));\n"
    "  float lit = 0.0;\n"
    "  for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x)\n"
    "    lit += p.z - bias <= texture(map, p.xy + vec2(x, y) * px).r ? 1.0 : 0.0;\n"
    "  return lit / 9.0;\n"
    "}\n"
    // the shade of mountains and clouds, as far as one can see; the maps hold the height up to which the ground lies in the shade
    "float farShade(vec3 rel){\n"
    "  float y = rel.y + uCam.y;\n"
    "  vec2 h = vec2(texture(uShade0, uShadeAt.xy + rel.xz * uShadeBy.x).r, texture(uShade1, uShadeAt.zw + rel.xz * uShadeBy.x).r);\n"
    "  vec2 lit = smoothstep(vec2(-8.0), vec2(4.0), vec2(y) - h);\n"
    "  vec2 c = uCloudAt + rel.xz * uShadeBy.w;\n"
    "  float cloud = smoothstep(0.50, 0.68, texture(uClouds, c).r * 0.72 + texture(uClouds, c * 3.0).r * 0.28);\n"
    "  return mix(lit.x, lit.y, uShadeBy.y) * (1.0 - uShadeBy.z * cloud);\n"
    "}\n"
    // 1 in the sun, 0 in the shade
    "float nearShadow(vec3 rel, vec3 n){\n"
    "  vec3 p = (uShadow[0] * vec4(rel + n * 0.035, 1.0)).xyz * 0.5 + 0.5;\n"
    "  if (all(greaterThan(p, vec3(0.01))) && all(lessThan(p, vec3(0.99)))) return tapShadow(uShadowMap0, p, 0.00006);\n"
    "  p = (uShadow[1] * vec4(rel + n * 0.22, 1.0)).xyz * 0.5 + 0.5;\n"
    "  vec2 e = abs(p.xy - 0.5) * 2.0;\n"
    "  float edge = smoothstep(0.85, 0.98, max(e.x, e.y));\n"
    "  if (edge >= 1.0 || p.z >= 1.0 || p.z <= 0.0) return 1.0;\n"
    "  return mix(tapShadow(uShadowMap1, p, 0.0003), 1.0, edge);\n"
    "}\n"
    "float shadowAt(vec3 rel, vec3 n){ return nearShadow(rel, n) * farShade(rel); }\n"
    // light of lanterns, candles and fires; `soft` lets it reach round to the far side
    "vec3 lampsOn(vec3 n, vec3 rel, float soft){\n"
    "  bool in_ = uInside.x > 0.0;\n"
    "  if (!in_ && uNight <= 0.0) return vec3(0.0);\n"
    "  int a = in_ ? 16 : 0, b = a + (in_ ? uLampCount.y : uLampCount.x);\n"
    "  vec3 sum = vec3(0.0);\n"
    "  for (int i = a; i < b; ++i) {\n"
    "    vec3 d = uLampPos[i].xyz - rel;\n"
    "    float q2 = dot(d, d) / (uLampPos[i].w * uLampPos[i].w), k = 1.0 - q2;\n"
    "    if (k <= 0.0) continue;\n"
    "    float len = length(d) + 0.001, e = k * k / (1.0 + 25.0 * q2) * clamp((dot(n, d) / len + soft) / (1.0 + soft), 0.0, 1.0);\n"
    "    if (in_) {\n"
    "      vec4 r = uLampRoom[i];\n"
    "      vec2 q = rel.xz - uLampAt[i].xy, o = abs(vec2(q.y * r.x - q.x * r.y, q.x * r.x + q.y * r.y)) - r.zw;\n"
    "      e *= 1.0 - smoothstep(0.1, 1.4, max(o.x, o.y));\n"  // a little falls through the doorways
    "      e *= 1.0 - smoothstep(0.05, 0.22, max(uLampAt[i].z - rel.y, rel.y - uLampAt[i].w));\n"  // and none through the floor
    "    }\n"
    "    sum += uLampCol[i] * e;\n"
    "  }\n"
    "  if (!in_ && uNight > 0.0) {\n"
    "    vec2 uv = (rel.xz - uGlowAt) / 256.0 + 0.5;\n"
    "    vec2 m = abs(uv - 0.5);\n"
    "    vec4 g = texture(uGlowMap, uv);\n"
    "    float w = g.r + g.g + g.b;\n"  // the alpha is the height of the lamps, weighted by their light
    "    if (w > 0.001 && max(m.x, m.y) < 0.49) sum += g.rgb * clamp(1.15 - abs(rel.y - g.a / w) * 0.24, 0.0, 1.0) * (0.75 + 0.25 * n.y);\n"
    "  }\n"
    "  return sum;\n"
    "}\n"
    "vec3 lightOn(vec3 n, vec3 rel){\n"
    "  vec3 amb = uInside.x > 0.0 ? uInside * (0.80 + 0.20 * n.y + 0.08 * n.x) : mix(uGround, uSky, n.y * 0.5 + 0.5);\n"
    "  float d = max(dot(n, uSunDir), 0.0);\n"
    "  vec3 l = amb + (d > 0.0 ? uSun * d * smoothstep(0.0, 0.22, d) * shadowAt(rel, n) : vec3(0.0));\n"
    "  return l + lampsOn(n, rel, 0.25);\n"
    "}\n"
    // the normal of the flat face being drawn, on the side that is seen
    "vec3 faceNormal(){\n"
    "  vec3 n = normalize(cross(dFdx(vRel), dFdy(vRel)));\n"
    "  return dot(n, vRel) > 0.0 ? -n : n;\n"
    "}\n"
    // the colour of the air in a direction; the sky shader has the same
    "vec3 airTowards(vec3 d){\n"
    "  float s = max(dot(d, uSunDir), 0.0), side = dot(normalize(d.xz + 0.0001), normalize(uSunDir.xz)) * 0.5 + 0.5;\n"
    "  return uFog + uDusk * side * side * side + uSun * (s * s * s * s * s * s * 0.16 * (1.0 - uNight));\n"
    "}\n"
    "float airBetween(vec3 rel){\n"
    "  float dist = length(rel);\n"
    // the haze lies low: it thins out quickly from 50 m above the sea, so that mountains stand out of it and see far (airThickness() is the same)
    "  float lo = max(uCam.y - 50.0, 0.0) * 0.025, hi = max(rel.y + uCam.y - 50.0, 0.0) * 0.025, up = hi - lo;\n"
    "  float thick = abs(up) < 0.01 ? exp(-lo) : (exp(-lo) - exp(-hi)) / up;\n"
    "  float f = clamp((dist * max(thick, 0.05) - uFogRange.x) / (uFogRange.y - uFogRange.x), 0.0, 1.0);\n"
    "  f = 1.0 - (1.0 - f) * (1.0 - f) * exp(-max(dist - 600.0, 0.0) / 38000.0);\n"  // and even clear air pales what is far
    "  if (uInside.x > 0.0) return f;\n"
    "  float low = clamp(1.0 - (rel.y + uCam.y - uMist.y) / uMist.z, 0.0, 1.0);\n"  // mist lies on the ground
    "  return max(f, uMist.x * low * (1.0 - exp(-dist * 0.016)));\n"
    "}\n"
    "vec3 finish(vec3 col, vec3 rel){\n"
    "  col = mix(vec3(dot(col, vec3(0.30, 0.59, 0.11))), col, 0.86);\n"  // muted, earthy colours
    "  vec3 over = max(col - 0.72, 0.0);\n"  // bright light levels off instead of burning out
    "  col = min(col, 0.72) + 0.28 * over / (over + 0.28);\n"
    "  float air = airBetween(rel);\n"
    "  vec3 tint = mix(vec3(0.80, 0.93, 1.10), vec3(1.0), air * air);\n"  // thin air is bluer than thick haze
    "  return mix(col, airTowards(normalize(rel)) * mix(vec3(1.0), tint, smoothstep(1500.0, 6000.0, length(rel))), air);\n"
    "}\n";

const char* kDepthFS = "#version 330\nvoid main(){}\n";

void setVec3(int loc, const Vector3& v) {
  if (loc >= 0) rlSetUniform(loc, &v, SHADER_UNIFORM_VEC3, 1);
}
Vector3 mix3(Vector3 a, Vector3 b, float t) { return Vector3Lerp(a, b, t); }

}  // namespace

SceneLight SceneLight::forHour(float hour, float dayFactor) {
  SceneLight s;
  // up in the east (+x) at 5:30, high in the south at noon, down in the west at 20:30
  const float day = (hour - 5.5f) / 15.f;
  const bool sunUp = day > 0.f && day < 1.f;
  float t = day;
  if (!sunUp) t = ((hour < 12.f ? hour + 24.f : hour) - 20.5f) / 9.f;  // the moon takes the same road
  const float a = std::clamp(t, 0.02f, 0.98f) * PI;
  s.sunDir = Vector3Normalize({std::cos(a), 0.12f + 0.95f * std::sin(a), 0.42f});
  const float low = sunUp ? std::clamp(1.f - std::sin(a) * 1.7f, 0.f, 1.f) : 0.f;  // 1 at sunrise and sunset
  const Vector3 noon{0.92f, 0.85f, 0.71f}, dusk{1.02f, 0.56f, 0.27f}, moon{0.19f, 0.25f, 0.37f};
  // fade through the change from one light to the other, so that shadows do not jump
  const float fade = std::clamp(std::sin(a) * 6.f - 0.35f, 0.f, 1.f);
  s.sun = Vector3Scale(sunUp ? mix3(noon, dusk, low) : moon, fade);
  s.sky = mix3({0.20f, 0.245f, 0.37f}, {0.53f, 0.58f, 0.66f}, dayFactor);
  s.ground = mix3({0.10f, 0.12f, 0.18f}, {0.35f, 0.32f, 0.28f}, dayFactor);
  s.night = 1.f - dayFactor;
  s.inside = mix3({0.16f, 0.175f, 0.235f}, {0.58f, 0.55f, 0.50f}, dayFactor);
  const float turn = std::max(1.f - std::fabs(hour - 6.f) / 1.5f, 1.f - std::fabs(hour - 20.f) / 1.6f);  // sunrise and sunset
  s.dusk = Vector3Scale({0.62f, 0.27f, 0.07f}, std::clamp(turn * 1.3f, 0.f, 1.f));
  const float dawn = std::clamp(1.f - std::fabs(hour - 6.3f) / 2.8f, 0.f, 1.f);
  s.mist = {0.10f * s.night + 0.42f * dawn * dawn * (3.f - 2.f * dawn), 0.f, 14.f};
  return s;
}

float airThickness(float from, float to) {
  const float lo = std::max(from - 50.f, 0.f) * 0.025f, hi = std::max(to - 50.f, 0.f) * 0.025f, up = hi - lo;
  return std::max(0.05f, std::fabs(up) < 0.01f ? std::exp(-lo) : (std::exp(-lo) - std::exp(-hi)) / up);
}

bool LitShader::load(const std::string& vs, const std::string& fs) {
  const std::string v = kCommonVS + vs, f = fs.empty() ? std::string(kDepthFS) : kCommonFS + fs;
  sh = LoadShaderFromMemory(v.c_str(), f.c_str());
  if (!sh.id || sh.id == rlGetShaderIdDefault()) return false;
  vp = loc("uVP"), cam = loc("uCam"), sunDir = loc("uSunDir"), sun = loc("uSun"), sky = loc("uSky"), ground = loc("uGround");
  fog = loc("uFog"), fogRange = loc("uFogRange"), inside = loc("uInside"), night = loc("uNight"), time = loc("uTime"), shadow = loc("uShadow");
  dusk = loc("uDusk"), mist = loc("uMist"), lampPos = loc("uLampPos"), lampCol = loc("uLampCol"), lampRoom = loc("uLampRoom");
  lampAt = loc("uLampAt"), lampCount = loc("uLampCount"), glowAt = loc("uGlowAt");
  shadeAt = loc("uShadeAt"), shadeBy = loc("uShadeBy"), cloudAt = loc("uCloudAt");
  for (const auto& [name, slot] : {std::pair{"uShade0", kShadeSlot}, {"uShade1", kShadeSlot + 1}, {"uClouds", kCloudSlot}})
    if (const int l = loc(name); l >= 0) SetShaderValue(sh, l, &slot, SHADER_UNIFORM_INT);
  if (const int l = loc("uGlowMap"); l >= 0) SetShaderValue(sh, l, &kGlowSlot, SHADER_UNIFORM_INT);
  for (int i = 0; i < kShadowCascades; ++i) {
    const int slot = kShadowSlot + i, l = loc(i ? "uShadowMap1" : "uShadowMap0");
    if (l >= 0) SetShaderValue(sh, l, &slot, SHADER_UNIFORM_INT);
  }
  return true;
}

void LitShader::unload() {
  if (sh.id) UnloadShader(sh);
  *this = {};
}

void LitShader::use(const SceneLight& s, int cascade, bool indoors) const {
  rlEnableShader(sh.id);
  rlSetUniformMatrix(vp, cascade >= 0 ? s.shadowProj[cascade] : s.viewProj);
  setVec3(cam, s.cam);
  setVec3(sunDir, s.sunDir);
  setVec3(sun, s.sun);
  setVec3(sky, s.sky);
  setVec3(ground, s.ground);
  setVec3(fog, s.fog);
  setVec3(inside, indoors ? s.inside : Vector3{0, 0, 0});
  const float range[2] = {s.fogNear, s.fogFar};
  if (fogRange >= 0) rlSetUniform(fogRange, range, SHADER_UNIFORM_VEC2, 1);
  if (night >= 0) rlSetUniform(night, &s.night, SHADER_UNIFORM_FLOAT, 1);
  if (time >= 0) rlSetUniform(time, &s.time, SHADER_UNIFORM_FLOAT, 1);
  if (shadow >= 0) rlSetUniformMatrices(shadow, s.shadowProj, kShadowCascades);
  setVec3(dusk, s.dusk);
  if (shadeAt >= 0) rlSetUniform(shadeAt, &s.shadeAt, SHADER_UNIFORM_VEC4, 1);
  if (shadeBy >= 0) rlSetUniform(shadeBy, &s.shadeBy, SHADER_UNIFORM_VEC4, 1);
  if (cloudAt >= 0) rlSetUniform(cloudAt, &s.cloudAt, SHADER_UNIFORM_VEC2, 1);
  setVec3(mist, s.mist);
  if (lampCount < 0) return;
  rlSetUniform(lampCount, s.lampCount, SHADER_UNIFORM_IVEC2, 1);
  rlSetUniform(lampPos, s.lampPos, SHADER_UNIFORM_VEC4, 2 * kLamps);
  rlSetUniform(lampCol, s.lampCol, SHADER_UNIFORM_VEC3, 2 * kLamps);
  rlSetUniform(lampRoom, s.lampRoom, SHADER_UNIFORM_VEC4, 2 * kLamps);
  rlSetUniform(lampAt, s.lampAt, SHADER_UNIFORM_VEC4, 2 * kLamps);
  rlSetUniform(glowAt, &s.glowAt, SHADER_UNIFORM_VEC2, 1);
}

// ---------------------------------------------------------------- shadow maps

bool ShadowMaps::init(int size) {
  size_ = size;
  for (int i = 0; i < kShadowCascades; ++i) {
    fbo_[i] = rlLoadFramebuffer();
    tex_[i] = rlLoadTextureDepth(size, size, false);
    rlEnableFramebuffer(fbo_[i]);
    rlFramebufferAttach(fbo_[i], tex_[i], RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    const bool ok = rlFramebufferComplete(fbo_[i]);
    rlDisableFramebuffer();
    if (!ok) {
      unload();
      return false;
    }
  }
  return true;
}

void ShadowMaps::unload() {
  for (int i = 0; i < kShadowCascades; ++i) {
    if (fbo_[i]) rlUnloadFramebuffer(fbo_[i]);  // frees the attached depth texture too
    fbo_[i] = tex_[i] = 0;
  }
}

void ShadowMaps::aim(SceneLight& s) const {
  const Vector3 f = s.sunDir;
  const Vector3 r = Vector3Normalize(Vector3CrossProduct({0, 1, 0}, f)), u = Vector3CrossProduct(f, r);
  for (int i = 0; i < kShadowCascades; ++i) {
    const float R = radius(i), deep = 400.f;
    // move in whole texels, or the edges of the shadows crawl as one walks
    const double texel = 2.0 * R / std::max(1, size_);
    auto rest = [&](const Vector3& ax) {
      const double at = (double)ax.x * s.cam.x + (double)ax.y * s.cam.y + (double)ax.z * s.cam.z;
      return (float)(at - std::floor(at / texel) * texel);
    };
    const float dx = rest(r), dy = rest(u);
    Matrix m = {};
    m.m0 = r.x / R, m.m4 = r.y / R, m.m8 = r.z / R, m.m12 = dx / R;
    m.m1 = u.x / R, m.m5 = u.y / R, m.m9 = u.z / R, m.m13 = dy / R;
    m.m2 = -f.x / deep, m.m6 = -f.y / deep, m.m10 = -f.z / deep, m.m14 = 0;
    m.m15 = 1;
    s.shadowProj[i] = m;
  }
}

void ShadowMaps::begin(int cascade) const {
  rlDrawRenderBatchActive();
  rlEnableFramebuffer(fbo_[cascade]);
  rlViewport(0, 0, size_, size_);
  rlEnableDepthTest();
  rlEnableDepthMask();
  rlClearScreenBuffers();
}

void ShadowMaps::end(int screenW, int screenH) const {
  rlDisableFramebuffer();
  rlViewport(0, 0, screenW, screenH);
}

void ShadowMaps::bindTextures() const {
  for (int i = 0; i < kShadowCascades; ++i) {
    rlActiveTextureSlot(kShadowSlot + i);
    rlEnableTexture(tex_[i]);
  }
  rlActiveTextureSlot(0);
}
