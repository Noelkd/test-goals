#include "game/notices.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "game/lettering.h"
#include "game/sign_art.h"
#include "raymath.h"
#include "world/signposts.h"
#include "world/signs.h"

namespace {

constexpr float kWoodFar = 420.f, kTextFar = 90.f;      // metres; the writing is a smudge beyond the second
constexpr float kPixels = 320.f;                        // of the writing on an arm, to a metre
constexpr float kArmHigh = 0.25f, kArmStep = 0.3f, kArmMost = 2.2f, kTip = 0.17f, kThick = 0.025f, kLowest = 1.45f;
constexpr float kBoardWide = 1.9f, kBoardHigh = 1.1f, kBoardLow = 0.75f, kBoardPixels = 400.f;
constexpr Color kPale{206, 176, 128, 255}, kPost{132, 106, 80, 255}, kInk{44, 30, 24, 255}, kRedInk{128, 36, 28, 255};

// Collects quads and turns them into a mesh for the shader of the walls.
struct Joiner {
  std::vector<float> v, uv;
  std::vector<unsigned char> col;
  void corner(Vector3 p, float u, float w, Color c) {
    v.insert(v.end(), {p.x, p.y, p.z}), uv.insert(uv.end(), {u, w}), col.insert(col.end(), {c.r, c.g, c.b, c.a});
  }
  // a bottom left, b bottom right, c top right, d top left, as one looks at it
  void quad(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Rectangle t, Color k) {
    const float u0 = t.x, u1 = t.x + t.width, v0 = t.y, v1 = t.y + t.height;
    corner(a, u0, v1, k), corner(b, u1, v1, k), corner(c, u1, v0, k), corner(a, u0, v1, k), corner(c, u1, v0, k), corner(d, u0, v0, k);
  }
  Mesh mesh() const {
    Mesh m{};
    m.vertexCount = (int)(v.size() / 3), m.triangleCount = m.vertexCount / 3;
    if (!m.vertexCount) return m;
    m.vertices = (float*)MemAlloc((unsigned)(v.size() * sizeof(float))), std::memcpy(m.vertices, v.data(), v.size() * sizeof(float));
    m.texcoords = (float*)MemAlloc((unsigned)(uv.size() * sizeof(float))), std::memcpy(m.texcoords, uv.data(), uv.size() * sizeof(float));
    m.texcoords2 = (float*)MemAlloc((unsigned)(uv.size() * sizeof(float)));  // no lamp shines from it
    std::memset(m.texcoords2, 0, uv.size() * sizeof(float));
    m.colors = (unsigned char*)MemAlloc((unsigned)col.size()), std::memcpy(m.colors, col.data(), col.size());
    UploadMesh(&m, false);
    return m;
  }
};

Vector3 at3(Vec2 p, float y) { return {p.x, y, p.y}; }

// An upright post, square, with a pointed top.
void addPost(Joiner& j, Vec2 p, float y0, float y1, float r, Vec2 along, Rectangle t) {
  const Vec2 side{-along.y, along.x};
  const Vec2 c[4] = {p - along * r - side * r, p + along * r - side * r, p + along * r + side * r, p - along * r + side * r};
  for (int i = 0; i < 4; ++i) {
    const Vec2 a = c[i], b = c[(i + 1) % 4];
    j.quad(at3(a, y0), at3(b, y0), at3(b, y1), at3(a, y1), t, kPost);
    j.quad(at3(a, y1), at3(b, y1), at3(p, y1 + r * 1.3f), at3(p, y1 + r * 1.3f), t, kPost);
  }
}

// To the right of somebody who looks at a face with this normal.
Vec2 rightOf(Vec2 n) { return {n.y, -n.x}; }

struct ArmText {
  std::string place, miles;
  float high = 0.125f, small = 0.085f, len = 1;  // metres
};
ArmText armText(const SignArm& a) {
  ArmText t{a.place, signposts::distanceText(a.metres)};
  auto wide = [&] { return lettering::width(t.place, t.high) + (t.miles.empty() ? 0.f : 0.09f + lettering::width(t.miles, t.small)); };
  const float room = kArmMost - 0.3f;
  if (const float w = wide(); w > room) t.high *= room / w, t.small *= room / w;
  t.len = std::max(0.9f, wide() + 0.3f);
  return t;
}

void addWoodOf(Joiner& j, const World& w, const Signpost& p, Rectangle t, Rectangle plain) {
  const float y = w.surfaceAt(p.pos.x, p.pos.y), top = y + kLowest + kArmStep * (float)p.arms.size();
  addPost(j, p.pos, y - 0.4f, top + 0.1f, 0.065f, {1, 0}, t);
  for (size_t i = 0; i < p.arms.size(); ++i) {
    const Vec2 d = p.arms[i].dir, n{-d.y, d.x};
    const float y1 = top - kArmStep * (float)i, y0 = y1 - kArmHigh, ym = (y0 + y1) * 0.5f, len = armText(p.arms[i]).len;
    const Vec2 a = p.pos - d * 0.1f, b = p.pos + d * len, c = p.pos + d * (len + kTip);
    for (float s : {-1.f, 1.f}) {
      const Vec2 o = n * (kThick * s);
      j.quad(at3(a + o, y0), at3(b + o, y0), at3(b + o, y1), at3(a + o, y1), plain, kPale);
      j.quad(at3(b + o, y0), at3(c + o, ym), at3(c + o, ym), at3(b + o, y1), plain, kPale);
    }
    const Vec2 o = n * kThick;
    j.quad(at3(a - o, y1), at3(b - o, y1), at3(b + o, y1), at3(a + o, y1), plain, kPale);
    j.quad(at3(a - o, y0), at3(b - o, y0), at3(b + o, y0), at3(a + o, y0), plain, kPale);
    j.quad(at3(a - o, y0), at3(a + o, y0), at3(a + o, y1), at3(a - o, y1), plain, kPale);
    j.quad(at3(b - o, y1), at3(c - o, ym), at3(c + o, ym), at3(b + o, y1), plain, kPale);
    j.quad(at3(b - o, y0), at3(c - o, ym), at3(c + o, ym), at3(b + o, y0), plain, kPale);
  }
}

void addWoodOf(Joiner& j, const World& w, const Building& b, Rectangle t, Rectangle plain) {
  const Vec2 mid = signposts::boardOf(w, b), n{std::cos(b.rot), std::sin(b.rot)}, r = rightOf(n);
  const float y = w.surfaceAt(mid.x, mid.y), y0 = y + kBoardLow, y1 = y0 + kBoardHigh;
  const Vec2 left = mid - r * (kBoardWide * 0.5f), right = mid + r * (kBoardWide * 0.5f), o = n * kThick;
  for (float s : {-1.f, 1.f}) addPost(j, mid + r * (s * (kBoardWide * 0.5f - 0.2f)) - n * 0.085f, y - 0.4f, y1 + 0.08f, 0.055f, n, t);
  for (const Vec2& q : {o, o * -1.f}) j.quad(at3(left + q, y0), at3(right + q, y0), at3(right + q, y1), at3(left + q, y1), plain, kPale);
  for (float h : {y0, y1}) j.quad(at3(left + o, h), at3(right + o, h), at3(right - o, h), at3(left - o, h), plain, kPale);
  for (const Vec2& e : {left, right}) j.quad(at3(e + o, y0), at3(e - o, y0), at3(e - o, y1), at3(e + o, y1), plain, kPale);
}

Image paintArms(const Signpost& p, Joiner& j, float ground) {
  const int row = (int)(kArmHigh * kPixels), W = (int)(kArmMost * kPixels), H = row * (int)p.arms.size();
  Image im = GenImageColor(W, H, kPale);
  const float top = ground + kLowest + kArmStep * (float)p.arms.size();
  for (size_t i = 0; i < p.arms.size(); ++i) {
    const ArmText t = armText(p.arms[i]);
    const Vec2 d = p.arms[i].dir;
    const int y = row * (int)i;
    const float from = 0.08f, wide = t.len - from;  // clear of the post
    lettering::plank(im, 0, y, std::min(W, (int)std::ceil(wide * kPixels)), row, kPale, (unsigned)i * 7u + 3u);
    const float all = lettering::width(t.place, t.high) + (t.miles.empty() ? 0.f : 0.09f + lettering::width(t.miles, t.small));
    const float x = (wide - all) * 0.5f, up = (kArmHigh - t.high) * 0.5f;
    lettering::paint(im, t.place, x * kPixels, (float)y + up * kPixels, t.high * kPixels, kInk);
    if (!t.miles.empty()) lettering::paint(im, t.miles, (x + all - lettering::width(t.miles, t.small)) * kPixels, (float)y + (up + t.high - t.small) * kPixels, t.small * kPixels, kRedInk);
    const Rectangle uv{0.f, (float)y / (float)H, wide * kPixels / (float)W, (float)row / (float)H};
    const float y1 = top - kArmStep * (float)i, y0 = y1 - kArmHigh;
    for (float s : {-1.f, 1.f}) {
      const Vec2 n{-d.y * s, d.x * s}, r = rightOf(n), o = n * (kThick + 0.006f);
      const Vec2 near = p.pos + d * from + o, tip = p.pos + d * t.len + o;
      const bool ahead = r.x * d.x + r.y * d.y > 0.f;  // it points to the reader's right
      const Vec2 a = ahead ? near : tip, b = ahead ? tip : near;
      j.quad(at3(a, y0), at3(b, y0), at3(b, y1), at3(a, y1), uv, WHITE);
    }
  }
  return im;
}

Image paintBoard(const Planning::Board& b, const std::string& job, const Building& site, Vec2 mid, Joiner& j, float ground) {
  const int W = (int)(kBoardWide * kBoardPixels), H = (int)(kBoardHigh * kBoardPixels);
  Image im = GenImageColor(W, H, kPale);
  for (int k = 0; k < 4; ++k) lettering::plank(im, 0, H * k / 4, W, H * (k + 1) / 4 - H * k / 4, kPale, (unsigned)k * 11u + 5u);
  float left = 24.f;
  if (!job.empty()) {  // the emblem of the guild it is for
    constexpr int kEmblem = 150;
    paintSign(im, 26, 40, kEmblem, signs::forGuild(job));
    left += kEmblem + 14.f;
  }
  auto line = [&](const std::string& text, float x0, float y, float high, Color c) {
    const float room = (float)W - 24.f - x0;
    float h = high;
    if (const float w = lettering::width(text, h); w > room) h *= room / w;
    lettering::paint(im, text, x0 + (room - lettering::width(text, h)) * 0.5f, y + (high - h) * 0.5f, h, c);
  };
  line("Here is being built", left, 34, 30, kInk);
  line(b.what, left, 88, 64, kRedInk);
  line("for " + b.client, left, 182, 40, kInk);
  for (int x = 60; x < W - 60; ++x) ImageDrawPixel(&im, x, 256, kInk), ImageDrawPixel(&im, x, 257, kInk);
  line("Builders", 24, 286, 28, kInk);
  line(b.builders.empty() ? "none found yet" : b.builders, 24, 338, 42, kInk);
  const Vec2 n{std::cos(site.rot), std::sin(site.rot)}, r = rightOf(n), o = n * (kThick + 0.006f);
  const Vec2 a = mid - r * (kBoardWide * 0.5f) + o, c = mid + r * (kBoardWide * 0.5f) + o;
  const float y0 = ground + kBoardLow, y1 = y0 + kBoardHigh;
  j.quad(at3(a, y0), at3(c, y0), at3(c, y1), at3(a, y1), {0, 0, 1, 1}, WHITE);
  return im;
}

}  // namespace

