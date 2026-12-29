// The family tree of a villager, and news of the families the player knows.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"

std::string App::familyLine(PersonId of) const {
  const Families& f = sim_.families;
  const Person& p = f.person(of);
  std::string s = util::fmt("%d years", (int)f.age(of));
  if (f.spouseOf(of)) s += "  ·  married to " + f.person(p.spouse).first;
  else if (p.spouse) s += p.woman ? "  ·  widow" : "  ·  widower";
  else if (p.celibate) s += "  ·  has taken vows";
  else s += "  ·  not married";
  if (const size_t n = f.childrenOf(of).size()) s += util::fmt("  ·  %d %s", (int)n, n == 1 ? "child" : "children");
  return s;
}

void App::openTree(PersonId of) {
  tree_ = of;
  treeBack_.clear();
}

void App::updateTree() {
  if (IsKeyPressed(KEY_BACKSPACE) && !treeBack_.empty()) tree_ = treeBack_.back(), treeBack_.pop_back();
  if (tree_ && !IsKeyPressed(KEY_T) && !IsKeyPressed(KEY_ESCAPE) && !IsKeyPressed(KEY_E)) return;
  tree_ = kNoPerson;
  if (modal_ == Modal::Family) modal_ = Modal::None;
}

void App::drawFamilyTree(ScreenSize screen) {
  const Families& f = sim_.families;
  const Person& me = f.person(tree_);
  const float w = std::min(1220.f, screen.w - 40), h = std::min(690.f, screen.h - 40);
  const Rectangle p{(screen.w - w) * 0.5f, (screen.h - h) * 0.5f, w, h};
  DrawRectangle(0, 0, (int)screen.w, (int)screen.h, ui::th.overlay);
  ui::panelTitle(p, (tree_ == sim_.player.person ? "Your family" : "The family of " + me.name()).c_str());
  const char* help = treeBack_.empty() ? "click a relative to follow the line   ·   T to close" : "Backspace: go back   ·   T to close";
  ui::label(help, p.x + w - 20 - ui::textW(help, 15), p.y + 14, 15, ui::th.dim);

  const float rowH = (h - 70) / 5.f, boxH = std::min(84.f, rowH - 26.f), gap = 10.f;
  auto rowY = [&](int row) { return p.y + 58 + (float)row * rowH; };
  PersonId next = kNoPerson;
  // draws one person and returns the middle of the box
  auto box = [&](PersonId id, float x, float y, float bw) {
    const Person& q = f.person(id);
    const Rectangle r{x, y, bw, boxH};
    const bool hover = CheckCollisionPointRec(GetMousePosition(), r), self = id == tree_;
    DrawRectangleRec(r, hover && !self ? ui::th.buttonHi : (q.alive() ? ui::th.panelHi : ui::th.bg));
    DrawRectangleLinesEx(r, self ? 2.f : 1.f, self ? ui::th.accent : ui::th.border);
    BeginScissorMode((int)x + 2, (int)y, (int)bw - 4, (int)boxH);
    const std::string kin = self ? "" : f.kinship(tree_, id);
    ui::label((id == sim_.player.person ? "You, " + q.name() : q.name()).c_str(), x + 9, y + 6, 17, q.alive() ? (self ? ui::th.accent : ui::th.text) : ui::th.dim);
    const std::string years = q.cause != DC_none ? util::fmt("died at %d", (int)f.age(id))
                              : q.gone           ? "left the island"
                                                 : util::fmt("%d years", (int)f.age(id));
    ui::label(kin.empty() ? years.c_str() : (kin + ", " + years).c_str(), x + 9, y + 28, 14, ui::th.dim);
    std::string about = q.trade >= 0 ? sim_.jobs.occ(q.trade).name : (f.grown(id) ? "" : "a child");
    if (q.cause != DC_none) about = (q.trade >= 0 ? about + ", " : std::string()) + deathCauseText(q.cause);
    if (q.alive()) about += (about.empty() ? "" : ", ") + sim_.world.settlements[(size_t)q.town].name;
    ui::label(about.c_str(), x + 9, y + 47, 14, ui::th.faint);
    if (q.maiden != q.surname) ui::label(("born " + q.maiden).c_str(), x + 9, y + 64, 13, ui::th.faint);
    EndScissorMode();
    if (hover && !self && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) next = id;
    return x + bw * 0.5f;
  };
  // a row of people centred on x; returns the middles
  auto row = [&](std::vector<PersonId> ids, int at, float cx, float room) {
    std::vector<float> mid;
    const size_t fit = (size_t)std::max(1.f, std::floor((room + gap) / (128.f + gap)));
    const size_t hidden = ids.size() > fit ? ids.size() - fit : 0;
    ids.resize(ids.size() - hidden);
    if (ids.empty()) return mid;
    const float bw = std::min(214.f, (room + gap) / (float)ids.size() - gap), total = (bw + gap) * (float)ids.size() - gap;
    float x = std::clamp(cx - total * 0.5f, p.x + 20, std::max(p.x + 20, p.x + w - 20 - total));
    for (PersonId id : ids) mid.push_back(box(id, x, rowY(at), bw)), x += bw + gap;
    if (hidden) ui::labelf(x - gap - 70, rowY(at) + boxH + 3, 14, ui::th.dim, "and %d more", (int)hidden);
    return mid;
  };
  auto line = [&](float x0, float y0, float x1, float y1) { DrawLineEx({x0, y0}, {x1, y1}, 1.5f, ui::th.faint); };
  auto fork = [&](float from, int upper, const std::vector<float>& to) {  // from a couple down to their children
    if (to.empty()) return;
    const float y0 = rowY(upper) + boxH, y2 = rowY(upper + 1), y1 = (y0 + y2) * 0.5f;
    line(from, y0, from, y1);
    line(std::min(from, to.front()), y1, std::max(from, to.back()), y1);
    for (float x : to) line(x, y1, x, y2);
  };
  auto known = [&](std::initializer_list<PersonId> ids) {
    std::vector<PersonId> out;
    for (PersonId id : ids)
      if (id != kNoPerson) out.push_back(id);
    return out;
  };
  const float cx = p.x + w * 0.5f, half = w * 0.5f - 30;

  // parents, and above them theirs
  const auto parents = row(known({me.father, me.mother}), 1, cx, 460);
  int k = 0;
  for (PersonId id : known({me.father, me.mother})) {
    const Person& q = f.person(id);
    const bool left = parents.size() < 2 || k == 0;
    const auto up = row(known({q.father, q.mother}), 0, left && parents.size() > 1 ? cx - half * 0.5f - 10 : (left ? cx : cx + half * 0.5f + 10), half);
    if (!up.empty()) fork((up.front() + up.back()) * 0.5f, 0, {parents[(size_t)k]});
    ++k;
  }
  // brothers and sisters by age, with the one asked about among them; husband or wife on the right
  std::vector<PersonId> own = f.siblingsOf(tree_, false);
  own.insert(std::upper_bound(own.begin(), own.end(), tree_, [&](PersonId a, PersonId b) { return f.person(a).born < f.person(b).born; }), tree_);
  const float spouseW = me.spouse ? 224.f : 0.f, room = w - 40 - spouseW;
  const size_t fit = (size_t)std::max(1.f, std::floor((room + gap) / (128.f + gap)));
  while (own.size() > fit) {  // keep the one asked about in sight; the dead make room first
    auto it = std::find_if(own.rbegin(), own.rend(), [&](PersonId id) { return id != tree_ && !f.person(id).alive(); });
    if (it == own.rend()) it = std::find_if(own.rbegin(), own.rend(), [&](PersonId id) { return id != tree_; });
    own.erase(std::next(it).base());
  }
  const auto level = row(own, 2, cx - spouseW * 0.5f, room);
  if (!parents.empty()) fork((parents.front() + parents.back()) * 0.5f, 1, level);
  float couple = level[(size_t)(std::find(own.begin(), own.end(), tree_) - own.begin())];
  if (me.spouse) {
    const float bw = std::min(214.f, (room + gap) / (float)own.size() - gap), x = level.back() + bw * 0.5f + 24;
    const float y = rowY(2) + boxH;
    const float s = box(me.spouse, std::min(x, p.x + w - 20 - 204), rowY(2), 204);
    line(couple, y + 6, s, y + 6), line(couple, y, couple, y + 6), line(s, y, s, y + 6);
    couple = (couple + s) * 0.5f;
  }
  const auto kids = row(me.children, 3, couple, w - 40);
  if (!kids.empty()) fork(couple, 2, kids);
  std::vector<PersonId> grand;
  for (PersonId c : me.children)
    for (PersonId g : f.person(c).children) grand.push_back(g);
  const auto last = row(grand, 4, cx, w - 40);
  for (size_t i = 0; i < last.size(); ++i)
    for (size_t c = 0; c < kids.size(); ++c)
      if (f.person(grand[i]).father == me.children[c] || f.person(grand[i]).mother == me.children[c]) line(kids[c], rowY(3) + boxH, last[i], rowY(4));

  if (next) {
    treeBack_.push_back(tree_);
    tree_ = next;
  }
}

