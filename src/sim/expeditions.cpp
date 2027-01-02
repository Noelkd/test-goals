#include "sim/expeditions.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"
#include "world/climbs.h"

namespace {
constexpr int kLateMeeting = 150, kLateGoing = 420;  // minutes, after which nobody waits any longer
constexpr int kLastOut = 15;              // o'clock: nobody starts to climb later
constexpr int kHome = 17 * 60 + 30;       // minute of the day when they want to be back in the camp
constexpr int kToBed = 22, kUp = 6;       // o'clock
constexpr int kBehind = 9;                // minutes between one climber and the next
constexpr int kCooking = 40, kLighting = 8, kMeal = 12;
constexpr float kWalk = 1.45f * 60.f;     // Sim::advanceMovement
constexpr float kFull = 250.f;            // Agent::kit of something new
constexpr float kShelfDays = 8.f;         // as in Sim::doWork: nobody looks for more while so much lies unsold at home

Vec2 polar(float r, float a) { return {std::cos(a) * r, std::sin(a) * r}; }

bool free(const Sim& sim, const Agent& a) {
  return a.alive && !a.fetching && !a.moving && !a.inCombat && !a.spell && !a.aboard && a.boat < 0 && !a.patrolDuty && !a.onStage && !a.seated && a.travelPhase == 0 && a.busyUntil <= sim.minute() &&
         a.calledOn <= sim.minute() && !sim.feuds.prisoner(a);
}

bool isStill(const Sim& sim, const Expeditions::Party& p, const Expeditions::Member& m) {
  const Agent& a = sim.agents[(size_t)m.agent];
  return a.alive && a.person == m.was && a.fetching && a.settlement == p.town;
}

void release(Agent& a) {
  if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_none;
  if (a.loc == LOC_errand) a.loc = LOC_none;
  a.faceLeg = -1;
  a.lying = false;
  a.activity = ACT_idle;
  a.fetching = false;
}

bool has(const Sim& sim, const Agent& a, const char* gear) { return Outfitters::carries(a, Outfitters::gearOf(sim, gear)); }

// A trade whose people own a tent.
bool camps(const Sim& sim, const Agent& a) {
  const std::vector<int>& kit = sim.jobs.occ(a.occ).kit;
  return std::find(kit.begin(), kit.end(), Outfitters::gearOf(sim, "tents")) != kit.end();
}

// Farmers of a town who have lost beasts to rustlers.
size_t guardsWanted(const Sim& sim, int town) {
  return (size_t)std::count_if(sim.rustlers.requests.begin(), sim.rustlers.requests.end(), [&](const Rustlers::Request& r) { return r.town == town; });
}

// The nearest point of the way: which leg (from way[leg] to the next), how far along it, and how far away.
struct Spot { size_t leg = 0; float t = 0, off = 1e9f; };
Spot nearest(const std::vector<Vec2>& way, Vec2 p) {
  Spot best;
  for (size_t i = 0; i + 1 < way.size(); ++i) {
    const Vec2 d = way[i + 1] - way[i];
    const float len2 = d.x * d.x + d.y * d.y;
    const float t = len2 > 1e-4f ? std::clamp(((p.x - way[i].x) * d.x + (p.y - way[i].y) * d.y) / len2, 0.f, 1.f) : 0.f;
    if (const float off = dist(p, way[i] + d * t); off < best.off) best = {i, t, off};
  }
  return best;
}

// The side of the fire where the tents stand: away from where the trail comes in and goes on.
float tentSide(const Expeditions::Party& p) {
  const Vec2 c = p.trail[p.camp], in = p.trail[p.camp > 0 ? p.camp - 1 : 0], on = p.trail[p.camp + 1];
  const float a = std::atan2(in.y - c.y, in.x - c.x), b = std::atan2(on.y - c.y, on.x - c.x);
  const Vec2 mid = polar(1.f, a) + polar(1.f, b);
  return std::hypot(mid.x, mid.y) > 0.3f ? std::atan2(-mid.y, -mid.x) : a + 1.5708f;
}
}  // namespace

void Expeditions::found(Sim&) {
  parties.clear(), pits.clear(), trails_.clear(), restUntil_.clear();
  tally = Tally{};
  last_ = -1;
}

const Expeditions::Party* Expeditions::of(const Agent& a) const {
  if (a.fetching)
    for (auto& p : parties)
      for (auto& m : p.who)
        if (m.agent == (int)a.id && m.was == a.person) return &p;
  return nullptr;
}

const Expeditions::Member* Expeditions::memberOf(const Agent& a) const {
  if (const Party* p = of(a))
    for (auto& m : p->who)
      if (m.agent == (int)a.id) return &m;
  return nullptr;
}

