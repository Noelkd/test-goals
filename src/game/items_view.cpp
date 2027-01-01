// Things one can point at: what they are, what they are worth, whose they are; and taking, buying and putting them back.
#include <algorithm>

#include "game/app.h"
#include "game/ui.h"
#include "raymath.h"

namespace {
constexpr float kReach = 2.3f;  // from the eyes, in metres

const char* stateOf(const Sim& sim, const belongings::Thing& t, float c) {
  const ResourceDef& rd = sim.econ.def(t.res);
  if (t.kind == belongings::Thing::Candle) return c > 0.92f ? "new" : c > 0.55f ? "partly burnt down" : c > 0.2f ? "well burnt down" : "a stub";
  if (rd.food || rd.larder > 0.f) return c > 0.8f ? "fresh" : c > 0.45f ? "partly eaten" : "nearly finished";
  return c > 0.8f ? "as good as new" : c > 0.55f ? "in good condition" : c > 0.3f ? "worn" : c > 0.12f ? "badly worn" : "falling apart";
}

std::string kilos(float kg) { return kg >= 9.95f ? util::fmt("%.0f kg", kg) : kg >= 0.095f ? util::fmt("%.1f kg", kg) : util::fmt("%.0f g", std::max(1.f, kg * 1000.f)); }

std::string coins(float v) { return v < 0.95f ? std::string("less than a coin") : util::fmt("about %.0f %s", v, v < 1.5f ? "coin" : "coins"); }

std::string homeName(const Sim& sim, int building) {
  const Building& b = sim.world.buildings[(size_t)building];
  return b.kind == BK_home && b.structureId != "tenement" ? "the " + sim.householdName(building) + " household" : b.kind == BK_stall ? "the market" : "the " + util::lower(b.name);
}

std::string plainName(const std::string& name) { return util::lower(name); }
}  // namespace

void App::aimAtItem() {
  aimed_ = false, gap_ = -1;
  const Player& pl = sim_.player;
  if (modal_ != Modal::None || showIntro_ || pl.cave >= 0) return;
  int room = -1;
  const int in = sim_.world.insideOf(pl.pos.x, pl.pos.y, &room, pl.floor);
  const Vector3 eye{pl.pos.x, playerY_ + 1.62f, pl.pos.y};
  const Vector3 look = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
  // with the cursor free it is the mouse that points, else the middle of the screen
  const Ray ray = cursorLocked_ || !opt_.shot.empty() ? Ray{camera_.position, look} : GetMouseRay(GetMousePosition(), camera_);
  aimed_ = renderer_.itemAt(ray, eye, kReach, in, room, item_);
  // the empty place of something that is carried
  float best = 0.82f;
  for (size_t i = 0; i < pl.taken.size(); ++i) {
    const belongings::Taken& t = pl.taken[i];
    const Building& b = sim_.world.buildings[(size_t)t.building];
    const bool stall = b.kind == BK_stall || t.thing.table >= 0;
    if (stall ? in >= 0 : in != t.building || t.thing.floor != pl.floor) continue;
    Vec2 p;
    float y = 0;
    if (!belongings::standsAt(sim_, t.building, t.thing, &p, &y)) continue;  // the table is folded up for today
    const Vector3 at{p.x, y, p.y};
    const Vector3 to = Vector3Subtract(at, eye);
    if (Vector3Length(to) > kReach + (stall ? 0.6f : 0.f)) continue;
    const float facing = Vector3DotProduct(Vector3Normalize(to), look);
    if (facing > best) best = facing, gap_ = (int)i;
  }
}

