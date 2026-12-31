#include "audio/soundscape.h"

#include <algorithm>
#include <cmath>

// GUESS: how loud and how often things are heard was set from measurements, not by ear; tune by listening.
namespace audio {

using namespace combat;

namespace {
float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
float falloff(float d, float half) { return 1.f / (1.f + d * d / (half * half)); }
// 1 at `full` metres and nearer, and nothing at all from `none` on
float within(float d, float full, float none) {
  const float k = clamp01((none - d) / (none - full));
  return k * k;
}
bool steel(uint8_t weapon) { return weapon == WP_knife || weapon == WP_sword || weapon == WP_axe || weapon == WP_hammer; }

// The sound a trade makes, or SND_COUNT
SoundId soundOfTrade(const std::string& guild, int agent) {
  if (guild == "blacksmith" || guild == "armourers" || guild == "founders") return SND_anvil;
  if (guild == "carpenter") return agent % 2 ? SND_saw : SND_hammer;
  if (guild == "masons") return SND_chisel;
  return SND_COUNT;
}
}  // namespace

Surroundings lookAround(const World& w, Vec2 at, int floor) {
  Surroundings s;
  constexpr int kCells = 9;
  const int cx = w.toCell(at.x), cy = w.toCell(at.y);
  float sea = 1e9f, river = 1e9f, land = 0, seaSum = 0, riverSum = 0;
  for (int y = cy - kCells; y <= cy + kCells; ++y)
    for (int x = cx - kCells; x <= cx + kCells; ++x) {
      const float x0 = (float)x * w.cell, y0 = (float)y * w.cell;
      const Vec2 near{std::clamp(at.x, x0, x0 + w.cell), std::clamp(at.y, y0, y0 + w.cell)};
      const float d = dist(at, near), len = std::max(1.f, dist(at, w.cellCenter(x, y)));
      const Vec2 way = (w.cellCenter(x, y) - at) * (1.f / len);
      const uint8_t b = w.biomeAtCell(x, y);
      if (b == B_Sea) {
        const float k = falloff(d, 60.f);
        sea = std::min(sea, d), seaSum += k, s.toSea = s.toSea + way * k;
      } else if (b == B_River) {
        const float k = falloff(d, 20.f);
        river = std::min(river, d), riverSum += k, s.toRiver = s.toRiver + way * k;
      }
      const float k = falloff(d, 35.f);
      land += k;
      if (b == B_Forest) s.woods += k, s.toWoods = s.toWoods + way * k;
      if (b == B_Grass || b == B_Farm) s.fields += k;
    }
  if (seaSum > 0) s.sea = within(sea, 15.f, 130.f), s.toSea = s.toSea * (1.f / seaSum);
  if (riverSum > 0) s.river = within(river, 5.f, 60.f), s.toRiver = s.toRiver * (1.f / riverSum);
  if (s.woods > 0) s.toWoods = s.toWoods * (1.f / s.woods);
  s.woods = clamp01(s.woods / land * 1.3f), s.fields = clamp01(s.fields / land * 1.2f);
  for (const Settlement* t : w.places())
    s.town = std::max(s.town, (t->town < 0 ? 1.f : 0.4f) * clamp01((t->radius * 1.25f - dist(at, t->center)) / (t->radius * 0.35f)));
  s.building = w.insideOf(at.x, at.y, &s.room, floor);
  s.floor = floor;
  if (s.building >= 0) {
    const Building& b = w.buildings[(size_t)s.building];
    for (const Furniture& f : b.furniture)
      if (f.type == FU_hearth) s.hearth = std::max(s.hearth, falloff(dist(at, b.toWorld(f.u, f.v)), 3.5f) * (f.room == s.room ? 1.f : (b.rooms[f.room].floor == floor ? 0.4f : 0.2f)));
  }
  return s;
}

float bustleAt(const Sim& sim, const Crowd& crowd, Vec2 at, int building, int floor) {
  float sum = 0;
  for (const Body& b : crowd.bodies()) {
    if (b.lying || std::fabs(b.pos.x - at.x) > 60.f || std::fabs(b.pos.y - at.y) > 60.f) continue;
    const uint8_t act = sim.agents[(size_t)b.agent].activity;
    const bool company = b.chatWith >= 0 || (b.arrived && (act == ACT_social || act == ACT_eat || act == ACT_drink));
    sum += falloff(dist(b.pos, at), 10.f) * (b.building != building ? 0.2f : (b.floor == floor ? 1.f : 0.35f)) * (company ? 1.f : 0.3f);
  }
  return 1.f - std::exp(-std::max(0.f, sum - 0.5f) / 5.f);  // a few passers-by are not a crowd
}

void Soundscape::reset() { *this = Soundscape{}; }

void Soundscape::silence(Mixer& mix) {
  for (int i = 0; i < SND_BEDS; ++i) mix.setBed((SoundId)i, 0.f);
}

void Soundscape::update(Mixer& mix, const Sim& sim, const Crowd& crowd, Skirmish& fights, float dt, float speed) {
  birdRest_ -= dt;
  const Player& pl = sim.player;
  const bool jumped = !started_ || dist(pl.pos, last_) > 12.f;
  last_ = pl.pos;
  mix.setListener(pl.pos, pl.yaw);
  look_ -= dt;
  if (look_ <= 0.f || jumped) {
    look_ = 0.2f;
    here_ = lookAround(sim.world, pl.pos, pl.floor);
    bustle_ = bustleAt(sim, crowd, pl.pos, here_.building, pl.floor);
  }
  const float hour = (float)sim.hour() + (float)sim.minuteOfHour() / 60.f;
  const float day = clamp01((hour - 4.7f) / 1.5f) * clamp01((20.8f - hour) / 1.5f);
  if (!started_) minute_ = sim.minute();
  beds(mix, sim, day, dt);
  insects(mix, sim, day, dt);
  people(mix, sim, crowd, dt);
  shows(mix, sim, crowd, dt, speed);
  bells(mix, sim, speed);
  fight(mix, sim, fights, jumped);
  started_ = true;
}

void Soundscape::beds(Mixer& mix, const Sim& sim, float day, float dt) {
  const Surroundings& s = here_;
  const bool winter = sim.season() == 3, cave = sim.player.cave >= 0, indoors = cave || s.building >= 0;
  // the wind changes slowly: anything faster sounds like waves
  if (std::fabs(gust_ - gustTo_) < 0.05f) gustTo_ = rng_.f();
  gust_ += std::clamp(gustTo_ - gust_, -0.02f * dt, 0.02f * dt);
  const float height = clamp01(sim.world.heightAt(sim.player.pos.x, sim.player.pos.y) / 250.f);
  const float open = 1.f - std::max(0.6f * s.woods, 0.7f * s.town);
  const float out = cave ? 0.12f : (indoors ? 0.35f : 1.f), wall = indoors ? 0.8f : 0.f;
  const float wind = (0.04f + 0.1f * open + 0.25f * height) * (0.75f + 0.5f * gust_) * (winter ? 1.4f : 1.f);
  mix.setBed(SND_wind, out * wind, wall);
  mix.setBed(SND_sea, out * 0.8f * s.sea, std::max(wall, 0.35f * (1.f - s.sea)), s.toSea, 1.f);
  mix.setBed(SND_river, out * 0.7f * s.river, wall, s.toRiver, 1.f);
  mix.setBed(SND_leaves, out * s.woods * (0.12f + 0.12f * gust_) * (winter ? 0.4f : 1.f), wall, s.toWoods, 1.f);
  mix.setBed(SND_murmur, 0.75f * bustle_, 0);
  mix.setBed(SND_fire, 0.6f * s.hearth, 0);

  float wet = 0.03f + 0.05f * s.town + 0.05f * s.woods, seconds = 0.5f;
  if (cave) wet = 0.45f, seconds = 2.2f;
  else if (indoors) {
    const Building& b = sim.world.buildings[(size_t)s.building];
    const bool church = b.structureId == "temple";
    wet = church ? 0.4f : 0.16f;
    seconds = church ? 2.4f : std::min(0.9f, 0.25f + b.w * b.d / 300.f);
  }
  mix.setRoom(wet, seconds);
}

// Now and then one cricket in the grass, on warm nights.
void Soundscape::insects(Mixer& mix, const Sim& sim, float day, float dt) {
  static const float kWarm[4] = {0.6f, 1.f, 0.6f, 0.f};  // spring, summer, autumn, winter
  if (here_.building >= 0 || sim.player.cave >= 0 || !now(0.07f * (1.f - day) * kWarm[sim.season() & 3] * here_.fields, dt)) return;
  const float a = rng_.range(0.f, 6.2831853f), d = rng_.range(8.f, 25.f);
  mix.play({SND_cricket, {sim.player.pos.x + std::cos(a) * d, sim.player.pos.y + std::sin(a) * d}, 0.12f, 8, 45, rng_.range(0.95f, 1.05f)});
}

// Street talk and stallholders, too far off to follow, and tools at work, each from where it is done.
void Soundscape::people(Mixer& mix, const Sim& sim, const Crowd& crowd, float dt) {
  const Vec2 at = sim.player.pos;
  talkers_.clear();
  for (auto& [id, w] : workers_) w.near = false;
  for (const Body& b : crowd.bodies()) {
    if (b.lying || b.held || std::fabs(b.pos.x - at.x) > 60.f || std::fabs(b.pos.y - at.y) > 60.f) continue;
    const Agent& a = sim.agents[(size_t)b.agent];
    if (b.building == here_.building && b.floor == here_.floor && dist(b.pos, at) < 22.f && (b.chatWith >= 0 || (b.arrived && (a.activity == ACT_social || (a.activity == ACT_work && b.building < 0 && here_.town > 0.5f))))) talkers_.push_back(&b);
    if (!b.arrived || a.activity != ACT_work) continue;
    const SoundId id = soundOfTrade(sim.jobs.at(a.job).id, b.agent);
    if (id == SND_COUNT) continue;
    auto it = workers_.find(b.agent);
    if (it == workers_.end()) {
      if (workers_.size() >= 2) continue;  // more at once would only be a din
      it = workers_.emplace(b.agent, Worker{rng_.range(0.f, 3.f), rng_.irange(4, 9)}).first;
    }
    Worker& w = it->second;
    w.near = true;
    if ((w.next -= dt) > 0.f) continue;
    mix.play({id, b.pos, id == SND_saw ? 0.25f : 0.5f, 3.5f, 60, rng_.range(0.96f, 1.04f), muffleTo(b)});
    // a run of strokes, then a look at the work
    const bool rest = --w.left <= 0;
    if (rest) w.left = id == SND_saw ? rng_.irange(1, 3) : rng_.irange(4, 10);
    w.next = rest ? rng_.range(8.f, 20.f) : (id == SND_saw ? 2.5f : (id == SND_anvil ? rng_.range(0.62f, 0.7f) : rng_.range(0.4f, 0.5f)));
  }
  for (auto it = workers_.begin(); it != workers_.end();) it = it->second.near ? std::next(it) : workers_.erase(it);
  if (!talkers_.empty() && now(0.06f + 0.05f * (float)std::min<size_t>(8, talkers_.size()), dt)) {
    const Body& b = *talkers_[(size_t)rng_.irange(0, (int)talkers_.size() - 1)];
    mix.play({SND_voice, b.pos, 0.3f, 2.5f, 30, rng_.range(0.93f, 1.07f)});
  }
}

// Performers: one tune after the other, a story told in many sentences, coins in the hat and the applause at the end.
void Soundscape::shows(Mixer& mix, const Sim& sim, const Crowd& crowd, float dt, float speed) {
  constexpr float kHear = 55.f;
  for (auto& [id, p] : playing_) p.near = false;
  for (const Show& s : sim.shows.now) {
    if (speed > 8.f || dist(s.at, sim.player.pos) > kHear) continue;  // no tunes while time flies
    const Body* b = crowd.bodyOf(s.performer);
    if (!b || !b->arrived || b->held) continue;
    const auto [it, fresh] = playing_.try_emplace(s.performer);
    Playing& p = it->second;
    p.near = true;
    if (fresh) p.takings = s.takings;
    const float wall = muffleTo(*b);
    if (s.takings > p.takings) p.takings = s.takings, mix.play({SND_coin, s.at, 0.2f, 2.f, 18, rng_.range(0.95f, 1.1f), wall, rng_.range(0.f, 0.8f)});
    const int listeners = s.listeners();
    if (s.applause(sim.minute()) && !p.clapped && listeners > 1) {
      mix.play({SND_applause, s.at, std::min(0.45f, 0.12f + 0.025f * (float)listeners), 4.f, 50, rng_.range(0.95f, 1.05f), wall});
      p.clapped = true;
    }
    if (!s.playing(sim.minute()) || (p.next -= dt) > 0.f) continue;
    const bool tune = s.act == PF_lute || s.act == PF_pipe || s.act == PF_drum;
    if (tune) {
      const SoundId id = s.act == PF_lute ? SND_lute : (s.act == PF_pipe ? SND_pipe : SND_drum);
      mix.play({id, b->pos, s.act == PF_lute ? 0.6f : 0.42f, 5.f, kHear, 1.f, wall});
      p.next = rng_.range(14.f, 17.f);
    } else {
      mix.play({SND_voice, b->pos, 0.5f, 3.5f, 35, s.act == PF_story ? rng_.range(0.88f, 0.98f) : rng_.range(1.f, 1.12f), wall});
      p.next = s.act == PF_story ? rng_.range(1.8f, 3.2f) : rng_.range(5.f, 12.f);  // a juggler has their hands full
    }
  }
  for (auto it = playing_.begin(); it != playing_.end();) it = it->second.near ? std::next(it) : playing_.erase(it);
}

void Soundscape::birds(Mixer& mix, const Sim& sim, const std::vector<wild::BirdCall>& calls) {
  struct Call { SoundId id, alarm; float gain, near, range; };
  static const Call kCalls[wild::BI_COUNT] = {
      {SND_songbird, SND_songbirdAlarm, 0.35f, 7, 60}, {SND_crow, SND_crowAlarm, 0.45f, 9, 90}, {SND_gull, SND_gull, 0.4f, 10, 90},
      {SND_owl, SND_owl, 0.5f, 12, 100},             {SND_hen, SND_henAlarm, 0.3f, 3, 25},    {SND_rooster, SND_rooster, 0.5f, 12, 150}};
  for (const wild::BirdCall& c : calls) {
    const Call& k = kCalls[c.kind];
    // of those too far off to watch, one at a time is enough
    if (dist(c.pos, sim.player.pos) > 15.f) {
      if (birdRest_ > 0.f || dist(c.pos, sim.player.pos) > k.range) continue;
      birdRest_ = rng_.range(3.f, 8.f);
    }
    // every bird keeps its own pitch, and a songbird its own song
    Shot s{c.alarm ? k.alarm : k.id, c.pos, k.gain, k.near, k.range, (0.93f + 0.02f * (float)(c.bird % 8)) * rng_.range(0.99f, 1.01f), here_.building >= 0 ? 0.8f : 0.f};
    s.up = c.y - sim.player.y;
    if (s.id == SND_songbird) s.take = (int)(c.bird / 8 % 4) + 4 * rng_.irange(0, 1);
    mix.play(s);
  }
}

void Soundscape::herds(Mixer& mix, const Sim& sim, const std::vector<wild::HerdAnimal>& beasts, float dt, float speed) {
  herdRest_ -= dt;
  if (herdRest_ > 0.f || speed <= 0.f || wild::Wildlife::night(sim)) return;
  int n = 0;
  const wild::HerdAnimal* who = nullptr;
  for (const wild::HerdAnimal& h : beasts)
    if (dist(h.a.f.pos, sim.player.pos) < 55.f && rng_.f() * (float)++n < 1.f) who = &h;
  if (!who) return;
  herdRest_ = rng_.range(3.f, 9.f) / std::min(2.f, 0.6f + 0.02f * (float)n);
  if (who->a.species == wild::SP_horse) return;  // GUESS: no neighing yet
  const SoundId call = who->a.species == wild::SP_cow ? SND_moo : (who->a.species == wild::SP_sheep ? SND_baa : SND_bleat);
  // the young have thin, high voices, and every beast its own
  const float pitch = (1.f + 1.1f * std::max(0.f, 0.95f - who->a.size)) * (0.92f + 0.02f * (float)(who->beast % 9));
  mix.play({call, who->a.f.pos, call == SND_moo ? 0.5f : 0.35f, call == SND_moo ? 8.f : 5.f, 70, pitch, here_.building >= 0 ? 0.7f : 0.f});
}

// The temple rings at six, at noon and at six.
void Soundscape::bells(Mixer& mix, const Sim& sim, float speed) {
  const int32_t was = minute_;
  minute_ = sim.minute();
  if (minute_ <= was || minute_ - was > 15 || speed > 8.f) return;  // time was skipped, or flies
  if (minute_ / 360 == was / 360 || sim.hour() < 6) return;
  const Building* t = sim.world.findPublic(sim.player.settlement, "temple");
  if (!t) return;
  for (int k = 0; k < 3; ++k) mix.play({SND_bell, {t->x, t->y}, 0.5f, 30, 450, 1, here_.building >= 0 && here_.building != t->id ? 0.7f : 0.f, 2.4f * (float)k});
}

void Soundscape::fight(Mixer& mix, const Sim& sim, Skirmish& fights, bool jumped) {
  const Player& pl = sim.player;
  const Vec2 hand{pl.pos.x + 0.6f * std::cos(pl.yaw), pl.pos.y + 0.6f * std::sin(pl.yaw)};
  auto ready = [&](uint8_t weapon, Vec2 at, bool out) {
    if (weapon != WP_fists) mix.play({steel(weapon) ? (out ? SND_draw : SND_sheathe) : SND_rustle, at, 0.5f, 2, 35, weapon == WP_knife ? 1.25f : 1.f});
  };
  if (!jumped && (pl.weaponDrawn != drawn_ || (pl.weaponDrawn && pl.weapon != weapon_))) ready(pl.weaponDrawn ? pl.weapon : weapon_, hand, pl.weaponDrawn);
  drawn_ = pl.weaponDrawn;
  weapon_ = pl.weapon;

  // blades and sticks through the air
  std::unordered_map<int, uint8_t> phases;
  auto watch = [&](int who, const Fighter& f, Vec2 at) {
    phases[who] = f.phase;
    auto it = phases_.find(who);
    if (it == phases_.end()) {
      if (who != kPlayer && !jumped) ready(f.weapon, at, true);
      return;
    }
    if (f.phase != PH_swing || it->second == PH_swing) return;
    const bool heavy = f.weapon == WP_cudgel || f.weapon == WP_sword;
    const float rate = (f.weapon == WP_fists ? 0.85f : (f.weapon == WP_sword ? 1.2f : 1.f)) * (f.dir == DIR_thrust ? 1.15f : 1.f);
    mix.play({heavy ? SND_swishHeavy : SND_swish, at, f.weapon == WP_fists ? 0.25f : 0.5f, 2, 30, rate * rng_.range(0.95f, 1.05f)});
  };
  watch(kPlayer, fights.player(), hand);
  for (const Combatant& c : fights.fighters()) watch(c.agent, c.f, c.f.pos);
  phases_.swap(phases);

  for (const Clash& c : fights.takeClashes()) {
    const float rate = rng_.range(0.94f, 1.06f);
    if (c.outcome == OUT_blocked) {
      if (steel(c.weapon) && steel(c.guard)) mix.play({SND_clang, c.at, 0.95f, 3, 90, rate * (c.weapon == WP_knife || c.guard == WP_knife ? 1.2f : 1.f)});
      else if (c.weapon == WP_fists) mix.play({SND_thump, c.at, 0.4f, 3, 30, rate * 1.2f});
      else mix.play({SND_knock, c.at, 0.9f, 3, 70, rate});
      continue;
    }
    mix.play({!weapon(c.weapon).blunt ? SND_cut : SND_thump, c.at, c.weapon == WP_fists ? 0.65f : 0.9f, 3, 50, rate * (c.weapon == WP_fists ? 1.2f : 1.f)});
    if (c.victim != kNobody && (c.felled || rng_.chance(0.6f))) {  // the same person always has the same voice; the player has a deep one
      Shot s{SND_grunt, c.at, 0.45f, 3, 45, rng_.range(0.95f, 1.05f), 0, 0.05f};
      s.take = c.victim == kPlayer ? 2 * rng_.irange(0, 3) : c.victim % 8;
      mix.play(s);
    }
    if (c.felled) mix.play({SND_fall, c.at, 0.8f, 3, 45, rate, 0, 0.25f});
  }
}

}  // namespace audio