const Expeditions::Party* Expeditions::onTheTrail(const Agent& a) const {
  const Party* p = of(a);
  return p && p->stage != Party::Meeting ? p : nullptr;
}

bool Expeditions::inPlace(const Agent& a) const {
  const Member* m = a.moving ? nullptr : memberOf(a);
  return m && m->deed != Walks && m->deed != Waits && m->deed != Searches && m->deed != Climbs && m->deed != Forages;
}

bool Expeditions::sociable(const Agent& a) const {
  const Member* m = a.moving ? nullptr : memberOf(a);
  return m && m->deed == Sits;
}

bool Expeditions::equipped(const Sim& sim, const std::vector<const Agent*>& who) {
  for (const char* gear : {"tents", "spade", "tinderbox"})
    if (std::none_of(who.begin(), who.end(), [&](const Agent* a) { return has(sim, *a, gear); })) return false;
  return !who.empty();
}

std::string Expeditions::text(const Sim& sim, const Agent& a) const {
  const Party* p = of(a);
  if (!p) return {};
  const Member& m = *memberOf(a);
  const bool gorge = sim.world.climbs[(size_t)p->site].gorge;
  if (p->stage == Party::Meeting) return "meeting the others for an expedition";
  if (p->stage == Party::Going) return "walking to the mountains with a tent";
  if (p->stage == Party::Returning) return "walking home from the mountains";
  if (a.onRock()) return gorge ? "climbing in the wall of a gorge" : "climbing a mountain face";
  switch (m.deed) {
    case Pitches: return "pitching a tent";
    case Digs: return "digging a pit for the camp fire";
    case Gathers: return "gathering wood for the camp fire";
    case Lights: return "lighting the camp fire";
    case Cooks: return "cooking over the camp fire";
    case Eats: return "eating by the camp fire";
    case Sleeps: return "sleeping in the camp";
    case Searches: return m.climber ? (gorge ? "looking for old treasure deep in a gorge" : "looking for old graves high in the mountains") : "looking for old graves and lost treasure";
    case Packs: return "striking camp";
    case Forages: return "gathering wild food for the pot";
    default: return "resting in the camp";
  }
}

// ============================================================ places

bool Expeditions::route(const World& w, const Party& p, Vec2 from, Vec2 to, std::vector<Vec2>& way, int& face) {
  face = -1;
  const Spot a = nearest(p.trail, from), b = nearest(p.trail, to);
  if (a.off > 60.f) return false;
  const Vec2 fire = p.trail[p.camp];
  Vec2 last = from;
  auto go = [&](Vec2 q) {  // round the fire, not through it
    const Vec2 d = q - last;
    const float len = std::max(0.01f, std::hypot(d.x, d.y)), t = std::clamp(((fire.x - last.x) * d.x + (fire.y - last.y) * d.y) / (len * len), 0.f, 1.f);
    if (t > 0.f && t < 1.f && dist(last + d * t, fire) < 1.2f) {
      const float side = (d.x * (fire.y - last.y) - d.y * (fire.x - last.x)) > 0.f ? 1.f : -1.f;
      way.push_back({fire.x + d.y / len * 2.f * side, fire.y - d.x / len * 2.f * side});
    }
    if (dist(last, q) > 1.f && inFace(p, w, (last + q) * 0.5f)) face = (int)way.size();
    way.push_back(q), last = q;
  };
  const float pa = (float)a.leg + a.t, pb = (float)b.leg + b.t;
  const bool across = std::min(pa, pb) < (float)p.near + 0.98f && std::max(pa, pb) > (float)p.near + 0.02f;  // some of it is in the face
  if (across || dist(from, to) > 25.f) {
    if (pb > pa) {
      for (size_t i = a.leg + 1; i <= b.leg; ++i)
        if (i != p.camp) go(p.trail[i]);
    } else {
      for (size_t i = a.leg + 1; i-- > b.leg + 1;)
        if (i != p.camp) go(p.trail[i]);
    }
  }
  go(to);
  return true;
}

bool Expeditions::inFace(const Party& p, const World& w, Vec2 at, Vec2* up) {
  const Vec2 a = p.trail[p.near], b = p.trail[p.near + 1], d = b - a;
  const float len = std::max(0.1f, std::hypot(d.x, d.y)), along = ((at.x - a.x) * d.x + (at.y - a.y) * d.y) / len, aside = std::fabs((at.x - a.x) * d.y - (at.y - a.y) * d.x) / len;
  if (along < 0.2f || along > len - 0.2f || aside > 2.5f) return false;
  if (up) *up = d * ((w.surfaceAt(b.x, b.y) > w.surfaceAt(a.x, a.y) ? 1.f : -1.f) / len);
  return true;
}

