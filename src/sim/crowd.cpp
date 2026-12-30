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
  tables_ = &sim.tables;
  bodies_.clear();
  slot_.assign(sim.agents.size(), -1);
  last_.resize(sim.agents.size());
  lastFloor_.resize(sim.agents.size());
  who_.resize(sim.agents.size());
  for (size_t i = 0; i < sim.agents.size(); ++i) last_[i] = {sim.agents[i].x, sim.agents[i].y}, lastFloor_[i] = (uint8_t)sim.floorOf(sim.agents[i]), who_[i] = sim.agents[i].person;
  clock_ = 0;
  sync(sim);
  // those put on the same spot make room before anybody sees them
  player_.pos = sim.player.pos;
  player_.building = sim.world.insideOf(player_.pos.x, player_.pos.y);
  player_.floor = sim.player.floor;
  for (int i = 0; i < 24; ++i) {
    if (i % 6 == 0) buildGrid();
    for (auto& b : bodies_)
      if (!b.lying && sim.agents[(size_t)b.agent].lampAt < 0) shuffle(sim.world, b, 0.12f);
  }
  children_.reset(sim);
}

void Crowd::update(const Sim& sim, float minutes) {
  tables_ = &sim.tables;
  if (slot_.size() != sim.agents.size()) reset(sim);
  clock_ += minutes;
  if (sim.minute() != minute_) sync(sim);
  if (minutes > 0.f) {
    player_.pos = sim.player.pos;
    player_.building = sim.world.insideOf(player_.pos.x, player_.pos.y);
    player_.floor = sim.player.floor;
    buildGrid();
  }
  for (auto& b : bodies_) walk(sim, b, minutes);
  children_.update(sim, bodies_, minutes);
}

// ------------------------------------------------------------------ personal space

static const float kLook = 1.8f;  // how far ahead walkers mind others; also the size of a grid cell

// Can these two get in each other's way at all?
static bool sameSpace(const Body& a, const Body& b) { return a.building == b.building && a.floor == b.floor; }

static uint32_t cellHash(int x, int y) { return (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u; }

void Crowd::buildGrid() {
  size_t cells = 64;
  while (cells < bodies_.size() * 2) cells *= 2;
  const float care = (kCareRadius + kLook) * (kCareRadius + kLook);
  cellStart_.assign(cells + 1, 0);
  cellOf_.resize(bodies_.size());
  for (size_t i = 0; i < bodies_.size(); ++i) {
    const Body& b = bodies_[i];
    cellOf_[i] = -1;
    if (b.lying || dist2(b.pos, player_.pos) > care) continue;  // in bed they are in nobody's way
    cellOf_[i] = (int)(cellHash((int)std::floor(b.pos.x / kLook), (int)std::floor(b.pos.y / kLook)) & (uint32_t)(cells - 1));
    ++cellStart_[(size_t)cellOf_[i]];
  }
  for (size_t c = 1; c <= cells; ++c) cellStart_[c] += cellStart_[c - 1];
  cellBody_.resize((size_t)cellStart_[cells]);
  for (size_t i = bodies_.size(); i-- > 0;)
    if (cellOf_[i] >= 0) cellBody_[(size_t)--cellStart_[(size_t)cellOf_[i]]] = (int)i;
}

Crowd::Around Crowd::lookAround(const Body& b, float room, bool going, Vec2 dir) const {
  Around r;
  const float ease = 1.f - b.squeeze;
  auto mind = [&](const Body& o, float space) {
    if (!sameSpace(b, o)) return;
    Vec2 to{o.pos.x - b.pos.x, o.pos.y - b.pos.y};
    const float d2 = to.x * to.x + to.y * to.y;
    if (d2 >= kLook * kLook) return;
    float d = std::sqrt(d2);
    space *= ease;
    if (d < space) {
      if (d < 0.01f) {  // on the very same spot: each their own way
        const float ang = 6.2832f * hashFloat(b.agent, o.agent, 4416);
        to = {std::cos(ang) * 0.01f, std::sin(ang) * 0.01f}, d = 0.01f;
      }
      const float k = (space - d) / d;
      r.push.x -= to.x * k, r.push.y -= to.y * k;
      r.any = true;
    }
    if (!going) return;
    const float ahead = to.x * dir.x + to.y * dir.y, beside = to.y * dir.x - to.x * dir.y;  // beside: + is to the right
    const float wide = space + 0.1f;
    if (ahead <= 0.05f || std::fabs(beside) >= wide) return;
    r.any = true;
    const float along = o.walking ? std::cos(o.yaw) * dir.x + std::sin(o.yaw) * dir.y : 0.f;
    const float near = 1.f - ahead / kLook, across = 1.f - std::fabs(beside) / wide;
    if (along > 0.5f) {  // going the same way: fall in behind, and edge past if there is room
      if (ahead < space * 1.5f && std::fabs(beside) < space * 0.6f) r.slow = std::min(r.slow, std::max(0.35f, ahead / (space * 1.5f)));
      r.side += (beside > 0.f ? -0.5f : 0.5f) * near * across;
    } else {  // coming towards them or standing: step aside, to the right if it is all the same
      r.side += (beside > 0.12f ? -1.6f : 1.6f) * near * across * ease;
    }
  };
  const int cx = (int)std::floor(b.pos.x / kLook), cy = (int)std::floor(b.pos.y / kLook);
  const uint32_t mask = (uint32_t)cellStart_.size() - 2;
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy) {
      const size_t c = cellHash(cx + dx, cy + dy) & mask;
      for (int k = cellStart_[c]; k < cellStart_[c + 1]; ++k) {
        const Body& o = bodies_[(size_t)cellBody_[(size_t)k]];
        if (&o != &b) mind(o, room);
      }
    }
  mind(player_, kPlayerRoom);
  return r;
}

