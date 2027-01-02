#include "sim/shows.h"

#include "core/tune.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kNotice = 22.f;       // how far off somebody on the square notices a show
constexpr float kPassing = 12.f;      // and somebody walking by
constexpr float kMinuteWalk = 87.f;   // see Sim::advanceMovement

// Hungry or tired people do not stop, and `limit` later they go.
bool atEase(const Agent& a, float limit) { return a.hunger < limit && a.thirst < limit && a.fatigue < limit + 5.f && a.warmth < limit && a.health > 40.f; }

bool passes(const Agent& a, Vec2 at) {
  Vec2 p{a.x, a.y};
  if (dist2(p, at) < kPassing * kPassing) return true;
  float left = kMinuteWalk;
  for (size_t i = (size_t)a.pathIdx; i < a.path.size() && left > 0.f; ++i) {
    left -= dist(p, a.path[i]);
    p = a.path[i];
    if (left > 0.f && dist2(p, at) < kPassing * kPassing) return true;
  }
  return false;
}
}  // namespace

int Show::listeners() const { return (int)guests.size() + (int)std::count_if(taken.begin(), taken.end(), [](int i) { return i >= 0; }); }

const Show* Shows::of(int performer) const {
  for (const Show& s : now)
    if (s.performer == performer) return &s;
  return nullptr;
}

float Shows::arrange(const World& w, Vec2 at, std::vector<Vec2>& seats) {
  auto free = [&](Vec2 p) { return !w.blocked(p.x, p.y, 0.4f) && !w.isWaterCell(w.toCell(p.x), w.toCell(p.y)); };
  seats.clear();
  float best = 0;
  std::vector<Vec2> here;
  for (int k = 0; k < 12; ++k) {
    const float yaw = 6.2832f * (float)k / 12.f;
    here.clear();
    for (int row = 0; row < 3; ++row) {
      const int n = 5 + 2 * row;
      const float r = 2.8f + 1.1f * (float)row;
      for (int i = 0; i < n; ++i) {  // from the middle outwards
        const float side = (float)((i + 1) / 2) * (i & 1 ? 1.f : -1.f), ang = yaw + side * 2.5f / (float)(n - 1);
        const Vec2 d{std::cos(ang), std::sin(ang)}, p{at.x + d.x * r, at.y + d.y * r};
        if (free(p) && free({at.x + d.x * r * 0.5f, at.y + d.y * r * 0.5f})) here.push_back(p);  // and nothing hides the performer
      }
    }
    if (here.size() > seats.size()) seats = here, best = yaw;
  }
  return best;
}

// Where a town has room for a performer and a crowd: round the square and at the crossings, those near the square first.
void Sim::findStages() {
  stages_.assign(world.settlements.size(), {});
  std::vector<Vec2> seats;
  for (size_t t = 0; t < world.settlements.size(); ++t) {
    const Settlement& s = world.settlements[t];
    std::vector<Vec2> places;
    const float r = squareRadius(s) * 0.7f;
    for (int k = 0; k < 6; ++k) places.push_back({s.plaza.x + std::cos(1.0472f * (float)k) * r, s.plaza.y + std::sin(1.0472f * (float)k) * r});
    std::vector<Vec2> corners;
    for (const StreetNode& n : s.streets)
      if (n.adj.size() >= 3 && dist2(n.p, s.plaza) > 1.f) corners.push_back(n.p);
    std::sort(corners.begin(), corners.end(), [&](const Vec2& a, const Vec2& b) { return dist2(a, s.plaza) < dist2(b, s.plaza); });
    places.insert(places.end(), corners.begin(), corners.end());
    const size_t most = 8 + (size_t)s.population / 150;
    for (const Vec2& p : places) {
      if (stages_[t].size() >= most) break;
      if (world.blocked(p.x, p.y, 0.5f)) continue;
      if (std::any_of(s.lanterns.begin(), s.lanterns.end(), [&](const StreetLantern& l) { return dist2(p, l.pos) < 2.5f * 2.5f; })) continue;
      if (std::any_of(stages_[t].begin(), stages_[t].end(), [&](const Vec2& q) { return dist2(p, q) < 18.f * 18.f; })) continue;  // each out of the other's way
      Shows::arrange(world, p, seats);
      if (seats.size() >= Shows::kRoom) stages_[t].push_back(p);
    }
  }
}

