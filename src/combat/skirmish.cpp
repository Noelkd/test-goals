#include "combat/skirmish.h"

#include <algorithm>
#include <cmath>

// GUESS: distances, tempers and fines below are first guesses, to be tuned by playing.
namespace combat {

namespace {
constexpr float kSpotPlayer = 24.f;     // outlaws in the wild go for the player from here
constexpr float kWatchHears = 45.f;     // the watch comes running to a fight this near
constexpr float kGiveUp = 60.f;
constexpr float kRun = 3.7f, kStep = 1.7f, kFlee = 4.2f;  // m/s; the player walks 4.8 and sprints 9.2
constexpr float kKnockedOut = 40.f;     // seconds on the ground
constexpr float kBodyStays = 120.f;
constexpr int kAttackersAtOnce = 2;     // the rest circle, as it is no fun to be hit from all sides
constexpr float kBodyRadius = 0.28f;
constexpr float kPlayerToughness = 0.25f;  // the player shrugs off this share of every blow

int goodsOf(const Sim& sim, const char* id) {
  return sim.playerHas(sim.econ.index(id));
}

uint8_t weaponOf(const Sim& sim, const Agent& a, Side side) {
  const int tool = sim.jobs.occ(a.occ).tool;
  const std::string id = tool >= 0 ? sim.econ.def(tool).id : std::string();
  if (side == SIDE_law || id == "weapons") return WP_sword;
  if (side == SIDE_outlaw) return id == "horses" ? WP_sword : (id == "bows" ? WP_knife : WP_cudgel);
  return id == "knives" ? WP_knife : WP_fists;
}

// What somebody finds to hit a thief with: a blade they own or work with, or else a stout stick.
uint8_t armOf(const Sim& sim, const Agent& a) {
  const int tool = sim.jobs.occ(a.occ).tool;
  auto has = [&](const char* id) {
    const int res = sim.econ.index(id);
    if (res >= 0 && (res == tool || Sim::stored(a, res) >= 1.f)) return true;
    for (size_t k = 0; k < a.wear.size() && k < sim.econ.wants().size(); ++k)
      if (sim.econ.wants()[k] == res && a.wear[k] != Agent::kNoUse && a.wear[k] > 0) return true;
    return false;
  };
  return has("weapons") ? WP_sword : has("knives") ? WP_knife : WP_cudgel;
}
}  // namespace

bool clearLine(const World& w, const Vec2& a, const Vec2& b, int floorA, int floorB) {
  const float d = dist(a, b);
  const int n = (int)(d / 0.25f);
  for (int i = 1; i < n; ++i) {
    const Vec2 p = a + (b - a) * ((float)i / (float)n);
    floorA = w.floorAt(p.x, p.y, floorA);
    if (w.blocked(p.x, p.y, 0.05f, false, floorA)) return false;
  }
  return w.floorAt(b.x, b.y, floorA) == floorB;
}

// ============================================================ who is who

bool Skirmish::lawful(const Sim& sim, const Agent& a) const {
  const std::string& id = sim.jobs.at(a.job).id;
  return id == "police" || id == "army";
}

bool Skirmish::outlaw(const Sim& sim, const Agent& a) const { return sim.jobs.at(a.job).id == "bandits"; }

// An outlaw at large: at their pitch in the woods, or anywhere outside the towns.
bool Skirmish::lurking(const Sim& sim, const Agent& a, const Vec2& at, bool indoors) const {
  if (!a.alive || a.inCombat || indoors || a.activity == ACT_sleep || !outlaw(sim, a)) return false;
  const Settlement& s = sim.world.settlements[a.settlement];
  return dist(at, s.center) > s.radius * 1.1f && sim.world.villageAt(at.x, at.y) < 0;
}

int Skirmish::lurkingOutlaw(const Sim& sim, const Crowd& crowd, float maxDist, Vec2* at) const {
  int best = -1;
  float bd = maxDist;
  for (size_t i = 0; i < sim.agents.size(); ++i) {
    const Agent& a = sim.agents[i];
    if (!a.alive || !outlaw(sim, a)) continue;
    const Body* b = crowd.bodyOf((int)i);  // only those near the player can be seen; of the rest one has heard
    const Vec2 p = b ? b->pos : Vec2{a.x, a.y};
    const float d = dist(p, sim.player.pos);
    if (d >= bd || !lurking(sim, a, p, b ? b->building >= 0 : a.room >= 0)) continue;
    bd = d;
    best = (int)i;
    if (at) *at = p;
  }
  return best;
}

const Combatant* Skirmish::find(int agent) const {
  for (auto& c : them_)
    if (c.agent == agent) return &c;
  return nullptr;
}
Combatant* Skirmish::seek(int agent) { return const_cast<Combatant*>(static_cast<const Skirmish*>(this)->find(agent)); }

const Fighter* Skirmish::fighterOf(int who) const {
  if (who == kPlayer) return &me_;
  if (who <= kBeast) {
    for (const Beasts* k : beasts_)
      if (const Fighter* f = k->fighter(who)) return f;
    return nullptr;
  }
  const Combatant* c = find(who);
  return c ? &c->f : nullptr;
}
Fighter* Skirmish::fighterOf(int who) { return const_cast<Fighter*>(static_cast<const Skirmish*>(this)->fighterOf(who)); }

Fighter* Skirmish::villager(int agent) {
  Combatant* c = agent >= 0 ? seek(agent) : nullptr;
  return c ? &c->f : nullptr;
}

int Skirmish::hunterOf(int agent, Vec2 at) const {
  int best = kNobody;
  float bd = 1e9f;
  for (const Beasts* k : beasts_) {
    const int who = k->hunterOf(agent, at);
    const Fighter* f = who == kNobody ? nullptr : k->fighter(who);
    if (f && dist(f->pos, at) < bd) bd = dist(f->pos, at), best = who;
  }
  return best;
}

int Skirmish::threats() const {
  int n = 0;
  for (const Beasts* k : beasts_) n += k->threats();
  for (auto& c : them_)
    if (c.target == kPlayer && !c.fleeing && c.f.phase != PH_down) ++n;
  return n;
}

bool Skirmish::byAccident(Vec2 at) const {
  auto off = [&](Vec2 p) { return std::fabs(wrapAngle(std::atan2(p.y - me_.pos.y, p.x - me_.pos.x) - me_.yaw)); };
  const float aim = off(at), near = weapon(me_.weapon).reach + 1.f;  // a foe one step away counts as in reach
  auto foe = [&](const Fighter* f) { return f && f->phase != PH_down && dist(f->pos, me_.pos) < near && off(f->pos) <= aim; };
  for (const Combatant& c : them_) {
    if (c.f.phase == PH_down) continue;
    if (c.target == kPlayer && !c.fleeing && foe(&c.f)) return true;
    if (c.target <= kBeast && foe(fighterOf(c.target))) return true;  // an animal one saves somebody from
  }
  for (const Beasts* k : beasts_) {
    const int who = k->hunterOf(kPlayer, me_.pos);
    if (who != kNobody && foe(k->fighter(who))) return true;
  }
  return false;
}

float Skirmish::playerSpeed() const {
  switch (me_.phase) {
    case PH_block: return 0.55f;
    case PH_windup:
    case PH_swing: return 0.8f;
    case PH_stagger: return 0.4f;
    default: return 1.f;
  }
}

std::vector<Event> Skirmish::takeEvents() {
  std::vector<Event> e;
  e.swap(events_);
  return e;
}

std::vector<Clash> Skirmish::takeClashes() {
  std::vector<Clash> c;
  c.swap(clashes_);
  return c;
}

void Skirmish::clash(const Fighter& from, const Fighter& to, int victim, const Blow& b) {
  if (clashes_.size() >= 32) clashes_.erase(clashes_.begin());  // nobody is listening
  clashes_.push_back({from.pos + (to.pos - from.pos) * 0.6f, from.weapon, to.weapon, b.outcome, b.felled, victim});
}

// ============================================================ the player's weapon

bool Skirmish::owns(const Sim& sim, uint8_t id) {
  if (id == WP_cudgel) return true;  // a stout stick costs nothing
  if (id == WP_knife) return goodsOf(sim, "knives") > 0;
  if (id == WP_sword) return goodsOf(sim, "weapons") > 0;
  return id == WP_fists;
}

void Skirmish::nextWeapon(Sim& sim) {
  uint8_t w = sim.player.weapon;
  do w = (uint8_t)((w + 1) % WP_COUNT);
  while (!owns(sim, w));
  sim.player.weapon = w;
  if (me_.phase != PH_stagger && me_.phase != PH_down) me_.phase = PH_idle, me_.t = 0;
}

void Skirmish::drawWeapon(Sim& sim, bool drawn) {
  sim.player.weaponDrawn = drawn;
  if (!drawn && me_.phase != PH_stagger) me_.phase = PH_idle, me_.t = 0;
}

// ============================================================ joining and leaving

void Skirmish::reset(Sim& sim) {
  clashes_.clear();
  for (auto& a : sim.agents) a.inCombat = false;
  them_.clear();
  fallen_.clear();
  events_.clear();
  truce_.clear();
  me_ = Fighter{};
  hasLast_ = false;
  scan_ = 0;
  rng_ = Rng::fromSeed(sim.world.params.seed, 4711);
}

Combatant* Skirmish::engage(Sim& sim, Crowd& crowd, int agent, int target) {
  if (agent < 0 || agent >= (int)sim.agents.size() || !sim.agents[(size_t)agent].alive) return nullptr;
  if (Combatant* c = seek(agent)) {
    if (c->f.phase != PH_down) c->target = target;
    return c;
  }
  Agent& a = sim.agents[(size_t)agent];
  Combatant c;
  c.agent = agent;
  c.target = target;
  c.side = outlaw(sim, a) ? SIDE_outlaw : (lawful(sim, a) ? SIDE_law : SIDE_folk);
  const Body* b = crowd.bodyOf(agent);
  c.f.pos = b ? b->pos : Vec2{a.x, a.y};
  c.f.yaw = b ? b->yaw : a.yaw;
  c.f.floor = b ? b->floor : sim.floorOf(a);
  c.f.health = std::max(1.f, a.health);
  c.f.skill = std::clamp(a.skill + 8.f * (float)a.rank, 0.f, 100.f);
  c.f.weapon = weaponOf(sim, a, c.side);
  const bool serves = !sim.jobs.occ(a.occ).wears.empty();
  c.f.armour = serves ? 0.1f : 0.f;  // a padded coat at least
  if (serves || c.side != SIDE_folk) c.f.armour = std::max(c.f.armour, sim.arms.protects(sim, a));  // townsfolk keep theirs in the chest
  c.f.armour = 1.f - (1.f - c.f.armour) * sim.spared(a);  // a trinket brings luck
  c.fleeing = c.side == SIDE_folk;  // townsfolk are no fighters
  c.strafe = rng_.chance(0.5f) ? 1.f : -1.f;
  c.think = rng_.range(0.2f, 0.8f);
  a.inCombat = true;
  a.chatUntil = 0;
  a.chatWith = 0;
  a.lying = false;
  a.activity = ACT_walk;
  crowd.hold(sim, agent, c.f.pos, c.f.yaw, false, c.f.floor);
  them_.push_back(c);
  return &them_.back();
}

Combatant* Skirmish::goFor(Sim& sim, Crowd& crowd, int agent, int target) {
  Combatant* c = engage(sim, crowd, agent, target);
  if (!c || c->f.phase == PH_down) return nullptr;
  if (c->side == SIDE_folk && (c->fleeing || c->f.weapon == WP_fists)) c->f.weapon = armOf(sim, sim.agents[(size_t)agent]);
  c->fleeing = false;
  c->think = std::max(c->think, 0.6f);
  return c;
}

void Skirmish::release(Sim& sim, Crowd& crowd, Combatant& c) {
  Agent& a = sim.agents[(size_t)c.agent];
  a.inCombat = false;
  a.lying = false;
  crowd.letGo(c.agent);
  if (!a.alive) return;
  a.health = std::max(5.f, c.f.health);
  truce_[c.agent] = c.looted ? 1200.f : 20.f;
  if (a.moving || a.travelPhase != 0) return;  // they catch up with where they were going
  a.x = c.f.pos.x;
  a.y = c.f.pos.y;
  // they stand in the open now, whatever they were doing before
  a.loc = LOC_none;
  a.locBuilding = -1;
  a.room = -1;
  a.activity = ACT_idle;
  a.busyUntil = 0;
}

void Skirmish::endAll(Sim& sim, Crowd& crowd) {
  for (auto& c : them_) release(sim, crowd, c);
  them_.clear();
}

// ============================================================ the law

void Skirmish::crime(Sim& sim, int coins, const char* what) {
  const bool first = sim.player.bounty <= 0;
  sim.player.bounty += (float)coins;
  if (first) say(Event::Bad, util::fmt("%s! The watch wants you for it.", what));
}

void Skirmish::lookAround(Sim& sim, Crowd& crowd) {
  Player& pl = sim.player;
  const bool friendOfOutlaws = pl.job >= 0 && sim.jobs.at(pl.job).id == "bandits";
  const bool inside = pl.cave >= 0 || sim.world.insideOf(pl.pos.x, pl.pos.y) >= 0;
  // outlaws and animals in a fight nearby, for the watch to come running to
  std::vector<std::pair<int, Vec2>> trouble;
  for (auto& c : them_)
    if (c.side == SIDE_outlaw && c.f.phase != PH_down && !c.fleeing) trouble.push_back({c.agent, c.f.pos});
  for (auto& c : them_)
    if (c.target <= kBeast && c.f.phase != PH_down && fighterOf(c.target)) trouble.push_back({c.target, c.f.pos});

  std::vector<std::pair<int, int>> joining;  // agent, foe
  for (const Body& b : crowd.bodies()) {
    const Agent& a = sim.agents[(size_t)b.agent];
    if (!a.alive || a.inCombat || truce_.count(b.agent)) continue;
    const Vec2 p = b.pos;
    // whoever was called to a theft goes in after the thief as well
    if (pl.bounty >= 1.f && pl.cave < 0 && (inside || b.building >= 0) && sim.thefts.byPlayer(a) && dist(p, pl.pos) < 14.f) {
      say(Event::Bad, a.name + " of the watch comes for you: \"Put that down!\"");
      joining.push_back({b.agent, kPlayer});
      continue;
    }
    if (b.building >= 0) continue;
    const float d = dist(p, pl.pos);
    if (d > 150.f) continue;  // fights are always near the player
    if (!friendOfOutlaws && !inside && d < kSpotPlayer && lurking(sim, a, p, false)) {
      if (threats() == 0 && joining.empty()) say(Event::Warning, a.name + " bars your way: \"Your purse or your life!\"");
      joining.push_back({b.agent, kPlayer});
      continue;
    }
    if (!lawful(sim, a) || a.activity == ACT_sleep) continue;
    int foe = kNobody;
    float bd = kWatchHears;
    for (auto& t : trouble)
      if (dist(p, t.second) < bd) bd = dist(p, t.second), foe = t.first;
    if (foe == kNobody && pl.bounty >= 1.f && !inside && d < kWatchHears) foe = kPlayer;
    if (foe == kNobody) continue;
    say(foe == kPlayer ? Event::Bad : Event::Info,
        a.name + (foe == kPlayer ? " of the watch has recognised you!" : (foe <= kBeast ? " of the watch runs to help!" : " of the watch comes to your aid!")));
    joining.push_back({b.agent, foe});
  }
  for (auto& [who, foe] : joining) engage(sim, crowd, who, foe);
}

// Those who have seen somebody steal whom they bear a grudge already. The fights nobody could see are left to Thefts.
void Skirmish::thieves(Sim& sim, Crowd& crowd) {
  Thefts& t = sim.thefts;
  for (size_t i = 0; i < t.attacks.size();) {
    const Thefts::Attack f = t.attacks[i];
    const Agent& a = sim.agents[(size_t)f.who];
    const Body *b = crowd.bodyOf(f.who), *foe = f.thief == Thefts::kPlayer ? nullptr : crowd.bodyOf(f.thief);
    const bool mine = f.thief == Thefts::kPlayer;
    const bool here = a.alive && a.person == f.whoWas && !a.inCombat && b && !b->lying && dist(b->pos, sim.player.pos) < 150.f;
    if (here && (mine ? sim.player.cave < 0 : foe && !foe->lying && sim.agents[(size_t)f.thief].alive && dist(b->pos, foe->pos) < 25.f)) {
      if (mine) goFor(sim, crowd, f.who, kPlayer);
      else if (engage(sim, crowd, f.thief, f.who)) goFor(sim, crowd, f.who, f.thief);  // the thief runs
    } else if (!mine) {
      ++i;
      continue;
    }
    t.attacks.erase(t.attacks.begin() + (std::ptrdiff_t)i);
  }
  for (const Thefts::News& n : t.news)
    if (n.player || dist(n.at, sim.player.pos) < 40.f) say(n.level >= 2 ? Event::Bad : n.level == 1 ? Event::Warning : Event::Info, n.text);
  t.news.clear();
}

// ============================================================ moving and thinking

void Skirmish::walk(Sim& sim, Combatant& c, Vec2 dir, float speed, float dt) {
  const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
  if (len < 0.001f || speed <= 0.f) {
    c.f.vel = {0, 0};
    return;
  }
  const World& w = sim.world;
  const Vec2 old = c.f.pos;
  const Vec2 mv = dir * (speed * dt / len);
  const int floor = c.f.floor;
  const bool stuck = w.blocked(old.x, old.y, kBodyRadius, true, floor);
  auto ok = [&](float x, float y) { return w.heightAt(x, y) > 0.1f && (stuck || !w.blocked(x, y, kBodyRadius, true, w.floorAt(x, y, floor))); };
  // Along whatever is in the way (houses stand at any angle), by the smallest turn that is free.
  for (float turn : {0.f, 0.35f, -0.35f, 0.7f, -0.7f, 1.05f, -1.05f, 1.4f, -1.4f}) {
    const float cs = std::cos(turn), sn = std::sin(turn);
    const Vec2 to = old + Vec2{mv.x * cs - mv.y * sn, mv.x * sn + mv.y * cs} * (turn == 0.f ? 1.f : std::max(0.3f, cs));
    if (!ok(to.x, to.y)) continue;
    c.f.pos = to;
    break;
  }
  c.f.floor = w.floorAt(c.f.pos.x, c.f.pos.y, floor);
  c.f.vel = (c.f.pos - old) * (1.f / dt);
}

// The way across a room with furniture in it: steps of a fine grid from one point to another on the same floor.
static std::vector<Vec2> roundFurniture(const Building& b, Vec2 from, Vec2 to, int floor) {
  constexpr float kGrid = 0.2f;
  const Vec2 a = b.toLocal(from.x, from.y), z = b.toLocal(to.x, to.y);
  const int nu = (int)(b.w / kGrid) + 1, nv = (int)(b.d / kGrid) + 1;
  auto at = [&](int i) { return Vec2{-b.w * 0.5f + kGrid * (float)(i % nu), -b.d * 0.5f + kGrid * (float)(i / nu)}; };
  auto cell = [&](const Vec2& p) {
    return std::clamp((int)std::lround((p.y + b.d * 0.5f) / kGrid), 0, nv - 1) * nu + std::clamp((int)std::lround((p.x + b.w * 0.5f) / kGrid), 0, nu - 1);
  };
  const int start = cell(a), goal = cell(z);
  std::vector<int> next((size_t)(nu * nv), -1), todo{goal};  // from the goal, so that the links lead towards it
  next[(size_t)goal] = goal;
  for (size_t k = 0; k < todo.size() && next[(size_t)start] < 0; ++k)
    for (int d = 0; d < 4; ++d) {
      const int x = todo[k] % nu + (d == 0) - (d == 1), y = todo[k] / nu + (d == 2) - (d == 3), i = y * nu + x;
      if (x < 0 || y < 0 || x >= nu || y >= nv || next[(size_t)i] >= 0 || (i != start && blockedInside(b, at(i), kBodyRadius + 0.04f, true, floor))) continue;
      next[(size_t)i] = todo[k], todo.push_back(i);
    }
  std::vector<Vec2> way;
  if (next[(size_t)start] < 0) return way;
  for (int i = start; i != goal && way.size() < 40; i = next[(size_t)i]) way.push_back(b.toWorld(at(next[(size_t)i]).x, at(next[(size_t)i]).y));
  return way;
}

void Skirmish::think(Sim& sim, Combatant& c, float dt) {
  Fighter& f = c.f;
  const float skill = f.skill / 100.f;

  if (c.target <= kBeast && f.phase != PH_swing) {  // of a pack, the one that is nearest
    const int nearest = hunterOf(c.agent, f.pos);
    if (nearest != kNobody) c.target = nearest;
  }
  // whoever is gone or beaten is no target any more
  const Fighter* foe = c.target == kNobody ? nullptr : fighterOf(c.target);
  if (foe && (foe->phase == PH_down || dist(foe->pos, f.pos) > kGiveUp)) foe = nullptr;
  if (c.side == SIDE_law && c.target == kPlayer && sim.player.bounty < 1.f) foe = nullptr;
  if (c.target == kPlayer && sim.player.cave >= 0) foe = nullptr;  // they do not know where the player went
  if (!foe) {
    c.target = hunterOf(c.agent, f.pos);
    if (c.target != kNobody) foe = fighterOf(c.target);
    float bd = foe ? dist(foe->pos, f.pos) : 30.f;
    for (auto& o : them_) {
      const bool enemies = (c.side == SIDE_law && o.side == SIDE_outlaw) || (o.target == c.agent && !o.fleeing);
      if (!enemies || o.f.phase == PH_down || &o == &c) continue;
      if (dist(o.f.pos, f.pos) < bd) bd = dist(o.f.pos, f.pos), c.target = o.agent, foe = &o.f;
    }
    if (!foe) {
      endBlock(f);
      f.vel = {0, 0};
      c.bored += dt * 6.f;
      return;
    }
  }

  const Vec2 to = foe->pos - f.pos;
  const float d = std::max(0.01f, std::sqrt(to.x * to.x + to.y * to.y));
  Vec2 ahead = to * (1.f / d);
  const Vec2 side{-ahead.y, ahead.x};

  if (c.fleeing) {
    endBlock(f);
    f.yaw = std::atan2(-to.y, -to.x);
    walk(sim, c, ahead * -1.f + side * (0.35f * c.strafe), f.phase == PH_stagger ? 0.f : kFlee, dt);
    if (d > 35.f) c.bored = 1e9f;
    c.bored += dt;
    return;
  }
  c.bored = d < 6.f ? 0.f : c.bored + dt;

  // turn towards the foe, but not in the middle of a swing
  if (f.phase != PH_swing && f.phase != PH_stagger) {
    const float turn = wrapAngle(std::atan2(to.y, to.x) - f.yaw), most = 6.f * dt;
    f.yaw = wrapAngle(f.yaw + std::clamp(turn, -most, most));
  }

  const Weapon& w = weapon(f.weapon);
  // only so many go in at once
  int busy = 0;
  for (auto& o : them_)
    if (&o != &c && o.target == c.target && !o.fleeing && (o.f.phase == PH_windup || o.f.phase == PH_swing || o.f.phase == PH_recover)) ++busy;
  const bool myTurn = busy < kAttackersAtOnce || f.phase == PH_windup;
  const float want = myTurn ? w.reach * 0.88f : w.reach + 1.8f;

  // indoors, or after somebody who went in, the way may lead through doors and up the stairs
  bool roundabout = false;
  const World& world = sim.world;
  const int in = world.insideOf(foe->pos.x, foe->pos.y), from = world.insideOf(f.pos.x, f.pos.y);
  auto open = [&](const Vec2& p, int there, bool furniture = true) {
    const int n = 1 + (int)(dist(p, f.pos) / 0.06f);  // close together, or a door post goes unnoticed and they walk against it for ever
    int floor = f.floor;
    for (int i = 1; i <= n; ++i) {
      const Vec2 q = f.pos + (p - f.pos) * ((float)i / (float)n);
      floor = world.floorAt(q.x, q.y, floor);
      if (world.blocked(q.x, q.y, kBodyRadius + 0.02f, furniture, floor)) return false;
    }
    return floor == there;
  };
  // (somebody seen through a doorway can still have its post in front of them)
  if ((in >= 0 || from >= 0) && (!clearLine(world, f.pos, foe->pos, f.floor, foe->floor) || (d > want + 0.15f && !open(foe->pos, foe->floor)))) {
    const Building& b = world.buildings[(size_t)(from >= 0 ? from : in)];
    std::vector<Vec2> way;
    if (from >= 0 && in != from) world.indoorRoute(b, f.pos, {b.doorX, b.doorY}, way, f.floor);
    else if (dist(f.pos, {b.doorX, b.doorY}) < 4.f || from >= 0) world.indoorRoute(b, f.pos, foe->pos, way, f.floor, foe->floor);
    else way.push_back({b.doorX, b.doorY});
    // make for the furthest point of the way that they can walk straight to
    size_t to = way.size();
    int floor = f.floor;
    for (size_t k = 0; k < way.size() && k < 12; ++k) {
      floor = world.floorAt(way[k].x, way[k].y, floor);
      if (dist(way[k], f.pos) > 0.05f && (to == way.size() || open(way[k], floor))) to = k;
    }
    if (to < way.size() && from >= 0 && !open(way[to], f.floor) && open(way[to], f.floor, false))
      if (const std::vector<Vec2> steps = roundFurniture(b, f.pos, way[to], f.floor); !steps.empty()) {  // a bed or a table is in the way
        way = steps, to = 0;
        for (size_t k = 1; k < way.size(); ++k)
          if (open(way[k], f.floor)) to = k;
        if (dist(way[to], f.pos) < 0.05f) to = std::min(to + 1, way.size() - 1);
      }
    if (to < way.size()) ahead = (way[to] - f.pos) * (1.f / dist(way[to], f.pos)), roundabout = true;
  }

  // ---- feet
  Vec2 go{0, 0};
  float speed = kStep;
  if (roundabout) go = ahead, speed = kStep * 1.35f;
  else if (d > want + 0.15f) go = ahead, speed = d > want + 2.5f ? kRun : kStep * 1.35f;
  else if (d < want - 0.45f) go = ahead * -1.f;
  else go = side * c.strafe, speed = kStep * 0.5f;
  if (f.phase == PH_stagger) speed = 0;
  for (auto& o : them_) {  // keep out of each other's way
    if (&o == &c || o.f.phase == PH_down) continue;
    const Vec2 off = f.pos - o.f.pos;
    const float od = std::sqrt(off.x * off.x + off.y * off.y);
    if (od < 1.2f && od > 0.01f) go = go + off * (1.2f / od - 1.f);
  }
  walk(sim, c, go, speed, dt);

  // ---- guard: notice the swing, then pick a side
  const float foeOff = std::fabs(wrapAngle(std::atan2(-to.y, -to.x) - foe->yaw));
  const bool danger = (foe->phase == PH_windup || foe->phase == PH_swing) && d < weapon(foe->weapon).reach + 0.9f && foeOff < 1.4f;
  if (!danger) {
    c.noticed = false;
    c.react = rng_.range(0.42f, 0.60f) - 0.28f * skill;
    if (f.phase == PH_block) {
      endBlock(f);
      c.think = std::min(c.think, 0.05f + 0.25f * (1.f - skill));  // riposte
    }
  } else if (!c.noticed) {
    c.react -= dt;
    if (c.react <= 0.f) {
      c.noticed = true;
      // the greener they are, the likelier they swing back, or guess the wrong side
      if (f.phase != PH_windup || rng_.chance(0.35f + 0.5f * skill)) {
        const bool right = rng_.chance(0.35f + 0.5f * skill);
        startBlock(f, right ? blockFor(foe->dir) : (Dir)rng_.irange(0, DIR_COUNT - 1));
      }
    }
  }

  // ---- sword arm
  if (f.phase == PH_windup) {
    c.hold -= dt;
    if (c.hold <= 0.f && d < w.reach + 0.5f) releaseAttack(f);
    else if (c.hold < -2.5f) startBlock(f, f.dir), endBlock(f);  // they got away: lower it
    return;
  }
  if (f.phase != PH_idle) return;
  c.think -= dt;
  if (c.think > 0.f || !myTurn || d > w.reach + 0.6f) return;
  Dir dir = (Dir)rng_.irange(0, DIR_COUNT - 1);
  if (foe->phase == PH_block && dir == blockFor(foe->dir)) dir = (Dir)rng_.irange(0, DIR_COUNT - 1);  // seldom into the guard
  if (startAttack(f, dir)) {
    c.hold = w.windup + rng_.range(0.05f, 0.45f);
    c.think = rng_.range(0.7f, 1.9f) - 0.5f * skill;
    if (c.target <= kBeast) c.hold = w.windup, c.think *= 0.4f;  // no fencing with a wolf: strike as often as one can
    if (rng_.chance(0.3f)) c.strafe = -c.strafe;
  }
}

// ============================================================ blows

void Skirmish::felled(Sim& sim, Combatant& v, int by, bool blunt) {
  Agent& a = sim.agents[(size_t)v.agent];
  Player& pl = sim.player;
  const char* fate = blunt ? "is knocked out" : "falls dead";
  if (by == kPlayer) {
    if (v.side == SIDE_outlaw) {
      std::string got;
      const double coin = std::floor(a.coin);
      pl.coin += coin;
      a.coin -= (float)coin;
      if (coin > 0) got = util::fmt(" You take %d coins", (int)coin);
      const int weapons = sim.econ.index("weapons");
      if (v.f.weapon == WP_sword && weapons >= 0 && rng_.chance(0.5f)) {
        if ((int)pl.goods.size() < sim.econ.count()) pl.goods.resize((size_t)sim.econ.count(), 0);
        pl.goods[(size_t)weapons]++;
        got += got.empty() ? " You take a sword" : " and a sword";
      }
      Settlement& s = sim.world.settlements[a.settlement];
      const double reward = std::min(10.0, std::max(0.0, std::floor(s.treasury)));
      s.treasury -= reward;
      pl.coin += reward;
      s.safety = std::min(100.f, s.safety + 1.f);
      say(Event::Info, a.name + " " + fate + "." + got + (got.empty() ? "" : ".") +
                           (reward > 0 ? util::fmt(" %s pays you %d for ridding it of an outlaw.", s.name.c_str(), (int)reward) : ""));
    } else {
      say(Event::Bad, a.name + " " + fate + ".");
      crime(sim, blunt ? 20 : 80, blunt ? "Assault" : "Murder");
    }
  } else {
    say(Event::Info, a.name + " " + fate + ".");
  }
  v.looted = true;
  layLow(sim, v, blunt);
}

void Skirmish::mauled(Sim& sim, int agent, const std::string& by, bool killed) {
  Combatant* v = seek(agent);
  if (!v) return;
  say(killed ? Event::Bad : Event::Info, sim.agents[(size_t)agent].name + (killed ? " is killed by " : " is knocked down by ") + by + ".");
  layLow(sim, *v, !killed);
}

void Skirmish::layLow(Sim& sim, Combatant& v, bool blunt) {
  Agent& a = sim.agents[(size_t)v.agent];
  sim.thefts.struckDown(sim, v.agent), sim.rustlers.struckDown(sim, v.agent), sim.gold.struckDown(sim, v.agent);
  v.downFor = 0;
  v.f.vel = {0, 0};
  a.health = 0;
  if (blunt) {
    a.lying = true;
    return;
  }
  fallen_.push_back({v.f.pos, v.f.yaw, 0.f, v.agent, v.f.floor});
  sim.killAgent(a);
}

void Skirmish::playerSwing(Sim& sim, Crowd& crowd, float t0, float t1) {
  int hit = kNobody;
  float bd = 1e9f;
  for (const Body& b : crowd.bodies()) {
    if (!sim.agents[(size_t)b.agent].alive || std::fabs(b.pos.x - me_.pos.x) > 4.f || std::fabs(b.pos.y - me_.pos.y) > 4.f) continue;
    const Combatant* c = find(b.agent);
    if (c && c->f.phase == PH_down) continue;
    const bool enemy = c && (c->target == kPlayer || c->side == SIDE_outlaw);
    // never the watch that helps, nor those one comes to save from an animal
    if (!enemy && c && (c->side == SIDE_law || c->target <= kBeast)) continue;
    const Vec2 p = c ? c->f.pos : b.pos;
    if (!enemy && byAccident(p)) continue;
    if (dist(p, me_.pos) < bd && sweeps(me_, t0, t1, p) && clearLine(sim.world, me_.pos, p, me_.floor, c ? c->f.floor : b.floor)) bd = dist(p, me_.pos), hit = b.agent;
  }
  for (Beasts* k : beasts_)
    if (k->struck(sim, *this, me_, t0, t1, bd, events_)) return;
  if (hit == kNobody) return;
  const Combatant* before = find(hit);
  const bool wasEnemy = before && before->target == kPlayer && !before->fleeing;
  Combatant* c = engage(sim, crowd, hit, kPlayer);
  if (!c) return;
  const bool blunt = weapon(me_.weapon).blunt;
  const Blow b = strike(me_, c->f, rng_.f());
  clash(me_, c->f, hit, b);
  say(b.outcome == OUT_blocked ? Event::Blocked : Event::Hit);
  if (b.felled) {
    felled(sim, *c, kPlayer, blunt);
    return;
  }
  if (c->side != SIDE_outlaw && !wasEnemy) crime(sim, 10, "Assault");
  // a badly hurt fighter may lose heart; the law stands its ground
  if ((c->side == SIDE_outlaw || (c->side == SIDE_folk && wasEnemy)) && !c->fleeing && c->f.health < 25.f && rng_.chance(0.4f)) {
    c->fleeing = true;
    say(Event::Info, sim.agents[(size_t)hit].name + " has had enough and runs!");
  }
}

void Skirmish::npcSwing(Sim& sim, Combatant& c, float t0, float t1) {
  if (c.target <= kBeast) {
    for (Beasts* k : beasts_)
      if (k->fighter(c.target)) return k->struckBy(sim, *this, c.agent, c.f, c.target, t0, t1, events_);
    return;
  }
  Fighter* foe = fighterOf(c.target);
  if (!foe || foe->phase == PH_down || !sweeps(c.f, t0, t1, foe->pos) || !clearLine(sim.world, c.f.pos, foe->pos, c.f.floor, foe->floor)) return;
  const bool blunt = weapon(c.f.weapon).blunt;
  const Blow b = strike(c.f, *foe, rng_.f());
  clash(c.f, *foe, c.target, b);
  if (c.target == kPlayer) {
    say(b.outcome == OUT_blocked ? Event::Blocked : Event::Hurt);
    if (b.felled) downedBy_ = c.side;
  } else if (b.felled) {
    if (Combatant* v = seek(c.target)) felled(sim, *v, c.agent, blunt);
  }
}

// The player never dies: robbed or fined, they come round some hours later.
void Skirmish::playerDown(Sim& sim, Crowd& crowd, Side by) {
  Player& pl = sim.player;
  endAll(sim, crowd);
  std::string tale;
  if (by == SIDE_beast)
    for (Beasts* k : beasts_)
      if (tale.empty()) tale = k->beatPlayer(sim);
  for (Beasts* k : beasts_) k->calm();
  const Settlement& s = sim.world.settlements[(size_t)pl.settlement];
  const Building* wake = nullptr;
  if (by == SIDE_law) {
    const double fine = std::min(pl.coin, (double)pl.bounty);
    pl.coin -= fine;
    pl.bounty = 0;
    const bool stolen = sim.thefts.recover(sim) > 0;
    sim.world.settlements[(size_t)pl.settlement].treasury += fine;
    wake = sim.world.findGuildHall(pl.settlement, sim.jobs.index("police"));
    say(Event::Bad, util::fmt("The watch overpowers you. You wake outside the watch house, %d coins poorer, your fine paid.%s", (int)fine, stolen ? " What you stole has gone back." : ""));
  } else if (!tale.empty()) {
    wake = sim.world.findPublic(pl.settlement, "healer");
    say(Event::Bad, tale + " Someone has carried you to the healer in " + s.name + ".");
  } else if (by == SIDE_beast) {  // animals do not care for coins, but the healer does
    const double fee = std::min(std::floor(pl.coin), 10.0);
    pl.coin -= fee;
    sim.world.settlements[(size_t)pl.settlement].treasury += fee;
    wake = sim.world.findPublic(pl.settlement, "healer");
    say(Event::Bad, util::fmt("You are mauled and left for dead. A woodcutter has carried you to the healer in %s, who asks %d coins.", s.name.c_str(), (int)fee));
  } else if (by == SIDE_folk) {  // honest people: they want justice, not the purse
    wake = sim.world.findPublic(pl.settlement, "healer");
    say(Event::Bad, "They beat you senseless, and somebody has carried you to the healer in " + s.name + ". " + (sim.thefts.recover(sim) ? "What you stole is gone, your purse is not." : "Nobody has touched your purse."));
  } else {
    const double lost = std::floor(pl.coin * 0.5);
    pl.coin -= lost;
    wake = sim.world.findPublic(pl.settlement, "healer");
    say(Event::Bad, util::fmt("You are beaten senseless and robbed of %d coins. Someone has carried you to the healer in %s.", (int)lost, s.name.c_str()));
  }
  pl.pos = wake ? Vec2{wake->doorX, wake->doorY} : s.plaza;
  pl.floor = 0;
  pl.y = sim.world.groundAt(pl.pos.x, pl.pos.y);
  pl.cave = -1;
  pl.weaponDrawn = false;
  me_ = Fighter{};
  me_.pos = pl.pos;
  hasLast_ = false;
  sim.advance(360);  // six hours pass
  crowd.reset(sim);
  pl.health = 40.f;
}

// ============================================================ the clockwork

void Skirmish::step(Sim& sim, Crowd& crowd, float dt) {
  // the player's arm
  const float p0 = me_.t;
  const bool pSwing = me_.phase == PH_swing;
  advance(me_, dt);
  if (pSwing && !me_.struck) playerSwing(sim, crowd, p0, p0 + dt);

  for (size_t i = 0; i < them_.size(); ++i) {
    if (them_[i].f.phase == PH_down) {
      them_[i].downFor += dt;
      continue;
    }
    think(sim, them_[i], dt);
    const float t0 = them_[i].f.t;
    const bool swinging = them_[i].f.phase == PH_swing;
    advance(them_[i].f, dt);
    if (swinging && !them_[i].f.struck) npcSwing(sim, them_[i], t0, t0 + dt);
    if (me_.phase == PH_down) return;
  }
  for (Beasts* k : beasts_) {
    k->step(sim, crowd, *this, me_, dt, events_);
    if (me_.phase != PH_down) continue;
    downedBy_ = SIDE_beast;
    return;
  }
}

void Skirmish::update(Sim& sim, Crowd& crowd, const PlayerInput& in, float dt) {
  if (dt <= 0.f || sim.agents.empty()) return;
  Player& pl = sim.player;
  me_.vel = hasLast_ ? (pl.pos - lastPos_) * (1.f / dt) : Vec2{0, 0};
  if (dist(me_.vel, {0, 0}) > 15.f) me_.vel = {0, 0};  // moved by something other than their legs
  lastPos_ = pl.pos;
  hasLast_ = true;
  me_.pos = pl.pos;
  me_.yaw = pl.yaw;
  me_.floor = pl.floor;
  me_.health = pl.health;
  me_.skill = std::clamp(pl.skill, 0.f, 100.f);
  me_.armour = kPlayerToughness + (goodsOf(sim, "armour") > 0 ? 0.3f : 0.f);
  if (goodsOf(sim, "trinkets") > 0) me_.armour = 1.f - (1.f - me_.armour) * (1.f - Sim::kLuck);
  if (!owns(sim, pl.weapon)) pl.weapon = WP_cudgel;
  me_.weapon = pl.weapon;

  // orders
  if (in.attackPressed && !pl.weaponDrawn && threats() > 0) pl.weaponDrawn = true;
  if (pl.weaponDrawn) {
    if (in.blockHeld) startBlock(me_, in.dir);
    else endBlock(me_);
    wantSwing_ = in.attackPressed ? 0.25f : wantSwing_ - dt;
    if (wantSwing_ > 0.f && !in.blockHeld && startAttack(me_, in.dir)) wantSwing_ = 0.f;
    if (!in.attackHeld) releaseAttack(me_);
  }

  for (auto it = truce_.begin(); it != truce_.end();) it = (it->second -= dt) <= 0.f ? truce_.erase(it) : std::next(it);
  scan_ -= dt;
  if (scan_ <= 0.f) {
    scan_ = 0.25f;
    thieves(sim, crowd);
    lookAround(sim, crowd);
  }

  // short steps, so that a fast blade cannot jump over anybody
  const int n = std::max(1, (int)std::ceil(dt / (1.f / 60.f)));
  for (int i = 0; i < n && me_.phase != PH_down; ++i) step(sim, crowd, dt / (float)n);
  pl.health = me_.health;
  if (me_.phase == PH_down) {
    playerDown(sim, crowd, downedBy_);
    return;
  }

  // move the bodies one sees and let go of those who are done
  for (size_t i = 0; i < them_.size();) {
    Combatant& c = them_[i];
    Agent& a = sim.agents[(size_t)c.agent];
    const bool down = c.f.phase == PH_down;
    a.health = c.f.health;
    crowd.hold(sim, c.agent, c.f.pos, c.f.yaw, !down && c.f.vel.x * c.f.vel.x + c.f.vel.y * c.f.vel.y > 0.5f, c.f.floor);
    bool done = !a.alive || (!down && c.bored > 20.f);
    if (down && a.alive && c.downFor > kKnockedOut) {
      c.f.health = 20.f;
      done = true;
    }
    if (done) {
      release(sim, crowd, c);
      them_.erase(them_.begin() + (std::ptrdiff_t)i);
    } else {
      ++i;
    }
  }
  for (auto& b : fallen_) b.age += dt;
  fallen_.erase(std::remove_if(fallen_.begin(), fallen_.end(), [](const Fallen& b) { return b.age > kBodyStays; }), fallen_.end());
}

}  // namespace combat
