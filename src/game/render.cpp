#include "game/render.h"

#include "game/held.h"
#include "game/wares.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>

#include "core/rng.h"
#include "world/doorway.h"
#include "world/signs.h"

namespace {

// Everything that stands still: buildings, streets, billboards.
const char* kStaticVS =
    "flat out int vTag;\n"
    "void main(){\n"
    "  vTag = int(vertexTexCoord2.x + 0.5);\n"
    "  vRel = vertexPosition - uCam;\n"
    "  vUv = vertexTexCoord;\n"
    "  vNormal = vertexNormal;\n"
    "  vColor = vertexColor;\n"
    "  gl_Position = uVP * vec4(vRel, 1.0);\n"
    "}\n";

constexpr int kCanopySlot = 7;

// The alpha of a wall vertex says what it is made of; 255 is anything ordinary.
constexpr unsigned char kEmber = 254, kPane = 253, kLampGlass = 252, kFarWall = 251;

const char* kWallFS =
    "flat in int vTag;\n"         // of what it belongs to, see Lamps::buildingTag
    "uniform sampler2D uLit;\n"   // by tag: how brightly the lamps there burn
    "void main(){\n"
    "  vec4 t = texture(texture0, vUv);\n"
    "  int kind = int(vColor.a * 255.0 + 0.5);\n"
    "  float on = texelFetch(uLit, ivec2(vTag & 63, vTag >> 6), 0).r;\n"
    // far off, a light on either floor shows in all windows: the ones downstairs are too few to see
    "  int other = vTag > 0 ? ((vTag - 1) ^ 1) + 1 : 0;\n"
    "  float home = mix(on, max(on, texelFetch(uLit, ivec2(other & 63, other >> 6), 0).r), smoothstep(150.0, 600.0, length(vRel)));\n"
    "  vec3 n = faceNormal();\n"
    "  vec3 col = t.rgb * vColor.rgb * lightOn(n, vRel);\n"
    "  float glass = clamp((1.0 - t.a) * 2.5, 0.0, 1.0);\n"  // window panes are painted with a lower alpha
    "  if (glass > 0.0) {\n"
    "    vec3 v = normalize(vRel);\n"
    "    float shine = pow(1.0 - abs(dot(v, n)), 3.0);\n"
    "    vec3 pane = mix(t.rgb * vec3(0.24, 0.28, 0.34), uFog, 0.12 + 0.5 * shine) * (uSky + uSun * 0.25);\n"
    "    col = mix(col, mix(pane, t.rgb * vec3(1.10, 0.92, 0.62), smoothstep(0.25, 0.9, uNight) * home), glass);\n"
    "  }\n"
    "  if (kind == 254) col = t.rgb * vColor.rgb * (0.40 + 0.9 * on);\n"
    "  if (kind == 253) col = t.rgb * vColor.rgb * (uSky * 1.25 + uSun * 0.35);\n"
    "  if (kind == 252) col = mix(col, t.rgb * vColor.rgb * 1.35, on);\n"
    "  if (kind == 251) {\n"  // a house far off: its windows glow, and more of the wall the smaller they get, or no light would be left of them
    "    vec2 t = fwidth(vUv) * vec2(textureSize(texture0, 0));\n"
    "    col = mix(col, vec3(1.0, 0.72, 0.36), max(glass, 0.5 * smoothstep(12.0, 60.0, min(t.x, t.y))) * smoothstep(0.25, 0.9, uNight) * home);\n"
    "  }\n"
    "  finalColor = vec4(finish(col, vRel), 1.0);\n"
    "}\n";

// The streets of a town from afar, as a picture laid on the ground.
const char* kPlanFS =
    "uniform float uShow;\n"
    "void main(){\n"
    "  vec4 t = texture(texture0, vUv);\n"
    "  finalColor = vec4(finish(t.rgb * lightOn(faceNormal(), vRel), vRel), t.a * uShow);\n"
    "}\n";

const char* kSpriteFS =
    "void main(){\n"
    "  vec4 t = texture(texture0, vUv);\n"
    "  if (t.a < 0.45) discard;\n"
    "  vec3 l = uInside.x > 0.0 ? max(uInside, vec3(0.62)) : uSky + uSun * 0.45 + lampsOn(vec3(0.0, 1.0, 0.0), vRel, 1.0) * 0.5;\n"
    "  finalColor = vec4(finish(t.rgb * vColor.rgb * l, vRel), 1.0);\n"
    "}\n";

const char* kTerrainFS =
    "uniform sampler2D detail0;\n"  // r grass, g rock, b earth and pebbles, a leaf litter
    "uniform sampler2D splat0;\n"
    "uniform sampler2D canopy0;\n"  // the colour of the woods from above, and how much of the ground they cover
    "uniform float uTreesEnd;\n"    // where the last trees are drawn
    "#ifdef MOUTHS\n"
    "uniform int uMouths;\n"
    "uniform vec4 uMouthAt[4], uMouthDir[4];\n"
    "#endif\n"
    // a rock face with the pattern running down it, seen along x or z; the slopes of the pattern come from outside, as this runs in a branch
    "void rock(vec2 face, vec2 px, vec2 py, float close, out vec4 small, out vec4 rough, out float broad, out vec2 bump){\n"
    "  const vec2 s1 = vec2(0.03125, 0.09375), s2 = vec2(0.015625, 0.046875), e = vec2(0.006, 0.0);\n"
    "  vec2 f1 = face * s1, f2 = face * s2;\n"
    "  small = textureGrad(detail0, face * 0.25, px * 0.25, py * 0.25);\n"
    "  rough = textureGrad(detail0, f1, px * s1, py * s1);\n"
    "  broad = textureGrad(detail0, f2, px * s2, py * s2).g;\n"
    "  bump = vec2(0.0);\n"
    "  if (close > 0.0) bump = (vec2(textureGrad(detail0, f1 + e, px * s1, py * s1).g, textureGrad(detail0, f1 + e.yx, px * s1, py * s1).g) - rough.g) * close;\n"
    "  bump += vec2(textureGrad(detail0, f2 + e, px * s2, py * s2).g, textureGrad(detail0, f2 + e.yx, px * s2, py * s2).g) - broad;\n"
    "}\n"
    "void main(){\n"
    "  vec3 n = normalize(vNormal), px = dFdx(vRel), py = dFdy(vRel);\n"
    "  vec2 w = vRel.xz + mod(uCam.xz, 512.0), onMap = vRel.xz + uCam.xz;\n"
    "#ifdef MOUTHS\n"
    "  for (int i = 0; i < uMouths; ++i) {\n"  // the same vault as Cave::hollow
    "    vec3 d = vRel - uMouthAt[i].xyz;\n"
    "    vec4 m = uMouthDir[i];\n"
    "    float along = dot(d.xz, m.xy), side = abs(d.z * m.x - d.x * m.y) / m.z, up = d.y / m.w;\n"
    "    if (along > -5.0 && along < 14.0 && up > 0.0 && side * side * side + up * up * up < 1.0) discard;\n"
    "  }\n"
    "#endif\n"
    "  vec4 near = texture(detail0, w * 0.25), mid = texture(detail0, w.yx * 0.0625 + 0.37), wide = texture(detail0, w * 0.015625);\n"
    "  float far = length(vRel);\n"
    // from afar the squares of the map get frayed edges
    "  vec4 vast = texture(detail0, w / 256.0);\n"
    "  vec2 at = vUv + (vec2(vast.r, vast.b) - 0.42) * 2.6 * smoothstep(200.0, 700.0, far) / vec2(textureSize(texture0, 0));\n"
    // and one kind of ground goes over into the next more widely, or their borders look drawn with a pen
    "  vec2 cells = vec2(textureSize(splat0, 0)), ax = dFdx(vUv) * cells, ay = dFdy(vUv) * cells;\n"
    "  float soft = max(1.3 * smoothstep(250.0, 1500.0, far), 0.25 * log2(max(dot(ax, ax) * dot(ay, ay), 1e-12)));\n"
    "  vec4 k = textureLod(splat0, at, soft), wood = textureLod(canopy0, at, soft * 0.5);\n"
    "  float stone = smoothstep(0.25, 0.75, k.g), steep = smoothstep(0.86 + 0.10 * stone, 0.70 + 0.16 * stone, n.y), crag = 0.0;\n"
    "  if (steep > 0.0) {\n"  // rock faces: the pattern runs down them instead of being stretched, with ledges and cracks
    "    vec4 small = vec4(0.0), rough = vec4(0.0), s, r;\n"
    "    float broad = 0.0, b, y = vRel.y + mod(uCam.y, 64.0), close = smoothstep(500.0, 60.0, far), turn = smoothstep(-0.2, 0.2, abs(n.x) - abs(n.z));\n"
    "    vec3 bump = vec3(0.0);\n"
    "    vec2 g;\n"
    "    if (turn > 0.0) rock(vec2(w.y, y), px.zy, py.zy, close, s, r, b, g), small += s * turn, rough += r * turn, broad += b * turn, bump += vec3(0.0, g.y, g.x) * turn;\n"
    "    if (turn < 1.0) turn = 1.0 - turn, rock(vec2(w.x, y), px.xy, py.xy, close, s, r, b, g), small += s * turn, rough += r * turn, broad += b * turn, bump += vec3(g.x, g.y, 0.0) * turn;\n"
    "    near = mix(near, small, steep), mid = mix(mid, rough, steep);\n"
    "    n = normalize(n - bump * steep * 2.2);\n"  // not the normal of the flat face, or the triangles of the ground show
    "    crag = 0.70 + 0.65 * broad;\n"
    "  }\n"
    "  float river = 1.0 - clamp(dot(textureLod(splat0, vUv, 0.0), vec4(1.0)) * 1.5, 0.0, 1.0);\n"  // a narrow river must not fray
    "  k.g += max(steep, smoothstep(0.90, 0.72, vNormal.y)) * 1.5;\n"  // steep ground is bare rock
    "  k = pow(max(k * (0.55 + 0.9 * near), 0.0), vec4(mix(2.0, 1.4, smoothstep(250.0, 1500.0, far))));\n"  // the rougher material shows through first
    "  k /= max(dot(k, vec4(1.0)), 0.0001);\n"
    "  float fine = mix(dot(k, near), 0.5, smoothstep(25.0, 140.0, length(vRel)));\n"
    "  float d = 0.16 + 0.98 * fine + 0.34 * dot(k, mid) + 0.32 * wide.r;\n"
    "  vec3 base = textureLod(texture0, at, soft).rgb * vec3(0.98, 0.87, 0.80);\n"
    "  base = mix(base, base * vec3(1.16, 1.02, 0.74), k.r * smoothstep(0.42, 0.72, wide.g) * 0.8);\n"  // drier grass in patches
    "  base = mix(base, vec3(0.45, 0.435, 0.42), k.g * (0.6 + 0.3 * stone));\n"
    "  if (steep > 0.0) base = mix(base, vec3(0.40, 0.385, 0.37) * crag, steep * 0.8);\n"
    // under far trees the ground is dim, and beyond the last of them it takes the look of their crowns
    "  float shut = wood.a * smoothstep(uTreesEnd * 0.45, uTreesEnd * 1.05, far);\n"
    "  float broad = texture(detail0, w / 512.0).g, away = smoothstep(200.0, 1500.0, far);\n"  // meadows are not all of one green
    "  base *= mix(vec3(1.0), mix(vec3(0.57, 0.73, 0.66), vec3(0.80, 0.85, 0.86), smoothstep(0.34, 0.58, broad * 0.5 + vast.g * 0.5)) * (0.97 + 0.5 * (vast.g - 0.45)), away * k.r);\n"
    "  base = mix(base * (1.0 - 0.16 * wood.a * smoothstep(120.0, 420.0, far)), wood.rgb * 0.80, shut);\n"
    "  d = mix(d, 0.42 + 0.75 * mid.a + 0.55 * wide.b, shut);\n"
    "  float level = vRel.y + uCam.y + (wide.r + wide.g - 0.9) * 110.0;\n"  // snow lies high up, where it is not too steep
    // from afar that pattern is too fine to be seen, and the snow would end at one height all round: wider ones make it reach down in tongues
    "  float afar = smoothstep(300.0, 1800.0, far), snow = 0.0;\n"
    "  if (vRel.y + uCam.y > 180.0) {\n"
    "    vec4 vale = textureGrad(detail0, onMap / 1024.0, px.xz / 1024.0, py.xz / 1024.0), dale = textureGrad(detail0, onMap.yx / 2816.0, px.zx / 2816.0, py.zx / 2816.0);\n"
    "    level += (vale.r + vale.b - 0.84) * 100.0 + (dale.r + dale.b - 0.84) * 100.0 + (vast.r + vast.b - 0.84) * 50.0;\n"
    "    snow = smoothstep(400.0 - 25.0 * afar, 440.0 + 25.0 * afar, level) * smoothstep(0.66, 0.78, normalize(vNormal).y);\n"
    "  }\n"
    "  base = mix(base, vec3(0.70, 0.74, 0.82), snow);\n"
    "  d = mix(d, 0.78 + 0.25 * wide.r + 0.12 * near.b, snow);\n"
    "  float depth = -(vRel.y + uCam.y);\n"  // the sea bed fades into the deep
    "  if (depth > 0.0) base = mix(vec3(0.52, 0.47, 0.36), vec3(0.10, 0.17, 0.18), clamp(depth * 0.22, 0.0, 1.0));\n"
    "  vec3 col = base * d * lightOn(n, vRel);\n"
    "  if (river > 0.0) {\n"  // rivers run over the ground mesh
    "    vec3 v = normalize(vRel);\n"
    "    float r1 = texture(detail0, w / 8.0 + vec2(uTime * 0.05, uTime * 0.03)).g, r2 = texture(detail0, w.yx / 4.0 - uTime * 0.04).g;\n"
    "    vec3 m = normalize(n + vec3(r1 - 0.45, 0.0, r2 - 0.45) * 0.30);\n"
    "    float fres = 0.06 + 0.94 * pow(1.0 - max(dot(-v, m), 0.0), 4.0);\n"
    "    vec3 wet = mix(vec3(0.10, 0.18, 0.18) * (uSky + uSun * 0.5), uFog, fres * 0.8) + uSun * pow(max(dot(reflect(v, m), uSunDir), 0.0), 120.0);\n"
    "    col = mix(col * 0.8, wet, smoothstep(0.35, 0.6, river));\n"
    "  }\n"
    "  finalColor = vec4(finish(col, vRel), 1.0);\n"
    "}\n";

const char* kWaterFS =
    "uniform sampler2D detail0;\n"
    "uniform vec3 uTopSky;\n"
    "vec2 slope(vec2 uv){\n"
    "  float e = 0.012;\n"
    "  float c = texture(detail0, uv).g;\n"
    "  return vec2(texture(detail0, uv + vec2(e, 0.0)).g - c, texture(detail0, uv + vec2(0.0, e)).g - c);\n"
    "}\n"
    "void main(){\n"
    "  vec2 w = vRel.xz + mod(uCam.xz, 512.0);\n"
    "  float dist = length(vRel);\n"
    "  vec2 s = slope(w / 16.0 + vec2(uTime * 0.013, uTime * 0.008)) + slope(w.yx / 32.0 - vec2(uTime * 0.007, uTime * 0.011)) + 0.6 * slope(w / 4.0 - uTime * 0.03);\n"
    "  s *= 0.9 / (1.0 + dist * 0.012);\n"
    "  vec3 n = normalize(vec3(-s.x, 1.0, -s.y));\n"
    "  vec3 v = normalize(vRel);\n"
    "  float fres = 0.05 + 0.95 * pow(1.0 - max(dot(-v, n), 0.0), 4.0);\n"
    "  vec3 refl = reflect(v, n);\n"
    "  vec3 mirror = mix(uFog, uTopSky, clamp(refl.y * 1.6, 0.0, 1.0));\n"
    "  float lit = shadowAt(vRel, vec3(0.0, 1.0, 0.0));\n"
    "  vec3 deep = vec3(0.09, 0.19, 0.21) * (uSky + uSun * 0.5);\n"
    "  vec3 col = mix(deep, mirror, fres * 0.85);\n"
    "  col += uSun * pow(max(dot(refl, uSunDir), 0.0), 180.0) * 1.6 * lit;\n"
    "  finalColor = vec4(finish(col, vRel), mix(0.72, 0.97, clamp(fres + dist * 0.004, 0.0, 1.0)));\n"
    "}\n";

const char* kSkyVS =
    "#version 330\n"
    "layout(location=0) in vec3 vertexPosition;\n"
    "uniform mat4 mvp;\n"
    "void main(){ gl_Position = mvp * vec4(vertexPosition, 1.0); }\n";

const char* kSkyFS =
    "#version 330\n"
    "uniform vec2 uSize;\n"
    "uniform vec3 uFwd, uRight, uUp;\n"  // right and up are scaled to the edges of the view
    "uniform vec3 uTop, uHorizon, uSunDir, uSun, uDusk;\n"
    "uniform float uNight, uTime;\n"
    "out vec4 finalColor;\n"
    "float hash(vec2 p){ p = fract(p * vec2(0.1031, 0.1030)); p += dot(p, p.yx + 33.33); return fract((p.x + p.y) * p.x); }\n"
    "float noise(vec2 p){ vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y); }\n"
    "float fbm(vec2 p){ float s = 0.0, a = 0.5; for (int i = 0; i < 5; ++i) { s += a * noise(p); p = p * 2.03 + 17.0; a *= 0.5; } return s; }\n"
    "void main(){\n"
    "  vec2 q = gl_FragCoord.xy / uSize * 2.0 - 1.0;\n"
    "  vec3 d = normalize(uFwd + q.x * uRight + q.y * uUp);\n"
    "  float e = max(d.y, 0.0), s = max(dot(d, uSunDir), 0.0);\n"
    "  vec3 col = mix(uHorizon, uTop, 1.0 - pow(1.0 - e, 2.6));\n"
    "  float day = 1.0 - uNight;\n"
    "  if (uNight > 0.3 && d.y > 0.0) {\n"
    "    vec2 g = d.xz / (d.y + 0.6) * 170.0, c = floor(g);\n"
    "    float h = hash(c);\n"
    "    vec2 o = fract(g) - 0.5 - 0.6 * (vec2(hash(c + 7.0), hash(c + 13.0)) - 0.5);\n"
    "    col += vec3(0.9, 0.92, 1.0) * step(0.975, h) * smoothstep(0.16, 0.0, length(o)) * (uNight - 0.3) * smoothstep(0.0, 0.25, d.y) * (0.4 + 0.6 * hash(c + 3.0));\n"
    "  }\n"
    "  float side = dot(normalize(d.xz + 0.0001), normalize(uSunDir.xz)) * 0.5 + 0.5;\n"  // as airTowards() in lighting.cpp
    "  vec3 dusk = uDusk * side * side * side;\n"
    "  col += dusk * pow(1.0 - e, 3.5) + uSun * (pow(s, 6.0) * 0.16 + pow(s, 60.0) * 0.25) * day;\n"
    "  float disc = day > 0.5 ? smoothstep(0.99935, 0.99965, s) : smoothstep(0.99970, 0.99982, s);\n"
    "  col = mix(col, day > 0.5 ? vec3(1.0, 0.95, 0.82) : vec3(0.86, 0.88, 0.92), disc * step(0.0, d.y));\n"
    "  if (d.y > 0.005) {\n"
    "    vec2 p = d.xz / (d.y + 0.10) * 0.9 + vec2(uTime * 0.004, uTime * 0.0015);\n"
    "    float c = fbm(p + 0.6 * fbm(p * 0.7)), thick = smoothstep(0.46, 0.78, c);\n"
    "    float edge = fbm(p + uSunDir.xz * 0.16);\n"
    "    vec3 lit = uHorizon * 0.55 + (uSun * 0.62 + 0.10 * day) * (1.0 - 0.55 * smoothstep(0.45, 0.85, edge)) + uTop * 0.16 + dusk * 0.9;\n"
    "    col = mix(col, lit, thick * 0.80 * smoothstep(0.0, 0.16, d.y));\n"
    "  }\n"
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
inline Vector3 toVec(Color c) { return {(float)c.r / 255.f, (float)c.g / 255.f, (float)c.b / 255.f}; }
inline float turnTo(float from, float to, float k) {  // the short way round
  return from + std::remainder(to - from, 2.f * PI) * std::min(1.f, k);
}

Color meanColour(const Image& im) {  // of an RGBA picture
  const Color* px = (const Color*)im.data;
  const long n = (long)im.width * im.height;
  long r = 0, g = 0, b = 0;
  for (long i = 0; i < n; ++i) r += px[i].r, g += px[i].g, b += px[i].b;
  return {(unsigned char)(r / n), (unsigned char)(g / n), (unsigned char)(b / n), 255};
}

struct Billboard {
  float x, y, z;  // base position (metres, y world up)
  float w, h;
  int sprite;
  unsigned char r, g, b;
};

}  // namespace

// ---------------------------------------------------------------- palette helpers

