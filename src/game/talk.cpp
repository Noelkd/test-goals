// Talking to villagers: the conversation panel, its camera, the mark over the villager, and the errand line on the HUD and the map.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"

bool App::startTalk() {
  const Body* b = sim_.villagerInFront(crowd_);
  if (!b || !sim_.startTalk(*b, talk_)) return false;
  const Vec2 at = b->pos;
  const float ground = sim_.world.groundAt(at.x, at.y, b->floor);
  crowd_.update(sim_, 0.f);  // they turn to the player although the game is paused; b may be gone after this
  lookAtSpeaker(at, ground, 1.8f);
  setModal(Modal::Talk);
  return true;
}

// Through the player's own eyes, tilted down so that whoever is speaking shows above the panel.
void App::lookAtSpeaker(Vec2 at, float ground, float height) {
  Player& pl = sim_.player;
  pl.yaw = std::atan2(at.y - pl.pos.y, at.x - pl.pos.x);
  pl.pitch = 0;
  updateCamera();
  cameraClose_ = true;
  camera_.position = {pl.pos.x, playerY_ + 1.62f, pl.pos.y};
  camera_.target = {at.x, ground + height * 0.44f, at.y};
  camera_.fovy = 60.f;
}

void App::leaveTalk() {
  sim_.endTalk(talk_);
  if (modal_ == Modal::Talk) modal_ = Modal::None;
}

void App::updateTalk() {
  if (tree_) return updateTree();
  if (IsKeyPressed(KEY_T)) return openTree(sim_.agents[talk_.agent].person);
  for (int k = 0; k < 9; ++k)
    if (IsKeyPressed(KEY_ONE + k) || IsKeyPressed(KEY_KP_1 + k)) {
      sim_.talkChoose(talk_, (size_t)k);
      break;
    }
  if (!talk_.open || IsKeyPressed(KEY_E)) leaveTalk();
}

void App::drawTalkPanel(ScreenSize screen) {
  if (!talk_.open || talk_.agent >= sim_.agents.size()) return;
  const Agent& a = sim_.agents[talk_.agent];
  const JobDef& jd = sim_.jobs.at(a.job);
  const std::string who = util::fmt("%s  ·  %s, %s", sim_.jobs.occ(a.occ).name.c_str(), jd.guildName.c_str(), jd.guild.ranks[(size_t)a.rank].name.c_str());
  std::vector<TalkLine> log;
  for (const Conversation::Said& s : talk_.log) log.push_back({s.player, s.text});
  std::vector<TalkChoice> choices;
  for (const TalkOption& o : talk_.options) choices.push_back({o.text, o.enabled, o.act == TalkAct::Deliver || o.act == TalkAct::Accept});
  const int chosen = talkPanel(screen, sim_.nobility.styled(sim_, a), who, log, choices, a.person);
  if (chosen >= 0) sim_.talkChoose(talk_, (size_t)chosen);
  if (!talk_.open) leaveTalk();
}

int App::talkPanel(ScreenSize screen, const std::string& name, const std::string& who, const std::vector<TalkLine>& lines, const std::vector<TalkChoice>& choices, PersonId person) {
  const float w = std::min(1040.f, screen.w - 32), h = 364;
  const Rectangle p{(screen.w - w) * 0.5f, screen.h - h - 16, w, h};
  ui::panelTitle(p, name.c_str());
  ui::label(who.c_str(), p.x + 32 + ui::textW(name.c_str(), 20), p.y + 13, 16, ui::th.dim);
  if (person) ui::label(familyLine(person).c_str(), p.x + 20, p.y + 48, 15, ui::th.dim);
  const std::string purse = util::fmt("%d coins", (int)sim_.player.coin);
  ui::label(purse.c_str(), p.x + w - 20 - ui::textW(purse.c_str(), 17), p.y + 12, 17, ui::th.accent);

  // what has been said, the newest at the bottom
  const float topicsW = 372;
  const float above = person ? 76.f : 50.f;
  const Rectangle log{p.x + 20, p.y + above, w - topicsW - 56, h - above - 14};
  const float size = 18, gap = 1.25f;
  float y = log.y + log.height;
  for (size_t i = lines.size(); i-- > 0;) {
    const TalkLine& s = lines[i];
    const std::string text = s.player ? "You:  " + s.text : s.text;
    const float th = ui::wrapHeight(text.c_str(), log.width, size, gap);
    y -= th + (s.player ? 4.f : 12.f);
    if (y < log.y - 4.f) break;
    const bool latest = i + 1 == lines.size();
    ui::wrapText(text.c_str(), {log.x, y, log.width, th}, size, s.player ? ui::th.accent2 : (latest ? ui::th.text : ui::th.dim), gap);
  }

  // what can be said
  const float x = p.x + w - topicsW - 16;
  DrawLineEx({x - 12, p.y + 50}, {x - 12, p.y + h - 14}, 1.f, ui::th.border);
  const float rowH = std::min(36.f, (h - 60) / (float)std::max<size_t>(1, choices.size()));
  int chosen = -1;
  for (size_t i = 0; i < choices.size(); ++i) {
    const TalkChoice& o = choices[i];
    const std::string text = i < 9 ? util::fmt("%d.  %s", (int)i + 1, o.text.c_str()) : o.text;
    if (ui::button({x, p.y + 50 + (float)i * rowH, topicsW, rowH - 4}, text.c_str(), o.enabled, o.primary)) chosen = (int)i;
  }
  if (person && ui::button({p.x + w - topicsW - 160, p.y + 44, 124, 26}, "T  Family tree", true, false) && !tree_) openTree(person);
  return tree_ ? -1 : chosen;
}

