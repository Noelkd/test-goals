#include "sim/fishing.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kPi = 3.14159265f;
Vec2 ahead(Vec2 p, float angle, float d) { return {p.x + std::cos(angle) * d, p.y + std::sin(angle) * d}; }
float turned(float from, float to, float k) { return from + std::remainder(to - from, 2.f * kPi) * std::clamp(k, 0.f, 1.f); }
}  // namespace

// ============================================================ boats and weirs

Boat::Place Boat::where(float minute) const {
  Place p{beach, seaward, Ashore};
  if (!sails || !out || minute <= (float)leave || minute >= (float)land) return p;
  const float d = dist(beach, ground), way = std::atan2(ground.y - beach.y, ground.x - beach.x), sail = std::max(1.f, d / kPace);
  const float since = minute - (float)leave, left = (float)land - minute;
  const float fished = std::max(1.f, (float)(land - leave) - 2.f * sail);
  const float drift = 9.f * std::sin((since - sail) / fished * 2.f * kPi);  // while the nets are out she drifts along the shore and back
  if (since < sail) {
    p.pos = ahead(beach, way, since * kPace), p.yaw = turned(seaward, way, since / 6.f), p.stage = Outward;
  } else if (left < sail) {
    p.pos = ahead(beach, way, left * kPace), p.yaw = turned(way + kPi * 0.5f, way + kPi, (sail - left) / 6.f), p.stage = Homeward;
    if (left < 6.f) p.yaw = turned(way, way + kPi, left / 6.f);  // turned round to be drawn up stern first
  } else {
    p.pos = ahead(ground, way + kPi * 0.5f, drift), p.yaw = turned(way, way + kPi * 0.5f, (since - sail) / 6.f), p.stage = Fishing;
  }
  return p;
}

Vec2 Boat::seat(const Place& at, int i) const {
  const float along = 1.75f - 1.15f * (float)(i % kSeats / 2), side = i % 2 ? 0.42f : -0.42f, c = std::cos(at.yaw), s = std::sin(at.yaw);
  return {at.pos.x + c * along - s * side, at.pos.y + s * along + c * side};
}

void Fishery::build(const World& w, const std::vector<std::vector<Vec2>>& shores) {
  boats.clear();
  weirs.clear();
  tally = {};
  landings_.assign(shores.size(), {});
  taken_.assign(shores.size(), 0);
  weirsOf_.assign(shores.size(), {});
  auto near = [&](Vec2 p, uint8_t biome) {
    for (int dx = -1; dx <= 1; ++dx)
      for (int dy = -1; dy <= 1; ++dy)
        if (w.biomeAtCell(w.toCell(p.x) + dx, w.toCell(p.y) + dy) == biome) return true;
    return false;
  };
  for (size_t t = 0; t < shores.size(); ++t) {
    std::vector<Landing>& ls = landings_[t];
    for (const Vec2& p : shores[t]) {
      if (!near(p, B_Sea)) continue;
      // the way to the open sea, and how far up the beach the waves do not reach
      float seaward = 0, most = 0;
      for (int k = 0; k < 32; ++k) {
        const float a = (float)k * kPi / 16.f;
        float deep = 0;
        for (float d = 60.f; d <= 260.f && deep >= 0.f; d += 25.f) {
          const Vec2 q = ahead(p, a, d);
          deep = w.biomeAt(q.x, q.y) == B_Sea ? deep + std::min(8.f, -w.surfaceAt(q.x, q.y)) : -1.f;
        }
        if (deep > most) most = deep, seaward = a;
      }
      if (most <= 0.f) continue;
      float dry = -1e9f;
      for (float d = -30.f; d <= 45.f; d += 1.f)
        if (const Vec2 q = ahead(p, seaward, d); w.surfaceAt(q.x, q.y) > 0.25f) dry = d;
      if (dry < -29.f) continue;
      const Vec2 middle = ahead(p, seaward, dry - 2.f);
      for (float side : {-6.f, 6.f}) {
        const Vec2 q = ahead(middle, seaward + kPi * 0.5f, side);
        if (w.surfaceAt(q.x, q.y) < 0.1f || w.surfaceAt(q.x, q.y) > 4.f) continue;
        bool room = true;
        for (float d = -4.f; d <= 40.f && room; d += 4.f) room = w.buildingAt(ahead(q, seaward, d).x, ahead(q, seaward, d).y, 4.f) < 0;
        for (const Landing& l : ls) room = room && dist(l.beach, q) > 9.f;
        if (room) ls.push_back({q, seaward});
      }
    }
    if (!ls.empty()) continue;
    for (const Vec2& p : shores[t]) {
      if (weirsOf_[t].size() >= 24) break;
      if (!near(p, B_River) || w.buildingAt(p.x, p.y, 5.f) >= 0) continue;
      bool room = true;
      for (int i : weirsOf_[t]) room = room && dist(weirs[(size_t)i].bank, p) > 45.f;
      if (!room) continue;
      // across: to where the most water lies
      float best = 0, across = 0;
      for (int k = 0; k < 16; ++k) {
        const float a = (float)k * kPi / 8.f;
        float wet = 0;
        for (float d = 6.f; d <= 48.f; d += 6.f) wet += w.biomeAt(ahead(p, a, d).x, ahead(p, a, d).y) == B_River ? 1.f + 0.01f * d : 0.f;
        if (wet > best) best = wet, across = a;
      }
      if (best <= 0) continue;
      weirsOf_[t].push_back((int)weirs.size());
      weirs.push_back({(int)t, p, across});
    }
  }
}