float Expeditions::climbPace(const World& w, const Party& p) const {
  const Vec2 a = p.trail[p.near], b = p.trail[p.near + 1];
  const float run = dist(a, b);
  return rules.climb * run / std::hypot(run, w.surfaceAt(a.x, a.y) - w.surfaceAt(b.x, b.y));
}

float Expeditions::facing(const World& w, const Party& p) {
  const Vec2 a = p.trail[p.near], b = p.trail[p.near + 1];
  const float s = w.surfaceAt(b.x, b.y) > w.surfaceAt(a.x, a.y) ? 1.f : -1.f;
  return std::atan2(s * (b.y - a.y), s * (b.x - a.x));
}

Vec2 Expeditions::tentAt(const World&, const Party& p, int k) { return p.trail[p.camp] + polar(4.4f, tentSide(p) + ((float)k - 0.5f * (float)(p.tents - 1)) * 0.85f); }

int Expeditions::bedIn(const Party& p, size_t member) { return (int)member / 2 < p.tents ? (int)member / 2 : -1; }

Vec2 Expeditions::placeAt(const World& w, const Party& p, size_t i, uint8_t deed, float* yaw) {
  const Vec2 fire = p.trail[p.camp];
  const float back = tentSide(p), front = back + 3.14159f;
  Vec2 at, look = fire;
  const int tent = std::min((int)p.pitched, std::max(0, p.tents - 1));
  switch (deed) {
    case Pitches: case Packs: {
      const Vec2 t = tentAt(w, p, deed == Packs ? std::min((int)i, std::max(0, p.tents - 1)) : tent);
      const float a = std::atan2(t.y - fire.y, t.x - fire.x);
      at = t + polar(1.55f, a + (i & 1 ? 1.5708f : -1.5708f)), look = t;
      break;
    }
    case Digs: case Lights: at = fire + polar(1.05f, front); break;
    case Cooks: at = fire + polar(1.1f, front + 1.1f); break;
    case Gathers: {  // where the ground lets them
      at = fire + polar(12.f, front);
      for (int k = 0; k < 8; ++k)
        if (const Vec2 q = fire + polar(11.f + 1.5f * (float)i, front + 0.785f * (float)((k + 2 * (int)i) % 8)); climbs::uneven(w, q, 1.5f) < 1.5f && std::fabs(w.surfaceAt(q.x, q.y) - w.surfaceAt(fire.x, fire.y)) < 6.f) {
          at = q;
          break;
        }
      look = at + (at - fire);
      break;
    }
    case Sleeps: {
      const int bed = bedIn(p, i);
      if (bed >= 0) {  // the head at the open side of the tent
        const Vec2 t = tentAt(w, p, bed);
        const float a = std::atan2(t.y - fire.y, t.x - fire.x);
        const bool alone = i % 2 == 0 && i + 1 >= p.who.size();
        at = t + polar(-0.75f, a) + polar(alone ? 0.f : (i & 1 ? 0.45f : -0.45f), a + 1.5708f), look = t + polar(3.f, a) + (at - t);
      } else {
        at = fire + polar(3.3f, front + 0.6f * (float)i);
      }
      break;
    }
    default: at = fire + polar(1.9f, front + ((float)i - 0.5f * (float)(p.who.size() - 1)) * 0.95f); break;
  }
  if (yaw) *yaw = std::atan2(look.y - at.y, look.x - at.x);
  return at;
}

const std::vector<Vec2>* Expeditions::trailTo(Sim& sim, int town, int site) {
  const auto [it, fresh] = trails_.try_emplace({town, site});
  if (fresh) {
    const ClimbSite& c = sim.world.climbs[(size_t)site];
    const Settlement& s = sim.world.settlements[(size_t)town];
    Vec2 gate = s.plaza;
    float best = 1e30f;
    for (const Vec2& g : sim.gates_[(size_t)town])
      if (dist(g, c.camp) < best) best = dist(g, c.camp), gate = g;
    if (best < 1e29f) climbs::trail(sim.world, gate, c.camp, rules.furthest, it->second);
  }
  return it->second.empty() ? nullptr : &it->second;
}

// ============================================================ setting out

