#include "sim/crowd.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "sim/sim.h"

float Crowd::pace(uint32_t agentId) { return 2.4f + 0.8f * hashFloat((int)agentId, 13, 31337); }

const Body* Crowd::bodyOf(int agent) const {
  if (agent < 0 || agent >= (int)slot_.size() || slot_[(size_t)agent] < 0) return nullptr;
  return &bodies_[(size_t)slot_[(size_t)agent]];
}

const Body* Crowd::nearest(Vec2 p, float maxDist, float* distOut, int building, int floor) const {
  const Body* best = nullptr;
  float bd = maxDist * maxDist;
  for (auto& b : bodies_) {
    if ((building > kAnywhere && building != b.building) || (floor >= 0 && floor != b.floor)) continue;
    const float d = dist2(b.pos, p);
    if (d < bd) bd = d, best = &b;
  }
  if (best && distOut) *distOut = std::sqrt(bd);
  return best;
}

void Crowd::reset(const Sim& sim) {
  bodies_.clear();
  slot_.assign(sim.agents.size(), -1);
  last_.resize(sim.agents.size());
  lastFloor_.resize(sim.agents.size());
  for (size_t i = 0; i < sim.agents.size(); ++i) last_[i] = {sim.agents[i].x, sim.agents[i].y}, lastFloor_[i] = (uint8_t)sim.floorOf(sim.agents[i]);
  clock_ = 0;
  sync(sim);
}

void Crowd::update(const Sim& sim, float minutes) {
  if (slot_.size() != sim.agents.size()) reset(sim);
  clock_ += minutes;
  if (sim.minute() != minute_) sync(sim);
  for (auto& b : bodies_) walk(sim, b, minutes);
}

void Crowd::hold(const Sim& sim, int agent, Vec2 pos, float yaw, bool walking, int floor) {
  if (slot_.size() != sim.agents.size()) reset(sim);
  if (agent < 0 || agent >= (int)slot_.size()) return;
  if (slot_[(size_t)agent] < 0) enter(sim, agent, pos, floor);
  Body& b = bodies_[(size_t)slot_[(size_t)agent]];
  b.held = true;
  b.pos = pos;
  b.yaw = yaw;
  b.walking = walking;
  b.arrived = b.lying = b.settingOff = false;
  b.route.clear();
  b.next = b.outFrom = b.outTo = 0;
  b.chatWith = -1;
  b.chatUntil = clock_;
  b.floor = floor;
  b.building = sim.world.insideOf(pos.x, pos.y, &b.room, floor);
  if (b.building < 0) b.room = -1;
}

void Crowd::letGo(int agent) {
  if (agent < 0 || agent >= (int)slot_.size() || slot_[(size_t)agent] < 0) return;
  Body& b = bodies_[(size_t)slot_[(size_t)agent]];
  b.held = b.walking = false;
  b.waitUntil = clock_ + 1.0;
}

// Where an agent who is not under way is to be seen. The simulation puts everybody at the market on the same
// few points; people stand around them.
Vec2 Crowd::standingSpot(const Sim& sim, const Agent& a) const {
  const Vec2 p{a.x, a.y};
  if (a.room >= 0 || (a.loc != LOC_plaza && a.loc != LOC_market)) return p;
  for (int t = 0; t < 4; ++t) {
    const float ang = 6.2832f * hashFloat((int)a.id, t, 4409), r = 0.6f + 3.4f * hashFloat((int)a.id, t, 4410);
    const Vec2 q{p.x + std::cos(ang) * r, p.y + std::sin(ang) * r};
    if (!sim.world.blocked(q.x, q.y, 0.3f)) return q;
  }
  return p;
}

// The streets are lines from node to node; people keep a little to one side of them, each to their own.
static Vec2 besideNode(const World& w, Vec2 p, int agent) {
  const float ang = 6.2832f * hashFloat(agent, 17, 4415), r = 1.3f * std::sqrt(hashFloat(agent, 19, 4415));
  const Vec2 q{p.x + std::cos(ang) * r, p.y + std::sin(ang) * r};
  return w.blocked(q.x, q.y, 0.3f) ? p : q;
}

