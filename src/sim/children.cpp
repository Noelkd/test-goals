#include "sim/children.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/util.h"
#include "sim/crowd.h"
#include "sim/sim.h"

// Room to stand in the street; an open shop door is not the street.
static bool street(const World& w, Vec2 p) { return !w.blocked(p.x, p.y, 0.3f) && w.insideOf(p.x, p.y) < 0; }

bool Children::outAt(const Sim& sim, PersonId id, float hour) {
  const float own = hashFloat((int)id, 1, 5501), small = sim.families.age(id) < 6.f ? 1.f : 0.f;  // not all on one stroke of the clock
  const float up = 7.f + own + small, down = 19.f + own - 1.5f * small, noon = 12.f + 0.5f * own;
  return hour >= up && hour < down && !(hour >= noon && hour < noon + 0.7f);
}

void Children::reset(const Sim& sim) {
  all_.clear();
  clock_ = 0;
  sync(sim, true);
}

Vec2 Children::step(const World& w, int home) const {
  const Building& b = w.buildings[(size_t)home];
  return {b.doorX + std::cos(b.rot) * 1.6f, b.doorY + std::sin(b.rot) * 1.6f};
}

Vec2 Children::roomSpot(const Sim& sim, const Child& c, uint32_t key) const {
  const Building& b = sim.world.buildings[(size_t)c.home];
  if (b.rooms.empty()) return {b.doorX, b.doorY};
  return sim.world.roomSpot(b, 0, key);
}

// Which doorstep the children of each home play at. The whole town is shared out at once, and for the day, so that it does
// not depend on where the player is.
void Children::group(const Sim& sim, int town) {
  const World& w = sim.world;
  std::map<int, int> kids;  // by home
  for (PersonId id : sim.families.living(town)) {
    const Person& p = sim.families.person(id);
    if (p.agent < 0 && p.home >= 0 && !sim.families.grown(id) && sim.families.age(id) >= kYoungest) ++kids[p.home];
  }
  struct Group { Vec2 spot; int size; };
  std::vector<Group> groups;
  for (const auto& [home, n] : kids) {  // neighbours play together where they can see each other's doors
    const Vec2 own = step(w, home);
    Group* with = nullptr;
    for (Group& g : groups)
      if (g.size + n <= kGroup && dist2(own, g.spot) < 30.f * 30.f && w.clearLine(own, g.spot)) {
        with = &g;
        break;
      }
    if (!with) with = &groups.emplace_back(Group{own, 0});
    with->size += n;
    spots_[home] = with->spot;
  }
}

// Who lives near the player now. Children who are already here keep on with what they were doing.
void Children::sync(const Sim& sim, bool fresh) {
  const World& w = sim.world;
  from_ = sim.player.pos, minute_ = sim.minute();
  if (fresh || sim.day() != day_) spots_.clear(), grouped_.clear();
  day_ = sim.day();
  std::unordered_map<PersonId, size_t> old;
  for (size_t i = 0; i < all_.size(); ++i) old[all_[i].id] = i;
  std::vector<Child> now;
  const float hour = (float)sim.hour() + (float)sim.minuteOfHour() / 60.f;
  for (const Settlement& s : w.settlements) {
    const Settlement& near = w.place(s.id, w.villageNear(s.id, from_));
    if (dist(near.center, from_) > near.radius * 1.5f + kRadius) continue;
    if (grouped_.insert(s.id).second) group(sim, s.id);
    for (PersonId id : sim.families.living(s.id)) {
      const Person& p = sim.families.person(id);
      if (p.agent >= 0 || p.home < 0 || sim.families.grown(id) || sim.families.age(id) < kYoungest) continue;
      const Building& b = w.buildings[(size_t)p.home];
      if (dist2({b.doorX, b.doorY}, from_) > kRadius * kRadius) continue;
      const auto it = old.find(id);
      if (it != old.end() && all_[it->second].home == p.home) {
        now.push_back(std::move(all_[it->second]));
        continue;
      }
      Child c;
      c.id = id, c.home = p.home;
      c.yaw = 6.2832f * hashFloat((int)id, 2, 5502);
      now.push_back(std::move(c));
    }
  }
  for (Child& c : now) {
    const bool known = old.count(c.id) && c.speed > 0 && !fresh;
    if (!known) {  // put where they would be by now
      c.spot = spots_[c.home];
      const bool out = outAt(sim, c.id, hour);
      c.building = out ? -1 : c.home;
      c.pos = out ? c.spot : roomSpot(sim, c, c.id);
      for (int t = 0; out && t < 6; ++t) {
        const float a = 6.2832f * hashFloat((int)c.id, t, 5503), r = 1.f + (kPlayground - 1.f) * hashFloat((int)c.id, t, 5504);
        const Vec2 q{c.spot.x + std::cos(a) * r, c.spot.y + std::sin(a) * r};
        if (w.clearLine(c.spot, q) && street(w, q)) {
          c.pos = q;
          break;
        }
      }
    } else if (c.building >= 0) {
      c.spot = spots_[c.home];  // those outdoors finish the day where they are
    }
  }
  all_ = std::move(now);
}

