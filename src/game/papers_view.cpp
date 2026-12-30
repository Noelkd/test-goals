// The papers that lie in a building: loan notes, warrants, marriage and birth lines, the books of a guild, a temple or the
// court, and the book in which a shop writes what it sells.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"

namespace {
constexpr int kRows = 16;
const Color kInk{52, 38, 26, 255}, kFaded{120, 98, 70, 255};

const char* tabName(int kind) {
  static const char* const kNames[Contracts::KIND_COUNT] = {"Loans", "Warrants", "Marriages", "Members", "Births", "Deaths", "Leases", "Deeds", "Indentures"};
  return kNames[kind];
}

Color darker(Color c, float f) { return {(unsigned char)(c.r * f), (unsigned char)(c.g * f), (unsigned char)(c.b * f), 255}; }

// Every notary has a seal of their own: the colour of the wax, the edge, and what is cut into it follow from who they are.
void notarySeal(Vector2 at, float r, PersonId who, const Person& p) {
  static const Color kWax[] = {{36, 74, 122, 255}, {32, 98, 66, 255}, {112, 42, 104, 255}, {168, 112, 26, 255}, {44, 44, 52, 255}, {150, 62, 24, 255}, {24, 100, 112, 255}};
  const uint64_t h = hash64((uint64_t)who * 7919u + 17u);
  const Color wax = kWax[h % std::size(kWax)], low = darker(wax, 0.62f), high{(unsigned char)std::min(255, wax.r + 70), (unsigned char)std::min(255, wax.g + 70), (unsigned char)std::min(255, wax.b + 70), 255};
  const int edge = 9 + (int)(h >> 8) % 8;
  for (int i = 0; i < edge; ++i) {  // the wax has run
    const float a = (float)i * 2.f * PI / (float)edge;
    DrawCircleV({at.x + std::cos(a) * r * 0.88f, at.y + std::sin(a) * r * 0.88f}, r * 0.24f, wax);
  }
  DrawCircleV(at, r * 0.98f, wax);
  DrawRing(at, r * 0.76f, r * 0.84f, 0, 360, 40, low);
  if ((h >> 16) & 1) DrawRing(at, r * 0.66f, r * 0.70f, 0, 360, 40, low);
  const float q = r * 0.52f;
  const float turn = (float)((h >> 20) % 4) * 45.f;
  switch ((h >> 24) % 6) {
    case 0: DrawPoly(at, 4, q, turn, low); break;                                         // a lozenge
    case 1:                                                                                // a star
      for (int k = 0; k < 2; ++k) DrawPoly(at, 3, q, turn + 60.f * (float)k, low);
      break;
    case 2:                                                                                // a cross
      DrawRectangleRec({at.x - q * 0.24f, at.y - q, q * 0.48f, q * 2}, low);
      DrawRectangleRec({at.x - q, at.y - q * 0.24f, q * 2, q * 0.48f}, low);
      break;
    case 3:                                                                                // a moon
      DrawCircleV(at, q, low);
      DrawCircleV({at.x + q * 0.45f, at.y - q * 0.2f}, q * 0.82f, wax);
      break;
    case 4:                                                                                // a flower
      for (int k = 0; k < 6; ++k) DrawCircleV({at.x + std::cos((float)k * PI / 3) * q * 0.6f, at.y + std::sin((float)k * PI / 3) * q * 0.6f}, q * 0.4f, low);
      break;
    default: DrawPoly(at, 6, q, turn, low); break;
  }
  const std::string initials = p.first.substr(0, 1) + p.surname.substr(0, 1);
  ui::labelIn(initials.c_str(), {at.x - r, at.y - 13, r * 2, 26}, r * 0.6f, high, 1);
}
}  // namespace