void App::updateItems() {
  aimAtItem();
  std::string msg;
  bool done = false;
  if (aimed_ && item_.thing.there && IsKeyPressed(KEY_G)) {
    const size_t had = sim_.player.taken.size();
    done = sim_.playerTake(item_.building, item_.thing, &msg);
    if (sim_.player.taken.size() > had && sim_.player.taken.back().stolen) {
      const belongings::Taken& t = sim_.player.taken.back();
      if (!sim_.thefts.byPlayer(sim_, crowd_, t.building, t.thing, t.ware).witnesses) msg += " Nobody saw you.";
    }
  } else if (aimed_ && item_.thing.there && IsKeyPressed(KEY_B)) {
    done = sim_.playerBuyThing(item_.building, item_.thing, &msg);
  } else if (aimed_ && item_.thing.kind == belongings::Thing::Candle && !item_.thing.there && gap_ < 0 && IsKeyPressed(KEY_P)) {
    done = sim_.playerSetCandle(item_.building, item_.thing.unit, &msg);
  } else if (gap_ >= 0 && IsKeyPressed(KEY_P)) {
    const belongings::Taken back = sim_.player.taken[(size_t)gap_];
    done = sim_.playerPutBack((size_t)gap_, &msg);
    if (done && back.stolen) {
      sim_.thefts.returned(sim_, back.building, back.thing);
    }
  }
  if (!msg.empty()) toast(msg, done ? 0 : 1);
  if (done) renderer_.goodsChanged(), aimed_ = false, gap_ = -1;
}

// --at theft: something has just been taken from the stall one stands at. again: and the people around know one for a thief.
void App::startAtTheft(bool again) {
  Player& pl = sim_.player;
  int stall = -1;
  for (const Building& b : sim_.world.buildings)
    if (b.kind == BK_stall && dist({b.x, b.y}, pl.pos) < 6.f && (stall < 0 || dist({b.x, b.y}, pl.pos) < dist({sim_.world.buildings[(size_t)stall].x, sim_.world.buildings[(size_t)stall].y}, pl.pos))) stall = b.id;
  if (stall < 0) return;
  if (again)
    for (const Body& b : crowd_.bodies())
      if (dist(b.pos, pl.pos) < sim_.thefts.rules.sees) sim_.grudges.bear(sim_.personOf(b.agent), pl.person, Grudges::Theft, sim_.day(), 9);
  const belongings::Inside in = belongings::lookInto(sim_, {stall})[0];
  for (const belongings::Thing& t : in.things) {
    std::string msg;
    if (!t.there || !sim_.playerTake(stall, t, &msg)) continue;
    const Thefts::Seen seen = sim_.thefts.byPlayer(sim_, crowd_, stall, t, pl.taken.back().ware);
    toast(msg + (seen.witnesses ? "" : " Nobody saw you."), 0);
    break;
  }
  float best = sim_.thefts.rules.sees;  // look round at whoever has seen it
  for (const Body& b : crowd_.bodies()) {
    const bool comes = std::any_of(sim_.thefts.attacks.begin(), sim_.thefts.attacks.end(), [&](const Thefts::Attack& a) { return a.who == b.agent; });
    if ((!comes && !sim_.thefts.crying(b.agent, sim_.minute())) || b.building >= 0 || dist(b.pos, pl.pos) >= best) continue;
    best = dist(b.pos, pl.pos), pl.yaw = std::atan2(b.pos.y - pl.pos.y, b.pos.x - pl.pos.x), pl.pitch = -0.08f;
  }
  for (int i = 0; !opt_.shot.empty() && again && i < 40; ++i) combat_.update(sim_, crowd_, {}, 1.f / 30.f);  // time to draw
  updateCamera();
}

// A thin frame round what is pointed at.
void App::drawItemFrame() {
  if (!aimed_) return;
  const Vector3* c = item_.corner;
  for (int k = 0; k < 8; ++k)
    for (int bit : {1, 2, 4})
      if (!(k & bit)) DrawLine3D(c[k], c[k | bit], Color{255, 226, 150, 255});
}