void App::familyToasts() {
  if (sim_.day() == familyDay_) return;
  familyDay_ = sim_.day();
  const Families& f = sim_.families;
  const PersonId me = sim_.player.person;
  auto known = [&](PersonId id) {
    if (id && (id == me || !f.kinship(me, id).empty())) return true;
    return id && std::any_of(sim_.player.known.begin(), sim_.player.known.end(), [&](const auto& k) { return k.second.talks > 0 && sim_.personOf((int)k.first) == id; });
  };
  int told = 0;
  for (auto& n : f.news()) {
    const Person &a = f.person(n.who), &b = f.person(n.other);
    std::string s;
    if (n.kind == FamilyNews::Death && known(n.who)) s = util::fmt("%s has died %s, aged %d", a.name().c_str(), deathCauseText(a.cause), (int)f.age(n.who));
    if (n.kind == FamilyNews::Wedding && (known(n.who) || known(n.other))) s = a.name() + " has married " + b.first + " " + b.maiden;
    if (n.kind == FamilyNews::Birth && (known(a.mother) || known(a.father))) s = util::fmt("%s and %s have a %s, %s", b.first.c_str(), f.person(a.father).name().c_str(), a.woman ? "daughter" : "son", a.first.c_str());
    if (n.kind == FamilyNews::Birth && a.father == me) s = util::fmt("You have a %s! %s and you have called the child %s", a.woman ? "daughter" : "son", b.first.c_str(), a.first.c_str());
    if (n.kind == FamilyNews::Death && !f.kinship(me, n.who).empty()) s = util::fmt("Your %s %s has died %s, aged %d", f.kinship(me, n.who).c_str(), a.first.c_str(), deathCauseText(a.cause), (int)f.age(n.who));
    if (!s.empty() && ++told <= 3) toast(s, n.kind == FamilyNews::Death ? 1 : 0);
  }
}