// The building the player is in, or the stall they stand at, if there is anything to read there, or -1.
int App::papersHere() const {
  const Player& pl = sim_.player;
  if (pl.cave >= 0) return -1;
  int b = sim_.world.insideOf(pl.pos.x, pl.pos.y, nullptr, pl.floor);
  if (b < 0) b = stallNearPlayer(3.f);
  if (b < 0) return -1;
  return sim_.contracts.lyingIn(b).empty() && !sim_.contracts.bookLines(b) && !sim_.sales.booksIn(b) ? -1 : b;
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
  if (sim_.sales.booksIn(building)) s += (s.empty() ? "" : ", ") + std::string("a book of sales");
  return s;
}

void App::openPapers(int building) {
  papersAt_ = building, paperPage_ = 0, paper_ = 0, paperTab_ = -1, salesPage_ = 0, salesBook_ = 0;
  paperList_.clear(), paperSeen_ = 0;
  setModal(Modal::Papers);
}

// Loose papers first, those in force before those that are over, and then the book, the latest entries first.
void App::listPapers() {
  const Contracts& all = sim_.contracts;
  if (paperSeen_ == all.version() + 1) return;
  paperSeen_ = all.version() + 1;
  paperList_.clear();
  std::fill(std::begin(paperKinds_), std::end(paperKinds_), 0);
  auto add = [&](uint32_t id, bool line) {
    const Contracts::Contract* c = all.find(id);
    if (!c) return;
    ++paperKinds_[c->kind];
    if (paperTab_ < 0 || paperTab_ == c->kind) paperList_.push_back({id, line});
  };
  for (const Contracts::Lying& l : all.lyingIn(papersAt_)) add(l.contract, false);
  std::stable_sort(paperList_.begin(), paperList_.end(), [&](auto& a, auto& b) {
    const bool x = all.find(a.first)->over(), y = all.find(b.first)->over();
    return x != y ? y : a.first > b.first;
  });
  const std::vector<uint32_t>& lines = all.linesIn(papersAt_);
  for (size_t i = lines.size(); i-- > 0;) add(lines[i], true);
}

void App::drawSalesBook(const Sales::Book& book, Rectangle s) {
  const Sales& sales = sim_.sales;
  DrawRectangleRec({s.x + 4, s.y + 5, s.width, s.height}, {0, 0, 0, 90});
  DrawRectangleRec(s, {236, 228, 206, 255});
  std::string title = sales.title(sim_, book);
  float size = 24;
  while (size > 13 && ui::textW(title.c_str(), size) > s.width - 40) --size;
  ui::labelIn(title.c_str(), {s.x, s.y + 12, s.width, 34}, size, kInk, 1);
  // the latest day first, each with what came in on it
  struct Row { int day; const Sales::Line* line; };
  std::vector<Row> rows;
  for (size_t i = book.lines.size(); i > 0;) {
    size_t from = i - 1;
    while (from > 0 && book.lines[from - 1].day == book.lines[i - 1].day) --from;
    rows.push_back({book.lines[from].day, nullptr});
    for (size_t k = from; k < i; ++k) rows.push_back({book.lines[k].day, &book.lines[k]});
    i = from;
  }
  const float gap = 21;
  const int fit = std::max(1, (int)((s.height - 96) / gap)), pages = std::max(1, ((int)rows.size() + fit - 1) / fit);
  salesPage_ = std::clamp(salesPage_, 0, pages - 1);
  float y = s.y + 54;
  for (int i = salesPage_ * fit; i < std::min((int)rows.size(), (salesPage_ + 1) * fit); ++i, y += gap) {
    DrawLineEx({s.x + 16, y + gap - 2}, {s.x + s.width - 16, y + gap - 2}, 1.f, {200, 186, 156, 255});
    if (!rows[(size_t)i].line) {
      ui::label(util::fmt("Day %d", rows[(size_t)i].day + 1).c_str(), s.x + 18, y, 17, {132, 30, 26, 255});
      const std::string sum = util::fmt("%.0f coins", Sales::takings(book, rows[(size_t)i].day));
      ui::label(sum.c_str(), s.x + s.width - 18 - ui::textW(sum.c_str(), 17), y, 17, {132, 30, 26, 255});
      continue;
    }
    const std::string t = sales.text(sim_, book, *rows[(size_t)i].line);
    float w = 15;
    while (w > 10 && ui::textW(t.c_str(), w) > s.width - 50) --w;
    ui::label(t.c_str(), s.x + 32, y + 1, w, kInk);
  }
  const float by = s.y + s.height - 36;
  if (pages < 2) return;
  if (ui::button({s.x + 16, by, 36, 28}, "<", salesPage_ > 0)) --salesPage_;
  ui::labelIn(util::fmt("page %d of %d", salesPage_ + 1, pages).c_str(), {s.x + 56, by, s.width - 112, 28}, 15, kFaded, 1);
  if (ui::button({s.x + s.width - 52, by, 36, 28}, ">", salesPage_ + 1 < pages)) ++salesPage_;
}

