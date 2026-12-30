// The noble house of a town: the panel at the manor door, and the news of what its lord does.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"

void App::drawCourtPanel(ScreenSize screen) {
  const Nobility& nob = sim_.nobility;
  if (courtSeat_ < 0 || courtSeat_ >= (int)nob.seats.size()) {
    modal_ = Modal::None;
    return;
  }
  const Nobility::Seat& s = nob.seats[(size_t)courtSeat_];
  const Nobility::House& house = nob.houses[(size_t)s.house];
  const Settlement& town = sim_.world.settlements[(size_t)courtSeat_];
  ui::dim({0, 0, screen.w, screen.h}, 0.35f);
  const float w = std::min(780.f, screen.w - 40), h = std::min(640.f, screen.h - 40);
  const Rectangle p{(screen.w - w) * 0.5f, (screen.h - h) * 0.5f, w, h};
  ui::panelTitle(p, util::fmt("House %s  -  %s", house.name.c_str(), town.name.c_str()).c_str());
  const Color col{(unsigned char)(house.colour >> 16), (unsigned char)(house.colour >> 8), (unsigned char)house.colour, 255};
  const float x = p.x + 20, cw = w - 40;
  float y = p.y + 54;
  DrawRectangleRec({x, y, 46, 58}, col);
  DrawRectangleLinesEx({x, y, 46, 58}, 2.f, ui::th.accent);
  if (s.ruler >= 0) {
    const Agent& lord = sim_.agents[(size_t)s.ruler];
    const Nobility::Character c = nob.character(sim_, lord.id);
    auto word = [](float v, const char* lo, const char* mid, const char* hi) { return v < 0.34f ? lo : (v < 0.67f ? mid : hi); };
    ui::label(nob.styled(sim_, lord).c_str(), x + 62, y, 24, ui::th.accent);
    ui::labelf(x + 62, y + 34, 17, ui::th.dim, "They say: %s, %s and %s.", word(c.greed, "modest", "careful with money", "greedy"),
               word(c.mercy, "hard", "fair", "kind"), word(c.valour, "timid", "steady", "bold"));
    if (s.captive) ui::label("held prisoner", x + 70 + ui::textW(nob.styled(sim_, lord).c_str(), 24), y + 5, 17, ui::th.bad);
  } else {
    ui::label(s.playerRules ? "You rule here" : "The seat is empty", x + 62, y, 24, s.playerRules ? ui::th.accent : ui::th.warn);
    ui::label(s.playerRules ? "Your orders are carried out every night." : "Nobody holds court, and nobody decides anything.", x + 62, y + 34, 17, ui::th.dim);
    const double price = nob.seatPrice(sim_, courtSeat_);
    if (!s.playerRules && ui::button({x + cw - 230, y + 4, 230, 34}, price > 0 ? util::fmt("Take the seat (%.0f coins)", price).c_str() : "Take the seat", sim_.player.coin >= price))
      if (!sim_.nobility.playerTakesSeat(sim_, courtSeat_)) toast("You already rule another town.", 1);
  }
  y += 76;
  const float half = (cw - 16) * 0.5f;
  const Color mood = s.loyalty < nob.rules.riotBelow ? ui::th.bad : (s.loyalty < 52.f ? ui::th.warn : ui::th.good);
  ui::bar({x, y, half, 22}, s.loyalty / 100.f, mood, "the townspeople are", nob.mood(courtSeat_));
  ui::bar({x + half + 16, y, half, 22}, town.safety / 100.f, town.safety > 60.f ? ui::th.good : (town.safety > 40.f ? ui::th.warn : ui::th.bad), "order in the streets", util::fmt("%.0f", town.safety).c_str());
  y += 36;
  ui::labelf(x, y, 17, ui::th.text, "Tax: %s in every 100 put by, each night", Nobility::perHundred(s.tax).c_str());
  ui::labelf(x + half + 16, y, 17, ui::th.text, "Coffer: %.0f coins", s.coffer);
  y += 26;
  ui::labelf(x, y, 16, ui::th.dim, "Last night: %.0f coins of tax, %.0f spent by the house", s.taxed, s.spent);
  if (s.favour >= 1.f) ui::labelf(x + half + 16, y, 16, ui::th.dim, "The house's favour towards you: %.0f of 100", s.favour);
  y += 30;

  if (s.playerRules) {
    drawRule(x, y, cw);
  } else {
    ui::label("The day of the lord", x, y, 17, ui::th.accent2);
    y += 24;
    const Nobility::Duty now = Nobility::dutyAt(sim_.hour());
    struct Row { Nobility::Duty duty; const char* text; };
    static const Row kRows[] = {{Nobility::HoldsCourt, "8 to 11    holds court in the town hall"},
                                {Nobility::WalksMarket, "11 to 13   walks the market, with knights"},
                                {Nobility::MakesRounds, "13 to 15   visits one of the guilds"},
                                {Nobility::AtManor, "otherwise  at the manor"}};
    for (const Row& r : kRows) {
      const bool here = nob.governs(courtSeat_) && r.duty == now;
      ui::labelf(x + 4, y, 16, here ? ui::th.accent : ui::th.dim, "%s %s", here ? ">" : " ", r.text);
      y += 21;
    }
  }
  y += 10;
  drawHouses(x, y, cw);
  ui::label("What is said in town", x, y, 17, ui::th.accent2);
  y += 24;
  const float bottom = p.y + h - 56;
  bool any = false;
  for (size_t i = nob.news.size(); i-- > 0 && y + 20.f < bottom;) {
    const Nobility::News& n = nob.news[i];
    if (n.seat != courtSeat_) continue;
    const std::string line = util::fmt("Day %d.  %s", n.minute / Sim::kMinutesPerDay, n.text.c_str());
    const float th = ui::wrapHeight(line.c_str(), cw - 8, 16, 1.25f);
    if (y + th > bottom) break;
    ui::wrapText(line.c_str(), {x + 4, y, cw - 8, th}, 16, n.level == 2 ? ui::th.bad : (any ? ui::th.dim : ui::th.text), 1.25f);
    y += th + 4;
    any = true;
  }
  if (!any) ui::label("Nothing worth repeating so far.", x + 4, y, 16, ui::th.dim);
  ui::label(s.playerRules ? "Villagers say what they think of you if you ask who rules." : (s.ruler >= 0 ? "Ask the lord for something by talking to them." : ""), x, p.y + h - 37, 16, ui::th.dim);
  if (ui::button({p.x + w - 132, p.y + h - 44, 112, 32}, "Close  [E]")) closeModal();
}

