// Starting the game at a sight of the island (--at), and going to any place from the map.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

#include "game/app.h"
#include "game/ui.h"
#include "game/wares.h"
#include "raymath.h"
#include "world/climbs.h"
#include "sim/belongings.h"
#include "world/signposts.h"
#include "world/signs.h"

#include "world/roomlamps.h"

namespace {
struct Lookout { Vec2 pos; float yaw = 0, worth = 0, pitch = 0; };

// Where one sees the most of the island from high up: one place to a mountain, the best first.
std::vector<Lookout> lookouts(const World& w) {
  static const float kWorth[B_COUNT] = {0.5f, 0.8f, 0.8f, 1.f, 1.2f, 1.f, 2.f, 5.f, 0.9f, 1.f};
  constexpr int kWays = 32;
  std::vector<Lookout> out;
  for (const Vec2& peak : w.peaks) {
    if (w.heightAt(peak.x, peak.y) < 300.f) continue;
    Lookout best;
    for (int k = 0; k < 90; ++k) {
      const float a = (float)k * 2.399963f, r = 45.f * std::sqrt((float)k);
      const Vec2 p{peak.x + std::cos(a) * r, peak.y + std::sin(a) * r};
      const float eye = w.surfaceAt(p.x, p.y) + 1.7f;
      float seen[kWays] = {};
      for (int i = 0; i < kWays; ++i) {
        const float b = (float)i * 2.f * PI / (float)kWays, cx = std::cos(b), cz = std::sin(b);
        float horizon = -1e9f;
        for (float d = 20.f; d < 12000.f; d *= 1.07f) {
          const float x = p.x + cx * d, z = p.y + cz * d, h = std::max(0.f, w.heightAt(x, z)), up = (h - eye) / d;
          if (up < horizon) continue;
          horizon = up;
          if (d > 400.f) seen[i] += kWorth[w.biomeAt(x, z)] * (d < 6000.f ? 1.f : 0.5f);
        }
      }
      for (int i = 0; i < kWays; ++i) {
        float sum = 0;
        for (int j = -3; j <= 3; ++j) sum += seen[(i + j + kWays) % kWays];
        if (sum > best.worth) best = {p, (float)i * 2.f * PI / (float)kWays, sum};
      }
    }
    if (std::none_of(out.begin(), out.end(), [&](const Lookout& l) { return dist(l.pos, best.pos) < 1500.f; })) out.push_back(best);
  }
  std::sort(out.begin(), out.end(), [](const Lookout& a, const Lookout& b) { return a.worth > b.worth; });
  return out;
}

// For each town and village a height a few kilometres off with a clear view down on it, the best first.
std::vector<Lookout> overlooks(const World& w) {
  std::vector<Lookout> out;
  for (const Settlement* s : w.places()) {
    const Vec2 to = s->center;
    const float low = w.heightAt(to.x, to.y);
    Lookout best;
    for (float r = 3000.f + s->radius; r < 7000.f; r += 100.f)
      for (int k = 0; k < 96; ++k) {
        const float a = (float)k * 2.f * PI / 96.f, size = std::sqrt(s->radius);
        const Vec2 p{to.x + std::cos(a) * r, to.y + std::sin(a) * r};
        const float eye = w.surfaceAt(p.x, p.y) + 1.6f, down = (eye - low) / r;
        if (down * size <= best.worth || w.heightAt(p.x, p.y) < 1.f) continue;
        bool clear = true;
        for (float side : {0.f, -1.f, 1.f}) {
          const Vec2 e{to.x - std::sin(a) * s->radius * side, to.y + std::cos(a) * s->radius * side};
          for (float t = 0.0015f; t < 0.96f && clear; t += 0.004f) clear = w.surfaceAt(Lerp(p.x, e.x, t), Lerp(p.y, e.y, t)) < Lerp(eye, low + 2.f, t) - 0.3f;
        }
        if (clear) best = {p, std::atan2(to.y - p.y, to.x - p.x), down * size, -std::atan(down)};
      }
    if (best.worth > 0.f) out.push_back(best);
  }
  std::sort(out.begin(), out.end(), [](const Lookout& a, const Lookout& b) { return a.worth > b.worth; });
  return out;
}
}  // namespace

// item:kitchen, item:stall, item:shelf:bakers_workshop ...: there, and pointing at the nearest thing.
void App::pointAtItem() {
  Player& pl = sim_.player;
  const World& w = sim_.world;
  int bi = w.insideOf(pl.pos.x, pl.pos.y, nullptr, pl.floor);
  if (opt_.at.rfind("item:table", 0) == 0) {
    float most = -1.f, aimYaw = 0, aimPitch = 0;
    for (const FoldTable& t : sim_.tables.all())
      for (const belongings::Inside in = dist(t.at, pl.pos) < 2.f ? belongings::onTable(sim_, t) : belongings::Inside{}; const belongings::Thing& x : in.things) {
        Vec2 p;
        float y = 0;
        if (!x.there || !belongings::standsAt(sim_, in.building, x, &p, &y)) continue;
        const float yaw = std::atan2(p.y - pl.pos.y, p.x - pl.pos.x), before = std::cos(yaw - pl.yaw);
        if (before > most) most = before, aimYaw = yaw, aimPitch = std::atan2(y + 0.05f - pl.y - 1.62f, dist(p, pl.pos));
      }
    if (most > 0.f) pl.yaw = aimYaw, pl.pitch = aimPitch;
    return;
  }
  if (bi < 0)
    for (const Building& b : w.buildings)
      if (b.kind == BK_stall && (bi < 0 || dist2({b.x, b.y}, pl.pos) < dist2({w.buildings[(size_t)bi].x, w.buildings[(size_t)bi].y}, pl.pos))) bi = b.id;
  if (bi < 0) return;
  const Building& b = w.buildings[(size_t)bi];
  if (b.kind == BK_stall) pl.pos = b.toWorld(0.3f, -b.d * 0.5f + 2.1f), pl.y = w.groundAt(pl.pos.x, pl.pos.y);  // up to the counter
  const Vector3 eye{pl.pos.x, pl.y + 1.62f, pl.pos.y};
  float best = -1.f;
  Vector3 at{};
  const belongings::Inside in = belongings::lookInto(sim_, {bi})[0];
  for (const belongings::Thing& t : in.things) {
    if ((!t.there && opt_.at != "item:candle:empty") || t.floor != pl.floor || t.at == belongings::Kept::Bed) continue;
    if (opt_.at.rfind("item:candle", 0) == 0 && t.kind != belongings::Thing::Candle) continue;
    const Vec2 p = b.toWorld(t.u, t.v);
    const Vector3 q{p.x, (b.kind == BK_stall ? stallFoot(w, b) : floorLevel(b, t.floor)) + t.y + (t.there ? 0.05f : 0.f), p.y};
    const Vector3 to{q.x - eye.x, q.y - eye.y, q.z - eye.z};
    const float d = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z), before = (to.x * std::cos(pl.yaw) + to.z * std::sin(pl.yaw)) / d;
    if (d < (b.kind == BK_stall ? 2.8f : 2.2f) && before - 0.2f * d > best) best = before - 0.2f * d, at = to;
  }
  for (const belongings::Taken& t : pl.taken)  // item:pack: at the empty place of something in the bag
    if (const Vec2 p = b.toWorld(t.thing.u, t.thing.v); t.building == bi && dist(p, pl.pos) < 1.9f) {
      at = {p.x - eye.x, floorLevel(b, t.thing.floor) + t.thing.y - eye.y, p.y - eye.z}, best = 1.f;
      modal_ = Modal::None;
    }
  if (best > -1.f) pl.yaw = std::atan2(at.z, at.x), pl.pitch = std::atan2(at.y, std::hypot(at.x, at.z));
}

// --at table, table:TRADE: before a seller's fold-out table on the market (table:row: the whole market from its edge; table:walk: one being carried there; table:setup: as they are put up).
bool App::startAtTable(const std::string& trade, bool skipTime) {
  Player& pl = sim_.player;
  const World& w = sim_.world;
  if (skipTime) {
    if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    sim_.setHour(5);
    sim_.advance(trade == "walk" ? 100 : trade == "setup" ? 175 : std::max(1, ((opt_.hour >= 0 ? opt_.hour : 11) - 5) * 60 - 15));
    if (trade == "setup") sim_.setHour(8), sim_.advance(4);
    else if (trade != "walk") sim_.advance(15);
  }
  const Vec2 plaza = w.settlements[(size_t)pl.settlement].plaza;
  if (trade == "walk") {
    for (int k = 0; k < 90; ++k, sim_.advance(1))
      for (const Agent& a : sim_.agents) {
        if (!a.alive || a.settlement != pl.settlement || !a.moving || a.moveTo != LOC_work || !sim_.tables.carries(a) || dist({a.x, a.y}, plaza) > 55.f || w.blocked(a.x, a.y, 0.4f) || a.pathIdx + 1 >= (int)a.path.size()) continue;
        const Vec2 to = a.path[(size_t)a.pathIdx + 1];
        const float yaw = std::atan2(to.y - a.y, to.x - a.x) + 1.1f;  // from their right, where the table is
        const Vec2 p{a.x + std::cos(yaw) * 3.4f, a.y + std::sin(yaw) * 3.4f};
        const bool alone = std::none_of(sim_.agents.begin(), sim_.agents.end(), [&](const Agent& o) { return o.alive && o.id != a.id && o.room < 0 && dist2({o.x, o.y}, p) < 4.f * 4.f; });
        if (!alone || w.buildingAt(p.x, p.y, 3.f) >= 0 || w.buildingAt(a.x, a.y, 4.f) >= 0 || !w.clearLine(p, {a.x, a.y})) continue;
        pl.pos = p, pl.yaw = std::atan2(a.y - p.y, a.x - p.x), pl.pitch = -0.15f;
        return true;
      }
    return false;
  }
  float best = -1e9f;
  for (const FoldTable& t : sim_.tables.all()) {
    const std::string& id = sim_.jobs.occ(sim_.agents[(size_t)t.agent].occ).id;
    if (t.town != pl.settlement || (trade != "row" && trade != "setup" && !trade.empty() && id != trade)) continue;
    const belongings::Inside in = belongings::onTable(sim_, t);
    std::vector<const FoldTable*> round;
    sim_.tables.near(t.at, 9.f, round);
    const float worth = (float)std::count_if(in.things.begin(), in.things.end(), [](const belongings::Thing& x) { return x.there; }) + (float)round.size() * 2.f;
    if (worth <= best) continue;
    best = worth;
    const float c = std::cos(t.yaw), s = std::sin(t.yaw);
    pl.pos = {t.at.x + c * 1.15f, t.at.y + s * 1.15f}, pl.yaw = std::atan2(t.at.y - pl.pos.y, t.at.x - pl.pos.x), pl.pitch = -0.42f;
  }
  if (best > -1e9f && trade == "row") {
    // from where most tables are in sight
    float most = -1;
    for (int k = 0; k < 24; ++k) {
      const float ang = 0.2618f * (float)k, r = 15.f;
      const Vec2 p{plaza.x + std::cos(ang) * r, plaza.y + std::sin(ang) * r};
      if (w.blocked(p.x, p.y, 0.8f) || sim_.tables.hit(p, 0.9f) || !w.clearLine(p, plaza)) continue;
      float n = 0;
      for (const FoldTable& t : sim_.tables.all())
        if (const float d = dist(t.at, p); d < 28.f && (std::cos(ang) * (p.x - t.at.x) + std::sin(ang) * (p.y - t.at.y)) > 0.75f * d) n += d < 2.5f ? -1.f : 1.f - d * 0.02f;
      if (n > most) most = n, pl.pos = p, pl.yaw = ang + PI, pl.pitch = -0.12f;
    }
  }
  return best > -1e9f;
}