void App::drawItemCard(ScreenSize screen) {
  if (!aimed_ && gap_ < 0) return;
  struct Line { std::string text; int size; Color color; };
  std::vector<Line> lines;
  const Player& pl = sim_.player;
  if (aimed_ && !item_.thing.there) {
    lines.push_back({"Candle holder", 20, ui::th.accent});
    lines.push_back({"The candle has burnt down", 16, ui::th.text});
    if (gap_ < 0) lines.push_back({sim_.playerHasCandle() ? "[P] Put in a candle of yours" : "You have no candle to put in", 16, sim_.playerHasCandle() ? ui::th.accent2 : ui::th.dim});
  } else if (aimed_) {
    using belongings::Thing;
    const Thing& t = item_.thing;
    const Building& b = sim_.world.buildings[(size_t)item_.building];
    const belongings::Owner o = belongings::ownerOf(sim_, item_.building, t);
    const bool mine = belongings::mayTake(sim_, pl.person, item_.building, t);
    const float c = belongings::condition(sim_, t);
    lines.push_back({belongings::nameOf(sim_, t), 20, ui::th.accent});
    const bool candles = t.res >= 0 && t.res == sim_.econ.candles;
    const float each = 1.f / (float)Candles::bundle(sim_);
    Ware w{t.res, t.kind == Thing::Candle ? c * each : t.kind == Thing::Owned || t.kind == Thing::Spare ? c : 1.f};
    if (t.kind == Thing::Coin) w.qty = std::max(0.f, sim_.agents[(size_t)t.owner].coin);
    std::string facts = kilos(belongings::weight(sim_, w, t.kind));
    if (t.kind == Thing::Coin) facts = util::fmt("%.0f coins  ·  ", w.qty) + facts;
    else if (t.res >= 0) facts = "Worth " + coins(belongings::worth(sim_, b.settlement, w)) + "  ·  " + facts + "  ·  " + (t.kind == Thing::Candle ? stateOf(sim_, t, c) : candles && c < 0.99f ? "begun" : candles ? "new" : t.kind == Thing::Owned ? stateOf(sim_, t, c) : sim_.econ.def(t.res).food || sim_.econ.def(t.res).larder > 0.f ? "fresh" : "new");
    lines.push_back({facts, 16, ui::th.text});
    if (t.kind == Thing::Candle) {
      const Candles::Stick* now = sim_.candles.stick(item_.building, t.unit);
      const float h = c * sim_.econ.def(t.res).burnHours;
      lines.push_back({(now && now->burning ? "Burning, for another " : "Not lit; enough for ") + (h < 0.95f ? util::fmt("%.0f minutes", std::max(1.f, h * 60.f)) : util::fmt("%.0f %s", h, h < 1.5f ? "hour" : "hours")), 16, ui::th.text});
    } else if (candles && (t.kind == Thing::Owned || t.kind == Thing::Spare)) {
      const int n = (int)std::lround(c / each);
      lines.push_back({util::fmt("%d %s left of the bundle", n, n == 1 ? "candle" : "candles"), 16, ui::th.text});
    }
    if (t.res >= 0 && t.res == sim_.econ.maps) lines.push_back({"Whoever carries one walks faster out in the country", 16, ui::th.text});
    if (t.res >= 0 && t.res == sim_.econ.trinkets) lines.push_back({"Said to bring luck: blows do less harm", 16, ui::th.text});
    std::string whose = t.table >= 0 ? "On sale at the table of " + sim_.agents[(size_t)t.table].name : t.kind == Thing::OnSale ? "On sale at " + o.name : t.kind == Thing::Store ? (o.kind == belongings::Owner::Person ? "Made to sell by " + o.name : "Stock of " + o.name) : "Belongs to " + o.name;
    if (mine) whose = "Yours to take";
    if (o.kind != belongings::Owner::Nobody || mine) lines.push_back({whose, 15, ui::th.dim});
    std::string keys;
    if (t.kind == Thing::Paper || t.kind == Thing::Book) keys = "[C] Read";
    const bool sold = t.kind == Thing::OnSale || (t.kind == Thing::Store && !mine && sim_.sellerOf(item_.building, t) >= 0);
    if (sold) keys = util::fmt("[B] Buy for %.0f", sim_.priceOf(b.settlement, t.res));
    if (!keys.empty()) lines.push_back({keys, 16, ui::th.accent2});
    if (t.kind != Thing::Book) lines.push_back({mine ? "[G] Take" : "[G] Steal", 16, mine ? ui::th.accent2 : ui::th.bad});
  }
  if (gap_ >= 0) {
    const belongings::Taken& back = pl.taken[(size_t)gap_];
    lines.push_back({"[P] Put back: " + (back.thing.kind == belongings::Thing::Paper ? back.name : plainName(back.name)), 16, ui::th.accent2});
  }
  float w = 0, h = 16;
  for (const Line& l : lines) w = std::max(w, ui::textW(l.text.c_str(), l.size)), h += (float)l.size + 6;
  Rectangle r{screen.w * 0.5f + 28, screen.h * 0.5f + 18, w + 28, h};
  r.x = std::min(r.x, screen.w - r.width - 8);
  DrawRectangleRounded(r, 0.12f, 6, {18, 22, 32, 225});
  float y = r.y + 9;
  for (const Line& l : lines) ui::label(l.text.c_str(), r.x + 14, y, l.size, l.color), y += (float)l.size + 6;
}