// In the morning: who goes, with whom, and where to.
void Expeditions::muster(Sim& sim) {
  pits.erase(std::remove_if(pits.begin(), pits.end(), [&](const Pit& q) { return sim.day() - q.day > rules.cold; }), pits.end());
  if (sim.season() == 3) return;  // the passes are snowed up
  std::vector<std::vector<Agent*>> ready(sim.world.settlements.size());
  for (Agent& a : sim.agents) {
    if (!camps(sim, a) || !free(sim, a) || a.health < 70.f || a.fatigue > 65.f || a.hallDay) continue;
    const Task* t = sim.taskOf(a);
    if (!t || !t->trip) continue;
    if (const auto r = restUntil_.find(a.person); r != restUntil_.end() && r->second > sim.day()) continue;
    ready[a.settlement].push_back(&a);
  }
  for (size_t t = 0; t < ready.size(); ++t) {
    std::vector<Agent*>& all = ready[t];
    // some stay for the farmers who look for a guard, or soon will: those of the lowest rank, as in Rustlers::hire
    std::stable_sort(all.begin(), all.end(), [](const Agent* a, const Agent* b) { return a->rank > b->rank; });
    all.resize(all.size() - std::min(all.size(), guardsWanted(sim, (int)t)));
    while (!all.empty()) {
      std::vector<Agent*> who{all[0]};
      all.erase(all.begin());
      for (size_t i = 0; i < all.size() && who.size() < rules.most;) {
        const bool fine = std::none_of(who.begin(), who.end(), [&](const Agent* a) { return sim.grudges.between(a->person, all[i]->person); });
        if (fine) who.push_back(all[i]), all.erase(all.begin() + (std::ptrdiff_t)i);
        else ++i;
      }
      if (!equipped(sim, {who.begin(), who.end()})) continue;  // a day out will do
      if (!start(sim, (int)t, who)) break;
    }
  }
}

bool Expeditions::start(Sim& sim, int town, const std::vector<Agent*>& who) {
  const Settlement& s = sim.world.settlements[(size_t)town];
  std::vector<std::pair<float, int>> sites;
  for (size_t i = 0; i < sim.world.climbs.size(); ++i) {
    const float d = dist(sim.world.climbs[i].camp, s.center);
    if (d < rules.furthest && sim.hoards.atRock((int)i) > 0.f && std::none_of(parties.begin(), parties.end(), [&](const Party& p) { return p.site == (int)i; })) sites.push_back({d + 2500.f * hashFloat((int)i, sim.day(), 9711), (int)i});
  }
  std::sort(sites.begin(), sites.end());
  const std::vector<Vec2>* way = nullptr;
  int site = -1;
  for (size_t k = 0; k < sites.size() && k < 6 && !way; ++k) way = trailTo(sim, town, site = sites[k].second);
  if (!way) return false;
  const ClimbSite& c = sim.world.climbs[(size_t)site];
  Party p;
  p.town = town, p.site = site, p.began = p.since = sim.minute();
  p.trail = *way;
  p.camp = p.trail.size() - 1;
  p.trail.insert(p.trail.end(), c.way.begin() + 1, c.way.end());
  p.near = p.trail.size();
  p.trail.push_back(c.gorge ? c.top : c.foot), p.trail.push_back(c.gorge ? c.foot : c.top), p.trail.push_back(c.beyond);
  bool rope = false, full = true;
  const int pack = Outfitters::gearOf(sim, "food_pack");
  int tents = 0;
  for (const Agent* a : who) {
    rope |= has(sim, *a, "rope"), p.pot |= has(sim, *a, "cauldron"), tents += has(sim, *a, "tents");
    full &= Outfitters::carries(*a, pack) && (float)a->kit[(size_t)pack] > kFull * 0.6f;  // somebody new to the trade has no kit at all
  }
  p.tents = std::min(tents, ((int)who.size() + 1) / 2);
  p.homeOn = sim.day() + (full ? 2 : 1);  // who eats for longer stays longer
  for (Agent* a : who) {
    Member m;
    m.agent = (int)a->id, m.was = a->person, m.climber = rope && has(sim, *a, "climbing_hooks");
    p.who.push_back(m);
    a->fetching = true;
  }
  std::stable_sort(p.who.begin(), p.who.end(), [](const Member& a, const Member& b) { return a.climber > b.climber; });
  for (Member& m : p.who) {
    Agent& a = sim.agents[(size_t)m.agent];
    a.errandAt = p.trail[0];
    if (a.loc == LOC_errand) a.loc = LOC_none;
    sim.sendOff(a, -1);
  }
  ++tally.parties, tally.people += (int)p.who.size();
  parties.push_back(std::move(p));
  return true;
}

// ============================================================ out there