void Shows::leave(Sim& sim, Show& s, int agent, bool pleased) {
  Agent& a = sim.agents[(size_t)agent];
  std::replace(s.taken.begin(), s.taken.end(), agent, -1);
  s.guests.erase(std::remove(s.guests.begin(), s.guests.end(), agent), s.guests.end());
  if (a.listening != s.performer) return;  // went off by themselves
  a.listening = -1, a.seated = false;
  if (a.activity == ACT_listen) a.activity = a.moving ? ACT_walk : ACT_idle;
  Agent& p = sim.agents[(size_t)s.performer];
  if (!pleased || !a.alive || !p.alive || a.coin < 3.f || hashFloat(agent, s.from, 7702) > 0.35f + 0.4f * p.skill / 100.f) return;
  const float coin = std::min(0.5f, 0.1f + 0.01f * a.coin);
  a.coin -= coin;
  p.coin += coin;
  p.earned += coin;  // part of what they live on
  s.takings += coin;
}

void Shows::end(Sim& sim, Show& s, bool pleased) {
  std::vector<int> all = s.guests;
  for (int i : s.taken)
    if (i >= 0) all.push_back(i);
  for (int i : all) leave(sim, s, i, pleased);
  Agent& p = sim.agents[(size_t)s.performer];
  p.onStage = false;
  p.nextShow = sim.minute() + 10 + (int32_t)(hash64((uint64_t)s.performer * 131u + (uint64_t)s.from) % 10u);
  if (s.building < 0) p.moveOn = true;  // try another corner
}

void Shows::minute(Sim& sim) {
  const int32_t m = sim.minute();
  for (size_t k = 0; k < now.size();) {
    Show& s = now[k];
    Agent& p = sim.agents[(size_t)s.performer];
    const bool there = p.alive && p.onStage && p.loc == LOC_work && !p.moving && !p.inCombat && !p.spell && !p.hallDay && sim.onShift(p) &&
                       (s.building >= 0 ? p.workB == s.building : p.workB < 0 && dist2({p.x, p.y}, s.at) < 1.f);
    if (!there || m >= s.until || m < s.from - 60) {  // the last after the clock was set back
      end(sim, s, there && m >= s.until);
      now.erase(now.begin() + (std::ptrdiff_t)k);
      continue;
    }
    p.yaw = s.yaw;
    auto stays = [&](int i) {
      const Agent& a = sim.agents[(size_t)i];
      return a.listening == s.performer && a.alive && !a.inCombat && !a.spell && !sim.feuds.prisoner(a) && m < a.listenUntil && atEase(a, 82.f) && !sim.busySoon(a);
    };
    const std::vector<int> seated = s.taken, guests = s.guests;
    for (int i : seated)
      if (i >= 0 && !stays(i)) leave(sim, s, i, m >= sim.agents[(size_t)i].listenUntil);
    for (int i : guests) {
      const Agent& a = sim.agents[(size_t)i];
      if (!stays(i) || a.loc != LOC_tavern || a.moving || a.locBuilding != s.building) leave(sim, s, i, m >= a.listenUntil);
    }
    ++k;
  }
  begin(sim);
  if (!now.empty() && (!tune::sparse || m % 2 == 0)) gather(sim);
}