double Fishery::held() const {
  double sum = 0;
  for (const Boat& b : boats) sum += b.kitty;
  return sum;
}

int Fishery::addBoat(int settlement, bool have) {
  const std::vector<Landing>& ls = landings_[(size_t)settlement];
  int& n = taken_[(size_t)settlement];
  if (n >= (int)ls.size()) return -1;
  Boat b;
  b.settlement = settlement;
  b.beach = ls[(size_t)n].beach, b.seaward = ls[(size_t)n].seaward;
  b.foul = hashFloat(settlement, n, 6201);  // they do not all have to come out of the water at once
  b.have = have, b.hull = have ? 0.95f * hashFloat(settlement, n, 6204) : 0.f;  // everyone starts part-way through the life of what they own
  ++n;
  boats.push_back(b);
  return (int)boats.size() - 1;
}

bool Fishery::groundFor(const World& w, const Boat& b, uint64_t key, Vec2& out) const {
  for (int k = 0; k < 12; ++k) {
    const uint64_t h = hash64(key + (uint64_t)k * 977u);
    const float a = b.seaward + ((float)(h & 1023) / 1023.f - 0.5f) * 1.1f, d = 100.f + 130.f * (float)((h >> 12) & 1023) / 1023.f;
    const Vec2 g = ahead(b.beach, a, d);
    bool open = true;
    for (float s = 45.f; s < d + 12.f && open; s += 10.f) open = w.surfaceAt(ahead(b.beach, a, s).x, ahead(b.beach, a, s).y) < -0.2f;
    for (const Boat& o : boats) open = open && (&o == &b || !o.sails || dist(o.ground, g) > 24.f);
    if (open) return out = g, true;
  }
  return false;
}

// ============================================================ the fishers' day

// Two days of wind at a time, most of them in winter.
bool Sim::roughSea(int day) const {
  static const float kGales[12] = {0.28f, 0.18f, 0.10f, 0.07f, 0.07f, 0.09f, 0.15f, 0.22f, 0.28f, 0.34f, 0.36f, 0.32f};
  return hashFloat(day / 2, 6203, world.params.seed) < kGales[(day + kFirstDay) % kDaysPerYear / 10];
}

bool Sim::takes(const Agent& a, const Task& t) const {
  if ((t.step != LS_none && t.step != LS_stack) || !(t.months >> month() & 1) || t.on == LU_sea) return false;
  if (const int find = jobs.occ(a.occ).unearths; find >= 0 && !t.outputs.empty() && t.outputs[0].res == find && !hoards.wilds(a.settlement)) return false;  // nobody goes out to look for what is not there
  if (t.by != WA_any && t.by != (fishery.bySea(a.settlement) ? WA_sea : WA_river)) return false;
  return t.on != LU_weir || !fishery.weirsOf(a.settlement).empty();
}