void Crowd::enter(const Sim& sim, int agent, Vec2 at, int floor) {
  const Agent& a = sim.agents[(size_t)agent];
  Body b;
  b.agent = agent;
  b.pos = at;
  b.yaw = a.yaw;
  b.floor = floor;
  b.building = sim.world.insideOf(at.x, at.y, &b.room, floor);
  // not everybody meets somebody the moment they appear
  b.chatAgainAt = clock_ + 20.f * hashFloat(agent, sim.minute(), 4411);
  if (!a.moving && dist2(at, {a.x, a.y}) < 0.01f) {
    b.pos = standingSpot(sim, a);
    b.arrived = true;
    b.lying = a.lying;
  }
  slot_[(size_t)agent] = (int)bodies_.size();
  bodies_.push_back(std::move(b));
}

void Crowd::sync(const Sim& sim) {
  minute_ = sim.minute();
  const Vec2 pl = sim.player.pos;
  const float r2 = radius * radius, far2 = (radius + 110.f) * (radius + 110.f);
  // who has left
  for (size_t i = 0; i < bodies_.size();) {
    const Body& b = bodies_[i];
    const Agent& a = sim.agents[(size_t)b.agent];
    if (a.alive && (b.held || dist2(b.pos, pl) <= far2 || dist2({a.x, a.y}, pl) <= r2)) {
      ++i;
      continue;
    }
    slot_[(size_t)b.agent] = -1;
    if (i + 1 < bodies_.size()) {
      bodies_[i] = std::move(bodies_.back());
      slot_[(size_t)bodies_[i].agent] = (int)i;
    }
    bodies_.pop_back();
  }
  // Who has come. Agents on their way here may already be far inside the circle after one tick; their
  // bodies start from where they were a tick ago.
  for (size_t i = 0; i < sim.agents.size(); ++i) {
    const Agent& a = sim.agents[i];
    const Vec2 now{a.x, a.y};
    if (a.alive && slot_[i] < 0 && dist2(now, pl) <= r2) enter(sim, (int)i, last_[i], lastFloor_[i]);
    last_[i] = now;
    lastFloor_[i] = (uint8_t)sim.floorOf(a);
  }
  for (auto& b : bodies_) plan(sim, b);
  chats(sim);
}

