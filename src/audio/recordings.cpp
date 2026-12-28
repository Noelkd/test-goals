#include "audio/recordings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "audio/soundscape.h"
#include "core/util.h"

namespace audio {

using namespace combat;

namespace {
constexpr int kFps = 60;

struct Stage {
  Sim& sim;
  std::shared_ptr<const Bank> bank;
  std::string dir;
  Crowd crowd;
  Skirmish fights;
  wild::Birds birds;
  bool ok = true;

  // Plays `seconds` at normal speed from where the player stands; act(t, dt) moves them.
  template <class Act>
  void record(const char* name, float seconds, Act&& act) {
    crowd.reset(sim);
    birds.reset(sim);
    int calls = 0;
    Mixer mix;
    Soundscape scape;
    mix.setBank(bank);
    Samples out;
    std::vector<float> frame((size_t)(2 * kRate / kFps));
    const float dt = 1.f / kFps, lead = 2.f;  // the beds are at full strength when the recording starts
    float clock = 0;
    for (int i = 0; i < (int)((seconds + lead) * kFps); ++i) {
      const float t = (float)i * dt - lead;
      if (t >= 0) act(t, dt);
      if ((clock += dt) >= 1.f) clock -= 1.f, sim.tick();
      crowd.update(sim, dt);
      birds.update(sim, crowd, {}, dt);
      scape.update(mix, sim, crowd, fights, dt, 1);
      const auto heard = birds.takeCalls();
      calls += (int)heard.size();
      scape.birds(mix, sim, heard);
      mix.render(frame.data(), (int)frame.size() / 2);
      if (t >= 0) out.insert(out.end(), frame.begin(), frame.end());
    }
    double e = 0;
    float peak = 0;
    for (float v : out) e += (double)v * v, peak = std::max(peak, std::fabs(v));
    std::printf("  %-22s %4.0f s   level %5.1f dB   peak %.2f   %d birds, %d calls\n", name, seconds, 10.0 * std::log10(e / (double)out.size() + 1e-12), peak, (int)birds.birds().size(), calls);
    ok = writeWav(util::pathJoin(dir, std::string(name) + ".wav"), out, 2) && ok;
  }

