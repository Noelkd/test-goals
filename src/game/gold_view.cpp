// Gold in the game client: the outcrops, the camps of those who dig there, their carts, and marks on the map. When they do
// what is in sim/goldfields.h, the shapes are in game/creature.cpp, and the poses in WorldRenderer::drawNpcs.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"
#include "raymath.h"

namespace {
constexpr float kOx = 1.9f, kCart = 3.1f;  // metres: from the leader to the ox, and from there to the axle
constexpr float kLost = 14.f;              // further behind than this, a cart starts afresh behind its leader

float yawTo(Vec2 from, Vec2 to) { return std::atan2(to.y - from.y, to.x - from.x); }

// Drawn along by what is `len` metres before it.
Vec2 pulled(Vec2 at, Vec2 by, float len) {
  const float d = dist(at, by);
  return d <= len || d < 1e-3f ? at : by + (at - by) * (len / d);
}
}  // namespace

void App::drawGold() {
  using C = Goldfields::Company;
  CreatureRenderer& draw = renderer_.creatures;
  const World& w = sim_.world;
  const Goldfields& g = sim_.gold;
  const Vec2 cam{camera_.position.x, camera_.position.z};
  auto on = [&](Vec2 p, float up = 0.f) { return Vector3{p.x, w.surfaceAt(p.x, p.y) + up, p.y}; };
  auto cart = [&](const C& c, Vec2 at, float yaw, Vec2 ox, float oxYaw, float speed, float stride) {
    draw.prop(CampProp::Cart, on(at), yaw);
    if (c.ore > 0.5f) draw.prop(CampProp::CartLoad, on(at), yaw);
    else if (c.stage == C::Meeting ? c.sacks > 0 : c.food > 6.f || c.stage == C::Returning) draw.prop(CampProp::CartSacks, on(at), yaw);
    wild::Animal beast;
    beast.id = 0x60000000u + c.id, beast.species = wild::SP_cow, beast.male = true;
    beast.size = 1.12f, beast.coat = 3;
    beast.f.pos = ox, beast.f.yaw = oxYaw;
    beast.speed = speed, beast.stride = stride;
    renderer_.beasts.add(beast, w);
  };
  for (size_t i = 0; i < w.lodes.size(); ++i) {
    const Lode& l = w.lodes[i];
    if (dist(l.at, cam) > draw.radius + 60.f) continue;
    const Goldfields::Claim& k = g.claims[i];
    draw.prop(l.gold > 0 && k.left > 0 ? CampProp::OutcropGold : CampProp::Outcrop, on(l.at), 0.7f * (float)i, 1.15f + 0.1f * (float)(i % 4));
    if (k.heap > 0.5f) {
      const Vec2 at = l.at + (l.camp - l.at) * (5.2f / std::max(6.f, dist(l.at, l.camp)));
      draw.prop(CampProp::OreHeap, on(at), (float)i, std::clamp(0.45f + 0.10f * std::sqrt(k.heap), 0.5f, 1.8f));
    }
  }
  for (auto& [id, t] : tows_) t.seen = false;
  for (const C& c : g.companies) {
    if (c.camped()) {
      const Vec2 fire = c.trail.back();
      if (dist(fire, cam) < draw.radius) {
        const float front = yawTo(Goldfields::tentAt(w, c, 0), fire);
        draw.prop(c.set > 0.5f ? CampProp::FirePitLaid : CampProp::FirePit, on(fire), front, 0.35f + 0.65f * std::min(1.f, 2.f * c.set));
        if (c.lit) {
          renderer_.fires.push_back(on(fire, 0.35f));
          for (int k = 0; k < 2; ++k) draw.prop(CampProp::Flames, on(fire, 0.04f), 1.3f * (float)k + (float)((int)(GetTime() * 7.0 + 0.5 * k) % 5) * 1.7f, 0.85f + 0.22f * (float)std::sin(GetTime() * (9.0 + 4.0 * k)));
        }
        if (c.stage == C::Working) draw.prop(CampProp::Pot, on(fire), front);
        const int n = Goldfields::tents(c);
        for (int k = 0; k < n; ++k) {
          const float up = c.set * (float)n - (float)k;  // of this one
          if (up <= 0.02f) continue;
          const Vec2 t = Goldfields::tentAt(w, c, k);
          Vector3 at = on(t);
          const float yaw = yawTo(t, fire);
          for (int q = 0; q < 4; ++q) {  // the lowest corner has to touch the ground
            const float x = q & 1 ? 1.2f : -1.2f, z = q & 2 ? 1.f : -1.f;
            at.y = std::min(at.y, w.surfaceAt(t.x + std::cos(yaw) * x - std::sin(yaw) * z, t.y + std::sin(yaw) * x + std::cos(yaw) * z) + 0.12f);
          }
          draw.prop(up < 0.6f ? CampProp::CanvasDown : CampProp::CanvasTent, up < 0.6f ? on(t) : at, yaw);
        }
        if (c.stage == C::Working)
          for (size_t i = 0; i < c.who.size(); ++i) {
            float yaw = 0;
            const Vec2 bed = Goldfields::placeAt(w, c, i, Goldfields::Sleeps, &yaw);
            draw.prop(CampProp::CampRoll, on(bed, 0.02f), yaw);
          }
      }
    }
    if (!c.cart() || c.who.empty()) continue;
    const bool going = c.stage == C::Going || c.stage == C::Returning || c.stage == C::Delivering;
    if (!going) {
      float yaw = 0;
      const Vec2 at = Goldfields::cartAt(w, c, &yaw), graze = at + Vec2{std::cos(yaw + 1.2f), std::sin(yaw + 1.2f)} * 3.6f;
      if (dist(at, cam) > 260.f) continue;
      cart(c, at, yaw, graze, yaw + 2.2f, 0.f, 0.f);
      Tow& t = tows_[c.id];
      t.cart = at, t.ox = at + Vec2{std::cos(yaw), std::sin(yaw)} * kCart, t.yaw = yaw, t.seen = true;
      continue;
    }
    const Body* lead = nullptr;
    for (const Body& b : crowd_.bodies())
      if (b.agent == c.who[0].agent) lead = &b;
    if (!lead) continue;
    const bool fresh = !tows_.count(c.id);
    Tow& t = tows_[c.id];
    t.seen = true;
    if (lead->building < 0) {
      if (fresh || dist(t.ox, lead->pos) > kLost) {
        const Vec2 back{-std::cos(lead->yaw), -std::sin(lead->yaw)};
        t.ox = lead->pos + back * kOx, t.cart = t.ox + back * kCart;
      }
      const Vec2 was = t.ox;
      t.ox = pulled(t.ox, lead->pos, kOx), t.cart = pulled(t.cart, t.ox, kCart);
      const float step = dist(was, t.ox);
      t.stride += step * 3.2f;
      t.yaw = yawTo(t.cart, t.ox);
      cart(c, t.cart, t.yaw, t.ox + Vec2{std::cos(t.yaw), std::sin(t.yaw)} * -0.6f, t.yaw, dt_ > 1e-4f ? step / dt_ : 0.f, t.stride);
    } else if (!fresh) {  // it waits at the door
      cart(c, t.cart, t.yaw, t.ox + Vec2{std::cos(t.yaw), std::sin(t.yaw)} * -0.6f, t.yaw, 0.f, t.stride);
    }
  }
  for (auto it = tows_.begin(); it != tows_.end();) it = it->second.seen ? std::next(it) : tows_.erase(it);
}