void Expeditions::walkTo(Sim& sim, Party& p, size_t member, Vec2 to) {
  Member& m = p.who[member];
  Agent& a = sim.agents[(size_t)m.agent];
  m.here = false;
  if (!a.moving && dist2({a.x, a.y}, to) < 0.04f) {
    m.here = true;
    return;
  }
  const Vec2 from{a.x, a.y};
  std::vector<Vec2> way{from};
  if (!route(sim.world, p, from, to, way, a.faceLeg)) way.push_back(to);
  a.path = std::move(way), a.pathIdx = 0;
  a.faceDrag = kWalk / climbPace(sim.world, p);
  a.moving = true, a.moveTo = LOC_errand, a.moveBuilding = -1;
  a.errandAt = to;
  a.loc = LOC_none, a.locBuilding = -1, a.room = -1, a.lying = false;
  a.activity = ACT_walk;
  a.busyUntil = sim.minute();
}

void Expeditions::enter(Sim& sim, Party& p, uint8_t stage) {
  p.stage = stage, p.since = sim.minute();
  const int day = sim.day() * Sim::kMinutesPerDay;
  int minutes = 0;  // to get back over the face
  if (stage == Party::Outing) {
    const Vec2 a = p.trail[p.near], b = p.trail[p.near + 1];
    minutes = (int)(dist(a, b) / climbPace(sim.world, p)) + kBehind * (int)p.who.size() + 15;
    const bool last = sim.day() >= p.homeOn;
    p.turned = false;
    p.back = last ? sim.minute() + minutes + 45 : std::max(sim.minute() + 30, day + kHome - minutes);
  }
  const bool climb = stage == Party::Outing && p.back - sim.minute() > minutes + 15;
  if (stage == Party::Outing && !climb && sim.day() < p.homeOn) p.back = std::max(sim.minute() + 30, day + kHome - 20);
  for (size_t i = 0; i < p.who.size(); ++i) {
    Member& m = p.who[i];
    m.next = 0;
    switch (stage) {
      case Party::Going: m.deed = Waits, walkTo(sim, p, i, placeAt(sim.world, p, i, Waits)); break;
      case Party::Outing:
        m.deed = m.climber && climb ? Climbs : i + 1 == p.who.size() && p.greens < potFull(sim, p) ? Forages : Searches;
        m.next = m.deed == Climbs ? sim.minute() + kBehind * (int32_t)i : sim.minute();
        break;
      case Party::Night: m.deed = Sleeps, walkTo(sim, p, i, placeAt(sim.world, p, i, Sleeps)); break;
      case Party::Packing: m.deed = Packs, walkTo(sim, p, i, placeAt(sim.world, p, i, Packs)); break;
      case Party::Returning: m.deed = Walks, walkTo(sim, p, i, p.trail[0]); break;
      default: m.deed = Sits, walkTo(sim, p, i, placeAt(sim.world, p, i, Sits)); break;
    }
  }
}

// Minutes of looking for things worth selling, the same work as on a day out (Sim::doWork).
void Expeditions::search(Sim& sim, Agent& a, int site, float share) {
  if (const Task* t = sim.taskOf(a); !t || !t->trip) return;
  const float eff = (0.72f + 0.28f * a.skill / 100.f) * sim.outfitters.tripFactor(sim, a) * share;
  const float effort = eff / 480.f;
  a.labour += effort / std::max(0.1f, share);
  for (auto& out : sim.outputsOf(a)) {
    if (sim.econ.def(out.res).service || Sim::stored(a, out.res) >= out.qty * kShelfDays) continue;
    const float q = out.res == sim.jobs.occ(a.occ).unearths ? sim.hoards.takeRock(site, out.qty * effort) : out.qty * effort;
    Sim::stow(a, out.res, q);
    sim.world.settlements[a.settlement].supplyToday[(size_t)out.res] += q;
    a.offered += effort;
    tally.finds += q;
  }
  a.skill = std::min(100.f, a.skill + (a.skill < 85.f ? 0.006f : 0.002f));
  a.standing += 0.044f;
  a.purpose = std::min(100.f, a.purpose + 0.05f);
}

float Expeditions::potFull(const Sim& sim, const Party& p) {
  if (!p.pot) return 0.f;
  for (int r = 0; r < sim.econ.count(); ++r)
    if (const ResourceDef& d = sim.econ.def(r); !d.plants.empty() && d.grows != "water" && d.foodValue() > 0 && d.inSeason(sim.month())) return 2.f * sim.econ.mealFoodUnits * (float)p.who.size();
  return 0.f;
}

