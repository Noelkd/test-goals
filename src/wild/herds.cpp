#include "wild/herds.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "sim/sim.h"

namespace wild {
namespace {
constexpr float kPi = 3.14159265f;
constexpr float kFlinch = 2.2f;     // metres at which they step away from the player
constexpr float kLongTrail = 40.f;  // metres of the drover's footsteps that are remembered

float yawTo(Vec2 a, Vec2 b) { return std::atan2(b.y - a.y, b.x - a.x); }
float turnTo(float from, float to, float most) {
  float d = std::remainder(to - from, 2.f * kPi);
  return from + std::clamp(d, -most, most);
}
}  // namespace

Species speciesOfStock(uint8_t k) { return k == SK_cattle ? SP_cow : (k == SK_sheep ? SP_sheep : k == SK_goats ? SP_goat : SP_horse); }

float Herds::spreadOf(const Herd& h, bool yard) {
  const float room = h.kind == SK_cattle || h.kind == SK_horses ? 3.2f : 1.7f;  // metres of grass to each
  return std::min(yard ? 9.f : 17.f, room * std::sqrt((float)h.beasts.size()) * (yard ? 0.6f : 1.f));
}

void Herds::reset(const Sim& sim, const Crowd& crowd) {
  rng_ = Rng::fromSeed(sim.world.params.seed, 7703);
  clock_ = 0, parties_.clear();
  parties(sim, crowd);
  sync(sim, crowd, true);
}

// A clear piece of ground somewhere in the herd.
bool Herds::spot(const Sim& sim, Vec2 middle, float spread, Vec2* out) {
  for (int k = 0; k < 8; ++k) {
    const float a = 2.f * kPi * rng_.f(), r = spread * std::sqrt(rng_.f());
    const Vec2 p{middle.x + std::cos(a) * r, middle.y + std::sin(a) * r};
    if (sim.world.blocked(p.x, p.y, 0.8f) || sim.world.isWaterCell(sim.world.toCell(p.x), sim.world.toCell(p.y))) continue;
    *out = p;
    return true;
  }
  return false;
}

// Which are near enough to be alive. New ones stand where they would have got to.
void Herds::sync(const Sim& sim, const Crowd& crowd, bool fresh) {
  minute_ = sim.minute(), from_ = sim.player.pos;
  if (fresh) all_.clear();
  std::unordered_map<uint32_t, size_t> at;
  for (size_t i = 0; i < all_.size(); ++i) at[all_[i].beast] = i, all_[i].seen = false;
  const int day = sim.day();
  auto meet = [&](const Beast& b, uint8_t kind) -> HerdAnimal& {
    auto it = at.find(b.id);
    if (it == at.end()) {
      it = at.emplace(b.id, all_.size()).first;
      HerdAnimal n;
      n.beast = b.id;
      n.a.id = 0xD0000000u + b.id;
      n.a.species = speciesOfStock(kind);
      n.a.f.yaw = 2.f * kPi * rng_.f();
      n.until = clock_ + 20.0 * rng_.f(), n.met = clock_;
      n.a.mood = Wildlife::night(sim) ? MD_lie : (rng_.chance(0.8f) ? MD_graze : MD_alert);
      all_.push_back(n);
    }
    HerdAnimal& h = all_[it->second];
    const float grown = std::clamp((float)sim.livestock.ageOf(b, day) / (float)Livestock::kGrown, 0.f, 1.f);
    h.a.male = b.male;
    h.a.coat = b.male && b.keep ? 3 : (uint8_t)(b.coat % 3);
    h.a.size = (0.45f + 0.55f * grown) * (b.male && b.keep ? 1.12f : 0.94f + 0.12f * hashFloat((int)b.id, 1, 7704));
    h.seen = true;
    return h;
  };
  // ---- the herds, the nearest first
  where_.clear();
  std::vector<std::pair<float, const Herd*>> near;
  auto look = [&](const Herd& h) {
    bool yard = false;
    const Vec2 mid = sim.placeOfHerd(h, &yard);
    const float d = dist(mid, from_);
    if (d > kWake + (at.count(h.beasts.empty() ? 0 : h.beasts[0].id) ? 25.f : 0.f)) return;
    near.push_back({d, &h});
    where_[h.id] = {mid, spreadOf(h, yard)};
  };
  for (const Herd& h : sim.livestock.herds) look(h);
  for (const Herd& h : sim.livestock.wild) look(h);
  std::sort(near.begin(), near.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first < b.first : a.second->id < b.second->id; });
  size_t count = 0;
  for (auto& [d, h] : near) {
    if (count > 0 && count + h->beasts.size() > kMost) break;
    count += h->beasts.size();
    const auto [mid, spread] = where_[h->id];
    for (const Beast& b : h->beasts) {
      const size_t had = all_.size();
      HerdAnimal& n = meet(b, h->kind);
      n.herd = h->id, n.party = 0;
      if (all_.size() > had && !spot(sim, mid, spread, &n.a.f.pos)) n.a.f.pos = mid;
      if (all_.size() > had) n.goal = n.a.f.pos;
    }
  }
  // ---- those that were sold
  for (const Party& p : parties_) {
    const Body* b = crowd.bodyOf(p.driver);
    int place = 0;
    for (const Beast& x : p.beasts) {
      const bool known = at.count(x.id) > 0;
      if (!known && (!p.collected || !b || dist(b->pos, from_) > kWake)) continue;
      HerdAnimal& n = meet(x, p.kind);
      n.herd = 0, n.party = p.id, n.place = place++;
      if (!known) {
        n.a.f.pos = b->pos - Vec2{std::cos(b->yaw), std::sin(b->yaw)} * (2.f + 1.6f * (float)n.place);
        if (sim.world.blocked(n.a.f.pos.x, n.a.f.pos.y, 0.3f)) n.a.f.pos = b->pos;
        n.goal = n.a.f.pos;
      }
    }
  }
  all_.erase(std::remove_if(all_.begin(), all_.end(), [](const HerdAnimal& h) { return !h.seen; }), all_.end());
}