void WorldRenderer::skyColors(float dayFactor, float hour, Color* top, Color* horizon) {
  Color topDay{84, 122, 166, 255}, topNight{8, 11, 24, 255}, horDay{184, 196, 200, 255}, horNight{20, 26, 44, 255};
  auto mixc = [](Color a, Color b, float t) {
    auto m = [&](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
    return Color{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
  };
  Color tp = mixc(topNight, topDay, dayFactor), ho = mixc(horNight, horDay, dayFactor);
  float dusk = 0.f;
  if (hour > 4.5f && hour < 7.5f) dusk = 1.f - std::fabs(hour - 6.f) / 1.6f;
  if (hour > 18.4f && hour < 21.6f) dusk = 1.f - std::fabs(hour - 20.f) / 1.6f;
  dusk = clampf(dusk, 0.f, 1.f);
  ho = mixc(ho, Color{170, 128, 128, 255}, dusk * 0.55f);
  tp = mixc(tp, Color{74, 82, 140, 255}, dusk * 0.5f);
  *top = tp;
  *horizon = ho;
}

// ---------------------------------------------------------------- init / unload

bool WorldRenderer::init(SpriteAtlas* atlas, std::string* err) {
  atlas_ = atlas;
  if (!atlas_ || atlas_->tex.id == 0) {
    if (err) *err = "sprite atlas not built";
    return false;
  }
  buildDetailTexture();
  const std::string none;
  skyShader_ = LoadShaderFromMemory(kSkyVS, kSkyFS);
  if (!terrainShader_.load(kStaticVS, kTerrainFS) || !mouthShader_.load(kStaticVS, std::string("#define MOUTHS\n") + kTerrainFS) || !waterShader_.load(kStaticVS, kWaterFS) || !wallShader_.load(kStaticVS, kWallFS) ||
      !spriteShader_.load(kStaticVS, kSpriteFS) || !planShader_.load(kStaticVS, kPlanFS) || !depthShader_.load(kStaticVS, none) || !skyShader_.id) {
    if (err) *err = "shader compilation failed";
    return false;
  }
  const int detailSlot = 13 + 1, splatSlot = 15;  // above the shadow maps
  for (const LitShader* t : {&terrainShader_, &mouthShader_}) {
    SetShaderValue(t->sh, t->loc("detail0"), &detailSlot, SHADER_UNIFORM_INT);
    SetShaderValue(t->sh, t->loc("splat0"), &splatSlot, SHADER_UNIFORM_INT);
    SetShaderValue(t->sh, t->loc("canopy0"), &kCanopySlot, SHADER_UNIFORM_INT);
  }
  SetShaderValue(waterShader_.sh, waterShader_.loc("detail0"), &detailSlot, SHADER_UNIFORM_INT);
  wTopSky_ = waterShader_.loc("uTopSky");
  if (!shadows_.init()) {
    if (err) *err = "shadow map setup failed";
    return false;
  }
  SetShaderValue(wallShader_.sh, wallShader_.loc("uLit"), &kLitSlot, SHADER_UNIFORM_INT);
  if (!figures_.init(err) || !foliage_.init(err) || !lamps_.init(err) || !beasts.init(err) || !birds.init(err) || !creatures.init(err) || !caves_.init(err)) return false;
  if (!shade_.init()) {
    if (err) *err = "shade map setup failed";
    return false;
  }

  terrainMat_ = LoadMaterialDefault();
  terrainMat_.shader = terrainShader_.sh;
  waterMat_ = LoadMaterialDefault();
  waterMat_.shader = waterShader_.sh;
  if (!buildSpriteMesh()) {
    if (err) *err = "sprite/facade mesh setup failed";
    return false;
  }
  ready_ = true;
  return true;
}

// Four tiling ground patterns, one per channel; they shade the colours of the map.
void WorldRenderer::buildDetailTexture() {
  const int N = 512;
  Image im = GenImageColor(N, N, WHITE);
  Color* px = (Color*)im.data;
  std::vector<float> grass((size_t)N * N, 0.30f), litter((size_t)N * N, 0.35f), earth((size_t)N * N, 0.42f);
  Rng rng = Rng::fromSeed(4711, 2);
  auto at = [&](std::vector<float>& v, int x, int y) -> float& { return v[(size_t)(((y % N) + N) % N) * N + (size_t)(((x % N) + N) % N)]; };
  for (int k = 0; k < 15000; ++k) {  // blades of grass, the later ones lying on top
    const float x = rng.f() * N, y = rng.f() * N, a = rng.range(-0.7f, 0.7f) - PI * 0.5f, len = rng.range(9.f, 24.f), sh = 0.28f + 0.55f * rng.f() * (0.4f + 0.6f * (float)k / 15000.f);
    for (float t = 0; t < len; t += 0.7f) {
      const float bend = a + t * 0.02f;
      at(grass, (int)(x + std::cos(bend) * t), (int)(y + std::sin(bend) * t)) = sh * (0.65f + 0.5f * t / len);
    }
  }
  for (int k = 0; k < 5200; ++k) {  // fallen leaves and twigs
    const float x = rng.f() * N, y = rng.f() * N, a = rng.range(0.f, 2 * PI), len = rng.range(4.f, 9.f), wide = rng.range(1.2f, 3.2f), sh = rng.range(0.25f, 0.85f);
    for (float t = -len; t <= len; t += 0.7f)
      for (float q = -wide; q <= wide; q += 0.7f)
        if (std::fabs(q) < wide * (1.f - t * t / (len * len))) at(litter, (int)(x + std::cos(a) * t - std::sin(a) * q), (int)(y + std::sin(a) * t + std::cos(a) * q)) = sh * (std::fabs(q) < 0.4f ? 0.75f : 1.f);
  }
  for (int k = 0; k < 900; ++k) {  // pebbles, lit from the upper left
    const float x = rng.f() * N, y = rng.f() * N, rr = rng.range(1.5f, 6.5f) * (0.5f + 0.5f * rng.f()), sh = rng.range(0.42f, 0.72f);
    for (float v = -rr; v <= rr + 1; v += 0.8f)
      for (float u = -rr; u <= rr + 1; u += 0.8f)
        if (u * u + v * v < rr * rr) at(earth, (int)(x + u), (int)(y + v)) = sh - 0.22f * (u + v) / (rr * 1.4f);
  }
  for (int y = 0; y < N; ++y)
    for (int x = 0; x < N; ++x) {
      const size_t i = (size_t)y * N + x;
      const float big = tileNoise(x / 64.f, y / 64.f, 8, 11), mid = tileNoise(x / 16.f, y / 16.f, 32, 12), small = tileNoise(x / 4.f, y / 4.f, 128, 13);
      const float warp = 26.f * tileNoise(x / 64.f, y / 64.f, 8, 14);
      const float layers = 0.5f + 0.5f * std::sin((y + warp * 2.f) * (2 * PI * 12 / N) + 2.f * mid);
      // cracks run between the blocks that the rock breaks into, and fade out here and there
      const float cx = (float)x / 36.571f + 0.55f * (mid - 0.5f), cy = (float)y / 36.571f + 0.55f * (tileNoise(x / 16.f, y / 16.f, 32, 16) - 0.5f);
      float d1 = 9, d2 = 9;
      for (int gy = (int)std::floor(cy) - 1; gy <= (int)std::floor(cy) + 1; ++gy)
        for (int gx = (int)std::floor(cx) - 1; gx <= (int)std::floor(cx) + 1; ++gx) {
          const int hx = (gx + 14) % 14, hy = (gy + 14) % 14;
          const float q = std::hypot((float)gx + hashFloat(hx, hy, 51) - cx, (float)gy + hashFloat(hx, hy, 52) - cy);
          if (q < d1) d2 = d1, d1 = q;
          else d2 = std::min(d2, q);
        }
      const float crack = 0.26f * clampf(1.f - (d2 - d1) / 0.07f, 0.f, 1.f) * clampf((big - 0.35f) * 4.f, 0.f, 1.f);
      auto b = [](float v) { return (unsigned char)(clampf(v, 0.f, 1.f) * 255.f); };
      px[i] = {b(grass[i] * 0.80f + 0.18f * big + 0.10f * small), b(0.22f + 0.22f * layers + 0.28f * mid + 0.22f * small + 0.10f * big - crack), b(earth[i] * 0.72f + 0.16f * mid + 0.18f * small), b(litter[i] * 0.78f + 0.20f * mid)};
    }
  ImageMipmaps(&im);
  detailTex_ = LoadTextureFromImage(im);
  SetTextureFilter(detailTex_, TEXTURE_FILTER_TRILINEAR);
  SetTextureFilter(detailTex_, TEXTURE_FILTER_ANISOTROPIC_8X);
  SetTextureWrap(detailTex_, TEXTURE_WRAP_REPEAT);
  UnloadImage(im);
}

bool WorldRenderer::buildSpriteMesh() {
  if (!atlas_ || atlas_->tex.id == 0) return false;
  if (!atlas_->facadeTex.id) atlas_->buildFacades();
  // weathered shingles for the roofs, tinted per building through the vertex colour
  const int RN = 256;
  Image rimg = GenImageColor(RN, RN, WHITE);
  for (int y = 0; y < RN; ++y)
    for (int x = 0; x < RN; ++x) {
      const int row = y / 32, sx = x + (row & 1 ? 16 : 0) + (int)(hashFloat(row, 1, 5) * 8.f), k = (sx / 32) % 8, in = sx % 32;
      const float edge = 27.f + 4.f * hashFloat(k, row, 6), fy = (float)(y % 32);
      float g = 0.70f + 0.20f * hashFloat(k, row, 7) + 0.14f * tileNoise(x / 3.f, y / 21.33f, 85 + 1, 8) - 0.10f + 0.12f * tileNoise(x / 32.f, y / 32.f, 8, 9);
      g *= 0.80f + 0.20f * fy / 32.f;                  // each course lies in the shade of the one above
      if (in < 2) g *= 0.55f;
      if (fy < 3.f) g *= 0.58f + 0.12f * fy;
      if (fy > edge) g *= 0.72f;
      const float moss = clampf((tileNoise(x / 42.67f, y / 42.67f, 6, 10) - 0.62f) * 3.f, 0.f, 0.5f);
      auto b = [](float v) { return (unsigned char)(clampf(v, 0.f, 1.f) * 255.f); };
      ((Color*)rimg.data)[y * RN + x] = {b(g * (1.f - 0.35f * moss)), b(g), b(g * (1.f - 0.5f * moss)), 255};
    }
  roofMean_ = (float)meanColour(rimg).g / 255.f;
  roofTex_ = loadTiledTexture(rimg, false);
  SetTextureFilter(roofTex_, TEXTURE_FILTER_ANISOTROPIC_8X);
  SetTextureWrap(roofTex_, TEXTURE_WRAP_REPEAT);

  // cobbles for the streets: each pixel belongs to the nearest of a jittered grid of stones
  const int PN = 512, PG = 10;
  Image pimg = GenImageColor(PN, PN, WHITE);
  for (int y = 0; y < PN; ++y)
    for (int x = 0; x < PN; ++x) {
      const float fx = (float)x * PG / PN, fy = (float)y * PG / PN;
      float d1 = 9, d2 = 9, ox = 0, oy = 0;
      int bx = 0, by = 0;
      for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
          const int cx = (int)fx + i, cy = (int)fy + j, wx = (cx + PG) % PG, wy = (cy + PG) % PG;
          const float ex = fx - ((float)cx + 0.5f + (hashFloat(wx, wy, 61) - 0.5f) * 0.55f), ey = fy - ((float)cy + 0.5f + (hashFloat(wx, wy, 62) - 0.5f) * 0.55f), d = std::sqrt(ex * ex + ey * ey);
          if (d < d1) d2 = d1, d1 = d, ox = ex, oy = ey, bx = wx, by = wy;
          else if (d < d2) d2 = d;
        }
      const float gap = d2 - d1, stone = clampf((gap - 0.06f) / 0.10f, 0.f, 1.f), grain = tileNoise(x / 4.f, y / 4.f, 128, 63), dirt = tileNoise(x / 64.f, y / 64.f, 8, 64);
      const float g = (0.50f + 0.16f * hashFloat(bx, by, 65) - 0.13f * (ox + oy) + 0.12f * (grain - 0.5f)) * (0.72f + 0.28f * clampf(gap / 0.35f, 0.f, 1.f));
      const float m = 0.27f + 0.10f * grain;
      const float warm = 0.03f * (hashFloat(bx, by, 66) - 0.3f) + 0.03f * dirt, v = (m + (g - m) * stone) * (0.88f + 0.2f * dirt);
      auto b = [](float q) { return (unsigned char)(clampf(q, 0.f, 1.f) * 255.f); };
      ((Color*)pimg.data)[y * PN + x] = {b(v + warm), b(v), b(v - warm * 1.4f), 255};
    }
  paveMean_ = meanColour(pimg);
  paveTex_ = loadTiledTexture(pimg, false);
  SetTextureFilter(paveTex_, TEXTURE_FILTER_ANISOTROPIC_8X);
  SetTextureWrap(paveTex_, TEXTURE_WRAP_REPEAT);
  paveMat_ = LoadMaterialDefault();
  paveMat_.shader = wallShader_.sh;
  paveMat_.maps[MATERIAL_MAP_DIFFUSE].texture = paveTex_;

  // trodden earth with a few pebbles for the lanes of the villages
  Image eimg = GenImageColor(RN, RN, WHITE);
  for (int y = 0; y < RN; ++y)
    for (int x = 0; x < RN; ++x) {
      const float big = tileNoise(x / 64.f, y / 64.f, 4, 71), mid = tileNoise(x / 16.f, y / 16.f, 16, 72), small = tileNoise(x / 2.f, y / 2.f, 128, 73);
      const float pebble = clampf((tileNoise(x / 4.f, y / 4.f, 64, 74) - 0.80f) * 5.f, 0.f, 1.f), v = 0.42f + 0.16f * big + 0.12f * mid + 0.12f * small + 0.14f * pebble;
      auto b = [](float q) { return (unsigned char)(clampf(q, 0.f, 1.f) * 255.f); };
      ((Color*)eimg.data)[y * RN + x] = {b(v * 1.10f), b(v * 0.98f), b(v * (0.80f + 0.16f * pebble)), 255};
    }
  earthMean_ = meanColour(eimg);
  earthTex_ = loadTiledTexture(eimg, false);
  SetTextureFilter(earthTex_, TEXTURE_FILTER_ANISOTROPIC_8X);
  SetTextureWrap(earthTex_, TEXTURE_WRAP_REPEAT);
  earthMat_ = LoadMaterialDefault();
  earthMat_.shader = wallShader_.sh;
  earthMat_.maps[MATERIAL_MAP_DIFFUSE].texture = earthTex_;
  planMat_ = LoadMaterialDefault();
  planMat_.shader = planShader_.sh;

  spriteMat_ = LoadMaterialDefault();
  spriteMat_.shader = spriteShader_.sh;
  spriteMat_.maps[MATERIAL_MAP_DIFFUSE].texture = atlas_->tex;
  wallMat_ = LoadMaterialDefault();
  wallMat_.shader = wallShader_.sh;
  wallMat_.maps[MATERIAL_MAP_DIFFUSE].texture = atlas_->facadeTex;
  notices_.init(atlas_, wallShader_.sh);
  roofMat_ = LoadMaterialDefault();
  roofMat_.shader = wallShader_.sh;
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
  dropPlans();
  smooth.unload();
  plansOf_ = nullptr;
  for (auto& c : chunks_)
    for (Mesh& m : c.mesh)
      if (m.vboId) UnloadMesh(m);
  chunks_.clear();
  if (waterMesh_.vboId) UnloadMesh(waterMesh_);
  waterMesh_ = {};
  if (mapTex_.id) UnloadTexture(mapTex_);
  mapTex_ = {};
  if (groundTex_.id) UnloadTexture(groundTex_);
  groundTex_ = {};
  if (detailTex_.id) UnloadTexture(detailTex_);
  detailTex_ = {};
  if (splatTex_.id) UnloadTexture(splatTex_);
  splatTex_ = {};
  if (canopyTex_.id) UnloadTexture(canopyTex_);
  canopyTex_ = {};
  terrainShader_.unload();
  mouthShader_.unload();
  caves_.unload();
  waterShader_.unload();
  if (skyShader_.id) UnloadShader(skyShader_);
  skyShader_ = {};
  shadows_.unload();
  figures_.unload();
  foliage_.unload();
  shade_.unload();
  clearFields();
  clearGroves();
  beasts.unload();
  creatures.unload();
  birds.unload();
  lamps_.unload();
  notices_.unload();
  motion_.clear();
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
  for (auto& m : shut_)
    if (m.vboId) UnloadMesh(m);
  shut_.clear();
  clearGoods();
  if (paveTex_.id) UnloadTexture(paveTex_);
  if (earthTex_.id) UnloadTexture(earthTex_);
  paveTex_ = earthTex_ = {};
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
  if (earthMat_.maps) dropMat(earthMat_);
  if (planMat_.maps) dropMat(planMat_);
  planShader_.unload();
  spriteShader_.unload();
  wallShader_.unload();
  depthShader_.unload();
  ready_ = false;
}

// ---------------------------------------------------------------- world textures & terrain

void WorldRenderer::setWorld(const World& w) {
  world_ = &w;
  plansOf_ = nullptr;
  buildMapTexture();
  buildTerrain();
  sight_.setWorld(w);
  shade_.setWorld(w);
  clearGroves();
  caves_.setWorld(w);
  spriteCapWarned_ = false;
  motion_.clear();
  idxSmoke_[0] = atlas_->find("smoke1");
  idxSmoke_[1] = atlas_->find("smoke2");
  idxBubble_ = atlas_->find("bubble");
  idxBubbleMug_ = atlas_->find("bubble_mug");
  idxBubbleDots_[0] = atlas_->find("bubble_d1");
  idxBubbleDots_[1] = atlas_->find("bubble_d2");
  idxBubbleDots_[2] = atlas_->find("bubble_d3");
  notices_.clear();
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

namespace {
constexpr int kTreePatch = 8;        // cells along one side of a patch of trees
constexpr int kTuftPatch = 16;       // steps along one side of a patch of grass
constexpr float kTuftStep = 1.05f;   // metres between tufts
constexpr float kTuftFull = 40.f;    // all the grass within this distance, less and less beyond

int64_t patchKey(int px, int py) { return ((int64_t)py << 32) ^ (int64_t)(uint32_t)px; }
Vec2 patchMiddle(int64_t key, float size) {
  const int32_t px = (int32_t)(uint32_t)key, py = (int32_t)((key ^ (int64_t)(uint32_t)key) >> 32);
  return {((float)px + 0.5f) * size, ((float)py + 0.5f) * size};
}
// How many of the trees of a wood are pines: woods are of one kind, a few hundred metres across.
float pineShare(const World& w, int cx, int cy) {
  if (w.hClamp(cx, cy) > 80.f) return 1.f;
  return clampf((tileNoise(cx / 9.f, cy / 9.f, 4096, 77) - 0.35f) * 3.f, 0.08f, 0.9f);
}
}  // namespace

namespace {
// How a field is drawn: its ground, and what grows on it. Heights in metres, the share is that of the spots with a plant.
struct CropLook {
  uint8_t ground[3];
  Plant plant;
  float share, low, high, tint;
};
const CropLook& cropLook(uint8_t look) {
  static const CropLook k[FL_COUNT] = {
      {{126, 132, 72}, PL_grass, 0.60f, 0.16f, 0.50f, 0.94f},       // no farm works it
      {{132, 126, 76}, PL_grass, 0.40f, 0.14f, 0.40f, 0.98f},       // fallow
      {{104, 79, 55}, PL_grass, 0.02f, 0.10f, 0.20f, 0.90f},        // ploughed
      {{116, 112, 62}, PL_green_corn, 1.f, 0.24f, 0.34f, 1.02f},    // sprouting
      {{122, 134, 68}, PL_green_corn, 1.f, 0.72f, 0.98f, 0.98f},    // green
      {{200, 192, 120}, PL_corn, 1.f, 0.95f, 1.20f, 0.98f},         // ripe
      {{172, 152, 94}, PL_corn, 0.85f, 0.16f, 0.26f, 0.96f},        // stubble
      {{104, 98, 58}, PL_bush, 0.30f, 0.26f, 0.44f, 1.05f},         // garden
      {{118, 130, 66}, PL_grass, 0.75f, 0.18f, 0.52f, 0.96f},       // meadow
      {{146, 146, 82}, PL_grass, 0.95f, 0.36f, 0.72f, 1.16f},       // hay
  };
  return k[look < FL_COUNT ? look : 0];
}
}  // namespace

// Fields change overnight: the ground under them is recoloured and what stood on them is planted anew.
void WorldRenderer::refreshFarmland(const Farmland& land) {
  if (!world_ || land.version() == looksVersion_ || land.looks().size() != (size_t)world_->S * world_->S) return;
  looksVersion_ = land.version();
  const World& w = *world_;
  const bool all = looks_.empty();
  if (all) looks_.assign(land.looks().size(), FL_COUNT);
  std::vector<uint8_t> changed(looks_.size(), 0);
  bool repainted = false;
  for (size_t i = 0; i < looks_.size(); ++i) {
    if (looks_[i] == land.looks()[i] || w.biome[i] != B_Farm) continue;
    looks_[i] = land.looks()[i];
    changed[i] = 1;
    const float k = 0.94f + 0.12f * hashFloat((int)(i % (size_t)w.S), (int)(i / (size_t)w.S), 2026);
    uint8_t c[3];
    for (int q = 0; q < 3; ++q) c[q] = (uint8_t)((float)cropLook(looks_[i]).ground[q] * k);
    UpdateTextureRec(groundTex_, {(float)(i % (size_t)w.S), (float)(i / (size_t)w.S), 1, 1}, c);
    repainted = true;
  }
  if (repainted) GenTextureMipmaps(&groundTex_);
  auto touched = [&](Vec2 mid, float size) {
    const float h = size * 0.5f;
    for (int cy = std::max(0, w.toCell(mid.y - h)); cy <= std::min(w.S - 1, w.toCell(mid.y + h)); ++cy)
      for (int cx = std::max(0, w.toCell(mid.x - h)); cx <= std::min(w.S - 1, w.toCell(mid.x + h)); ++cx)
        if (changed[(size_t)cy * w.S + cx]) return true;
    return false;
  };
  for (auto it = tufts_.begin(); it != tufts_.end();) it = touched(patchMiddle(it->first, kTuftStep * kTuftPatch), kTuftStep * kTuftPatch) ? tufts_.erase(it) : std::next(it);
  for (auto it = fields_.begin(); it != fields_.end();) {
    if (!touched(patchMiddle(it->first, w.cell * kTreePatch), w.cell * kTreePatch - 1.f)) { ++it; continue; }
    FoliageRenderer::clear(it->second);
    it = fields_.erase(it);
  }
}

// The colour of a wood from above; alpha: how much of the ground its crowns hide.
static void paintCanopy(const World& w, const Woodland* woods, int x, int y, uint8_t* out) {
  const int i = y * w.S + x;
  const float pine = pineShare(w, x, y), k = 0.92f + 0.16f * hashFloat(x, y, 2027);
  static const float kPine[3] = {52, 68, 47}, kLeafy[3] = {74, 88, 43};
  for (int c = 0; c < 3; ++c) out[c] = (uint8_t)((kLeafy[c] + (kPine[c] - kLeafy[c]) * pine) * k);
  float shade = w.biome[(size_t)i] == B_Forest ? 1.f : 0.f;
  if (shade > 0 && woods) {
    const int n = Woodland::stems(x, y);
    shade = 0;
    for (int s = 0; s < n; ++s) shade += Woodland::height(woods->stage(i, s)) / (float)n;
  }
  out[3] = (uint8_t)(255.f * shade);
}

// Overnight trees have been felled and others have grown: the patches they stand in are planted anew.
void WorldRenderer::refreshWoods(const Woodland& woods) {
  if (!world_ || (woods_ == &woods && woodsSeen_ == woods.version())) return;
  const World& w = *world_;
  const int seen = woods_ == &woods ? woodsSeen_ : 0;
  woods_ = &woods, woodsSeen_ = woods.version();
  bool any = false;
  for (const auto& [cell, c] : woods.cells()) {
    if (c.changed <= seen) continue;
    const int cx = cell % w.S, cy = cell / w.S;
    trees_.erase(patchKey(cx / kTreePatch, cy / kTreePatch));
    if (const auto it = groves_.find(patchKey(cx / (kTreePatch * kGrove), cy / (kTreePatch * kGrove))); it != groves_.end()) FoliageRenderer::clear(it->second), groves_.erase(it);
    if (canopyTex_.id) {
      uint8_t px[4];
      paintCanopy(w, woods_, cx, cy, px);
      UpdateTextureRec(canopyTex_, {(float)cx, (float)cy, 1, 1}, px), any = true;
    }
  }
  if (any) GenTextureMipmaps(&canopyTex_);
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
  paintMap(w, rgb, true);  // the sun does the shading here
  for (size_t i = 0; i < (size_t)S * S; ++i) {
    // the map's bright colours, brought down to earth
    const uint8_t bio = w.biome[i];
    const float mute = bio == B_Forest ? 0.62f : 0.36f, lum = 0.30f * rgb[i * 3] + 0.59f * rgb[i * 3 + 1] + 0.11f * rgb[i * 3 + 2];
    const float olive[3] = {1.06f, 1.01f, 0.66f}, lift = bio == B_Forest ? 1.12f : 1.f;
    for (int c = 0; c < 3 && bio != B_Rock && bio != B_Mountain && bio != B_Beach; ++c)
      rgb[i * 3 + c] = (uint8_t)std::min(255.f, lift * (rgb[i * 3 + c] * (1.f - mute) + lum * olive[c] * mute));
    if (w.biome[i] == B_Sea) rgb[i * 3] = 176, rgb[i * 3 + 1] = 160, rgb[i * 3 + 2] = 122;  // sand under the water
    if (w.biome[i] == B_River) rgb[i * 3] = 112, rgb[i * 3 + 1] = 104, rgb[i * 3 + 2] = 78;  // mud on the banks
  }
  looks_.clear(), looksVersion_ = -1;  // refreshFarmland() colours the fields
  if (groundTex_.id) UnloadTexture(groundTex_);
  groundTex_ = LoadTextureFromImage(Image{rgb.data(), S, S, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8});
  GenTextureMipmaps(&groundTex_);
  SetTextureFilter(groundTex_, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(groundTex_, TEXTURE_WRAP_CLAMP);
  // what the ground is made of: grass, rock, earth, leaf litter
  std::vector<uint8_t> mat((size_t)S * S * 4, 0);
  for (size_t i = 0; i < (size_t)S * S; ++i) {
    static const uint8_t kMat[B_COUNT][4] = {{0, 0, 255, 0}, {0, 0, 255, 0}, {255, 0, 30, 0}, {110, 0, 0, 230}, {130, 0, 170, 0},
                                             {0, 0, 255, 0}, {0, 0, 0, 0}, {200, 0, 130, 0}, {60, 255, 40, 0}, {0, 255, 0, 0}};
    std::memcpy(&mat[i * 4], kMat[w.biome[i] < B_COUNT ? w.biome[i] : 0], 4);
  }
  if (splatTex_.id) UnloadTexture(splatTex_);
  splatTex_ = LoadTextureFromImage(Image{mat.data(), S, S, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
  GenTextureMipmaps(&splatTex_);
  SetTextureFilter(splatTex_, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(splatTex_, TEXTURE_WRAP_CLAMP);
  // the woods from above: the colours of their trees
  for (int y = 0; y < S; ++y)
    for (int x = 0; x < S; ++x) paintCanopy(w, nullptr, x, y, &mat[((size_t)y * S + x) * 4]);
  woods_ = nullptr;  // refreshWoods() thins them
  if (canopyTex_.id) UnloadTexture(canopyTex_);
  canopyTex_ = LoadTextureFromImage(Image{mat.data(), S, S, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
  GenTextureMipmaps(&canopyTex_);
  SetTextureFilter(canopyTex_, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(canopyTex_, TEXTURE_WRAP_CLAMP);
  paintMap(w, rgb);
  hillshade(rgb);
  adoptPreview(rgb, S);
}

bool WorldRenderer::buildTerrain() {
  if (!world_) return false;
  for (auto& c : chunks_)
    for (Mesh& m : c.mesh)
      if (m.vboId) UnloadMesh(m);
  chunks_.clear();
  const World& w = *world_;
  const int S = w.S;
  const float cell = w.cell;
  const int cc = 64;
  static_assert(cc % (1 << (kLandLevels - 1)) == 0);
  auto corner = [&](int gx, int gy) { return 0.25f * (w.hClamp(gx - 1, gy - 1) + w.hClamp(gx, gy - 1) + w.hClamp(gx - 1, gy) + w.hClamp(gx, gy)); };
  const int nSide = (S + cc - 1) / cc;
  for (int cy = 0; cy < nSide; ++cy)
    for (int cx = 0; cx < nSide; ++cx) {
      const int x0 = cx * cc, y0 = cy * cc, x1 = std::min(S, x0 + cc), y1 = std::min(S, y0 + cc);
      Chunk ch;
      ch.cx = (x0 + x1) * 0.5f * cell;
      ch.cz = (y0 + y1) * 0.5f * cell;
      ch.radius = 0.5f * std::sqrt(std::pow((x1 - x0) * cell, 2.f) + std::pow((y1 - y0) * cell, 2.f));
      for (int level = 0; level < kLandLevels; ++level) {
        const int step = 1 << level;
        if (level && ((x1 - x0) % step || (y1 - y0) % step)) {  // a narrow strip at the edge of the map
          ch.off[level] = 1e9f;
          continue;
        }
        if (level)
          for (int gy = y0; gy <= y1; ++gy)
            for (int gx = x0; gx <= x1; ++gx) {
              const int ax = std::min(x0 + (gx - x0) / step * step, x1 - step), ay = std::min(y0 + (gy - y0) / step * step, y1 - step);
              const float fx = (float)(gx - ax) / (float)step, fy = (float)(gy - ay) / (float)step;
              const float h = fx + fy <= 1.f ? corner(ax, ay) * (1.f - fx - fy) + corner(ax + step, ay) * fx + corner(ax, ay + step) * fy
                                             : corner(ax + step, ay + step) * (fx + fy - 1.f) + corner(ax, ay + step) * (1.f - fx) + corner(ax + step, ay) * (1.f - fy);
              ch.off[level] = std::max(ch.off[level], std::fabs(h - corner(gx, gy)));
            }
        const int wv = (x1 - x0) / step + 1, hv = (y1 - y0) / step + 1, rim = level ? 2 * (wv + hv) : 0;
        Mesh m = {};
        m.vertexCount = wv * hv + rim;
        m.triangleCount = (wv - 1) * (hv - 1) * 2 + (level ? 4 * (wv - 1 + hv - 1) : 0);
        m.vertices = (float*)MemAlloc(sizeof(float) * 3 * (size_t)m.vertexCount);
        m.texcoords = (float*)MemAlloc(sizeof(float) * 2 * (size_t)m.vertexCount);
        m.normals = (float*)MemAlloc(sizeof(float) * 3 * (size_t)m.vertexCount);
        m.indices = (unsigned short*)MemAlloc(sizeof(unsigned short) * 3 * (size_t)m.triangleCount);
        int vi = 0, ti = 0;
        auto put = [&](int i, int j, float down) {
          const int gx = x0 + i * step, gy = y0 + j * step;
          const Vector3 nn = Vector3Normalize({corner(gx - 1, gy) - corner(gx + 1, gy), 2.f * cell, corner(gx, gy - 1) - corner(gx, gy + 1)});
          m.normals[vi * 3 + 0] = nn.x, m.normals[vi * 3 + 1] = nn.y, m.normals[vi * 3 + 2] = nn.z;
          m.vertices[vi * 3 + 0] = gx * cell;
          m.vertices[vi * 3 + 1] = corner(gx, gy) - down;
          m.vertices[vi * 3 + 2] = gy * cell;
          m.texcoords[vi * 2 + 0] = (float)gx / (float)S;  // so that the ground looks like the cell it belongs to
          m.texcoords[vi * 2 + 1] = (float)gy / (float)S;
          return vi++;
        };
        auto tri = [&](int a, int b, int c) {
          for (int v : {a, b, c}) m.indices[ti++] = (unsigned short)v;
        };
        for (int j = 0; j < hv; ++j)
          for (int i = 0; i < wv; ++i) put(i, j, 0.f);
        for (int j = 0; j < hv - 1; ++j)
          for (int i = 0; i < wv - 1; ++i) {
            const int a = j * wv + i;
            tri(a, a + wv, a + 1), tri(a + 1, a + wv, a + wv + 1);
          }
        if (level) {  // the edges hang down, so that no gap shows beside a neighbour of another level
          const float down = 4.f + 2.f * ch.off[level];
          for (int side = 0; side < 4; ++side) {
            const int n = side < 2 ? wv : hv;
            int last = 0;
            for (int k = 0; k < n; ++k) {
              const int i = side < 2 ? k : (side == 2 ? 0 : wv - 1), j = side < 2 ? (side ? hv - 1 : 0) : k, low = put(i, j, down);
              if (k) {
                const int a = j * wv + i, b = side < 2 ? a - 1 : a - wv;
                tri(b, a, low), tri(b, low, last);
              }
              last = low;
            }
          }
        }
        UploadMesh(&m, false);
        ch.mesh[level] = m;
        if (!level)
          for (int k = 0; k < m.vertexCount; ++k) ch.top = std::max(ch.top, m.vertices[k * 3 + 1]);
      }
      chunks_.push_back(ch);
    }
  if (waterMesh_.vboId) UnloadMesh(waterMesh_);
  waterMesh_ = {};
  float W = S * cell;
  float pad = 45000.f;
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

void WorldRenderer::drawSky(const Camera3D& cam, float timeSec, float dayFactor, float hour) {
  Color top, hor;
  skyColors(dayFactor, hour, &top, &hor);
  const SceneLight s = SceneLight::forHour(hour, dayFactor);
  const Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position)), right = Vector3Normalize(Vector3CrossProduct(fwd, {0, 1, 0}));
  const float th = std::tan(cam.fovy * DEG2RAD * 0.5f), aspect = (float)GetScreenWidth() / (float)std::max(1, GetScreenHeight());
  const Vector3 r = Vector3Scale(right, th * aspect), u = Vector3Scale(Vector3CrossProduct(right, fwd), th), t3 = toVec(top), h3 = toVec(hor);
  const Vector2 size{(float)GetRenderWidth(), (float)GetRenderHeight()};
  auto set = [&](const char* name, const void* v, int type) { SetShaderValue(skyShader_, GetShaderLocation(skyShader_, name), v, type); };
  set("uSize", &size, SHADER_UNIFORM_VEC2);
  set("uFwd", &fwd, SHADER_UNIFORM_VEC3);
  set("uRight", &r, SHADER_UNIFORM_VEC3);
  set("uUp", &u, SHADER_UNIFORM_VEC3);
  set("uTop", &t3, SHADER_UNIFORM_VEC3);
  set("uHorizon", &h3, SHADER_UNIFORM_VEC3);
  set("uSunDir", &s.sunDir, SHADER_UNIFORM_VEC3);
  set("uSun", &s.sun, SHADER_UNIFORM_VEC3);
  set("uDusk", &s.dusk, SHADER_UNIFORM_VEC3);
  set("uNight", &s.night, SHADER_UNIFORM_FLOAT);
  set("uTime", &timeSec, SHADER_UNIFORM_FLOAT);
  BeginShaderMode(skyShader_);
  DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), WHITE);
  EndShaderMode();
}

// ---------------------------------------------------------------- 3D buildings

namespace {

struct MB {
  const SpriteAtlas* atlas = nullptr;
  std::vector<float> v, uv, tags;
  int tag = 0;  // Lamps' number of what is being built
  std::vector<unsigned char> col;
  std::vector<unsigned short> idx;

  int vert(float x, float y, float z, float u, float w, Color c) {
    v.push_back(x); v.push_back(y); v.push_back(z);
    uv.push_back(u); uv.push_back(w);
    col.push_back(c.r); col.push_back(c.g); col.push_back(c.b); col.push_back(c.a);
    tags.push_back((float)tag); tags.push_back(0);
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
    m.texcoords2 = (float*)MemAlloc(tags.size() * sizeof(float));
    m.colors = (unsigned char*)MemAlloc(col.size());
    std::memcpy(m.texcoords2, tags.data(), tags.size() * sizeof(float));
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
    {"brewhouse", "timberframe", "timberframe_front", 158, 104, 58, 0, 0.60f, 1.00f},
    {"bakehouse", "brick", "brick_front", 140, 90, 66, 0, 0.55f, 1.00f},
    {"vathouse", "wood", "wood_front", 104, 90, 84, 0, 0.50f, 1.00f},
    {"stables", "wood", "wood_front", 176, 146, 88, 0, 0.62f, 0.95f},
    {"windmill", "whitewash", "whitewash_front", 126, 96, 68, 1, 0.60f, 1.30f},
    {"healer", "whitewash", "whitewash_front", 78, 110, 82, 0, 0.58f, 1.00f},
    {"temple", "stone", "stone_front", 190, 150, 66, 1, 0.50f, 1.18f},
    {"manor", "stone", "stone_front", 104, 58, 52, 0, 0.62f, 1.15f},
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
    {"wizard_tower", "arcane", "arcane_front", 108, 84, 140, 1, 1.50f, 1.90f},
    {"library", "stone", "stone_front", 92, 100, 116, 0, 0.50f, 1.10f},
    {"academy", "whitewash", "whitewash_front", 108, 84, 140, 0, 0.50f, 1.15f},
    {"crypt", "darkstone", "darkstone_front", 58, 52, 64, 1, 0.55f, 0.90f},
    {"ossuary", "darkstone", "darkstone_front", 126, 96, 68, 0, 0.55f, 0.95f},
    {"dark_spire", "arcane", "arcane_front", 58, 52, 64, 1, 1.70f, 2.00f},
    {"watchtower", "stone", "stone_front", 92, 100, 116, 1, 0.90f, 1.60f},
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

// The gear of a trade: the big pieces indoors, and everything that stands in an open-air place of work.
// `level(u, v)` is the height of the floor or the ground there. False if it is not gear.
template <class Level>
bool addGear(MB& m, const Building& b, const Furniture& f, const Level& level) {
  const Rectangle tFlat = m.atlas->tileUv("flat"), tWood = m.atlas->tileUv("wood_plain"), tStone = m.atlas->tileUv("stone_plain"), tWater = m.atlas->tileUv("water");
  const Color oak{150, 112, 78, 255}, pale{196, 158, 112, 255}, dark{104, 80, 60, 255}, iron{90, 90, 96, 255}, copper{190, 112, 70, 255};
  const Color stone{186, 180, 170, 255}, brick{164, 92, 70, 255}, clay{168, 110, 76, 255}, soot{44, 40, 40, 255}, fire{214, 74, 22, kEmber};
  const float y0 = level(f.u, f.v), hu = f.w * 0.5f, hv = f.d * 0.5f;
  auto P = [&](float u, float y, float v) {
    const Vec2 q = b.toWorld(f.u + u, f.v + v);
    return Vector3{q.x, y, q.y};
  };
  auto shade = [](Color c, float k) { return Color{(unsigned char)std::min(255.f, c.r * k), (unsigned char)std::min(255.f, c.g * k), (unsigned char)std::min(255.f, c.b * k), c.a}; };
  // a block around (u, v), a0 x b0 at the foot and a1 x b1 (half sizes) at the top
  auto block = [&](float u, float v, float a0, float b0, float a1, float b1, float ya, float yb, Rectangle t, Color c) {
    if (t.x == tWood.x && t.y == tWood.y) c = shade(c, 1.5f);  // the grain darkens it
    const Vector3 p[4] = {P(u - a0, ya, v + b0), P(u + a0, ya, v + b0), P(u + a0, ya, v - b0), P(u - a0, ya, v - b0)};
    const Vector3 q[4] = {P(u - a1, yb, v + b1), P(u + a1, yb, v + b1), P(u + a1, yb, v - b1), P(u - a1, yb, v - b1)};
    for (int i = 0; i < 4; ++i) m.quad(p[i], p[(i + 1) % 4], q[(i + 1) % 4], q[i], t, i & 1 ? shade(c, 0.86f) : c);
    m.quad(q[0], q[1], q[2], q[3], t, shade(c, 1.1f));
  };
  auto box = [&](float u, float v, float a, float c, float ya, float yb, Rectangle t, Color col) { block(u, v, a, c, a, c, ya, yb, t, col); };
  // a heap of loose stuff or a round thing: a few narrowing courses
  auto heap = [&](float u, float v, float a, float c, float ya, float h, Rectangle t, Color col) {
    static const float r[5] = {1.f, 0.86f, 0.64f, 0.36f, 0.12f}, y[5] = {0.f, 0.36f, 0.68f, 0.9f, 1.f};
    for (int i = 0; i < 4; ++i) block(u, v, a * r[i], c * r[i], a * r[i + 1], c * r[i + 1], ya + h * y[i], ya + h * y[i + 1], t, shade(col, 0.9f + 0.06f * (float)i));
  };
  const float sunk = y0 - 0.5f;  // on a slope the foot goes into the ground
  switch (f.type) {
    case FU_still:  // a copper pot over a fire, its arm going down into a barrel
      box(-hu * 0.35f, 0, hu * 0.55f, hv * 0.8f, y0, y0 + 0.4f, tStone, stone);
      box(-hu * 0.35f, hv * 0.72f, hu * 0.3f, hv * 0.1f, y0 + 0.06f, y0 + 0.3f, tFlat, fire);
      block(-hu * 0.35f, 0, hu * 0.42f, hv * 0.55f, hu * 0.5f, hv * 0.66f, y0 + 0.4f, y0 + 0.8f, tFlat, copper);
      block(-hu * 0.35f, 0, hu * 0.5f, hv * 0.66f, hu * 0.12f, hv * 0.16f, y0 + 0.8f, y0 + 1.25f, tFlat, copper);
      box(-hu * 0.35f, 0, hu * 0.1f, hv * 0.14f, y0 + 1.25f, y0 + 1.5f, tFlat, copper);
      box(hu * 0.15f, 0, hu * 0.52f, 0.05f, y0 + 1.4f, y0 + 1.5f, tFlat, copper);
      box(hu * 0.65f, 0, 0.05f, 0.05f, y0 + 0.7f, y0 + 1.42f, tFlat, copper);
      box(hu * 0.65f, 0, hu * 0.3f, hv * 0.4f, y0, y0 + 0.72f, tWood, pale);
      return true;
    case FU_vat:
      block(0, 0, hu * 0.82f, hv * 0.82f, hu * 0.94f, hv * 0.94f, y0, y0 + 0.92f, tWood, Color{204, 166, 124, 255});
      for (float h : {0.22f, 0.66f}) box(0, 0, hu * (0.86f + 0.12f * h), hv * (0.86f + 0.12f * h), y0 + h, y0 + h + 0.06f, tFlat, iron);
      box(0, 0, hu * 0.8f, hv * 0.8f, y0 + 0.92f, y0 + 0.93f, tFlat,
          b.spriteName == "vathouse" ? (b.structureId == "dyehouse" ? (int(f.u * 3.f) & 1 ? Color{64, 84, 140, 255} : Color{150, 52, 60, 255}) : b.structureId == "paper_mill" ? Color{222, 216, 200, 255} : Color{112, 82, 52, 255}) : (b.yard ? soot : Color{206, 160, 84, 255}));
      return true;
    case FU_oven: {
      box(0, 0, hu, hv, y0, y0 + 0.8f, tStone, Color{170, 150, 132, 255});
      heap(0, 0, hu, hv, y0 + 0.8f, 0.8f, tFlat, Color{176, 126, 96, 255});
      box(0, 0, 0.18f, 0.18f, y0 + 1.5f, y0 + 2.5f, tStone, Color{150, 142, 134, 255});  // flue
      const bool back = f.w > f.d;  // the mouth looks into the room, away from the wall it stands at
      const Room& r = b.rooms.empty() ? Room{} : b.rooms[f.room];
      const float s = back ? (f.v < (r.v0 + r.v1) * 0.5f ? 1.f : -1.f) : (f.u < (r.u0 + r.u1) * 0.5f ? 1.f : -1.f);
      if (back) box(0, s * (hv + 0.005f), 0.32f, 0.02f, y0 + 0.82f, y0 + 1.16f, tFlat, fire);
      else box(s * (hu + 0.005f), 0, 0.02f, 0.32f, y0 + 0.82f, y0 + 1.16f, tFlat, fire);
    } return true;
    case FU_loom:
      for (int i = 0; i < 4; ++i) box((i & 1 ? 1.f : -1.f) * (hu - 0.06f), (i & 2 ? 1.f : -1.f) * (hv - 0.06f), 0.06f, 0.06f, y0, y0 + (i & 2 ? 0.9f : 1.7f), tFlat, oak);
      box(0, -hv + 0.06f, hu, 0.06f, y0 + 1.62f, y0 + 1.74f, tFlat, oak);
      box(0, hv - 0.08f, hu - 0.05f, 0.09f, y0 + 0.72f, y0 + 0.9f, tFlat, pale);
      m.quad(P(-hu + 0.15f, y0 + 0.86f, hv - 0.1f), P(hu - 0.15f, y0 + 0.86f, hv - 0.1f), P(hu - 0.15f, y0 + 1.62f, -hv + 0.1f), P(-hu + 0.15f, y0 + 1.62f, -hv + 0.1f), tFlat, Color{228, 218, 196, 255});
      box(0, 0, hu, 0.05f, y0 + 1.2f, y0 + 1.34f, tFlat, dark);
      return true;
    case FU_press: {  // two posts with a beam across, a screw with its bar, and the bed with a sheet on it
      const float bu = f.w > f.d ? hu : hv;
      auto at = [&](float along, float aside, float ha, float hs, float lo, float hi, Color c) { f.w > f.d ? box(along, aside, ha, hs, lo, hi, tFlat, c) : box(aside, along, hs, ha, lo, hi, tFlat, c); };
      for (float s : {-1.f, 1.f}) at(s * (bu - 0.08f), 0, 0.08f, 0.1f, y0, y0 + 1.9f, oak);
      at(0, 0, bu, 0.12f, y0 + 1.72f, y0 + 1.94f, oak);
      at(0, 0, bu - 0.16f, 0.1f, y0 + 1.3f, y0 + 1.42f, oak);
      at(0, 0, 0.05f, 0.05f, y0 + 1.f, y0 + 1.72f, dark);
      at(0.16f, 0.1f, 0.24f, 0.02f, y0 + 1.17f, y0 + 1.21f, dark);
      at(0, 0, bu - 0.24f, 0.24f, y0 + 0.92f, y0 + 1.f, pale);
      at(0, 0, bu - 0.16f, (f.w > f.d ? hv : hu) - 0.04f, y0 + 0.72f, y0 + 0.82f, oak);
      at(0, 0, bu - 0.28f, 0.2f, y0 + 0.82f, y0 + 0.83f, Color{236, 228, 206, 255});
      for (float s : {-1.f, 1.f}) at(0, s * ((f.w > f.d ? hv : hu) - 0.12f), 0.07f, 0.06f, y0, y0 + 0.72f, oak);
    } return true;
    case FU_manger:
      for (int s = -1; s <= 1; s += 2) box((float)s * (hu - 0.1f), 0, 0.06f, hv * 0.8f, y0, y0 + 0.8f, tFlat, oak);
      block(0, 0, hu, hv * 0.5f, hu, hv * 0.95f, y0 + 0.35f, y0 + 0.8f, tWood, oak);
      heap(0, 0, hu * 0.9f, hv * 0.8f, y0 + 0.78f, 0.34f, tFlat, Color{206, 178, 92, 255});
      return true;
    case FU_vault: {  // stone, with iron over it, and a grating before three shelves
      if (b.rooms.empty()) return true;
      const VaultFrame q = vaultFrame(f, b.rooms[f.room]);
      auto part = [&](float a0, float a1, float i0, float i1, float ya, float yb, Rectangle t, Color c) {
        const Vec2 p = q.at(a0, i0), z = q.at(a1, i1);
        box((p.x + z.x) * 0.5f - f.u, (p.y + z.y) * 0.5f - f.v, std::fabs(z.x - p.x) * 0.5f, std::fabs(z.y - p.y) * 0.5f, y0 + ya, y0 + yb, t, c);
      };
      const float L = q.half, D = q.deep, wall = 0.13f;
      const Color stone{150, 144, 138, 255}, steel{72, 74, 82, 255};
      part(-L, L, 0.f, 0.08f, 0.f, kVaultTop, tStone, stone);
      for (float s : {-1.f, 1.f}) part(s < 0 ? -L : L - wall, s < 0 ? -L + wall : L, 0.08f, D, 0.f, kVaultTop, tFlat, stone);
      part(-L, L, 0.f, D, kVaultTop, kVaultTop + 0.14f, tFlat, stone);
      part(-L + wall, L - wall, 0.08f, D - 0.04f, 0.f, kVaultShelf[0], tFlat, stone);
      for (int k = 1; k < 3; ++k) part(-L + wall, L - wall, 0.08f, D - 0.10f, kVaultShelf[k] - 0.05f, kVaultShelf[k], tFlat, oak);
      for (float h : {0.02f, 0.92f, kVaultTop - 0.09f}) part(-L + wall, L - wall, D - 0.035f, D, h, h + 0.05f, tFlat, steel);
      const int n = 9;
      for (int k = 1; k < n; ++k) {
        const float a = (-1.f + 2.f * (float)k / (float)n) * (L - wall);
        part(a - 0.012f, a + 0.012f, D - 0.03f, D - 0.006f, 0.05f, kVaultTop, tFlat, steel);
      }
      part(-0.07f, 0.07f, D, D + 0.03f, 0.88f, 1.02f, tFlat, Color{96, 92, 88, 255});  // the lock
    } return true;
    case FU_adit:  // a mound with a timbered way in
      block(0, -hv * 0.1f, hu, hv * 0.9f, hu * 0.62f, hv * 0.5f, sunk, y0 + 3.2f, tStone, Color{134, 122, 104, 255});
      heap(0, -hv * 0.1f, hu * 0.62f, hv * 0.5f, y0 + 3.2f, 0.8f, tFlat, Color{110, 112, 72, 255});
      box(0, hv * 0.55f, 1.f, 0.5f, y0, y0 + 2.2f, tFlat, Color{18, 16, 16, 255});
      for (int s = -1; s <= 1; s += 2) box((float)s * 1.1f, hv * 0.72f, 0.14f, 0.5f, sunk, y0 + 2.3f, tWood, dark);
      box(0, hv * 0.72f, 1.5f, 0.5f, y0 + 2.2f, y0 + 2.5f, tWood, dark);
      return true;
    case FU_rockface:
      for (int k = 0; k < 7; ++k) {
        const float w = hu / 7.f, u = -hu + w * (2.f * (float)k + 1.f), h = 2.6f + 1.6f * hashFloat(b.id, k, 611), front = hv * (0.35f + 0.6f * hashFloat(b.id, k, 612));
        const float c = 0.88f + 0.2f * hashFloat(b.id, k, 613);
        box(u, (front - hv) * 0.5f, w * 1.02f, (front + hv) * 0.5f, sunk, y0 + h, tStone, shade(Color{190, 182, 166, 255}, c));
        box(u, (front - hv) * 0.5f + 0.2f, w * 0.9f, (front + hv) * 0.5f + 0.2f, sunk, y0 + h * 0.4f, tStone, shade(Color{202, 194, 178, 255}, c));
      }
      return true;
    case FU_spoil: heap(0, 0, hu, hv, y0 - 0.2f, 0.7f + 0.2f * std::min(f.w, f.d), b.spriteName == "clay_pit" || b.spriteName == "kiln_yard" ? tFlat : tStone, b.spriteName == "clay_pit" || b.spriteName == "kiln_yard" ? clay : (b.spriteName == "quarry" ? Color{168, 162, 150, 255} : Color{104, 92, 82, 255})); return true;
    case FU_cart:
      box(0, 0, hu * 0.72f, hv * 0.72f, y0 + 0.6f, y0 + 0.7f, tWood, oak);
      for (int s = -1; s <= 1; s += 2) {
        box((float)s * hu * 0.7f, 0, 0.04f, hv * 0.72f, y0 + 0.7f, y0 + 1.05f, tWood, oak);
        for (float t : {0.f, PI * 0.25f}) {  // a wheel: two crossed squares
          const float r = 0.46f, u = (float)s * (hu * 0.72f + 0.1f);
          Vector3 q[4];
          for (int i = 0; i < 4; ++i) q[i] = P(u, y0 + r + r * std::sin(t + PI * 0.5f * (float)i), r * std::cos(t + PI * 0.5f * (float)i));
          m.quad(q[0], q[1], q[2], q[3], tWood, dark), m.quad(q[3], q[2], q[1], q[0], tWood, dark);
        }
        box((float)s * hu * 0.45f, hv * 1.05f, 0.04f, hv * 0.4f, y0 + 0.62f, y0 + 0.7f, tFlat, dark);  // shafts
      }
      heap(0, 0, hu * 0.6f, hv * 0.62f, y0 + 0.7f, 0.6f, tFlat, b.spriteName == "clay_pit" ? clay : Color{140, 134, 126, 255});
      return true;
    case FU_blocks:
      for (int k = 0; k < 5; ++k) {
        const bool up = k > 2;
        const float w = hu / 3.f, u = up ? ((float)k - 3.5f) * 2.f * w : ((float)k - 1.f) * 2.f * w, y = up ? y0 + 0.5f : sunk;
        box(u, 0, w * 0.94f, hv * (0.86f + 0.12f * hashFloat(b.id, k, 614)), y, y0 + (up ? 0.98f : 0.5f), tStone, b.spriteName == "kiln_yard" ? brick : Color{206, 200, 186, 255});
      }
      return true;
    case FU_timber: {
      const bool along = f.w > f.d;
      const float half = along ? hv : hu, len = along ? hu : hv, r = half / 3.f;
      for (int k = 0; k < 6; ++k) {
        const int row = k < 3 ? 0 : (k < 5 ? 1 : 2);
        const float at = row == 0 ? ((float)k - 1.f) * 2.f * r : (row == 1 ? ((float)k - 3.5f) * 2.f * r : 0.f), y = y0 + (float)row * r * 1.8f, l = len * (0.9f + 0.1f * hashFloat(b.id, k, 615));
        const Color c = shade(Color{150, 116, 80, 255}, 0.9f + 0.2f * hashFloat(b.id, k, 616));
        if (along) box(0, at, l, r * 0.92f, row ? y : sunk, y + r * 1.8f, tWood, c);
        else box(at, 0, r * 0.92f, l, row ? y : sunk, y + r * 1.8f, tWood, c);
      }
    } return true;
    case FU_clamp:  // a stack of wood under turf, smouldering
      heap(0, 0, hu, hv, y0 - 0.2f, 0.62f * f.w, tFlat, Color{74, 64, 52, 255});
      box(0, 0, 0.22f, 0.22f, y0 + 0.62f * f.w - 0.5f, y0 + 0.62f * f.w - 0.1f, tFlat, soot);
      return true;
    case FU_kiln:
      block(0, 0, hu, hv, hu * 0.86f, hv * 0.86f, sunk, y0 + 2.f, tStone, brick);
      block(0, 0, hu * 0.86f, hv * 0.86f, hu * 0.3f, hv * 0.3f, y0 + 2.f, y0 + 4.2f, tStone, shade(brick, 0.9f));
      box(0, 0, hu * 0.24f, hv * 0.24f, y0 + 4.2f, y0 + 4.24f, tFlat, soot);
      box(0, hv * 0.97f, 0.5f, 0.06f, y0 + 0.1f, y0 + 1.1f, tFlat, soot);
      box(0, hv * 0.98f, 0.34f, 0.07f, y0 + 0.12f, y0 + 0.55f, tFlat, fire);
      return true;
    case FU_scaffold: {  // the walls of a house going up, with poles and boards about them
      const float a = hu - 1.f, c = hv - 0.8f;
      const float up = b.progress;  // the walls rise course by course
      const float hs[4] = {0.5f + 3.1f * up, 0.35f + 2.4f * up, 0.4f + 2.9f * up, 0.3f + 1.7f * up};
      box(0, -c, a, 0.22f, sunk, y0 + hs[0], tStone, stone), box(a, 0, 0.22f, c, sunk, y0 + hs[1], tStone, stone);
      box(-a, 0, 0.22f, c, sunk, y0 + hs[2], tStone, stone), box(-a * 0.6f, c, a * 0.4f, 0.22f, sunk, y0 + hs[3], tStone, stone), box(a * 0.65f, c, a * 0.35f, 0.22f, sunk, y0 + hs[3], tStone, stone);
      for (int i = 0; i <= 4; ++i)
        for (int s = -1; s <= 1; s += 2) box(-hu + 0.15f + (f.w - 0.3f) * (float)i / 4.f, (float)s * (hv - 0.15f), 0.07f, 0.07f, sunk, y0 + (s < 0 ? 4.6f : 3.4f), tFlat, pale);
      for (int s = -1; s <= 1; s += 2) {
        box(0, (float)s * (hv - 0.38f), hu, 0.32f, y0 + 2.05f, y0 + 2.13f, tWood, pale);
        box(0, (float)s * (hv - 0.15f), hu, 0.05f, y0 + 2.9f, y0 + 3.f, tFlat, pale);
      }
      box(-hu * 0.3f, hv - 0.1f, 0.05f, 0.04f, y0, y0 + 2.7f, tFlat, oak), box(-hu * 0.3f + 0.5f, hv - 0.1f, 0.05f, 0.04f, y0, y0 + 2.7f, tFlat, oak);  // ladder
      for (int k = 1; k < 8; ++k) box(-hu * 0.3f + 0.25f, hv - 0.1f, 0.25f, 0.03f, y0 + 0.32f * (float)k, y0 + 0.32f * (float)k + 0.05f, tFlat, oak);
    } return true;
    case FU_hull: {  // a boat on the stocks, planked up one half of the way
      const float y = y0 + 0.5f;
      box(0, 0, 0.12f, hv * 0.96f, y, y + 0.25f, tWood, dark);
      for (float v : {-0.6f, 0.f, 0.6f}) box(0, v * hv, hu * 0.6f, 0.15f, sunk, y, tWood, oak);
      auto half = [&](float t) { return hu * std::pow(std::max(0.f, 1.f - t * t), 0.6f); };
      const int n = 10;
      for (int k = 0; k <= n; ++k) {
        const float t = -0.94f + 1.88f * (float)k / (float)n, a = half(t) + 0.06f, v = t * hv;
        for (int s = -1; s <= 1; s += 2) {
          const float S = (float)s;
          for (int e = -1; e <= 1; e += 2) {
            const float vv = v + 0.05f * (float)e;
            const Vector3 q[4] = {P(S * 0.1f, y + 0.2f, vv), P(S * a * 0.8f, y + 0.55f, vv), P(S * a * 0.7f, y + 0.68f, vv), P(S * 0.1f, y + 0.34f, vv)};
            if (e * s > 0) m.quad(q[0], q[1], q[2], q[3], tWood, pale); else m.quad(q[1], q[0], q[3], q[2], tWood, pale);
          }
          box(S * a * 0.9f, v, 0.06f, 0.06f, y + 0.5f, y + 1.75f, tWood, pale);
          if (k == n) continue;
          const float t2 = t + 1.88f / (float)n, a2 = half(t2) + 0.06f;
          for (int p = 0; p < (s > 0 ? 3 : 2); ++p) {  // strakes
            const float ya = y + 0.45f + 0.4f * (float)p, yb = ya + 0.38f, o = 0.94f + 0.05f * (float)p;
            const Vector3 q[4] = {P(S * a * o, ya, v), P(S * a2 * o, ya, t2 * hv), P(S * a2 * (o + 0.05f), yb, t2 * hv), P(S * a * (o + 0.05f), yb, v)};
            m.quad(q[0], q[1], q[2], q[3], tWood, oak), m.quad(q[1], q[0], q[3], q[2], tWood, shade(oak, 0.8f));
          }
        }
      }
      for (int s = -1; s <= 1; s += 2) box(0, (float)s * hv * 0.97f, 0.1f, 0.12f, y, y + 2.f, tWood, dark);  // stem and stern
    } return true;
    case FU_tenter: {  // cloth stretched to dry
      static const Color kCloth[4] = {{226, 214, 190, 255}, {150, 62, 60, 255}, {78, 100, 146, 255}, {150, 146, 74, 255}};
      const int n = std::max(1, (int)(f.w / 3.f));
      const float step = f.w / (float)n;
      for (int k = 0; k <= n; ++k) {
        const float u = -hu + step * (float)k, g = level(f.u + u, f.v);
        box(u, 0, 0.06f, 0.06f, g - 0.4f, g + 1.75f, tFlat, oak);
        if (k == n) break;
        const float g2 = level(f.u + u + step, f.v);
        const Color c = kCloth[(int)(4.f * hashFloat(b.id, (int)(f.v * 10.f) + k / 2, 617)) & 3];
        const Vector3 q[4] = {P(u, g + 0.45f, 0), P(u + step, g2 + 0.45f, 0), P(u + step, g2 + 1.65f, 0), P(u, g + 1.65f, 0)};
        m.quad(q[0], q[1], q[2], q[3], tFlat, c), m.quad(q[1], q[0], q[3], q[2], tFlat, shade(c, 0.88f));
      }
    } return true;
    case FU_dummy:
      box(0, 0, 0.08f, 0.08f, sunk, y0 + 1.9f, tWood, dark);
      box(0, 0, hu, 0.06f, y0 + 1.3f, y0 + 1.42f, tWood, dark);
      block(0, 0, 0.2f, 0.16f, 0.27f, 0.2f, y0 + 0.75f, y0 + 1.5f, tFlat, Color{204, 176, 104, 255});
      box(0, 0, 0.15f, 0.15f, y0 + 1.55f, y0 + 1.86f, tFlat, Color{214, 190, 126, 255});
      return true;
    case FU_fence: {
      const bool along = f.w > f.d;
      const float len = along ? f.w : f.d;
      const int n = std::max(1, (int)std::lround(len / 2.f));
      for (int k = 0; k <= n; ++k) {
        const float s = -len * 0.5f + len * (float)k / (float)n, s2 = s + len / (float)n;
        const float u = along ? s : 0.f, v = along ? 0.f : s, u2 = along ? s2 : 0.f, v2 = along ? 0.f : s2;
        const float g = level(f.u + u, f.v + v), g2 = level(f.u + u2, f.v + v2);
        box(u, v, 0.08f, 0.08f, g - 0.4f, g + 1.25f, tWood, oak);
        for (int r = 0; r < 2 && k < n; ++r) {
          const float h = 0.5f + 0.5f * (float)r;
          const Vector3 q[4] = {P(u, g + h, v), P(u2, g2 + h, v2), P(u2, g2 + h + 0.13f, v2), P(u, g + h + 0.13f, v)};
          m.quad(q[0], q[1], q[2], q[3], tWood, pale), m.quad(q[1], q[0], q[3], q[2], tWood, pale);
        }
      }
    } return true;
    case FU_pans:  // brine drying in a shallow bed
      box(0, 0, hu, hv, sunk, y0 + 0.24f, tFlat, Color{150, 128, 98, 255});
      box(0, 0, hu - 0.2f, hv - 0.2f, y0 + 0.24f, y0 + 0.26f, tWater, Color{216, 226, 226, 255});
      heap(hu * 0.45f, hv * 0.4f, 0.45f, 0.45f, y0 + 0.24f, 0.45f, tFlat, Color{244, 242, 236, 255});
      return true;
    case FU_ropewalk:
      for (int k = 0; k <= 5; ++k) {
        const float u = -hu + f.w * (float)k / 5.f, g = level(f.u + u, f.v);
        box(u, 0, 0.07f, 0.07f, g - 0.4f, g + (k % 5 ? 1.f : 1.5f), tFlat, oak);
        box(u, 0, 0.06f, hv, g + 0.88f, g + 0.98f, tFlat, oak);
        if (k == 5) break;
        const float u2 = u + f.w / 5.f, g2 = level(f.u + u2, f.v);
        for (float v : {-0.3f, 0.f, 0.3f}) {
          const Vector3 q[4] = {P(u, g + 0.98f, v - 0.03f), P(u2, g2 + 0.98f, v - 0.03f), P(u2, g2 + 1.04f, v + 0.03f), P(u, g + 1.04f, v + 0.03f)};
          m.quad(q[0], q[1], q[2], q[3], tFlat, Color{206, 178, 126, 255}), m.quad(q[1], q[0], q[3], q[2], tFlat, Color{206, 178, 126, 255});
        }
      }
      block(-hu + 0.1f, 0, 0.08f, 0.5f, 0.08f, 0.5f, y0 + 0.6f, y0 + 1.6f, tWood, dark);
      return true;
    case FU_claypit:  // a wet pit within a bank
      for (int s = -1; s <= 1; s += 2) block(0, (float)s * (hv - 0.5f), hu, 0.5f, hu - 0.3f, 0.2f, sunk, y0 + 0.6f, tFlat, clay), block((float)s * (hu - 0.5f), 0, 0.5f, hv, 0.2f, hv - 0.3f, sunk, y0 + 0.6f, tFlat, clay);
      box(0, 0, hu - 0.4f, hv - 0.4f, sunk, y0 + 0.12f, tFlat, shade(clay, 0.75f));
      box(hu * 0.2f, 0, hu * 0.4f, hv * 0.4f, y0 + 0.12f, y0 + 0.14f, tWater, Color{170, 150, 120, 255});
      return true;
    case FU_barrel: case FU_sack:
      if (!b.yard) return false;
      if (f.type == FU_barrel) box(0, 0, hu * 0.9f, hv * 0.9f, sunk, y0 + 0.85f, tWood, pale);
      else block(0, 0, hu * 0.9f, hv * 0.9f, hu * 0.5f, hv * 0.5f, sunk, y0 + 0.65f, tFlat, Color{214, 198, 160, 255});
      return true;
    case FU_workbench:
      if (!b.yard) return false;
      for (int i = 0; i < 4; ++i) box((i & 1 ? 1.f : -1.f) * (hu - 0.1f), (i & 2 ? 1.f : -1.f) * (hv - 0.1f), 0.05f, 0.05f, sunk, y0 + 0.8f, tFlat, oak);
      box(0, 0, hu, hv, y0 + 0.8f, y0 + 0.92f, tWood, pale);
      return true;
    default: return false;
  }
}

void addBuilding(MB& wm, MB& rm, const World& w, const Building& b, float ground, int sign) {
  const SpriteAtlas* A = wm.atlas;
  BSpec sp = specFor(b.spriteName);
  const std::string& id = b.structureId;
  const float fx = std::cos(b.rot), fz = std::sin(b.rot);
  const float px = -fz, pz = fx;
  const float hw = b.w * 0.5f, hd = b.d * 0.5f;
  const float y0 = ground;
  const Rectangle tSide = A->tileUv(sp.side), tFront = A->tileUv(sp.front);
  const Rectangle tWood = A->tileUv("wood_plain"), tStone = A->tileUv("stone_plain"), tWater = A->tileUv("water"), tFlat = A->tileUv("flat");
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

  if (b.yard) {  // no house at all: only what the trade has put there
    for (const Furniture& f : b.furniture) addGear(wm, b, f, [&](float u, float v) {
        const Vec2 q = b.toWorld(u, v);
        return w.surfaceAt(q.x, q.y);
      });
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
    if (const float out = w.pierLength(b); out > 0) {  // the pier, to where the spice ship lies
      for (float v = hd; v < hd + out; v += 6.f) {
        const float end = std::min(v + 6.f, hd + out);
        boxSides(-1.6f, 1.6f, v, end, y - 0.30f, y, tWood, white);
        boxTop(-1.6f, 1.6f, v, end, y, tWood, white);
        for (float u : {-1.55f, 1.55f}) boxSides(u - 0.16f, u + 0.16f, end - 0.45f, end - 0.13f, -3.f, y + 0.8f, tWood, white);
      }
      boxSides(-6.f, 6.f, hd + out - 2.4f, hd + out, y - 0.30f, y, tWood, white);  // the head
      boxTop(-6.f, 6.f, hd + out - 2.4f, hd + out, y, tWood, white);
      for (float u : {-5.8f, 5.8f}) boxSides(u - 0.2f, u + 0.2f, hd + out - 0.4f, hd + out, -3.f, y + 0.9f, tWood, white);
    }
    return;
  }
  if (id == "ship" || b.spriteName == "ship") return;  // only her berth: she comes and goes, see App::drawFishing
  if (b.spriteName.rfind("stall", 0) == 0) {
    Color aw = b.spriteName == "stall_gold" ? Color{206, 166, 70, 255} : (b.spriteName == "stall_green" ? Color{86, 130, 92, 255} : Color{170, 70, 60, 255});
    for (int i = 0; i < 4; ++i) {
      float u = (i & 1 ? 1.f : -1.f) * (hw - 0.2f), v = (i & 2 ? 1.f : -1.f) * (hd - 0.2f);
      boxSides(u - 0.13f, u + 0.13f, v - 0.13f, v + 0.13f, y0, y0 + 2.5f, tWood, white);
    }
    boxSides(-hw, hw, -hd, -hd + 0.7f, y0, y0 + 0.95f, tWood, white);   // counter
    rm.quad(P(-hw - 0.45f, y0 + 2.55f, hd + 0.55f), P(hw + 0.45f, y0 + 2.55f, hd + 0.55f), P(hw + 0.45f, y0 + 3.25f, -hd - 0.3f), P(-hw - 0.45f, y0 + 3.25f, -hd - 0.3f), {0, 0, 1, 1}, aw, 3.f, 1.5f);
    // a board painted in the colour of the goods sold
    static const Color kResCol[12] = {{226, 196, 110, 255}, {110, 160, 80, 255}, {150, 170, 190, 255}, {196, 96, 90, 255}, {150, 120, 90, 255},
                                      {110, 110, 120, 255}, {176, 140, 96, 255}, {120, 150, 180, 255}, {140, 110, 180, 255}, {90, 100, 96, 255},
                                      {120, 160, 130, 255}, {200, 150, 90, 255}};
    const Color rc = kResCol[(b.stallRes >= 0 ? b.stallRes : 0) % 12];
    boxSides(-hw + 0.08f, hw - 0.08f, -hd + 0.06f, -hd + 0.34f, y0 + 0.95f, y0 + 1.05f, tFlat, Color{186, 148, 104, 255});  // a step for the back row; the wares are in addThings
    boxTop(-hw + 0.08f, hw - 0.08f, -hd + 0.06f, -hd + 0.34f, y0 + 1.05f, tFlat, Color{186, 148, 104, 255});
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
  const bool open = !b.rooms.empty();
  const float yF = open ? b.floorY - 0.02f : y0;  // the walls stand on a stone footing level with the floor
  const float topY = open ? wallTop(b) : yF + b.h * sp.tall;  // the walls are as high as the floors inside
  const bool isForge = b.spriteName == "forge" || b.spriteName == "grand_forge" || b.spriteName == "engine_house";
  const bool isOpenShop = b.spriteName == "workshop" || b.spriteName == "sawmill";  // timber yard workshops stand open-fronted
  const bool isStore = b.spriteName == "granary";
  // The upper floors of the better houses jut out over the street.
  const bool house = b.kind == BK_home;
  const float jetty = open && house && b.spriteName != "house_small" ? 0.45f : 0.f;
  const float hdF = hd + jetty;
  auto tagFloor = [&](int floor) { wm.tag = Lamps::buildingTag(b.id, floor); };
  const Rectangle tPlain{tSide.x, tSide.y + tSide.height * 0.60f, tSide.width * 0.2f, tSide.height * 0.36f};  // a piece without windows
  if (open) {
    boxSides(-hw, hw, -hd, hd, b.baseY, yF, tStone, Color{150, 146, 140, 255});
    const float dw = doorHalf(b), dTop = yF + 2.15f, yM = floorLevel(b, 1) - 0.13f;
    auto part = [&](float u0, float u1, float s0, float s1, float ya, float yb, float t0, float t1, float v) {
      const Rectangle t{tFront.x + tFront.width * s0, tFront.y + tFront.height * t0, tFront.width * (s1 - s0), tFront.height * (t1 - t0)};
      wm.quad(P(u0, ya, v), P(u1, ya, v), P(u1, yb, v), P(u0, yb, v), t, white);
    };
    part(-hw, -dw, 0.f, 0.34f, yF, yM, 0.56f, 1.f, hd);
    part(dw, hw, 0.69f, 1.f, yF, yM, 0.56f, 1.f, hd);
    wm.quad(P(-dw, dTop, hd), P(dw, dTop, hd), P(dw, yM, hd), P(-dw, yM, hd), tWood, Color{170, 150, 130, 255});
    tagFloor(1);
    part(-hw, hw, 0.f, 1.f, yM, topY, 0.f, 0.56f, hdF);
    if (jetty > 0.f) {
      wm.quad(P(-hw, yM, hd), P(hw, yM, hd), P(hw, yM, hdF), P(-hw, yM, hdF), tWood, Color{120, 96, 74, 255});
      for (int side = -1; side <= 1; side += 2) wm.quad(P(side * hw, yM, hd), P(side * hw, yM, hdF), P(side * hw, topY, hdF), P(side * hw, topY, hd), tPlain, white);
      tagFloor(0);
      for (float bu = -hw + 0.3f; bu < hw; bu += 1.1f) boxSides(bu - 0.09f, bu + 0.09f, hd, hdF + 0.06f, yM - 0.2f, yM, tWood, Color{120, 96, 74, 255});
    }
    tagFloor(0);
    // door frame and step
    for (int side = -1; side <= 1; side += 2) boxSides(side * (dw + 0.08f) - 0.08f, side * (dw + 0.08f) + 0.08f, hd - 0.05f, hd + 0.07f, yF, dTop + 0.14f, tWood, Color{110, 84, 62, 255});
    boxSides(-dw - 0.16f, dw + 0.16f, hd - 0.05f, hd + 0.07f, dTop, dTop + 0.16f, tWood, Color{110, 84, 62, 255});
    boxSides(-dw - 0.2f, dw + 0.2f, hd, hd + 0.55f, b.baseY, yF - 0.12f, tStone, white);
    boxTop(-dw - 0.2f, dw + 0.2f, hd, hd + 0.55f, yF - 0.12f, tStone, white);
  } else {
    wm.quad(P(-hw, yF, hd), P(hw, yF, hd), P(hw, topY, hd), P(-hw, topY, hd), tFront, white);
  }
  // the other three walls; the windows of the tile are in its upper half
  const float yS = open ? floorLevel(b, 1) - 0.13f : yF;
  for (int up = open ? 0 : 1; up < 2; ++up) {
    const float ya = up ? yS : yF, yb = up ? topY : yS;
    const Rectangle t = !open ? tSide : Rectangle{tSide.x, up ? tSide.y : tSide.y + tSide.height * 0.56f, tSide.width, tSide.height * (up ? 0.56f : 0.44f)};
    if (open) tagFloor(up);
    wm.quad(P(hw, ya, -hd), P(-hw, ya, -hd), P(-hw, yb, -hd), P(hw, yb, -hd), t, white);
    wm.quad(P(-hw, ya, -hd), P(-hw, ya, hd), P(-hw, yb, hd), P(-hw, yb, -hd), t, white);
    wm.quad(P(hw, ya, hd), P(hw, ya, -hd), P(hw, yb, -hd), P(hw, yb, hd), t, white);
  }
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
  if (b.spriteName == "brewhouse" || b.spriteName == "bakehouse") {
    const float cu = hw * 0.6f, cv = -hd * 0.45f, cTop = topY + rhG + 1.6f;  // a tall flue
    boxSides(cu - 0.55f, cu + 0.55f, cv - 0.55f, cv + 0.55f, topY - 0.5f, cTop, tStone, Color{158, 112, 92, 255});
    boxSides(cu - 0.68f, cu + 0.68f, cv - 0.68f, cv + 0.68f, cTop, cTop + 0.35f, tStone, Color{96, 84, 78, 255});
    boxTop(cu - 0.68f, cu + 0.68f, cv - 0.68f, cv + 0.68f, cTop + 0.35f, tFlat, Color{40, 36, 34, 255});
  }
  if (b.spriteName == "brewhouse" || b.structureId == "cooperage" || b.structureId == "warehouse") {
    for (int k = 0; k < 5; ++k) {  // barrels by the wall, two on top
      const bool up = k > 2;
      const float bu = -hw + 0.75f + (up ? 0.42f + 0.84f * (float)(k - 3) : 0.84f * (float)k), ya = up ? y0 + 1.2f : gy, yb = up ? y0 + 2.f : y0 + 1.2f;
      boxSides(bu - 0.38f, bu + 0.38f, hd + 0.05f, hd + 0.8f, ya, yb, tWood, Color{188, 148, 104, 255});
      boxTop(bu - 0.38f, bu + 0.38f, hd + 0.05f, hd + 0.8f, yb, tWood, Color{204, 166, 122, 255});
      boxSides(bu - 0.4f, bu + 0.4f, hd + 0.04f, hd + 0.82f, yb - 0.28f, yb - 0.2f, tFlat, Color{84, 84, 90, 255});
    }
  }
  if (b.spriteName == "vathouse") {  // hides, cloth or paper on a rail
    for (int side = -1; side <= 1; side += 2) boxSides(hw * 0.62f + side * 1.3f - 0.06f, hw * 0.62f + side * 1.3f + 0.06f, hd + 0.5f, hd + 0.62f, gy, y0 + 2.3f, tWood, Color{120, 92, 66, 255});
    boxSides(hw * 0.62f - 1.4f, hw * 0.62f + 1.4f, hd + 0.52f, hd + 0.6f, y0 + 2.2f, y0 + 2.3f, tWood, Color{120, 92, 66, 255});
    static const Color kDyed[3] = {{150, 52, 60, 255}, {64, 84, 140, 255}, {176, 150, 70, 255}}, kHide[3] = {{150, 106, 70, 255}, {176, 136, 96, 255}, {126, 86, 58, 255}};
    for (int k = 0; k < 3; ++k) {
      const float u = hw * 0.62f - 0.85f + 0.85f * (float)k;
      boxSides(u - 0.36f, u + 0.36f, hd + 0.54f, hd + 0.58f, y0 + 1.f, y0 + 2.24f, tFlat, id == "dyehouse" ? kDyed[k] : (id == "fulling_mill" ? Color{226, 216, 194, 255} : id == "paper_mill" ? Color{240, 236, 222, 255} : kHide[k]));
    }
  }
  if (b.spriteName == "stables") {  // hay, and a rail to tie a horse to
    boxSides(-hw + 0.3f, -hw + 1.9f, hd + 0.05f, hd + 0.95f, gy, y0 + 1.25f, tFlat, Color{206, 178, 92, 255});
    boxTop(-hw + 0.3f, -hw + 1.9f, hd + 0.05f, hd + 0.95f, y0 + 1.25f, tFlat, Color{220, 194, 110, 255});
    for (int side = -1; side <= 1; side += 2) boxSides(hw * 0.62f + side * 1.2f - 0.07f, hw * 0.62f + side * 1.2f + 0.07f, hd + 0.7f, hd + 0.84f, gy, y0 + 1.45f, tWood, Color{120, 92, 66, 255});
    boxSides(hw * 0.62f - 1.3f, hw * 0.62f + 1.3f, hd + 0.72f, hd + 0.82f, y0 + 1.25f, y0 + 1.37f, tWood, Color{150, 116, 82, 255});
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
  if (b.livery) {
    // a noble house: turrets on the front corners, its colours beside the door and on the roof
    const Color col{(unsigned char)(b.livery >> 16), (unsigned char)(b.livery >> 8), (unsigned char)b.livery, 255}, gold{206, 170, 92, 255};
    const float foot = open ? floorLevel(b, 1) - 0.5f : yF + 3.f, top = topY + 2.4f, r = 1.05f;
    for (int side = -1; side <= 1; side += 2) {
      const float u = side * (hw - 0.75f), v = hd + 0.55f;
      boxSides(u - r * 0.55f, u + r * 0.55f, hd - 0.02f, v + r * 0.4f, foot - 0.7f, foot, tStone, Color{170, 164, 156, 255});
      boxSides(u - r, u + r, hd - 0.02f, v + r, foot, top, tStone, white);
      wm.quad(P(u - r, foot, hd), P(u + r, foot, hd), P(u + r, foot, v + r), P(u - r, foot, v + r), tStone, Color{120, 116, 110, 255});  // from below
      boxSides(u - 0.14f, u + 0.14f, v + r, v + r + 0.03f, topY - 0.6f, topY + 0.6f, tFlat, Color{40, 38, 42, 255});              // arrow slit
      const float e = r + 0.25f;
      const Vector3 apex = P(u, top + 2.7f, v), c0 = P(u - e, top, v + e), c1 = P(u + e, top, v + e), c2 = P(u + e, top, v - e), c3 = P(u - e, top, v - e);
      rm.quad(c0, c1, apex, apex, {0, 0, 1, 1}, sp.roof, 1.f, 1.2f), rm.quad(c1, c2, apex, apex, {0, 0, 1, 1}, sp.roof, 1.f, 1.2f);
      rm.quad(c2, c3, apex, apex, {0, 0, 1, 1}, sp.roof, 1.f, 1.2f), rm.quad(c3, c0, apex, apex, {0, 0, 1, 1}, sp.roof, 1.f, 1.2f);
      const float bu = side * (doorHalf(b) + 1.35f + (hw - 4.f) * 0.12f), hang = topY - 0.5f, low = yF + 1.9f;
      boxSides(bu - 0.62f, bu + 0.62f, hd + 0.05f, hd + 0.11f, low, hang, tFlat, col);
      boxSides(bu - 0.62f, bu + 0.62f, hd + 0.04f, hd + 0.13f, low, low + 0.14f, tFlat, gold);
      boxSides(bu - 0.22f, bu + 0.22f, hd + 0.04f, hd + 0.13f, (low + hang) * 0.5f, (low + hang) * 0.5f + 0.44f, tFlat, gold);
      boxSides(bu - 0.72f, bu + 0.72f, hd, hd + 0.14f, hang, hang + 0.1f, tWood, Color{110, 84, 62, 255});
    }
    const float ridge = topY + std::min(hw, hd) * 1.1f * sp.roofH + 1.2f;
    boxSides(-0.06f, 0.06f, -0.06f, 0.06f, ridge - 0.2f, ridge + 4.2f, tWood, Color{120, 92, 66, 255});
    for (int back = 0; back < 2; ++back) {
      const Vector3 q[4] = {P(0.06f, ridge + 2.7f, 0.f), P(2.3f, ridge + 2.9f, 0.25f), P(2.3f, ridge + 4.f, 0.25f), P(0.06f, ridge + 4.1f, 0.f)};
      if (back) wm.quad(q[1], q[0], q[3], q[2], tFlat, col);
      else wm.quad(q[0], q[1], q[2], q[3], tFlat, col);
    }
  } else if (sign >= 0) {
    // the sign beside the door, on an arm over the street
    const bool hall = b.kind == BK_guildhall;
    const Color iron{66, 62, 64, 255}, rim = hall ? Color{206, 166, 80, 255} : Color{122, 90, 62, 255};
    const float su = doorHalf(b) + 0.55f, arm = yF + 3.2f, size = 0.94f, v0 = hd + 0.2f, v1 = v0 + size, y1 = arm - 0.2f, y0s = y1 - size, t = 0.035f;
    boxSides(su - 0.05f, su + 0.05f, hd, v1 + 0.12f, arm - 0.1f, arm, tWood, Color{120, 92, 66, 255});
    boxTop(su - 0.05f, su + 0.05f, hd, v1 + 0.12f, arm, tWood, Color{120, 92, 66, 255});
    for (float v : {v0 + 0.14f, v1 - 0.14f}) boxSides(su - 0.012f, su + 0.012f, v - 0.012f, v + 0.012f, y1, arm - 0.1f, tFlat, iron);
    boxSides(su - t, su + t, v0, v1, y0s, y1, tFlat, rim);
    boxTop(su - t, su + t, v0, v1, y1, tFlat, rim);
    Rectangle face = A->signUv(sign);
    face.x += face.width, face.width = -face.width;  // u runs from right to left for somebody in the street
    const float a = su - t - 0.004f, z = su + t + 0.004f;
    wm.quad(P(a, y0s, v0), P(a, y0s, v1), P(a, y1, v1), P(a, y1, v0), face, white);
    wm.quad(P(z, y0s, v1), P(z, y0s, v0), P(z, y1, v0), P(z, y1, v1), face, white);
  }
}

// The same house from kilometres away: its walls and its roof, and what stands out over the roofs.
void addBlock(MB& m, const World& w, const Building& b, float ground, float shingles) {
  const std::string& k = b.spriteName;
  if (k == "well" || b.structureId == "well" || b.structureId == "cistern") return;
  const BSpec sp = specFor(k);
  const float fx = std::cos(b.rot), fz = std::sin(b.rot), hw = b.w * 0.5f, hd = b.d * 0.5f, o = 0.45f;
  const bool open = !b.rooms.empty();
  const float y0 = open ? b.baseY : ground, top = open ? wallTop(b) : ground + b.h * sp.tall;
  auto P = [&](float u, float y, float v) { return Vector3{b.x - fz * u + fx * v, y, b.y + fx * u + fz * v}; };
  const Rectangle side = m.atlas->tileUv(sp.side), front = m.atlas->tileUv(sp.front), flat = m.atlas->tileUv("flat"), wood = m.atlas->tileUv("wood_plain"), stone = m.atlas->tileUv("stone_plain");
  const Color white{255, 255, 255, kFarWall}, plain{255, 255, 255, 255};
  auto dim = [](Color c, float q) { return Color{(unsigned char)((float)c.r * q), (unsigned char)((float)c.g * q), (unsigned char)((float)c.b * q), 255}; };
  const Color tiles = dim(sp.roof, shingles);
  // four sides around (u, v), a0 x c0 at the foot and a1 x c1 (half sizes) at the top
  auto sides = [&](float u, float v, float a0, float c0, float a1, float c1, float ya, float yb, Rectangle t, Rectangle f, Color c) {
    m.quad(P(u - a0, ya, v + c0), P(u + a0, ya, v + c0), P(u + a1, yb, v + c1), P(u - a1, yb, v + c1), f, c);
    m.quad(P(u + a0, ya, v - c0), P(u - a0, ya, v - c0), P(u - a1, yb, v - c1), P(u + a1, yb, v - c1), t, c);
    m.quad(P(u - a0, ya, v - c0), P(u - a0, ya, v + c0), P(u - a1, yb, v + c1), P(u - a1, yb, v - c1), t, c);
    m.quad(P(u + a0, ya, v + c0), P(u + a0, ya, v - c0), P(u + a1, yb, v - c1), P(u + a1, yb, v + c1), t, c);
  };
  auto lid = [&](float u, float v, float a, float c, float y, Rectangle t, Color col) { m.quad(P(u - a, y, v + c), P(u + a, y, v + c), P(u + a, y, v - c), P(u - a, y, v - c), t, col); };
  auto spire = [&](float u, float v, float a, float c, float ya, float yb) { sides(u, v, a, c, 0, 0, ya, yb, flat, flat, tiles); };
  m.tag = Lamps::buildingTag(b.id);

  if (b.yard) {  // of the open-air places of work only a house going up is seen from afar
    for (const Furniture& f : b.furniture)
      if (f.type == FU_scaffold) {
        const Vec2 q = b.toWorld(f.u, f.v);
        const float y = w.surfaceAt(q.x, q.y), high = 0.4f + 2.6f * b.progress;
        sides(f.u, f.v, f.w * 0.5f - 1.f, f.d * 0.5f - 0.8f, f.w * 0.5f - 1.f, f.d * 0.5f - 0.8f, y - 0.5f, y + high, stone, stone, Color{186, 180, 170, 255});
        lid(f.u, f.v, f.w * 0.5f - 1.2f, f.d * 0.5f - 1.f, y + 0.2f, flat, Color{120, 104, 84, 255});
        for (int s = -1; s <= 1; s += 2) sides(f.u, f.v + (float)s * (f.d * 0.5f - 0.38f), f.w * 0.5f, 0.32f, f.w * 0.5f, 0.32f, y + 2.05f, y + 2.2f, wood, wood, Color{196, 158, 112, 255});
      }
    return;
  }
  if (b.structureId == "dock") {
    lid(0, 0, hw, hd, std::max(ground + 1.f, 0.9f), wood, plain);
    return;
  }
  if (b.structureId == "ship" || k == "ship") {
    const float y = std::max(ground, 0.2f);
    sides(0, 0, hw, hd, hw, hd, y - 0.6f, y + 1.3f, wood, wood, plain);
    lid(0, 0, hw, hd, y + 1.3f, wood, plain);
    m.quad(P(-4.2f, y + 3.2f, 0.3f), P(4.2f, y + 3.2f, 0.3f), P(4.2f, y + 12.2f, 0.3f), P(-4.2f, y + 12.2f, 0.3f), m.atlas->tileUv("sail"), plain);
    return;
  }
  if (k.rfind("stall", 0) == 0) {  // the awning
    const Color c = k == "stall_gold" ? Color{206, 166, 70, 255} : (k == "stall_green" ? Color{86, 130, 92, 255} : Color{170, 70, 60, 255});
    m.quad(P(-hw - o, ground + 2.55f, hd + 0.55f), P(hw + o, ground + 2.55f, hd + 0.55f), P(hw + o, ground + 3.25f, -hd - 0.3f), P(-hw - o, ground + 3.25f, -hd - 0.3f), flat, dim(c, shingles));
    return;
  }
  if (k == "windmill") {
    const float yt = ground + b.h * 1.3f, a = hw * 0.6f, c = hd * 0.6f, hub = c + 1.f, r = (hw + 3.6f) * 0.7071f, t = 0.45f, sy = yt + 0.7f;
    sides(0, 0, hw, hd, a, c, ground, yt, side, front, white);
    spire(0, 0, a, c, yt, yt + b.h * 0.55f);
    for (float s : {-1.f, 1.f}) m.quad(P(-r - t * s, sy - r * s + t, hub), P(-r + t * s, sy - r * s - t, hub), P(r + t * s, sy + r * s - t, hub), P(r - t * s, sy + r * s + t, hub), flat, Color{236, 230, 214, 255});
    return;
  }

  sides(0, 0, hw, hd, hw, hd, y0, top, side, front, white);
  if (sp.roofType == 2) {
    lid(0, 0, hw, hd, top + 0.95f, stone, plain);
    sides(0, 0, hw, hd, hw, hd, top, top + 0.95f, stone, stone, plain);
    return;
  }
  const float rise = std::min(hw, hd) * 1.1f * sp.roofH + 1.2f;
  if (sp.roofType == 1) spire(0, 0, hw + o, hd + o, top, top + std::min(hw, hd) * sp.roofH * 1.7f + 1.6f);
  else {
    const float ou = hw + (b.kind == BK_home ? 0.02f : o), ridge = top + rise;
    m.quad(P(-ou, top, hd + o), P(ou, top, hd + o), P(ou, ridge, 0), P(-ou, ridge, 0), flat, tiles);
    m.quad(P(ou, top, -hd - o), P(-ou, top, -hd - o), P(-ou, ridge, 0), P(ou, ridge, 0), flat, tiles);
    m.tri(P(-hw, top, -hd), P(-hw, top, hd), P(-hw, ridge, 0), side, white);
    m.tri(P(hw, top, hd), P(hw, top, -hd), P(hw, ridge, 0), side, white);
  }
  if (k == "forge" || k == "grand_forge" || k == "engine_house") sides(-hw * 0.58f, -hd * 0.55f, 0.95f, 0.95f, 0.95f, 0.95f, top - 0.5f, top + (sp.roofType == 0 ? rise : 3.5f) + 3.7f, stone, stone, Color{112, 104, 98, 255});
  if (k == "brewhouse" || k == "bakehouse") sides(hw * 0.6f, -hd * 0.45f, 0.55f, 0.55f, 0.55f, 0.55f, top - 0.5f, top + rise + 1.9f, stone, stone, Color{158, 112, 92, 255});
  if (b.livery)  // the turrets of a noble house
    for (float s : {-1.f, 1.f}) {
      const float u = s * (hw - 0.75f), v = hd + 0.55f;
      sides(u, v, 1.05f, 1.05f, 1.05f, 1.05f, (open ? floorLevel(b, 1) - 0.5f : ground + 3.f), top + 2.4f, stone, stone, plain);
      spire(u, v, 1.3f, 1.3f, top + 2.4f, top + 5.1f);
    }
}

// A street lantern on its post.
void addLantern(MB& m, Vec2 at, float ground) {
  const Rectangle tFlat = m.atlas->tileUv("flat"), tWood = m.atlas->tileUv("wood_plain"), tStone = m.atlas->tileUv("stone_plain");
  const Color iron{54, 52, 56, 255}, oak{128, 104, 82, 255};
  auto box = [&](float r0, float r1, float ya, float yb, Rectangle t, Color c, float dx = 0.f, float dz = 0.f) {  // half widths at the foot and the top
    const float x = at.x + dx, z = at.y + dz;
    const Vector3 a[4] = {{x - r0, ya, z - r0}, {x + r0, ya, z - r0}, {x + r0, ya, z + r0}, {x - r0, ya, z + r0}};
    const Vector3 b[4] = {{x - r1, yb, z - r1}, {x + r1, yb, z - r1}, {x + r1, yb, z + r1}, {x - r1, yb, z + r1}};
    for (int i = 0; i < 4; ++i) m.quad(a[i], a[(i + 1) % 4], b[(i + 1) % 4], b[i], t, c);
    m.quad(b[0], b[1], b[2], b[3], t, c);
  };
  const float y = ground + Lamps::kLanternHeight;
  box(0.15f, 0.12f, ground - 0.3f, ground + 0.22f, tStone, {170, 164, 156, 255});
  box(0.065f, 0.05f, ground + 0.2f, y - 0.24f, tWood, oak);
  box(0.07f, 0.14f, y - 0.24f, y - 0.17f, tFlat, iron);
  box(0.095f, 0.115f, y - 0.17f, y + 0.16f, tFlat, {255, 190, 98, kLampGlass});
  for (int i = 0; i < 4; ++i) box(0.014f, 0.014f, y - 0.18f, y + 0.17f, tFlat, iron, i & 1 ? 0.118f : -0.118f, i & 2 ? 0.118f : -0.118f);
  box(0.17f, 0.04f, y + 0.16f, y + 0.31f, tFlat, iron);
  box(0.02f, 0.02f, y + 0.31f, y + 0.38f, tFlat, iron);
}

// An empty plot: stakes round it and a rope from one to the next, and a board by the street.
void addPlot(MB& m, const World& w, const EmptyPlot& e) {
  const Rectangle tWood = m.atlas->tileUv("wood_plain");
  const Vec2 f{std::cos(e.rot), std::sin(e.rot)}, s{-f.y, f.x};
  auto at = [&](float u, float v) { return e.pos + s * u + f * v; };
  auto post = [&](const Vec2& p, float r, float h, Color c) {
    const float y = w.surfaceAt(p.x, p.y) - 0.2f;
    const Vector3 a[4] = {{p.x - r, y, p.y - r}, {p.x + r, y, p.y - r}, {p.x + r, y, p.y + r}, {p.x - r, y, p.y + r}};
    Vector3 b[4];
    for (int i = 0; i < 4; ++i) b[i] = {a[i].x, y + 0.2f + h, a[i].z};
    for (int i = 0; i < 4; ++i) m.quad(a[i], a[(i + 1) % 4], b[(i + 1) % 4], b[i], tWood, c);
    m.quad(b[0], b[1], b[2], b[3], tWood, c);
  };
  auto strip = [&](const Vec2& a, const Vec2& b, float ya, float yb, float high, Color c) {  // seen from both sides
    const Vector3 q[4] = {{a.x, ya, a.y}, {b.x, yb, b.y}, {b.x, yb + high, b.y}, {a.x, ya + high, a.y}};
    m.quad(q[0], q[1], q[2], q[3], tWood, c);
    m.quad(q[1], q[0], q[3], q[2], tWood, c);
  };
  const Color stake{150, 122, 92, 255}, rope{196, 178, 140, 255};
  const float hw = e.w * 0.5f - 0.3f, hd = e.d * 0.5f - 0.3f;
  const Vec2 ring[8] = {at(-hw, hd), at(-hw, 0), at(-hw, -hd), at(0, -hd), at(hw, -hd), at(hw, 0), at(hw, hd), at(0, hd)};
  for (int i = 0; i < 8; ++i) {
    const Vec2 a = ring[i], b = ring[(i + 1) % 8];
    post(a, 0.05f, 0.75f, stake);
    strip(a, b, w.surfaceAt(a.x, a.y) + 0.62f, w.surfaceAt(b.x, b.y) + 0.62f, 0.035f, rope);
  }
  const Vec2 l = at(hw * 0.5f - 0.45f, hd - 0.15f), r = at(hw * 0.5f + 0.45f, hd - 0.15f);
  const float y = w.surfaceAt(l.x, l.y);
  post((l + r) * 0.5f - f * 0.06f, 0.05f, 1.3f, stake);
  strip(l, r, y + 0.85f, y + 0.85f, 0.45f, Color{206, 176, 128, 255});
}

}  // namespace

bool WorldRenderer::buildBuildings() {
  for (auto& z : zones_) {
    if (z.wall.vboId) UnloadMesh(z.wall);
    if (z.roof.vboId) UnloadMesh(z.roof);
    if (z.block.vboId) UnloadMesh(z.block);
  }
  zones_.clear();
  if (!world_ || !atlas_) return false;
  const World& w = *world_;
  lamps_.setWorld(w);
  const std::vector<const Settlement*> places = w.places();
  const int nS = (int)places.size(), nT = (int)w.settlements.size();
  std::vector<std::vector<const Building*>> byTown((size_t)nS);
  for (const Building& b : w.buildings)
    if (b.settlement >= 0 && b.settlement < nT) byTown[(size_t)(b.village >= 0 ? nT + b.village : b.settlement)].push_back(&b);
  for (int s = 0; s < nS; ++s) {
    MB wall, roof, block;
    int count = 0;
    const Settlement& st = *places[(size_t)s];
    auto flush = [&] {
      ZoneMesh z;
      z.wall = wall.toMesh();
      z.roof = roof.toMesh();
      z.block = block.toMesh();
      float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
      for (const MB* m : {&wall, &roof})
        for (size_t k = 0; k + 2 < m->v.size(); k += 3) x0 = std::min(x0, m->v[k]), x1 = std::max(x1, m->v[k]), z0 = std::min(z0, m->v[k + 2]), z1 = std::max(z1, m->v[k + 2]);
      z.cx = (x0 + x1) * 0.5f;
      z.cz = (z0 + z1) * 0.5f;
      z.radius = 0.5f * std::hypot(x1 - x0, z1 - z0) + 20.f;
      z.count = count;
      zones_.push_back(z);
      wall = MB{}, roof = MB{}, block = MB{}, count = 0;
      wall.atlas = roof.atlas = block.atlas = atlas_;
    };
    wall.atlas = roof.atlas = block.atlas = atlas_;
    for (const Building* b : byTown[(size_t)s]) {
      wall.tag = roof.tag = Lamps::buildingTag(b->id);
      const std::string job = b->job >= 0 && b->job < (int)guilds_.size() ? guilds_[(size_t)b->job] : "";
      addBuilding(wall, roof, w, *b, w.heightAt(b->x, b->y) - 0.35f, signs::forBuilding(*b, job));
      addBlock(block, w, *b, w.heightAt(b->x, b->y) - 0.35f, roofMean_);
      ++count;
      if (wall.full() || roof.full()) flush();
    }
    for (size_t i = 0; i < st.lanterns.size(); ++i) {
      wall.tag = lamps_.lanternTag(s, (int)i);
      addLantern(wall, st.lanterns[i].pos, w.surfaceAt(st.lanterns[i].pos.x, st.lanterns[i].pos.y));
      ++count;
      if (wall.full()) flush();
    }
    wall.tag = 0;
    for (const EmptyPlot& e : st.plots) {
      addPlot(wall, w, e);
      ++count;
      if (wall.full()) flush();
    }
    if (count) flush();
  }
  buildStreets();
  drawPlans();
  trees_.clear(), tufts_.clear(), clearFields();  // the ground may have been built on
  if (w.buildings.size() < groveHouses_) clearGroves();
  for (; groveHouses_ < w.buildings.size(); ++groveHouses_) {
    const Building& b = w.buildings[groveHouses_];
    const float size = w.cell * kTreePatch * kGrove;
    const auto it = groves_.find(patchKey((int)std::floor(b.x / size), (int)std::floor(b.y / size)));
    if (it != groves_.end()) FoliageRenderer::clear(it->second), groves_.erase(it);
  }
  smoky_.clear();
  for (size_t i = 0; i < w.buildings.size(); ++i) {
    const std::string& k = w.buildings[i].spriteName;
    if (k == "forge" || k == "grand_forge" || k == "engine_house" || k == "brewhouse" || k == "bakehouse" || k == "charcoal_clamp" || k == "kiln_yard") smoky_.push_back((int)i);
  }
  nearAt_ = {1e9f, 0, 0};
  return true;
}

// Cobbled lanes and squares, laid on the drawn ground.
void WorldRenderer::buildStreets() {
  for (auto& z : streets_)
    if (z.wall.vboId) UnloadMesh(z.wall);
  streets_.clear();
  const World& w = *world_;
  for (const Settlement* place : w.places()) {
    const Settlement& s = *place;
    const bool village = s.town >= 0;  // its lanes are trodden earth, and there is grass on the green
    MB m;
    ZoneMesh z;
    z.cx = s.center.x, z.cz = s.center.y, z.radius = s.radius * 1.2f, z.earth = village;
    auto vert = [&](float x, float y, Color c) { return m.vert(x, w.surfaceAt(x, y) + 0.07f, y, x / 4.f, y / 4.f, c); };
    auto flush = [&] {
      z.wall = m.toMesh();
      streets_.push_back(z);
      m = MB{};
    };
    const Color mid = village ? Color{226, 204, 170, 255} : Color{226, 220, 208, 255}, edge = village ? Color{176, 164, 120, 255} : Color{176, 166, 148, 255};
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
    const size_t n = village ? 0 : s.square.size();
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

// The same lanes and squares for the distance: one picture of them for each place, on a sheet that follows the ground.
void WorldRenderer::drawPlans() {
  const World& w = *world_;
  const std::vector<const Settlement*> places = w.places();
  size_t lanes = 0;
  for (const Settlement* s : places) lanes += s->lanes.size() + s->square.size();
  if (plansOf_ == &w && planLanes_ == lanes && plans_.size() == places.size()) return;  // houses come and go, the streets stay
  dropPlans();
  plansOf_ = &w, planLanes_ = lanes;
  constexpr float kTexel = 1.5f;
  for (const Settlement* place : places) {
    const Settlement& s = *place;
    const bool village = s.town >= 0;
    Plan plan;
    plan.cx = s.center.x, plan.cz = s.center.y, plan.radius = s.radius * 1.2f;
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    auto hold = [&](const Vec2& p, float r) { x0 = std::min(x0, p.x - r), x1 = std::max(x1, p.x + r), z0 = std::min(z0, p.y - r), z1 = std::max(z1, p.y + r); };
    for (const StreetLane& l : s.lanes) hold(l.a, l.half + 4.f), hold(l.b, l.half + 4.f);
    if (!village)
      for (const Vec2& p : s.square) hold(p, 4.f);
    if (x1 > x0) {
      const Color mean = village ? earthMean_ : paveMean_, tint = village ? Color{226, 204, 170, 255} : Color{226, 220, 208, 255}, rim = village ? Color{176, 164, 120, 255} : Color{176, 166, 148, 255};
      const int W = std::min(2048, (int)std::ceil((x1 - x0) / kTexel)), H = std::min(2048, (int)std::ceil((z1 - z0) / kTexel));
      const float sx = (x1 - x0) / (float)W, sz = (z1 - z0) / (float)H;
      auto colour = [&](float k, float a) {  // k: from the middle of the street, 0, to its edge, 1
        auto c = [&](unsigned char m, unsigned char t, unsigned char r) { return (unsigned char)((float)m * Lerp((float)t, (float)r, k) / 255.f); };
        return Color{c(mean.r, tint.r, rim.r), c(mean.g, tint.g, rim.g), c(mean.b, tint.b, rim.b), (unsigned char)(a * 255.f)};
      };
      std::vector<Color> px((size_t)W * (size_t)H, colour(0.7f, 0.f));
      auto box = [&](float ax, float bx, float az, float bz, auto&& at) {
        const int i0 = std::max(0, (int)((ax - x0) / sx)), i1 = std::min(W - 1, (int)((bx - x0) / sx)), j0 = std::max(0, (int)((az - z0) / sz)), j1 = std::min(H - 1, (int)((bz - z0) / sz));
        for (int j = j0; j <= j1; ++j)
          for (int i = i0; i <= i1; ++i) at(px[(size_t)j * (size_t)W + (size_t)i], Vec2{x0 + ((float)i + 0.5f) * sx, z0 + ((float)j + 0.5f) * sz});
      };
      for (const StreetLane& l : s.lanes) {
        const Vec2 ab = l.b - l.a;
        const float len2 = std::max(0.01f, ab.x * ab.x + ab.y * ab.y), r = l.half + kTexel;
        box(std::min(l.a.x, l.b.x) - r, std::max(l.a.x, l.b.x) + r, std::min(l.a.y, l.b.y) - r, std::max(l.a.y, l.b.y) + r, [&](Color& c, const Vec2& p) {
          const float t = clampf(((p.x - l.a.x) * ab.x + (p.y - l.a.y) * ab.y) / len2, 0.f, 1.f), d = dist(p, l.a + ab * t), a = clampf((l.half - d) / kTexel + 0.5f, 0.f, 1.f);
          if (a * 255.f > (float)c.a) c = colour(std::min(1.f, d / l.half), a);
        });
      }
      if (!village && s.square.size() > 2) {
        float ax = 1e9f, bx = -1e9f, az = 1e9f, bz = -1e9f;
        for (const Vec2& p : s.square) ax = std::min(ax, p.x), bx = std::max(bx, p.x), az = std::min(az, p.y), bz = std::max(bz, p.y);
        box(ax, bx, az, bz, [&](Color& c, const Vec2& p) {
          bool in = false;
          for (size_t i = 0, j = s.square.size() - 1; i < s.square.size(); j = i++) {
            const Vec2 &a = s.square[i], &b = s.square[j];
            if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
          }
          if (in) c = colour(0.f, 1.f);
        });
      }
      plan.tex = LoadTextureFromImage(Image{px.data(), W, H, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
      GenTextureMipmaps(&plan.tex);
      SetTextureFilter(plan.tex, TEXTURE_FILTER_TRILINEAR);
      SetTextureFilter(plan.tex, TEXTURE_FILTER_ANISOTROPIC_8X);
      SetTextureWrap(plan.tex, TEXTURE_WRAP_CLAMP);
      // the squares of the ground, split like those of its mesh
      MB m;
      const int gx0 = (int)std::floor(x0 / w.cell), gx1 = (int)std::ceil(x1 / w.cell), gz0 = (int)std::floor(z0 / w.cell), gz1 = (int)std::ceil(z1 / w.cell), n = gx1 - gx0 + 1;
      for (int j = gz0; j <= gz1; ++j)
        for (int i = gx0; i <= gx1; ++i) {
          const float x = (float)i * w.cell, z = (float)j * w.cell;
          m.vert(x, w.surfaceAt(x, z) + 0.07f, z, (x - x0) / (x1 - x0), (z - z0) / (z1 - z0), WHITE);
        }
      for (int j = 0; j < gz1 - gz0; ++j)
        for (int i = 0; i < n - 1; ++i) {
          const int a = j * n + i;
          m.quadIdx(a + 1, a + n + 1, a + n, a);
        }
      plan.sheet = m.toMesh();
    }
    plans_.push_back(plan);
  }
}

void WorldRenderer::dropPlans() {
  for (Plan& p : plans_) {
    if (p.sheet.vboId) UnloadMesh(p.sheet);
    if (p.tex.id) UnloadTexture(p.tex);
  }
  plans_.clear();
}

namespace {

// Floors, plaster, partitions, stairs and furniture of one building, with or without its upper floor.
// In a hearth that is not `lit` the logs lie in cold ash.
// What lies on it and in it comes from addThings.
void addInterior(MB& m, const Building& b, bool upper, bool lit) {
  const SpriteAtlas* A = m.atlas;
  const Rectangle tFlat = A->tileUv("flat"), tWood = A->tileUv("wood_plain"), tStone = A->tileUv("stone_plain");
  const float hw = b.w * 0.5f - 0.2f, hd = b.d * 0.5f - 0.2f, dw = doorHalf(b);
  const bool stone = b.kind == BK_guildhall || b.spriteName == "temple" || b.spriteName == "forge" || b.spriteName == "grand_forge" || b.spriteName == "jail";
  auto P = [&](float u, float y, float v) {
    const Vec2 q = b.toWorld(u, v);
    return Vector3{q.x, y, q.y};
  };
  auto shade = [](Color c, float f) { return Color{(unsigned char)std::min(255.f, c.r * f), (unsigned char)std::min(255.f, c.g * f), (unsigned char)std::min(255.f, c.b * f), c.a}; };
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

  // a window on the wall at v, seen from the side `in` points to
  auto window = [&](float u, float half, float v, float in, float y) {
    wallU(u - half - 0.08f, u + half + 0.08f, v + in * 0.015f, y + 0.97f, y + 1.93f, beam);
    wallU(u - half, u + half, v + in * 0.03f, y + 1.05f, y + 1.85f, Color{236, 232, 206, kPane});
    wallU(u - 0.03f, u + 0.03f, v + in * 0.04f, y + 1.05f, y + 1.85f, beam);
  };
  const Stairs& st = b.stairs;
  const float side = (float)st.side, open = st.inner();  // the upper floor is open from here to the wall, in front of st.v0

  for (int floor = 0; floor <= (upper && b.twoFloors() ? 1 : 0); ++floor) {
    const float y0 = floorLevel(b, floor), y1 = y0 + ceilingHeight(b, floor);
    m.tag = Lamps::buildingTag(b.id, floor);
    // what is laid over the whole floor, or leaves out the opening for the stairs
    auto level = [&](float y, float step, bool hole, Rectangle t, Color c) {
      auto sheet = [&](float u0, float u1, float v0, float v1) {
        const int nu = std::max(1, (int)std::lround((u1 - u0) / step)), nv = std::max(1, (int)std::lround((v1 - v0) / step));
        for (int i = 0; i < nu; ++i)
          for (int j = 0; j < nv; ++j) {
            const float a = Lerp(u0, u1, (float)i / (float)nu), z = Lerp(u0, u1, (float)(i + 1) / (float)nu), p = Lerp(v0, v1, (float)j / (float)nv), q = Lerp(v0, v1, (float)(j + 1) / (float)nv);
            m.quad(P(a, y, q), P(z, y, q), P(z, y, p), P(a, y, p), t, c);
          }
      };
      if (!hole) return sheet(-hw, hw, -hd, hd);
      sheet(std::min(-side * hw, open), std::max(-side * hw, open), -hd, hd);
      sheet(std::min(side * hw, open), std::max(side * hw, open), -hd, st.v0);
    };
    // boards or flags of about two metres
    const bool flags = stone && floor == 0, below = floor == 0 && b.twoFloors();
    level(y0, 2.f, floor > 0, flags ? tStone : tWood, flags ? Color{200, 196, 190, 255} : Color{214, 190, 160, 255});
    level(y1, 100.f, below, tFlat, Color{150, 126, 98, 255});
    for (float v = -hd + 0.8f; v < hd; v += 1.5f) {
      const bool cut = below && v > st.v0 - 0.09f;
      box(cut ? std::min(-side * hw, open) : -hw, cut ? std::max(-side * hw, open) : hw, v - 0.09f, v + 0.09f, y1 - 0.17f, y1, tFlat, beam, false);
    }
    // outer walls from inside; beside the stairs they go on up to the next floor
    const float yW = below ? y1 + kSlab : y1;
    wallU(-hw, hw, -hd, y0, y1, shade(plaster, 0.94f));
    wallV(-hd, hd, -hw, y0, yW, shade(plaster, 0.88f));
    wallV(-hd, hd, hw, y0, yW, shade(plaster, 0.88f));
    if (floor == 0) {
      wallU(-hw, -dw, hd, y0, yW, plaster);
      wallU(dw, hw, hd, y0, yW, plaster);
      wallU(-dw, dw, hd, y0 + 2.15f, yW, plaster);
      m.quad(P(-dw, y0, hd + 0.25f), P(dw, y0, hd + 0.25f), P(dw, y0, hd), P(-dw, y0, hd), tStone, Color{170, 160, 150, 255});  // threshold
      for (int end = -1; end <= 1; end += 2) {
        wallV(hd, hd + 0.2f, end * dw, y0, y0 + 2.15f, beam);
        const float wu = end * (dw + hw) * 0.5f, ww = std::min(0.45f, (hw - dw) * 0.3f);  // window by the door
        window(wu, ww, hd, -1.f, y0);
      }
      box(-dw - 0.05f, -dw + 0.01f, hd - 2.f * dw, hd, y0 + 0.02f, y0 + 2.1f, tWood, Color{190, 150, 112, 255});  // the door, standing open
    } else {
      wallU(-hw, hw, hd, y0, y1, plaster);
      // where the front and the back of the house show windows outside
      for (int end = -1; end <= 1; end += 2)
        for (int f = 0; f < 2; ++f) {
          const float u = (float)end * b.w * 0.26f, half = std::min(0.55f, b.w * 0.09f);
          bool wallThere = false;
          for (auto& p : b.partitions) wallThere |= p.floor == 1 && p.u0 == p.u1 && std::fabs(p.u0 - u) < half + 0.2f && (f ? p.v1 > hd - 0.3f : p.v0 < -hd + 0.3f);
          if (!wallThere) window(u, half, f ? hd : -hd, f ? -1.f : 1.f, y0);
        }
    }
    if (below) {
      // the flight, solid below the steps, with a rail on posts
      const float rise = y1 + kSlab - y0, run = st.v1 - st.v0;
      const int steps = std::max(8, (int)std::lround(rise / 0.2f));
      const float wall = side * hw, u0 = std::min(open, wall), u1 = std::max(open, wall);
      for (int i = 0; i < steps; ++i) {
        const float va = st.v1 - run * (float)i / (float)steps, vb = st.v1 - run * (float)(i + 1) / (float)steps, y = y0 + rise * (float)(i + 1) / (float)steps;
        wallV(vb, va, open, y0, y - 0.05f, shade(plaster, 0.92f));  // the closed side
        wallU(u0, u1, va, y - rise / (float)steps, y - 0.05f, Color{150, 118, 88, 255});
        box(u0 - 0.02f, u1 + 0.02f, vb, va + 0.03f, y - 0.05f, y, tWood, Color{214, 182, 146, 255});
      }
      wallU(u0, u1, st.v0, y0, y1 + kSlab, shade(plaster, 0.92f));
      const float ur = open + side * 0.05f;
      for (int i = 0; i < steps; i += 2) {
        const float v = st.v1 - run * ((float)i + 0.5f) / (float)steps, y = y0 + rise * (float)(i + 1) / (float)steps;
        box(ur - 0.02f, ur + 0.02f, v - 0.02f, v + 0.02f, y, y + 0.86f, tFlat, beam, false);
      }
      const float rail = 0.9f, slope = rise / run;
      for (int e = -1; e <= 1; e += 2) {
        const float u = ur + (float)e * 0.035f, w = open - side * 0.02f + (float)e * 0.012f;
        m.quad(P(w, y0, st.v1 - 0.3f / slope), P(w, y0 + rise - 0.3f, st.v0), P(w, y0 + rise - 0.02f, st.v0), P(w, y0 + 0.1f, st.v1), tFlat, beam);  // the board along the steps
        m.quad(P(u, y0 + rail, st.v1), P(u, y0 + rail + run * slope, st.v0), P(u, y0 + rail + 0.08f + run * slope, st.v0), P(u, y0 + rail + 0.08f, st.v1), tFlat, beam);
      }
      m.quad(P(ur - 0.035f, y0 + rail + 0.08f, st.v1), P(ur + 0.035f, y0 + rail + 0.08f, st.v1), P(ur + 0.035f, y0 + rail + 0.08f + rise, st.v0), P(ur - 0.035f, y0 + rail + 0.08f + rise, st.v0), tFlat, shade(beam, 1.2f));
      // the cut edges of the floor above
      wallV(st.v0, hd, open, y1 - 0.02f, y1 + kSlab, beam);
      wallU(u0, u1, st.v0, y1 - 0.02f, y1 + kSlab, beam);
    }
    if (floor == 1) {  // the banister round the opening
      const float ur = open - side * 0.03f;
      for (float v = st.v0; v < hd; v += 0.24f) box(ur - 0.02f, ur + 0.02f, v - 0.02f, v + 0.02f, y0, y0 + 0.9f, tFlat, beam, false);
      box(ur - 0.05f, ur + 0.05f, st.v0 - 0.05f, st.v0 + 0.05f, y0, y0 + 1.05f, tFlat, beam);
      box(ur - 0.04f, ur + 0.04f, st.v0, hd, y0 + 0.9f, y0 + 0.97f, tFlat, shade(beam, 1.2f));
    }
  // walls between the rooms
  for (auto& p : b.partitions) {
    if (p.floor != floor) continue;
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
    piece(a, p.gap0 - 0.04f, y0, y1, c, 0.07f);  // the ends are inside the door frame
    piece(p.gap1 + 0.04f, z, y0, y1, c, 0.07f);
    piece(p.gap0 - 0.04f, p.gap1 + 0.04f, y0 + 2.10f, y1, c, 0.07f);
    piece(p.gap0 - 0.09f, p.gap0, y0, y0 + 2.12f, beam, 0.1f);
    piece(p.gap1, p.gap1 + 0.09f, y0, y0 + 2.12f, beam, 0.1f);
    piece(p.gap0 - 0.09f, p.gap1 + 0.09f, y0 + 2.05f, y0 + 2.16f, beam, 0.1f);
  }
  const Color oak{150, 112, 78, 255}, pale{186, 148, 104, 255};
  int k = 0;
  for (auto& f : b.furniture) {
    ++k;
    if (b.rooms[f.room].floor != floor || addGear(m, b, f, [&](float, float) { return y0; })) continue;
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
        box(u0, u1, v0, v1, y0, y0 + 0.36f, tFlat, oak);
        const float hv0 = back ? v0 + 0.05f : v1 - 0.45f, cv0 = back ? v0 + 0.55f : v0 + 0.04f;
        box(u0 + 0.05f, u1 - 0.05f, hv0, hv0 + 0.4f, y0 + 0.36f, y0 + 0.5f, tFlat, Color{232, 224, 204, 255});
        box(u0 + 0.04f, u1 - 0.04f, cv0, cv0 + f.d - 0.61f, y0 + 0.36f, y0 + 0.42f, tFlat, Color{204, 184, 132, 255});  // straw, under the covers
        box(u0, u1, back ? v0 : v1 - 0.05f, back ? v0 + 0.05f : v1, y0, y0 + 0.85f, tFlat, oak);
      } break;
      case FU_table:
        legs(0.72f);
        box(u0, u1, v0, v1, y0 + 0.72f, y0 + 0.79f, tFlat, pale);
        break;
      case FU_bench:
        legs(0.42f);
        box(u0, u1, v0, v1, y0 + 0.42f, y0 + 0.48f, tFlat, oak);
        break;
      case FU_chest:
        if (belongings::standsOpen(b, f)) {
          const Room& r = b.rooms[f.room];
          const bool alongU = f.w > f.d;
          const float t = 0.03f, yl = y0 + 0.50f, s = alongU ? (f.v < (r.v0 + r.v1) * 0.5f ? -1.f : 1.f) : (f.u < (r.u0 + r.u1) * 0.5f ? -1.f : 1.f);  // the lid leans on the wall
          box(u0, u1, v0, v1, y0, y0 + 0.28f, tFlat, oak);
          box(u0, u1, v0, v0 + t, y0 + 0.28f, yl, tFlat, oak), box(u0, u1, v1 - t, v1, y0 + 0.28f, yl, tFlat, oak);
          box(u0, u0 + t, v0 + t, v1 - t, y0 + 0.28f, yl, tFlat, oak), box(u1 - t, u1, v0 + t, v1 - t, y0 + 0.28f, yl, tFlat, oak);
          if (alongU) box(u0, u1, s < 0 ? v0 : v1 - t, s < 0 ? v0 + t : v1, yl, yl + 0.44f, tFlat, shade(oak, 0.8f));
          else box(s < 0 ? u0 : u1 - t, s < 0 ? u0 + t : u1, v0, v1, yl, yl + 0.44f, tFlat, shade(oak, 0.8f));
        } else {
          box(u0, u1, v0, v1, y0, y0 + 0.52f, tFlat, oak);
        }
        box(u0 - 0.01f, u1 + 0.01f, v0 - 0.01f, v1 + 0.01f, y0 + 0.24f, y0 + 0.28f, tFlat, Color{84, 84, 90, 255}, false);
        break;
      case FU_hearth: {
        box(u0, u1, v0, v1, y0, y0 + 0.3f, tStone, Color{170, 160, 150, 255});
        const float iu = f.w > f.d ? 0.3f : 0.12f, iv = f.w > f.d ? 0.12f : 0.3f;
        box(u0 + iu, u1 - iu, v0 + iv, v1 - iv, y0 + 0.3f, y0 + 0.5f, tFlat, lit ? Color{214, 74, 22, kEmber} : Color{92, 88, 84, 255});
        for (int q = -1; q <= 1; ++q)  // logs across the embers
          box(f.u + (float)q * 0.24f - 0.05f, f.u + (float)q * 0.24f + 0.05f, v0 + iv * 0.8f, v1 - iv * 0.8f, y0 + 0.47f, y0 + 0.57f, tWood, Color{70, 52, 42, 255});
        box(u0, u1, v0, v1, y0 + 1.5f, y1, tStone, Color{150, 142, 134, 255}, false);  // hood
      } break;
      case FU_shelf:
        for (int q = 0; q < 4; ++q) box(u0, u1, v0, v1, y0 + 0.12f + 0.5f * (float)q, y0 + 0.16f + 0.5f * (float)q, tFlat, oak);
        break;
      case FU_counter:
        box(u0, u1, v0, v1, y0, y0 + 0.95f, tWood, Color{216, 178, 138, 255});
        box(u0 - 0.04f, u1 + 0.04f, v0 - 0.04f, v1 + 0.04f, y0 + 0.95f, y0 + 1.01f, tFlat, pale);
        break;
      case FU_workbench:
        legs(0.8f);
        box(u0, u1, v0, v1, y0 + 0.8f, y0 + 0.92f, tFlat, pale);
        break;
      case FU_desk:
        legs(0.74f);
        box(u0, u1, v0, v1, y0 + 0.74f, y0 + 0.8f, tFlat, oak);
        box(f.u - 0.2f, f.u + 0.1f, f.v - 0.14f, f.v + 0.14f, y0 + 0.8f, y0 + 0.83f, tFlat, Color{238, 230, 208, 255});
        break;
      case FU_altar:
        box(u0, u1, v0, v1, y0, y0 + 1.f, tStone, Color{255, 255, 255, 255});
        box(u0 - 0.03f, u1 + 0.03f, v0 - 0.03f, v1 + 0.03f, y0 + 1.f, y0 + 1.04f, tFlat, Color{236, 230, 216, 255});
        break;
      default: break;
    }
  }
  for (const RoomLamp& r : lampsInside(b)) {
    if (b.rooms[(size_t)r.room].floor != floor) continue;
    if (!r.candle()) continue;
    // the dish; the candle in it is a thing like others, see addThings
    const float y = y0 + r.y, u = r.u, v = r.v;
    const Color dish = r.kind == LampKind::Hanging ? Color{70, 62, 56, 255} : Color{120, 96, 60, 255};
    const float wide = r.kind == LampKind::Hanging ? 0.10f : 0.052f;
    if (r.kind == LampKind::Hanging)  // on three chains
      for (int q = 0; q < 3; ++q) {
        const float a = 2.094f * (float)q, cu = u + 0.092f * std::cos(a), cv = v + 0.092f * std::sin(a);
        box(cu - 0.005f, cu + 0.005f, cv - 0.005f, cv + 0.005f, y, y1, tFlat, Color{58, 54, 56, 255}, false);
      }
    box(u - wide, u + wide, v - wide, v + wide, y, y + kDish * 0.6f, tFlat, dish);
    box(u - 0.024f, u + 0.024f, v - 0.024f, v + 0.024f, y + kDish * 0.6f, y + kDish, tFlat, shade(dish, 1.25f));
  }
  }
}

std::string lookOf(const belongings::Thing& t, const std::vector<std::string>& wares) {
  if (t.kind == belongings::Thing::Paper) return "roll";
  if (t.kind == belongings::Thing::Book) return "books";
  if (t.kind == belongings::Thing::Coin) return "coins " + std::to_string(t.unit);
  const std::string id = (size_t)t.res < wares.size() ? wares[(size_t)t.res] : std::string();
  if (t.kind == belongings::Thing::Candle) return "candle " + std::to_string((int)(stepOfCandle(t.left) * (float)kCandleSteps + 0.5f));
  if (t.left < 1.f) return id + " " + std::to_string((int)std::ceil(t.left * 7.f));  // a bundle of candles that is begun
  return id;
}

float sizeOf(const Building& b, const belongings::Thing& t) {
  if (t.kind == belongings::Thing::Candle) return 1.f;
  if (t.table >= 0) return 1.25f;
  return b.kind == BK_stall ? 1.5f : (t.at == belongings::Kept::Chest || t.at == belongings::Kept::Floor || t.at == belongings::Kept::Table ? 1.2f : 1.f) * t.size;
}

// What lies about in a building or on a stall, the barrels and sacks, and the covers of the beds.
// `ground`: the foot of a stall. `flush` is called when the mesh is full.
template <class Flush>
void addThings(MB& m, const Building& b, const belongings::Inside& in, bool upper, float ground, const std::vector<std::string>& wares, Flush&& flush) {
  const Rectangle tFlat = m.atlas->tileUv("flat"), tWood = m.atlas->tileUv("wood_plain");
  auto P = [&](float u, float y, float v) {
    const Vec2 q = b.toWorld(u, v);
    return Vector3{q.x, y, q.y};
  };
  auto shade = [](Color c, float f) { return Color{(unsigned char)std::min(255.f, c.r * f), (unsigned char)std::min(255.f, c.g * f), (unsigned char)std::min(255.f, c.b * f), c.a}; };
  auto box = [&](float u0, float u1, float v0, float v1, float ya, float yb, Rectangle t, Color c, bool top = true) {
    m.quad(P(u0, ya, v1), P(u1, ya, v1), P(u1, yb, v1), P(u0, yb, v1), t, c);
    m.quad(P(u1, ya, v0), P(u0, ya, v0), P(u0, yb, v0), P(u1, yb, v0), t, c);
    m.quad(P(u0, ya, v0), P(u0, ya, v1), P(u0, yb, v1), P(u0, yb, v0), t, shade(c, 0.86f));
    m.quad(P(u1, ya, v1), P(u1, ya, v0), P(u1, yb, v0), P(u1, yb, v1), t, shade(c, 0.86f));
    if (top) m.quad(P(u0, yb, v1), P(u1, yb, v1), P(u1, yb, v0), P(u0, yb, v0), t, shade(c, 1.12f));
  };
  m.tag = Lamps::buildingTag(b.id, 0);
  const Color oak{150, 112, 78, 255};
  int k = 0, bed = 0;
  for (auto& f : b.furniture) {
    ++k;
    const int cover = f.type == FU_bed ? bed++ : -1;
    if (b.yard || b.rooms.empty() || (b.rooms[f.room].floor > 0 && !upper)) continue;
    const float u0 = f.u - f.w * 0.5f, u1 = f.u + f.w * 0.5f, v0 = f.v - f.d * 0.5f, v1 = f.v + f.d * 0.5f, y0 = floorLevel(b, b.rooms[f.room].floor);
    m.tag = Lamps::buildingTag(b.id, b.rooms[f.room].floor);
    switch (f.type) {
      case FU_bed: {
        if (cover >= (int)in.covers.size() || !in.covers[(size_t)cover]) break;
        static const Color kCover[5] = {{150, 70, 62, 255}, {84, 104, 134, 255}, {108, 124, 78, 255}, {158, 124, 74, 255}, {120, 88, 118, 255}};
        const Room& r = b.rooms[f.room];
        const float cv0 = f.v < (r.v0 + r.v1) * 0.5f ? v0 + 0.55f : v0 + 0.04f;
        box(u0 + 0.02f, u1 - 0.02f, cv0, cv0 + f.d - 0.59f, y0 + 0.36f, y0 + 0.56f, tFlat, kCover[(b.id + k) % 5]);
      } break;
      case FU_barrel: case FU_sack: {  // as many as there are goods, up to three on top of each other
        const int here = ((int)in.level * 3 + (k * 5) % 8) / 8;  // they do not all fill at once
        if (here == 0) {  // the boards they stand on
          box(u0 + 0.04f, u1 - 0.04f, v0 + 0.04f, v0 + 0.16f, y0, y0 + 0.06f, tWood, oak);
          box(u0 + 0.04f, u1 - 0.04f, v1 - 0.16f, v1 - 0.04f, y0, y0 + 0.06f, tWood, oak);
        }
        for (int q = 0; q < here; ++q) {
          if (f.type == FU_barrel) {
            const float y = y0 + 0.66f * (float)q, in = 0.04f + 0.02f * (float)q;
            box(u0 + in, u1 - in, v0 + in, v1 - in, y, y + 0.65f, tWood, Color{220, 180, 140, 255});
            for (float h : {0.13f, 0.47f}) box(u0 + in - 0.02f, u1 - in + 0.02f, v0 + in - 0.02f, v1 - in + 0.02f, y + h, y + h + 0.06f, tFlat, Color{90, 90, 96, 255}, false);
          } else {
            const float y = y0 + 0.44f * (float)q, in = 0.05f + 0.03f * (float)((q + k) & 1);
            box(u0 + in, u1 - in, v0 + in, v1 - in, y, y + 0.43f, tFlat, (q + k) & 1 ? Color{198, 178, 136, 255} : Color{206, 188, 148, 255});
          }
        }
      } break;
      default: break;
    }
  }
  std::unordered_map<int, std::vector<WarePart>> parts;  // of each kind that is here
  for (const belongings::Thing& t : in.things) {
    if (!t.there || (t.furniture < 0 && b.kind != BK_stall && t.kind != belongings::Thing::Candle) || (t.floor > 0 && !upper)) continue;
    const int key = t.kind == belongings::Thing::Coin ? -1 - t.unit : t.kind == belongings::Thing::Paper ? -100 : t.kind == belongings::Thing::Book ? -101
                    : t.kind == belongings::Thing::Candle ? -200 - (int)(stepOfCandle(t.left) * (float)kCandleSteps + 0.5f) : t.left < 1.f ? -300 - (int)std::ceil(t.left * 7.f) : t.res;
    auto [it, fresh] = parts.try_emplace(key);
    if (fresh) it->second = warePartsOf(lookOf(t, wares));
    if (m.v.size() / 3 > 55000) flush();
    m.tag = Lamps::buildingTag(b.id, t.floor);
    const float y0 = (b.kind == BK_stall ? ground : floorLevel(b, t.floor)) + t.y, c = std::cos(t.turn), s = std::sin(t.turn);
    const float size = sizeOf(b, t);
    auto at = [&](const Vector3& q) { return P(t.u + size * (q.x * c + q.z * s), y0 + size * q.y, t.v + size * (q.z * c - q.x * s)); };
    // four corners in any order round, to be seen from the side `out` points to
    auto face = [&](const Vector3& p, const Vector3& q, const Vector3& r, const Vector3& w, const Vector3& out, Color col) {
      const Vector3 n = Vector3CrossProduct(Vector3Subtract(r, p), Vector3Subtract(w, q));
      if (Vector3DotProduct(n, out) >= 0.f) m.quad(at(p), at(q), at(r), at(w), tFlat, col);
      else m.quad(at(w), at(r), at(q), at(p), tFlat, col);
    };
    for (const WarePart& w : it->second) {
      const Vector3 d = dyeColor(w.dye);
      // no two of a kind are quite the same colour
      const float tone = 0.90f + 0.20f * hashFloat(t.owner * 7 + t.unit, t.res, 9205);
      const Color col = shade(Color{(unsigned char)(d.x * 255.f), (unsigned char)(d.y * 255.f), (unsigned char)(d.z * 255.f), 255}, tone);
      const int n = w.sides;
      if (w.kind == WarePart::Box) {
        const Vector3 lo = Vector3Subtract(w.a, w.b), hi = Vector3Add(w.a, w.b);
        face({lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}, {0, 0, 1}, col);
        face({lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z}, {0, 0, -1}, col);
        face({lo.x, lo.y, lo.z}, {lo.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {lo.x, hi.y, lo.z}, {-1, 0, 0}, shade(col, 0.88f));
        face({hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {hi.x, hi.y, lo.z}, {1, 0, 0}, shade(col, 0.88f));
        face({lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}, {0, 1, 0}, shade(col, 1.08f));
      } else if (w.kind == WarePart::Rod) {
        const Vector3 dir = Vector3Normalize(Vector3Subtract(w.b, w.a));
        const Vector3 e = Vector3Normalize(Vector3CrossProduct(dir, std::fabs(dir.y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0})), f = Vector3CrossProduct(dir, e);
        auto rim = [&](int i, bool end) {
          const float a = 2.f * PI * (float)i / (float)n, r = end ? w.r1 : w.r0;
          return Vector3Add(end ? w.b : w.a, Vector3Add(Vector3Scale(e, r * std::cos(a)), Vector3Scale(f, r * std::sin(a))));
        };
        for (int i = 0; i < n; ++i) {
          const float a = 2.f * PI * ((float)i + 0.5f) / (float)n;
          face(rim(i, false), rim(i + 1, false), rim(i + 1, true), rim(i, true), Vector3Add(Vector3Scale(e, std::cos(a)), Vector3Scale(f, std::sin(a))), i & 1 ? shade(col, 0.94f) : col);
        }
        for (int i = 1; i + 1 < n; i += 2) {  // the ends, two triangles at a time
          if (w.r1 > 0.004f) face(rim(0, true), rim(i, true), rim(i + 1, true), rim(std::min(i + 2, n), true), dir, shade(col, 1.06f));
          if (w.r0 > 0.004f && dir.y < 0.9f) face(rim(0, false), rim(i, false), rim(i + 1, false), rim(std::min(i + 2, n), false), Vector3Negate(dir), shade(col, 0.95f));
        }
      } else {
        constexpr int kRings = 4;
        auto on = [&](int ring, int i) {
          const float t = PI * ((float)ring / (float)kRings - 0.5f), a = 2.f * PI * (float)i / (float)n;
          return Vector3{std::cos(t) * std::cos(a), std::sin(t), std::cos(t) * std::sin(a)};
        };
        auto out = [&](const Vector3& q) { return Vector3Add(w.a, Vector3Multiply(q, w.b)); };
        for (int r = 0; r < kRings; ++r)
          for (int i = 0; i < n; ++i) {
            const Vector3 p = on(r, i), q = on(r, i + 1), x = on(r + 1, i + 1), y = on(r + 1, i);
            face(out(p), out(q), out(x), out(y), Vector3Add(Vector3Add(p, q), Vector3Add(x, y)), shade(col, 0.92f + 0.05f * (float)r));
          }
      }
    }
  }
}

// A board in two halves on two pairs of crossed legs, and mostly a cloth over it. stage 0: just unfolding, 1: up, 2: with the cloth on.
void addFoldTable(MB& m, const Building& b, float ground, int stage, Color cloth, uint32_t seed) {
  const Rectangle tFlat = m.atlas->tileUv("flat"), tWood = m.atlas->tileUv("wood_plain");
  m.tag = Lamps::buildingTag(b.id, 0);
  auto P = [&](float u, float y, float v) {
    const Vec2 q = b.toWorld(u, v);
    return Vector3{q.x, ground + y, q.y};
  };
  auto shade = [](Color c, float f) { return Color{(unsigned char)std::min(255.f, c.r * f), (unsigned char)std::min(255.f, c.g * f), (unsigned char)std::min(255.f, c.b * f), c.a}; };
  // the four long sides of a bar from p to q, across: half its breadth, and up: half its height
  auto bar = [&](Vector3 p, Vector3 q, Vector3 across, Vector3 up, Color c) {
    auto at = [](Vector3 o, Vector3 x, float i, Vector3 y, float j) { return Vector3Add(o, Vector3Add(Vector3Scale(x, i), Vector3Scale(y, j))); };
    for (int k = 0; k < 4; ++k) {
      static const float sx[5] = {-1, 1, 1, -1, -1}, sy[5] = {1, 1, -1, -1, 1};
      const Vector3 a0 = at(p, across, sx[k], up, sy[k]), a1 = at(p, across, sx[k + 1], up, sy[k + 1]), b0 = at(q, across, sx[k], up, sy[k]), b1 = at(q, across, sx[k + 1], up, sy[k + 1]);
      const Vector3 out = Vector3Add(Vector3Scale(across, sx[k] + sx[k + 1]), Vector3Scale(up, sy[k] + sy[k + 1])), n = Vector3CrossProduct(Vector3Subtract(b1, a0), Vector3Subtract(b0, a1));
      const Color tone = shade(c, k == 0 ? 1.08f : k == 2 ? 0.7f : 0.9f);
      if (Vector3DotProduct(n, out) >= 0.f) m.quad(a0, a1, b1, b0, tWood, tone);
      else m.quad(b0, b1, a1, a0, tWood, tone);
    }
  };
  const float tone = 0.86f + 0.24f * hashFloat((int)seed, 1, 9821);
  const Color wood = shade({196, 156, 112, 255}, tone), dark = shade({140, 104, 72, 255}, tone);
  const float hu = FoldTable::kWide * 0.5f, hv = FoldTable::kDeep * 0.5f, top = FoldTable::kHigh - 0.004f, under = top - 0.035f;
  const Vector3 o = P(0, 0, 0), U = Vector3Subtract(P(1, 0, 0), o), V = Vector3Subtract(P(0, 0, 1), o), Y{0, 1, 0};
  for (float side : {-1.f, 1.f}) {
    if (stage == 0 && side > 0.f) break;
    const float u = side * (hu - 0.16f);
    for (float x : {-1.f, 1.f})  // a pair of crossed legs
      bar(P(u + 0.022f * x, 0.f, -x * (hv - 0.03f)), P(u + 0.022f * x, under, x * (hv - 0.05f)), Vector3Scale(U, 0.018f), Vector3Scale(V, 0.026f), dark);
    bar(P(u, under * 0.5f, -0.05f), P(u, under * 0.5f, 0.05f), Vector3Scale(U, 0.05f), Vector3Scale(Y, 0.012f), dark);
    // its half of the board
    const float u0 = side < 0 ? -hu : 0.006f, u1 = side < 0 ? -0.006f : hu;
    const float lift = stage == 0 ? 0.04f : 0.f;
    bar(P((u0 + u1) * 0.5f, (under + top) * 0.5f, -hv), P((u0 + u1) * 0.5f, (under + top) * 0.5f, hv), Vector3Scale(U, (u1 - u0) * 0.5f), Vector3Scale(Y, 0.0175f), wood);
    if (lift > 0.f) bar(P((u0 + u1) * 0.5f, (under + top) * 0.5f + lift, -hv), P((u0 + u1) * 0.5f, (under + top) * 0.5f + lift, hv), Vector3Scale(U, (u1 - u0) * 0.5f), Vector3Scale(Y, 0.0175f), wood);
    for (float v : {-hv, hv}) {  // the edges at the ends
      const float s = v < 0 ? -1.f : 1.f;
      m.quad(P(s > 0 ? u1 : u0, under, v), P(s > 0 ? u0 : u1, under, v), P(s > 0 ? u0 : u1, top + lift, v), P(s > 0 ? u1 : u0, top + lift, v), tWood, dark);
      m.quad(P(s > 0 ? u0 : u1, under, v), P(s > 0 ? u1 : u0, under, v), P(s > 0 ? u1 : u0, top + lift, v), P(s > 0 ? u0 : u1, top + lift, v), tWood, dark);
    }
  }
  if (stage > 0) bar(P(-hu + 0.16f, under * 0.5f, 0.f), P(hu - 0.16f, under * 0.5f, 0.f), Vector3Scale(V, 0.015f), Vector3Scale(Y, 0.015f), dark);
  if (stage < 2 || hashFloat((int)seed, 2, 9822) < 0.25f) return;  // some sell from the bare board
  // the cloth hangs down to the front, in shallow folds, and a little over the ends
  const float y = top + 0.003f, hang = 0.20f + 0.16f * hashFloat((int)seed, 3, 9823), cu = hu + 0.012f, cv = hv + 0.012f;
  constexpr int kFolds = 10;
  auto edge = [&](int i) { return -cu + 2.f * cu * (float)i / (float)kFolds; };
  for (int i = 0; i < kFolds; ++i) {
    const float a = edge(i), c = edge(i + 1), fa = i & 1 ? 0.028f : 0.f, fc = i & 1 ? 0.f : 0.028f;
    m.quad(P(c, y, -cv), P(a, y, -cv), P(a, y, cv), P(c, y, cv), tFlat, shade(cloth, 1.06f));
    const Color fold = shade(cloth, i & 1 ? 0.80f : 0.92f);
    m.quad(P(c, y - hang, cv + fc), P(a, y - hang, cv + fa), P(a, y, cv), P(c, y, cv), tFlat, fold);
    m.quad(P(a, y - hang, cv + fa), P(c, y - hang, cv + fc), P(c, y, cv), P(a, y, cv), tFlat, fold);  // and from behind
  }
  for (float s : {-1.f, 1.f})
    for (bool back : {false, true}) {
      const float v0 = back ? -cv : cv, v1 = back ? cv : -cv;
      m.quad(P(s * (cu + 0.012f), y - 0.13f, v0), P(s * (cu + 0.012f), y - 0.13f, v1), P(s * cu, y, v1), P(s * cu, y, v0), tFlat, shade(cloth, 0.86f));
    }
}

// The same things from afar: a block in the main colour of each.
void addRoughThings(MB& m, const Building& b, const belongings::Inside& in, float ground, const std::vector<std::string>& wares) {
  const Rectangle tFlat = m.atlas->tileUv("flat");
  m.tag = Lamps::buildingTag(b.id, 0);
  int res = -1;
  Vector3 lo{}, hi{}, dye{};
  for (const belongings::Thing& t : in.things) {
    if (!t.there) continue;
    if (t.res != res) {
      res = t.res, lo = {1e9f, 1e9f, 1e9f}, hi = {-1e9f, -1e9f, -1e9f};
      float most = -1.f;
      for (const WarePart& w : warePartsOf(lookOf(t, wares))) {
        const Vector3 r = w.kind == WarePart::Rod ? Vector3{std::max(w.r0, w.r1), std::max(w.r0, w.r1), std::max(w.r0, w.r1)} : w.b, e = w.kind == WarePart::Rod ? w.b : w.a;
        lo = Vector3Min(lo, Vector3Subtract(Vector3Min(w.a, e), r)), hi = Vector3Max(hi, Vector3Add(Vector3Max(w.a, e), r));
        const float size = r.x * r.y + r.y * r.z + r.x * r.z + Vector3Distance(w.a, e) * r.x;
        if (size > most) most = size, dye = dyeColor(w.dye);
      }
    }
    const float size = 1.25f * 0.86f, u0 = t.u + lo.x * size, u1 = t.u + hi.x * size, v0 = t.v + lo.z * size, v1 = t.v + hi.z * size, y0 = ground + t.y, y1 = y0 + std::max(0.02f, hi.y * size);
    auto P = [&](float u, float y, float v) { const Vec2 q = b.toWorld(u, v); return Vector3{q.x, y, q.y}; };
    auto col = [&](float f) { return Color{(unsigned char)std::min(255.f, dye.x * 255.f * f), (unsigned char)std::min(255.f, dye.y * 255.f * f), (unsigned char)std::min(255.f, dye.z * 255.f * f), 255}; };
    const Vector3 c[8] = {P(u0, y0, v0), P(u1, y0, v0), P(u1, y0, v1), P(u0, y0, v1), P(u0, y1, v0), P(u1, y1, v0), P(u1, y1, v1), P(u0, y1, v1)};
    for (int k = 0; k < 4; ++k) {
      const int n = (k + 1) % 4;
      m.quad(c[n], c[k], c[k + 4], c[n + 4], tFlat, col(k & 1 ? 0.88f : 1.f));
    }
    m.quad(c[7], c[6], c[5], c[4], tFlat, col(1.08f));
  }
}

}  // namespace

void WorldRenderer::drop(TableView& t) {
  for (Mesh& m : t.wares.mesh) UnloadMesh(m);
  t.wares.mesh.clear();
  if (t.wood.vboId) UnloadMesh(t.wood);
  t.wood = {}, t.built = false;
}

// Tables are put up, sold from and cleared before one's eyes: like the goods below, whatever looks different is made anew.
void WorldRenderer::refreshTables(const Sim& sim, const Vector3& cam, bool look) {
  const Vec2 at{cam.x, cam.z};
  if (look) {
    std::unordered_map<int, TableView> now;
    for (const FoldTable& t : sim.tables.all()) {
      const float d = dist(t.at, at);
      if (d > tune.tableRadius) continue;
      auto it = tables_.find(t.agent);
      TableView v;
      if (it != tables_.end()) v = std::move(it->second), tables_.erase(it);
      if (v.built && dist2({v.frame.x, v.frame.y}, t.at) > 0.01f) drop(v);
      v.frame = t.frame(sim.world), v.ground = sim.world.surfaceAt(t.at.x, t.at.y);
      v.in = belongings::onTable(sim, t);
      v.in.table = t.agent;
      const bool rough = d > tune.tableNear + (v.built && !v.rough ? 4.f : 0.f);
      if (rough != v.rough) v.rough = rough, v.wares.look = ~v.in.look;
      const std::string& c = sim.jobs.at(sim.agents[(size_t)t.agent].job).colour;
      const unsigned rgb = c.size() == 7 ? (unsigned)std::strtoul(c.c_str() + 1, nullptr, 16) : 0x9a8a6au;
      // washed out by the sun, and no two of a guild alike
      const float fade = 0.35f + 0.35f * hashFloat(t.agent, 4, 9824), tone = 0.78f + 0.2f * hashFloat(t.agent, 5, 9825);
      auto mix = [&](unsigned x, float to) { return (unsigned char)(((float)(x & 255u) * (1.f - fade) + to * fade) * tone); };
      v.cloth = {mix(rgb >> 16, 206.f), mix(rgb >> 8, 194.f), mix(rgb, 170.f), 255};
      now.emplace(t.agent, std::move(v));
    }
    for (auto& [who, v] : tables_) drop(v);
    tables_ = std::move(now);
  }
  std::vector<std::pair<float, TableView*>> stale;
  for (auto& [who, v] : tables_)
    if (!v.built || v.wares.look != v.in.look) stale.push_back({dist2({v.frame.x, v.frame.y}, at), &v});
  const size_t most = std::min<size_t>(stale.size(), 6);
  std::partial_sort(stale.begin(), stale.begin() + (std::ptrdiff_t)most, stale.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  for (size_t i = 0; i < most; ++i) {
    TableView& v = *stale[i].second;
    drop(v);
    MB m;
    m.atlas = atlas_;
    addFoldTable(m, v.frame, v.ground, v.in.level, v.cloth, (uint32_t)v.in.table);
    v.wood = m.toMesh();
    m = MB{}, m.atlas = atlas_;
    if (v.rough) addRoughThings(m, v.frame, v.in, v.ground, wares_);
    else addThings(m, v.frame, v.in, false, v.ground, wares_, [&] { v.wares.mesh.push_back(m.toMesh()), m = MB{}, m.atlas = atlas_; });
    if (!m.idx.empty()) v.wares.mesh.push_back(m.toMesh());
    v.built = true, v.wares.look = v.in.look;
  }
}

void WorldRenderer::clearGoods() {
  for (auto& [who, t] : tables_) drop(t);
  tables_.clear();
  for (auto& [b, g] : goods_)
    for (Mesh& m : g.mesh) UnloadMesh(m);
  goods_.clear(), insides_.clear(), goodsAt_ = -1;
}

// People come home with things, sell them and wear them out: whatever looks different is made anew, the nearest first
// and a little in each frame.
void WorldRenderer::refreshGoods(const Sim& sim, const Vector3& cam) {
  const Vec2 at{cam.x, cam.z};
  const double now = GetTime();
  const bool look = (goodsAt_ != sim.minute() && now - goodsTime_ > 0.2) || dist(at, goodsFrom_) > 4.f;
  refreshTables(sim, cam, look);
  if (look) {
    goodsAt_ = sim.minute(), goodsTime_ = now, goodsFrom_ = at;
    std::vector<int> ids, want;
    world_->buildingsNear(at.x, at.y, std::max(tune.goodsRadius, tune.stallRadius), ids);
    for (int bi : ids) {
      const Building& b = world_->buildings[(size_t)bi];
      if (b.kind == BK_stall ? b.stallRes >= 0 && dist({b.x, b.y}, at) < tune.stallRadius : !b.rooms.empty() && dist({b.x, b.y}, at) < tune.goodsRadius) want.push_back(bi);
    }
    std::sort(want.begin(), want.end(), [&](int x, int y) { return dist2({world_->buildings[(size_t)x].x, world_->buildings[(size_t)x].y}, at) < dist2({world_->buildings[(size_t)y].x, world_->buildings[(size_t)y].y}, at); });
    insides_ = belongings::lookInto(sim, want);
    for (auto it = goods_.begin(); it != goods_.end();) {
      if (std::find(want.begin(), want.end(), it->first) != want.end()) { ++it; continue; }
      for (Mesh& m : it->second.mesh) UnloadMesh(m);
      it = goods_.erase(it);
    }
  }
  int left = 2;
  for (const belongings::Inside& in : insides_) {
    const Building& b = world_->buildings[(size_t)in.building];
    const bool upper = !b.rooms.empty() && upstairsShown(b, cam);
    auto it = goods_.find(in.building);
    if (it != goods_.end() && it->second.look == in.look && it->second.upper == upper) continue;
    if (left-- == 0) break;
    Goods& g = goods_[in.building];
    for (Mesh& m : g.mesh) UnloadMesh(m);
    g.mesh.clear();
    g.look = in.look, g.upper = upper;
    MB m;
    m.atlas = atlas_;
    addThings(m, b, in, upper, b.kind == BK_stall ? stallFoot(*world_, b) : 0.f, wares_, [&] { g.mesh.push_back(m.toMesh()), m = MB{}, m.atlas = atlas_; });
    if (!m.idx.empty()) g.mesh.push_back(m.toMesh());
  }
}

void WorldRenderer::buildNear(const Sim& sim, const Vector3& cam) {
  const float dx = cam.x - nearAt_.x, dz = cam.z - nearAt_.z;
  const bool same = std::all_of(nearLit_.begin(), nearLit_.end(), [&](const auto& h) { return sim.hearths.lit(h.first) == h.second; });
  if (dx * dx + dz * dz < 16.f && same) return;
  nearAt_ = cam;
  nearLit_.clear();
  for (auto& m : near_)
    if (m.vboId) UnloadMesh(m);
  near_.clear();
  for (auto& m : shut_)
    if (m.vboId) UnloadMesh(m);
  shut_.clear();
  std::vector<int> ids;
  world_->buildingsNear(cam.x, cam.z, tune.doorRadius, ids);
  MB m, doors;
  m.atlas = doors.atlas = atlas_;
  const Rectangle tWood = atlas_->tileUv("wood_plain");
  for (int bi : ids) {
    const Building& b = world_->buildings[(size_t)bi];
    if (b.rooms.empty()) continue;
    const float d = dist({b.x, b.y}, {cam.x, cam.z});
    if (d < tune.interiorRadius) {
      const bool lit = sim.hearths.lit(bi);
      addInterior(m, b, upstairsShown(b, cam), lit);
      nearLit_.push_back({bi, lit});
    } else if (!doors.full()) {  // too far to see in: the door is shut
      const float w = doorHalf(b), v = b.d * 0.5f - 0.04f, y = b.floorY - 0.02f;
      const Vec2 p = b.toWorld(-w, v), q = b.toWorld(w, v);
      doors.quad({p.x, y, p.y}, {q.x, y, q.y}, {q.x, y + 2.16f, q.y}, {p.x, y + 2.16f, p.y}, tWood, Color{190, 150, 112, 255});
    }
    if (m.full()) {
      near_.push_back(m.toMesh());
      m = MB{};
      m.atlas = atlas_;
    }
  }
  if (!m.idx.empty()) near_.push_back(m.toMesh());
  if (!doors.idx.empty()) shut_.push_back(doors.toMesh());
}

bool WorldRenderer::itemAt(const Ray& ray, const Vector3& eye, float reach, int building, int room, ItemView& out) const {
  float best = 1e9f;
  auto look = [&](const belongings::Inside& in, const Building& b, float ground) {
    const bool stall = b.kind == BK_stall;
    for (const belongings::Thing& t : in.things) {
      const bool candle = t.kind == belongings::Thing::Candle;  // one may point at an empty holder too
      if ((!t.there && !candle) || t.at == belongings::Kept::Bed || (!stall && (candle ? t.room != room : t.furniture < 0 || (int)b.furniture[(size_t)t.furniture].room != room))) continue;
      const Vec2 foot = b.toWorld(t.u, t.v);
      const float y0 = (stall ? ground : floorLevel(b, t.floor)) + t.y, size = sizeOf(b, t);
      if (Vector3Distance({foot.x, y0, foot.y}, eye) > reach + (stall ? 0.6f : 0.f)) continue;  // over the counter
      Vector3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
      for (const WarePart& w : warePartsOf(lookOf(t, wares_))) {
        auto grow = [&](const Vector3& p, const Vector3& r) { lo = Vector3Min(lo, Vector3Subtract(p, r)), hi = Vector3Max(hi, Vector3Add(p, r)); };
        if (w.kind == WarePart::Rod) grow(w.a, {w.r0, w.r0, w.r0}), grow(w.b, {w.r1, w.r1, w.r1});
        else grow(w.a, w.b);
      }
      if (candle) lo = Vector3Min(lo, {-0.05f, -kDish, -0.05f}), hi = Vector3Max(hi, {0.05f, 0.f, 0.05f});  // with its dish
      if (lo.x > hi.x) continue;
      if (!candle) lo.y = std::max(lo.y, 0.f);
      // the ray as the thing sees it
      const float c = std::cos(t.turn), s = std::sin(t.turn);
      auto within = [&](const Vector3& p) {
        const Vec2 q = b.toLocal(p.x, p.z);
        const float du = (q.x - t.u) / size, dv = (q.y - t.v) / size;
        return Vector3{du * c - dv * s, (p.y - y0) / size, du * s + dv * c};
      };
      Ray r;
      r.position = within(ray.position);
      const Vector3 along = Vector3Subtract(within(Vector3Add(ray.position, ray.direction)), r.position);
      r.direction = Vector3Normalize(along);
      const float pad = 0.008f;
      const RayCollision hit = GetRayCollisionBox(r, {Vector3SubtractValue(lo, pad), Vector3AddValue(hi, pad)});
      if (!hit.hit || hit.distance * size >= best) continue;
      best = hit.distance * size;
      out.building = in.building, out.thing = t;
      for (int k = 0; k < 8; ++k) {
        const Vector3 q{k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z};
        const Vec2 g = b.toWorld(t.u + size * (q.x * c + q.z * s), t.v + size * (q.z * c - q.x * s));
        out.corner[k] = {g.x, y0 + size * q.y, g.y};
      }
    }
  };
  for (const belongings::Inside& in : insides_) {
    const Building& b = world_->buildings[(size_t)in.building];
    if (building >= 0 ? in.building == building : b.kind == BK_stall && dist({b.x, b.y}, {eye.x, eye.z}) <= 8.f) look(in, b, b.kind == BK_stall ? stallFoot(*world_, b) : 0.f);
  }
  if (building < 0)
    for (const auto& [who, t] : tables_)
      if (dist({t.frame.x, t.frame.y}, {eye.x, eye.z}) < 4.f) look(t.in, t.frame, t.ground);
  return best < 1e9f;
}

void WorldRenderer::rebuildBuildings() { clearGoods(), buildBuildings(); }

// ---------------------------------------------------------------- plants

void WorldRenderer::Patch::add(const Planted& t) {
  low = plants.empty() ? t.y : std::min(low, t.y);
  high = plants.empty() ? t.y + t.height : std::max(high, t.y + t.height);
  plants.push_back(t);
}

void WorldRenderer::plantTrees(Patch& out, int px, int py) const {
  const World& w = *world_;
  for (int cy = std::max(0, py * kTreePatch); cy < std::min(w.S, (py + 1) * kTreePatch); ++cy)
    for (int cx = std::max(0, px * kTreePatch); cx < std::min(w.S, (px + 1) * kTreePatch); ++cx) {
      size_t i = (size_t)cy * w.S + cx;
      uint8_t bio = w.biome[i];
      const bool stony = bio == B_Rock || bio == B_Mountain;
      if (bio != B_Forest && bio != B_Grass && bio != B_Farm && !stony) continue;
      int n = 0;
      if (bio == B_Forest) n = Woodland::stems(cx, cy);
      else if (stony) n = 2;
      else if (bio == B_Grass && hashFloat(cx / 3, cy / 3, 91) > 0.80f) n = 1 + (int)(hash2(cx, cy, 6) & 1);
      else if (bio == B_Farm && hashFloat(cx, cy, 71) > 0.93f) n = 1;
      for (int k = 0; k < n; ++k) {
        uint64_t hs = hash2(cx * 3 + k, cy * 7 + k * 13, 1234);
        const auto [x, z] = Woodland::at(w, cx, cy, k);
        if (w.biomeAt(x, z) != bio || w.atCaveMouth(x, z, 9.f)) continue;
        if (std::any_of(camps.begin(), camps.end(), [&](Vec2 c) { return dist2(c, {x, z}) < kCampRoom * kCampRoom; })) continue;
        const float r = hashFloat(cx * 5 + k, cy * 11 + k, 4321);
        Plant kind = PL_oak;
        if (stony) {
          kind = PL_rock;
        } else if (bio == B_Farm || bio == B_Grass) {
          kind = hashFloat(cx + k, cy, 88) < 0.6f ? PL_bush : (r < 0.7f ? PL_oak : PL_birch);
        } else {
          const float pine = pineShare(w, cx, cy);
          if (r < 0.05f) kind = PL_dead;
          else if (r < 0.22f) kind = PL_bush;
          else if (hashFloat(cx * 3 + k, cy + k * 5, 4322) < pine) kind = PL_pine;
          else kind = r < 0.42f ? PL_birch : PL_oak;
        }
        const float ground = w.surfaceAt(x, z) - 0.05f;
        if (ground < 0.1f || w.buildingAt(x, z, kind == PL_bush || kind == PL_rock ? 1.f : 3.f) >= 0) continue;  // cleared around what people have built
        const float q = hashFloat(cx * 9 + k, cy * 5 + k, 4323);
        const float hgt = kind == PL_bush ? 1.3f + 1.5f * q : (kind == PL_rock ? 0.6f + 2.4f * q * q : (kind == PL_pine ? 11.f + 9.f * q : 8.5f + 6.f * q));
        const float tint = 0.86f + 0.26f * hashFloat(cx * 7 + k, cy * 3 + k, 777);
        const int stage = bio == B_Forest && woods_ ? woods_->stage((int)i, k) : Woodland::kStages;
        if (stage < Woodland::kStages / 2) out.add({PL_stump, x, ground, z, 0.38f + 0.2f * q, tint, hash64(hs)});
        if (stage > 0) out.add({kind, x, ground, z, hgt * Woodland::height(stage), tint, hash64(hs)});
      }
    }
}

// A tree in a garden or a churchyard.
WorldRenderer::Planted WorldRenderer::gardenTree(const World& w, const Vec2& t) {
  const float r = hashFloat((int)(t.x * 7.f), (int)(t.y * 7.f), 919);
  const Plant kind = r < 0.6f ? PL_oak : (r < 0.8f ? PL_birch : PL_bush);
  return {kind, t.x, w.surfaceAt(t.x, t.y) - 0.05f, t.y, kind == PL_bush ? 1.6f : 4.6f + 3.f * r, 0.88f + 0.2f * r, hash2((int)(t.x * 10.f), (int)(t.y * 10.f), 5)};
}

// Sows the woods that have come into sight, a few per frame, or all at once after a jump to somewhere else. They are kept
// until they are far behind. Which ones are in sight does not depend on where one looks, so nothing is missing after a turn.
std::vector<int64_t> WorldRenderer::growGroves(const Vector3& cam, float reach, ThreadPool& pool) {
  const World& w = *world_;
  const float size = w.cell * kTreePatch * kGrove;
  static_assert(Sightline::kSquare == kTreePatch);
  std::vector<int64_t> sight, bare;
  std::unordered_map<int64_t, bool> known;
  for (const Sightline::Square& q : sight_.seen()) {
    if (q.dist > reach) break;
    if (q.dist * airThickness(cam.y, q.top + Sightline::kTall) > tune.terrainFar) continue;
    const int64_t key = patchKey(q.x / kGrove, q.y / kGrove);
    if (!known.emplace(key, true).second) continue;
    sight.push_back(key);
    if (!groves_.count(key)) bare.push_back(key);
  }
  // With nothing missing, one of those that a hill still hides is sown, so that they are there when one comes over it.
  if (const int wide = (int)std::ceil(reach / size); bare.empty()) {
    const int gx = (int)std::floor(cam.x / size), gy = (int)std::floor(cam.z / size), last = sight_.across() / kGrove;
    float best = reach;
    for (int y = std::max(0, gy - wide); y <= std::min(last, gy + wide); ++y)
      for (int x = std::max(0, gx - wide); x <= std::min(last, gx + wide); ++x) {
        const float d = std::hypot(((float)x + 0.5f) * size - cam.x, ((float)y + 0.5f) * size - cam.z);
        if (d >= best || groves_.count(patchKey(x, y))) continue;
        best = d, bare.assign(1, patchKey(x, y));
      }
  }
  if (!bare.empty()) {
    if (bare.size() <= 24) bare.resize(std::min<size_t>(bare.size(), 4));
    std::vector<std::vector<FoliageRenderer::Card>> cards(bare.size());
    pool.parallelFor(bare.size(), 1, [&](size_t i, int) {
      const Vec2 mid = patchMiddle(bare[i], size);
      const Vector3 origin{mid.x - size * 0.5f, 0, mid.y - size * 0.5f};
      Patch p;
      for (int k = 0; k < kGrove * kGrove; ++k) plantTrees(p, (int)std::lround(origin.x / size) * kGrove + k % kGrove, (int)std::lround(origin.z / size) * kGrove + k / kGrove);
      for (const Settlement* s : w.places())
        if (std::hypot(s->center.x - mid.x, s->center.y - mid.y) < s->radius * 1.6f + size)
          for (const Vec2& t : s->trees)
            if (t.x >= origin.x && t.x < origin.x + size && t.y >= origin.z && t.y < origin.z + size) p.add(gardenTree(w, t));
      cards[i].reserve(p.plants.size());
      for (const Planted& t : p.plants)
        if (t.kind != PL_stump) cards[i].push_back(FoliageRenderer::treeCard(t.kind, {t.x - origin.x, t.y, t.z - origin.z}, t.height, t.tint, (uint32_t)(t.key >> 16)));
    });
    for (size_t i = 0; i < bare.size(); ++i) {
      const Vec2 mid = patchMiddle(bare[i], size);
      groves_[bare[i]] = FoliageRenderer::sow(cards[i], {mid.x - size * 0.5f, 0, mid.y - size * 0.5f});
    }
    for (auto it = groves_.begin(); it != groves_.end();) {
      const Vec2 mid = patchMiddle(it->first, size);
      if (std::hypot(mid.x - cam.x, mid.y - cam.z) < reach * 1.25f + size) { ++it; continue; }
      FoliageRenderer::clear(it->second);
      it = groves_.erase(it);
    }
  }
  return sight;
}

void WorldRenderer::clearGroves() {
  for (auto& [key, f] : groves_) FoliageRenderer::clear(f);
  groves_.clear();
  groveHouses_ = world_ ? world_->buildings.size() : 0;
}

void WorldRenderer::plantTufts(Patch& out, int px, int py) const {
  const World& w = *world_;
  for (int gy = py * kTuftPatch; gy < (py + 1) * kTuftPatch; ++gy)
    for (int gx = px * kTuftPatch; gx < (px + 1) * kTuftPatch; ++gx) {
      const uint64_t h = hash2(gx, gy, 2024);
      const float x = ((float)gx + (float)(h & 255) / 255.f) * kTuftStep, z = ((float)gy + (float)((h >> 8) & 255) / 255.f) * kTuftStep;
      const uint8_t bio = w.biomeAt(x, z);
      const float r = (float)((h >> 16) & 1023) / 1023.f, q = (float)((h >> 26) & 1023) / 1023.f, patch = tileNoise(x / 9.f, z / 9.f, 1 << 20, 31);
      Planted t{PL_grass, x, 0, z, 0.16f + 0.42f * q * patch, 0.80f + 0.30f * patch, h};
      if (r > 0.992f && bio != B_Beach) t.kind = PL_rock, t.height = 0.10f + 0.28f * q;
      else if (bio == B_Grass) { if (r > 0.35f + 0.6f * patch) continue; }
      else if (bio == B_Forest) { if (r > 0.30f) continue; }
      else if (bio == B_Road) { if (r > 0.10f) continue; }
      else if (bio == B_Farm) {
        const CropLook& c = cropLook(fieldLook((size_t)w.toCell(z) * w.S + w.toCell(x)));
        if (r > c.share) continue;
        t.kind = c.plant, t.tint = c.tint * (0.90f + 0.2f * patch);
        t.height = c.low + (c.high - c.low) * q * (c.plant == PL_grass ? patch : 1.f);
      } else if (bio == B_Town) {  // on the green and in the yards of a village, up to its lanes
        const int v = r > 0.30f + 0.5f * patch ? -1 : w.villageAt(x, z);
        if (v < 0) continue;
        const auto& lanes = w.villages[(size_t)v].lanes;
        if (std::any_of(lanes.begin(), lanes.end(), [&](const StreetLane& l) {
              const Vec2 d = l.b - l.a, q = Vec2{x, z} - l.a;
              const float u = clampf((q.x * d.x + q.y * d.y) / std::max(0.01f, d.x * d.x + d.y * d.y), 0.f, 1.f);
              return dist(l.a + d * u, {x, z}) < l.half + 0.1f;
            })) continue;
        t.height *= 0.6f;
      } else continue;
      if (w.buildingAt(x, z, 0.6f) >= 0 || w.atCaveMouth(x, z, 0.f)) continue;
      t.y = w.surfaceAt(x, z);
      if (t.y < 0.25f) continue;
      out.add(t);
    }
}

// Crops and meadows as they look from afar. The density and the colours follow plantTufts().
FoliageRenderer::Field WorldRenderer::sowField(int px, int py) const {
  const World& w = *world_;
  const Vector3 origin{(float)(px * kTreePatch) * w.cell, 0, (float)(py * kTreePatch) * w.cell};
  std::vector<FoliageRenderer::Card> cards;
  std::vector<int> houses;
  const float half = w.cell * kTreePatch * 0.5f;
  w.buildingsNear(origin.x + half, origin.z + half, half * 1.5f + 20.f, houses);
  for (int cy = std::max(0, py * kTreePatch); cy < std::min(w.S, (py + 1) * kTreePatch); ++cy)
    for (int cx = std::max(0, px * kTreePatch); cx < std::min(w.S, (px + 1) * kTreePatch); ++cx) {
      const size_t i = (size_t)cy * w.S + cx;
      const uint8_t bio = w.biome[i];
      if (bio != B_Grass && bio != B_Forest && bio != B_Farm) continue;
      const CropLook& c = cropLook(bio == B_Farm ? fieldLook(i) : (uint8_t)FL_none);
      const bool corn = bio == B_Farm && c.plant != PL_grass && c.plant != PL_bush;
      if (bio == B_Farm && c.share < 0.05f) continue;
      const int n = std::max(1, (int)std::lround(w.cell / (corn ? 2.5f : (bio == B_Farm ? 3.6f : 4.4f))));
      const float step = w.cell / (float)n;
      for (int k = 0; k < n * n; ++k) {
        const uint64_t h = hash2(cx * 64 + k % n, cy * 64 + k / n, 2025);
        const float a = (float)(h & 1023) / 1023.f, b = (float)((h >> 10) & 1023) / 1023.f, q = (float)((h >> 20) & 1023) / 1023.f, own = (float)((h >> 30) & 1023) / 1023.f;
        const float x = ((float)cx * w.cell) + ((float)(k % n) + a) * step, z = ((float)cy * w.cell) + ((float)(k / n) + b) * step;
        const float patch = tileNoise(x / 9.f, z / 9.f, 1 << 20, 31), turn = (float)((h >> 40) & 1023) / 1023.f * PI;
        if (!corn && q > (bio == B_Forest ? 0.45f : (bio == B_Farm ? c.share : 0.45f + 0.6f * patch))) continue;
        if (!houses.empty() && w.buildingAt(x, z, 1.6f) >= 0) continue;
        const float y = w.surfaceAt(x, z);
        if (y < 0.25f) continue;
        const float high = bio == B_Farm ? c.low + (c.high - c.low) * (corn ? q : own * patch) : 0.16f + 0.42f * own * patch, wide = corn ? 1.75f : 1.0f + 0.5f * own;
        cards.push_back({x - origin.x, y, z - origin.z, high, std::cos(turn) * wide, std::sin(turn) * wide, corn ? c.tint * (0.90f + 0.2f * patch) : 0.80f + 0.30f * patch,
                         FoliageRenderer::kindOf(corn ? c.plant : PL_grass, own)});
      }
    }
  return FoliageRenderer::sow(cards, origin);
}

// Keeps the squares within reach sown: the near ones at once, the others a few per frame, nearest first.
void WorldRenderer::growFields(const Vector3& cam) {
  const float size = world_->cell * kTreePatch, reach = tune.fieldRadius;
  struct Bare { float d; int px, py; };
  std::vector<Bare> bare;
  for (int py = (int)std::floor((cam.z - reach) / size); py <= (int)std::floor((cam.z + reach) / size); ++py)
    for (int px = (int)std::floor((cam.x - reach) / size); px <= (int)std::floor((cam.x + reach) / size); ++px) {
      const float d = std::hypot(((float)px + 0.5f) * size - cam.x, ((float)py + 0.5f) * size - cam.z);
      if (d < reach + size * 0.71f && !fields_.count(patchKey(px, py))) bare.push_back({d, px, py});
    }
  std::sort(bare.begin(), bare.end(), [](const Bare& a, const Bare& b) { return a.d < b.d; });
  for (size_t i = 0; i < bare.size() && (i < 2 || bare[i].d < 450.f); ++i) fields_[patchKey(bare[i].px, bare[i].py)] = sowField(bare[i].px, bare[i].py);
  for (auto it = fields_.begin(); it != fields_.end();) {
    const Vec2 mid = patchMiddle(it->first, size);
    if (std::hypot(mid.x - cam.x, mid.y - cam.z) < reach + size * 2.f) { ++it; continue; }
    FoliageRenderer::clear(it->second);
    it = fields_.erase(it);
  }
}

void WorldRenderer::clearFields() {
  for (auto& [key, f] : fields_) FoliageRenderer::clear(f);
  fields_.clear();
}

// ---------------------------------------------------------------- world draw

// Turns what somebody does and how far they came since the last frame into a pose.
void WorldRenderer::animate(Motion& a, FigureRenderer::Person& p, FigureMotion m, float yaw, float dt, bool walking) {
  if (p.lying) {
    a = {};
    p.pose = poseFor(m);
    return;
  }
  const bool fresh = !a.seen;
  const float dx = p.pos.x - a.x, dz = p.pos.z - a.z, step = std::sqrt(dx * dx + dz * dz);
  if (fresh) a.yaw = yaw;
  a.seen = true, a.x = p.pos.x, a.z = p.pos.z;
  const bool jumped = fresh || step > (walking ? 20.f : 3.f);  // put somewhere else, not walked there (walkers go far in a frame at 32x)
  if (dt > 0.f) {
    const float v = jumped ? 0.f : std::min(step / dt, 8.f);
    a.speed += (v - a.speed) * std::min(1.f, dt * 12.f);
  }
  if (m.act == FigureAct::Climb) {  // hand over hand; backwards on the way down
    const float up = p.pos.y - a.y, along = std::sqrt(step * step + up * up);
    if (!jumped) a.stride = std::fmod(a.stride + (up < 0.f ? -1.f : 1.f) * along * 2.f * PI / 1.25f, 2.f * PI);
  } else if (a.speed > 0.25f) {
    m.act = FigureAct::Walk;
  }
  a.y = p.pos.y;
  float face = yaw, dir = 1.f;
  if (m.act == FigureAct::Walk) {
    if (!jumped && step > 0.002f) {
      const float way = std::atan2(dz, dx);
      if (p.look >= 0 || std::cos(way - yaw) > -0.2f) face = way;
      else dir = -1.f, face = way + PI;  // stepping backwards
    } else {
      face = a.face;
    }
    if (jumped || a.speed <= 0.25f) a.stride += strideAdvance(1.4f * dt, 1.4f);
    else a.stride += dir * strideAdvance(step, a.speed);
    a.stride = std::fmod(a.stride, 2.f * PI);
  }
  if (fresh) face = yaw;
  a.face = face;
  a.yaw = turnTo(a.yaw, face, dt * 10.f);
  m.stride = a.stride;
  m.speed = std::max(1.4f, a.speed);
  const FigurePose want = poseFor(m);
  if (fresh) a.pose = want;
  else a.pose.blendTo(want, dt * (m.act == FigureAct::Walk ? 18.f : 11.f));
  p.pose = a.pose;
  p.yaw = a.yaw;
}

Vector3 WorldRenderer::addFighter(FigureRenderer::Person& p, FightPose& f, const Motion& a) {
  p.yaw = f.yaw;
  p.toolInHand = false;  // App draws the weapon in the hand
  poseSwordArm(p.pose, f.hand, f.turn, a.speed <= 0.25f);
  f.drawn = p.visible;
  return f.grip = figures_.add(p);
}

// What somebody does on an expedition (sim/expeditions.h).
static void poseCamper(const Sim& sim, const Agent& a, const Body& body, const Expeditions::Member& who, FigureMotion& m, FigureRenderer::Person& p) {
  const Expeditions::Party& party = *sim.expeditions.of(a);
  const bool camped = party.stage >= Expeditions::Party::Setting && party.stage < Expeditions::Party::Returning;
  p.pack = Outfitters::carries(a, Outfitters::gearOf(sim, "backpack")) && (!camped || who.deed == Expeditions::Waits);  // else it lies in the tent
  if (body.climbing()) {
    m.act = FigureAct::Climb;
    // parallel to the rock, and a little way off it
    const World& w = sim.world;
    const float c = std::cos(body.yaw), s = std::sin(body.yaw), px = body.pos.x, pz = body.pos.y;
    const float rise = (w.surfaceAt(px + c * 0.9f, pz + s * 0.9f) - w.surfaceAt(px - c * 0.6f, pz - s * 0.6f)) / 1.5f, slope = std::atan(std::max(0.f, rise));
    p.lean = 0.92f * (PI * 0.5f - slope);
    p.pos.x -= std::sin(slope) * 0.30f * c, p.pos.y += std::cos(slope) * 0.30f, p.pos.z -= std::sin(slope) * 0.30f * s;
    return;
  }
  if (!body.arrived || body.walking) return;
  switch (who.deed) {
    case Expeditions::Digs: m.act = FigureAct::Dig; break;
    case Expeditions::Searches: m.act = p.toolInHand ? FigureAct::Dig : FigureAct::Reap; break;
    case Expeditions::Gathers: case Expeditions::Packs: case Expeditions::Forages: m.act = FigureAct::Reap; break;
    case Expeditions::Pitches: m.act = FigureAct::Hammer, m.legs = 2; break;
    case Expeditions::Lights: m.act = FigureAct::Fine, m.legs = 2; break;
    case Expeditions::Cooks: m.act = FigureAct::Stir, m.legs = 2; break;
    case Expeditions::Eats: m.act = FigureAct::Eat, m.legs = 1; break;
    case Expeditions::Sits: m.act = FigureAct::Stand, m.legs = 1; break;
    default: break;
  }
}

// And of those who dig for gold (sim/goldfields.h).
static void poseDigger(const Sim& sim, const Agent& a, const Body& body, const Goldfields::Member& who, FigureMotion& m) {
  if (!body.arrived || body.walking) return;
  if (sim.gold.fighting(a)) return void(m.act = FigureAct::Drill);
  switch (who.deed) {
    case Goldfields::Searches: m.act = &who == &sim.gold.of(a)->who[0] ? FigureAct::Chop : FigureAct::Dig; break;
    case Goldfields::Mines: m.act = FigureAct::Chop; break;
    case Goldfields::Gathers: case Goldfields::Packs: case Goldfields::Loads: m.act = FigureAct::Reap; break;
    case Goldfields::Pitches: m.act = FigureAct::Hammer, m.legs = 2; break;
    case Goldfields::Lays: m.act = FigureAct::Fine, m.legs = 2; break;
    case Goldfields::Cooks: m.act = FigureAct::Stir, m.legs = 2; break;
    case Goldfields::Eats: m.act = FigureAct::Eat, m.legs = 1; break;
    case Goldfields::Sits: m.act = FigureAct::Stand, m.legs = 1; break;
    case Goldfields::Oversees: m.act = sim.minute() / 6 % 3 ? FigureAct::Stand : FigureAct::Talk; break;
    default: m.act = FigureAct::Stand; break;
  }
}

// Who they are, rather than what they do: sex, age and what they have from their parents.
static constexpr uint32_t kChildMotion = 0x80000000u;  // agents and children share one table of motions

static void setKin(FigureRenderer::Person& f, const Sim& sim, PersonId who) {
  const Person& p = sim.families.person(who);
  f.seed = p.id;
  f.woman = p.woman;
  f.age = sim.families.age(p.id);
  f.skin = p.skin;
  f.build = p.build;
  f.hair = p.hairShown();
}

// Those aboard a boat have no Body (sim/crowd.h): they go where she goes.
void WorldRenderer::drawCrews(const Sim& sim, const Camera3D& cam, float timeSec, float night) {
  for (const Boat& b : sim.fishery.boats) {
    if (!b.out || !b.sails || dist(b.beach, {cam.position.x, cam.position.z}) > creatures.radius + 260.f) continue;
    const Boat::Place at = b.where(minuteOfDay);
    if (at.stage == Boat::Ashore) continue;
    const float water = std::max(0.f, sim.world.surfaceAt(at.pos.x, at.pos.y)) + kBoatDraught;
    for (size_t i = 0; i < b.crew.size(); ++i) {
      const Agent& a = sim.agents[(size_t)b.crew[i]];
      if (!a.alive || !a.aboard || (int)a.occ >= figures_.lookCount()) continue;
      FigureRenderer::Person p;
      p.look = a.occ;
      setKin(p, sim, a.person);
      const Vec2 s = b.seat(at, (int)i);
      p.distance = dist(s, {cam.position.x, cam.position.z});
      if (p.distance > creatures.radius) continue;
      FigureMotion m;
      m.time = timeSec + (float)(i / 2) * 0.15f;  // the oars keep time
      const bool hauls = at.stage == Boat::Fishing && i % 3 != 2, helm = at.stage != Boat::Fishing && i + 1 == b.crew.size();
      m.act = hauls ? FigureAct::Haul : (at.stage != Boat::Fishing && !helm ? FigureAct::Row : FigureAct::Stand);
      if (hauls) m.time += (float)(a.id % 97) * 0.4f;
      p.pose = poseFor(m);
      p.yaw = hauls ? at.yaw + (i % 2 ? PI * 0.5f : -PI * 0.5f) : (at.stage != Boat::Fishing && !helm ? at.yaw + PI : at.yaw);  // rowers look astern
      p.pos = {s.x, water + 0.30f, s.y};
      if (!hauls) {  // on the benches
        p.pose.grounded = false, p.pose.lift = -0.36f;
        for (int leg : {FB_thighL, FB_thighR}) p.pose.j[leg] = {1.38f, 0.10f, 0.f}, p.pose.j[leg + 1].swing = -1.20f, p.pose.j[leg + 2].swing = 0.05f;
      }
      p.toolInHand = hauls;
      p.tool = FigureRenderer::toolIndex("line");
      if (p.distance > FigureRenderer::kPlain) figures_.addPlain(p, 0.f);
      else figures_.add(p);
      ++npcsDrawn;
    }
    if (night > 0.25f) lamps_.carry({at.pos.x + std::cos(at.yaw) * 2.3f, water + 1.35f, at.pos.y + std::sin(at.yaw) * 2.3f});  // a lantern at the mast
  }
}

// Some of the crew of the spice ship, on deck. They belong to no town and have no Agent.
void WorldRenderer::drawSailors(const Sim& sim, const Camera3D& cam, float timeSec) {
  const Harbour::Place at = sim.harbour.where((float)(sim.minute() - sim.minute() % Sim::kMinutesPerDay) + minuteOfDay);
  const int look = sim.jobs.occIndex("mariner");
  if (!at.here || look < 0 || look >= figures_.lookCount() || dist(at.pos, {cam.position.x, cam.position.z}) > creatures.radius) return;
  struct Spot { float x, y, z, turn; };
  static const Spot kSpots[] = {{-9.2f, 3.77f, 0.3f, 0.f}, {-6.6f, 3.77f, -1.5f, -1.5f}, {8.0f, 3.37f, 0.6f, 0.2f}, {3.6f, 1.27f, 1.9f, 1.5f}, {-2.2f, 1.27f, -1.8f, -1.6f}, {2.4f, 1.27f, -1.2f, 2.6f}, {-1.9f, 1.27f, 1.3f, 0.8f}};
  const float c = std::cos(at.yaw), s = std::sin(at.yaw);
  for (size_t i = 0; i < std::size(kSpots); ++i) {
    const Spot& q = kSpots[i];
    FigureRenderer::Person p;
    p.look = look;
    p.seed = (uint32_t)(90001 + 37 * i);
    p.age = 22.f + 5.f * (float)i;
    p.skin = 0.5f + (float)(i % 4);
    p.pos = {at.pos.x + c * q.x - s * q.z, q.y, at.pos.y + s * q.x + c * q.z};
    p.distance = dist({p.pos.x, p.pos.z}, {cam.position.x, cam.position.z});
    p.yaw = at.yaw + q.turn;
    FigureMotion m;
    m.time = timeSec + 3.7f * (float)i;
    m.act = at.sailing && i > 2 ? FigureAct::Haul : FigureAct::Stand;
    p.pose = poseFor(m);
    if (p.distance > FigureRenderer::kPlain) figures_.addPlain(p, 0.f);
    else figures_.add(p);
    ++npcsDrawn;
  }
}

void WorldRenderer::drawWorld(const Camera3D& cam, Sim& sim, const Crowd& crowd, float timeSec, float dayFactor, bool drawPlayer, Vec2 playerPos) {
  refreshFarmland(sim.farmland), refreshWoods(sim.woodland);
  if (!ready_ || !world_) return;
  const World& w = *world_;
  spritesDrawn = chunksDrawn = woodsDrawn = treesDrawn = buildingsDrawn = npcsDrawn = 0;

  const float hour = sim.hour() + sim.minuteOfHour() / 60.f;
  SceneLight& light = light_;
  light = SceneLight::forHour(hour, dayFactor);
  Color skyTop, skyHor;
  skyColors(dayFactor, hour, &skyTop, &skyHor);
  const Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
  const Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, Vector3{0, 1, 0}));
  const float aspect = (float)GetScreenWidth() / (float)std::max(1, GetScreenHeight());
  light.cam = cam.position;
  light.viewProj = MatrixMultiply(MatrixLookAt({0, 0, 0}, fwd, cam.up), MatrixPerspective(cam.fovy * DEG2RAD, aspect, 0.4f, kNearSceneFar));  // raymath order: view, then projection
  light.fog = toVec(skyHor);
  light.fogNear = tune.fogNear, light.fogFar = tune.terrainFar;
  light.time = timeSec;
  light.mist.y = std::clamp(w.heightAt(cam.position.x, cam.position.z), 0.f, 45.f);  // from the hills one looks down on it
  const int camBuilding = w.insideOf(cam.position.x, cam.position.z);
  const bool camInside = camBuilding >= 0;
  const int camFloor = camInside && cam.position.y > floorLevel(w.buildings[(size_t)camBuilding], 1) ? 1 : 0;
  int camCave = -1;
  w.standingAt(cam.position.x, cam.position.z, cam.position.y, 0, &camCave);
  inCave_ = camCave >= 0;
  if (inCave_) light.inside = CaveRenderer::dark();
  shadows_.aim(light);
  shade_.update(light);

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

  // Whether a ball around a point (relative to the camera) can be on screen.
  const Vector3 camUp = Vector3CrossProduct(right, fwd);
  const float tanV = std::tan(cam.fovy * DEG2RAD * 0.5f), tanH = tanV * aspect, slackV = std::sqrt(1.f + tanV * tanV), slackH = std::sqrt(1.f + tanH * tanH);
  auto inView = [&](const Vector3& c, float r) {
    const float ahead = Vector3DotProduct(c, fwd);
    return ahead > -r && std::fabs(Vector3DotProduct(c, right)) < ahead * tanH + r * slackH && std::fabs(Vector3DotProduct(c, camUp)) < ahead * tanV + r * slackV;
  };

  // What is in sight, all around, and how big it is: this decides how much of it is drawn.
  pixels_ = (float)GetRenderHeight() * 0.5f / tanV;
  sight_.look(camx, cam.position.y, camz, tune.landFar);
  squaresSeen = (int)sight_.seen().size();
  const float treePer = pixels_ / tune.treePixels, treesEnd = std::min(14.f * treePer, tune.treeFar * 0.95f);  // where a tree of 14 m vanishes
  const float treesNear = FoliageRenderer::kFlat + FoliageRenderer::kFlatBlend;

  // trees, bushes and grass
  foliage_.begin(cam.position);
  // where birds can sit, in view or not
  perches.clear();
  auto perch = [&](const Planted& t) {
    const float seat = t.kind == PL_oak ? 0.93f : (t.kind == PL_birch ? 0.95f : (t.kind == PL_pine ? 0.985f : (t.kind == PL_bush ? 0.80f : 0.f)));  // share of the height
    if (seat > 0.f && std::hypot(t.x - camx, t.z - camz) < wild::Birds::kForget) perches.push_back({{t.x, t.z}, t.y + t.height * seat, t.kind == PL_bush});
  };
  auto plant = [&](const Planted& t, float reach, bool sinks = true) {
    const float dx = t.x - camx, dz = t.z - camz, d = std::sqrt(dx * dx + dz * dz);
    if (d > reach) return false;
    // those near by may still throw a shadow into the picture; grass has none
    if ((d > ShadowMaps::radius(1) || t.kind == PL_grass) && !inView({dx, t.y + t.height * 0.5f - cam.position.y, dz}, t.height)) return false;
    const float grow = sinks ? clampf((reach - d) / (reach * 0.12f), 0.f, 1.f) : 1.f;  // rises at the edge of sight instead of popping up
    foliage_.add(t.kind, {t.x, t.y, t.z}, t.height * grow, (float)(t.key % 6283) * 0.001f, t.tint, (uint32_t)(t.key >> 16));
    return true;
  };
  // Calls `each` for the plants of all patches in reach. Patches are planted once and kept while they are near;
  // those just out of reach are planted ahead, one per frame.
  auto eachPatch = [&](PatchMap& patches, float size, float reach, void (WorldRenderer::*make)(Patch&, int, int) const, auto each) {
    const float ahead = reach + size, half = size * 0.5f;
    bool spare = true;
    for (int py = (int)std::floor((camz - ahead) / size); py <= (int)std::floor((camz + ahead) / size); ++py)
      for (int px = (int)std::floor((camx - ahead) / size); px <= (int)std::floor((camx + ahead) / size); ++px) {
        const float mx = ((float)px + 0.5f) * size - camx, mz = ((float)py + 0.5f) * size - camz;
        const float d = std::hypot(std::max(0.f, std::fabs(mx) - half), std::max(0.f, std::fabs(mz) - half));  // to its nearest point
        if (d > ahead) continue;
        const int64_t key = patchKey(px, py);
        auto it = patches.find(key);
        if (it == patches.end()) {
          if (d > reach && !spare) continue;
          if (d > reach) spare = false;
          it = patches.emplace(key, Patch{}).first;
          (this->*make)(it->second, px, py);
        }
        const Patch& p = it->second;
        if (d > reach || p.plants.empty()) continue;
        if (d > ShadowMaps::radius(1) && (!inView({mx, (p.low + p.high) * 0.5f - cam.position.y, mz}, half * 1.42f + (p.high - p.low) * 0.5f) || !sight_.seesAny(mx + camx, mz + camz, half * 0.98f))) continue;
        for (const Planted& t : p.plants) each(t);
      }
    // forget those left behind
    const float gone = ahead + size * 2.f;
    if ((float)patches.size() > 4.f * gone * gone / (size * size))
      for (auto it = patches.begin(); it != patches.end();) {
        const Vec2 mid = patchMiddle(it->first, size);
        it = std::max(std::fabs(mid.x - camx), std::fabs(mid.y - camz)) > gone ? patches.erase(it) : std::next(it);
      }
  };
  eachPatch(trees_, w.cell * kTreePatch, treesNear, &WorldRenderer::plantTrees, [&](const Planted& t) { treesDrawn += plant(t, treesNear, false); });
  for (const auto& [key, patch] : trees_) {
    const float size = w.cell * kTreePatch;
    if (dist(patchMiddle(key, size), {camx, camz}) > wild::Birds::kForget + size) continue;
    for (const Planted& t : patch.plants) perch(t);
  }

  // garden trees in the towns
  for (const Settlement* place : w.places()) {
    const Settlement& s = *place;
    if (dist(s.center, {camx, camz}) > s.radius * 1.6f + treesNear) continue;
    for (auto& t : s.trees) {
      if (dist(t, {camx, camz}) > treesNear) continue;
      const Planted tree = gardenTree(w, t);
      perch(tree);
      treesDrawn += plant(tree, treesNear, false);
    }
  }
  // the woods beyond
  std::vector<const FoliageRenderer::Field*> woodsNear, woodsFar;
  if (!camInside && !inCave_) {
    const float size = w.cell * kTreePatch * kGrove, half = size * 0.5f;
    for (const int64_t key : growGroves(cam.position, std::min(20.f * treePer, tune.treeFar), sim.pool)) {
      const auto it = groves_.find(key);
      if (it == groves_.end() || !it->second.count) continue;
      const FoliageRenderer::Field& f = it->second;
      const Vec2 mid = patchMiddle(key, size);
      const float mx = mid.x - camx, mz = mid.y - camz;
      if (!inView({mx, (f.low + f.high) * 0.5f - cam.position.y, mz}, size * 0.71f + (f.high - f.low) * 0.5f)) continue;
      const float least = std::hypot(std::max(0.f, std::fabs(mx) - half), std::max(0.f, std::fabs(mz) - half)), most = std::hypot(std::fabs(mx) + half, std::fabs(mz) + half);
      if (most < FoliageRenderer::kFlat) continue;
      if (least < kNearSceneFar) woodsNear.push_back(&f);
      if (most > kFarSceneNear) woodsFar.push_back(&f);
      woodsDrawn += f.count;
    }
  }

  // grass, corn and stones: thinner and thinner further off, so that the meadow has no edge
  const float tuftNear = std::min(kTuftFull, tune.grassRadius);
  eachPatch(tufts_, kTuftStep * kTuftPatch, tune.grassRadius, &WorldRenderer::plantTufts, [&](const Planted& t) {
    const float u = (float)((t.key >> 36) & 1023) / 1023.f;
    plant(t, tuftNear + (tune.grassRadius - tuftNear) * (t.kind == PL_corn || t.kind == PL_green_corn ? 0.5f + 0.5f * u : u));
  });
  foliage_.upload();
  // ... where whole meadows and corn fields take over
  growFields(cam.position);
  std::vector<const FoliageRenderer::Field*> fields;
  for (const auto& [key, f] : fields_) {
    const float size = w.cell * kTreePatch;
    const Vec2 mid = patchMiddle(key, size);
    if (f.count && sight_.seesAny(mid.x, mid.y, size * 0.49f) && inView({mid.x - camx, (f.low + f.high) * 0.5f - cam.position.y, mid.y - camz}, size * 0.71f + (f.high - f.low) * 0.5f)) fields.push_back(&f);
  }

  // villagers
  const float dt = clampf(timeSec - lastTime_, 0.f, 0.1f);
  lastTime_ = timeSec;
  lamps_.update(sim, crowd, cam.position, camBuilding, camFloor, light, dt);
  figures_.begin(cam.position);
  if (motion_.size() > 12000) motion_.clear();
  // People in other houses, and those outside while the camera is in a house, are only seen through the front door.
  const Doorway::P3 eye{camx, cam.position.y, camz};
  std::optional<Doorway> ownDoor;
  if (camInside) ownDoor.emplace(w.buildings[(size_t)camBuilding], eye);
  // where their shadows may fall; beyond 40 m nobody out of sight throws one
  const bool sunlit = Vector3Length(light.sun) > 0.01f;
  const Vector3 cast = Vector3Scale(light.sunDir, sunlit ? -40.f : 0.f);
  auto throughDoors = [&](int building, const Doorway::P3& at, float r, const Doorway::P3& move) {
    if (building == camBuilding) return true;
    if (ownDoor && !ownDoor->shows(at, r, move)) return false;
    if (building < 0) return true;
    const Doorway door(w.buildings[(size_t)building], eye);
    return door.looksIn() ? door.shows(at, r, move) : door.touches(at, r);
  };
  std::vector<int> looked;  // sellers with somebody before their table
  for (const Body& b : crowd.bodies())
    if (const Agent& a = sim.agents[(size_t)b.agent]; a.browses >= 0 && a.loc == LOC_plaza && b.arrived) looked.push_back(a.browses);
  {
    for (auto& body : crowd.bodies()) {
      const Agent& a = sim.agents[(size_t)body.agent];
      if (!a.alive) continue;
      const float px = body.pos.x, pz = body.pos.y;
      float dx = px - camx, dz = pz - camz;
      float d2 = dx * dx + dz * dz;
      if (d2 > tune.npcRadius * tune.npcRadius) continue;
      if (a.inCombat && a.lying) continue;  // knocked out in a fight: one of `downed`
      if (body.arrived && a.activity == ACT_sleep && !body.lying) continue;
      const bool indoors = body.building >= 0;
      const Expeditions::Member* camper = a.fetching && !indoors ? sim.expeditions.memberOf(a) : nullptr;  // on an expedition
      const Goldfields::Member* digger = a.fetching && !indoors && !camper ? sim.gold.memberOf(a) : nullptr;  // or out for gold
      if (body.lying && !indoors && ((!camper && !digger) || d2 > FigureRenderer::kPlain * FigureRenderer::kPlain)) continue;
      if (indoors && d2 > tune.interiorRadius * tune.interiorRadius) continue;  // hidden by the walls
      if (body.floor > 0 && !upstairsShown(w.buildings[(size_t)body.building], cam.position)) continue;
      if ((int)a.occ >= figures_.lookCount()) continue;
      const float ground = indoors ? w.groundAt(px, pz, body.floor) : w.surfaceAt(px, pz) - 0.02f;
      const float hgt = 1.82f;
      const bool chatting = !body.walking && (body.chatWith >= 0 || (a.chatUntil > sim.minute() && a.chatWith == 0));  // with a neighbour or the player

      FigureRenderer::Person p;
      p.look = a.occ;
      setKin(p, sim, a.person);
      p.unarmoured = !sim.arms.dressed(sim, a);
      const int house = sim.nobility.houseOf(sim, a);
      if (house >= 0) p.livery = sim.nobility.houses[(size_t)house].colour;
      p.shabby = std::min(1.f, sim.clothes.worn(sim, a) * (a.secondHand ? 0.7f : 0.55f) + (a.secondHand ? 0.3f : 0.f));
      p.pos = {px, ground, pz};
      p.distance = std::sqrt(d2);
      p.visible = d2 < 9.f || inView({dx, ground + 1.f - cam.position.y, dz}, 2.5f);
      if (!p.visible && d2 > 40.f * 40.f) continue;
      const bool guard = light.night > 0.4f && a.fetching && sim.rustlers.guardOf(a) && Outfitters::carries(a, Outfitters::gearOf(sim, "lanterns"));  // a sellsword by a herd
      const bool carriesLight = guard || (light.night > 0.4f && a.patrolDuty && sim.onShift(a));  // which may shine where they are not seen
      if (!carriesLight && !fighting.count(body.agent)) {
        const Doorway::P3 middle{px, ground + 1.f, pz};
        if (!throughDoors(body.building, middle, 2.5f, {cast.x, cast.y, cast.z})) continue;
        p.visible = p.visible && throughDoors(body.building, middle, 2.5f, {0, 0, 0});
        if (!p.visible && !sunlit) continue;
      }
      p.indoors = indoors;
      if (p.distance > FigureRenderer::kPlain && !fighting.count(body.agent)) {
        p.yaw = body.yaw;
        p.lantern = carriesLight && sim.jobs.occ(a.occ).shift != SHIFT_lamps;
        figures_.addPlain(p, body.walking ? timeSec * 6.f + (float)(a.id % 63) * 0.1f : 0.f);
        if (p.lantern) lamps_.carry({px, ground + 0.75f, pz});
        ++npcsDrawn;
        continue;
      }
      FigureMotion m;
      m.time = timeSec + (float)(a.id % 997) * 0.77f;
      m.carry = figures_.carry(a.occ);
      p.toolInHand = m.carry != 0;
      if (body.arrived) switch (a.activity) {  // animate() makes those on their way walk
        case ACT_eat: case ACT_drink: m.act = FigureAct::Eat, p.toolInHand = false; break;
        case ACT_pray: m.act = FigureAct::Pray, p.toolInHand = false; break;
        case ACT_social: m.act = FigureAct::Talk; break;
        case ACT_study: m.act = FigureAct::Fine, p.toolInHand = false; break;
        case ACT_work: case ACT_train:
          if (a.loc == LOC_work || a.activity == ACT_train) m.act = figures_.workAct(a.occ), p.toolInHand = true;
          if (const Task* t = sim.taskOf(a); t && a.loc == LOC_work && a.activity == ACT_work && !t->tool.empty())
            p.tool = FigureRenderer::toolIndex(t->tool), m.act = FigureRenderer::toolUse(t->tool);
          if (const Task* t = sim.taskOf(a); t && t->gathers() && a.loc == LOC_work && a.activity == ACT_work) m.act = FigureAct::Reap, p.toolInHand = false;  // bent over the plants
          if (a.loc == LOC_work && a.activity == ACT_work && (a.hallDay || a.workAt == AT_patients)) {  // no tools: papers and talk, or a hand on the sick
            m.act = a.workAt == AT_patients ? FigureAct::Reach : (a.id & 1 ? FigureAct::Fine : FigureAct::Talk);
            p.toolInHand = false;
          }
          if (a.fetching && sim.elders.helping(a)) m.act = FigureAct::Hammer, p.tool = FigureRenderer::toolIndex("tools"), p.toolInHand = true;
          break;
        default: break;
      }
      const bool lighter = sim.jobs.occ(a.occ).shift == SHIFT_lamps, onDuty = !indoors && a.patrolDuty && sim.onShift(a);
      if (lighter) {
        p.toolInHand = onDuty;
        // the pole goes up while the wick takes, and comes down before the walk to the next lantern
        if (onDuty && a.lampAt >= 0 && !body.walking && body.arrived) m.act = FigureAct::Reach;
      } else if (onDuty && light.night > 0.4f) {
        p.lantern = p.toolInHand = true, m.carry = 0;  // the night watch
      }
      m.drunk = std::clamp((a.drunk - 25.f) / 60.f, 0.f, 1.f);
      const Held held = heldBy(sim, a, body);
      if (held.busy) {
        p.toolInHand = held.model >= 0;
        if (p.toolInHand) p.tool = held.model, m.carry = held.carry;
        if (a.loc == LOC_work) m.act = FigureAct::Stand;
        if (camper) poseCamper(sim, a, body, *camper, m, p);
        if (digger) poseDigger(sim, a, body, *digger, m);
        if (const Goldfields::Minting* k = a.fetching && indoors ? sim.gold.mintingOf(a) : nullptr; k && body.arrived && !body.walking && k->step >= Goldfields::Minting::Smelting) m.act = k->step == Goldfields::Minting::Smelting ? FigureAct::Stir : FigureAct::Hammer;
        if (body.arrived && !body.walking && a.fetching && sim.gold.raidOf(a)) m.act = sim.gold.fighting(a) ? FigureAct::Drill : FigureAct::Stand, m.legs = sim.gold.fighting(a) ? 0 : 2;
        if (const Foraging::Trip* t = a.fetching ? sim.foraging.of(a) : nullptr; t && t->until && body.arrived && !body.walking) m.act = FigureAct::Reap;  // bent over the plants
        if (a.fetching && sim.dairy.roundOf(body.agent) && !body.walking) m.act = FigureAct::Stand;
        if (body.arrived && sim.rustlers.fighting(a)) m.act = FigureAct::Drill;
        else if (guard) p.lantern = p.toolInHand = true, m.carry = 0;
        if (a.fetching && body.arrived && !body.walking && !indoors && sim.dairy.milkingNow(body.agent)) m.act = FigureAct::Milk;
      }
      const bool begs = sim.jobs.occ(a.occ).begs && a.loc == LOC_work && body.arrived && !body.walking && !indoors;
      if (begs) m.act = FigureAct::Beg, p.toolInHand = false;
      const uint8_t act = sim.jobs.occ(a.occ).performs;
      const Show* show = act != PF_none && a.onStage && body.arrived ? sim.shows.of(body.agent) : nullptr;
      if (act != PF_none) {
        static const struct { FigureAct act; const char* tool; } kActs[PF_COUNT] = {{FigureAct::Stand, ""}, {FigureAct::Strum, "lute"}, {FigureAct::Pipe, "pipe"}, {FigureAct::Drum, "tabor"}, {FigureAct::Juggle, ""}, {FigureAct::Tell, ""}};
        const bool playing = show && show->playing(sim.minute()) && a.activity != ACT_eat && a.activity != ACT_drink;
        p.tool = FigureRenderer::toolIndex(kActs[act].tool);
        p.toolInHand = p.tool >= 0 && (playing || (show && act == PF_lute)) && !body.walking && !chatting;  // else it is in the bag
        if (playing) m.act = kActs[act].act;
        else if (a.activity == ACT_work && a.loc == LOC_work) m.act = FigureAct::Stand;
      }
      if (a.loc == LOC_work && a.workAt == AT_market && a.workB < 0 && !begs && !held.busy && body.arrived && !body.walking) {
        // They stand behind what they sell, put something straight now and then, and talk to those who come to look.
        const FoldTable* t = sim.tables.of(body.agent);
        const float beat = std::fmod(m.time, 23.f);
        const int laid = t ? sim.tables.laidOut(*t, sim.minute()) : 0;
        const bool busy = t && (laid < 18 || t->packs >= 0);
        const bool asked = t && std::find(looked.begin(), looked.end(), body.agent) != looked.end();
        m.act = busy ? FigureAct::Stir : asked ? (beat < 9.f ? FigureAct::Talk : FigureAct::Stand) : t && beat < 3.f ? FigureAct::Stir : FigureAct::Stand;
        if (t || m.act == FigureAct::Stir) p.toolInHand = false, m.carry = 0;
      }
      if (a.browses >= 0 && a.loc == LOC_plaza && body.arrived && !body.walking && !held.busy) m.act = std::fmod(m.time, 11.f) < 3.f ? FigureAct::Talk : FigureAct::Stand;
      p.pack = p.pack || (body.building < 0 && sim.tables.carries(a));  // the wares are on the back, the table under the arm
      if (a.activity == ACT_listen && body.arrived && a.listening >= 0) {
        const Show* s = sim.shows.of(a.listening);
        m.act = s && s->applause(sim.minute()) ? FigureAct::Clap : FigureAct::Stand;
        p.toolInHand = p.toolInHand && m.act == FigureAct::Stand;
      }
      const bool ploughs = !chatting && sim.ploughing(a) && sim.farmland.farms[(size_t)sim.farmland.farmAt(a.workB)].ploughman == (int)a.id;
      if (ploughs) m.act = FigureAct::Stand, p.toolInHand = false;
      if (!p.toolInHand) m.carry = 0;
      const bool cries = !body.walking && sim.thefts.crying(body.agent, sim.minute());  // for the watch
      const bool quarrel = cries || (body.chatWith >= 0 && body.quarrel);
      if (chatting || cries) m.act = quarrel ? FigureAct::Scold : FigureAct::Talk;
      if (a.tendUntil > sim.minute() && body.arrived && !body.walking) m.act = FigureAct::Reach, p.toolInHand = false, m.carry = 0;  // puts in a new candle
      if (held.sips) {
        if (!chatting && a.activity != ACT_eat) m.act = FigureAct::Drink;
      } else if (a.asks >= 0 && body.arrived && !chatting && std::fmod(m.time, 9.f) < 3.5f) {
        m.act = FigureAct::Call;  // a hand up for whoever carries the tray
      }
      if (a.deskUntil > sim.minute() && a.deskWith == a.id && body.arrived && !body.walking) m.act = FigureAct::Fine, p.toolInHand = true, p.tool = FigureRenderer::toolIndex("quills");  // writes what they agree on
      if (body.lying && (camper || digger)) {
        m.act = FigureAct::Lie, m.carry = 0;
        p.lying = p.sprawled = true, p.toolInHand = p.pack = false;
        p.pos.y = ground + 0.20f;
        p.yaw = body.yaw;
      } else if (body.lying) {
        // on the back under the covers, with the feet towards the middle of the room
        const Building& b = w.buildings[(size_t)body.building];
        const Room& rm = b.rooms[(size_t)std::clamp(body.room, 0, (int)b.rooms.size() - 1)];
        const bool back = b.toLocal(px, pz).y < (rm.v0 + rm.v1) * 0.5f;
        m.act = FigureAct::Lie, m.carry = 0;
        p.lying = true, p.toolInHand = false;
        p.pos.y = ground + 0.43f;
        p.yaw = b.rot + (back ? 0.f : PI);
      }
      animate(motion_[a.id], p, m, ploughs ? sim.rowYaw(a) : body.yaw, dt, body.walking);
      if (ploughs) {  // both hands on the plough
        for (const int arm : {FB_armR, FB_armL}) p.pose.j[arm] = {0.48f, 0.10f, 0.f}, p.pose.j[arm + 1].swing = 0.62f;
        p.pose.j[FB_chest].swing = 0.14f;
      }
      if (p.lantern) p.pose.j[FB_armR] = {0.04f, 0.22f, 0.f}, p.pose.j[FB_foreR] = {};  // held still while the rest walks
      auto fight = fighting.find(body.agent);
      if (fight != fighting.end()) addFighter(p, fight->second, motion_[a.id]);
      else {
        const Vector3 grip = figures_.add(p);
        if (p.lantern) lamps_.carry({grip.x, grip.y - 0.22f, grip.z});
        if (m.act == FigureAct::Milk && p.distance < 90.f) {
          static const int kPail = FigureRenderer::toolIndex("milk pail"), kStool = FigureRenderer::toolIndex("stool");
          const Vec2 h{px + std::cos(p.yaw) * 0.52f, pz + std::sin(p.yaw) * 0.52f}, back{px - std::cos(p.yaw) * 0.04f, pz - std::sin(p.yaw) * 0.04f};
          figures_.addProp(kPail, {h.x, w.surfaceAt(h.x, h.y), h.y}, p);
          figures_.addProp(kStool, {back.x, w.surfaceAt(back.x, back.y), back.y}, p);
        }
        if (begs && p.distance < 90.f) {
          static const int kBowl = FigureRenderer::toolIndex("hat with coins");
          const Vec2 h{px + std::cos(p.yaw) * 0.75f, pz + std::sin(p.yaw) * 0.75f};
          figures_.addProp(kBowl, {h.x, w.surfaceAt(h.x, h.y), h.y}, p);
        }
        if (show && p.distance < 90.f && !chatting) {
          static const int kBall = FigureRenderer::toolIndex("ball"), kHat = FigureRenderer::toolIndex("hat"), kCoins = FigureRenderer::toolIndex("hat with coins");
          const float c = std::cos(p.yaw), s = std::sin(p.yaw), hx = std::cos(a.yaw), hz = std::sin(a.yaw);
          if (m.act == FigureAct::Juggle)
            for (int k = 0; k < 3; ++k) {
              const Vector3 q = jugglerBall(m.time, k);
              figures_.addProp(kBall, {p.pos.x + c * q.x - s * q.z, p.pos.y + q.y, p.pos.z + s * q.x + c * q.z}, p);
            }
          if (const Vec2 h{px + hx * 1.1f - hz * 0.4f, pz + hz * 1.1f + hx * 0.4f}; !indoors) figures_.addProp(show->takings > 0.f ? kCoins : kHat, {h.x, w.surfaceAt(h.x, h.y), h.y}, p);
        }
      }
      ++npcsDrawn;
      if (body.lying) continue;
      if (idxBubbleMug_ >= 0 && a.asks >= 0 && body.arrived && body.chatWith < 0 && std::fmod(m.time, 9.f) < 3.5f) {
        const float bh = 0.40f;
        lamp(ground + hgt + 0.12f, bh, bh * atlas_->info(idxBubbleMug_).aspect, idxBubbleMug_, px, pz, 255, 255, 255, 40.f, 0.f);
      }
      // speech bubble while chatting; both speakers of a conversation share one colour
      if (idxBubble_ >= 0 && (body.chatWith >= 0 || cries)) {
        static const unsigned char kChatCol[12][3] = {{255, 122, 122}, {255, 176, 84}, {250, 226, 104}, {150, 226, 120}, {96, 214, 190}, {110, 180, 255},
                                                      {154, 148, 255}, {226, 134, 255}, {255, 140, 190}, {190, 210, 120}, {130, 200, 150}, {240, 160, 90}};
        const uint32_t lo = std::min<uint32_t>(a.id, (uint32_t)body.chatWith), hi = std::max<uint32_t>(a.id, (uint32_t)body.chatWith);
        const uint32_t pp = (lo * 2654435761u) ^ (hi * 40503u + 12345u);
        static const unsigned char kAngry[3] = {214, 40, 30};
        const unsigned char* cc = quarrel ? kAngry : kChatCol[pp % 12u];
        const SpriteInfo& bs = atlas_->info(idxBubble_);
        const float bh = 0.40f, bw = bh * bs.aspect;
        const float by = ground + hgt + 0.12f;
        lamp(by, bh, bw, idxBubble_, px, pz, cc[0], cc[1], cc[2], tune.bubbleRadius, 0.f);
        if (idxBubbleDots_[0] >= 0) {
          // typing dots, placed in the bubble's pixel frame so they sit exactly on its face; nudged toward the camera
          const float tx = cam.position.x - px, tz = cam.position.z - pz;
          const float tl = std::sqrt(tx * tx + tz * tz) + 1e-3f;
          const int df = (int)(timeSec * 3.6f + a.id * 0.41f) % 3;
          const SpriteInfo& ds = atlas_->info(idxBubbleDots_[df]);
          const float unit = bh / std::max(1.f, bs.uv.height);
          const float dh = ds.uv.height * unit, dw = ds.uv.width * unit;
          const float dTopFromBubbleTop = (std::fmod(ds.uv.y, (float)atlas_->slotH) - std::fmod(bs.uv.y, (float)atlas_->slotH)) * unit;   // dots row offset from the bubble top
          const float dCenterY = (by + bh) - dTopFromBubbleTop - dh * 0.5f;
          lamp(dCenterY - dh * 0.5f, dh, dw, idxBubbleDots_[df], px + tx / tl * 0.09f, pz + tz / tl * 0.09f, 255, 255, 255, tune.bubbleRadius, 0.f);
        }
      }
    }
  }

  for (const Child& c : crowd.children().all()) {
    if (c.abed) continue;
    const bool indoors = c.building >= 0;
    FigureRenderer::Person p;
    p.distance = dist(c.pos, {camx, camz});
    if (p.distance > (indoors ? tune.interiorRadius : tune.npcRadius)) continue;
    const Person& kid = sim.families.person(c.id);
    const int trade = std::max(sim.families.person(kid.father).trade, 0);
    p.look = trade < figures_.lookCount() ? trade : 0;
    setKin(p, sim, c.id);
    if (kid.house >= 0) p.livery = sim.nobility.houses[(size_t)kid.house].colour;
    p.pos = {c.pos.x, indoors ? w.groundAt(c.pos.x, c.pos.y, 0) : w.surfaceAt(c.pos.x, c.pos.y) - 0.02f, c.pos.y};
    p.visible = p.distance < 3.f || inView({c.pos.x - camx, p.pos.y + 0.6f - cam.position.y, c.pos.y - camz}, 1.5f);
    if (!p.visible && p.distance > 40.f) continue;
    const Doorway::P3 middle{c.pos.x, p.pos.y + 0.6f, c.pos.y};
    if (!throughDoors(c.building, middle, 1.8f, {cast.x, cast.y, cast.z})) continue;
    p.visible = p.visible && throughDoors(c.building, middle, 1.8f, {0, 0, 0});
    if (!p.visible && !sunlit) continue;
    p.indoors = indoors;
    p.toolInHand = false;
    p.yaw = c.yaw;
    ++npcsDrawn;
    if (p.distance > FigureRenderer::kPlain) {
      figures_.addPlain(p, c.walking ? timeSec * 8.f + (float)(c.id % 63) * 0.1f : 0.f);
      continue;
    }
    FigureMotion m;
    m.time = timeSec + (float)(c.id % 997) * 0.77f;
    m.act = c.talking && !c.walking ? FigureAct::Talk : FigureAct::Stand;
    animate(motion_[kChildMotion | c.id], p, m, c.yaw, dt, c.walking);
    figures_.add(p);
  }

  for (const Downed& f : downed) {
    const Agent& a = sim.agents[(size_t)f.agent];
    FigureRenderer::Person p;
    p.look = a.occ;
    setKin(p, sim, a.person);
    p.unarmoured = !sim.arms.dressed(sim, a);
    const int house = sim.nobility.houseOf(sim, a);
    if (house >= 0) p.livery = sim.nobility.houses[(size_t)house].colour;
    p.distance = dist(f.pos, {camx, camz});
    if (p.distance > tune.npcRadius || (int)a.occ >= figures_.lookCount()) continue;
    // on the back, the feet where they stood
    const Vec2 head{f.pos.x - std::cos(f.yaw) * 1.3f, f.pos.y - std::sin(f.yaw) * 1.3f};
    p.pos = {head.x, w.groundAt(f.pos.x, f.pos.y, f.floor) + 0.13f, head.y};
    p.yaw = f.yaw;
    p.lying = p.sprawled = true;
    p.toolInHand = false;
    FigureMotion m;
    m.act = FigureAct::Lie;
    p.pose = poseFor(m);
    p.pose.j[FB_armR] = {0.1f, 0.9f, 0.f}, p.pose.j[FB_armL] = {0.1f, 0.5f, 0.f};
    p.pose.j[FB_thighL].side = 0.25f, p.pose.j[FB_thighR].side = 0.12f;
    figures_.add(p);
    ++npcsDrawn;
  }

  drawCrews(sim, cam, timeSec, light.night);
  drawSailors(sim, cam, timeSec);

  // the player, seen from behind; in first person only the shadow
  {
    FigureRenderer::Person p;
    p.pos = {playerPos.x, sim.player.y, playerPos.y};
    p.distance = 1.f;
    p.visible = drawPlayer;
    p.indoors = camInside || sim.player.cave >= 0;
    FigureMotion m;
    m.time = timeSec;
    animate(playerMotion_, p, m, sim.player.yaw, dt);
    if (!sim.player.onGround) {  // in the air: knees up, arms out
      for (int side = 0; side < 2; ++side) {
        FigureJoint* leg = &p.pose.j[side ? FB_thighL : FB_thighR];
        leg[0].swing = side ? 0.65f : 0.15f, leg[1].swing = side ? -1.0f : -0.6f, leg[2].swing = -0.2f;
        p.pose.j[side ? FB_armL : FB_armR] = {0.25f, 0.55f, 0.f};
      }
    }
    auto fight = fighting.find(-1);
    if (fight != fighting.end()) addFighter(p, fight->second, playerMotion_);
    else figures_.add(p);
  }

  // smoke drifting from forge and engine-house chimneys
  if (idxSmoke_[0] >= 0) {
    for (int bi : smoky_) {
      const Building& b = w.buildings[(size_t)bi];
      if (dist({b.x, b.y}, {camx, camz}) > tune.smokeRadius) continue;
      const float fx = std::cos(b.rot), fz = std::sin(b.rot);
      const float px = -fz, pz = fx;
      float cu = -b.w * 0.29f, cv = -b.d * 0.27f;  // chimney position in the building frame
      if (b.spriteName == "brewhouse" || b.spriteName == "bakehouse") cu = b.w * 0.3f, cv = -b.d * 0.225f;
      if (b.yard)
        for (const Furniture& f : b.furniture)
          if (f.type == FU_clamp || f.type == FU_kiln) cu = f.u, cv = f.v;
      const float cxw = b.x + px * cu + fx * cv, czw = b.y + pz * cu + fz * cv;
      const float baseY = (b.rooms.empty() ? w.heightAt(b.x, b.y) - 0.35f + b.h : wallTop(b)) + 5.2f - (b.yard ? b.h + 1.8f : 0.f);
      for (int k = 0; k < 3; ++k) {
        float ph = hashFloat(bi * 7 + k, 3, 99);
        float t = std::fmod(timeSec * 0.16f + ph, 1.f);
        float sz = 1.3f + t * 3.4f;
        int shade = 236 - (int)(t * 70);
        int fr = ((int)(timeSec * 3.f + k) + k) & 1;
        lamp(baseY + t * 10.5f, sz, sz, idxSmoke_[fr >= 0 ? fr : 0], cxw + (ph - 0.5f) * 1.2f + t * 2.2f, czw + (ph - 0.5f) * 0.8f - t * 0.8f, shade, shade, shade + 4,
             tune.smokeRadius + 20.f, 0.f);
      }
    }
  }

  for (const Vector3& f : fires) {
    lamps_.carry(f);
    for (int k = 0; k < 3 && idxSmoke_[0] >= 0; ++k) {
      const float t = std::fmod(timeSec * 0.22f + (float)k / 3.f, 1.f);
      const int grey = 236 - (int)(t * 40);
      lamp(f.y + 0.4f + t * 5.f, 0.25f + t * 1.3f, 0.25f + t * 1.3f, idxSmoke_[k & 1], f.x + t * 1.2f, f.z - t * 0.5f, grey, grey, grey + 4, 400.f, 0.f);
    }
  }
  caves_.update(cam.position);
  caves_.light(lamps_, cam.position);
  if (sim.player.cave >= 0) {
    const float cy = std::cos(sim.player.yaw), sy = std::sin(sim.player.yaw);
    lamps_.torch({playerPos.x + cy * 0.5f + sy * 0.45f, sim.player.y + 1.35f, playerPos.y + sy * 0.5f - cy * 0.45f});
  }
  lamps_.finish(light, fwd);

  rlDrawRenderBatchActive();
  rlDisableBackfaceCulling();
  rlEnableDepthTest();
  refreshGoods(sim, cam.position);
  buildNear(sim, cam.position);
  notices_.refresh(sim, cam.position);

  // ---- shadow maps: the scene as the sun sees it
  if (Vector3Length(light.sun) > 0.01f) {
    Material mat = wallMat_;
    mat.shader = depthShader_.sh;
    for (int c = 0; c < kShadowCascades; ++c) {
      shadows_.begin(c);
      const float reach = ShadowMaps::radius(c) * 1.5f + 60.f;
      depthShader_.use(light, c);
      for (auto& z : zones_) {
        const float dx = z.cx - camx, dz = z.cz - camz, lim = reach + z.radius;
        if (dx * dx + dz * dz > lim * lim) continue;
        if (z.wall.vboId) DrawMesh(z.wall, mat, MatrixIdentity());
        if (z.roof.vboId) DrawMesh(z.roof, mat, MatrixIdentity());
      }
      notices_.drawShadow(mat);
      for (auto& [who, t] : tables_)
        if (t.built && dist2({t.frame.x, t.frame.y}, {camx, camz}) < 40.f * 40.f) DrawMesh(t.wood, mat, MatrixIdentity());
      for (auto& m : near_) DrawMesh(m, mat, MatrixIdentity());
      for (auto& m : shut_) DrawMesh(m, mat, MatrixIdentity());
#ifdef TEST_GOALS_MOBILE
      if (c == 0)  // whoever moves about casts a shadow close by only
#endif
      {
        figures_.drawShadow(light, c);
        beasts.drawShadow(light, c);
        creatures.drawShadow(light, c);
        birds.drawShadow(light, c);
      }
      foliage_.drawShadow(light, c);
    }
    shadows_.end(GetRenderWidth(), GetRenderHeight());
    rlEnableFramebuffer(smooth.target());
  }
  shadows_.bindTextures();
  shade_.bindTextures();
  lamps_.bindTextures();
  rlActiveTextureSlot(14);
  rlEnableTexture(detailTex_.id);
  rlActiveTextureSlot(15);
  rlEnableTexture(splatTex_.id);
  rlActiveTextureSlot(kCanopySlot);
  rlEnableTexture(canopyTex_.id);
  rlActiveTextureSlot(0);
  rlEnableDepthMask();

  auto hazy = [&](float d, float top) { return d * airThickness(cam.position.y, top) > tune.terrainFar; };
  auto land = [&](const SceneLight& l, float from, float to) {
    const LitShader* used = nullptr;
    for (auto& ch : chunks_) {
      const float dx = ch.cx - camx, dz = ch.cz - camz, d = std::sqrt(dx * dx + dz * dz), least = std::max(0.f, d - ch.radius);
      if (least > to || d + ch.radius < from || hazy(least, ch.top) || !inView({dx, ch.top * 0.5f - cam.position.y, dz}, ch.radius + ch.top * 0.5f) || !sight_.seesAny(ch.cx, ch.cz, ch.radius * 0.7f)) continue;
      int level = 0;
      while (level + 1 < kLandLevels && ch.off[level + 1] * pixels_ < least * tune.landPixels && w.cell * (float)(2 << level) * pixels_ < least * tune.gridPixels) ++level;
      const LitShader* sh = from <= 0.f && caves_.mouthWithin(ch.cx, ch.cz, ch.radius) ? &mouthShader_ : &terrainShader_;
      if (sh != used) {
        sh->use(l);
        if (sh == &mouthShader_) caves_.setMouths(*sh, cam.position);
        const float end = treesEnd;
        rlSetUniform(sh->loc("uTreesEnd"), &end, SHADER_UNIFORM_FLOAT, 1);
        used = sh;
      }
      terrainMat_.shader = sh->sh;
      DrawMesh(ch.mesh[level], terrainMat_, MatrixIdentity());
      ++chunksDrawn;
    }
  };
  auto sea = [&](const SceneLight& l) {
    waterShader_.use(l);
    const Vector3 top = toVec(skyTop);
    rlSetUniform(wTopSky_, &top, SHADER_UNIFORM_VEC3, 1);
    DrawMesh(waterMesh_, waterMat_, MatrixIdentity());
  };
  terrainMat_.maps[MATERIAL_MAP_DIFFUSE].texture = groundTex_;
  // houses on low ground can be seen from the mountains long after the haze has hidden them from below
  auto houses = [&](const ZoneMesh& z, float from, float to) {
    const float dx = z.cx - camx, dz = z.cz - camz, d = std::sqrt(dx * dx + dz * dz), least = std::max(0.f, d - z.radius);
    if (least > to || d + z.radius < from || !inView({dx, w.heightAt(z.cx, z.cz) - cam.position.y, dz}, z.radius + 60.f)) return false;
    return d <= z.radius + 200.f || (!hazy(least, 40.f) && sight_.seesAny(z.cx, z.cz, z.radius));
  };

  // The streets from afar. They are drawn a little nearer than they are, since a coarse mesh of the ground may lie over them,
  // and leave no depth, so that whatever is drawn after them covers them.
  auto plans = [&](const SceneLight& l, float nearZ, float farZ, float from, float to) {
    Matrix proj = MatrixPerspective(cam.fovy * DEG2RAD, aspect, nearZ, farZ);
    proj.m14 *= 1.01f;
    SceneLight lifted = l;
    lifted.viewProj = MatrixMultiply(MatrixLookAt({0, 0, 0}, fwd, cam.up), proj);
    planShader_.use(lifted);
    rlDisableDepthMask();
    for (const Plan& p : plans_) {
      const float dx = p.cx - camx, dz = p.cz - camz, d = std::sqrt(dx * dx + dz * dz), least = std::max(0.f, d - p.radius), show = clampf((least - kStreetsFade) / (kStreetsFar - kStreetsFade), 0.f, 1.f);
      if (!p.sheet.vboId || show <= 0.f || least > to || d + p.radius < from || hazy(least, 40.f)) continue;
      if (!inView({dx, w.heightAt(p.cx, p.cz) - cam.position.y, dz}, p.radius + 60.f) || !sight_.seesAny(p.cx, p.cz, p.radius)) continue;
      rlSetUniform(planShader_.loc("uShow"), &show, SHADER_UNIFORM_FLOAT, 1);
      planMat_.maps[MATERIAL_MAP_DIFFUSE].texture = p.tex;
      DrawMesh(p.sheet, planMat_, MatrixIdentity());
    }
    rlEnableDepthMask();
  };

  // ---- the far land first, then forget its depth
  if (!camInside && !inCave_) {
    SceneLight far = light;
    far.viewProj = MatrixMultiply(MatrixLookAt({0, 0, 0}, fwd, cam.up), MatrixPerspective(cam.fovy * DEG2RAD, aspect, kFarSceneNear * 0.5f, 70000.f));
    land(far, kFarSceneNear, tune.landFar);
    plans(far, kFarSceneNear * 0.5f, 70000.f, kFarSceneNear, tune.landFar);
    wallShader_.use(far);
    for (auto& z : zones_)
      if (z.block.vboId && houses(z, kFarSceneNear, tune.landFar)) DrawMesh(z.block, wallMat_, MatrixIdentity());
    foliage_.drawWoods(far, woodsFar, treePer);
    sea(far);
    rlColorMask(false, false, false, false);
    rlClearScreenBuffers();
    rlColorMask(true, true, true, true);
  }

  // ---- what is near and tall goes first, so that the ground and the rooms behind it cost nothing
  goodsDrawn = 0;
  auto things = [&](bool stalls) {
    for (auto& [bi, g] : goods_) {
      const Building& b = w.buildings[(size_t)bi];
      if ((b.kind == BK_stall) != stalls) continue;
      const Vector3 mid{b.x, stalls ? w.heightAt(b.x, b.y) + 1.f : b.floorY + b.h * 0.4f, b.y};
      const float r = 0.5f * std::sqrt(b.w * b.w + b.d * b.d + (stalls ? 4.f : b.h * b.h));
      if (bi != camBuilding && (!inView(Vector3Subtract(mid, cam.position), r) || !throughDoors(stalls ? -1 : bi, {mid.x, mid.y, mid.z}, r, {0, 0, 0}))) continue;
      for (const Mesh& m : g.mesh) DrawMesh(m, wallMat_, MatrixIdentity()), goodsDrawn += m.triangleCount;
    }
    if (!stalls) return;
    for (auto& [who, t] : tables_) {
      const Vector3 mid{t.frame.x, t.ground + 0.5f, t.frame.y};
      if (!t.built || !inView(Vector3Subtract(mid, cam.position), 1.2f) || !throughDoors(-1, {mid.x, mid.y, mid.z}, 1.2f, {0, 0, 0})) continue;
      DrawMesh(t.wood, wallMat_, MatrixIdentity()), goodsDrawn += t.wood.triangleCount;
      for (const Mesh& m : t.wares.mesh) DrawMesh(m, wallMat_, MatrixIdentity()), goodsDrawn += m.triangleCount;
    }
  };
  auto rooms = [&] {
    wallShader_.use(light, -1, true);
    for (auto& m : near_) DrawMesh(m, wallMat_, MatrixIdentity());
    things(false);
  };
  if (camInside) rooms();
  wallShader_.use(light);
  for (auto& m : shut_) DrawMesh(m, wallMat_, MatrixIdentity());
  auto town = [&](bool beyond) {  // houses far off stand on the plan of their streets, so they wait for it
    wallShader_.use(light);
    for (auto& z : zones_) {
      if ((std::hypot(z.cx - camx, z.cz - camz) - z.radius > kStreetsFade * 0.6f) != beyond || !houses(z, 0.f, kNearSceneFar)) continue;
      if (z.wall.vboId) DrawMesh(z.wall, wallMat_, MatrixIdentity());
      if (z.roof.vboId) DrawMesh(z.roof, roofMat_, MatrixIdentity());
      buildingsDrawn += z.count;
    }
  };
  town(false);
  if (!camInside) rooms();
  wallShader_.use(light);
  things(true);
  notices_.draw(wallMat_);
  for (auto& z : streets_) {
    const float dx = z.cx - camx, dz = z.cz - camz, lim = kStreetsFar + z.radius;
    if (dx * dx + dz * dz < lim * lim) DrawMesh(z.wall, z.earth ? earthMat_ : paveMat_, MatrixIdentity());
  }

  caves_.draw(light, cam.position);
  land(light, 0.f, kNearSceneFar);
  if (!camInside && !inCave_) plans(light, 0.4f, kNearSceneFar, 0.f, kNearSceneFar);
  town(true);

  figures_.draw(light);
  beasts.draw(light);
  creatures.draw(light);
  birds.draw(light);
  foliage_.draw(light);
  foliage_.drawFields(light, fields, tune.fieldRadius);
  foliage_.drawWoods(light, woodsNear, treePer);

  // ---- water, over the ground it covers
  sea(light);

  lamps_.draw(light, right, Vector3CrossProduct(right, fwd));

  // ---- sprites (smoke, speech bubbles): one dynamic mesh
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
      spriteShader_.use(light, -1, camInside || inCave_);
      DrawMesh(spriteMesh_, spriteMat_, MatrixIdentity());
      rlDisableShader();
    }
  }
  static int traceFrame = 0;
  if (std::getenv("TEST_GOALS_TRACE") && (++traceFrame % 120) == 0)
    std::fprintf(stderr, "[trace] draw: squares=%d chunks=%d woods=%d buildings=%d sprites=%d trees=%d npcs=%d billboards=%zu goods=%d\n", squaresSeen, chunksDrawn, woodsDrawn, buildingsDrawn, spritesDrawn, treesDrawn, npcsDrawn, bb.size(), goodsDrawn);
  rlEnableDepthTest();
  rlEnableDepthMask();
  rlEnableBackfaceCulling();
}