int Sim::pickTask(const Agent& a, uint64_t key) const {
  const std::vector<Task>& tasks = jobs.occ(a.occ).tasks;
  // foragers and smelters go after what sells
  const auto wild = [&](const Task& t) { return t.picksByPrice(econ); };
  const int unit = std::any_of(tasks.begin(), tasks.end(), wild) ? 10 : 1;
  auto weight = [&](const Task& t) {
    if (!takes(a, t) || !t.readies.empty()) return 0;  // that is done when it is due (dueTask)
    if (!wild(t)) return t.often * unit;
    const float price = world.settlements[a.settlement].priceMul[(size_t)t.outputs[0].res];
    float w = std::clamp(price * price, 0.1f, 4.f);
    if (!t.inputs.empty()) {  // and for what there are materials: their own first, then those in the town
      const Recipe::Item& i = t.inputs[0];
      const size_t at = (size_t)a.settlement * (size_t)econ.count() + (size_t)i.res;
      const float own = stored(a, i.res), all = own + world.settlements[a.settlement].marketStock[(size_t)i.res] + (at < shelves_.size() ? shelves_[at] : 0.f);
      w *= own >= i.qty ? 3.f : std::clamp(all / (2.f * i.qty), 0.05f, 1.f);
      return std::max(1, (int)((float)(t.often * unit) * w));
    }
    return (int)((float)(t.often * unit) * w);
  };
  int n = 0;
  for (auto& t : tasks) n += weight(t);
  if (n == 0) return -1;
  int pick = (int)(hash64(key) % (uint64_t)n);
  for (size_t k = 0; k < tasks.size(); ++k)
    if (const int w = weight(tasks[k]); w > 0 && (pick -= w) < 0) return (int)k;
  return -1;
}

// Gear that somebody or a whole crew has to get ready again. Nobody loses a day over it when there is nothing to do it with:
// they go out with what they have.
int Sim::dueTask(const Agent& first, size_t hands, const std::vector<float>& ready, uint64_t key) {
  const std::vector<Task>& tasks = jobs.occ(first.occ).tasks;
  for (size_t k = 0; k < tasks.size(); ++k) {
    const Task& t = tasks[k];
    if (t.readies.empty() || !takes(first, t)) continue;
    const float left = (k < ready.size() ? ready[k] : 0.f) - (float)day();
    const bool lastChance = !(t.months >> ((month() + 1) % 12) & 1) && left < 0.5f * t.lasts;
    if ((left > 3.f && !lastChance) || hashFloat((int)(key % 1000003u), (int)k, 6205) > 0.5f) continue;  // not everybody on the same day
    bool any = true;
    for (auto& i : t.inputs) {
      const size_t at = (size_t)first.settlement * (size_t)econ.count() + (size_t)i.res;
      const float all = stored(first, i.res) + world.settlements[first.settlement].marketStock[(size_t)i.res] + (at < shelves_.size() ? shelves_[at] : 0.f);
      if (all >= 0.5f * i.qty * (float)hands) continue;
      any = false;
      world.settlements[first.settlement].demandToday[(size_t)i.res] += i.qty * (float)hands;  // so that somebody brings it to the market
    }
    if (any) return (int)k;
  }
  return -1;
}

// What `work` days of labour for each of them on this task were good for.
void Sim::readyGear(const Task& t, size_t index, size_t of, float work, std::vector<float>& ready) const {
  if (ready.size() != of) ready.assign(of, 0.f);
  if (t.readies.empty() || work <= 0.f) return;
  constexpr float kFullDay = 0.7f;  // as much as most get done between meals and talk
  const float now = (float)day();
  ready[index] = std::min(now + 1.3f * t.lasts, std::max(now, ready[index]) + t.lasts * std::min(1.f, work / kFullDay));
}

float Sim::tackle(const Agent& a, const Task& t) const {
  if (t.needs.empty()) return 1.f;
  const std::vector<Task>& tasks = jobs.occ(a.occ).tasks;
  const std::vector<float>& ready = a.boat >= 0 && a.boat < (int)fishery.boats.size() ? fishery.boats[(size_t)a.boat].ready : a.ready;
  float k = 1.f;
  for (int n : t.needs)
    if ((size_t)n >= ready.size() || ready[(size_t)n] < (float)day()) k *= tasks[(size_t)n].without;
  return k;
}

