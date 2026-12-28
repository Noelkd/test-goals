#pragma once
// Tools shared by the animals of game/beast.cpp and the birds of game/bird.cpp: building small meshes out of tubes
// and spikes, each vertex with its own colour and up to two bones, and the shader that draws them.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/rng.h"
#include "raylib.h"
#include "raymath.h"

namespace shaping {

struct Ring { float x, y, up, side; };  // a cross-section: centre, half its height and half its width

inline Color blend(Color a, Color b, float t) {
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

inline float smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

// Short strokes along the body, tiling: fur, and the grain of bark, cloth and skin.
inline Texture2D strokesTexture() {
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
  const Texture2D t = LoadTextureFromImage(im);
  SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
  UnloadImage(im);
  return t;
}

inline const char* kBeastVS =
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

inline const char* kBeastFS =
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

}  // namespace shaping