static const float kOff = 0.25f;  // people out of doors keep this far from the walls

// World::blocked() would do, but this is asked thousands of times a frame.
const Building* Crowd::houseAt(const World& w, Vec2 p) {
  const float kSquare = 8.f;
  if (housesFor_ != w.buildings.size()) houses_.clear(), housesFor_ = w.buildings.size();
  const int x = (int)std::floor(p.x / kSquare), y = (int)std::floor(p.y / kSquare);
  auto [it, fresh] = houses_.try_emplace(((int64_t)x << 32) ^ (int64_t)(uint32_t)y);
  if (fresh) {
    std::vector<int> near;
    const Vec2 mid{((float)x + 0.5f) * kSquare, ((float)y + 0.5f) * kSquare};
    w.buildingsNear(mid.x, mid.y, 40.f, near);
    for (int i : near) {
      const Building& h = w.buildings[(size_t)i];
      const Vec2 l = h.toLocal(mid.x, mid.y);
      const float reach = kSquare * 0.7072f + kOff;
      if (h.solid && std::fabs(l.x) < h.w * 0.5f + reach && std::fabs(l.y) < h.d * 0.5f + reach) it->second.push_back(i);
    }
  }
  for (int i : it->second) {
    const Building& h = w.buildings[(size_t)i];
    const Vec2 l = h.toLocal(p.x, p.y);
    if (h.yard ? blockedInYard(h, l, kOff) : std::fabs(l.x) < h.w * 0.5f + kOff && std::fabs(l.y) < h.d * 0.5f + kOff) return &h;
  }
  return nullptr;
}

// Stepping aside may leave the corner of a house in somebody's way: along the wall, then, and round it.
void Crowd::slideAlongHouse(const World& w, Body& b, Vec2 was, float metres, float minutes) {
  const Building* h = houseAt(w, b.pos);
  if (!h || h->yard || b.noWayRound == b.next || metres <= 0.f) return;
  Vec2 l = h->toLocal(b.pos.x, b.pos.y);
  const float hu = h->w * 0.5f + kOff + 0.01f, hv = h->d * 0.5f + kOff + 0.01f;
  if (hu - std::fabs(l.x) < hv - std::fabs(l.y)) l.x = l.x < 0.f ? -hu : hu;
  else l.y = l.y < 0.f ? -hv : hv;
  const Vec2 q = h->toWorld(l.x, l.y);
  const float d = dist(was, q), k = std::min(1.f, metres / std::max(d, 1e-4f));
  b.pos = {was.x + (q.x - was.x) * k, was.y + (q.y - was.y) * k};
  const Vec2 t = b.route[(size_t)b.next];
  if (dist(was, t) - dist(b.pos, t) < metres * 0.3f) b.squeeze += minutes;
  if (b.squeeze >= 1.f) b.squeeze = 1.f, b.noWayRound = b.next;
}