Vec2 Sim::waterPitch(const Agent& a, uint32_t salt) const {
  auto near = [&](Vec2 p, float r) {
    return Vec2{p.x + (hashFloat((int)a.id, (int)salt, 811) * 2.f - 1.f) * r, p.y + (hashFloat((int)a.id, (int)salt, 812) * 2.f - 1.f) * r};
  };
  const Task* t = taskOf(a);
  if (a.boat >= 0 && a.boat < (int)fishery.boats.size()) {
    const Boat& b = fishery.boats[(size_t)a.boat];
    const float along = 2.4f - 1.6f * (float)(a.crewSlot / 2), side = a.crewSlot % 2 ? 1.9f : -1.9f;
    if (t && (t->on == LU_sea || t->step == LS_tar)) return ahead(ahead(b.beach, b.seaward, along), b.seaward + kPi * 0.5f, side);  // round the hull
    const Vec2 racks = ahead(b.beach, b.seaward, -10.f);  // where the nets hang
    const Vec2 p = ahead(ahead(racks, b.seaward, a.crewSlot % 2 ? 1.1f : -1.1f), b.seaward + kPi * 0.5f, 1.3f * ((float)(a.crewSlot / 2) - 1.5f));
    return world.buildingAt(p.x, p.y, 1.f) >= 0 ? near(b.beach, 3.f) : p;
  }
  const std::vector<Vec2>& shore = shore_[a.settlement];
  if (t && t->on == LU_weir) {
    const std::vector<int>& ws = fishery.weirsOf(a.settlement);
    if (!ws.empty()) {  // along the bank on both sides of it
      const Weir& v = fishery.weirs[(size_t)ws[hash64(a.id * 41u + (uint64_t)day() / 3u) % ws.size()]];
      const Vec2 p = near(ahead(v.bank, v.across + kPi * 0.5f, (hashFloat((int)a.id, day(), 813) * 2.f - 1.f) * 13.f), 1.6f);
      return world.buildingAt(p.x, p.y, 1.f) >= 0 ? near(v.bank, 2.2f) : p;
    }
  }
  if (shore.empty()) return a.pitch;
  return near(shore[hash64((uint64_t)a.id * 2654435761u + salt) % shore.size()], 3.f);
}

void Sim::startFishing() {
  fishery.build(world, shore_);
  for (auto& s : world.settlements) {
    int hands = 0;
    for (auto& a : agents) hands += a.settlement == s.id && jobs.occ(a.occ).sails();
    for (int n = (hands + Boat::kCrew - 1) / Boat::kCrew; n > 0 && fishery.bySea(s.id); --n)
      if (fishery.addBoat(s.id, true) < 0) break;
  }
  // everybody's gear has been seen to at some time in the last months
  auto give = [&](const Occupation& oc, std::vector<float>& ready, int seed) {
    ready.assign(oc.tasks.size(), 0.f);
    for (size_t k = 0; k < oc.tasks.size(); ++k) ready[k] = (float)day() + oc.tasks[k].lasts * hashFloat(seed, (int)k, 6206);
  };
  for (int o = 0; o < jobs.occCount(); ++o)
    if (jobs.occ(o).sails())
      for (size_t b = 0; b < fishery.boats.size(); ++b) give(jobs.occ(o), fishery.boats[b].ready, (int)b);
  for (auto& a : agents)
    if (const Occupation& oc = jobs.occ(a.occ); std::any_of(oc.tasks.begin(), oc.tasks.end(), [](const Task& t) { return !t.readies.empty(); })) give(oc, a.ready, (int)a.id + 1000);
}