const Herds::Party* Herds::party(uint32_t id) const {
  for (const Party& p : parties_)
    if (p.id == id) return &p;
  return nullptr;
}

// Who is out with beasts, and where they have walked.
void Herds::parties(const Sim& sim, const Crowd& crowd) {
  for (const Drive& d : sim.livestock.drives) {
    if (!d.picked || d.beasts.empty() || party(d.beasts[0].id)) continue;
    const Body* b = crowd.bodyOf(d.driver);
    Party p;
    p.id = d.beasts[0].id, p.driver = d.driver, p.from = d.from, p.kind = d.kind, p.beasts = d.beasts;
    const Building& f = sim.world.buildings[(size_t)d.from];
    p.pasture = {f.x, f.y};
    for (const HerdAnimal& h : all_)
      if (h.beast == p.id && where_.count(h.herd)) p.pasture = where_[h.herd].first, p.spread = where_[h.herd].second;
    const Agent& a = sim.agents[(size_t)d.driver];
    // one who comes into sight now is on the way back already, unless the farm is where they are
    p.stolen = d.stolen;
    p.collected = d.stolen || (b && dist(b->pos, {a.x, a.y}) < 40.f);  // rustlers are in the pasture already
    parties_.push_back(std::move(p));
  }
  for (size_t i = 0; i < parties_.size();) {
    Party& p = parties_[i];
    const Body* b = crowd.bodyOf(p.driver);
    const Building& f = sim.world.buildings[(size_t)p.from];
    const bool atFarm = b && (b->building == p.from || dist(b->pos, {f.doorX, f.doorY}) < 12.f);
    if (atFarm) p.collected = true;
    bool done = !b && dist(p.pasture, sim.player.pos) > 60.f;
    if (b && p.collected) {
      done = !atFarm && (b->building >= 0 || (b->arrived && !b->walking));
      if (b->building < 0) {
        std::vector<Vec2>& s = p.steps;
        if (!s.empty() && dist(s.back(), b->pos) > 25.f) s.clear();
        if (s.empty() || dist(s.back(), b->pos) > 0.5f) s.push_back(b->pos);
        if (s.size() > (size_t)(kLongTrail / 0.5f)) s.erase(s.begin(), s.begin() + 20);
      }
    }
    if (p.stolen)  // the watch may have sent them back to the farm
      for (const Herd& h : sim.livestock.herds)
        if (std::any_of(h.beasts.begin(), h.beasts.end(), [&](const Beast& x) { return x.id == p.id; })) done = true;
    if (done) {
      parties_.erase(parties_.begin() + (std::ptrdiff_t)i);
      minute_ = -1;  // look again at who is here
    } else {
      ++i;
    }
  }
}

void Herds::think(const Sim& sim, HerdAnimal& h, Vec2 middle, float spread, bool night) {
  const Vec2 at = h.a.f.pos;
  if (const float d = dist(at, player_); d < kFlinch && !night && sim.player.cave < 0) {  // a step out of the way
    const Vec2 away = d > 0.05f ? (at - player_) * (1.f / d) : Vec2{1, 0};
    const Vec2 to = at + away * 3.f;
    if (!sim.world.blocked(to.x, to.y, 0.6f)) h.goal = to, h.going = true;
    return;
  }
  const bool lost = dist(at, middle) > spread + 6.f;
  if (h.going || (clock_ < h.until && !lost)) return;
  if (night && !lost) {
    h.a.mood = MD_lie, h.until = clock_ + 60.0;
    return;
  }
  Vec2 to;
  bool found = false;
  for (int k = 0; k < 4 && !found; ++k) {
    // mostly a few steps on, now and then to the other side
    const bool far = lost || rng_.chance(0.12f);
    if (!spot(sim, far ? middle : at, far ? spread : 5.f, &to) || dist(to, middle) > spread + 1.f) continue;
    found = lost || sim.world.clearLine(at, to);
  }
  if (!found) {
    h.until = clock_ + 5.0;
    return;
  }
  h.goal = to, h.going = true;
}