static bool onStairs(const World& w, const Body& b) {
  return b.building >= 0 && w.buildings[(size_t)b.building].stairs.holds(w.buildings[(size_t)b.building].toLocal(b.pos.x, b.pos.y));
}

// Nobody steps on to the middle of the stairs from beside or behind them. Whoever was pushed off their way there goes round:
// along the banister to the foot of the stairs, or to the head of them upstairs, and from behind them out into the room.
static void roundStairs(const World& w, Body& b, Vec2 was) {
  if (b.building < 0) return;
  const Building& in = w.buildings[(size_t)b.building];
  const Stairs& s = in.stairs;
  const Vec2 from = in.toLocal(was.x, was.y), to = in.toLocal(b.pos.x, b.pos.y);
  if (!s.holds(to) || s.holds(from) || (b.floor ? s.climbed(to) > 0.8f : s.climbed(to) < 0.2f)) return;
  const float step = std::max(0.05f, dist(was, b.pos)), side = (float)s.side;
  const bool beside = (from.x - s.inner()) * side < 0.f;
  b.pos = beside ? in.toWorld(s.inner() - 0.08f * side, from.y + (b.floor ? -step : step)) : in.toWorld(from.x - side * step, from.y);
}

bool Crowd::canStand(const World& w, const Body& b, Vec2 p) {
  if (b.building >= 0) {  // stay inside; the way out is for those who leave
    const Building& in = w.buildings[(size_t)b.building];
    const Vec2 l = in.toLocal(p.x, p.y);
    if (in.stairs.holds(l)) return false;  // there is no room on the stairs to step aside
    if (!blockedInside(in, l, 0.2f, true, b.floor)) return l.y < in.d * 0.5f - 0.2f;
    // somebody among the furniture may move about there, but not through a wall
    return blockedInside(in, in.toLocal(b.pos.x, b.pos.y), 0.2f, true, b.floor) && !blockedInside(in, l, 0.1f, false, b.floor) && l.y < in.d * 0.5f - 0.2f;
  }
  return !houseAt(w, p) && !(tables_ && tables_->hit(p, kOff * 0.8f));
}

// A step from `was` that ends in a table goes along its edge instead, round the end that is the shorter way. Whoever has
// one put up on top of them walks out of it.
void Crowd::roundTables(const World& w, Body& b, Vec2 was, float metres) {
  if (b.building >= 0 || !tables_ || metres <= 0.f) return;
  constexpr float kGirth = 0.2f;
  const FoldTable* t = tables_->hit(b.pos, kGirth);
  if (!t) return;
  const float c = std::cos(t->yaw), s = std::sin(t->yaw), hu = FoldTable::kWide * 0.5f + kGirth, hv = FoldTable::kDeep * 0.5f + kGirth;
  auto local = [&](Vec2 p) { return Vec2{-(p.x - t->at.x) * s + (p.y - t->at.y) * c, (p.x - t->at.x) * c + (p.y - t->at.y) * s}; };
  Vec2 l = local(was);
  if (std::fabs(l.x) < hu && std::fabs(l.y) < hv) {
    if (hu - std::fabs(l.x) < hv - std::fabs(l.y)) l.x += l.x < 0.f ? -metres : metres;
    else l.y += l.y < 0.f ? -metres : metres;
  } else if (b.next < (int)b.route.size()) {
    const Vec2 to = local(b.route[(size_t)b.next]);
    if (std::fabs(l.x) < hu) {
      auto round = [&](float end) { return std::fabs(end - l.x) + std::hypot(to.x - end, to.y - l.y); };
      l.x += round(-hu) < round(hu) ? -metres : metres;
    } else l.y += to.y < l.y ? -metres : metres;
  }
  const Vec2 q{t->at.x - s * l.x + c * l.y, t->at.y + c * l.x + s * l.y};
  if (!houseAt(w, q)) b.pos = q;
}