void Sim::planBoats() {
  std::vector<Boat>& boats = fishery.boats;
  // what was done today, and who is still there
  for (size_t k = 0; k < boats.size(); ++k) {
    Boat& b = boats[k];
    float work = 0, days = 1, care = 0;
    const Agent* leader = b.crew.empty() ? nullptr : &agents[(size_t)b.crew[0]];
    const int did = b.task;
    const int trade = leader ? leader->occ : -1;
    std::vector<int> stay;
    for (int i : b.crew) {
      Agent& a = agents[(size_t)i];
      if (a.boat != (int)k) continue;
      if (const Task* t = taskOf(a); t && t->step == LS_tar) work += a.labour, days = t->days;
      else if (t && !t->readies.empty() && a.task == did && (int)a.occ == trade) care += a.labour;
      a.labour = 0;
      if (a.alive && a.settlement == b.settlement && a.workB < 0 && jobs.occ(a.occ).sails()) stay.push_back(i);
      else a.boat = -1, a.aboard = false;
    }
    if (work > 0) b.tarred += work / (days * (float)std::max<size_t>(1, b.crew.size()));
    if (trade >= 0 && did >= 0 && did < (int)jobs.occ(trade).tasks.size())
      readyGear(jobs.occ(trade).tasks[(size_t)did], (size_t)did, jobs.occ(trade).tasks.size(), care / (float)b.crew.size(), b.ready);
    if (b.out) b.foul += 1.f / Boat::kDaysAfloat, b.hull += 1.f / std::max(1.f, econ.boats >= 0 ? econ.def(econ.boats).toolDays : 1e9f);
    if (b.laidUp && b.tarred >= 1.f) b.laidUp = false, b.foul = b.tarred = 0;
    if (b.foul >= 1.f && b.have) b.laidUp = true;
    b.crew = std::move(stay);
    b.sails = b.out = false, b.task = -1;
  }
  // newcomers go where hands are short, and what is left of a crew joins another
  auto shortest = [&](int town, int most, int but) {
    int best = -1;
    for (size_t k = 0; k < boats.size(); ++k)
      if ((int)k != but && boats[k].settlement == town && (int)boats[k].crew.size() < most && (best < 0 || boats[k].crew.size() < boats[(size_t)best].crew.size())) best = (int)k;
    return best;
  };
  for (size_t i = 0; i < agents.size(); ++i) {
    Agent& a = agents[i];
    if (!a.alive || a.boat >= 0 || a.workB >= 0 || !jobs.occ(a.occ).sails() || !fishery.bySea(a.settlement)) continue;
    int k = shortest(a.settlement, Boat::kCrew, -1);
    if (k < 0) k = shortest(a.settlement, Boat::kSeats, -1);
    if (k < 0) k = fishery.addBoat(a.settlement, false);
    if (k < 0) continue;  // no room on the beach: they fish from the shore
    a.boat = (int16_t)k;
    boats[(size_t)k].crew.push_back((int)i);
  }
  for (size_t k = 0; k < boats.size(); ++k)
    if (!boats[k].crew.empty() && boats[k].crew.size() < 3)
      for (int other = shortest(boats[k].settlement, Boat::kSeats, (int)k); other >= 0 && !boats[k].crew.empty(); other = shortest(boats[k].settlement, Boat::kSeats, (int)k)) {
        if (boats[(size_t)other].crew.empty()) break;
        const int i = boats[k].crew.back();
        boats[k].crew.pop_back();
        boats[(size_t)other].crew.push_back(i);
        agents[(size_t)i].boat = (int16_t)other;
      }
  buyBoats();
  // what each boat does tomorrow
  const bool rough = roughSea(day());
  for (size_t k = 0; k < boats.size(); ++k) {
    Boat& b = boats[k];
    if (b.crew.empty()) continue;
    const Agent& first = agents[(size_t)b.crew[0]];
    const std::vector<Task>& tasks = jobs.occ(first.occ).tasks;
    const uint64_t key = (uint64_t)k * 7877u + (uint64_t)day() * 104729u;
    if (b.laidUp)
      for (size_t t = 0; t < tasks.size(); ++t)
        if (tasks[t].step == LS_tar && (tasks[t].months >> month() & 1)) b.task = (int16_t)t;
    if (b.task < 0) b.task = (int16_t)dueTask(first, b.crew.size(), b.ready, key);
    if (b.task < 0) {
      auto open = [&](const Task& t) { return t.readies.empty() && (takes(first, t) || (t.on == LU_sea && b.have && !rough && b.crew.size() > 1 && (t.months >> month() & 1))); };
      int n = 0;
      for (auto& t : tasks) n += open(t) ? t.often : 0;
      int pick = n ? (int)(hash64(key) % (uint64_t)n) : 0;
      for (size_t t = 0; t < tasks.size() && b.task < 0; ++t)
        if (open(tasks[t]) && (pick -= tasks[t].often) < 0) b.task = (int16_t)t;
      if (b.task >= 0 && tasks[(size_t)b.task].on == LU_sea) {
        const Task& t = tasks[(size_t)b.task];
        b.leave = (t.fromHour < 0 ? 8 : t.fromHour) * 60 + 30, b.land = (t.fromHour < 0 ? 16 : t.toHour) * 60 - 10;
        b.sails = fishery.groundFor(world, b, key, b.ground);
        if (!b.sails) b.task = (int16_t)pickTask(first, key);
      }
    }
    for (size_t i = 0; i < b.crew.size(); ++i) {
      Agent& a = agents[(size_t)b.crew[i]];
      a.task = b.task, a.crewSlot = (uint8_t)i;
      a.pitch = waterPitch(a, (uint32_t)day());
      if (a.loc == LOC_work) a.loc = LOC_none;
    }
  }
}