// --at candle|candle:new|candle:stub|candle:empty|candle:change|kitchen|pack|chest|stall|table|table:TRADE|table:row|table:walk|table:setup|shelf:PLACE|shopper|fetching|lookout|lookout:2|overlook|overlook:2|hills|plain|farm|show|show:juggle|debt|belongings|beggar|quarrel|signing|wedding|birth|notary|papers|papers:court|papers:deaths|papers:notary|papers:sales|papers:guild|boats|beach|weir|mountain|summit|gorge|climb|climb:gorge|climb:peak|camp|cave|chamber|sign:TRADE|signpost|signpost:2|site|site:guild, tavern, drinker (an alcoholic with a flask at work), a place of work such as quarry or in:brewers_workshop, patient, or X,Z,YAW,PITCH.
void App::startAtPlace(const std::string& what, bool skipTime) {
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
    if (skipTime && opt_.hour > 5) sim_.setHour(5), sim_.advance((opt_.hour - 5) * 60);  // the morning is lived through, so people are where they work
  } else if (what.rfind("lookout", 0) == 0 && !w.peaks.empty()) {
    const std::vector<Lookout> all = lookouts(w);
    const size_t n = what.size() > 8 ? (size_t)std::max(0, std::atoi(what.c_str() + 8) - 1) : 0;
    found = !all.empty();
    if (found) {
      const Lookout& l = all[std::min(n, all.size() - 1)];
      pl.pos = l.pos, pl.yaw = l.yaw, pl.pitch = -0.14f, pl.thirdPerson = false;
    }
  } else if (what.rfind("overlook", 0) == 0) {
    const std::vector<Lookout> all = overlooks(w);
    const size_t n = what.size() > 9 ? (size_t)std::max(0, std::atoi(what.c_str() + 9) - 1) : 0;
    found = !all.empty();
    if (found) {
      const Lookout& l = all[std::min(n, all.size() - 1)];
      pl.pos = l.pos, pl.yaw = l.yaw, pl.pitch = l.pitch, pl.thirdPerson = false;
    }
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
      if (what == "plain") {  // fields lie around the villages
        const Settlement& s = w.villages.empty() ? w.settlements[(size_t)k % w.settlements.size()] : w.villages[(size_t)k % w.villages.size()];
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
  } else if (what == "felling") {  // behind a stump, with a woodcutter at work near by
    if (skipTime) sim_.setHour(5), sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 5) * 60));
    const Woodland& woods = sim_.woodland;
    float best = -1;
    for (const Agent& a : sim_.agents) {
      if (!a.alive || sim_.jobs.occ(a.occ).fells <= 0 || a.loc != LOC_work || a.moving || a.workB >= 0) continue;
      const Vec2 who{a.x, a.y};
      const int cx = w.toCell(a.x), cy = w.toCell(a.y);
      for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
          if (w.biomeAtCell(cx + dx, cy + dy) != B_Forest) continue;
          for (int k = 0; k < Woodland::stems(cx + dx, cy + dy); ++k) {
            const Vec2 p = Woodland::at(w, cx + dx, cy + dy, k);
            const float d = dist(p, who);
            if (woods.stage((cy + dy) * w.S + cx + dx, k) > 1 || d < 3.f || d > 30.f || w.biomeAt(p.x, p.y) != B_Forest || w.buildingAt(p.x, p.y, 12.f) >= 0) continue;
            float worth = (woods.stage((cy + dy) * w.S + cx + dx, k) == 0 ? 50.f : 30.f) - d;
            for (int q = 0; q < Woodland::stems(cx, cy); ++q) worth += woods.stage(cy * w.S + cx, q) < Woodland::kStages ? 6.f : 0.f;
            if (worth <= best) continue;
            const Vec2 back = (p - who) * (1.f / d);
            best = worth, pl.pos = p + back * 4.f + Vec2{-back.y, back.x} * 2.2f, pl.yaw = facing(who), pl.pitch = -0.12f;
          }
        }
    }
    found = best >= 0;
  } else if (what == "boats" || what == "beach" || what == "weir") {
    // the fishers: beside a boat at sea, behind one on the beach, or on the bank at a weir with somebody at work
    if (skipTime && opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    if (skipTime) sim_.setHour(what != "boats" ? 5 : opt_.hour >= 0 ? opt_.hour : 10);
    if (skipTime && what == "boats")  // no boat is out in a gale: then on the next fair day
      for (int d = 1; d < 12 && std::none_of(sim_.fishery.boats.begin(), sim_.fishery.boats.end(), [](const Boat& b) { return b.out; }); ++d) {
        sim_.skipToDay((sim_.dayOfYear() + 1) % Sim::kDaysPerYear);
        sim_.setHour(opt_.hour >= 0 ? opt_.hour : 10);
      }
    if (skipTime && what != "boats") sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 5) * 60));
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
  } else if (what == "camp" || what.rfind("climb", 0) == 0) {
    // by the fire of an expedition, or where one sees somebody in the rock; with a jump in time that day is lived through
    using P = Expeditions::Party;
    const bool camp = what == "camp";
    if (skipTime) {
      const int until = opt_.hour >= 0 ? opt_.hour : (camp ? 20 : 13);
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(8);
      sim_.advance(std::max(1, (until > 8 ? until - 8 : until + 16) * 60));
    }
    found = false;
    const Agent* who = nullptr;
    const P* party = nullptr;
    for (int wait = 0; wait < (skipTime ? 240 : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      float best = 1e30f;
      for (const P& p : sim_.expeditions.parties) {
        const ClimbSite& c = w.climbs[(size_t)p.site];
        if (camp) {
          const float worth = dist(c.camp, home) - 20000.f * (float)p.who.size() + (dist(c.camp, home) < 200.f ? 1e6f : 0.f);
          if (p.stage >= P::Setting && p.stage < P::Packing && worth < best) best = worth, party = &p, found = true;
          continue;
        }
        if ((what == "climb:gorge" && !c.gorge) || (what == "climb:peak" && c.gorge)) continue;
        for (const Expeditions::Member& m : p.who) {
          const Agent& a = sim_.agents[(size_t)m.agent];
          const float up = (w.surfaceAt(a.x, a.y) - w.surfaceAt(c.foot.x, c.foot.y)) / c.rise, worth = dist(c.camp, home) + (dist(c.camp, home) < 200.f ? 1e6f : 0.f);
          if (a.onRock() && (!skipTime || (up > 0.12f && up < 0.5f)) && worth < best) best = worth, party = &p, who = &a, found = true;
        }
      }
    }
    if (found && camp) {
      const Vec2 fire = party->trail[party->camp], tent = Expeditions::tentAt(w, *party, 0);
      const float out = std::atan2(fire.y - tent.y, fire.x - tent.x) + 0.75f;
      pl.pos = {fire.x + std::cos(out) * 6.f, fire.y + std::sin(out) * 6.f};
      pl.yaw = facing(fire + (tent - fire) * 0.4f), pl.pitch = -0.14f, pl.thirdPerson = false;
    } else if (found) {
      const Vec2 at{who->x, who->y};
      const float y = w.surfaceAt(at.x, at.y) + 0.8f, in = Expeditions::facing(w, *party);
      float best = -1e30f;
      for (int k = 0; k < 400; ++k) {
        const float a = (float)k * 2.399963f, d = 7.f + 0.07f * (float)k;
        const Vec2 q{at.x + std::cos(a) * d, at.y + std::sin(a) * d};
        const float h = w.surfaceAt(q.x, q.y), eye = h + 1.7f;
        if (h < 0.3f || std::fabs(eye - y) > d * 1.1f) continue;
        bool seen = true;
        for (float t = 0.05f; t < 0.97f && seen; t += 0.03f) seen = w.surfaceAt(q.x + (at.x - q.x) * t, q.y + (at.y - q.y) * t) < eye + (y - eye) * t - 0.1f;
        const float side = std::fabs(std::sin(std::atan2(at.y - q.y, at.x - q.x) - in));  // 1: along the rock
        const float worth = (seen ? 0.f : -1000.f) - 1.3f * d - 14.f * std::fabs(side - 0.8f) - 6.f * climbs::uneven(w, q, 1.f);
        if (worth > best) best = worth, pl.pos = q;
      }
      pl.yaw = facing(at);
      pl.pitch = std::atan2(y - w.surfaceAt(pl.pos.x, pl.pos.y) - 1.7f, dist(at, pl.pos)), pl.thirdPerson = false;
    }
    if (found) pl.settlement = party->town;
    else toast(camp ? "Nobody camps in the mountains at the moment." : "Nobody is climbing at the moment.", 1);
  } else if (what == "gold" || what == "goldcart" || what == "mint") {
    // a camp of gold diggers, one of their carts under way, or a mint; with a jump in time some days are lived through until there is one
    using C = Goldfields::Company;
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(7);
    }
    const Goldfields& g = sim_.gold;
    const C* c = nullptr;
    int mint = -1;
    const int hour = opt_.hour >= 0 ? opt_.hour : 10;
    for (int m = 0; m < (skipTime ? 20 * Sim::kMinutesPerDay : 1); ++m) {
      if (m) sim_.advance(1);
      if (what == "mint") {
        for (auto& b : w.buildings)
          if (b.structureId == "mint" && (!skipTime || (sim_.hour() == hour && std::any_of(g.mintings.begin(), g.mintings.end(), [&](const Goldfields::Minting& k) { return k.step >= Goldfields::Minting::Smelting; })))) mint = b.id;
      } else {
        for (const C& k : g.companies) {
          const Vec2 lead = Vec2{sim_.agents[(size_t)k.who[0].agent].x, sim_.agents[(size_t)k.who[0].agent].y};
          if (what == "gold" ? k.camped() && k.stage == C::Working && (!skipTime || (sim_.hour() == hour && g.claims[(size_t)k.lode].heap > 12.f))
                             : k.cart() && (k.stage == C::Going || k.stage == C::Returning) && (!skipTime || (k.ore > 0 && dist(lead, k.trail[0]) > 150.f && dist(lead, k.trail.back()) > 100.f))) c = &k;
        }
      }
      if (c || mint >= 0) break;
    }
    found = c || mint >= 0;
    if (mint >= 0) {
      const Building& b = w.buildings[(size_t)mint];
      for (float d = b.d * 0.5f + 12.f; d > b.d * 0.5f + 3.f; d -= 1.f) {
        pl.pos = b.toWorld(b.w * 0.3f, d);
        if (w.buildingAt(pl.pos.x, pl.pos.y, 2.f) < 0) break;
      }
      pl.yaw = facing({b.x, b.y}), pl.pitch = 0.04f, pl.settlement = b.settlement;
    } else if (c && what == "gold") {
      // behind the rock where they dig, with the camp beyond
      const Vec2 fire = c->trail.back(), rock = w.lodes[(size_t)c->lode].at;
      const float back = std::atan2(rock.y - fire.y, rock.x - fire.x);
      float best = -1e30f;
      for (int k = -8; k <= 8; ++k)
        for (float d : {6.5f, 8.5f}) {
          const float a = back + 0.16f * (float)k;
          const Vec2 q = rock + Vec2{std::cos(a) * d, std::sin(a) * d};
          const float up = w.surfaceAt(q.x, q.y) - w.surfaceAt(rock.x, rock.y);
          if (const float v = std::min(up, 3.f) - std::max(0.f, up - 3.f) - 1.5f * std::fabs(std::fabs((float)k) * 0.16f - 0.75f) - 2.f * climbs::uneven(w, q, 1.f); v > best) best = v, pl.pos = q;
        }
      pl.yaw = facing(rock + (fire - rock) * 0.12f);
      pl.pitch = std::atan2(w.surfaceAt(rock.x, rock.y) + 0.7f - w.surfaceAt(pl.pos.x, pl.pos.y) - 1.7f, dist(rock, pl.pos)), pl.thirdPerson = false;
      if (sim_.hour() >= 18 || sim_.hour() < 7) {  // by the fire
        const Vec2 tent = Goldfields::tentAt(w, *c, 0);
        const float out = std::atan2(fire.y - tent.y, fire.x - tent.x) + 0.6f;
        pl.pos = fire + Vec2{std::cos(out) * 7.f, std::sin(out) * 7.f};
        if (dist(pl.pos, Goldfields::cartAt(w, *c)) < 4.f) pl.pos = fire + Vec2{std::cos(out - 1.2f) * 7.f, std::sin(out - 1.2f) * 7.f};
        pl.yaw = facing(fire + (tent - fire) * 0.4f), pl.pitch = -0.12f;
      }
    } else if (c) {
      const Agent& lead = sim_.agents[(size_t)c->who[0].agent];
      const Vec2 at{lead.x, lead.y}, to = lead.moving && lead.pathIdx < (int)lead.path.size() ? lead.path[(size_t)lead.pathIdx] : c->trail[0];
      const float way = std::atan2(to.y - at.y, to.x - at.x);
      pl.pos = at + Vec2{std::cos(way + 0.75f) * 10.f, std::sin(way + 0.75f) * 10.f};
      pl.yaw = facing(at - Vec2{std::cos(way), std::sin(way)} * 2.f);
      pl.pitch = std::atan2(w.surfaceAt(at.x, at.y) + 0.8f - w.surfaceAt(pl.pos.x, pl.pos.y) - 1.7f, 10.f), pl.thirdPerson = false;
    }
    if (c) pl.settlement = c->town;
    if (!found) toast(what == "mint" ? "No town has a mint yet." : "Nobody is out for gold at the moment.", 1);
  } else if (what == "vault") {
    // before the vault with the most gold; the first bars come after some three weeks (--days 25)
    found = false;
    auto richest = [&] {
      int t = -1;
      for (int i = 0; i < (int)w.settlements.size(); ++i)
        if (sim_.townHall(i) >= 0 && (t < 0 || sim_.planning.banks[(size_t)i].bars > sim_.planning.banks[(size_t)t].bars)) t = i;
      return t;
    };
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      if (opt_.hour < 0) sim_.setHour(10);
    }
    if (const int t = richest(); t >= 0) {
      const Building& b = w.buildings[(size_t)sim_.townHall(t)];
      for (const Furniture& f : b.furniture) {
        if (f.type != FU_vault) continue;
        const VaultFrame q = vaultFrame(f, b.rooms[f.room]);
        const Vec2 mid = b.toWorld(f.u, f.v);
        for (float d = q.deep + 1.7f; d > q.deep + 0.5f && !found; d -= 0.2f)
          for (float a : {0.f, 0.4f, -0.4f, 0.8f, -0.8f}) {
            const Vec2 l = q.at(a, d), p = b.toWorld(l.x, l.y);
            if (const Room& r = b.rooms[f.room]; l.x < r.u0 + 0.3f || l.x > r.u1 - 0.3f || l.y < r.v0 + 0.3f || l.y > r.v1 - 0.3f || w.blocked(p.x, p.y, 0.3f, true, 0)) continue;
            pl.pos = p, found = true;
            break;
          }
        pl.y = b.floorY, pl.settlement = t, pl.thirdPerson = false, pl.yaw = facing(mid), pl.pitch = -0.32f, inside = true;
      }
    }
    if (!found) toast("There is no vault to be found.", 1);
  } else if (what == "ship") {
    // the spice ship from the shore beside the dock; with a jump in time, on the day of her next visit
    const Harbour& hb = sim_.harbour;
    if (skipTime) {
      for (int d = 0; d < 24 && (d == 0 || sim_.roughSea(sim_.day())); ++d) sim_.skipToDay((std::max(hb.dueDay, sim_.day() + (d > 0)) + Sim::kFirstDay) % Sim::kDaysPerYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 5) * 60));
    }
    const Harbour::Place at = hb.where((float)sim_.minute());
    found = at.here && hb.town >= 0;
    if (found) {
      const Settlement& s = w.settlements[(size_t)hb.town];
      pl.pos = s.port;  // on the shore to one side of the dock
      if (hb.dock >= 0)
        for (int k = 0; k < 40; ++k) {  // as near the water as one can stand dry
          const Vec2 q = w.buildings[(size_t)hb.dock].toWorld(14.f, 40.f - (float)k);
          if (w.buildingAt(q.x, q.y, 3.f) >= 0 || w.heightAt(q.x, q.y) < 0.2f) continue;
          pl.pos = q;
          break;
        }
      pl.yaw = facing(at.pos), pl.pitch = 0.05f;
      pl.settlement = hb.town;
    }
  } else if (what.rfind("signpost", 0) == 0) {
    // before the nearest signpost; signpost:2 before the next one, and so on
    std::vector<const Signpost*> posts;
    for (const Signpost& p : w.signposts) posts.push_back(&p);
    std::sort(posts.begin(), posts.end(), [&](const Signpost* a, const Signpost* b) { return dist2(a->pos, home) < dist2(b->pos, home); });
    const size_t n = what.size() > 9 ? (size_t)std::max(0, std::atoi(what.c_str() + 9) - 1) : 0;
    found = !posts.empty();
    if (found) {  // where most of its arms are seen from the side
      const Signpost& p = *posts[std::min(n, posts.size() - 1)];
      float best = -1.f;
      for (int k = 0; k < 24; ++k) {
        const float a = (float)k * PI / 12.f;
        const Vec2 out{std::cos(a), std::sin(a)}, q = p.pos + out * 3.6f;
        float worth = 0;
        for (const SignArm& arm : p.arms) worth += std::fabs(arm.dir.x * out.y - arm.dir.y * out.x);
        if (worth > best && !w.blocked(q.x, q.y, 0.5f)) best = worth, pl.pos = q;
      }
      pl.yaw = facing(p.pos), pl.pitch = 0.18f, pl.thirdPerson = false;
    }
  } else if (what.rfind("site", 0) == 0) {
    // before the board of a building site; site:guild before one that a guild has asked for
    float best = 1e30f;
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 5) * 60));
    }
    for (const Planning::Works& k : sim_.planning.works) {
      if (k.stage != Planning::Building_ || (what == "site:guild" && k.guild < 0)) continue;
      const Building& b = w.buildings[(size_t)k.building];
      const Vec2 board = signposts::boardOf(w, b);
      if (dist2(board, home) >= best) continue;
      best = dist2(board, home);
      pl.pos = board + Vec2{std::cos(b.rot), std::sin(b.rot)} * 2.6f, pl.yaw = facing(board), pl.pitch = -0.08f;
      pl.thirdPerson = false, pl.settlement = b.settlement;
    }
    found = best < 1e30f;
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
    found = best < 1e30f;
    if (found) pl.thirdPerson = false;
    else toast("Nobody hangs out a sign of " + of + " on this island.", 1);
  } else if (what.rfind("show", 0) == 0) {
    // the biggest crowd round a performer; show:lute, show:pipe, show:drum, show:juggle or show:story for one of a kind
    static const char* const kKinds[PF_COUNT] = {"", "lute", "pipe", "drum", "juggle", "story"};
    const std::string kind = what.size() > 5 ? what.substr(5) : "";
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(12);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 17) - 12) * 60));
    }
    const Show* pick = nullptr;
    for (int wait = 0; wait < (skipTime ? 90 : 1) && (!pick || pick->listeners() < 8); ++wait) {
      if (wait) sim_.advance(1);
      pick = nullptr;
      for (const Show& s : sim_.shows.now)
        if (s.building < 0 && s.playing(sim_.minute()) && s.until - sim_.minute() > 12 && (kind.empty() || kind == kKinds[s.act]) && (!pick || s.listeners() > pick->listeners())) pick = &s;
    }
    found = pick != nullptr;
    if (found) {  // from beside the crowd
      for (const float turn : {1.75f, -1.75f, 2.1f, -2.1f, 1.4f, -1.4f, 2.6f}) {
        pl.pos = {pick->at.x + std::cos(pick->yaw + turn) * 4.2f, pick->at.y + std::sin(pick->yaw + turn) * 4.2f};
        if (!w.blocked(pl.pos.x, pl.pos.y, 0.6f)) break;
      }
      pl.settlement = pick->town, pl.thirdPerson = false;
      pl.yaw = facing(pick->at + Vec2{std::cos(pick->yaw), std::sin(pick->yaw)}), pl.pitch = -0.08f;
    }
  } else if (what == "cattle" || what == "sheep" || what == "goats" || what == "horses" || what == "stables" || what == "horsecart" || what == "drover" || what == "plough") {
    // beside the nearest big herd, or beasts on their way to the butcher
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 11) - 5) * 60));
    }
    auto beside = [&](Vec2 at, float away) {
      float best = 1e9f;
      for (int k = 0; k < 24; ++k) {
        const float a = (float)k * PI / 12.f;
        const Vec2 p{at.x + std::cos(a) * away, at.y + std::sin(a) * away};
        const float worth = std::fabs(w.heightAt(p.x, p.y) - w.heightAt(at.x, at.y) - 1.f) + (w.buildingAt(p.x, p.y, 3.f) >= 0 ? 100.f : 0.f) + (w.clearLine(p, at) ? 0.f : 10.f);
        if (worth < best) best = worth, pl.pos = p;
      }
      pl.yaw = facing(at), pl.pitch = -0.08f, pl.thirdPerson = false;
      found = true;
    };
    if (what == "drover") {
      size_t most = 0;
      for (int wait = 0; wait < (skipTime ? 300 : 1) && !most; ++wait) {
        if (wait) sim_.advance(1);
        const size_t least = skipTime && wait < 150 ? 3 : 1;
        for (const Drive& d : sim_.livestock.drives) {
          const Agent& a = sim_.agents[(size_t)d.driver];
          const Building& from = w.buildings[(size_t)d.from];
          if (d.picked && a.moving && d.beasts.size() >= least && d.beasts.size() > most && dist2({a.x, a.y}, {from.x, from.y}) > 40.f * 40.f) most = d.beasts.size(), beside({a.x, a.y}, 7.f);
        }
      }
    } else if (what == "stables") {  // before the stables with the most horses at its rails
      found = false;
      std::map<int, int> at;
      for (const Horse& h : sim_.stables.all)
        if (Vec2 p; w.buildings[(size_t)std::max(0, h.at)].structureId.rfind("carters", 0) == 0 && sim_.stables.standsAt(sim_, h, &p, nullptr)) ++at[h.at];
      int best = -1;
      for (auto& [b, n] : at)
        if (best < 0 || n > at[best]) best = b;
      Vec2 mid;
      int n = 0;
      for (const Horse& h : sim_.stables.all)
        if (Vec2 p; h.at == best && best >= 0 && h.slot < 4 && sim_.stables.standsAt(sim_, h, &p, nullptr)) mid = mid + p, ++n;
      if (n) beside(mid * (1.f / (float)n), 7.f);
    } else if (what == "plough") {  // the team nearest to home, from the side
      found = false;
      float near = 1e30f;
      for (const Farm& f : sim_.farmland.farms) {
        if (f.ploughman < 0 || !sim_.ploughing(sim_.agents[(size_t)f.ploughman])) continue;
        const Agent& a = sim_.agents[(size_t)f.ploughman];
        const float yaw = sim_.rowYaw(a), d = dist({a.x, a.y}, home);
        if (d < near) near = d, beside(Vec2{a.x, a.y} + Vec2{std::cos(yaw), std::sin(yaw)} * 2.5f, 7.f);
      }
    } else if (what == "horsecart") {  // a carter on the way through the town
      found = false;
      for (int wait = 0; wait < (skipTime ? 120 : 1) && !found; ++wait) {
        if (wait) sim_.advance(1);
        for (const Agent& a : sim_.agents) {
          const Horse* h = a.alive && a.horse && (a.moving || wait > 60) ? sim_.stables.of(a) : nullptr;
          if (h && sim_.jobs.occ(a.occ).tool == sim_.econ.carts && sim_.stables.with(sim_, *h) >= 0 && w.buildingAt(a.x, a.y, 1.f) < 0) {
            beside({a.x, a.y}, 7.f);
            const Vec2 was{a.x, a.y};
            if (skipTime) sim_.advance(1);
            if (const float d = dist(was, {a.x, a.y}); d > 1.f) {  // abreast of the cart
              const Vec2 on = (Vec2{a.x, a.y} - was) * (1.f / d), p = Vec2{a.x, a.y} + Vec2{-on.y, on.x} * 6.5f;
              if (!w.blocked(p.x, p.y, 0.6f)) pl.pos = p, pl.yaw = facing(Vec2{a.x, a.y} - on * 2.f);
            }
            break;
          }
        }
      }
    } else {
      const uint8_t kind = what == "cattle" ? SK_cattle : (what == "sheep" ? SK_sheep : what == "horses" ? SK_horses : SK_goats);
      float best = 1e30f;
      for (const Herd& h : sim_.livestock.herds) {
        bool yard = false;
        const Vec2 at = sim_.placeOfHerd(h, &yard);
        const float d = dist(at, home) / (float)std::max<size_t>(1, h.beasts.size()) + (dist(at, home) < 60.f ? 1e6f : 0.f);
        if (h.kind == kind && !h.beasts.empty() && d < best) best = d, beside(at, wild::Herds::spreadOf(h, yard) * 0.8f + 1.f);
      }
    }
  } else if (what == "shop") {
    // at the counter of the adventurers' shop, with somebody buying
    const int hall = sim_.outfitters.shop.building;
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 8) - 5) * 60));
    }
    auto customer = [&] { return std::any_of(sim_.outfitters.visits.begin(), sim_.outfitters.visits.end(), [](const Outfitters::Visit& v) { return v.until > 0; }); };
    for (int wait = 0; wait < (skipTime ? 300 : 0) && !customer(); ++wait) sim_.advance(1);
    found = hall >= 0;
    if (found) {
      const Building& b = w.buildings[(size_t)hall];
      const Agent* k = sim_.outfitters.open(sim_) ? &sim_.agents[(size_t)sim_.outfitters.shop.keeper] : nullptr;
      const Room& r = b.rooms[k && k->room >= 0 && k->room < (int)b.rooms.size() ? (size_t)k->room : 0];
      const Vec2 at = k ? Vec2{k->x, k->y} : b.toWorld((r.u0 + r.u1) * 0.5f, (r.v0 + r.v1) * 0.5f);
      Vec2 tables{0, 0};
      int n = 0;
      for (const Furniture& f : b.furniture)
        if (f.type == FU_table && f.room < b.rooms.size() && &b.rooms[f.room] == &r) tables = tables + b.toWorld(f.u, f.v), ++n;
      tables = n ? tables * (1.f / (float)n) : at;
      auto facingFrom = [](Vec2 from, Vec2 to) { return std::atan2(to.y - from.y, to.x - from.x); };
      float best = 1e9f;
      for (float u = r.u0 + 0.5f; u < r.u1; u += 0.5f)
        for (float v = r.v0 + 0.5f; v < r.v1; v += 0.5f)
          if (const Vec2 q = b.toWorld(u, v); !w.onStairs(q.x, q.y) && !w.blocked(q.x, q.y, 0.35f, true, r.floor) && w.clearLine(q, at)) {
            const float turn = std::remainder(facingFrom(q, at) - facingFrom(q, tables), 2.f * PI), worth = 2.f * std::fabs(turn) + 0.5f * std::fabs(dist(q, tables) - 3.f) + 3.f * std::max(0.f, 3.f - dist(q, at));  // the keeper beyond the wares
            if (worth < best) best = worth, pl.pos = q;
          }
      pl.y = floorLevel(b, r.floor), inside = true;
      pl.yaw = facing({(at.x + tables.x) * 0.5f, (at.y + tables.y) * 0.5f}), pl.pitch = -0.2f, pl.thirdPerson = false;
      pl.settlement = b.settlement;
    }
  } else if (what == "guard" || what == "rustlers") {
    // a sellsword by a herd at night, or rustlers with beasts that are not theirs
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.advance(((44 - sim_.hour()) % 24) * 60);  // at eight in the evening they set out
    }
    found = false;
    for (int wait = 0; wait < (skipTime ? 4 * Sim::kMinutesPerDay : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      Vec2 at;
      if (what == "guard") {
        for (const Rustlers::Guard& g : sim_.rustlers.guards)
          if (g.there && !found && !sim_.agents[(size_t)g.who.agent].moving) at = {sim_.agents[(size_t)g.who.agent].x, sim_.agents[(size_t)g.who.agent].y}, found = true;
      } else {
        for (const Rustlers::Raid& r : sim_.rustlers.raids)
          if (r.stage == Rustlers::Raid::Gathering && !found) at = r.at, found = true;
      }
      if (!found) continue;
      float best = 1e9f;
      for (int k = 0; k < 24; ++k) {
        const float a = (float)k * PI / 12.f;
        const Vec2 p{at.x + std::cos(a) * 6.f, at.y + std::sin(a) * 6.f};
        const float worth = std::fabs(w.heightAt(p.x, p.y) - w.heightAt(at.x, at.y) - 0.5f) + (w.blocked(p.x, p.y, 0.6f) ? 100.f : 0.f) + (w.clearLine(p, at) ? 0.f : 10.f);
        if (worth < best) best = worth, pl.pos = p;
      }
      pl.yaw = facing(at), pl.pitch = -0.08f, pl.thirdPerson = false;
    }
  } else if (what == "milking" || what == "milkman") {
    // a dairymaid beside a cow or a goat, or a milkman at a door on his round
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.advance(((29 - sim_.hour()) % 24) * 60);  // at five in the morning they set out
    }
    found = false;
    const bool milks = what == "milking";
    for (int wait = 0; wait < (skipTime ? 600 : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      if (skipTime && milks && sim_.hour() < 7) continue;  // by daylight
      for (const Agent& a : sim_.agents) {
        if (found || a.moving || a.room >= 0 || !(milks ? sim_.dairy.milkingNow((int)a.id) : sim_.dairy.atDoor((int)a.id))) continue;
        if (milks)
          if (const Dairy::Milking* k = sim_.dairy.milkingOf((int)a.id); k->until - sim_.minute() < 20) continue;
        for (float side : {-1.9f, 1.9f, 0.9f, -0.9f}) {
          const float dir = a.yaw + (milks ? side : 3.14159f + side * 0.6f);
          const Vec2 p{a.x + std::cos(dir) * (milks ? 4.f : 4.5f), a.y + std::sin(dir) * (milks ? 4.f : 4.5f)};
          if (w.blocked(p.x, p.y, 0.5f) || !w.clearLine(p, {a.x, a.y})) continue;
          pl.pos = p, pl.settlement = a.settlement, pl.thirdPerson = false;
          pl.yaw = facing({a.x, a.y}), pl.pitch = -0.12f;
          found = true;
          break;
        }
      }
    }
  } else if (what == "archer" || what == "soldier" || what == "soldier:bare") {
    // in the drill yard, or wherever they serve out of doors; bare: one whose armour is worn out
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(opt_.hour >= 0 ? opt_.hour : 11);
    }
    found = false;
    const int trade = sim_.jobs.occIndex(what == "archer" ? "archer" : "soldier");
    for (int wait = 0; wait < (skipTime ? 90 : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      for (const Agent& a : sim_.agents) {
        const Task* t = a.alive && (int)a.occ == trade && !found ? sim_.taskOf(a) : nullptr;
        if (!t || t->tool != sim_.econ.def(sim_.jobs.occ(trade).tool).id || a.activity != ACT_work || a.loc != LOC_work || a.moving || sim_.arms.dressed(sim_, a) == (what == "soldier:bare")) continue;
        const Player was = pl;
        pl.pos = {a.x, a.y}, pl.settlement = a.settlement;
        crowd_.reset(sim_);
        const Body* body = crowd_.bodyOf((int)a.id);
        pl.pos = was.pos, pl.settlement = was.settlement;
        if (!body || body->walking) continue;
        const Vec2 at = body->pos;
        for (const float side : {0.7f, -0.7f, 1.2f, -1.2f}) {
          const Vec2 p{at.x + std::cos(body->yaw + side) * 3.4f, at.y + std::sin(body->yaw + side) * 3.4f};
          if (found || w.blocked(p.x, p.y, 0.5f) || !w.clearLine(p, at)) continue;
          pl.pos = p, pl.settlement = a.settlement, pl.thirdPerson = false;
          pl.yaw = facing(at), pl.pitch = -0.10f;
          found = true;
        }
      }
    }
  } else if (what == "drinker") {
    // an alcoholic with the flask at work, out of doors and by daylight
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.advance(Sim::kMinutesPerDay);  // the flasks have to be filled first
      sim_.setHour(opt_.hour >= 0 ? opt_.hour : 10);
    }
    found = false;
    for (int wait = 0; wait < (skipTime ? 300 : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      for (const Agent& a : sim_.agents) {
        if (found || !a.alive || !a.nips || a.drink < 0 || a.drinkUntil - sim_.minute() < 5 || a.moving || a.room >= 0 || w.blocked(a.x, a.y, 0.1f)) continue;
        const Player was = pl;  // people stand a little beside where the simulation has them, so look at the body
        pl.pos = {a.x, a.y}, pl.settlement = a.settlement;
        crowd_.reset(sim_);
        const Body* body = crowd_.bodyOf((int)a.id);
        pl.pos = was.pos, pl.settlement = was.settlement;
        if (!body || body->building >= 0 || w.buildingAt(body->pos.x, body->pos.y, 1.5f) >= 0) continue;
        const Vec2 at = body->pos;
        for (const float side : {0.5f, -0.5f, 0.9f, -0.9f}) {  // from the front
          const Vec2 p{at.x + std::cos(body->yaw + side) * 2.6f, at.y + std::sin(body->yaw + side) * 2.6f};
          if (found || w.blocked(p.x, p.y, 0.6f) || !w.clearLine(p, at)) continue;
          pl.pos = p, pl.settlement = a.settlement, pl.thirdPerson = false;
          pl.yaw = facing(at), pl.pitch = -0.10f;
          found = true;
        }
      }
    }
  } else if (what == "debt" || what == "belongings" || what == "beggar" || what == "forager" || what == "quarrel" || what == "shopper" || what == "fetching") {
    // a collector talking to a debtor out of doors, one on the way back with a sack, a beggar on the square, somebody poor picking wild food, or two people falling out
    if (skipTime && opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    if (what == "quarrel") {
      if (skipTime) sim_.setHour(opt_.hour >= 0 ? opt_.hour : 9);
    } else if (what == "shopper" || what == "fetching") {
      if (skipTime) sim_.setHour(6), sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 6) * 60));
    } else if (skipTime && opt_.days <= 0) {
      sim_.advance((what == "belongings" ? 14 : 7) * Sim::kMinutesPerDay);  // by then the first payments have been missed, or the second visits are made
    }
    const Agent* at = nullptr;
    // a place on open ground with somebody in full view
    auto view = [&](const Agent& a) {
      if (w.blocked(a.x, a.y, 0.1f)) return false;
      for (int k = 0; k < 12; ++k) {
        const float turn = a.yaw + 0.5f + (float)k * PI / 6.f;
        const Vec2 from{a.x + std::cos(turn) * 4.f, a.y + std::sin(turn) * 4.f};
        if (w.blocked(from.x, from.y, 0.6f) || !w.clearLine(from, {a.x, a.y})) continue;
        pl.pos = from, pl.settlement = a.settlement, pl.thirdPerson = false;
        pl.yaw = facing({a.x, a.y}), pl.pitch = -0.10f;
        return true;
      }
      return false;
    };
    for (int wait = 0; wait < (!skipTime ? 1 : (what == "shopper" || what == "fetching" ? 180 : 12 * Sim::kMinutesPerDay)) && !at; ++wait) {
      if (wait) sim_.advance(1);
      if (what == "quarrel") {
        for (const Grudges::Quarrel& q : sim_.grudges.quarrels) {
          const int i = sim_.families.person(q.a).agent, j = sim_.families.person(q.b).agent;
          if (at || i < 0 || j < 0 || q.until - sim_.minute() < 5 || sim_.hour() < 8 || sim_.hour() >= 18) continue;
          const Agent &a = sim_.agents[(size_t)i], &b = sim_.agents[(size_t)j];
          if (a.room >= 0 || b.room >= 0 || a.chatWith != b.id || b.chatWith != a.id || a.chatUntil <= sim_.minute() + 2 || w.blocked(b.x, b.y, 0.1f)) continue;
          const auto close = std::count_if(sim_.agents.begin(), sim_.agents.end(), [&](const Agent& o) { return o.alive && o.room < 0 && dist2({o.x, o.y}, {a.x, a.y}) < 36.f; });
          if (close > 5) continue;
          const Player was = pl;  // people stand a little beside where the simulation has them, so look at the bodies
          pl.pos = {a.x, a.y}, pl.settlement = a.settlement;
          crowd_.reset(sim_);
          const Body *p = crowd_.bodyOf(i), *o = crowd_.bodyOf(j);
          pl.pos = was.pos, pl.settlement = was.settlement;
          if (!p || !o || p->building >= 0 || o->building >= 0 || dist2(p->pos, o->pos) > 16.f) continue;
          const Vec2 mid{(p->pos.x + o->pos.x) * 0.5f, (p->pos.y + o->pos.y) * 0.5f};
          const float along = std::atan2(o->pos.y - p->pos.y, o->pos.x - p->pos.x);
          for (const float side : {PI * 0.5f, -PI * 0.5f}) {  // from the side, with no stall in the way
            const Vec2 from{mid.x + 3.6f * std::cos(along + side), mid.y + 3.6f * std::sin(along + side)};
            if (at || w.blocked(from.x, from.y, 0.6f) || w.buildingAt(from.x, from.y, 2.5f) >= 0 || w.buildingAt(mid.x, mid.y, 1.5f) >= 0 || !w.clearLine(from, mid)) continue;
            pl.pos = from, pl.settlement = a.settlement, pl.thirdPerson = false;
            pl.yaw = facing(mid), pl.pitch = -0.10f;
            at = &a;
          }
        }
      } else if (what == "shopper" || what == "fetching") {  // home from the market, or back to the workshop, with something in the hands
        std::vector<std::pair<float, const Agent*>> some;  // the dearest first
        for (const Agent& a : sim_.agents) {
          const Order* o = what == "fetching" ? sim_.orderFetchedBy(a) : nullptr;
          const int res = what == "shopper" ? (a.fetching ? -1 : a.bought) : (o && o->picked && loadOf(sim_.econ.def(o->res).id) == Load::Thing ? o->res : -1);
          if (res >= 0 && a.alive && a.moving && a.room < 0 && !sim_.jobs.occ(a.occ).begs && a.settlement == pl.settlement && dist2({a.x, a.y}, w.settlements[a.settlement].plaza) < 200.f * 200.f) some.push_back({-sim_.econ.def(res).price, &a});
        }
        std::sort(some.begin(), some.end());
        const Player was = pl;
        for (size_t k = 0; k < some.size() && k < 5 && !at; ++k) {
          const Agent& a = *some[k].second;
          pl.pos = {a.x, a.y};
          crowd_.reset(sim_);
          const Body* seen = crowd_.bodyOf((int)a.id);  // people may be seen a little beside where the simulation has them
          if (!seen || seen->building >= 0) continue;
          const Vec2 ahead{seen->pos.x + std::cos(seen->yaw + 0.2f) * 5.f, seen->pos.y + std::sin(seen->yaw + 0.2f) * 5.f};  // they come this way
          if (w.blocked(ahead.x, ahead.y, 0.6f)) continue;
          pl.pos = ahead, pl.thirdPerson = false;
          crowd_.reset(sim_);
          seen = crowd_.bodyOf((int)a.id);
          if (!seen || seen->building >= 0 || dist(seen->pos, pl.pos) > 6.f || dist(seen->pos, pl.pos) < 3.f || !w.clearLine(pl.pos, seen->pos)) continue;
          pl.yaw = facing(seen->pos), pl.pitch = -0.2f, at = &a;
        }
        if (!at) pl = was;
      } else if (what == "forager") {
        for (const Foraging::Trip& t : sim_.foraging.trips)
          if (!at && t.until - sim_.minute() > 20 && view(sim_.agents[(size_t)t.who])) at = &sim_.agents[(size_t)t.who];
      } else if (what == "beggar") {
        for (const Agent& a : sim_.agents)
          if (!at && a.alive && sim_.jobs.occ(a.occ).begs && a.loc == LOC_work && !a.moving && a.room < 0 && sim_.hour() < 18 && view(a)) at = &a;
      } else {
        for (const Debts::Round& r : sim_.debts.rounds) {
          const Agent& c = sim_.agents[(size_t)r.collector];
          if (at || (what == "debt" ? r.stage != Debts::Round::Talk || c.room >= 0 || r.until - sim_.minute() <= 12 : r.stage != Debts::Round::Carry || r.goods.empty() || !c.moving || c.pathIdx <= 0)) continue;
          const int who = what == "debt" ? sim_.families.person(r.debtor).agent : -1;
          if (who >= 0 && w.blocked(sim_.agents[(size_t)who].x, sim_.agents[(size_t)who].y, 0.1f)) continue;
          if (view(c)) at = &c;
        }
      }
    }
    found = at != nullptr;
  } else if (what == "signing" || what == "wedding" || what == "birth" || what == "notary") {
    // somebody at the desk of an official or a priest, seen from across the room
    if (skipTime && opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    if (skipTime && opt_.days <= 0) sim_.advance(2 * Sim::kMinutesPerDay);
    found = false;
    for (int wait = 0; wait < (skipTime ? 3 * Sim::kMinutesPerDay : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      for (const Contracts::Visit& v : sim_.contracts.visits) {
        if (found || v.stage != Contracts::Visit::Writing || v.until - sim_.minute() < (v.seal ? 5 : 8) || v.seal != (what == "notary") || (!v.seal && v.kind != (what == "wedding" ? Contracts::Marriage : what == "birth" ? Contracts::Birth : Contracts::Loan))) continue;
        const Agent &a = sim_.agents[(size_t)v.writer], &o = sim_.agents[(size_t)sim_.families.person(v.coming.empty() ? v.a : v.coming[0]).agent];
        if (a.room < 0 || a.room != o.room || a.locBuilding != o.locBuilding) continue;
        const Building& b = w.buildings[(size_t)a.locBuilding];
        const int floor = b.rooms[(size_t)a.room].floor;
        const Vec2 mid{(a.x + o.x) * 0.5f, (a.y + o.y) * 0.5f};
        float best = 0;
        for (uint32_t k = 0; k < 40; ++k) {
          const Vec2 p = w.roomSpot(b, a.room, 900u + k);
          const float d = dist(p, mid);
          if (d > best && d < 5.f && !w.blocked(p.x, p.y, 0.3f, true, floor)) best = d, pl.pos = p;
        }
        if (best < 2.f) continue;
        found = true;
        pl.y = floorLevel(b, floor), pl.settlement = a.settlement, pl.thirdPerson = false;
        pl.yaw = facing(mid), pl.pitch = -0.12f, inside = true;
      }
    }
  } else if (what == "gathering" || what == "neighbours") {
    // a village that has come together to hear its elders, or neighbours at work on a house
    const VillageRules& r = sim_.apprentices.rules;
    const bool builds = what == "neighbours";
    if (skipTime) sim_.setHour(builds ? r.helpFrom : r.hour), sim_.advance(1);
    Vec2 at, from;
    found = false;
    float best = 1e30f;
    for (int wait = 0; wait < (skipTime ? 9 * Sim::kMinutesPerDay : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      if (!builds) {
        for (const Elders::Council& c : sim_.elders.councils)
          for (const Elders::Meeting& m : c.now)
            if (sim_.minute() >= m.from + 5 && dist2(m.at, home) < best)
              best = dist2(m.at, home), at = m.at, from = m.at + Vec2{std::cos(m.yaw + 0.3f), std::sin(m.yaw + 0.3f)} * 9.5f, pl.settlement = w.villages[(size_t)(&c - sim_.elders.councils.data())].town, found = true;
        continue;
      }
      for (const Planning::Works& k : sim_.planning.works) {
        int n = 0;
        for (const Elders::Helper& h : sim_.elders.helpers) n += h.building == k.building && !sim_.agents[(size_t)h.agent].moving;
        const Building* b = n >= 4 && k.stage == Planning::Building_ ? &w.buildings[(size_t)k.building] : nullptr;
        if (b && dist2({b->x, b->y}, home) < best) best = dist2({b->x, b->y}, home), at = {b->x, b->y}, from = b->toWorld(4.f, b->d * 0.5f + 8.f), pl.settlement = k.town, found = true;
      }
    }
    if (found) pl.pos = from, pl.yaw = facing(at), pl.pitch = -0.1f, pl.thirdPerson = false;
  } else if (what == "apprentice") {
    // beside one who learns a trade, at work in the master's house
    if (skipTime) sim_.setHour(9), sim_.advance(1);
    found = false;
    for (int wait = 0; wait < (skipTime ? 9 * Sim::kMinutesPerDay : 1) && !found; ++wait) {
      if (wait) sim_.advance(1);
      for (const Apprentices::Training& t : sim_.apprentices.all) {
        const Agent &a = sim_.agents[(size_t)t.agent], &m = sim_.agents[(size_t)std::max(0, sim_.families.person(t.master).agent)];
        if (found || t.stage != Apprentices::Training::Learning || a.moving || a.room < 0 || a.locBuilding < 0 || sim_.floorOf(a) || sim_.hour() < 8 || sim_.hour() > 15 || m.locBuilding != a.locBuilding || m.room != a.room) continue;
        const Building& b = w.buildings[(size_t)a.locBuilding];
        const Room& r = b.rooms[(size_t)a.room];
        Vec2 to;
        float far = 0;
        for (const Vec2 l : {Vec2{r.u0 + 0.6f, r.v0 + 0.6f}, Vec2{r.u1 - 0.6f, r.v0 + 0.6f}, Vec2{r.u0 + 0.6f, r.v1 - 0.6f}, Vec2{r.u1 - 0.6f, r.v1 - 0.6f}})
          if (const float d = dist(b.toWorld(l.x, l.y), {a.x, a.y}); d > far) far = d, to = b.toWorld(l.x, l.y);
        pl.pos = to, pl.yaw = facing({a.x, a.y}), pl.pitch = -0.12f, pl.y = b.floorY, pl.thirdPerson = false, pl.settlement = b.settlement, found = inside = true;
      }
    }
  } else if (what.rfind("papers", 0) == 0) {
    // reading what lies in the bank's chest in the town hall; papers:home a home, papers:temple the temple
    if (skipTime) sim_.advance(std::max(1, opt_.days > 0 ? 1 : 12 * Sim::kMinutesPerDay));
    int b = sim_.townHall(pl.settlement);
    if (what == "papers:temple")
      if (const Building* t = w.findPublic(pl.settlement, "temple")) b = t->id;
    if (what == "papers:court" || what == "papers:deaths" || what == "papers:notary") {
      if (const Building* t = w.findPublic(pl.settlement, "courthouse")) b = t->id;
      if (what == "papers:notary")
        for (auto& [id, c] : sim_.contracts.all())
          if (c.notary && c.kind == Contracts::Marriage && c.town == pl.settlement && c.papers[0].where == Contracts::Paper::Kept) b = c.papers[0].building;
    }
    if (what == "papers:sales" || what == "papers:guild") {
      size_t most = 0;
      for (const Building& at : w.buildings)
        if (const Sales::Book* k = what == "papers:guild" ? sim_.sales.ofGuild(at.id) : sim_.sales.of(at.id); k && at.settlement == pl.settlement && at.kind != BK_stall && k->lines.size() > most) most = k->lines.size(), b = at.id;
    }
    const uint8_t deed = what == "papers:lease" ? Contracts::Lease : what == "papers:title" ? Contracts::Title : what == "papers:indenture" ? Contracts::Indenture : Contracts::KIND_COUNT;
    if (deed != Contracts::KIND_COUNT)
      for (const Building& at : w.buildings)
        if (at.kind == BK_home && (deed != Contracts::Lease || at.settlement == pl.settlement) && !at.rooms.empty())
          for (const Contracts::Lying& l : sim_.contracts.lyingIn(at.id))
            if (sim_.contracts.find(l.contract)->kind == deed && !sim_.contracts.find(l.contract)->over() && sim_.contracts.find(l.contract)->made >= 0) b = at.id;
    if (what == "papers:home")
      for (const Debts::Debt& d : sim_.debts.debts)
        if (sim_.contracts.of(Contracts::Marriage, d.who)) b = sim_.families.person(d.who).home;
    found = b >= 0;
    if (found) {
      const Building& at = w.buildings[(size_t)b];
      pl.pos = at.toWorld(0, at.d * 0.5f - 1.2f), pl.yaw = at.rot + PI, pl.y = at.floorY, inside = true;
      openPapers(b);
      if (opt_.shot.empty()) closeModal();
      if (what == "papers:deaths") paperTab_ = Contracts::Death;
      if (what == "papers:sales" || what == "papers:guild") salesBook_ = what == "papers:guild" ? 2 : 1;
      for (const Contracts::Lying& l : sim_.contracts.lyingIn(b))
        if (const Contracts::Contract* c = sim_.contracts.find(l.contract); what == "papers:notary" ? c->notary != kNoPerson : deed != Contracts::KIND_COUNT ? c->kind == deed : c->kind == Contracts::Warrant || (!paper_ && c->kind == Contracts::Loan)) paper_ = c->id;
    }
  } else if (what == "tavern") {
    // in a full taproom, with a tray of drinks on its way between the tables
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(12);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 20) - 12) * 60 + 25));
    }
    const Agent* tray = nullptr;
    int most = 0;
    for (const Agent& s : sim_.agents) {
      const Taverns::House* h = s.alive && s.tray > 0 && s.loc == LOC_work ? sim_.taverns.houseOf(s) : nullptr;
      if (!h) continue;
      int n = 0;
      for (const Agent& a : sim_.agents)
        if (a.alive && a.loc == LOC_tavern && !a.moving && a.locBuilding == h->building) n += 1 + 2 * (a.drink >= 0 && dist2({a.x, a.y}, {s.x, s.y}) < 16.f);
      if (n > most) most = n, tray = &s;
    }
    found = tray != nullptr;
    if (found) {
      const Building& b = w.buildings[(size_t)sim_.taverns.houseOf(*tray)->building];
      const Room& r = b.rooms[0];
      const Vec2 at{tray->x, tray->y};
      float best = -1e9f;
      for (float u = r.u0 + 0.5f; u < r.u1; u += 0.5f)
        for (float v = r.v0 + 0.5f; v < r.v1; v += 0.5f) {
          const Vec2 q = b.toWorld(u, v);
          if (w.onStairs(q.x, q.y) || w.blocked(q.x, q.y, 0.3f, true, 0)) continue;
          const Vec2 mid = b.toWorld((r.u0 + r.u1) * 0.5f, (r.v0 + r.v1) * 0.5f), in = mid - q, to = at - q;
          if (!w.clearLine(q, at)) continue;
          float worth = -std::fabs(dist(q, at) - 2.6f) + 2.f * (in.x * to.x + in.y * to.y) / std::max(0.1f, dist(mid, q) * dist(at, q)) - 2.f * (std::cos(tray->yaw) * to.x + std::sin(tray->yaw) * to.y) / std::max(0.1f, dist(at, q));
          for (const Agent& a : sim_.agents)
            if (a.alive && a.room == 0 && !a.moving && a.locBuilding == b.id && dist2({a.x, a.y}, q) < 1.2f * 1.2f) worth -= 1.f;
          if (worth > best) best = worth, pl.pos = q;
        }
      pl.yaw = facing(at), pl.pitch = -0.10f, pl.thirdPerson = false;
      pl.settlement = b.settlement;
      pl.y = floorLevel(b, 0), inside = true;
    }
  } else if (what == "table" || what.rfind("table:", 0) == 0) {
    found = startAtTable(what.size() > 6 ? what.substr(6) : "", skipTime);
    pl.y = w.groundAt(pl.pos.x, pl.pos.y), pl.thirdPerson = false;
  } else if (what == "kitchen" || what == "pack" || what == "chest" || what == "stall" || what.rfind("shelf:", 0) == 0) {
    // before the shelf or an open chest of a full house, a stall on the market, or the shelf (or the desk with the book) of a place of work (shelf:bakers_workshop)
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 5) * 60));
    }
    const std::string id = what.rfind("shelf:", 0) == 0 ? what.substr(6) : "";
    std::vector<int> ids;
    for (const Building& b : w.buildings)
      if (b.settlement == pl.settlement && (what == "stall" ? b.kind == BK_stall : (id.empty() ? b.kind == BK_home : b.structureId == id))) ids.push_back(b.id);
    float best = 0;
    for (const belongings::Inside& in : belongings::lookInto(sim_, ids)) {
      const Building& b = w.buildings[(size_t)in.building];
      std::vector<int> here(b.furniture.size() + 1, 0);
      for (const belongings::Thing& t : in.things)
        if (t.there) ++here[(size_t)(t.furniture + 1)];
      if (what == "stall") {
        const float worth = (float)here[0] - 0.02f * dist({b.x, b.y}, w.settlements[(size_t)b.settlement].plaza);
        if (worth <= best) continue;
        best = worth, pl.pos = b.toWorld(0.3f, b.d * 0.5f - 0.2f), pl.yaw = facing(b.toWorld(0.f, -b.d * 0.5f)), pl.pitch = -0.28f, pl.y = w.groundAt(pl.pos.x, pl.pos.y), inside = false;
        continue;
      }
      for (size_t i = 0; i < b.furniture.size(); ++i) {
        const Furniture& f = b.furniture[i];
        if ((what == "chest" ? f.type != FU_chest : f.type != FU_shelf && (id.empty() || f.type != FU_desk)) || b.rooms[f.room].floor > 0 || (float)here[i + 1] <= best) continue;
        const Room& r = b.rooms[f.room];
        const bool alongU = f.w > f.d;
        for (int k = 0; k < 9; ++k) {
          const float side = k % 3 == 2 ? 0.f : (float)(k % 3) - 0.5f, away = what == "chest" ? 1.1f : (f.type == FU_desk ? 0.9f + 0.3f * (float)(k / 3) : 1.7f);
          const float u = alongU ? f.u + side : f.u + (f.u < (r.u0 + r.u1) * 0.5f ? away : -away), v = alongU ? f.v + (f.v < (r.v0 + r.v1) * 0.5f ? away : -away) : f.v + side;
          const Vec2 q = b.toWorld(u, v);
          if (w.onStairs(q.x, q.y) || w.blocked(q.x, q.y, 0.3f, true, r.floor)) continue;
          if (!w.clearLine(q, b.toWorld(alongU ? u : f.u + (u > f.u ? 0.5f : -0.5f), alongU ? f.v + (v > f.v ? 0.5f : -0.5f) : v))) continue;
          best = (float)here[i + 1], pl.pos = q, pl.yaw = facing(b.toWorld(f.u, f.v)), pl.pitch = what == "chest" ? -0.75f : (f.type == FU_desk ? -0.5f : -0.32f), pl.y = floorLevel(b, r.floor), inside = true;
        }
      }
    }
    found = best > 0, pl.thirdPerson = false;
    if (found && what == "pack") {  // with some of what lies there in the bag
      const int bi = w.insideOf(pl.pos.x, pl.pos.y);
      const belongings::Inside in = belongings::lookInto(sim_, {bi})[0];
      for (size_t i = 0; i < in.things.size() && pl.taken.size() < 8; i += 5)
        if (in.things[i].there) sim_.playerTake(bi, in.things[i], nullptr);
      setModal(Modal::Pack);
    }
  } else if (what == "candle" || what.rfind("candle:", 0) == 0) {
    // in a home in the evening, before a candle that is half burnt down; candle:new, stub or empty: before one of those; candle:change: somebody is putting in a new one
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 20) - 5) * 60));
    }
    const std::string state = what.size() > 7 ? what.substr(7) : "";
    found = false;
    for (int minute = 0; minute < 90 && !found; ++minute) {
      float best = -100.f;
      for (const Building& b : w.buildings) {
        if (b.kind != BK_home || b.settlement != pl.settlement || b.id >= (int)sim_.candles.houses.size()) continue;
        const std::vector<RoomLamp> lamps = lampsInside(b);
        for (const Candles::Stick& s : sim_.candles.houses[(size_t)b.id].sticks) {
          const RoomLamp& l = lamps[(size_t)s.lamp];
          const Room& r = b.rooms[(size_t)l.room];
          if (l.kind != LampKind::Candle || r.floor > 0) continue;
          const bool fits = state == "new" ? s.left > 0.93f && s.burning : state == "stub" ? s.left > 0.04f && s.left < 0.15f && s.burning : state == "empty" || state == "change" ? s.left <= 0.f : s.burning && s.left > 0.35f && s.left < 0.6f;
          if (!fits) continue;
          int people = 0;
          bool changes = false;
          for (const Agent& a : sim_.agents)
            if (a.alive && a.locBuilding == b.id && a.room == l.room) ++people, changes |= a.tendUntil > sim_.minute() + 1;
          if (state == "change" ? !changes : people == 0) continue;
          const float worth = state == "change" ? (float)people : -(float)people;  // nobody stands in the way of a look at the candle
          if (worth <= best) continue;
          const Vec2 it = b.toWorld(l.u, l.v);
          const float away = state == "change" ? 2.4f : 0.9f;
          for (int k = 0; k < 24; ++k) {
            const float turn = 0.2618f * (float)k;
            const Vec2 q{l.u + away * std::cos(turn), l.v + away * std::sin(turn)}, p = b.toWorld(q.x, q.y);
            if (q.x < r.u0 + 0.3f || q.x > r.u1 - 0.3f || q.y < r.v0 + 0.3f || q.y > r.v1 - 0.3f || w.onStairs(p.x, p.y) || w.blocked(p.x, p.y, 0.25f, true, 0)) continue;
            best = worth, found = inside = true;
            pl.pos = p, pl.y = floorLevel(b, 0), pl.yaw = facing(it), pl.pitch = std::atan2(l.y + 0.08f - 1.62f, away), pl.thirdPerson = false;
            break;
          }
        }
      }
      if (!found) sim_.advance(1);
    }
  } else if (what == "farm") {
    // beside the most people at work in the fields, once the morning has brought them there
    if (skipTime) {
      const int until = opt_.hour >= 0 ? opt_.hour : 10;
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, (until - 5) * 60));
    }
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
    // a place of work by its id ("quarry", "brewers_workshop"), with "in:" before it to stand inside;
    // "patient" is a sick person's bedside with the physician there. Where the most people are at work.
    if (skipTime) {
      if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
      sim_.setHour(5);
      sim_.advance(std::max(1, ((opt_.hour >= 0 ? opt_.hour : 10) - 5) * 60));
    }
    const bool within = what.rfind("in:", 0) == 0 || what == "patient";
    const std::string id = what.rfind("in:", 0) == 0 ? what.substr(3) : what;
    std::vector<int> busy(w.buildings.size(), 0);
    for (const Agent& a : sim_.agents)
      if (a.alive && a.loc == LOC_work && !a.moving && a.workB >= 0 && (id != "patient" || a.workAt == AT_patients)) ++busy[(size_t)a.workB];
    int pick = -1;
    for (size_t i = 0; i < w.buildings.size(); ++i)
      if ((id == "patient" ? busy[i] > 0 : w.buildings[i].structureId == id || w.buildings[i].spriteName == id) && (pick < 0 || busy[i] > busy[(size_t)pick])) pick = (int)i;
    if (id == "built") {  // what the builders finished, where there is the most room to stand back and look at it
      float most = -1.f;
      for (const Planning::Works& k : sim_.planning.works) {
        if (k.stage != Planning::Standing || k.building < 0) continue;
        const Building& b = w.buildings[(size_t)k.building];
        float room = 0.f;
        for (Vec2 q; room < 11.f; room += 1.f)
          if (q = b.toWorld(b.w * 0.3f, b.d * 0.5f + room + 1.f); w.buildingAt(q.x, q.y, 1.f) >= 0 && w.buildingAt(q.x, q.y, 1.f) != k.building) break;
        if (room >= most) most = room, pick = k.building;
      }
    }
    found = pick >= 0;
    if (found) {
      const Building& b = w.buildings[(size_t)pick];
      Vec2 look{b.x, b.y};
      if (within && !b.yard) {  // across the room they are in, from the free spot furthest from them
        float best = -1.f;
        int room = 0, floor = 0;
        for (int i = (int)b.rooms.size() - 1; i >= 0 && id != "patient"; --i)
          if (b.rooms[(size_t)i].floor == 0 && b.rooms[(size_t)i].type == RM_workroom) room = i;
        for (const Agent& a : sim_.agents)
          if (id == "patient" && a.alive && a.loc == LOC_work && !a.moving && a.workB == pick && a.workAt == AT_patients) look = {a.x, a.y}, room = std::max(0, (int)a.room);
        if (room < (int)b.rooms.size()) floor = b.rooms[(size_t)room].floor;
        const Room& r = b.rooms[(size_t)std::min(room, (int)b.rooms.size() - 1)];
        look = b.toWorld((r.u0 + r.u1) * 0.5f, (r.v0 + r.v1) * 0.5f);
        for (float u = r.u0 + 0.5f; u < r.u1; u += 0.5f)
          for (float v = r.v0 + 0.5f; v < r.v1; v += 0.5f) {
            const Vec2 q = b.toWorld(u, v);
            if (dist(q, look) > best && !w.onStairs(q.x, q.y) && !w.blocked(q.x, q.y, 0.35f, true, floor)) best = dist(q, look), pl.pos = q;
          }
        pl.y = floorLevel(b, floor);
      } else {
        for (float d = b.d * 0.5f + (b.yard ? 5.f : 11.f); d > b.d * 0.5f + 3.f; d -= 1.f) {
          pl.pos = b.toWorld(b.w * 0.3f, d);
          if (w.buildingAt(pl.pos.x, pl.pos.y, 3.f) < 0) break;
        }
      }
      pl.yaw = facing(look), pl.pitch = within ? -0.08f : 0.f;
      inside = within && !b.yard;
      if (b.settlement >= 0) pl.settlement = b.settlement;
    }
  }
  if (!found) {
    if (what == "farm") toast("Nobody is at work in the fields now. Try again in the morning.", 1);
    else if (what.rfind("show", 0) == 0) toast("Nobody is performing in the streets now. Try again in the afternoon.", 1);
    else if (what == "signing" || what == "wedding" || what == "birth" || what == "notary") toast("Nobody is at the writer's desk now. Try again in the morning.", 1);
    else if (what == "gathering") toast("No village has come together now. Try again at six in the evening.", 1);
    else if (what == "neighbours") toast("Nobody builds a house for a neighbour now. Try again in the late afternoon.", 1);
    else if (what == "apprentice") toast("No apprentice is at work now. Try again in the morning.", 1);
    else if (what == "tavern") toast("Nobody carries drinks round in the taverns now. Try again in the evening.", 1);
    else if (what == "archer" || what.rfind("soldier", 0) == 0) toast(what == "soldier:bare" ? "Every soldier at drill has armour on." : "Nobody is at drill now. Try again in the morning.", 1);
    else if (what == "drinker") toast("Nobody has a flask at their lips out of doors now. Try again in a while.", 1);
    else if (what == "drover") toast("Nobody is driving beasts to the butcher now. Try again in the morning.", 1);
    else if (what == "plough") toast("Nobody is ploughing now. Try again on a morning in winter, or in early summer.", 1);
    else if (what == "horsecart") toast("No carter is on the road now. Try again in the morning.", 1);
    else if (what == "guard") toast("Nobody guards a herd now. Try again after dark.", 1);
    else if (what == "rustlers") toast("No rustlers are about now. Try again after dark.", 1);
    else if (what == "milking") toast("Nobody is milking now. Try again early in the morning.", 1);
    else if (what == "milkman") toast("No milkman is at a door now. Try again in the morning.", 1);
    else if (what == "ship") toast(util::fmt("The spice ship is at sea. She is looked for in %d days.", std::max(1, sim_.harbour.dueDay - sim_.day())).c_str(), 1);
    else if (what == "boats") toast("No boat is out at sea now. Try again later in the day.", 1);
    else toast("There is no " + what + " on this island.", 1);
    return;
  }
  static const char* const kClockSet[] = {"hills", "plain", "mountain", "summit", "gorge", "cave", "chamber"};
  if (skipTime && (std::sscanf(what.c_str(), "%f,%f", &x, &z) == 2 || std::any_of(std::begin(kClockSet), std::end(kClockSet), [&](const char* k) { return what == k; }) || what.rfind("sign:", 0) == 0 || what.rfind("signpost", 0) == 0 || what.rfind("lookout", 0) == 0 || what.rfind("overlook", 0) == 0)) {
    if (opt_.dayOfYear >= 0) sim_.skipToDay(opt_.dayOfYear);
    sim_.setHour(opt_.hour >= 0 ? opt_.hour : 10);
  }
  arrive(inside ? pl.y : w.groundAt(pl.pos.x, pl.pos.y));
}

