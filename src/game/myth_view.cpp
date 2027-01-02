// Goblins, orcs, dwarves and beasts in the game client: hands them and their camps to the renderer, runs the
// conversations with them, and starts the game next to one (--myth). How they live is in src/myth, how they look in
// game/creature.cpp and game/beast.cpp.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"
#include "raymath.h"

using namespace myth;

namespace {
float yawTo(Vec2 from, Vec2 to) { return std::atan2(to.y - from.y, to.x - from.x); }

Color markOf(uint8_t race) {
  switch (race) {
    case RC_goblin: return {150, 190, 70, 255};
    case RC_orc: return {214, 92, 58, 255};
    case RC_dwarf: return {226, 180, 88, 255};
    case RC_unicorn: return {238, 232, 250, 255};
    case RC_werewolf: return {130, 150, 200, 255};
    case RC_vampire: return {200, 40, 90, 255};
    default: return {92, 190, 104, 255};
  }
}

std::string titled(std::string s) {
  if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
  return s;
}

std::string placeOf(const Being& b, const Band& band) {
  const std::string race = titled(breed(b.race).name);
  if (b.agent >= 0) return race;
  return race + (b.chief && breed(b.race).folk != FK_none ? " chief of " : " of ") + band.name;
}
}  // namespace

void App::drawMyth() {
  const Vector3 ahead = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
  CreatureRenderer& draw = renderer_.creatures;
  draw.begin(camera_.position, ahead, (float)GetTime(), std::min(dt_, 0.1f));
  renderer_.fires.clear();
  const World& w = sim_.world;
  const Vec2 cam{camera_.position.x, camera_.position.z};
  auto on = [&](Vec2 p) { return Vector3{p.x, w.surfaceAt(p.x, p.y) - 0.03f, p.y}; };

  for (size_t i = 0; i < realm_.bands().size(); ++i) {
    const Band& b = realm_.bands()[i];
    if (dist(b.home, cam) > draw.radius) continue;
    int alive = 0;
    for (int k = b.first; k < b.first + b.count; ++k) alive += realm_.beings()[(size_t)k].alive();
    if (b.race == RC_goblin || b.race == RC_orc || b.race == RC_dwarf) {
      draw.prop(CampProp::Hearth, on(b.home), (float)i);
      if (alive) renderer_.fires.push_back({b.home.x, w.surfaceAt(b.home.x, b.home.y) + 0.55f, b.home.y});
      for (const Vec2& t : b.tents) {
        Vector3 at = on(t);
        // the lowest corner has to touch the ground
        for (int k = 0; k < 6; ++k) at.y = std::min(at.y, w.surfaceAt(t.x + 1.5f * std::cos((float)k * 1.05f), t.y + 1.5f * std::sin((float)k * 1.05f)) - 0.03f);
        draw.prop(b.race == RC_dwarf ? CampProp::Hold : (b.race == RC_orc ? CampProp::WarTent : CampProp::HideTent), at, yawTo(t, b.home));
      }
      const Vec2 side{b.home.x + 5.2f, b.home.y + 1.0f};
      draw.prop(b.race == RC_dwarf ? CampProp::Anvil : CampProp::Totem, on(side), yawTo(side, b.home) + PI, b.race == RC_goblin ? 0.8f : 1.f);
    } else if (b.race == RC_treant || b.race == RC_unicorn) {  // old stones mark the place
      const int n = b.race == RC_treant ? 5 : 3;
      for (int k = 0; k < n; ++k) {
        const float a = 2.f * PI * (float)k / (float)n + (float)(i % 7), r = b.race == RC_treant ? 7.f : 5.f;
        draw.prop(CampProp::Stone, on({b.home.x + std::cos(a) * r, b.home.y + std::sin(a) * r}), a, 0.75f + 0.12f * (float)((k * 5 + (int)i) % 5));
      }
    }
  }

  for (size_t i = 0; i < realm_.beings().size(); ++i) {
    const Being& b = realm_.beings()[i];
    if (!b.near || !b.present) continue;
    const Band& band = realm_.bands()[(size_t)b.band];
    const float speed = std::hypot(b.f.vel.x, b.f.vel.y);
    if (b.race == RC_unicorn) {
      wild::Animal a;
      a.id = 0xF0000000u + (uint32_t)i;
      a.species = wild::SP_unicorn;
      a.male = !b.woman;
      a.size = 0.95f + 0.1f * (float)(b.seed & 63) / 63.f;
      a.f = b.f;
      a.f.pos = b.f.pos;
      a.mood = !b.alive() ? wild::MD_dead : (speed > 5.f ? wild::MD_flee : (speed > 0.2f ? wild::MD_roam : (b.deed == DD_work ? wild::MD_graze : wild::MD_alert)));
      a.moodFor = 1.f;
      a.speed = speed;
      a.stride = strides_[i] = std::fmod(strides_[i] + speed * dt_ * (speed > 5.f ? 1.9f : 3.4f), 2.f * PI);
      a.deadFor = b.downFor;
      renderer_.beasts.add(a, w);
      continue;
    }
    CreatureRenderer::Creature c;
    c.id = (uint32_t)i;
    c.race = b.race, c.chief = b.chief, c.woman = b.woman, c.seed = b.seed;
    c.pos = on(b.f.pos);
    c.yaw = b.f.yaw;
    const bool there = dist(b.f.pos, b.goal) < 1.5f && b.target == combat::kNobody && speed < 0.2f;
    if (!b.alive()) {
      const float k = std::min(1.f, b.downFor / 0.6f);
      c.down = std::max(0.01f, k * k);
    } else if (b.deed == DD_sleep && there && b.race != RC_treant) {
      c.down = 1.f;
    } else if (there) {
      switch (b.deed) {
        case DD_eat: c.act = FigureAct::Eat, c.sitting = true; break;
        case DD_rest: c.sitting = breed(b.race).folk != FK_none; break;
        case DD_work: c.act = b.race == RC_dwarf ? FigureAct::Hammer : (b.race == RC_treant ? FigureAct::Reach : (b.seed & 1 ? FigureAct::Stir : FigureAct::Fine)); break;
        case DD_trade: c.act = FigureAct::Talk; break;
        case DD_plunder: c.act = FigureAct::Stir; break;
        default: break;
      }
      if (modal_ == Modal::Parley && parley_.who == (int)i) c.act = FigureAct::Talk, c.sitting = false;
      if (c.sitting) draw.prop(CampProp::Stump, c.pos, (float)i, b.race == RC_orc ? 1.35f : 0.85f);
    }
    auto it = renderer_.fighting.find(combat::kMyth - (int)i);
    if (it != renderer_.fighting.end()) c.fighting = true, c.hand = it->second.hand, c.turn = it->second.turn;
    Vector3 grip{};
    const bool drawn = draw.add(c, &grip);
    if (it != renderer_.fighting.end()) {
      it->second.grip = grip;
      it->second.drawn = drawn && b.f.weapon != combat::WP_claws && b.f.weapon != combat::WP_talons && b.f.weapon != combat::WP_bough;
    }
    if (drawn && band.party.kind == Party::Caravan && b.inParty && b.chief && dayFactor() < 0.6f) renderer_.fires.push_back({grip.x, grip.y + 0.1f, grip.z});
  }
}