// The orders the player gives as lord of the town.
void App::drawRule(float x, float& y, float cw) {
  Nobility& nob = sim_.nobility;
  Nobility::Seat& s = nob.seats[(size_t)courtSeat_];
  const int day = sim_.day();
  const float w = (cw - 24) / 4;
  ui::label("Your orders", x, y, 17, ui::th.accent2);
  y += 26;
  if (ui::button({x, y, w, 28}, "Lower the tax", s.tax > nob.rules.taxMin + 1e-4f)) s.tax = std::max(nob.rules.taxMin, s.tax - nob.rules.taxStep());
  if (ui::button({x + (w + 8), y, w, 28}, "Raise the tax", s.tax < nob.rules.taxMax - 1e-4f)) s.tax = std::min(nob.rules.taxMax, s.tax + nob.rules.taxStep());
  if (ui::button({x + 2 * (w + 8), y, w, 28}, s.feastPromise ? "Feast ordered" : "Give a feast", !s.feastPromise)) s.feastPromise = true;
  if (ui::button({x + 3 * (w + 8), y, w, 28}, "Take 100 coins", s.coffer >= 100)) s.coffer -= 100, sim_.player.coin += 100;
  y += 34;
  if (ui::button({x, y, 2 * w + 8, 28}, day <= s.watchPromise ? util::fmt("Extra watch until day %d", s.watchPromise).c_str() : "Pay for extra watch, 14 days", day > s.watchPromise)) s.watchPromise = day + 14;
  if (ui::button({x + 2 * (w + 8), y, 2 * w + 8, 28}, day <= s.almsPromise ? util::fmt("Alms until day %d", s.almsPromise).c_str() : "Give alms to the poor, 14 days", day > s.almsPromise)) s.almsPromise = day + 14;
  y += 34;
  if (!sim_.feuds.warOf(courtSeat_)) {
    const int n = (int)nob.seats.size() - 1;
    const float ww = n > 0 ? (cw - 100 - 6.f * (float)(n - 1)) / (float)n : 0;
    ui::label("War on", x, y + 5, 16, ui::th.dim);
    int k = 0;
    for (int j = 0; j <= n; ++j) {
      if (j == courtSeat_) continue;
      if (ui::button({x + 100 + (ww + 6) * (float)k++, y, ww, 28}, sim_.world.settlements[(size_t)j].name.c_str(), !sim_.feuds.warOf(j)) &&
          !sim_.feuds.declare(sim_, courtSeat_, j, Feuds::Aim::Land))
        toast("The peace between you still holds.", 1);
    }
    y += 34;
  }
}