// Somebody standing about makes room for the others.
void Crowd::shuffle(const World& w, Body& b, float metres) {
  b.squeeze = 0;
  if (onStairs(w, b)) return;
  const Around r = lookAround(b, kStandingRoom, false, {1, 0});
  const float len = std::sqrt(r.push.x * r.push.x + r.push.y * r.push.y);
  if (len < 0.05f) return;  // near enough
  const float step = std::min(metres, len * 0.5f);
  const Vec2 v{r.push.x / len * step, r.push.y / len * step};
  for (const Vec2 q : {Vec2{b.pos.x + v.x, b.pos.y + v.y}, Vec2{b.pos.x - v.y, b.pos.y + v.x}, Vec2{b.pos.x + v.y, b.pos.y - v.x}}) {
    if (b.arrived && dist2(q, b.place) > kBeside * kBeside * 0.9f) continue;
    if (!canStand(w, b, q)) continue;
    b.pos = q;
    return;
  }
}

// One step of a walk among other people. exact: the walk has to end on the very spot (a bed, a lamp).
bool Crowd::stepAround(const World& w, Body& b, float metres, float minutes, bool exact) {
  const Vec2 t = b.route[(size_t)b.next];
  const Vec2 to{t.x - b.pos.x, t.y - b.pos.y};
  const float d = std::sqrt(to.x * to.x + to.y * to.y);
  if (d < 1e-3f) return false;
  const Vec2 dir{to.x / d, to.y / d};
  const Around r = lookAround(b, kElbowRoom, true, dir);
  if (!r.any) {
    b.squeeze = std::max(0.f, b.squeeze - minutes * 0.5f);
    return false;
  }
  const Vec2 right{-dir.y, dir.x};
  const float side = std::clamp(r.side, -1.3f, 1.3f);
  Vec2 v{dir.x + right.x * side + r.push.x * 3.f, dir.y + right.y * side + r.push.y * 3.f};
  const float len = std::sqrt(v.x * v.x + v.y * v.y);
  const float step = metres * (1.f - (1.f - r.slow) * (1.f - b.squeeze)) * std::min(1.f, len);
  if (len > 1e-3f) v = {v.x / len, v.y / len};
  const Vec2 was = b.pos;
  const bool out = b.next > b.outFrom && b.next < b.outTo;
  // Straight on is always open: routes keep clear of walls. Stepping aside may not be.
  const Vec2 aside{b.pos.x + v.x * step, b.pos.y + v.y * step};
  if (canStand(w, b, aside)) b.pos = aside;
  else b.pos = {b.pos.x + dir.x * std::min(step, d) * 0.6f, b.pos.y + dir.y * std::min(step, d) * 0.6f};
  const float gained = (b.pos.x - was.x) * dir.x + (b.pos.y - was.y) * dir.y;
  b.squeeze = std::clamp(b.squeeze + (gained < metres * 0.4f ? minutes * 0.5f : -minutes * 0.25f), 0.f, 1.f);
  if (step > 1e-5f) {  // turn, but not on the heel at every nudge
    float turn = std::atan2(v.y, v.x) - b.yaw;
    turn -= 6.2832f * std::round(turn / 6.2832f);
    b.yaw += turn * std::min(1.f, minutes * 8.f);
  }
  // near enough to the point they were making for?
  const bool last = b.next + 1 >= (int)b.route.size();
  const float left = dist(b.pos, t);
  if (last ? !exact && left < 1.2f && b.squeeze > 0.1f : left < (out ? 0.9f : 0.2f)) ++b.next;
  return true;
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
  b.noWayRound = -1;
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
  if (a.seated) return p;
  if (a.room >= 0 || (a.loc != LOC_plaza && a.loc != LOC_market) || a.browses >= 0) return p;
  for (int t = 0; t < 4; ++t) {
    const float ang = 6.2832f * hashFloat((int)a.id, t, 4409), r = 0.6f + 3.4f * hashFloat((int)a.id, t, 4410);
    const Vec2 q{p.x + std::cos(ang) * r, p.y + std::sin(ang) * r};
    if (!sim.world.blocked(q.x, q.y, 0.3f) && !sim.tables.hit(q, 0.3f)) return q;
  }
  return p;
}

