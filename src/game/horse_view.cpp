// The horses of the town in the game client: at the rails of the stables or in their owner's yard, before a cart, or led by
// the reins; and the oxen before the ploughs. Which there are is in sim/stables.h; those still on the farm are drawn with the other herds (wild/herds.h).
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "raymath.h"

namespace {
constexpr float kRein = 1.9f, kShafts = 2.9f;  // metres: from whoever leads it to the horse, and from there to the axle
constexpr float kOxen = 3.65f, kAbreast = 0.57f;  // from whoever holds the plough to the middle of its oxen, and from there to each
constexpr float kLost = 14.f;                  // further behind than this, it starts afresh behind them

Vec2 pulled(Vec2 at, Vec2 by, float len) {
  const float d = dist(at, by);
  return d <= len || d < 1e-3f ? at : by + (at - by) * (len / d);
}
Vec2 ahead(float yaw, float far) { return {std::cos(yaw) * far, std::sin(yaw) * far}; }
}  // namespace

void App::drawHorses() {
  const World& w = sim_.world;
  const Vec2 cam{camera_.position.x, camera_.position.z};
  const bool night = wild::Wildlife::night(sim_);
  horsesHere_.clear();
  for (auto& [id, t] : led_) t.seen = false;
  auto show = [&](const Horse& h, Vec2 at, float yaw, wild::Mood mood, float speed, float stride) {
    wild::Animal a;
    a.id = 0xE0000000u + h.beast.id, a.species = wild::SP_horse, a.male = h.beast.male, a.coat = h.beast.coat;
    a.size = 0.95f + 0.1f * hashFloat((int)h.beast.id, 1, 7704);
    a.f.pos = at, a.f.yaw = yaw, a.mood = mood, a.speed = speed, a.stride = stride;
    renderer_.beasts.add(a, w);
    horsesHere_.push_back({at, h.beast.id});
  };
  for (const Horse& h : sim_.stables.all) {
    const int who = sim_.stables.with(sim_, h);
    if (who < 0) {
      if (h.at < 0 || dist({w.buildings[(size_t)h.at].x, w.buildings[(size_t)h.at].y}, cam) > 170.f) continue;
      Vec2 at;
      float yaw = 0;
      if (!sim_.stables.standsAt(sim_, h, &at, &yaw)) continue;
      const bool eats = !night && hashFloat((int)h.beast.id, sim_.minute() / 25, 7705) < 0.45f;
      show(h, at, yaw + 0.25f * (hashFloat((int)h.beast.id, 2, 7704) - 0.5f), eats ? wild::MD_graze : wild::MD_alert, 0, 0);
      continue;
    }
    const Body* lead = crowd_.bodyOf(who);
    if (!lead || dist(lead->pos, cam) > 220.f) continue;
    const Agent& a = sim_.agents[(size_t)who];
    const bool carts = !h.promised && sim_.econ.carts >= 0 && sim_.jobs.occ(a.occ).tool == sim_.econ.carts;
    const bool fresh = !led_.count(h.beast.id);
    if (fresh && lead->building >= 0) continue;
    Tow& t = led_[h.beast.id];
    t.seen = true;
    float speed = 0;
    if (lead->building < 0) {  // otherwise it waits at the door
      if (fresh || dist(t.ox, lead->pos) > kLost) t.ox = lead->pos + ahead(lead->yaw, -kRein), t.cart = t.ox + ahead(lead->yaw, -kShafts), t.yaw = lead->yaw;
      const Vec2 was = t.ox;
      t.ox = pulled(t.ox, lead->pos, kRein), t.cart = pulled(t.cart, t.ox, kShafts);
      const float step = dist(was, t.ox);
      t.stride += step * 2.6f;
      t.yaw = std::atan2(t.ox.y - t.cart.y, t.ox.x - t.cart.x);
      speed = dt_ > 1e-4f ? step / dt_ : 0.f;
    }
    show(h, t.ox + ahead(t.yaw, carts ? -0.5f : 0.f), t.yaw, speed > 0.05f ? wild::MD_roam : wild::MD_alert, speed, t.stride);
    if (!carts) continue;
    const Vector3 at{t.cart.x, w.surfaceAt(t.cart.x, t.cart.y), t.cart.y};
    renderer_.creatures.prop(CampProp::Cart, at, t.yaw);
    if (hashFloat(who, sim_.minute() / 180, 7706) < 0.7f) renderer_.creatures.prop(CampProp::CartSacks, at, t.yaw);
  }
  for (auto it = led_.begin(); it != led_.end();) it = it->second.seen ? std::next(it) : led_.erase(it);
}

// The first two oxen of every farm that ploughs today. They stop and go with whoever has the plough in hand.
void App::drawPloughs() {
  const World& w = sim_.world;
  const Vec2 cam{camera_.position.x, camera_.position.z};
  for (const Farm& f : sim_.farmland.farms) {
    const Body* by = f.ploughman >= 0 ? crowd_.bodyOf(f.ploughman) : nullptr;
    if (!by || by->building >= 0 || dist(by->pos, cam) > 220.f || !sim_.ploughing(sim_.agents[(size_t)f.ploughman])) continue;
    const float yaw = sim_.rowYaw(sim_.agents[(size_t)f.ploughman]), c = std::cos(yaw), s = std::sin(yaw);
    for (size_t k = 0; k < 2 && k < f.oxen.size(); ++k) {
      const Beast& b = f.oxen[k];
      const float side = k ? kAbreast : -kAbreast;
      wild::Animal a;
      a.id = 0xE0000000u + b.id, a.species = wild::SP_cow, a.male = true, a.coat = (uint8_t)(b.coat % 3);  // the fourth is the bull
      a.size = 1.f;
      a.f.pos = {by->pos.x + c * kOxen - s * side, by->pos.y + s * kOxen + c * side}, a.f.yaw = yaw;
      a.mood = by->walking ? wild::MD_roam : wild::MD_alert, a.speed = by->walking ? 0.9f : 0.f;
      a.stride = (by->pos.x * c + by->pos.y * s) * 2.6f;
      renderer_.beasts.add(a, w);
    }
    renderer_.creatures.prop(CampProp::Plough, {by->pos.x, w.surfaceAt(by->pos.x, by->pos.y), by->pos.y}, yaw);
  }
}

// The one the player looks at from near by: "A mare, 4 years old, belongs to Tom Reed".
std::string App::horseText() const {
  const Player& pl = sim_.player;
  if (pl.cave >= 0 || pl.floor > 0 || sim_.world.insideOf(pl.pos.x, pl.pos.y) >= 0) return "";
  uint32_t best = 0;
  float bestS = 1e9f;
  for (const auto& [at, id] : horsesHere_) {
    const Vec2 to = at - pl.pos;
    const float d = std::sqrt(to.x * to.x + to.y * to.y), off = std::fabs(std::remainder(std::atan2(to.y, to.x) - pl.yaw, 2.f * PI));
    if (d > 7.f || off > 0.35f) continue;
    if (const float s = d + off * 6.f; s < bestS) bestS = s, best = id;
  }
  const Horse* h = sim_.stables.find(best);
  return h ? sim_.stables.title(sim_, *h) : "";
}
