// Fighting, as seen from the player's side: mouse orders, weapons in hands, health bars and the HUD.
// The rules are in src/combat. A fighter's phase gives the place of the hand and the way the blade points;
// the renderer brings the arm there (poseSwordArm) and the weapon is drawn in it here.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"
#include "raymath.h"
#include "rlgl.h"
#ifdef TEST_GOALS_MOBILE
#include "mobile/mobile.h"
#endif

using namespace combat;

namespace {

struct Pose {
  Vector3 hand, blade;  // in the body's frame: x to the right, y up from the feet, z ahead
};

Pose mix(const Pose& a, const Pose& b, float k) { return {Vector3Lerp(a.hand, b.hand, k), Vector3Lerp(a.blade, b.blade, k)}; }

Pose drawnBack(Dir d) {
  switch (d) {
    case DIR_right: return {{0.55f, 1.35f, -0.05f}, {0.8f, 0.5f, -0.3f}};
    case DIR_left: return {{-0.35f, 1.35f, 0.05f}, {-0.8f, 0.5f, -0.3f}};
    case DIR_over: return {{0.18f, 1.85f, 0.05f}, {0.f, 0.7f, -0.6f}};
    default: return {{0.36f, 1.15f, -0.15f}, {0.f, 0.05f, 1.f}};
  }
}

Pose poseOf(const Fighter& f) {
  const Pose rest{{0.34f, 1.0f, 0.28f}, {0.f, 0.85f, 0.45f}};
  const Weapon& w = weapon(f.weapon);
  switch (f.phase) {
    case PH_windup: return mix(rest, drawnBack(f.dir), std::min(1.f, f.t / w.windup));
    case PH_swing: {
      const float k = std::min(1.f, f.t / w.swing);
      if (f.dir == DIR_over) return {{0.12f, 1.85f - 0.75f * k, 0.1f + 0.45f * k}, {0.f, std::cos(k * 2.f), std::sin(k * 2.f)}};
      if (f.dir == DIR_thrust) return {{0.2f, 1.2f, -0.1f + 0.85f * std::sin(k * PI * 0.5f)}, {0.f, 0.05f, 1.f}};
      const float a = bladeAngle(f, f.t);
      return {{std::sin(a) * 0.55f, 1.25f, std::cos(a) * 0.55f}, {std::sin(a), 0.08f, std::cos(a)}};
    }
    case PH_recover: {
      Fighter end = f;
      end.phase = PH_swing;
      end.t = w.swing;
      return mix(poseOf(end), rest, std::min(1.f, f.t / w.recover));
    }
    case PH_block:
      switch (f.dir) {
        case DIR_right: return {{0.5f, 1.0f, 0.42f}, {0.05f, 1.f, 0.1f}};
        case DIR_left: return {{-0.42f, 1.0f, 0.42f}, {-0.05f, 1.f, 0.1f}};
        case DIR_over: return {{0.42f, 1.78f, 0.4f}, {-1.f, 0.05f, 0.1f}};
        default: return {{0.42f, 0.95f, 0.45f}, {-1.f, -0.12f, 0.1f}};
      }
    case PH_stagger: return mix({{0.62f, 1.1f, 0.05f}, {0.7f, 0.1f, -0.5f}}, rest, std::min(1.f, f.t / std::max(0.05f, f.stagger)));
    default: return rest;
  }
}

Color lit(Color c, Vector3 light) {
  auto by = [](unsigned char v, float l) { return (unsigned char)std::min(255.f, (float)v * l); };
  return {by(c.r, light.x), by(c.g, light.y), by(c.b, light.z), 255};
}

// How far the shoulders go round with the blow.
float turnOf(const Fighter& f) {
  const float back = f.dir == DIR_right ? 0.7f : (f.dir == DIR_left ? -0.7f : (f.dir == DIR_thrust ? 0.5f : 0.15f));
  const Weapon& w = weapon(f.weapon);
  switch (f.phase) {
    case PH_windup: return back * std::min(1.f, f.t / w.windup);
    case PH_swing: return back * (1.f - 2.f * std::min(1.f, f.t / w.swing));
    case PH_recover: return -back * (1.f - std::min(1.f, f.t / w.recover));
    case PH_stagger: return 0.5f * (1.f - std::min(1.f, f.t / std::max(0.05f, f.stagger)));
    default: return 0.f;
  }
}

void drawWeapon(uint8_t kind, Vector3 hand, Vector3 dir, Vector3 right, Vector3 up, Vector3 light, bool fist) {
  dir = Vector3Normalize(dir);
  auto along = [&](float d) { return Vector3Add(hand, Vector3Scale(dir, d)); };
  const Color skin = lit({214, 168, 134, 255}, light), wood = lit({104, 72, 44, 255}, light), steel = lit({196, 202, 212, 255}, light),
              brass = lit({176, 140, 70, 255}, light);
  if (fist) DrawSphereEx(hand, 0.055f, 6, 6, skin);
  if (kind == WP_cudgel) {
    DrawCylinderEx(along(-0.12f), along(0.82f), 0.022f, 0.042f, 7, wood);
  } else if (kind == WP_axe) {
    DrawCylinderEx(along(-0.16f), along(0.80f), 0.020f, 0.024f, 7, wood);
    // the blade looks down, away from the arm
    Vector3 edge = Vector3Normalize(Vector3Subtract(up, Vector3Scale(dir, Vector3DotProduct(up, dir))));
    if (fabsf(dir.y) > 0.95f) edge = Vector3Normalize(Vector3CrossProduct(right, dir));
    DrawCylinderEx(Vector3Add(along(0.70f), Vector3Scale(edge, 0.06f)), Vector3Add(along(0.70f), Vector3Scale(edge, -0.02f)), 0.030f, 0.050f, 5, steel);
    DrawCylinderEx(Vector3Add(along(0.70f), Vector3Scale(edge, -0.02f)), Vector3Add(along(0.68f), Vector3Scale(edge, -0.20f)), 0.035f, 0.150f, 4, steel);
  } else if (kind == WP_hammer) {
    DrawCylinderEx(along(-0.16f), along(0.72f), 0.020f, 0.022f, 7, wood);
    const Vector3 across = Vector3Normalize(Vector3CrossProduct(dir, fabsf(dir.y) > 0.9f ? right : up));
    DrawCylinderEx(Vector3Add(along(0.72f), Vector3Scale(across, -0.13f)), Vector3Add(along(0.72f), Vector3Scale(across, 0.13f)), 0.062f, 0.062f, 4, steel);
  } else if (kind == WP_knife || kind == WP_sword) {
    const float len = kind == WP_sword ? 0.95f : 0.32f;
    DrawCylinderEx(along(-0.14f), along(0.05f), 0.02f, 0.02f, 6, wood);
    Vector3 cross = Vector3CrossProduct(dir, fabsf(dir.y) > 0.9f ? right : up);
    cross = Vector3Scale(Vector3Normalize(cross), kind == WP_sword ? 0.12f : 0.045f);
    DrawCylinderEx(Vector3Subtract(along(0.06f), cross), Vector3Add(along(0.06f), cross), 0.015f, 0.015f, 6, brass);
    DrawCylinderEx(along(0.06f), along(len * 0.85f), 0.026f, 0.02f, 4, steel);
    DrawCylinderEx(along(len * 0.85f), along(len), 0.02f, 0.002f, 4, steel);
  }
}

void arrow(Vector2 c, Dir d, float size, Color col) {  // points to the side the blow comes from, as seen on screen
  static const Vector2 kTo[DIR_COUNT] = {{1, 0}, {-1, 0}, {0, -1}, {0, 1}};
  const Vector2 v = kTo[d], n{-v.y, v.x};
  const Vector2 tip{c.x + v.x * size, c.y + v.y * size}, l{c.x + n.x * size * 0.75f, c.y + n.y * size * 0.75f}, r{c.x - n.x * size * 0.75f, c.y - n.y * size * 0.75f};
  DrawTriangle(tip, r, l, col);
  DrawTriangle(tip, l, r, col);
}

const char* bearing(Vec2 from, Vec2 to) {  // the map has north at the top
  static const char* n[8] = {"east", "south-east", "south", "south-west", "west", "north-west", "north", "north-east"};
  return n[((int)std::lround(std::atan2(to.y - from.y, to.x - from.x) / (PI / 4.f)) + 8) % 8];
}

#ifdef TEST_GOALS_MOBILE
constexpr const char* kHowToFight = ". Hold Strike, push to a side and let go; hold Block and push to a side to guard it.";
#else
constexpr const char* kHowToFight = ". Hold left mouse and release to strike, right mouse to block.";
#endif

}  // namespace