void App::arrive(float height) {
  Player& pl = sim_.player;
  pl.floor = 0;
  playerY_ = pl.y = std::max(0.f, sim_.world.standingAt(pl.pos.x, pl.pos.y, height + 0.1f, 0, &pl.cave));
  pl.velY = 0;
  pl.onGround = true;
  combat_.endAll(sim_, crowd_);  // whoever was fighting is left behind
  sim_.updatePlayerSettlement();
  crowd_.reset(sim_);
  showIntro_ = false;
  updateCamera();
}

void App::travelTo(Vec2 to) {
  const World& w = sim_.world;
  Player& pl = sim_.player;
  const float edge = 24.f, last = w.worldSizeMeters() - edge;
  to = {std::clamp(to.x, edge, last), std::clamp(to.y, edge, last)};
  auto dry = [&](Vec2 p) { return w.biomeAt(p.x, p.y) != B_Sea && w.surfaceAt(p.x, p.y) > 0.35f; };
  // in rings around the place, close together at first and wider further out: from the open sea it may be far to the shore
  for (float r = 0; r < 2.f * last; r += std::max(0.5f, r * 0.03f)) {
    const int n = r > 0.f ? 32 : 1;
    for (int k = 0; k < n; ++k) {
      const float a = (float)k * 2.f * PI / (float)n;
      const Vec2 p{to.x + std::cos(a) * r, to.y + std::sin(a) * r};
      if (p.x < edge || p.y < edge || p.x > last || p.y > last) continue;
      if (!dry(p) || w.blocked(p.x, p.y, 0.4f) || realm_.inTent(p, 0.4f)) continue;
      pl.pos = p;
      pl.pitch = 0;
      arrive(w.groundAt(p.x, p.y));
      if (!dry(to)) toast("That is out in the water: you are on the nearest shore.", 0);
      return;
    }
  }
}