void Crowd::plan(const Sim& sim, Body& b) {
  if (b.held || !b.route.empty()) return;  // finish this walk first
  const World& w = sim.world;
  const Agent& a = sim.agents[(size_t)b.agent];
  // where to: the agent's place, or the end of its way
  const bool there = !a.moving || a.path.empty();
  int destB = there ? (a.room >= 0 ? a.locBuilding : -1) : a.moveBuilding;
  Vec2 dest = there ? standingSpot(sim, a) : a.path.back();
  const int destFloor = there ? sim.floorOf(a) : 0;
  if (!there && destB >= 0) {
    const Building& d = w.buildings[(size_t)destB];
    if (!d.rooms.empty()) dest = w.roomSpot(d, 0, a.id);
    else destB = -1;
  }
  const bool upOrDown = destB >= 0 && destB == b.building && destFloor != b.floor;  // the place is right above or below them
  b.arrived = there && !upOrDown && dist2(b.pos, dest) < 0.01f;
  b.lying = b.arrived && a.lying;
  if (b.arrived || (!upOrDown && dist2(b.pos, dest) < 0.01f)) {
    b.settingOff = false;
    return;
  }
  if (clock_ < b.waitUntil || clock_ < b.chatUntil) return;

  b.next = b.outFrom = b.outTo = 0;
  if (destB >= 0 && destB == b.building) {  // to another room
    w.indoorRoute(w.buildings[(size_t)destB], b.pos, dest, b.route, b.floor, destFloor);
    return;
  }
  if (b.building < 0 && destB < 0 && dist2(b.pos, dest) < 8.f * 8.f) {
    b.route.push_back(dest);
    return;
  }
  if (!b.settingOff && b.building >= 0) {
    b.settingOff = true;
    b.waitUntil = clock_ + 6.f * hashFloat(b.agent, minute_, 4414);
    return;
  }
  b.settingOff = false;
  const bool abroad = a.travelPhase != 0 && a.travelDest >= 0;  // in another town, or on the way back from it
  const int sid = abroad ? (int)a.travelDest : (int)a.settlement;
  const Settlement& s = w.settlements[(size_t)sid];
  int from = -1;
  if (b.building >= 0) {
    const Building& h = w.buildings[(size_t)b.building];
    w.indoorRoute(h, b.pos, {h.doorX, h.doorY}, b.route, b.floor);
    if (h.settlement == sid) from = h.doorNode;
  }
  b.outFrom = (int)b.route.size();
  if (a.moving && a.moveTo == LOC_travel) {  // the high road: join it at the nearest point
    size_t k = 1;
    float best = 1e30f;
    for (size_t i = 1; i < a.path.size(); ++i) {
      const float d = dist2(a.path[i], b.pos);
      if (d < best) best = d, k = i;
    }
    if (k + 1 < a.path.size()) {  // do not walk back to a point that is already behind them
      const Vec2 on{a.path[k + 1].x - a.path[k].x, a.path[k + 1].y - a.path[k].y};
      if ((b.pos.x - a.path[k].x) * on.x + (b.pos.y - a.path[k].y) * on.y > 0.f) ++k;
    }
    k = std::min(k, a.path.size() - 1);
    if (!s.streets.empty() && dist(b.pos, s.center) < s.radius && dist(b.pos, a.path[k]) > 20.f) {
      std::vector<int> nodes;  // still in town: down the streets to it
      sim.streetPath(sid, from >= 0 ? from : sim.nearestStreetNode(s, b.pos.x, b.pos.y), sim.nearestStreetNode(s, a.path[k].x, a.path[k].y), nodes);
      for (int n : nodes) b.route.push_back(besideNode(w, s.streets[(size_t)n].p, b.agent));
    }
    b.route.insert(b.route.end(), a.path.begin() + (std::ptrdiff_t)k, a.path.end());
    b.outTo = (int)b.route.size();
    return;
  }
  if (!s.streets.empty()) {
    if (from < 0) from = sim.nearestStreetNode(s, b.pos.x, b.pos.y);
    int to = destB >= 0 ? w.buildings[(size_t)destB].doorNode : -1;
    if (to < 0) to = sim.nearestStreetNode(s, dest.x, dest.y);
    std::vector<int> nodes;
    if (from != to || b.building >= 0 || destB >= 0) sim.streetPath(sid, from, to, nodes);
    for (int n : nodes) b.route.push_back(besideNode(w, s.streets[(size_t)n].p, b.agent));
  }
  b.outTo = (int)b.route.size();
  if (destB >= 0) {
    const Building& d = w.buildings[(size_t)destB];
    b.route.push_back({d.doorX, d.doorY});
    w.indoorRoute(d, b.route.back(), dest, b.route, 0, destFloor);
  } else {
    b.route.push_back(dest);
    if (a.lampAt >= 0) {  // lamplighters take the shortest way, or they fall behind the dusk
      const bool inside = b.outFrom > 0;
      if (!inside) b.route.insert(b.route.begin(), b.pos);
      w.straighten(b.route, inside ? (size_t)b.outFrom - 1 : 0);
      if (!inside) b.route.erase(b.route.begin());
    }
    b.outTo = (int)b.route.size() + 1;  // out of doors to the very end
  }
}