void App::updateCombat(float dt) {
  Player& pl = sim_.player;
  if (IsKeyPressed(KEY_Q)) {
    combat_.drawWeapon(sim_, !pl.weaponDrawn);
    toast(pl.weaponDrawn ? std::string("You draw your ") + weapon(pl.weapon).name + kHowToFight
                         : "You put your weapon away.", 0);
  }
  if (IsKeyPressed(KEY_X)) {
    combat_.nextWeapon(sim_);
    toast(util::fmt("%s in hand", weapon(pl.weapon).name), 0);
  }
  // the last push of the mouse picks the side
#ifdef TEST_GOALS_MOBILE
  const Vector2 md = mobile::push();
#else
  const Vector2 md = GetMouseDelta();
#endif
  const float keep = std::exp(-dt * 9.f);
  mousePush_ = {mousePush_.x * keep + md.x, mousePush_.y * keep + md.y};
  PlayerInput in;
  fightDir_ = in.dir = dirFromMouse(mousePush_.x, mousePush_.y, fightDir_);
  in.attackPressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
  in.attackHeld = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
  in.blockHeld = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);

  if (combat_.threats() > 0 && speed_ > 1) speed_ = 1;  // no fast-forward in a fight
  if (speed_ == 0) return;                              // paused
  const Vec2 before = pl.pos;
  combat_.update(sim_, crowd_, in, dt);
  if (dist(before, pl.pos) > 0.01f) {  // carried off after a lost fight
    playerY_ = pl.y;
    pl.velY = 0;
    pl.onGround = true;
    updateCamera();
  }
  hurt_ = std::max(0.f, hurt_ - dt * 1.8f);
  parry_ = std::max(0.f, parry_ - dt * 3.f);
  for (const Event& e : combat_.takeEvents()) {
    if (e.kind == Event::Hurt) hurt_ = 1.f;
    else if (e.kind == Event::Blocked) parry_ = 1.f;
    else if (!e.text.empty()) toast(e.text, e.kind == Event::Bad ? 2 : (e.kind == Event::Warning ? 1 : 0));
  }
}

