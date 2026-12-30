// The screen of a phone: interface units, a scene of its own size, and the translation to OpenGL ES 3.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "game/render.h"
#include "mobile/mobile.h"
#include "raymath.h"

namespace mobile {
namespace {

float unitsHigh_ = 720;
bool inScene_ = false;
int triangles_ = 0, trianglesLast_ = 0;
Detail detail_ = Detail::Low;

// Heights of the scene in pixels. The phone goes up and down these by itself.
constexpr int kSteps[] = {360, 432, 504, 576, 648, 720, 810};
constexpr int kStepCount = (int)(sizeof(kSteps) / sizeof(kSteps[0]));
int step_ = 2;
float sum_ = 0, before_ = 0, wait_ = 0;
int frames_ = 0, ceiling_ = kStepCount - 1, floor_ = 0;
bool lowered_ = false;

std::atomic<int64_t> lastFrame_{0};
int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

float unit() { return (float)::GetScreenHeight() / unitsHigh_; }  // pixels

uint16_t half(float f) {
  f = std::clamp(f, -60000.f, 60000.f);  // the largest there is would turn into infinity, which cannot be blended
  uint32_t b;
  std::memcpy(&b, &f, 4);
  const uint32_t sign = (b >> 16) & 0x8000u;
  const int e = (int)((b >> 23) & 255) - 127 + 15;
  uint32_t m = b & 0x7fffffu;
  if (e <= 0) {
    if (e < -10) return (uint16_t)sign;
    m |= 0x800000u;
    return (uint16_t)(sign | (m >> (14 - e)));
  }
  return (uint16_t)(sign | ((uint32_t)e << 10) | (m >> 13));
}

// Phones need not be able to blend between the texels of 32-bit textures, but all can with 16 bits.
bool halved(int& format, const void*& data, int w, int h, std::vector<uint16_t>& to) {
  const int parts = format == PIXELFORMAT_UNCOMPRESSED_R32 ? 1 : format == PIXELFORMAT_UNCOMPRESSED_R32G32B32A32 ? 4 : 0;
  if (!parts) return false;
  format = parts == 1 ? PIXELFORMAT_UNCOMPRESSED_R16 : PIXELFORMAT_UNCOMPRESSED_R16G16B16A16;
  if (!data) return true;
  to.resize((size_t)w * (size_t)h * (size_t)parts);
  for (size_t i = 0; i < to.size(); ++i) to[i] = half(((const float*)data)[i]);
  data = to.data();
  return true;
}

std::string translate(const char* source) {
  std::string s = source;
  const std::string from = "#version 330\n";
  const std::string to = "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n";
  if (const size_t at = s.find(from); at != std::string::npos) s.replace(at, from.size(), to);
  return s;
}

}  // namespace

bool showSpeed = false;
void layout(float unitsHigh) { unitsHigh_ = unitsHigh; }
int GetScreenHeight() { return (int)unitsHigh_; }
int GetScreenWidth() { return (int)((float)::GetScreenWidth() / unit()); }

void sceneSize(int* w, int* h) {
  const int full = ::GetScreenHeight();
  *h = std::min(full, kSteps[step_]);
  *w = (int)std::lround((double)::GetScreenWidth() * *h / std::max(1, full));
}
void beginScene() { inScene_ = true; }
void endScene() { inScene_ = false; }
int GetRenderWidth() {
  int w = ::GetRenderWidth(), h;
  if (inScene_) sceneSize(&w, &h);
  return w;
}
int GetRenderHeight() {
  int w, h = ::GetRenderHeight();
  if (inScene_) sceneSize(&w, &h);
  return h;
}

// Every second and a half: more pixels if there is time to spare, fewer if the picture jerks, but only while that helps.
void measure(float dt) {
  if (dt > 0.4f) return;  // something was being loaded
  wait_ = std::max(0.f, wait_ - dt);
  sum_ += dt;
  if (++frames_ < 12 || sum_ < 1.5f) return;
  const float mean = sum_ / (float)frames_;
  sum_ = 0, frames_ = 0;
  if (wait_ <= 0.f) ceiling_ = kStepCount - 1, floor_ = 0, wait_ = 60.f;  // the place or the weather may have changed
  if (lowered_) {
    lowered_ = false;
    if (mean > before_ * 0.95f) {  // it is not the pixels that take the time
      step_ = std::min(kStepCount - 1, step_ + 1), floor_ = step_;
      return;
    }
  }
  if (mean > 0.031f && step_ > floor_) --step_, ceiling_ = step_, lowered_ = true, before_ = mean;
  else if (mean < 0.0195f && step_ < ceiling_) ++step_;
}

Vector2 GetWorldToScreen(Vector3 at, Camera cam) { return GetWorldToScreenEx(at, cam, GetScreenWidth(), GetScreenHeight()); }
Ray GetMouseRay(Vector2 mouse, Camera cam) { return GetScreenToWorldRayEx(mouse, cam, GetScreenWidth(), GetScreenHeight()); }
void BeginScissorMode(int x, int y, int w, int h) {
  const float u = unit();
  ::BeginScissorMode((int)((float)x * u), (int)((float)y * u), (int)((float)w * u), (int)((float)h * u));
}
void BeginDrawing() {
  lastFrame_ = nowMs();
  trianglesLast_ = triangles_, triangles_ = 0;
  ::BeginDrawing();
  rlScalef(unit(), unit(), 1);
}
void EndMode3D() {
  ::EndMode3D();
  rlScalef(unit(), unit(), 1);
}
bool awake() { return nowMs() - lastFrame_ < 1500; }

Shader LoadShaderFromMemory(const char* vs, const char* fs) {
  const std::string v = translate(vs), f = translate(fs);
  return ::LoadShaderFromMemory(v.c_str(), f.c_str());
}

unsigned int rlLoadTexture(const void* data, int w, int h, int format, int mipmaps) {
  std::vector<uint16_t> to;
  halved(format, data, w, h, to);
  return ::rlLoadTexture(data, w, h, format, mipmaps);
}
void rlUpdateTexture(unsigned int id, int x, int y, int w, int h, int format, const void* data) {
  std::vector<uint16_t> to;
  halved(format, data, w, h, to);
  ::rlUpdateTexture(id, x, y, w, h, format, data);
}
// raylib forgets to turn arrays of matrices round for OpenGL ES.
void rlSetUniformMatrices(int loc, const Matrix* m, int count) {
  static thread_local std::vector<Matrix> turned;
  turned.assign(m, m + count);
  for (Matrix& t : turned) t = MatrixTranspose(t);
  ::rlSetUniformMatrices(loc, turned.data(), count);
}
void SetTextureFilter(Texture2D t, int filter) {
  if (filter >= TEXTURE_FILTER_ANISOTROPIC_4X) filter = t.mipmaps > 1 ? TEXTURE_FILTER_TRILINEAR : TEXTURE_FILTER_BILINEAR;
  ::SetTextureFilter(t, filter);
}

void DrawMesh(Mesh mesh, Material mat, Matrix m) {
  triangles_ += mesh.triangleCount;
  ::DrawMesh(mesh, mat, m);
}
void rlDrawVertexArrayElementsInstanced(int offset, int count, const void* buffer, int instances) {
  triangles_ += count / 3 * instances;
  ::rlDrawVertexArrayElementsInstanced(offset, count, buffer, instances);
}
void rlDrawVertexArrayInstanced(int offset, int count, int instances) {
  triangles_ += count / 3 * instances;
  ::rlDrawVertexArrayInstanced(offset, count, instances);
}
int trianglesDrawn() { return trianglesLast_; }

Detail detail() { return detail_; }
void setDetail(Detail d) {
  detail_ = d;
  ceiling_ = kStepCount - 1, floor_ = 0, sum_ = 0, frames_ = 0, lowered_ = false;
}

void tune(RenderTuning& t) {
  t = RenderTuning{};
  if (detail_ == Detail::High) return;
  const bool low = detail_ == Detail::Low;
  t.treePixels = low ? 7.f : 4.5f;
  t.treeFar = low ? 2400.f : 4000.f;
  t.landPixels = low ? 1.8f : 1.2f;
  t.gridPixels = low ? 11.f : 8.f;
  t.grassRadius = low ? 48.f : 75.f;
  t.fieldRadius = low ? 500.f : 900.f;
  t.interiorRadius = low ? 28.f : 42.f;
  t.goodsRadius = low ? 14.f : 22.f;
  t.stallRadius = low ? 45.f : 70.f;
  t.tableRadius = low ? 60.f : 100.f;
  t.tableNear = low ? 9.f : 14.f;
  t.doorRadius = low ? 500.f : 900.f;
  t.smokeRadius = low ? 500.f : 900.f;
  t.npcRadius = low ? 220.f : 420.f;
  t.bubbleRadius = low ? 90.f : 160.f;
  t.landFar = low ? 18000.f : 26000.f;
}

}  // namespace mobile