void Crowd::walk(const Sim& sim, Body& b, float minutes) {
  if (b.held) return;
  b.walking = false;
  const Agent& a = sim.agents[(size_t)b.agent];
  if (a.chatUntil > sim.minute() && a.chatWith == 0) {  // the player is talking to them
    b.yaw = a.chatYaw;
    b.chatWith = -1;
    b.chatUntil = clock_;
    return;
  }
  if (clock_ < b.chatUntil) return;
  b.chatWith = -1;
  if (b.route.empty()) return;
  b.arrived = b.lying = false;
  b.walking = true;
  const bool late = a.lampAt >= 0 && dist2(b.pos, {a.x, a.y}) > 12.f * 12.f;
  float metres = (late ? kLateLighter : pace((uint32_t)b.agent)) * minutes;
  while (metres > 0.f && b.next < (int)b.route.size()) {
    const Vec2 t = b.route[(size_t)b.next];
    const float dx = t.x - b.pos.x, dy = t.y - b.pos.y, d = std::sqrt(dx * dx + dy * dy);
    if (d > 1e-4f) b.yaw = std::atan2(dy, dx);
    if (d <= metres) {
      b.pos = t;
      metres -= d;
      ++b.next;
    } else {
      b.pos = {b.pos.x + dx / d * metres, b.pos.y + dy / d * metres};
      metres = 0.f;
    }
    if (b.next <= b.outFrom || b.next >= b.outTo) b.floor = sim.world.floorAt(b.pos.x, b.pos.y, b.floor);
  }
  b.building = b.next > b.outFrom && b.next < b.outTo ? -1 : sim.world.insideOf(b.pos.x, b.pos.y, &b.room, b.floor);
  if (b.building < 0) b.room = -1, b.floor = 0;
  if (b.next < (int)b.route.size()) return;
  b.route.clear();
  if (a.lampAt < 0) b.waitUntil = clock_ + 2.f + 3.f * hashFloat(b.agent, minute_, 4412);
}

// People who know each other and meet in the street, on the square or in a tavern stop for a talk.
void Crowd::chats(const Sim& sim) {
  const float kNear = 2.6f;
  std::unordered_map<int64_t, std::vector<int>> grid;
  auto key = [&](int x, int y) { return ((int64_t)x << 32) ^ (int64_t)(uint32_t)y; };
  auto cellOf = [&](float v) { return (int)std::floor(v / kNear); };
  for (size_t i = 0; i < bodies_.size(); ++i) {
    Body& b = bodies_[i];
    const Agent& a = sim.agents[(size_t)b.agent];
    if (b.held || a.lampAt >= 0 || clock_ < b.chatUntil || clock_ < b.chatAgainAt) continue;
    const bool sociable = b.arrived ? (a.loc == LOC_plaza || a.loc == LOC_tavern) && a.activity != ACT_sleep
                                    : !b.route.empty() && b.building < 0;
    if (!sociable) continue;
    const int cx = cellOf(b.pos.x), cy = cellOf(b.pos.y);
    int with = -1;
    for (int dx = -1; dx <= 1 && with < 0; ++dx)
      for (int dy = -1; dy <= 1 && with < 0; ++dy) {
        auto it = grid.find(key(cx + dx, cy + dy));
        if (it == grid.end()) continue;
        for (int j : it->second) {
          const Body& o = bodies_[(size_t)j];
          if (o.chatWith >= 0 || o.building != b.building || o.floor != b.floor || dist2(o.pos, b.pos) > kNear * kNear) continue;
          if (sim.acquainted(a, sim.agents[(size_t)o.agent])) { with = j; break; }
        }
      }
    b.chatWith = -1;
    if (with < 0) {
      grid[key(cx, cy)].push_back((int)i);
      continue;
    }
    Body& o = bodies_[(size_t)with];
    b.chatUntil = o.chatUntil = clock_ + 5.f + 4.f * hashFloat(b.agent, o.agent, 4413);
    b.chatAgainAt = o.chatAgainAt = b.chatUntil + 45.f;
    b.chatWith = o.agent;
    o.chatWith = b.agent;
    b.walking = o.walking = false;
    b.yaw = std::atan2(o.pos.y - b.pos.y, o.pos.x - b.pos.x);
    o.yaw = std::atan2(b.pos.y - o.pos.y, b.pos.x - o.pos.x);
  }
}
