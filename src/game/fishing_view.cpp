// The fishers' boats, net racks and weirs in the game client. Where they are is in sim/fishing.h, their shapes are in
// game/creature.cpp, and the crews are drawn by WorldRenderer::drawCrews.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "raymath.h"

void App::drawFishing() {
  CreatureRenderer& draw = renderer_.creatures;
  const World& w = sim_.world;
  const float minute = (float)(sim_.minute() % Sim::kMinutesPerDay) + std::min(simAccum_, 1.f), t = (float)GetTime();
  auto ahead = [](Vec2 p, float a, float d) { return Vec2{p.x + std::cos(a) * d, p.y + std::sin(a) * d}; };
  auto on = [&](Vec2 p) { return Vector3{p.x, w.surfaceAt(p.x, p.y), p.y}; };
  const float reach = draw.radius + 300.f;
  const Vec2 cam{camera_.position.x, camera_.position.z};
  for (size_t i = 0; i < sim_.fishery.boats.size(); ++i) {
    const Boat& b = sim_.fishery.boats[i];
    if (dist(b.beach, cam) > reach) continue;
    const Boat::Place at = b.where(minute);
    const float ground = w.surfaceAt(at.pos.x, at.pos.y);
    const bool afloat = ground < kBoatDraught;
    const float bob = afloat ? 0.05f * std::sin(t * 1.1f + (float)i * 1.7f) : 0.f;
    const Task* task = b.crew.empty() ? nullptr : sim_.taskOf(sim_.agents[(size_t)b.crew[0]]);
    const bool tarring = task && task->step == LS_tar;
    draw.prop(tarring ? CampProp::BoatKeelUp : (at.stage == Boat::Outward || at.stage == Boat::Homeward ? CampProp::BoatSailing : CampProp::Boat),
              {at.pos.x, std::max(ground - 0.05f, kBoatDraught + bob), at.pos.y}, at.yaw);
    if (at.stage == Boat::Fishing) draw.prop(CampProp::Floats, {at.pos.x, 0.f, at.pos.y}, at.yaw);
    // behind her the nets hang, and in the cold months fish
    const Vec2 racks = ahead(b.beach, b.seaward, -10.f);
    if (w.buildingAt(racks.x, racks.y, 4.f) >= 0) continue;
    const bool drying = sim_.month() >= 9 || sim_.month() <= 1;
    draw.prop(CampProp::NetRack, on(racks), b.seaward);
    const Vec2 fish = ahead(racks, b.seaward, -5.f);
    if (drying && i % 2 == 0 && w.buildingAt(fish.x, fish.y, 3.f) < 0) draw.prop(CampProp::FishRack, on(fish), b.seaward);
  }
  for (const Weir& v : sim_.fishery.weirs)
    if (dist(v.bank, cam) < reach) {
      const Vec2 mid = ahead(v.bank, v.across, 12.f);
      draw.prop(CampProp::Weir, {v.bank.x, w.surfaceAt(mid.x, mid.y) + 0.10f, v.bank.y}, v.across);
    }
}