  void stand(Vec2 at, Vec2 facing) {
    sim.player.pos = at;
    sim.player.floor = 0;
    sim.player.y = sim.world.groundAt(at.x, at.y);
    sim.player.yaw = std::atan2(facing.y - at.y, facing.x - at.x);
    sim.updatePlayerSettlement();
  }
  void clock(int hour) {  // the time in between is lived through, so that everybody is where they belong
    do sim.tick();
    while (sim.hour() != hour || sim.minuteOfHour() != 5);
  }
  void look(float dt) { sim.player.yaw = wrapAngle(sim.player.yaw + 0.35f * dt); }
};
}  // namespace

bool writeRecordings(Sim& sim, const std::string& dir) {
  std::error_code ec;
  std::filesystem::create_directories(util::pathJoin(dir, "single"), ec);
  const double t0 = util::nowSeconds();
  Stage s{sim, std::make_shared<const Bank>(makeBank()), dir, {}, {}, {}, true};
  std::printf("Sounds made in %.2f s\n", util::nowSeconds() - t0);
  for (int id = 0; id < SND_COUNT; ++id)
    for (size_t k = 0; k < s.bank->clips[(size_t)id].size(); ++k)
      s.ok = writeWav(util::pathJoin(dir, util::fmt("single/%s_%d.wav", soundName((uint8_t)id), (int)k + 1)), s.bank->clips[(size_t)id][k], 1) && s.ok;

  const World& w = sim.world;
  const Settlement& town = w.settlements[(size_t)std::max(0, w.portIndex)];
  Player& pl = sim.player;
  pl.settlement = town.id;
  s.fights.reset(sim);
  // the best place on the island for something, on a coarse grid and away from the towns
  auto best = [&](auto&& score) {
    Vec2 at = town.plaza;
    float top = -1e9f;
    for (int y = 12; y < w.S - 12; y += 5)
      for (int x = 12; x < w.S - 12; x += 5) {
        const Vec2 p = w.cellCenter(x, y);
        if (w.isWaterCell(x, y) || w.heightAt(p.x, p.y) < 0.6f) continue;
        const Surroundings a = lookAround(w, p);
        const float v = score(a) - 2.f * a.town;
        if (v > top) top = v, at = p;
      }
    return at;
  };
  auto turning = [&](float, float dt) { s.look(dt); };

  s.clock(9);
  s.stand(town.dock, town.plaza);
  s.record("harbour_morning", 20, turning);
  s.clock(12);
  s.stand(town.plaza, town.center);
  s.record("market_noon", 20, turning);
  if (const Building* t = w.findPublic(town.id, "tavern")) {
    s.clock(20);
    s.stand(t->toWorld(0, t->d * 0.2f), {t->x, t->y});
    s.record("tavern_evening", 15, turning);
  }
  for (int i = 0; i < (int)w.buildings.size(); ++i)
    if (w.buildings[(size_t)i].settlement == town.id && w.buildings[(size_t)i].spriteName == "forge") {
      const Building& b = w.buildings[(size_t)i];
      s.clock(10);
      s.stand(b.toWorld(0, b.d * 0.5f + 3.f), {b.x, b.y});
      s.record("outside_a_forge", 15, turning);
      break;
    }
  const Vec2 field = best([](const Surroundings& a) { return a.fields - a.sea - a.river - a.woods; });
  s.clock(14);
  s.stand(field, town.center);
  s.record("field_afternoon", 20, turning);
  s.clock(23);
  s.stand(field, town.center);
  s.record("field_night", 30, turning);
  const Vec2 woods = best([](const Surroundings& a) { return a.woods - a.sea - a.river; });
  s.clock(7);
  s.stand(woods, town.center);
  s.record("woods_morning", 20, turning);
  s.clock(23);
  s.stand(woods, town.center);
  s.record("woods_night", 20, turning);
  s.clock(14);
  s.stand(best([](const Surroundings& a) { return a.river + 0.3f * a.fields - a.sea; }), town.center);
  s.record("river_afternoon", 15, turning);

  // a fight with an outlaw, sword against sword, neither of whom gets hurt until the last seconds
  s.clock(20);
  s.crowd.reset(sim);
  const int foe = s.fights.lurkingOutlaw(sim, s.crowd, 1e9f);
  const int swords = sim.econ.index("weapons");
  if (foe >= 0 && swords >= 0) {
    const Agent& a = sim.agents[(size_t)foe];
    for (Agent& o : sim.agents)  // one at a time
      if (o.id != a.id && dist({o.x, o.y}, {a.x, a.y}) < 120.f) o.x += 400.f;
    s.stand({a.x + 9.f, a.y}, {a.x, a.y});
    pl.goods[(size_t)swords] = std::max(1, pl.goods[(size_t)swords]);
    pl.weapon = WP_sword;
    pl.health = 100;
    float held = 0;
    int swing = 0;
    bool begun = false;
    s.record("fight_at_dusk", 25, [&](float t, float dt) {
      if (!begun && t > 1.f) begun = true, pl.weaponDrawn = true;
      pl.health = 100;
      if (Combatant* o = begun ? s.fights.engage(sim, s.crowd, foe, kPlayer) : nullptr) {
        o->f.weapon = WP_sword;
        if (t < 17.f) o->f.health = 100;
      }
      PlayerInput in;
      const Combatant* c = s.fights.find(foe);
      if (c && c->f.phase != PH_down) {
        const Vec2 to = c->f.pos - pl.pos;
        const float d = std::max(0.1f, dist(c->f.pos, pl.pos));
        pl.yaw = std::atan2(to.y, to.x);
        if (d > 1.7f && d < 8.f) pl.pos = pl.pos + to * (std::min(3.f * dt, d - 1.7f) / d);
        if ((c->f.phase == PH_windup || c->f.phase == PH_swing) && d < 3.f && s.fights.player().phase != PH_swing) {
          in.blockHeld = true, in.dir = blockFor(c->f.dir), held = 0;
        } else if (d < 2.4f && held <= 0.f && s.fights.player().phase == PH_idle) {
          in.attackPressed = in.attackHeld = true, in.dir = (Dir)(swing++ % DIR_COUNT), held = 0.1f;
        } else {
          in.attackHeld = (held -= dt) > 0.f;
        }
      }
      s.fights.update(sim, s.crowd, in, dt);
    });
  }
  return s.ok;
}

}  // namespace audio