void App::poseFighters() {
  renderer_.fighting.clear();
  renderer_.downed.clear();
  auto pose = [&](int who, const Fighter& f) {
    const Vector3 h = poseOf(f).hand;
    WorldRenderer::FightPose p;
    p.hand = {h.z, h.y, h.x};
    p.turn = turnOf(f);
    p.yaw = f.yaw;
    renderer_.fighting[who] = p;
  };
  for (const Combatant& c : combat_.fighters()) {
    if (c.f.phase == PH_down) renderer_.downed.push_back({c.agent, c.f.pos, c.f.yaw, c.f.floor});
    else if (!c.fleeing) pose(c.agent, c.f);
  }
  for (size_t i = 0; i < realm_.beings().size(); ++i) {
    const myth::Being& b = realm_.beings()[i];
    if (!b.near || !b.alive() || !b.present || b.fleeing || b.race == myth::RC_unicorn) continue;
    if (b.target != kNobody || (realm_.bands()[(size_t)b.band].halt >= 0.f && dist(b.f.pos, sim_.player.pos) < 40.f)) pose(kMyth - (int)i, b.f);
  }
  for (const Fallen& b : combat_.fallen()) renderer_.downed.push_back({b.agent, b.pos, b.yaw, b.floor});
  if (sim_.player.weaponDrawn) {
    Fighter me = combat_.player();
    me.yaw = sim_.player.yaw;
    pose(kPlayer, me);
  }
}