void App::drawPapersPanel(ScreenSize screen) {
  const Contracts& all = sim_.contracts;
  if (papersAt_ < 0 || papersAt_ >= (int)sim_.world.buildings.size()) {
    modal_ = Modal::None;
    return;
  }
  listPapers();
  const Sales::Book* books[2] = {sim_.sales.of(papersAt_), sim_.sales.ofGuild(papersAt_)};
  ui::dim({0, 0, screen.w, screen.h}, 0.35f);
  const float w = std::min(1000.f, screen.w - 40), h = std::min(690.f, screen.h - 40);
  const Rectangle p{(screen.w - w) * 0.5f, (screen.h - h) * 0.5f, w, h};
  const Building& b = sim_.world.buildings[(size_t)papersAt_];
  ui::panelTitle(p, (b.kind == BK_home ? "Papers of the " + sim_.householdName(papersAt_) + " household" : b.kind == BK_stall ? "Papers at " + Sales::placeName(b.name) : "Papers in " + Sales::placeName(b.name)).c_str());
  const float x = p.x + 20, lw = 400;
  float y = p.y + 54;

  // ---- the kinds there are, to look at one alone
  int kinds = 0;
  for (int n : paperKinds_) kinds += n > 0;
  if (kinds > 1) {
    float tx = x;
    for (int k = -1; k < (int)Contracts::KIND_COUNT; ++k) {
      if (k >= 0 && !paperKinds_[k]) continue;
      const std::string name = k < 0 ? "All" : util::fmt("%s %d", tabName(k), paperKinds_[k]);
      const float tw = ui::textW(name.c_str(), 18) + 24;
      if (ui::button({tx, y, tw, 30}, name.c_str(), true, paperTab_ == k) && paperTab_ != k) paperTab_ = k, paperPage_ = 0, paper_ = 0, salesBook_ = 0, paperSeen_ = 0;
      tx += tw + 6;
    }
    y += 40;
  }
  const float top = y;
  auto row = [&](const std::string& text, bool mine, Color c) {
    const Rectangle r{x, y, lw, 26};
    if (mine || ui::hovered(r)) DrawRectangleRounded(r, 0.25f, 4, mine ? ui::th.panelHi : ui::th.button);
    int size = 15;
    while (size > 11 && ui::textW(text.c_str(), (float)size) > lw - 16) --size;
    ui::labelIn(text.c_str(), {r.x + 8, r.y, r.width - 16, r.height}, (float)size, mine ? ui::th.accent : c, 0);
    y += 29;
    return ui::hovered(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
  };
  // ---- the books of sales, and below them the papers
  if (salesBook_ && !books[salesBook_ - 1]) salesBook_ = 0;
  if (paperList_.empty() && !salesBook_) salesBook_ = books[0] ? 1 : books[1] ? 2 : 0;
  int shown = kRows;
  for (int k = 0; k < 2; ++k)
    if (books[k]) {
      --shown;
      if (row(sim_.sales.title(sim_, *books[k]), salesBook_ == k + 1, ui::th.text)) salesBook_ = k + 1, salesPage_ = 0;
    }
  shown = std::max(1, std::min(shown, (int)((p.y + h - 54 - y) / 29.f)));
  const int pages = std::max(1, ((int)paperList_.size() + shown - 1) / shown);
  paperPage_ = std::clamp(paperPage_, 0, pages - 1);
  if (paperList_.empty() && !books[0] && !books[1]) ui::label("Nothing here any more.", x, y, 16, ui::th.dim);
  if (std::none_of(paperList_.begin(), paperList_.end(), [&](auto& e) { return e.first == paper_; })) paper_ = paperList_.empty() ? 0 : paperList_[0].first;
  for (int i = paperPage_ * shown; i < std::min((int)paperList_.size(), (paperPage_ + 1) * shown); ++i) {
    const auto [id, line] = paperList_[(size_t)i];
    const Contracts::Contract* c = all.find(id);
    if (c && row((line ? "In the book: " : "") + all.title(sim_, *c), !salesBook_ && id == paper_, c->over() ? ui::th.faint : ui::th.text)) paper_ = id, salesBook_ = 0;
  }
  if (pages > 1) {
    const float by = p.y + h - 44;
    if (ui::button({x, by, 40, 32}, "<", paperPage_ > 0)) --paperPage_;
    ui::labelIn(util::fmt("%d of %d", paperPage_ + 1, pages).c_str(), {x + 44, by, 100, 32}, 16, ui::th.dim, 1);
    if (ui::button({x + 148, by, 40, 32}, ">", paperPage_ + 1 < pages)) ++paperPage_;
  }

  // ---- the one that is unfolded
  const Rectangle s{x + lw + 24, top, w - lw - 64, p.y + h - 116 - top};
  if (salesBook_) {
    drawSalesBook(*books[salesBook_ - 1], {s.x, s.y, s.width, s.height + 56});
  } else if (const Contracts::Contract* c = all.find(paper_)) {
    const bool vellum = all.rules.kinds[c->kind].on == sim_.econ.index("vellum");
    DrawRectangleRec({s.x + 4, s.y + 5, s.width, s.height}, {0, 0, 0, 90});
    DrawRectangleRec(s, vellum ? Color{240, 232, 212, 255} : Color{224, 204, 164, 255});
    DrawRectangleLinesEx({s.x + 9, s.y + 9, s.width - 18, s.height - 18}, 1.f, kFaded);
    if (all.rules.kinds[c->kind].copies == 2)  // the wavy cut between the two halves
      for (float cx = s.x; cx < s.x + s.width; cx += 12) DrawTriangle({cx, s.y}, {cx + 6, s.y + 7}, {cx + 12, s.y}, ui::th.panel);
    ui::labelIn(all.rules.kinds[c->kind].name.c_str(), {s.x, s.y + 22, s.width, 34}, 26, kInk, 1);
    DrawLineEx({s.x + 60, s.y + 62}, {s.x + s.width - 60, s.y + 62}, 1.f, kFaded);
    ui::wrapText(all.text(sim_, *c).c_str(), {s.x + 30, s.y + 80, s.width - 60, s.height - 170}, 18, kInk, 1.4f);
    if (c->writer) {  // the seal of whoever wrote it
      const Vector2 at{s.x + s.width - 56, s.y + s.height - 50};
      DrawCircleV(at, 24, {132, 30, 26, 255});
      DrawCircleV(at, 17, {160, 44, 36, 255});
      ui::labelIn(sim_.families.person(c->writer).first.substr(0, 1).c_str(), {at.x - 16, at.y - 14, 32, 28}, 20, {110, 22, 20, 255}, 1);
    }
    if (c->notary) {
      const Person& n = sim_.families.person(c->notary);
      const Vector2 at{s.x + 62, s.y + s.height - 58};
      notarySeal(at, 34, c->notary, n);
      ui::label(n.name().c_str(), at.x + 48, at.y - 18, 18, kInk);
      ui::label("notary", at.x + 48, at.y + 4, 15, kFaded);
    }
    ui::wrapText(all.whereText(sim_, *c).c_str(), {s.x, s.y + s.height + 12, s.width, 56}, 15, ui::th.dim, 1.3f);
  }
  if (ui::button({p.x + w - 132, p.y + h - 44, 112, 32}, "Close  [C]")) closeModal();
}
