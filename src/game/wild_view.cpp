// Wild animals and herds in the game client: hands them to the renderer, and starts the game next to one (--wild).
// How they behave is in src/wild, how they look in game/beast.cpp.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "raymath.h"

void App::drawWildlife() {
  const Vector3 ahead = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
  renderer_.beasts.begin(camera_.position, ahead, (float)GetTime(), std::min(dt_, 0.1f));
  for (const wild::Animal& a : wild_.animals()) renderer_.beasts.add(a, sim_.world);
  drawTownAnimals();
  for (const wild::HerdAnimal& h : herds_.all()) renderer_.beasts.add(h.a, sim_.world);
  renderer_.birds.begin(camera_.position, ahead, (float)GetTime());
  for (const wild::Bird& b : birds_.birds()) renderer_.birds.add(b);
}

// --wild KIND: within sight of one, sword in hand. Wolves are met at nightfall, when they are bold, the others by day.
void App::startAtAnimal(const std::string& what) {
  int s = 0;
  while (s < wild::SP_COUNT && what != wild::kind((uint8_t)s).name) ++s;
  Vec2 home;
  if (s == wild::SP_COUNT || !wild_.findHome(sim_, (wild::Species)s, sim_.player.pos, 12000.f, &home)) {
    toast(s == wild::SP_COUNT ? "There is no animal called \"" + what + "\"." : "No " + what + " lives on this island.", 1);
    return;
  }
  sim_.setHour(s == wild::SP_wolf ? 21 : 10);
  Player& pl = sim_.player;
  const float away = wild::kind((uint8_t)s).notice * 2.f + 6.f;
  pl.pos = home, pl.floor = 0;
  for (int k = 0; k < 24; ++k) {
    const float ang = (float)k * 0.7f;
    const Vec2 p{home.x + std::cos(ang) * away, home.y + std::sin(ang) * away};
    if (sim_.world.blocked(p.x, p.y, 0.5f) || sim_.world.heightAt(p.x, p.y) < 0.6f) continue;
    pl.pos = p;
    break;
  }
  pl.yaw = std::atan2(home.y - pl.pos.y, home.x - pl.pos.x);
  pl.pitch = 0;
  playerY_ = pl.y = sim_.world.groundAt(pl.pos.x, pl.pos.y);
  const int swords = sim_.econ.index("weapons");
  if (swords >= 0) pl.goods[(size_t)swords] = std::max(1, pl.goods[(size_t)swords]);
  pl.weapon = combat::WP_sword;
  pl.weaponDrawn = true;
  sim_.updatePlayerSettlement();
  crowd_.reset(sim_);
  showIntro_ = false;
  updateCamera();
}