// How the house stands with the others: its land, its war, and the prisoners in its manor and abroad.
void App::drawHouses(float x, float& y, float cw) {
  Feuds& feuds = sim_.feuds;
  const Nobility& nob = sim_.nobility;
  auto townName = [&](int seat) { return sim_.world.settlements[(size_t)seat].name; };
  if (feuds.estates.empty()) return;
  ui::label("Among the houses", x, y, 17, ui::th.accent2);
  y += 24;
  std::string taken, lost;
  for (const Feuds::Estate& e : feuds.estates) {
    if (e.home == courtSeat_ && e.holder != courtSeat_) lost += (lost.empty() ? "" : ", ") + e.name + " (to " + townName(e.holder) + ")";
    if (e.home != courtSeat_ && e.holder == courtSeat_) taken += (taken.empty() ? "" : ", ") + e.name;
  }
  std::string land = util::fmt("Holds %d estates.", feuds.landHeld(courtSeat_));
  if (!taken.empty()) land += " Won: " + taken + ".";
  if (!lost.empty()) land += " Lost: " + lost + ".";
  const float th = ui::wrapHeight(land.c_str(), cw - 8, 16, 1.25f);
  ui::wrapText(land.c_str(), {x + 4, y, cw - 8, th}, 16, ui::th.dim, 1.25f);
  y += th + 4;
  if (const Feuds::War* w = feuds.warOf(courtSeat_)) {
    const float ours = w->attacker == courtSeat_ ? w->score : -w->score;
    const std::string how = ours > 15.f ? "winning" : (ours < -15.f ? "losing" : "undecided");
    ui::labelf(x + 4, y, 16, ui::th.bad, "At war with %s since day %d, %s", townName(Feuds::enemyOf(*w, courtSeat_)).c_str(), w->since, how.c_str());
    y += 22;
  }
  for (const Feuds::Prisoner& p : feuds.prisoners) {
    const int agent = sim_.families.person(p.person).agent;
    if (agent < 0) continue;
    const std::string who = nob.styled(sim_, sim_.agents[(size_t)agent]);
    if (p.home == courtSeat_) {
      ui::labelf(x + 4, y, 16, ui::th.warn, "%s is a prisoner in %s", who.c_str(), townName(p.captor).c_str());
      y += 22;
    } else if (p.captor == courtSeat_) {
      ui::labelf(x + 4, y + 3, 16, ui::th.warn, "Prisoner: %s of %s", who.c_str(), townName(p.home).c_str());
      if (ui::button({x + cw - 220, y, 220, 26}, util::fmt("Pay the ransom (%.0f)", p.ransom).c_str(), sim_.player.coin >= p.ransom)) {
        feuds.playerPaysRansom(sim_, agent);
        break;  // the list has changed
      }
      y += 30;
    }
  }
  y += 10;
}

// News from the town the player is in, and grave news from anywhere.
void App::updateNews() {
  const auto& news = sim_.nobility.news;
  int32_t last = newsSeen_;
  size_t i = news.size();
  while (i > 0 && news[i - 1].minute > newsSeen_) --i;
  for (; i < news.size(); ++i) {
    const bool told = i > 0 && news[i - 1].minute == news[i].minute && news[i - 1].text == news[i].text;  // to both towns it concerns
    if (told && (news[i].level == 2 || news[i - 1].seat == sim_.player.settlement)) continue;
    if (news[i].seat == sim_.player.settlement || news[i].level == 2) toast(news[i].text, news[i].level);
    last = news[i].minute;
  }
  newsSeen_ = last;
}

void App::startAtManor() {
  const int seat = sim_.player.settlement;
  if (seat < 0 || seat >= (int)sim_.nobility.houses.size() || sim_.nobility.houses[(size_t)seat].manor < 0) return;
  const Building& b = sim_.world.buildings[(size_t)sim_.nobility.houses[(size_t)seat].manor];
  Player& pl = sim_.player;
  for (float d = 5.f; d <= 16.f; d += 1.f) {
    const Vec2 at{b.doorX + std::cos(b.rot) * d, b.doorY + std::sin(b.rot) * d};
    if (sim_.world.blocked(at.x, at.y, 0.5f) || sim_.world.insideOf(at.x, at.y) >= 0) continue;
    pl.pos = at;
    break;
  }
  pl.floor = 0;
  pl.yaw = b.rot + PI;
  playerY_ = pl.y = sim_.world.groundAt(pl.pos.x, pl.pos.y);
  showIntro_ = false;
  crowd_.reset(sim_);
  updateCamera();
}