void Herds::walk(HerdAnimal& h, float pace, float minutes) {
  Animal& a = h.a;
  const float d = dist(a.f.pos, h.goal), step = pace * minutes;
  if (!h.going) {
    a.speed = 0;
    return;
  }
  if (d > 0.05f) a.f.yaw = turnTo(a.f.yaw, yawTo(a.f.pos, h.goal), 3.5f * minutes + (minutes > 0.5f ? 9.f : 0.f));
  const Vec2 was = a.f.pos;
  a.f.pos = d <= std::max(0.02f, step) ? h.goal : a.f.pos + (h.goal - a.f.pos) * (step / d);
  a.mood = MD_roam;
  a.speed += (pace - a.speed) * std::min(1.f, minutes * 8.f);
  a.stride = std::fmod(a.stride + dist(was, a.f.pos) * 2.f * kPi / (kind(a.species).height * a.size * (1.1f + 0.35f * a.speed / std::sqrt(kind(a.species).height * a.size * 9.81f))), 2.f * kPi);
  if (d <= std::max(0.02f, step)) {
    h.going = false, a.speed = 0;
    a.mood = rng_.chance(0.8f) ? MD_graze : MD_alert;
    h.until = clock_ + 6.0 + 28.0 * rng_.f();
  }
}

// Before every dairymaid who is milking stands one beast of the herd, another every few minutes.
void Herds::milking(const Sim& sim, const Crowd& crowd) {
  std::vector<Milked> now;
  for (const Dairy::Milking& k : sim.dairy.milkings) {
    const Body* b = k.out && k.until > 0 && k.at < k.stops.size() ? crowd.bodyOf(k.maid) : nullptr;
    if (!b || !b->arrived || b->walking || b->building >= 0) continue;
    Milked n;
    n.herd = k.stops[k.at].herd, n.maid = k.maid, n.at = b->pos, n.yaw = b->yaw, n.turn = (k.until - sim.minute()) / 5;
    for (const Milked& was : milked_)
      if (was.maid == k.maid && was.herd == n.herd && was.turn == n.turn) n.beast = was.beast;
    if (!n.beast) {
      std::vector<std::pair<float, uint32_t>> free;
      for (const HerdAnimal& h : all_) {
        if (h.herd != n.herd || h.a.male || h.a.size < 0.9f) continue;
        const bool taken = std::any_of(now.begin(), now.end(), [&](const Milked& o) { return o.beast == h.beast; }) || std::any_of(milked_.begin(), milked_.end(), [&](const Milked& o) { return o.beast == h.beast; });
        if (!taken) free.push_back({dist2(h.a.f.pos, n.at), h.beast});
      }
      if (free.empty()) continue;
      std::sort(free.begin(), free.end());
      n.beast = free[std::min<size_t>(free.size() - 1, (size_t)(n.turn < 0 ? 0 : n.turn % 3))].second;
    }
    now.push_back(n);
  }
  milked_ = std::move(now);
}