// ============================================================ talking

bool App::startParley() {
  const int who = realm_.inFront(sim_);
  if (who < 0 || !realm_.startParley(sim_, who, parley_)) return false;
  const Being& b = realm_.beings()[(size_t)who];
  lookAtSpeaker(b.f.pos, sim_.world.surfaceAt(b.f.pos.x, b.f.pos.y), breed(b.race).height);
  setModal(Modal::Parley);
  return true;
}

void App::updateParley() {
  for (int k = 0; k < 9; ++k)
    if (IsKeyPressed(KEY_ONE + k) || IsKeyPressed(KEY_KP_1 + k)) {
      realm_.choose(sim_, parley_, (size_t)k);
      break;
    }
  if (parley_.open && IsKeyPressed(KEY_E)) realm_.endParley(parley_);
  if (!parley_.open && modal_ == Modal::Parley) modal_ = Modal::None;
}

void App::drawParley(ScreenSize screen) {
  if (!parley_.open) return;
  const Being& b = realm_.beings()[(size_t)parley_.who];
  std::vector<TalkLine> log;
  for (const Parley::Said& s : parley_.log) log.push_back({s.player, s.text});
  std::vector<TalkChoice> choices;
  for (const Parley::Choice& c : parley_.choices) choices.push_back({c.text, c.enabled, c.act == Say::Trade || c.act == Say::Toll});
  // nobody introduces themselves with a fang at one's throat
  const std::string name = b.race == RC_vampire ? "A pale stranger" : b.name;
  const std::string who = b.race == RC_vampire ? "their feet leave no tracks" : placeOf(b, realm_.bands()[(size_t)b.band]);
  const int chosen = talkPanel(screen, name, who, log, choices);
  if (chosen >= 0) realm_.choose(sim_, parley_, (size_t)chosen);
  if (!parley_.open && modal_ == Modal::Parley) modal_ = Modal::None;
}