// What the player carries.
void App::drawPackPanel(ScreenSize screen) {
  const Player& pl = sim_.player;
  struct Row { std::string name, count, weight, worth, state; bool stolen; };
  std::vector<Row> rows;
  for (int r = 0; r < (int)pl.goods.size() && r < sim_.econ.count(); ++r)
    if (const int n = pl.goods[(size_t)r]; n > 0)
      rows.push_back({sim_.econ.def(r).name, util::fmt("%d", n), kilos(sim_.econ.def(r).weight * (float)n), util::fmt("%.0f", sim_.priceOf(pl.settlement, r) * (float)n), "bought", false});
  if (pl.candles > 0) rows.push_back({"Single candles", util::fmt("%d", pl.candles), kilos(sim_.econ.def(sim_.econ.candles).weight * (float)pl.candles / (float)Candles::bundle(sim_)), "", "[P] at an empty holder", false});
  if (pl.meals > 0) rows.push_back({"Meals", util::fmt("%d", pl.meals), kilos(0.6f * (float)pl.meals), "", "[R] to eat", false});
  for (const belongings::Taken& t : pl.taken) {
    const float v = t.thing.kind == belongings::Thing::Coin ? t.ware.qty : belongings::worth(sim_, pl.settlement, t.ware);
    std::string state = t.thing.kind == belongings::Thing::Owned ? stateOf(sim_, t.thing, t.ware.qty) : "";
    if (t.stolen) state += std::string(state.empty() ? "" : ", ") + "stolen from " + (t.thing.table >= 0 && t.thing.owner >= 0 ? sim_.agents[(size_t)t.thing.owner].name : homeName(sim_, t.building));
    rows.push_back({t.name, "1", kilos(belongings::weight(sim_, t.ware, t.thing.kind)), v < 0.5f ? "" : util::fmt("%.0f", v), state, t.stolen});
  }
  ui::dim({0, 0, screen.w, screen.h}, 0.35f);
  const float w = std::min(980.f, screen.w - 40), h = std::min(600.f, screen.h - 40);
  const Rectangle p{(screen.w - w) * 0.5f, (screen.h - h) * 0.5f, w, h};
  ui::panelTitle(p, "What you carry");
  float x = p.x + 20, y = p.y + 54;
  const float load = sim_.playerLoad(), most = sim_.playerStrength();
  ui::bar({x, y, w - 40, 20}, std::min(1.f, load / most), load > most * 0.85f ? ui::th.warn : ui::th.good, "load", util::fmt("%.1f of %.0f kg", load, most).c_str());
  y += 34;
  const float at[5] = {x, x + 290, x + 350, x + 440, x + 510};
  const char* head[5] = {"Item", "", "Weight", "Worth", "Condition"};
  for (int k = 0; k < 5; ++k) ui::label(head[k], at[k], y, 15, ui::th.dim);
  y += 24;
  const size_t fit = (size_t)std::max(1.f, (p.y + h - 60 - y) / 24.f);
  for (size_t i = 0; i < rows.size() && i < fit; ++i, y += 24) {
    const Row& r = rows[i];
    if (i + 1 == fit && rows.size() > fit) {
      ui::labelf(x, y, 16, ui::th.dim, "and %d more", (int)(rows.size() - i));
      break;
    }
    const std::string* cell[5] = {&r.name, &r.count, &r.weight, &r.worth, &r.state};
    for (int k = 0; k < 5; ++k) ui::label(cell[k]->c_str(), at[k], y, 16, k == 4 && r.stolen ? ui::th.bad : ui::th.text);
  }
  if (rows.empty()) ui::label("Nothing but your clothes. Point at a thing on a shelf, a stall or in a chest to see what it is.", x, y, 16, ui::th.dim);
  if (ui::button({p.x + p.width - 132, p.y + p.height - 44, 112, 32}, "Close  [I]")) closeModal();
}