void Shows::begin(Sim& sim) {
  const int32_t m = sim.minute();
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  sim.sift(some, [&](const Agent& a) { return a.nextShow > m + 60 || (a.alive && a.loc == LOC_work && !a.moving && !a.onStage && sim.jobs.occ(a.occ).performs != PF_none); });
  for (const int i : some) {
    Agent& a = sim.agents[(size_t)i];
    const uint8_t act = sim.jobs.occ(a.occ).performs;
    if (act == PF_none || !a.alive || a.onStage || a.loc != LOC_work || a.moving || a.fetching || a.moveOn || a.hallDay || a.inCombat || a.spell || a.nextShow > m + 60) {
      if (a.nextShow > m + 60) a.nextShow = m;  // the clock was set back
      continue;
    }
    if (m < a.nextShow || !sim.onShift(a)) continue;
    Show s;
    s.performer = (int)i, s.town = a.settlement, s.building = a.workB, s.act = act, s.at = {a.x, a.y};
    if (a.workB >= 0) {
      const Building& b = sim.world.buildings[(size_t)a.workB];
      // one at a time; the others drink something meanwhile
      if (a.workAt != AT_tavern || b.rooms.empty() || std::any_of(now.begin(), now.end(), [&](const Show& o) { return o.building == a.workB; })) continue;
      const Room& r = b.rooms[0];
      const Vec2 mid = b.toWorld((r.u0 + r.u1) * 0.5f, (r.v0 + r.v1) * 0.5f);
      s.yaw = std::atan2(mid.y - a.y, mid.x - a.x);
    } else {
      s.yaw = arrange(sim.world, s.at, s.seats);
      if (s.seats.size() < kRoom) {  // no room here
        a.moveOn = true;
        continue;
      }
      s.taken.assign(s.seats.size(), -1);
    }
    s.from = m + 5;
    s.until = s.from + 45 + (int32_t)(hash64((uint64_t)i * 77u + (uint64_t)m) % 31u);
    a.onStage = true;
    a.yaw = s.yaw;
    now.push_back(std::move(s));
  }
}

// Who is free and comes past, or sits about, stops if it takes their fancy. A crowd draws a crowd.
void Shows::gather(Sim& sim) {
  const int32_t m = sim.minute();
  std::vector<std::vector<Show*>> of(sim.world.settlements.size());
  for (Show& s : now)
    if (m >= s.from - 2 && m < s.until - 10) of[(size_t)s.town].push_back(&s);
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  sim.sift(some, [&](const Agent& a) {
    if (of[a.settlement].empty() || !a.alive || a.fetching || a.listening >= 0 || a.onStage || a.listenAgain > m || a.chatUntil > m || a.travelPhase != 0) return false;
    const bool walking = a.moving && (a.moveTo == LOC_home || a.moveTo == LOC_tavern || a.moveTo == LOC_temple || (a.moveTo == LOC_plaza && a.moveBuilding < 0));
    const bool about = !a.moving && (a.loc == LOC_plaza || a.loc == LOC_tavern) && (a.activity == ACT_idle || a.activity == ACT_social);
    if ((!walking && !about) || a.inCombat || a.spell || a.aboard || sim.feuds.prisoner(a) || !atEase(a, 66.f) || sim.busySoon(a)) return false;
    return true;
  });
  for (const int i : some) {
    Agent& a = sim.agents[(size_t)i];
    for (Show* s : of[a.settlement]) {
      const bool inside = s->building >= 0;
      if (inside ? a.moving || a.loc != LOC_tavern || a.locBuilding != s->building
                 : (a.moving ? !passes(a, s->at) : a.loc != LOC_plaza || dist2({a.x, a.y}, s->at) > kNotice * kNotice)) continue;
      const float skill = sim.agents[(size_t)s->performer].skill / 100.f;
      const float draw = (a.moving ? 0.2f : 0.45f) + 0.25f * skill + 0.02f * (float)s->listeners();
      if (hashFloat((int)i, s->from * 31 + s->performer, 7701) > draw) continue;
      if (inside) {
        s->guests.push_back((int)i);
      } else {
        int seat = -1, seen = 0;  // the nearest of the first few that are free: the front fills up first
        float bd = 1e30f;
        for (size_t k = 0; k < s->seats.size() && seen < 4; ++k) {
          if (s->taken[k] >= 0) continue;
          ++seen;
          const float d = dist2(s->seats[k], {a.x, a.y});
          if (d < bd) bd = d, seat = (int)k;
        }
        if (seat < 0) continue;  // nothing to be seen from back there
        s->taken[(size_t)seat] = (int)i;
        a.seated = true;
        a.x = s->seats[(size_t)seat].x, a.y = s->seats[(size_t)seat].y;
        a.yaw = std::atan2(s->at.y - a.y, s->at.x - a.x);
      }
      a.listening = s->performer;
      a.activity = ACT_listen;
      a.listenUntil = std::min(s->until + 1, m + 15 + (int32_t)(hash64((uint64_t)i * 911u + (uint64_t)m) % 40u));
      a.listenAgain = m + 120;
      break;
    }
  }
}