// Who is that? In the corner where villagers are described.
bool App::drawBeingCard(ScreenSize screen) {
  if (sim_.player.cave >= 0) return false;  // whoever is near stands on the hill above
  const Being* best = nullptr;
  float bd = 14.f;
  for (const Being& b : realm_.beings())
    if (b.near && b.alive() && b.present && dist(b.f.pos, sim_.player.pos) < bd) bd = dist(b.f.pos, sim_.player.pos), best = &b;
  if (!best) return false;
  const Breed& k = breed(best->race);
  const Band& band = realm_.bands()[(size_t)best->band];
  const float w = 440, h = 104;
#ifdef TEST_GOALS_MOBILE
  const Rectangle r{16, 190, w, h};
#else
  const Rectangle r{16, screen.h - h - 144, w, h};
#endif
  ui::panel(r);
  const bool secret = best->agent >= 0;  // a werewolf does not say whose bed it left
  ui::label(secret ? titled(k.name).c_str() : best->name.c_str(), r.x + 14, r.y + 8, 20, ui::th.accent);
  const std::string what = secret ? std::string("One of the people of ") + sim_.world.settlements[sim_.agents[(size_t)best->agent].settlement].name + ", by day"
                                  : placeOf(*best, band) + "  ·  " + (best->target != combat::kNobody ? "fighting" : deedName(best->deed));
  ui::label(what.c_str(), r.x + 14, r.y + 36, 16, ui::th.text);
  std::string how;
  Color c = ui::th.good;
  if (k.folk != FK_none) {
    const bool war = sim_.diplomacy.atWar(k.folk, FK_human);
    const float g = sim_.diplomacy.grudge(k.folk, FK_human);
    how = war ? "At war with the humans" : (g < 25.f ? "At peace with the humans" : (g < 60.f ? "An uneasy peace with the humans" : "On the brink of war with the humans"));
    c = war ? ui::th.bad : (g < 25.f ? ui::th.good : ui::th.warn);
  } else {
    how = k.evil ? "Hunts at night" : (best->race == RC_unicorn ? "Heals the gentle, and shuns drawn steel" : "Guards the forest");
    if (k.evil) c = ui::th.bad;
  }
  if (const std::string booty = realm_.booty(sim_, *best); !booty.empty()) how = "Carries " + booty, c = ui::th.bad;
  else if (band.passage > sim_.minute() && k.evil) how += util::fmt("  ·  leaves you alone for %d h", std::max(1, (band.passage - sim_.minute()) / 60));
  ui::label(how.c_str(), r.x + 14, r.y + 62, 16, c);
  return true;
}

void App::drawCamps(Rectangle map, float scale) {
  for (const Band& b : realm_.bands()) {
    if (!onMap(b)) continue;
    const Vec2 at = whereIs(b);
    const Vector2 p{map.x + at.x * scale, map.y + at.y * scale};
    const Color c = markOf(b.race);
    DrawPoly(p, 3, 8.f, 30.f, {20, 20, 26, 230});
    DrawPoly(p, 3, 5.5f, 30.f, c);
    if (campMarkAt(GetMousePosition(), map, scale) != (int)(&b - realm_.bands().data())) continue;
    const Being& first = realm_.beings()[(size_t)b.first];
    const std::string text = first.agent >= 0 ? util::fmt("%s, %s", first.name.c_str(), breed(b.race).name) : b.name + ", " + breed(b.race).plural;
    DrawRectangleRounded({p.x + 10, p.y - 12, ui::textW(text.c_str(), 16) + 12, 22}, 0.3f, 6, {18, 22, 32, 225});
    ui::label(text.c_str(), p.x + 16, p.y - 10, 16, c);
  }
}

bool App::onMap(const Band& b) const {
  if (b.race == RC_werewolf || b.race == RC_vampire) return kShowAllFolk && realm_.beings()[(size_t)b.first].alive();
  return kShowAllFolk || b.known;
}