// An arrow over the head of whoever E would talk to, or is being talked to: squares get crowded.
void App::drawTalkMark() {
  const Body* b = modal_ == Modal::Talk ? crowd_.bodyOf((int)talk_.agent)
                                        : (modal_ == Modal::None && !showIntro_ ? sim_.villagerInFront(crowd_) : nullptr);
  if (!b) return;
  const Vector2 p = GetWorldToScreen({b->pos.x, sim_.world.groundAt(b->pos.x, b->pos.y, b->floor) + 2.05f, b->pos.y}, camera_);
  const float y = std::max(p.y, 30.f);
  DrawTriangle({p.x - 13, y - 21}, {p.x, y + 4}, {p.x + 13, y - 21}, {18, 22, 32, 225});
  DrawTriangle({p.x - 9, y - 18}, {p.x, y}, {p.x + 9, y - 18}, ui::th.accent);
}

void App::drawErrandLine() {
  const Errand& e = sim_.player.errand;
  if (e.kind == Errand::None || e.target >= sim_.agents.size()) return;
  const Agent& to = sim_.agents[e.target];
  const Body* seen = crowd_.bodyOf((int)e.target);  // nearby they are where one sees them
  const Vec2 d = (seen ? seen->pos : Vec2{to.x, to.y}) - sim_.player.pos;
  const int inside = seen ? seen->building : (to.room >= 0 ? to.locBuilding : -1);
  const float m = std::sqrt(d.x * d.x + d.y * d.y);
  static const char* kWay[] = {"east", "south-east", "south", "south-west", "west", "north-west", "north", "north-east"};
  const int way = ((int)std::lround(std::atan2(d.y, d.x) / (PI / 4.f)) + 8) % 8;
  std::string where = m < 4.f ? std::string("right here") : util::fmt("%.0f m %s", m, kWay[way]);
  if (inside >= 0) {
    const Building& b = sim_.world.buildings[(size_t)inside];
    where += b.kind == BK_home && b.structureId != "tenement" ? ", in the " + sim_.householdName(b.id) + " house" : ", inside: " + b.name;
  }
  const Player& pl = sim_.player;
  const int floor = seen ? seen->floor : sim_.floorOf(to);
  if (inside >= 0 && floor != (inside == sim_.world.insideOf(pl.pos.x, pl.pos.y) ? pl.floor : 0)) where += floor ? ", upstairs" : ", downstairs";
  if (seen ? seen->lying : to.activity == ACT_sleep) where += ", asleep";
  const std::string what = sim_.errandText();
  const std::string how = util::fmt("%s  ·  %.0f coins  ·  %d h left", where.c_str(), e.reward, std::max(0, (e.due - sim_.minute()) / 60));
  DrawRectangleRounded({12, 111, std::max(ui::textW(what.c_str(), 17), ui::textW(how.c_str(), 15)) + 18, 45}, 0.2f, 6, {18, 22, 32, 205});
  ui::label(what.c_str(), 20, 114, 17, ui::th.accent2);
  ui::label(how.c_str(), 20, 135, 15, ui::th.dim);
}

void App::drawErrandMark(Rectangle map, Vec2 origin, float scale) {
  const Errand& e = sim_.player.errand;
  if (e.kind == Errand::None || e.target >= sim_.agents.size()) return;
  const Agent& to = sim_.agents[e.target];
  const Body* seen = crowd_.bodyOf((int)e.target);
  const Vec2 at = seen ? seen->pos : Vec2{to.x, to.y};
  const Vector2 p{map.x + (at.x - origin.x) * scale, map.y + (at.y - origin.y) * scale};
  if (!CheckCollisionPointRec(p, map)) return;
  DrawCircleV(p, 6.f, ui::th.accent2);
  DrawCircleLinesV(p, 10.f, ui::th.accent2);
  const float tw = ui::textW(to.name.c_str(), 16);
  DrawRectangleRounded({p.x + 14, p.y - 11, tw + 12, 22}, 0.3f, 6, {18, 22, 32, 225});
  ui::label(to.name.c_str(), p.x + 20, p.y - 9, 16, ui::th.text);
}

// The scripted tour: walk up to somebody on the square and ask them a few things.
bool App::demoTalk() {
  Player& pl = sim_.player;
  sim_.setHour(12);
  for (int i = 0; i < 20; ++i) sim_.tick();
  crowd_.reset(sim_);
  for (const Body& b : crowd_.bodies()) {
    const Agent& a = sim_.agents[(size_t)b.agent];
    if (a.settlement != pl.settlement || b.building >= 0 || b.lying) continue;
    if (sim_.errandFrom(a).kind == Errand::None) continue;
    for (int k = 0; k < 8; ++k) {
      const float ang = (float)k * PI / 4.f;
      const Vec2 p{b.pos.x + std::cos(ang) * 2.2f, b.pos.y + std::sin(ang) * 2.2f};
      if (sim_.world.blocked(p.x, p.y, 0.6f) || sim_.world.insideOf(p.x, p.y) >= 0) continue;
      pl.pos = p, pl.floor = 0;
      pl.yaw = ang + PI;
      pl.thirdPerson = true;
      playerY_ = pl.y = sim_.world.groundAt(p.x, p.y);
      if (sim_.villagerInFront(crowd_) != &b || !startTalk()) continue;
      for (TalkAct act : {TalkAct::Work, TalkAct::Rumour, TalkAct::AskErrand, TalkAct::Accept})
        for (size_t i = 0; i < talk_.options.size(); ++i)
          if (talk_.options[i].act == act) {
            sim_.talkChoose(talk_, i);
            break;
          }
      return true;
    }
  }
  return false;
}
