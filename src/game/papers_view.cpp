// The papers that lie in a building: loan notes, warrants, marriage lines, and the book of a guild or a temple.
#include <algorithm>

#include "game/app.h"
#include "game/ui.h"

namespace {
constexpr int kRows = 16;
}

// The building the player is in, if there is anything to read there, or -1.
int App::papersHere() const {
  const Player& pl = sim_.player;
  if (pl.cave >= 0) return -1;
  const int b = sim_.world.insideOf(pl.pos.x, pl.pos.y, nullptr, pl.floor);
  if (b < 0) return -1;
  return sim_.contracts.lyingIn(b).empty() && !sim_.contracts.bookLines(b) ? -1 : b;
}

// "2 loan notes, 1 marriage lines; a book with 140 names"
std::string App::papersLine(int building) const {
  const int lines = sim_.contracts.bookLines(building);
  int n[Contracts::KIND_COUNT] = {};
  for (const Contracts::Lying& l : sim_.contracts.lyingIn(building))
    if (const Contracts::Contract* c = sim_.contracts.find(l.contract); c && !c->over()) ++n[c->kind];
  std::string s;
  for (int k = 0; k < Contracts::KIND_COUNT; ++k)
    if (n[k]) s += (s.empty() ? "" : ", ") + util::lower(sim_.contracts.rules.kinds[(size_t)k].name) + (n[k] > 1 ? util::fmt(" (%d)", n[k]) : "");
  if (lines) s += (s.empty() ? "" : ", ") + util::fmt("a book with %d %s", lines, lines == 1 ? "entry" : "entries");
  return s;
}

void App::openPapers(int building) {
  papersAt_ = building, paperPage_ = 0, paper_ = 0;
  setModal(Modal::Papers);
}

void App::drawPapersPanel(ScreenSize screen) {
  const Contracts& all = sim_.contracts;
  if (papersAt_ < 0 || papersAt_ >= (int)sim_.world.buildings.size()) {
    modal_ = Modal::None;
    return;
  }
  // loose papers first, those in force before those that are over, and then the book, the latest entries first
  std::vector<std::pair<const Contracts::Contract*, bool>> list;
  for (const Contracts::Lying& l : all.lyingIn(papersAt_))
    if (const Contracts::Contract* c = all.find(l.contract)) list.push_back({c, false});
  const size_t loose = list.size();
  for (auto it = all.all().rbegin(); it != all.all().rend(); ++it)
    for (const Contracts::Paper& p : it->second.papers)
      if (p.line && p.building == papersAt_) list.push_back({&it->second, true});
  std::stable_sort(list.begin(), list.begin() + (std::ptrdiff_t)loose, [](auto& a, auto& b) { return a.first->over() != b.first->over() ? b.first->over() : a.first->id > b.first->id; });

  ui::dim({0, 0, screen.w, screen.h}, 0.35f);
  const float w = std::min(1000.f, screen.w - 40), h = std::min(640.f, screen.h - 40);
  const Rectangle p{(screen.w - w) * 0.5f, (screen.h - h) * 0.5f, w, h};
  const Building& b = sim_.world.buildings[(size_t)papersAt_];
  ui::panelTitle(p, (b.kind == BK_home ? "Papers of the " + sim_.householdName(papersAt_) + " household" : "Papers in the " + util::lower(b.name)).c_str());
  const float x = p.x + 20, lw = 400;
  float y = p.y + 54;
  const int pages = std::max(1, ((int)list.size() + kRows - 1) / kRows);
  paperPage_ = std::clamp(paperPage_, 0, pages - 1);
  if (list.empty()) ui::label("Nothing here any more.", x, y, 16, ui::th.dim);
  if (std::none_of(list.begin(), list.end(), [&](auto& e) { return e.first->id == paper_; })) paper_ = list.empty() ? 0 : list[0].first->id;
  for (int i = paperPage_ * kRows; i < std::min((int)list.size(), (paperPage_ + 1) * kRows); ++i, y += 29) {
    const auto& [c, line] = list[(size_t)i];
    const Rectangle r{x, y, lw, 26};
    const bool mine = c->id == paper_;
    if (mine || ui::hovered(r)) DrawRectangleRounded(r, 0.25f, 4, mine ? ui::th.panelHi : ui::th.button);
    if (ui::hovered(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) paper_ = c->id;
    std::string s = (line ? "In the book: " : "") + all.title(sim_, *c);
    int size = 15;
    while (size > 11 && ui::textW(s.c_str(), (float)size) > lw - 16) --size;
    ui::labelIn(s.c_str(), {r.x + 8, r.y, r.width - 16, r.height}, (float)size, c->over() ? ui::th.faint : mine ? ui::th.accent : ui::th.text, 0);
  }
  if (pages > 1) {
    const float by = p.y + h - 44;
    if (ui::button({x, by, 40, 32}, "<", paperPage_ > 0)) --paperPage_;
    ui::labelIn(util::fmt("%d of %d", paperPage_ + 1, pages).c_str(), {x + 44, by, 100, 32}, 16, ui::th.dim, 1);
    if (ui::button({x + 148, by, 40, 32}, ">", paperPage_ + 1 < pages)) ++paperPage_;
  }

  // ---- the one that is unfolded
  if (const Contracts::Contract* c = all.find(paper_)) {
    const bool vellum = all.rules.kinds[c->kind].on == sim_.econ.index("vellum");
    const Rectangle s{x + lw + 24, p.y + 54, w - lw - 64, h - 170};
    const Color sheet = vellum ? Color{240, 232, 212, 255} : Color{224, 204, 164, 255}, ink{52, 38, 26, 255}, faded{120, 98, 70, 255};
    DrawRectangleRec({s.x + 4, s.y + 5, s.width, s.height}, {0, 0, 0, 90});
    DrawRectangleRec(s, sheet);
    DrawRectangleLinesEx({s.x + 9, s.y + 9, s.width - 18, s.height - 18}, 1.f, faded);
    if (c->papers.size() == 2 && !c->papers[0].line && !c->papers[1].line)  // the wavy cut between the two halves
      for (float cx = s.x; cx < s.x + s.width; cx += 12) DrawTriangle({cx, s.y}, {cx + 6, s.y + 7}, {cx + 12, s.y}, ui::th.panel);
    ui::labelIn(all.rules.kinds[c->kind].name.c_str(), {s.x, s.y + 22, s.width, 34}, 26, ink, 1);
    DrawLineEx({s.x + 60, s.y + 62}, {s.x + s.width - 60, s.y + 62}, 1.f, faded);
    ui::wrapText(all.text(sim_, *c).c_str(), {s.x + 30, s.y + 80, s.width - 60, s.height - 130}, 18, ink, 1.4f);
    if (c->writer) {  // the seal
      const Vector2 at{s.x + s.width - 56, s.y + s.height - 50};
      DrawCircleV(at, 24, {132, 30, 26, 255});
      DrawCircleV(at, 17, {160, 44, 36, 255});
      ui::labelIn(sim_.families.person(c->writer).first.substr(0, 1).c_str(), {at.x - 16, at.y - 14, 32, 28}, 20, {110, 22, 20, 255}, 1);
    }
    ui::wrapText(all.whereText(sim_, *c).c_str(), {s.x, s.y + s.height + 14, s.width, 60}, 15, ui::th.dim, 1.3f);
  }
  if (ui::button({p.x + w - 132, p.y + h - 44, 112, 32}, "Close  [C]")) closeModal();
}