// At night. A crew whose boat will not last much longer puts coin by, and goes to the shipwright when she is past mending.
void Sim::buyBoats() {
  if (econ.boats < 0) return;
  constexpr float kOld = 0.9f, kKeeps = 6.f;  // from when on they save; coins that stay in everybody's purse
  constexpr int kPatience = 3;                // days ashore, after which somebody advances them what is missing
  auto builds = [&](const Agent& o) {
    const auto& out = jobs.occ(o.occ).outputs;
    return std::any_of(out.begin(), out.end(), [&](const Recipe::Item& i) { return i.res == econ.boats; });
  };
  for (Boat& b : fishery.boats) {
    Settlement& s = world.settlements[(size_t)b.settlement];
    if (b.crew.empty()) {  // they have gone their ways; what they had put by goes to the guild, for others of the trade
      int guild = -1;
      for (int o = 0; o < jobs.occCount() && guild < 0; ++o)
        if (jobs.occ(o).sails()) guild = jobs.occ(o).guild;
      const size_t purse = (size_t)b.settlement * (size_t)jobs.count() + (size_t)std::max(0, guild);
      if (b.kitty > 0) (guild >= 0 && purse < planning.purses.size() ? planning.purses[purse] : s.treasury) += b.kitty;
      b.kitty = 0, b.asked = false, b.since = -1;
      continue;
    }
    if (b.have && b.hull >= 1.f) {
      b.have = b.laidUp = false, b.since = day(), ++fishery.tally.broken;
      clothes.leave(*this, agents[(size_t)b.crew[0]], econ.boats);  // the timbers and the nails
    }
    if (b.have && b.hull < kOld) continue;
    if (b.crew.size() < 3) continue;  // too few for a boat of their own
    if (!b.have && b.since < 0) b.since = day();
    if (!b.asked) s.demandToday[(size_t)econ.boats] += 1.f, b.asked = true;
    const float price = priceOf(b.settlement, econ.boats);
    const float part = std::max(0.f, price - (float)b.kitty) / (float)b.crew.size();
    for (int i : b.crew) {
      Agent& a = agents[(size_t)i];
      const float coin = std::min(b.have ? 0.2f * part : part, std::max(0.f, a.coin - kKeeps) * (b.have ? 0.3f : 0.8f));
      a.coin -= coin, b.kitty += coin;
    }
    if (b.have) continue;
    Agent* maker = nullptr;
    for (Agent& o : agents)
      if (o.alive && o.settlement == b.settlement && stored(o, econ.boats) >= 1.f && builds(o) && (!maker || stored(o, econ.boats) > stored(*maker, econ.boats))) maker = &o;
    float& shelf = s.marketStock[(size_t)econ.boats];
    if (!maker && shelf < 1.f) continue;  // the next that is built, or brought from another town
    const double cost = maker ? 0.95 * price : price;
    if (b.kitty < cost && day() - b.since >= kPatience) {  // the guild helps, and the stallkeepers advance the rest, as they do with materials
      double& purse = planning.purses[(size_t)b.settlement * (size_t)jobs.count() + agents[(size_t)b.crew[0]].job];
      const double gift = std::min(cost - b.kitty, std::max(0.0, purse) * 0.5);
      purse -= gift, b.kitty += gift;
      if (const double owed = cost - b.kitty; owed > 1e-6 && owed <= 0.25 * s.marketCoin) {
        s.marketCoin -= owed, b.kitty = cost;
        for (int i : b.crew) agents[(size_t)i].slate += (float)(owed / (double)b.crew.size());
      }
    }
    if (b.kitty < cost - 1e-6) continue;
    const PersonId skipper = agents[(size_t)b.crew[0]].person;
    if (maker) {
      stow(*maker, econ.boats, -1.f);
      sales.sold(*this, *maker, econ.boats, 1.f, cost, Sales::Someone, skipper);
      takeFor(*maker, econ.boats, (float)cost), dayMakerSales_ += cost;
      ++fishery.tally.fromMaker;
    } else {
      shelf -= 1.f, s.marketCoin += cost;
      sales.sold(*this, -1, Sales::stallFor(*this, b.settlement, econ.boats), econ.boats, 1.f, cost, Sales::Someone, skipper);
    }
    daySold_ += cost;
    // what is over goes back to those who gave it
    const double over = std::max(0.0, b.kitty - cost) / (double)b.crew.size();
    for (int i : b.crew) agents[(size_t)i].coin += (float)over;
    b.kitty = 0, b.have = true, b.hull = b.foul = b.tarred = 0, b.laidUp = b.asked = false, b.since = -1;
    ++fishery.tally.bought, fishery.tally.paid += cost;
    logEvent(1, "A crew of fishers in " + s.name + " has bought a new boat.");
  }
}