// The streets are lines from node to node; people keep to the right of them, each to their own.
static void downStreets(const World& w, const std::vector<Vec2>& way, int agent, std::vector<Vec2>& route) {
  const float off = 0.35f + 1.35f * hashFloat(agent, 19, 4415);
  for (size_t i = 0; i < way.size(); ++i) {
    const Vec2 p = way[i];
    const Vec2 a = i > 0 ? way[i - 1] : p, z = i + 1 < way.size() ? way[i + 1] : p;
    const float len = dist(a, z);
    Vec2 q = p;
    for (float o = off; len > 0.1f && o > 0.2f; o *= 0.5f) {
      q = {p.x - (z.y - a.y) / len * o, p.y + (z.x - a.x) / len * o};
      if (!w.blocked(q.x, q.y, 0.3f)) break;
      q = p;
    }
    route.push_back(q);
  }
}

void Crowd::enter(const Sim& sim, int agent, Vec2 at, int floor) {
  const Agent& a = sim.agents[(size_t)agent];
  Body b;
  b.agent = agent;
  b.pos = b.place = at;
  b.yaw = a.yaw;
  b.floor = floor;
  b.building = sim.world.insideOf(at.x, at.y, &b.room, floor);
  // not everybody meets somebody the moment they appear
  b.chatAgainAt = clock_ + 20.f * hashFloat(agent, sim.minute(), 4411);
  if (!a.moving && dist2(at, {a.x, a.y}) < 0.01f) {
    b.pos = b.place = standingSpot(sim, a);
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
    if (a.alive && a.spell != Agent::Away && !a.aboard && (b.held || dist2(b.pos, pl) <= far2 || dist2({a.x, a.y}, pl) <= r2)) {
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
    if (a.alive && a.spell != Agent::Away && !a.aboard && slot_[i] < 0 && dist2(now, pl) <= r2) enter(sim, (int)i, who_[i] == a.person ? last_[i] : now, who_[i] == a.person ? lastFloor_[i] : (uint8_t)sim.floorOf(a));
    who_[i] = a.person;  // somebody else may have taken the place of the dead: they do not rise again
    last_[i] = now;
    lastFloor_[i] = (uint8_t)sim.floorOf(a);
  }
  for (auto& b : bodies_) plan(sim, b);
  chats(sim);
}

void Crowd::plan(const Sim& sim, Body& b) {
  const World& w = sim.world;
  const Agent& a = sim.agents[(size_t)b.agent];
  if (a.seated && !b.held && !b.route.empty() && b.building < 0 && dist2(b.route.back(), {a.x, a.y}) > 0.01f) {  // stops to listen, on the way to something else
    b.route.clear();
    b.next = b.outFrom = b.outTo = 0, b.noWayRound = -1;
    b.waitUntil = clock_;
  }
  if (b.held || !b.route.empty()) return;  // finish this walk first
  // where to: the agent's place, or the end of its way
  const bool there = a.seated || !a.moving || a.path.empty();
  int destB = there ? (a.room >= 0 ? a.locBuilding : -1) : a.moveBuilding;
  Vec2 dest = there ? standingSpot(sim, a) : a.path.back();
  const int destFloor = there ? sim.floorOf(a) : 0;
  if (!there && destB >= 0) {
    const Building& d = w.buildings[(size_t)destB];
    if (!d.rooms.empty()) dest = w.roomSpot(d, 0, a.id);
    else destB = -1;
  }
  // they are there on the spot itself, or beside it when others stand on it; beds are for lying in, though
  const bool upOrDown = destB >= 0 && destB == b.building && destFloor != b.floor;  // right above or below it is not there
  const bool at = !upOrDown && (dist2(b.pos, dest) < 0.01f ||
                                (!a.lying && a.lampAt < 0 && dist2(b.place, dest) < 0.01f && dist2(b.pos, dest) < kBeside * kBeside));
  b.arrived = there && at;
  b.lying = b.arrived && a.lying;
  if (at) {
    b.place = dest;
    b.settingOff = false;
    return;
  }
  if (clock_ < b.waitUntil || clock_ < b.chatUntil) return;

  b.next = b.outFrom = b.outTo = 0;
  b.face = -1;
  if (const Expeditions::Party* p = b.building < 0 ? sim.expeditions.onTheTrail(a) : nullptr; p && Expeditions::route(w, *p, b.pos, dest, b.route, b.face)) {
    b.toInside = b.settingOff = false;
    b.outTo = (int)b.route.size();
    b.faceYaw = Expeditions::facing(w, *p), b.facePace = sim.expeditions.climbPace(w, *p);
    return;
  }
  if (const std::vector<Vec2>* t = b.building < 0 && destB < 0 ? sim.gold.trailOf(a) : nullptr; t && Goldfields::route(*t, b.pos, dest, b.route)) {
    b.toInside = b.settingOff = false;
    b.outTo = (int)b.route.size();
    return;
  }
  b.toInside = destB >= 0;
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
  int from = -1, fromVillage = b.building < 0 ? w.villageNear(sid, b.pos) : w.buildings[(size_t)b.building].village;
  const Settlement& s = w.place(sid, fromVillage);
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
      std::vector<Vec2> way;  // still in town: down the streets to it
      w.way(sid, fromVillage, from >= 0 ? from : sim.nearestStreetNode(s, b.pos.x, b.pos.y), fromVillage, sim.nearestStreetNode(s, a.path[k].x, a.path[k].y), way);
      downStreets(w, way, b.agent, b.route);
    }
    b.route.insert(b.route.end(), a.path.begin() + (std::ptrdiff_t)k, a.path.end());
    b.outTo = (int)b.route.size();
    return;
  }
  if (!s.streets.empty()) {
    if (from < 0) from = sim.nearestStreetNode(s, b.pos.x, b.pos.y);
    const int toVillage = destB >= 0 ? w.buildings[(size_t)destB].village : w.villageNear(sid, dest);
    int to = destB >= 0 ? w.buildings[(size_t)destB].doorNode : -1;
    if (to < 0) to = sim.nearestStreetNode(w.place(sid, toVillage), dest.x, dest.y);
    std::vector<Vec2> way;
    if (from != to || fromVillage != toVillage || b.building >= 0 || destB >= 0) w.way(sid, fromVillage, from, toVillage, to, way);
    downStreets(w, way, b.agent, b.route);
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
      b.outTo = (int)b.route.size();
    }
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
  const bool nearPlayer = dist2(b.pos, player_.pos) < kCareRadius * kCareRadius;
  if (b.route.empty()) {
    if (b.arrived && (a.onStage || a.serveAt > sim.minute() || sim.expeditions.inPlace(a) || sim.gold.inPlace(a) || sim.tables.of(b.agent))) b.yaw = a.yaw;
    else if (const FoldTable* t = b.arrived && a.browses >= 0 && a.loc == LOC_plaza ? sim.tables.of(a.browses) : nullptr) b.yaw = std::atan2(t->at.y - b.pos.y, t->at.x - b.pos.x);
    else if (b.arrived && a.listening >= 0 && a.activity == ACT_listen) {
      const Agent& p = sim.agents[(size_t)a.listening];
      const Body* seen = bodyOf(a.listening);
      const Vec2 at = seen && seen->arrived ? seen->pos : Vec2{p.x, p.y};
      b.yaw = std::atan2(at.y - b.pos.y, at.x - b.pos.x);
    }
    if (!b.lying && a.lampAt < 0 && minutes > 0.f && nearPlayer) {
      const bool hurry = sameSpace(b, player_) && dist2(b.pos, player_.pos) < kPlayerRoom * kPlayerRoom;  // the player walks faster than they shuffle
      const float metres = (hurry ? 2.4f : 1.2f) * std::min(minutes, 0.1f);
      if (b.building < 0 && sim.tables.hit(b.pos, 0.15f)) roundTables(sim.world, b, b.pos, metres);
      else shuffle(sim.world, b, metres);
    }
    return;
  }
  if (minutes <= 0.f) return;
  b.arrived = b.lying = false;
  b.walking = true;
  const bool late = a.lampAt >= 0 && dist2(b.pos, {a.x, a.y}) > 12.f * 12.f;
  float metres = (late || sim.thefts.called(a) ? kLateLighter : pace((uint32_t)b.agent)) * minutes;
  const Vec2 end = b.route.back(), was = b.pos;
  // a way through the streets may cut the corner of a house, but that is not going in
  const bool startedIn = b.building >= 0;
  auto indoors = [&] { return (startedIn && b.next <= b.outFrom) || (b.toInside && b.next >= b.outTo); };
  const bool slide = nearPlayer && metres < 0.8f && b.next > b.outFrom && b.next + 1 < b.outTo;
  const float reach = metres;
  // when time runs fast a step takes them past each other anyway
  if (b.next != b.face && nearPlayer && metres < 0.8f && !onStairs(sim.world, b) && stepAround(sim.world, b, metres, minutes, a.lying || a.lampAt >= 0)) metres = 0.f;
  while (metres > 0.f && b.next < (int)b.route.size()) {
    const Vec2 t = b.route[(size_t)b.next];
    const float dx = t.x - b.pos.x, dy = t.y - b.pos.y, d = std::sqrt(dx * dx + dy * dy);
    const float drag = b.next == b.face ? pace((uint32_t)b.agent) / b.facePace : 1.f;  // so much slower in the rock
    if (d > 1e-4f) b.yaw = b.next == b.face ? b.faceYaw : std::atan2(dy, dx);
    if (d * drag <= metres) {
      b.pos = t;
      metres -= d * drag;
      ++b.next;
    } else {
      b.pos = {b.pos.x + dx / d * metres / drag, b.pos.y + dy / d * metres / drag};
      metres = 0.f;
    }
    if (reach < 0.8f && startedIn && indoors()) roundStairs(sim.world, b, was);
    if (indoors()) b.floor = sim.world.floorAt(b.pos.x, b.pos.y, b.floor);
  }
  if (reach < 0.8f && startedIn && indoors()) roundStairs(sim.world, b, was);  // stepAround moves them, too
  if (slide) slideAlongHouse(sim.world, b, was, reach, minutes);
  if (nearPlayer && reach < 0.8f && !indoors() && b.next < (int)b.route.size() && sim.tables.hit(b.pos, 0.2f)) {
    // a point of the way on which somebody has a table by now is as good as reached beside it
    const Vec2 to = b.route[(size_t)b.next];
    if (sim.tables.hit(to, 0.21f) && dist2(was, to) < 1.3f * 1.3f) b.pos = was, ++b.next;
    else roundTables(sim.world, b, was, reach);
  }
  if (indoors()) b.floor = sim.world.floorAt(b.pos.x, b.pos.y, b.floor);
  b.building = indoors() ? sim.world.insideOf(b.pos.x, b.pos.y, &b.room, b.floor) : -1;
  if (b.building < 0) b.room = -1, b.floor = 0;
  if (b.next < (int)b.route.size()) return;
  b.route.clear();
  b.face = b.noWayRound = -1;
  b.place = end;
  b.squeeze = 0;
  if (a.lampAt < 0 && a.serveAt == 0) b.waitUntil = clock_ + 2.f + 3.f * hashFloat(b.agent, minute_, 4412);
}