Vec2 App::whereIs(const Band& b) const {
  const Being& first = realm_.beings()[(size_t)b.first];
  if (first.agent < 0) {
    if (breed(b.race).folk != FK_none) return b.home;
    for (int i = b.first; i < b.first + b.count; ++i)  // unicorns and treants wander about their woods
      if (realm_.beings()[(size_t)i].alive()) return realm_.beings()[(size_t)i].f.pos;
    return b.home;
  }
  if (first.present) return first.f.pos;
  const Agent& a = sim_.agents[(size_t)first.agent];  // a villager like any other, by day
  return {a.x, a.y};
}

int App::campMarkAt(Vector2 mouse, Rectangle map, float scale) const {
  int best = -1;
  float bd = 10.f;
  for (size_t i = 0; i < realm_.bands().size(); ++i) {
    const Band& b = realm_.bands()[i];
    const float d = Vector2Distance(mouse, {map.x + whereIs(b).x * scale, map.y + whereIs(b).y * scale});
    if (onMap(b) && d < bd) bd = d, best = (int)i;
  }
  return best;
}

bool App::standBefore(Vec2 at, float away) {
  Player& pl = sim_.player;
  bool found = false;
  for (int k = 0; k < 24 && !found; ++k) {
    const float ang = (float)k * 0.7f;
    const Vec2 p{at.x + std::cos(ang) * away, at.y + std::sin(ang) * away};
    if (sim_.world.blocked(p.x, p.y, 0.5f) || realm_.inTent(p, 1.f) || sim_.world.heightAt(p.x, p.y) < 0.6f || !combat::clearLine(sim_.world, p, at)) continue;
    pl.pos = p;
    found = true;
  }
  pl.yaw = yawTo(pl.pos, at);
  pl.pitch = 0;
  return found;
}

// From the map. Goblins and orcs stop whoever comes near, so there the player arrives at a distance.
void App::visitCamp(int band) {
  const Band& b = realm_.bands()[(size_t)band];
  const Being& first = realm_.beings()[(size_t)b.first];
  const Vec2 at = whereIs(b);
  const bool villager = first.agent >= 0 && !first.present;
  if (standBefore(at, villager ? 4.f : (breed(b.race).evil ? 35.f : (first.agent < 0 && breed(b.race).folk == FK_none ? 14.f : 19.f)))) arrive(sim_.world.groundAt(sim_.player.pos.x, sim_.player.pos.y));
  else travelTo(at);
  if (villager)
    toast(util::fmt("By day the %s is %s, a villager. %s", breed(b.race).name, first.name.c_str(), b.race == RC_werewolf ? "They turn after 21:00, on three nights in eight." : "They go out after 21:00."), 0);
}

// --myth RACE: near one of them, when they are up and about.
void App::startAtMyth(const std::string& what) {
  int r = 0;
  while (r < RC_COUNT && what != breed((uint8_t)r).name) ++r;
  const bool night = r == RC_werewolf || r == RC_vampire;
  if (r < RC_COUNT) {
    sim_.setHour(night ? 21 : (r == RC_goblin ? 17 : 10));
    sim_.advance(night ? 45 : 5);
    realm_.live(sim_);
  }
  const Being* who = nullptr;
  for (const Being& b : realm_.beings())
    if (b.race == r && b.alive() && b.present && !b.inParty && (!who || dist(b.f.pos, sim_.player.pos) < dist(who->f.pos, sim_.player.pos))) who = &b;
  if (!who) {
    toast(r == RC_COUNT ? "Nobody here has heard of a \"" + what + "\"." : "There is no " + what + " about on this island.", 1);
    return;
  }
  const bool camp = breed((uint8_t)r).folk != FK_none;
  const Vec2 at = camp ? realm_.bands()[(size_t)who->band].home : who->f.pos;
  Player& pl = sim_.player;
  pl.pos = at, pl.floor = 0;
  standBefore(at, camp ? 19.f : (r == RC_treant ? 16.f : 14.f));
  playerY_ = pl.y = sim_.world.groundAt(pl.pos.x, pl.pos.y);
  const int swords = sim_.econ.index("weapons");
  if (swords >= 0) pl.goods[(size_t)swords] = std::max(1, pl.goods[(size_t)swords]);
  pl.weapon = combat::WP_sword;
  pl.coin = std::max(pl.coin, 120.0);
  sim_.updatePlayerSettlement();
  crowd_.reset(sim_);
  showIntro_ = false;
  updateCamera();
}