// Runs once a minute, after everybody has had their turn.
void Sim::sailBoats() {
  const int now = minute_ % kMinutesPerDay;
  for (Boat& b : fishery.boats) {
    if (!b.sails) continue;
    if (now == b.leave) {
      int n = 0;
      for (int i : b.crew) {
        const Agent& a = agents[(size_t)i];
        n += a.alive && a.loc == LOC_work && !a.moving && !a.inCombat && !a.spell && a.travelPhase == 0 && a.chatUntil <= minute_;
      }
      b.out = n > 1;  // nobody goes alone
      for (int i : b.crew) {
        Agent& a = agents[(size_t)i];
        a.aboard = b.out && a.alive && a.loc == LOC_work && !a.moving && !a.inCombat && !a.spell && a.travelPhase == 0 && a.chatUntil <= minute_;
      }
    }
    if (!b.out || now < b.leave || now > b.land) continue;
    const Boat::Place at = b.where((float)now);
    for (size_t i = 0; i < b.crew.size(); ++i) {
      Agent& a = agents[(size_t)b.crew[i]];
      if (!a.aboard) continue;
      if (!a.alive || a.loc != LOC_work || a.inCombat || a.spell) {  // somebody else has taken charge of them
        a.aboard = false;
        continue;
      }
      const Vec2 p = now == b.land ? a.pitch : b.seat(at, (int)i);
      a.x = p.x, a.y = p.y, a.yaw = at.yaw;
      if (now == b.land) a.aboard = false;
    }
  }
}

void Sim::settleBoats() {
  const int now = minute_ % kMinutesPerDay;
  for (Boat& b : fishery.boats) {
    b.out = b.sails && now > b.leave && now < b.land;
    const Boat::Place at = b.where((float)now);
    for (size_t i = 0; i < b.crew.size(); ++i) {
      Agent& a = agents[(size_t)b.crew[i]];
      if (!a.alive || a.inCombat || a.spell || a.travelPhase != 0) {
        a.aboard = false;
        continue;
      }
      if (!b.out) {
        if (a.aboard) a.x = a.pitch.x, a.y = a.pitch.y;
        a.aboard = false;
        continue;
      }
      a.moving = false, a.path.clear(), a.pathIdx = 0, a.moveTo = LOC_none, a.moveBuilding = -1;
      a.chatUntil = 0, a.chatWith = 0, a.busyUntil = 0;
      a.loc = LOC_work, a.locBuilding = -1, a.room = -1, a.lying = false, a.activity = ACT_work;
      a.aboard = true;
      const Vec2 p = b.seat(at, (int)i);
      a.x = p.x, a.y = p.y, a.yaw = at.yaw;
    }
  }
}