// On the way out of or into a house, and still in front of it: no place to stop, others want to get through.
static bool nearDoor(const Body& b) {
  const float kClear = 7.f;
  if (b.next < b.outFrom || b.next >= b.outTo) return true;
  if (b.outFrom > 0 && dist2(b.pos, b.route[(size_t)b.outFrom - 1]) < kClear * kClear) return true;
  return b.outTo < (int)b.route.size() && dist2(b.pos, b.route[(size_t)b.outTo]) < kClear * kClear;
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
    if (b.held || b.climbing() || a.lampAt >= 0 || a.listening >= 0 || a.onStage || clock_ < b.chatUntil || clock_ < b.chatAgainAt) continue;
    const bool sociable = b.arrived ? sim.expeditions.sociable(a) || sim.gold.sociable(a) || ((a.loc == LOC_plaza || a.loc == LOC_tavern) && a.activity != ACT_sleep)
                                    : b.face < 0 && !b.route.empty() && b.building < 0 && !nearDoor(b);
    if (!sociable) continue;
    const int cx = cellOf(b.pos.x), cy = cellOf(b.pos.y);
    int with = -1, about = 0;
    for (int dx = -1; dx <= 1 && with < 0; ++dx)
      for (int dy = -1; dy <= 1 && with < 0; ++dy) {
        auto it = grid.find(key(cx + dx, cy + dy));
        if (it == grid.end()) continue;
        about += (int)it->second.size();
        for (int j : it->second) {
          const Body& o = bodies_[(size_t)j];
          if (o.chatWith >= 0 || o.building != b.building || o.floor != b.floor || dist2(o.pos, b.pos) > kNear * kNear) continue;
          if (sim.acquainted(a, sim.agents[(size_t)o.agent])) { with = j; break; }
        }
      }
    b.chatWith = -1;
    if (with < 0 || (!b.arrived && about > 8)) {  // in a throng one keeps moving
      grid[key(cx, cy)].push_back((int)i);
      continue;
    }
    Body& o = bodies_[(size_t)with];
    b.chatUntil = o.chatUntil = clock_ + 5.f + 4.f * hashFloat(b.agent, o.agent, 4413);
    b.chatAgainAt = o.chatAgainAt = b.chatUntil + 45.f;
    b.chatWith = o.agent;
    o.chatWith = b.agent;
    b.quarrel = o.quarrel = false;
    b.walking = o.walking = false;
    b.yaw = std::atan2(o.pos.y - b.pos.y, o.pos.x - b.pos.x);
    o.yaw = std::atan2(b.pos.y - o.pos.y, b.pos.x - o.pos.x);
  }
  // a debt collector and the one who owes, as long as the visit lasts
  for (const Debts::Round& r : sim.debts.rounds) {
    if (r.stage != Debts::Round::Talk) continue;
    const int c = slot_[(size_t)r.collector], who = sim.families.person(r.debtor).agent, d = who >= 0 ? slot_[(size_t)who] : -1;
    if (c < 0 || d < 0) continue;
    Body &b = bodies_[(size_t)c], &o = bodies_[(size_t)d];
    if (!b.route.empty() || !o.route.empty() || b.building != o.building || b.floor != o.floor || dist2(b.pos, o.pos) > 36.f) continue;
    b.chatUntil = o.chatUntil = clock_ + 1.2f;
    b.chatWith = o.agent, o.chatWith = b.agent;
    b.quarrel = o.quarrel = false;
    b.yaw = std::atan2(o.pos.y - b.pos.y, o.pos.x - b.pos.x);
    o.yaw = std::atan2(b.pos.y - o.pos.y, b.pos.x - o.pos.x);
  }
  // somebody at the desk with the one who writes for them
  for (const Contracts::Visit& v : sim.contracts.visits) {
    if (v.stage != Contracts::Visit::Writing) continue;
    const int c = slot_[(size_t)v.writer];
    if (c < 0) continue;
    Body& b = bodies_[(size_t)c];
    for (size_t i = 0; i < v.coming.size(); ++i) {
      const int who = sim.families.person(v.coming[i]).agent, d = who >= 0 ? slot_[(size_t)who] : -1;
      if (d < 0) continue;
      Body& o = bodies_[(size_t)d];
      if (!b.route.empty() || !o.route.empty() || b.building != o.building || b.floor != o.floor || dist2(b.pos, o.pos) > 64.f) continue;
      o.yaw = std::atan2(b.pos.y - o.pos.y, b.pos.x - o.pos.x);
      if (i) continue;
      b.chatUntil = o.chatUntil = clock_ + 1.2f;
      b.chatWith = o.agent, o.chatWith = b.agent;
      b.quarrel = o.quarrel = false;
      b.yaw = std::atan2(o.pos.y - b.pos.y, o.pos.x - b.pos.x);
    }
  }
  // two who are falling out, if their bodies have come as near to each other as they are
  for (const Grudges::Quarrel& q : sim.grudges.quarrels) {
    const int i = sim.families.person(q.a).agent, j = sim.families.person(q.b).agent, c = i >= 0 ? slot_[(size_t)i] : -1, d = j >= 0 ? slot_[(size_t)j] : -1;
    if (c < 0 || d < 0) continue;
    Body &b = bodies_[(size_t)c], &o = bodies_[(size_t)d];
    if (b.held || o.held || b.building != o.building || b.floor != o.floor || dist2(b.pos, o.pos) > 25.f) continue;
    b.chatUntil = o.chatUntil = clock_ + 1.2f;
    b.chatWith = o.agent, o.chatWith = b.agent;
    b.quarrel = o.quarrel = true;
    b.walking = o.walking = false;
    b.yaw = std::atan2(o.pos.y - b.pos.y, o.pos.x - b.pos.x);
    o.yaw = std::atan2(b.pos.y - o.pos.y, b.pos.x - o.pos.x);
  }
}
