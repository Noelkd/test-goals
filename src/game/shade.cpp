#include "game/shade.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "raymath.h"
#include "rlgl.h"

namespace {
constexpr float kFade = 0.6f;       // seconds
constexpr float kSky = 9000.f;      // metres of land under the picture of the clouds before it repeats
constexpr float kNoShade = -500.f;

float tiled(float x, float y, int period, uint32_t seed) {
  const int xi = (int)std::floor(x), yi = (int)std::floor(y);
  const float fx = x - (float)xi, fy = y - (float)yi, u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
  auto h = [&](int ix, int iy) { return hashFloat(((ix % period) + period) % period, ((iy % period) + period) % period, seed); };
  return (h(xi, yi) * (1 - u) + h(xi + 1, yi) * u) * (1 - v) + (h(xi, yi + 1) * (1 - u) + h(xi + 1, yi + 1) * u) * v;
}
}  // namespace

bool LandShade::init() {
  const int n = 256;
  Image im = GenImageColor(n, n, BLACK);
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      float sum = 0, amp = 0.5f;
      for (int o = 0, period = 6; o < 5; ++o, period *= 2, amp *= 0.5f) sum += amp * tiled((float)(x * period) / (float)n, (float)(y * period) / (float)n, period, 71u + (uint32_t)o);
      const unsigned char v = (unsigned char)std::clamp(sum / 0.97f * 255.f, 0.f, 255.f);
      ((Color*)im.data)[y * n + x] = {v, v, v, 255};
    }
  ImageMipmaps(&im);
  clouds_ = LoadTextureFromImage(im);
  UnloadImage(im);
  SetTextureFilter(clouds_, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(clouds_, TEXTURE_WRAP_REPEAT);
  const std::vector<float> none((size_t)kSize * kSize, kNoShade);
  for (Texture2D& t : tex_) {
    t = {rlLoadTexture(none.data(), kSize, kSize, PIXELFORMAT_UNCOMPRESSED_R32, 1), kSize, kSize, 1, PIXELFORMAT_UNCOMPRESSED_R32};
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
  }
  return clouds_.id && tex_[0].id && tex_[1].id;
}

void LandShade::unload() {
  for (Texture2D* t : {&tex_[0], &tex_[1], &clouds_}) {
    if (t->id) UnloadTexture(*t);
    *t = {};
  }
}

void LandShade::setWorld(const World& w) {
  world_ = &w;
  valid_ = busy_ = false;
}

void LandShade::start(const SceneLight& s) {
  const World& w = *world_;
  auto first = [&](float at) { return (w.toCell(at) / kCells - kSize / 2) * kCells; };
  job_ = {first(s.cam.x), first(s.cam.z), s.sunDir, 0};
  ground_.resize((size_t)kSize * kSize);
  shade_.assign((size_t)kSize * kSize, kNoShade);
  busy_ = true;
}

// The shade at a place is that of the place one row nearer the sun, or the ground there, less the fall of the light.
void LandShade::sweep(int rows) {
  const World& w = *world_;
  const Vector3 d = job_.sun;
  const bool alongX = std::fabs(d.x) > std::fabs(d.z);
  const float major = alongX ? d.x : d.z, minor = alongX ? d.z : d.x;
  const int step = major > 0.f ? 1 : -1;       // towards the sun
  const float slant = minor / std::max(1e-4f, std::fabs(major)), fall = w.cell * kCells * d.y / std::max(1e-4f, std::fabs(major));
  auto cell = [&](int row, int i) { return alongX ? (size_t)i * kSize + (size_t)row : (size_t)row * kSize + (size_t)i; };
  const int end = std::min(kSize, job_.row + rows);
  for (; job_.row < end; ++job_.row) {
    const int row = step > 0 ? kSize - 1 - job_.row : job_.row;
    for (int i = 0; i < kSize; ++i) {
      const int cx = job_.x + (alongX ? row : i) * kCells, cy = job_.y + (alongX ? i : row) * kCells;
      ground_[cell(row, i)] = cx < -kCells || cy < -kCells || cx > w.S || cy > w.S ? 0.f : 0.25f * (w.hClamp(cx, cy) + w.hClamp(cx + 1, cy) + w.hClamp(cx, cy + 1) + w.hClamp(cx + 1, cy + 1));
      if (job_.row == 0) continue;
      const float at = std::clamp((float)i + slant, 0.f, (float)(kSize - 1));
      const int a = std::min((int)at, kSize - 2);
      const float t = at - (float)a;
      auto from = [&](const std::vector<float>& v) { return v[cell(row + step, a)] * (1.f - t) + v[cell(row + step, a + 1)] * t; };
      shade_[cell(row, i)] = std::max(from(ground_), from(shade_)) - fall;
    }
  }
}

void LandShade::finish() {
  newer_ ^= 1;
  UpdateTexture(tex_[newer_], shade_.data());
  origin_[newer_] = {(float)job_.x * world_->cell, (float)job_.y * world_->cell};
  doneSun_ = job_.sun;
  busy_ = false, fade_ = 0;
}

void LandShade::update(SceneLight& s) {
  if (!world_) return;
  const float texel = world_->cell * kCells, width = texel * kSize, dt = std::clamp(s.time - lastTime_, 0.f, 0.1f);
  lastTime_ = s.time;
  const Vector2 mid{origin_[newer_].x + width * 0.5f, origin_[newer_].y + width * 0.5f};
  const float strayed = std::max(std::fabs(s.cam.x - mid.x), std::fabs(s.cam.z - mid.y));
  const float turned = Vector3Distance(doneSun_, s.sunDir);
  if (!valid_ || strayed > width * 0.2f || turned > 0.25f) {  // the first time, or somewhere else, or at another hour
    for (int k = 0; k < 2; ++k) start(s), sweep(kSize), finish();
    fade_ = 1, valid_ = true;
  }
  fade_ = std::min(1.f, fade_ + dt / kFade);
  if (!busy_ && fade_ >= 1.f && (turned > 0.001f || strayed > width * 0.05f)) start(s);
  if (busy_) {
    sweep(kRowsPerFrame);
    if (job_.row >= kSize) finish();
  }
  auto at = [&](int k) { return Vector2{(s.cam.x - origin_[k].x) / width, (s.cam.z - origin_[k].y) / width}; };
  const Vector2 older = at(newer_ ^ 1), newer = at(newer_);
  s.shadeAt = {older.x, older.y, newer.x, newer.y};
  s.shadeBy = {1.f / width, fade_, 0.62f * (1.f - s.night), 1.f / kSky};
  auto drift = [&](float cam, float wind) { return (float)std::fmod((double)cam / kSky + (double)s.time * wind / kSky, 1.0); };
  s.cloudAt = {drift(s.cam.x, -9.f), drift(s.cam.z, -4.f)};
}

void LandShade::bindTextures() const {
  const unsigned int id[4] = {tex_[newer_ ^ 1].id, tex_[newer_].id, 0, clouds_.id};
  for (int k = 0; k < 4; ++k) {
    if (!id[k]) continue;
    rlActiveTextureSlot(kShadeSlot + k);
    rlEnableTexture(id[k]);
  }
  rlActiveTextureSlot(0);
}