// Beside the map: the towns and sights one can go to with a click. The clock stays as it is.
void App::drawTravelList(Rectangle r) {
  static const char* const sights[][2] = {{"plain", "Fields"}, {"hills", "Hills"}, {"mountain", "Foot of a mountain"}, {"summit", "Highest summit"}, {"gorge", "Gorge"}, {"camp", "Adventurers' camp"}, {"climb", "Climbers in the rock"},
                                          {"cave", "Cave mouth"}, {"chamber", "Inside a cave"}, {"farm", "Farmers at work"}, {"plough", "Plough and oxen"}, {"cattle", "Cattle"}, {"sheep", "Sheep"}, {"goats", "Goats"}, {"horses", "Mares and foals"}, {"stables", "Stables"}, {"horsecart", "Carter with a horse"}, {"drover", "Drovers on the road"}, {"milking", "Dairymaid at work"}, {"milkman", "Milkman on his round"}, {"boats", "Boats at sea"}, {"ship", "Spice ship"}, {"beach", "Fishing beach"}, {"weir", "Fish weir"}, {"felling", "Woodcutters in the forest"}, {"show", "Street performers"}};
  const World& w = sim_.world;
  ui::panel(r);
#ifdef TEST_GOALS_MOBILE
  const float width = (r.width - 24) / 3 - 8;  // three columns, for thumbs
  float x = r.x + 12;
#else
  const float x = r.x + 12, width = r.width - 24;
#endif
  // one row for each of the other peoples and beasts that are on the map
  static const std::pair<myth::Race, const char*> folks[] = {{myth::RC_dwarf, "Dwarf hold"}, {myth::RC_goblin, "Goblin camp"}, {myth::RC_orc, "Orc camp"},
                                                             {myth::RC_unicorn, "Unicorn glade"}, {myth::RC_treant, "Treant grove"}, {myth::RC_werewolf, "Werewolf"}, {myth::RC_vampire, "Vampire"}};
  std::vector<std::pair<int, const char*>> camps;
  for (const auto& [race, name] : folks) {
    int next = -1;  // the nearest one; from there the next nearest
    float bd = 1e9f;
    for (size_t i = 0; i < realm_.bands().size(); ++i) {
      const myth::Band& b = realm_.bands()[i];
      const float d = dist(whereIs(b), sim_.player.pos) + (dist(whereIs(b), sim_.player.pos) < 200.f ? 1e6f : 0.f);
      if (b.race == race && onMap(b) && d < bd) bd = d, next = (int)i;
    }
    if (next >= 0) camps.push_back({next, name});
  }
#ifdef TEST_GOALS_MOBILE
  const float step = 44;
#else
  const float step = std::min(32.f, (r.height - 118.f) / (float)(w.settlements.size() + !w.villages.empty() + std::size(sights) + camps.size()));
#endif
  float y = r.y + 10;
  auto heading = [&](const char* text) {
#ifdef TEST_GOALS_MOBILE
    if (y + 28.f + step > r.y + r.height - 4.f) x += width + 12, y = r.y + 10;  // not without a row under it
#endif
    ui::label(text, x, y, 18, ui::th.accent);
    y += 28;
  };
  auto row = [&](const char* text) {
#ifdef TEST_GOALS_MOBILE
    if (y + step > r.y + r.height - 4.f) x += width + 12, y = r.y + 38;
#endif
    const bool hit = ui::button({x, y, width, step - 4.f}, text);
    y += step;
    return hit;
  };
  heading("Go to a town");
  for (const Settlement& s : w.settlements)
    if (row(s.name.c_str())) modal_ = Modal::None, travelTo(s.plaza);
  const Settlement* next = nullptr;  // the nearest village; from there the next nearest
  float nextAway = 1e30f;
  for (const Settlement& v : w.villages) {
    const float d = dist(v.center, sim_.player.pos) + (dist(v.center, sim_.player.pos) < 200.f ? 1e6f : 0.f);
    if (d < nextAway) nextAway = d, next = &v;
  }
  if (next && row(("Village: " + next->name).c_str())) modal_ = Modal::None, travelTo(next->plaza);
  y += 8;
  heading("Go to a sight");
  for (const auto& s : sights)
    if (row(s[1])) modal_ = Modal::None, startAtPlace(s[0], false);
  if (camps.empty()) return;
  y += 8;
  heading("Go to other folk");
  for (const auto& [band, name] : camps)
    if (row(name)) modal_ = Modal::None, visitCamp(band);
}