void App::drawGoldMarks(const Rectangle& map, float k) {
  const World& w = sim_.world;
  const Goldfields& g = sim_.gold;
  auto at = [&](Vec2 p) { return Vector2{map.x + p.x * k, map.y + p.y * k}; };
  for (const Goldfields::Company& c : g.companies) {  // who is out for it just now, like the caravans of old maps
    if (!c.cart() || c.who.empty()) continue;
    const Agent& a = sim_.agents[(size_t)c.who[0].agent];
    DrawCircleV(at({a.x, a.y}), 2.4f, {250, 214, 110, 255});
  }
  for (size_t i = 0; i < w.lodes.size(); ++i) {
    const Goldfields::Claim& c = g.claims[i];
    if (c.known == Goldfields::Claim::Untried) continue;
    const bool gold = c.known == Goldfields::Claim::Gold;
    const Vector2 p = at(w.lodes[i].at);
    DrawPoly(p, 4, gold ? 7.f : 4.5f, 0, {20, 20, 26, 230});
    DrawPoly(p, 4, gold ? 5.4f : 3.2f, 0, gold ? Color{255, 206, 74, 255} : Color{150, 146, 138, 255});
    if (!CheckCollisionPointCircle(GetMousePosition(), p, 9)) continue;
    std::string text = c.known == Goldfields::Claim::Barren ? "Dug here, and found nothing" : gold ? "Gold" : "The gold is all dug out";
    if (gold && c.town >= 0) text += " of " + w.settlements[(size_t)c.town].name + util::fmt(": %.0f ore dug and waiting", c.heap);
    ui::label(text.c_str(), p.x + 9, p.y - 12, 16, ui::th.text);
  }
}