// The weapons, in the hands the renderer has just placed.
void App::drawCombat3D(bool playerVisible) {
  const Vector3 up{0, 1, 0};
  auto wield = [&](int who, const Fighter& f, float yaw) {
    auto it = renderer_.fighting.find(who);
    if (it == renderer_.fighting.end() || !it->second.drawn) return;
    const Vector3 b = poseOf(f).blade, right{-std::sin(yaw), 0, std::cos(yaw)}, ahead{std::cos(yaw), 0, std::sin(yaw)};
    const Vector3 dir = Vector3Add(Vector3Add(Vector3Scale(right, b.x), Vector3Scale(up, b.y)), Vector3Scale(ahead, b.z));
    drawWeapon(f.weapon, it->second.grip, dir, right, up, renderer_.lightAt(it->second.grip), false);
  };
  for (const Combatant& c : combat_.fighters()) wield(c.agent, c.f, c.f.yaw);
  for (size_t i = 0; i < realm_.beings().size(); ++i) wield(kMyth - (int)i, realm_.beings()[i].f, realm_.beings()[i].f.yaw);

  const Player& pl = sim_.player;
  if (!pl.weaponDrawn) return;
  if (playerVisible) {
    wield(kPlayer, combat_.player(), pl.yaw);
  } else if (!pl.thirdPerson) {
    // in first person the arm follows the eyes
    const Pose p = poseOf(combat_.player());
    const Vector3 right{-std::sin(pl.yaw), 0, std::cos(pl.yaw)};
    const Vector3 look = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
    const Vector3 u = Vector3CrossProduct(right, look);
    auto turn = [&](Vector3 v) { return Vector3Add(Vector3Add(Vector3Scale(right, v.x), Vector3Scale(u, v.y)), Vector3Scale(look, v.z)); };
    const Vector3 at = Vector3Add(Vector3Subtract(camera_.position, Vector3Scale(u, 1.55f)), Vector3Scale(look, 0.35f));
    drawWeapon(pl.weapon, Vector3Add(at, turn(p.hand)), turn(p.blade), right, u, renderer_.lightAt(camera_.position), true);
  }
}

void App::drawCombatHud(ScreenSize screen) {
  const Player& pl = sim_.player;
  if (modal_ == Modal::Talk || modal_ == Modal::Parley || modal_ == Modal::Pet) return;
  // under the place, time, purse and errand
  float y = pl.errand.kind == Errand::None ? 114.f : 164.f;
  ui::bar({20, y, 220, 18}, pl.health / 100.f, pl.health > 50.f ? ui::th.good : (pl.health > 25.f ? ui::th.warn : ui::th.bad), "health",
          util::fmt("%.0f", pl.health).c_str());
  y += 24;
  ui::labelf(20, y, 16, pl.weaponDrawn ? ui::th.accent : ui::th.dim, "%s%s  ·  [Q] %s  ·  [X] change", weapon(pl.weapon).name,
             sim_.econ.index("armour") >= 0 && pl.goods[(size_t)sim_.econ.index("armour")] > 0 ? " and armour" : "", pl.weaponDrawn ? "put away" : "draw");
  y += 22;
  if (pl.bounty >= 1.f) {
    ui::labelf(20, y, 16, ui::th.bad, "Wanted by the watch: %.0f coins", pl.bounty);
    y += 22;
  }
  if (GetTime() - lastLurkScan_ > 0.5) {
    lastLurkScan_ = GetTime();
    lurkDist_ = -1.f;
    if (combat_.lurkingOutlaw(sim_, crowd_, 1500.f, &lurkAt_) >= 0) lurkDist_ = dist(pl.pos, lurkAt_);
  }
  if (lurkDist_ >= 0.f && combat_.threats() == 0)
    ui::labelf(20, y, 16, ui::th.warn, "Outlaws in the woods, %.0f m %s", lurkDist_, bearing(pl.pos, lurkAt_));
  if (modal_ != Modal::None || showIntro_) return;

  // over the heads of those who are fighting
  const Vector3 look = Vector3Subtract(camera_.target, camera_.position);
  auto plate = [&](const Fighter& f, float height, float health, Color col, const char* name, bool foe) {
    const Vector3 head{f.pos.x, sim_.world.groundAt(f.pos.x, f.pos.y, f.floor) + height, f.pos.y};
    const Vector3 to = Vector3Subtract(head, camera_.position);
    if (Vector3DotProduct(to, look) <= 0 || Vector3Length(to) > 35.f) return;
    const Vector2 s = GetWorldToScreen(head, camera_);
    DrawRectangleRounded({s.x - 41, s.y - 11, 82, 10}, 0.5f, 4, {10, 12, 18, 200});
    DrawRectangleRounded({s.x - 39, s.y - 9, 78 * health, 6}, 0.5f, 4, col);
    ui::labelIn(name, {s.x - 100, s.y - 30, 200, 16}, 15, ui::th.text, 1);
    // which side to guard
    if (foe && (f.phase == PH_windup || f.phase == PH_swing)) arrow({s.x, s.y - 48}, blockFor(f.dir), 14, f.phase == PH_swing ? ui::th.bad : ui::th.accent);
  };
  for (const Combatant& c : combat_.fighters()) {
    if (c.f.phase == PH_down) continue;
    const Color col = c.target == kPlayer ? ui::th.bad : (c.side == SIDE_law ? ui::th.accent2 : ui::th.warn);
    plate(c.f, 2.05f, c.f.health / 100.f, col, sim_.agents[(size_t)c.agent].name.c_str(), c.target == kPlayer);
  }
  for (const wild::Animal& a : wild_.animals()) {
    const wild::Kind& k = wild::kind(a.species);
    const bool hurt = a.f.health < k.health;
    if (a.mood == wild::MD_dead || (a.mood != wild::MD_hunt && a.mood != wild::MD_warn && !hurt)) continue;
    std::string name = k.name;
    name[0] = (char)(name[0] - 'a' + 'A');
    plate(a.f, k.height * a.size * 1.35f + 0.35f, a.f.health / k.health, a.mood == wild::MD_hunt ? ui::th.bad : ui::th.warn, name.c_str(), a.mood == wild::MD_hunt);
  }

  for (const myth::Being& b : realm_.beings()) {
    if (!b.near || !b.alive() || !b.present || (b.target == kNobody && b.f.health >= 100.f)) continue;
    const myth::Breed& k = myth::breed(b.race);
    const bool foe = b.target == kPlayer;
    plate(b.f, k.height * 1.05f + 0.25f, b.f.health / 100.f, foe ? ui::th.bad : (k.evil ? ui::th.warn : ui::th.accent2), b.agent >= 0 ? k.name : b.name.c_str(), foe);
  }

  // the four sides around the middle of the screen
  if (pl.weaponDrawn) {
    const Fighter& me = combat_.player();
    const float cx = screen.w * 0.5f, cy = screen.h * 0.5f;
    static const Vector2 kAt[DIR_COUNT] = {{30, 0}, {-30, 0}, {0, -30}, {0, 30}};
    const bool acting = me.phase == PH_windup || me.phase == PH_swing || me.phase == PH_block;
    const Dir now = acting ? me.dir : fightDir_;
    for (int d = 0; d < DIR_COUNT; ++d) {
      Color col = {255, 255, 255, 60};
      if (d == now) col = me.phase == PH_block ? ui::th.accent2 : (acting ? ui::th.accent : Color{255, 255, 255, 170});
      arrow({cx + kAt[d].x, cy + kAt[d].y}, (Dir)d, 9, col);
    }
  }
  if (parry_ > 0.f) DrawCircleLines((int)(screen.w * 0.5f), (int)(screen.h * 0.5f), 48.f + 20.f * (1.f - parry_), {200, 224, 255, (unsigned char)(220 * parry_)});
  if (hurt_ > 0.f) {
    const Color red{170, 20, 16, (unsigned char)(130 * hurt_)}, none{170, 20, 16, 0};
    const int w = (int)screen.w, h = (int)screen.h, b = h / 5;
    DrawRectangleGradientV(0, 0, w, b, red, none);
    DrawRectangleGradientV(0, h - b, w, b, none, red);
    DrawRectangleGradientH(0, 0, b, h, red, none);
    DrawRectangleGradientH(w - b, 0, b, h, none, red);
  }
}