void Notices::init(const SpriteAtlas* atlas, const Shader& shader) {
  atlas_ = atlas;
  mat_ = LoadMaterialDefault();
  mat_.shader = shader;
}

void Notices::wipe(Notice& n) {
  if (n.face.vboId) UnloadMesh(n.face);
  if (n.tex.id) UnloadTexture(n.tex);
  n.face = {}, n.tex = {};
}

void Notices::drop(Notice& n) {
  wipe(n);
  if (n.wood.vboId) UnloadMesh(n.wood);
  n.wood = {};
}

void Notices::clear() {
  for (auto& [id, n] : all_) drop(n);
  all_.clear();
  next_ = 0;
}

void Notices::unload() {
  clear();
  if (mat_.maps) MemFree(mat_.maps);  // the shader belongs to the walls
  mat_ = {};
}

void Notices::write(Notice& n, Image& im, Mesh face) {
  wipe(n);
  n.face = face;
  n.tex = LoadTextureFromImage(im);
  UnloadImage(im);
  GenTextureMipmaps(&n.tex);
  SetTextureFilter(n.tex, TEXTURE_FILTER_TRILINEAR);
  SetTextureFilter(n.tex, TEXTURE_FILTER_ANISOTROPIC_8X);
  SetTextureWrap(n.tex, TEXTURE_WRAP_CLAMP);
}

