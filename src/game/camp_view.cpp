// The camps of adventurers in the game client, and the ropes they leave hanging in the rock. When they pitch, dig and climb is in
// sim/expeditions.h, the shapes are in game/creature.cpp, and how the people move is in WorldRenderer::drawNpcs and poseFor.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "raymath.h"

void App::drawExpeditions() {
  using P = Expeditions::Party;
  CreatureRenderer& draw = renderer_.creatures;
  const World& w = sim_.world;
  const Vec2 cam{camera_.position.x, camera_.position.z};
  auto on = [&](Vec2 p, float up = 0.f) { return Vector3{p.x, w.surfaceAt(p.x, p.y) + up, p.y}; };
  auto yawTo = [](Vec2 from, Vec2 to) { return std::atan2(to.y - from.y, to.x - from.x); };
  for (const Expeditions::Pit& q : sim_.expeditions.pits)
    if (dist(q.at, cam) < draw.radius) draw.prop(CampProp::FirePit, on(q.at), 0.f);
  for (const P& p : sim_.expeditions.parties) {
    const Vec2 fire = p.trail[p.camp];
    if (p.stage < P::Setting || p.stage > P::Packing || dist(fire, cam) > draw.radius + 200.f) continue;
    const float front = yawTo(Expeditions::tentAt(w, p, 0), fire);
    if (p.dug > 0.05f) {
      draw.prop(p.wood > 0.5f && p.dug > 0.9f ? CampProp::FirePitLaid : CampProp::FirePit, on(fire), front, 0.35f + 0.65f * std::min(1.f, p.dug));
      if (p.lit) {
        renderer_.fires.push_back(on(fire, 0.35f));
        for (int k = 0; k < 2; ++k) draw.prop(CampProp::Flames, on(fire, 0.04f), 1.3f * (float)k + (float)((int)(GetTime() * 7.0 + 0.5 * k) % 5) * 1.7f, 0.85f + 0.22f * (float)std::sin(GetTime() * (9.0 + 4.0 * k)));
      }
    }
    if (p.pot && p.wood > 0.9f && p.stage >= P::Evening && p.stage <= P::Morning) draw.prop(CampProp::Pot, on(fire), front);
    for (int k = 0; k < p.tents; ++k) {
      const float up = p.pitched - (float)k;  // of this one
      if (up <= 0.02f) continue;
      const Vec2 t = Expeditions::tentAt(w, p, k);
      Vector3 at = on(t);
      const float yaw = yawTo(t, fire);
      for (int c = 0; c < 4; ++c) {  // the lowest corner has to touch the ground
        const float x = c & 1 ? 1.2f : -1.2f, z = c & 2 ? 1.f : -1.f;
        at.y = std::min(at.y, w.surfaceAt(t.x + std::cos(yaw) * x - std::sin(yaw) * z, t.y + std::sin(yaw) * x + std::cos(yaw) * z) + 0.12f);
      }
      draw.prop(up < 0.6f ? CampProp::CanvasDown : CampProp::CanvasTent, up < 0.6f ? on(t) : at, yaw);
    }
    if (p.stage >= P::Evening && p.stage <= P::Morning)
      for (size_t i = 0; i < p.who.size(); ++i) {
        if (!Outfitters::carries(sim_.agents[(size_t)p.who[i].agent], Outfitters::gearOf(sim_, "camp_roll"))) continue;
        float yaw = 0;
        const Vec2 bed = Expeditions::placeAt(w, p, i, Expeditions::Sleeps, &yaw);
        draw.prop(CampProp::CampRoll, on(bed, 0.02f), yaw);
      }
    if (!p.roped) continue;
    // From a stake above the edge down to the foot, a little to the side of those who climb. It lies on the rock where that bulges.
    const Vec2 a = p.trail[p.near], b = p.trail[p.near + 1];
    const bool rises = w.surfaceAt(b.x, b.y) > w.surfaceAt(a.x, a.y);
    const float in = Expeditions::facing(w, p);
    const Vec2 side{-std::sin(in) * 0.42f, std::cos(in) * 0.42f}, low = (rises ? a : b) + side, high = (rises ? b : a) + side + Vec2{std::cos(in) * 1.2f, std::sin(in) * 1.2f};
    draw.prop(CampProp::Stake, on(high), in);
    const float len = dist(low, high);
    const int n = std::max(2, (int)(len / 1.5f));
    Vector3 last = on(high, 0.2f);
    for (int k = 1; k <= n; ++k) {
      const Vector3 next = on(high + (low - high) * ((float)k / (float)n), 0.07f);
      draw.span(CampProp::RopeLine, last, next);
      last = next;
    }
  }
}
