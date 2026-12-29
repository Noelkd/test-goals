// Starting the game at a sight of the island (--at), and taking a picture of it (--shot).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "game/app.h"
#include "raymath.h"
#include "world/signs.h"

// --at hills|plain|farm|boats|beach|weir|mountain|summit|gorge|cave|chamber|sign:TRADE, or X,Z,YAW,PITCH.
void App::startAtPlace(const std::string& what) {
  const World& w = sim_.world;
  Player& pl = sim_.player;
  const Vec2 home = pl.pos;
  auto nearest = [&](const std::vector<Vec2>& v) {
    return std::min_element(v.begin(), v.end(), [&](const Vec2& a, const Vec2& b) { return dist2(a, home) < dist2(b, home); });
  };
  auto facing = [&](Vec2 to) { return std::atan2(to.y - pl.pos.y, to.x - pl.pos.x); };
  bool found = true;
  float x = 0, z = 0, yaw = 0, pitch = 0;
  pl.pitch = 0;
  pl.settlement = std::max(0, pl.settlement);
  bool inside = false;
  if (std::sscanf(what.c_str(), "%f,%f,%f,%f", &x, &z, &yaw, &pitch) >= 2) {
    pl.pos = {x, z}, pl.yaw = yaw, pl.pitch = pitch;
  } else if ((what == "mountain" || what == "summit") && !w.peaks.empty()) {
    std::vector<Vec2> high;
    for (const Vec2& q : w.peaks)
      if (high.empty() || w.heightAt(q.x, q.y) > 450.f) high.push_back(q);
    const Vec2 top = what == "summit" ? w.peaks[0] : *nearest(high);
    pl.pos = top;
    if (what == "summit") pl.yaw = facing(home), pl.pitch = -0.12f;
    else {
      // from open ground a few kilometres off
      float best = -1e9f;
      for (int k = 0; k < 400; ++k) {
        const float a = (float)k * 2.399963f, d = 2400.f + 6.f * (float)k;
        const Vec2 p{top.x + std::cos(a) * d, top.y + std::sin(a) * d};
        const uint8_t b = w.biomeAt(p.x, p.y);
        if (b != B_Grass && b != B_Farm) continue;
        const float worth = -w.heightAt(p.x, p.y) - 0.01f * d - 40.f * (float)(w.biomeAt(top.x + std::cos(a) * (d - 120.f), top.y + std::sin(a) * (d - 120.f)) == B_Forest);
        if (worth > best) best = worth, pl.pos = p;
      }
      pl.yaw = facing(top), pl.pitch = 0.08f;
    }
  } else if (what == "gorge" && !w.gorges.empty()) {
    pl.pos = *nearest(w.gorges);
    float best = 1e9f;  // along the bed, downstream
    for (int k = 0; k < 32; ++k) {
      const float a = (float)k * PI / 16.f;
      float sum = 0;
      for (float d = 20.f; d < 140.f; d += 20.f) sum += w.surfaceAt(pl.pos.x + std::cos(a) * d, pl.pos.y + std::sin(a) * d);
      if (sum < best) best = sum, pl.yaw = a;
    }
    pl.pitch = 0.12f;
  } else if ((what == "cave" || what == "chamber") && !w.caves.empty()) {
    const Cave& c = *std::min_element(w.caves.begin(), w.caves.end(), [&](const Cave& a, const Cave& b) { return dist2({a.mouthX, a.mouthY}, home) < dist2({b.mouthX, b.mouthY}, home); });
    inside = what == "chamber";
    if (inside) {
      const auto& n = *std::max_element(c.nodes.begin(), c.nodes.end(), [](const Cave::Node& a, const Cave::Node& b) { return a.r < b.r; });
      const auto way = std::find_if(c.links.begin(), c.links.end(), [&](const Cave::Link& l) { return &c.nodes[(size_t)l.b] == &n; });
      const Cave::Node& from = c.nodes[(size_t)(way == c.links.end() ? 0 : way->a)];
      const float d = std::hypot(from.x - n.x, from.y - n.y), k = n.r * 0.95f / std::max(1.f, d);
      pl.pos = {n.x + (from.x - n.x) * k, n.y + (from.y - n.y) * k};
      pl.y = c.at(pl.pos.x, pl.pos.y).floor;
      pl.yaw = facing({n.x, n.y});
    } else {
      pl.pos = {c.mouthX - c.dirX * 8.f, c.mouthY - c.dirY * 8.f};
      pl.yaw = std::atan2(c.dirY, c.dirX);
      pl.pitch = 0.30f;
    }
  } else if (what == "hills" || what == "plain") {
    // the most uneven, or the most even, grassland around
    float best = -1e9f;
    for (int k = 0; k < 3000; ++k) {
      const float a = (float)k * 2.399963f, d = 500.f + 3.f * (float)k;
      Vec2 p{home.x + std::cos(a) * d, home.y + std::sin(a) * d};
      if (what == "plain") {  // fields lie around the towns
        const Settlement& s = w.settlements[(size_t)k % w.settlements.size()];
        p = {s.center.x + std::cos(a) * (s.radius + 0.4f * (float)k), s.center.y + std::sin(a) * (s.radius + 0.4f * (float)k)};
      }
      if (w.biomeAt(p.x, p.y) != (what == "plain" ? B_Farm : B_Grass) || w.buildingAt(p.x, p.y, 30.f) >= 0) continue;
      float lo = 1e9f, hi = -1e9f;
      for (int q = 0; q < 24; ++q) {
        const float h = w.heightAt(p.x + std::cos((float)q) * 25.f * (float)q, p.y + std::sin((float)q) * 25.f * (float)q);
        lo = std::min(lo, h), hi = std::max(hi, h);
      }
      const float here = w.heightAt(p.x, p.y), worth = what == "plain" ? lo - hi - 4.f * std::max(0.f, 5.f - lo) : (lo < 2.f ? -1e8f : (hi > 130.f ? -1e8f : (hi - lo) + 0.6f * (here - lo)));
      if (worth > best) best = worth, pl.pos = p;
    }
    best = -1e9f;  // towards the most fields, or over a hollow to the next hills
    for (int k = 0; k < 24; ++k) {
      const float a = (float)k * PI / 12.f;
      float worth = 0;
      for (float d = 40.f; d < 700.f; d += 40.f) {
        const Vec2 q{pl.pos.x + std::cos(a) * d, pl.pos.y + std::sin(a) * d};
        const float h = w.heightAt(q.x, q.y) - w.heightAt(pl.pos.x, pl.pos.y);
        const uint8_t b = w.biomeAt(q.x, q.y);
        worth += what == "plain" ? (b == B_Farm ? 1.f : (b == B_Sea || b == B_Town ? -3.f : 0.f)) : (b == B_Forest && d < 150.f ? -40.f : (d < 200.f ? -h : std::fabs(h)));
      }
      if (worth > best) best = worth, pl.yaw = a;
    }
  } else if (what == "boats" || what == "beach" || what == "weir") {
    // the fishers: beside a boat at sea, behind one on the beach, or on the bank at a weir with somebody at work
    if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    sim_.setHour(what != "boats" ? 5 : opt_.hour >= 0 ? opt_.hour : 10);
    if (what == "boats")  // no boat is out in a gale: then on the next fair day
      for (int d = 1; d < 12 && std::none_of(sim_.fishery.boats.begin(), sim_.fishery.boats.end(), [](const Boat& b) { return b.out; }); ++d) {
        sim_.skipToDay((sim_.dayOfYear() + 1) % Sim::kDaysPerYear);
        sim_.setHour(opt_.hour >= 0 ? opt_.hour : 10);
      }
    if (what != "boats") sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 5) * 60));
    found = false;
    int most = -1;
    if (what == "weir") {
      for (const Weir& v : sim_.fishery.weirs) {
        int n = 0;
        for (const Agent& a : sim_.agents) n += a.alive && a.loc == LOC_work && !a.moving && dist2({a.x, a.y}, v.bank) < 16.f;
        n = std::min(n, 5);
        if (n <= most) continue;
        most = n, found = true;
        const float a = v.across + 2.2f;
        pl.pos = {v.bank.x + std::cos(a) * 9.f, v.bank.y + std::sin(a) * 9.f};
        pl.yaw = std::atan2(v.bank.y + std::sin(v.across) * 5.f - pl.pos.y, v.bank.x + std::cos(v.across) * 5.f - pl.pos.x), pl.pitch = -0.10f;
      }
    }
    for (const Boat& b : sim_.fishery.boats) {
      if (what == "weir" || b.crew.empty() || (what == "boats" && !b.out)) continue;
      int n = 0;
      for (int i : b.crew) n += sim_.agents[(size_t)i].aboard || (what == "beach" && sim_.agents[(size_t)i].loc == LOC_work);
      for (const Boat& o : sim_.fishery.boats) n += &o != &b && o.out == b.out && dist(o.beach, b.beach) < 60.f;
      if (n <= most) continue;
      most = n, found = true;
      const Vec2 to = b.where((float)(sim_.minute() % Sim::kMinutesPerDay)).pos;
      const float a = b.seaward + (what == "boats" ? 0.5f : 2.5f), d = 15.f;
      pl.pos = {to.x + std::cos(a) * d, to.y + std::sin(a) * d};
      pl.yaw = facing(to), pl.pitch = -0.06f;
    }
  } else if (what.rfind("sign:", 0) == 0) {
    // under the nearest sign of a trade or an alehouse: sign:bakers, sign:Golden Boar, or sign:tavern for any of them
    const std::string of = what.substr(5);
    float best = 1e30f;
    for (const Building& b : w.buildings) {
      const std::string job = b.job >= 0 ? sim_.jobs.at(b.job).id : "";
      const float d = dist2({b.x, b.y}, home);
      if (signs::forBuilding(b, job) < 0 || d >= best || (of != job && b.name != "The " + of && (of != "tavern" || b.structureId != of))) continue;
      best = d;
      const float u = doorHalf(b) + 0.55f;
      pl.pos = b.toWorld(u - 2.6f, b.d * 0.5f + 1.7f);
      pl.yaw = facing(b.toWorld(u, b.d * 0.5f + 0.67f)), pl.pitch = 0.3f;
    }
    pl.thirdPerson = false;
    found = best < 1e30f;
    if (!found) toast("Nobody hangs out a sign of " + of + " on this island.", 1);
  } else if (what == "farm") {
    // beside the most people at work in the fields, once the morning has brought them there
    const int until = opt_.hour >= 0 ? opt_.hour : 10;
    if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    sim_.setHour(5);
    sim_.advance(std::max(1, (until - 5) * 60));
    int most = 0;
    const Agent* pick = nullptr;
    auto out = [](const Agent& a) { return a.alive && a.afield && a.loc == LOC_work && !a.moving; };
    for (const Agent& a : sim_.agents) {
      if (!out(a)) continue;
      int n = 0;
      for (const Agent& b : sim_.agents) n += out(b) && dist2({a.x, a.y}, {b.x, b.y}) < 25.f * 25.f;
      if (n > most) most = n, pick = &a;
    }
    if (pick) {
      const Vec2 at{pick->x, pick->y};
      float best = 1e9f;
      for (int k = 0; k < 24; ++k) {  // from where nothing is in the way
        const float a = (float)k * PI / 12.f;
        const Vec2 p{at.x + std::cos(a) * 15.f, at.y + std::sin(a) * 15.f};
        float row = 0;  // how wide the row of people looks from there
        for (const Agent& b : sim_.agents)
          if (out(b) && dist2(at, {b.x, b.y}) < 25.f * 25.f) row += std::fabs((b.x - at.x) * std::sin(a) - (b.y - at.y) * std::cos(a));
        const float worth = std::fabs(w.heightAt(p.x, p.y) - w.heightAt(at.x, at.y) - 1.f) + (w.buildingAt(p.x, p.y, 4.f) >= 0 ? 100.f : 0.f) - row / (float)most;
        if (worth < best) best = worth, pl.pos = p;
      }
      pl.yaw = facing(at);
    }
    found = pick != nullptr;
  } else {
    found = false;
    toast("There is no " + what + " on this island.", 1);
  }
  if (!found) return;
  if (!inside) pl.y = w.groundAt(pl.pos.x, pl.pos.y);
  playerY_ = pl.y = w.standingAt(pl.pos.x, pl.pos.y, pl.y + 0.1f, 0, &pl.cave);
  pl.floor = 0;
  if (what != "farm" && what != "boats" && what != "beach" && what != "weir") {
    if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    sim_.setHour(opt_.hour >= 0 ? opt_.hour : 10);
  }
  sim_.updatePlayerSettlement();
  crowd_.reset(sim_);
  showIntro_ = false;
  updateCamera();
}