void Children::decide(const Sim& sim, Child& c) {
  const World& w = sim.world;
  const float hour = (float)sim.hour() + (float)sim.minuteOfHour() / 60.f;
  const Building& b = w.buildings[(size_t)c.home];
  const Vec2 door{b.doorX, b.doorY};
  const bool out = outAt(sim, c.id, hour);
  c.route.clear(), c.next = 0;
  c.talking = false;
  c.speed = kWalk;
  c.abed = c.building >= 0 && (hour >= 20.5f || hour < 6.5f);
  auto rnd = [&](int salt) { return hashFloat((int)c.id, (int)++dice_, 5505u + (uint32_t)salt); };
  if (out && c.building >= 0) {
    w.indoorRoute(b, c.pos, door, c.route);
    c.route.push_back(door);
    c.route.push_back(step(w, c.home));
    c.route.push_back(c.spot);
  } else if (!out && c.building < 0) {
    c.speed = kRun;  // called in to eat
    if (w.clearLine(c.pos, c.spot)) c.route.push_back(c.spot);
    c.route.push_back(step(w, c.home));
    c.route.push_back(door);
    w.indoorRoute(b, door, roomSpot(sim, c, c.id + (uint32_t)sim.day()), c.route);
  } else if (c.building >= 0) {  // about the room
    if (!c.abed && rnd(0) < 0.3f) w.indoorRoute(b, c.pos, roomSpot(sim, c, c.id * 31u + dice_), c.route);
    c.until = clock_ + 4.0 + 12.0 * rnd(1);
  } else {
    // a game lasts half an hour, and all who share the spot play it
    const int game = (int)(hash2((int)c.spot.x, (int)c.spot.y, (uint32_t)(sim.minute() / 30)) % 3u);
    Vec2 to = c.pos;
    if (game == 0) {  // heads together
      const float a = 6.2832f * hashFloat((int)c.id, 7, 5506);
      to = {c.spot.x + std::cos(a) * 1.1f, c.spot.y + std::sin(a) * 1.1f};
      c.talking = true;
      c.until = clock_ + 8.0 + 14.0 * rnd(2);
    } else {
      const float a = 6.2832f * rnd(3), r = kPlayground * std::sqrt(rnd(4));
      to = {c.spot.x + std::cos(a) * r, c.spot.y + std::sin(a) * r};
      c.speed = game == 1 || rnd(5) < 0.3f ? kRun * (0.8f + 0.2f * rnd(6)) : kWalk;
      c.until = clock_ + (game == 1 ? 0.5 + 2.0 * rnd(7) : 3.0 + 8.0 * rnd(7));
    }
    if (dist2(to, c.pos) > 0.25f && street(w, to)) {
      if (w.clearLine(c.pos, to)) c.route.push_back(to);
      else if (w.clearLine(c.pos, c.spot) && w.clearLine(c.spot, to)) c.route = {c.spot, to};
    }
  }
  if (!c.route.empty()) c.until = std::max(c.until, clock_);
}

void Children::walk(const Sim& sim, Child& c, float minutes) {
  const World& w = sim.world;
  float left = c.speed * minutes;
  c.walking = c.next < c.route.size();
  while (left > 0.f && c.next < c.route.size()) {
    const Vec2 t = c.route[c.next];
    const float d = dist(c.pos, t);
    if (d > 0.01f) c.yaw = std::atan2(t.y - c.pos.y, t.x - c.pos.x);
    if (d > left) {
      c.pos.x += (t.x - c.pos.x) / d * left, c.pos.y += (t.y - c.pos.y) / d * left;
      left = 0;
    } else {
      c.pos = t, left -= d, ++c.next;
    }
  }
  if (c.walking) c.building = w.insideOf(c.pos.x, c.pos.y) == c.home ? c.home : -1;
  if (c.walking && c.next >= c.route.size()) {
    c.route.clear(), c.next = 0;
    if (c.talking) c.yaw = std::atan2(c.spot.y - c.pos.y, c.spot.x - c.pos.x);
  }
}

void Children::update(const Sim& sim, const std::vector<Body>& people, float minutes) {
  if (minutes <= 0.f) return;
  clock_ += minutes;
  if (sim.day() != day_ || sim.minute() - minute_ >= 60 || dist2(sim.player.pos, from_) > 15.f * 15.f) sync(sim, false);
  const float hour = (float)sim.hour() + (float)sim.minuteOfHour() / 60.f;
  for (Child& c : all_) {
    if (c.next >= c.route.size() && (clock_ >= c.until || outAt(sim, c.id, hour) != (c.building < 0))) decide(sim, c);
    walk(sim, c, minutes);
    if (c.walking || c.building >= 0 || dist2(c.pos, sim.player.pos) > 40.f * 40.f) continue;
    // out of the way of others
    Vec2 push{0, 0};
    auto mind = [&](Vec2 o, float room) {
      const float d = dist(o, c.pos);
      if (d >= room) return;
      const float a = d > 0.01f ? 0.f : 6.2832f * hashFloat((int)c.id, 9, 5507);
      push.x += (d > 0.01f ? (c.pos.x - o.x) / d : std::cos(a)) * (room - d);
      push.y += (d > 0.01f ? (c.pos.y - o.y) / d : std::sin(a)) * (room - d);
    };
    mind(sim.player.pos, 0.9f);
    for (const Body& b : people)
      if (b.building < 0) mind(b.pos, 0.6f);
    for (const Child& o : all_)
      if (&o != &c && o.building < 0) mind(o.pos, 0.55f);
    const float len = std::hypot(push.x, push.y);
    if (len < 0.03f) continue;
    const float k = std::min(kWalk * minutes, len) / len;
    const Vec2 q{c.pos.x + push.x * k, c.pos.y + push.y * k};
    if (street(sim.world, q)) c.pos = q;
  }
}

const Child* Children::nearest(Vec2 p, float maxDist, int building, float* distOut) const {
  const Child* best = nullptr;
  float d2 = maxDist * maxDist;
  for (const Child& c : all_)
    if (!c.abed && c.building == building && dist2(c.pos, p) < d2) d2 = dist2(c.pos, p), best = &c;
  if (best && distOut) *distOut = std::sqrt(d2);
  return best;
}