void Expeditions::outing(Sim& sim, Party& p) {
  const int32_t m = sim.minute();
  const World& w = sim.world;
  if (!p.turned && m >= p.back) {
    p.turned = true;
    int turn = 0;
    for (Member& k : p.who) k.next = k.deed == Climbs || k.climber ? m + kBehind * turn++ : m;
  }
  for (size_t i = 0; i < p.who.size(); ++i) {
    Member& k = p.who[i];
    Agent& a = sim.agents[(size_t)k.agent];
    if (a.onRock()) {
      if (!p.roped) p.roped = true;
      tally.metres += rules.climb;
      search(sim, a, p.site, rules.finds);
      continue;
    }
    if (a.moving) continue;
    if (p.turned) {
      if (k.deed == Sits) {
        a.activity = ACT_rest;
      } else if (m >= k.next) {
        k.deed = Sits;
        walkTo(sim, p, i, placeAt(w, p, i, Sits));
      }
      continue;
    }
    if (k.deed == Climbs) {
      if (m < k.next) continue;
      if (dist2({a.x, a.y}, p.trail.back()) > 25.f * 25.f || nearest(p.trail, {a.x, a.y}).leg <= p.near) {
        walkTo(sim, p, i, p.trail.back());
      } else {
        k.deed = Searches, k.next = m + 1;
        ++tally.climbs;
      }
      continue;
    }
    if (m >= k.next && k.next > 0) {  // on to another spot
      const bool over = nearest(p.trail, {a.x, a.y}).leg > p.near;
      const Vec2 mid = over ? p.trail.back() : p.trail[p.camp];
      Vec2 to = mid;
      for (int t = 0; t < 12; ++t) {
        const Vec2 q = mid + polar(over ? 1.5f + 3.5f * hashFloat(k.agent, m + t, 9712) : 14.f + 30.f * hashFloat(k.agent, m + t, 9713), 6.2832f * hashFloat(k.agent, m + t, 9714));
        const float rise = std::fabs(w.surfaceAt(q.x, q.y) - w.surfaceAt(mid.x, mid.y));
        if (climbs::uneven(w, q, 1.5f) > 1.8f || rise > climbs::kSteepWalk * dist(q, mid) || inFace(p, w, q) || nearest(p.trail, q).leg == p.near) continue;
        to = q;
        break;
      }
      walkTo(sim, p, i, to);
      k.next = m + 15 + (int)(20.f * hashFloat(k.agent, m, 9715));
      continue;
    }
    a.activity = ACT_work;
    if (k.deed == Forages) {
      const float q = 1.f / rules.forage;
      p.greens += q, tally.greens += q, sim.dayFoodProd_ += q;
      if (p.greens >= potFull(sim, p)) k.deed = Searches;
      continue;
    }
    search(sim, a, p.site, rules.finds);
  }
}