void Herds::update(const Sim& sim, const Crowd& crowd, float minutes) {
  if (minutes <= 0.f) return;
  clock_ += minutes;
  player_ = sim.player.pos;
  parties(sim, crowd);
  if (sim.minute() != minute_ || dist2(from_, player_) > 8.f * 8.f) sync(sim, crowd, false);

  milking(sim, crowd);
  const bool night = Wildlife::night(sim);
  for (HerdAnimal& h : all_) {
    const Kind& k = kind(h.a.species);
    if (const auto m = std::find_if(milked_.begin(), milked_.end(), [&](const Milked& x) { return x.beast == h.beast; }); m != milked_.end() && !h.party) {
      // side on to her, with the flank within reach
      const float off = k.bodyHalf * (h.a.species == SP_cow ? 0.75f : 0.9f) + 0.35f;
      h.goal = m->at + Vec2{std::cos(m->yaw), std::sin(m->yaw)} * off + Vec2{-std::sin(m->yaw), std::cos(m->yaw)} * (k.bodyHalf * 0.5f);  // the udder is behind the middle
      if (clock_ - h.met < 0.5) h.a.f.pos = h.goal, h.a.f.yaw = m->yaw + kPi * 0.5f;  // she was milking it before anybody saw them
      const float d = dist(h.a.f.pos, h.goal);
      h.going = d > 0.4f || (h.going && d > 0.03f);
      walk(h, k.walk, minutes);
      if (!h.going) h.a.f.yaw = turnTo(h.a.f.yaw, m->yaw + kPi * 0.5f, 2.f * minutes), h.a.mood = MD_alert, h.until = clock_ + 2.0;
      continue;
    }
    if (h.party) {
      const Party* p = party(h.party);
      if (!p || !p->collected || p->steps.empty()) {
        if (p) think(sim, h, p->pasture, p->spread, night);
        walk(h, k.walk, minutes);
        continue;
      }
      // two by two, so far behind along the way the drover went
      const std::vector<Vec2>& s = p->steps;
      float behind = 2.2f + (k.bodyHalf * 2.f + 0.5f) * (float)(h.place / 2);
      size_t i = s.size() - 1;
      while (i > 0 && behind > 0.f) behind -= dist(s[i], s[i - 1]), --i;
      const Vec2 next = s[std::min(i + 1, s.size() - 1)], along = next - s[i];
      const float l = std::max(0.01f, std::sqrt(along.x * along.x + along.y * along.y)), side = h.place % 2 ? 0.55f + k.bodyHalf * 0.3f : -0.55f - k.bodyHalf * 0.3f;
      Vec2 to = s[i] + Vec2{-along.y / l, along.x / l} * side;
      if (sim.world.blocked(to.x, to.y, 0.35f)) to = s[i];
      const float d = dist(h.a.f.pos, to);
      if (d > 30.f) h.a.f.pos = to;  // the clock was wound on
      h.goal = to, h.going = d > 0.6f || (h.going && d > 0.1f);
      walk(h, std::clamp(d * 1.2f, 0.7f, std::min(k.run, 4.5f)), minutes);
      if (!h.going && h.a.mood == MD_graze) h.a.mood = MD_alert;
      continue;
    }
    const auto it = where_.find(h.herd);
    if (it != where_.end()) think(sim, h, it->second.first, it->second.second, night);
    const float far = it != where_.end() ? dist(h.a.f.pos, it->second.first) - it->second.second : 0.f;
    walk(h, far > 6.f ? k.walk * 1.8f : (dist(h.a.f.pos, player_) < kFlinch ? k.walk * 1.5f : k.walk * 0.7f), minutes);
  }
}

const HerdAnimal* Herds::inFront(const Sim& sim) const {
  const Player& pl = sim.player;
  if (pl.cave >= 0 || pl.floor > 0 || sim.world.insideOf(pl.pos.x, pl.pos.y) >= 0) return nullptr;
  const HerdAnimal* best = nullptr;
  float bestS = 1e9f;
  for (const HerdAnimal& h : all_) {
    const Vec2 to = h.a.f.pos - pl.pos;
    const float d = std::sqrt(to.x * to.x + to.y * to.y), off = std::fabs(std::remainder(std::atan2(to.y, to.x) - pl.yaw, 2.f * kPi));
    if (d > 7.f || off > 0.35f) continue;
    if (const float s = d + off * 6.f; s < bestS) bestS = s, best = &h;
  }
  return best;
}

std::string Herds::title(const Sim& sim, const HerdAnimal& h) const {
  const int day = sim.day();
  auto name = [&](const Beast& b, uint8_t kind) {
    const StockDef& s = stock(kind);
    const int age = sim.livestock.ageOf(b, day), years = age / Sim::kDaysPerYear;
    std::string n = sim.livestock.grown(b, day) ? (b.male ? s.male : s.female) : s.young;
    n = std::string(n.find_first_of("aeiou") == 0 ? "An " : "A ") + n;
    if (sim.livestock.grown(b, day)) return std::make_pair(n, years <= 1 ? std::string(", a year old") : ", " + std::to_string(years) + " years old");
    return std::make_pair(n, std::string(", born this year"));
  };
  if (h.herd)
    for (const Herd& k : sim.livestock.herds) {
      if (k.id != h.herd) continue;
      for (const Beast& b : k.beasts)
        if (b.id == h.beast) {
          const auto [n, age] = name(b, k.kind);
          return n + (k.keeper >= 0 ? " of " + sim.agents[(size_t)k.keeper].name : std::string()) + age;
        }
    }
  for (const Herd& k : sim.livestock.wild)
    for (const Beast& b : k.beasts)
      if (b.id == h.beast) return name(b, k.kind).first + name(b, k.kind).second + ", gone wild";
  for (const Party& p : parties_)
    for (const Beast& b : p.beasts)
      if (b.id == h.beast) return name(b, p.kind).first + (p.kind == SK_horses ? ", sold to a dealer" : ", sold to the butcher");
  return {};
}

}  // namespace wild