// To the largest group of children at play in the town the player is in.
void App::demoChildren() {
  const World& w = sim_.world;
  const Settlement& s = w.settlements[(size_t)sim_.player.settlement];
  Vec2 best = s.center;
  int most = 0;
  auto teleport = [&](Vec2 p, float yaw) {
    Player& pl = sim_.player;
    pl.pos = p, pl.floor = 0, pl.y = playerY_ = w.groundAt(p.x, p.y, 0), pl.velY = 0, pl.yaw = yaw, pl.pitch = -0.08f;
    pl.thirdPerson = false;
    crowd_.reset(sim_);
    updateCamera();
  };
  for (int k = 0; k < 6; ++k) {
    const float a = (float)k * 1.0472f;
    teleport({s.center.x + std::cos(a) * s.radius * 0.6f, s.center.y + std::sin(a) * s.radius * 0.6f}, 0);
    for (int i = 0; i < 200; ++i) crowd_.update(sim_, 0.1f);
    for (const Child& c : crowd_.children().all()) {
      if (c.building >= 0) continue;
      int n = 0;
      for (const Child& o : crowd_.children().all()) n += o.building < 0 && dist2(o.spot, c.spot) < 1.f;
      if (n > most) most = n, best = c.spot;
    }
  }
  auto look = [&](Vec2 at, float from) {
    for (int k = 0; k < 16; ++k) {
      const float a = (float)k * 0.3927f;
      const Vec2 p{at.x + std::cos(a) * from, at.y + std::sin(a) * from};
      if (w.blocked(p.x, p.y, 0.6f) || w.insideOf(p.x, p.y) >= 0 || !w.clearLine(p, at)) continue;
      teleport(p, a + PI);
      return;
    }
  };
  look(best, 7.f);
  // the middle of those who really are there now
  Vec2 mid;
  int n = 0;
  for (const Child& c : crowd_.children().all())
    if (c.building < 0 && dist2(c.spot, best) < 1.f) mid = mid + c.pos, ++n;
  if (n > 0) look(mid * (1.f / (float)n), 5.f);
}