void Notices::refresh(const Sim& sim, const Vector3& cam) {
  if (!atlas_) return;
  const World& w = sim.world;
  const double now = GetTime();
  if (now < next_) return;
  next_ = now + 0.5;
  const Rectangle wood = atlas_->tileUv("wood_plain"), plain = atlas_->tileUv("flat");
  const Vec2 eye{cam.x, cam.z};
  for (auto& [id, n] : all_) n.seen = false;
  // gives the notice there if it is close enough to be seen, with its wood
  auto look = [&](int id, const Vec2& at, auto&& build) -> Notice* {
    if (dist2(at, eye) > kWoodFar * kWoodFar) return nullptr;
    Notice& n = all_[id];
    n.seen = true, n.at = at;
    if (!n.wood.vboId) {
      Joiner j;
      build(j);
      n.wood = j.mesh();
    }
    if (dist2(at, eye) < kTextFar * kTextFar) return &n;
    if (dist2(at, eye) > kTextFar * kTextFar * 1.7f) wipe(n);
    return nullptr;
  };
  for (size_t i = 0; i < w.signposts.size(); ++i) {
    const Signpost& p = w.signposts[i];
    Notice* n = look((int)i, p.pos, [&](Joiner& j) { addWoodOf(j, w, p, wood, plain); });
    if (!n || n->tex.id) continue;
    Joiner j;
    Image im = paintArms(p, j, w.surfaceAt(p.pos.x, p.pos.y));
    write(*n, im, j.mesh());
  }
  for (const Planning::Works& k : sim.planning.works) {
    if (k.stage != Planning::Building_ || k.building < 0) continue;
    const Building& b = w.buildings[(size_t)k.building];
    const Vec2 at = signposts::boardOf(w, b);
    Notice* n = look(-1 - k.building, at, [&](Joiner& j) { addWoodOf(j, w, b, wood, plain); });
    if (!n) continue;
    Planning::Board says = sim.planning.board(sim, k);
    if (n->tex.id && n->board == says) continue;
    Joiner j;
    Image im = paintBoard(says, says.guild >= 0 ? sim.jobs.at(says.guild).id : "", b, at, j, w.surfaceAt(at.x, at.y));
    write(*n, im, j.mesh());
    n->board = std::move(says);
  }
  for (auto it = all_.begin(); it != all_.end();) {
    if (it->second.seen) ++it;
    else drop(it->second), it = all_.erase(it);
  }
}

void Notices::drawWood(const Material& m) const {
  for (auto& [id, n] : all_)
    if (n.wood.vboId) DrawMesh(n.wood, m, MatrixIdentity());
}

void Notices::draw(const Material& walls) {
  drawWood(walls);
  for (auto& [id, n] : all_) {
    if (!n.face.vboId || !n.tex.id) continue;
    mat_.maps[MATERIAL_MAP_DIFFUSE].texture = n.tex;
    DrawMesh(n.face, mat_, MatrixIdentity());
  }
}