void Expeditions::step(Sim& sim, Party& p, bool& over) {
  const int32_t m = sim.minute();
  const int h = sim.hour();
  for (size_t i = 0; i < p.who.size();) {
    Agent& a = sim.agents[(size_t)p.who[i].agent];
    const bool still = isStill(sim, p, p.who[i]);
    if (still && !a.inCombat && !a.spell && a.health > 15.f) {  // who takes up another trade does so once they are home
      ++i;
      continue;
    }
    if (still) release(a);
    ++tally.lost;
    p.who.erase(p.who.begin() + (std::ptrdiff_t)i);
  }
  if (p.who.empty()) {
    if (p.dug > 0.5f) pits.push_back({p.trail[p.camp], sim.day()});
    over = true;
    return;
  }
  bool all = true;
  for (size_t i = 0; i < p.who.size(); ++i) {
    Member& k = p.who[i];
    Agent& a = sim.agents[(size_t)k.agent];
    if (!a.moving && a.loc == LOC_errand) k.here = true;
    all &= k.here && !a.moving;
    if (p.stage == Party::Meeting || p.stage == Party::Going || p.stage == Party::Returning) {
      if (a.hunger > 70.f && !a.moving) sim.eatOutside(a);
      continue;
    }
    if (a.moving) continue;
    if (k.deed != Searches && k.deed != Climbs && k.deed != Forages) {
      float yaw = a.yaw;
      placeAt(sim.world, p, i, k.deed, &yaw);
      a.yaw = yaw;
    }
    a.warmth = std::max(0.f, a.warmth - (p.lit || k.deed == Sleeps ? 0.5f : 0.1f));  // by the fire, and under the blankets
    a.belonging = std::min(100.f, a.belonging + (p.who.size() > 1 ? 0.06f : 0.02f));
    a.thirst = std::min(a.thirst, has(sim, a, "waterskin") ? 25.f : 60.f);  // from a spring nearby, or out of the skin
  }
  // somebody does a piece of work that is `need` minutes for one
  auto works = [&](size_t i, uint8_t deed, float& done, float most, int need) {
    Member& k = p.who[i];
    const Agent& a = sim.agents[(size_t)k.agent];
    if (k.deed != deed) k.deed = deed, walkTo(sim, p, i, placeAt(sim.world, p, i, deed));
    else if (!a.moving) sim.agents[(size_t)k.agent].activity = ACT_work, done = std::min(most, done + 1.f / (float)std::max(1, need));
  };
  auto rests = [&](size_t i, uint8_t deed) {
    Member& k = p.who[i];
    if (k.deed != deed) k.deed = deed, walkTo(sim, p, i, placeAt(sim.world, p, i, deed));
    else if (Agent& a = sim.agents[(size_t)k.agent]; !a.moving) a.activity = deed == Eats ? ACT_eat : ACT_rest;
  };
  auto meal = [&] {
    for (Member& k : p.who) {
      Agent& a = sim.agents[(size_t)k.agent];
      if (a.hunger < 25.f) continue;
      if (p.greens < sim.econ.mealFoodUnits) {  // what was gathered goes into the pot, and the rest comes out of their packs
        sim.eatOutside(a);
        continue;
      }
      a.hunger = std::max(0.f, a.hunger - sim.econ.hungerPerMeal);
      ++a.mealsToday, ++sim.dayMeals_;
      p.greens -= sim.econ.mealFoodUnits, tally.eaten += sim.econ.mealFoodUnits, sim.dayFoodCons_ += sim.econ.mealFoodUnits;
    }
  };
  switch (p.stage) {
    case Party::Meeting: {
      if (!all && m - p.began < kLateMeeting) {
        for (Member& k : p.who) {
          Agent& a = sim.agents[(size_t)k.agent];
          if (!a.moving && a.loc != LOC_errand) a.errandAt = p.trail[0], sim.sendOff(a, -1);
        }
        return;
      }
      for (size_t i = 0; i < p.who.size();) {  // without those who have not come
        if (p.who[i].here) { ++i; continue; }
        release(sim.agents[(size_t)p.who[i].agent]);
        p.who.erase(p.who.begin() + (std::ptrdiff_t)i);
      }
      std::vector<const Agent*> who;
      for (Member& k : p.who) who.push_back(&sim.agents[(size_t)k.agent]);
      if (!equipped(sim, who)) {
        for (Member& k : p.who) release(sim.agents[(size_t)k.agent]);
        over = true;
        return;
      }
      int tents = 0;
      for (const Agent* a : who) tents += has(sim, *a, "tents");
      p.tents = std::min(tents, ((int)who.size() + 1) / 2);
      enter(sim, p, Party::Going);
      return;
    }
    case Party::Going:
      if (all || m - p.since > kLateGoing) p.stage = Party::Setting, p.since = m;
      return;
    case Party::Setting: {  // each of them takes the next piece of work that nobody does
      const bool standing = p.pitched >= (float)p.tents - 0.01f, dug = p.dug >= 0.99f, wood = p.wood >= 0.99f;
      bool pitcher = standing, digger = dug, gatherer = wood;
      auto left = [&](const Member& k) { return (k.deed == Pitches && !standing) || (k.deed == Digs && !dug) || (k.deed == Gathers && !wood); };
      for (Member& k : p.who)
        if (left(k)) (k.deed == Pitches ? pitcher : k.deed == Digs ? digger : gatherer) = true;
      for (size_t i = 0; i < p.who.size(); ++i) {
        Member& k = p.who[i];
        if (!left(k)) {
          if (!digger) digger = true, k.deed = Waits, works(i, Digs, p.dug, 1.f, rules.pit);
          else if (!pitcher) pitcher = true, k.deed = Waits, works(i, Pitches, p.pitched, (float)p.tents, rules.tent);
          else if (!gatherer) gatherer = true, k.deed = Waits, works(i, Gathers, p.wood, 1.f, rules.wood);
          else rests(i, Sits);
        } else if (k.deed == Pitches) {
          const int was = (int)(p.pitched + 0.001f);
          works(i, Pitches, p.pitched, (float)p.tents, rules.tent);
          if ((int)(p.pitched + 0.001f) > was) p.pitched = std::round(p.pitched), k.deed = Waits;  // on to the next tent
        } else {
          k.deed == Digs ? works(i, Digs, p.dug, 1.f, rules.pit) : works(i, Gathers, p.wood, 1.f, rules.wood);
        }
      }
      if (standing && dug && wood) enter(sim, p, h < kLastOut ? Party::Outing : Party::Evening);
      return;
    }
    case Party::Outing: {
      outing(sim, p);
      if (!p.turned) return;
      for (size_t i = 0; i < p.who.size(); ++i)
        if (p.who[i].deed != Sits || sim.agents[(size_t)p.who[i].agent].moving) return;
      p.roped = false;
      enter(sim, p, sim.day() >= p.homeOn ? Party::Packing : Party::Evening);
      return;
    }
    case Party::Evening: {
      // one lights the fire, and cooks; the others sit round it
      const size_t cook = p.who.size() - 1;
      for (size_t i = 0; i < p.who.size(); ++i) {
        const int32_t t = m - p.since - 5;
        float none = 0;
        if (i == cook && t >= 0 && !p.lit) {
          Member& k = p.who[i];
          if (k.deed == Lights && !sim.agents[(size_t)k.agent].moving) {
            if (!k.next) k.next = m + kLighting;
            if (m >= k.next) p.lit = true, k.next = m + kCooking;
          }
          if (!p.lit) works(i, Lights, none, 1.f, 1);
        } else if (i == cook && p.lit && p.pot && m < p.who[i].next) {
          works(i, Cooks, none, 1.f, 1);
        } else if (p.lit && m >= p.who[cook].next && m < p.who[cook].next + kMeal) {
          rests(i, Eats);
        } else {
          rests(i, Sits);
        }
      }
      if (p.lit && m == p.who[cook].next) meal();
      if (h >= kToBed || h < kUp) enter(sim, p, Party::Night);
      return;
    }
    case Party::Night: {
      if (p.lit && h >= 1 && h < kUp) p.lit = false;  // burnt down
      const float awake = 100.f / (sim.econ.fatigueHours * 60.f), asleep = 100.f / (sim.econ.sleepHours * 60.f) * 1.3f;
      for (size_t i = 0; i < p.who.size(); ++i) {
        Agent& a = sim.agents[(size_t)p.who[i].agent];
        if (a.moving) continue;
        a.activity = ACT_sleep, a.lying = true;
        const float well = (has(sim, a, "camp_roll") ? 0.85f : 0.55f) + (bedIn(p, i) >= 0 ? 0.15f : 0.f);
        a.fatigue = std::max(0.f, a.fatigue - awake - asleep * well);
      }
      if (h < kUp || h >= kToBed) return;
      tally.nights += (int)p.who.size();
      p.lit = true;
      enter(sim, p, Party::Morning);
      return;
    }
    case Party::Morning:
      for (size_t i = 0; i < p.who.size(); ++i) rests(i, m - p.since < 10 ? Sits : Eats);
      if (m - p.since == 12) meal();
      if (m - p.since > 12 + kMeal) {
        if (guardsWanted(sim, p.town)) p.homeOn = std::min(p.homeOn, sim.day());  // word has come that there is work at home
        p.lit = false, enter(sim, p, Party::Outing);
      }
      return;
    case Party::Packing:
      for (size_t i = 0; i < p.who.size(); ++i)
        if (Agent& a = sim.agents[(size_t)p.who[i].agent]; !a.moving) a.activity = ACT_work;
      if (all) p.pitched = std::max(0.f, p.pitched - (float)std::max(1, p.tents) / (float)rules.pack);
      if (p.pitched > 0.f) return;
      pits.push_back({p.trail[p.camp], sim.day()});
      p.dug = p.wood = 0;
      enter(sim, p, Party::Returning);
      return;
    default:
      for (size_t i = 0; i < p.who.size();) {
        Member& k = p.who[i];
        Agent& a = sim.agents[(size_t)k.agent];
        if (a.moving && m - p.since < 2 * kLateGoing) { ++i; continue; }
        restUntil_[k.was] = sim.day() + rules.rest;
        ++tally.home;
        release(a);
        p.who.erase(p.who.begin() + (std::ptrdiff_t)i);
      }
      over = p.who.empty();
      return;
  }
}

void Expeditions::minute(Sim& sim) {
  const int32_t m = sim.minute();
  if (last_ >= 0 && m != last_ + 1) {  // the clock was set: they are at home again
    for (auto& p : parties)
      for (auto& k : p.who)
        if (isStill(sim, p, k)) release(sim.agents[(size_t)k.agent]);
    parties.clear();
  }
  last_ = m;
  if (sim.world.climbs.empty()) return;
  if (const int h = sim.hour(); (h == 9 || h == 10) && m % 60 == 40) muster(sim);
  for (size_t i = 0; i < parties.size();) {
    bool over = false;
    step(sim, parties[i], over);
    if (over) parties.erase(parties.begin() + (std::ptrdiff_t)i);
    else ++i;
  }
}

void Expeditions::night(Sim& sim) {
  for (auto& p : parties)
    for (auto& k : p.who) {
      Agent& a = sim.agents[(size_t)k.agent];
      if (a.person != k.was) continue;
      const std::vector<Task>& tasks = sim.jobs.occ(a.occ).tasks;
      for (size_t t = 0; t < tasks.size(); ++t)
        if (tasks[t].trip) a.task = (int16_t)t;
    }
}