// --fight: straight to an outlaw's haunt, sword in hand.
void App::startAtOutlaw() {
  sim_.setHour(19);
  sim_.advance(100);  // they walk out to the woods at nightfall
  sim_.setHour(19);   // and wait there while there is still light to see them by
  crowd_.reset(sim_);
  Vec2 o;
  if (combat_.lurkingOutlaw(sim_, crowd_, 1e9f, &o) < 0) {
    toast("No outlaw is about on this island.", 1);
    return;
  }
  Player& pl = sim_.player;
  for (int k = 0; k < 24; ++k) {
    const float ang = (float)k * 0.7f, r = 16.f;
    const Vec2 p{o.x + std::cos(ang) * r, o.y + std::sin(ang) * r};
    if (sim_.world.blocked(p.x, p.y, 0.5f) || sim_.world.heightAt(p.x, p.y) < 0.6f) continue;
    pl.pos = p, pl.floor = 0;
    pl.yaw = std::atan2(o.y - p.y, o.x - p.x);
    break;
  }
  pl.pitch = 0;
  playerY_ = pl.y = sim_.world.groundAt(pl.pos.x, pl.pos.y);
  const int swords = sim_.econ.index("weapons");
  if (swords >= 0) pl.goods[(size_t)swords] = std::max(1, pl.goods[(size_t)swords]);
  pl.weapon = WP_sword;
  pl.weaponDrawn = true;
  sim_.updatePlayerSettlement();
  crowd_.reset(sim_);
  showIntro_ = false;
  updateCamera();
}
