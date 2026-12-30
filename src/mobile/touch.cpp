// Fingers in place of keyboard and mouse. While one walks about there are a stick on the left, buttons on the right, and
// everywhere else a finger turns the view. In menus a finger is a mouse, except that the button of the mouse goes down
// only once it is clear whether the finger taps, drags sideways (a slider) or up and down (the list scrolls).
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <fstream>
#include <sstream>
#include <vector>

#include "game/ui.h"
#include "mobile/mobile.h"

namespace mobile {
namespace {

struct Finger { int id; Vector2 at; };  // in interface units

enum class Role : uint8_t { Dead, Stick, Look, Button, Strike, Guard, Key, Mouse };
struct Held {
  int id = 0;
  Role role = Role::Dead;
  int key = 0;
  Vector2 from{}, at{};
  float age = 0;
  bool fired = false;     // Strike, Mouse: the button of the mouse has gone down
  bool scrolls = false;
  bool seen = false;
};
std::vector<Held> held_;

struct Button { int key; const char* name; float right, bottom, r; bool armed, unarmed; Role role; };
constexpr int kPeople = 1000;  // no key of raylib's
constexpr float kPad = 8.f;
// From the lower right corner of the screen; for a drawn weapon there are others.
const Button kButtons[] = {
    {KEY_E, "Use", 92, 100, 56, false, true, Role::Button},
    {KEY_SPACE, "Jump", 208, 66, 38, false, true, Role::Button},
    {KEY_Q, "Weapon", 70, 222, 38, false, true, Role::Button},
    {0, "Strike", 104, 116, 66, true, false, Role::Strike},
    {0, "Block", 250, 84, 52, true, false, Role::Guard},
    {KEY_E, "Use", 222, 200, 36, true, false, Role::Button},
    {KEY_SPACE, "Jump", 66, 252, 36, true, false, Role::Button},
    {KEY_X, "Change", 148, 262, 34, true, false, Role::Button},
    {KEY_Q, "Put away", 356, 60, 38, true, false, Role::Button},
};
struct Tab { int key; const char* name; };
const Tab kTabs[] = {{KEY_ESCAPE, "Menu"}, {KEY_M, "Map"}, {KEY_I, "Pack"}, {KEY_R, "Eat"}, {KEY_V, "View"}, {kPeople, "Who"}};
constexpr float kTabW = 62, kTabH = 42, kTabY = 72, kStickR = 74;

struct Hint { Rectangle r; int key; };
std::vector<Hint> hints_, hintsNew_;
int noHints_ = 0;

std::array<bool, 512> down_{}, pressed_{};
bool mouse_[2]{}, mousePressed_[2]{}, mouseReleased_[2]{};
bool tapUp_ = false;           // the mouse button of a tap goes up again in the next frame
bool strikeUp_ = false;
Vector2 pointer_{-1000, -1000}, look_{}, push_{}, stick_{};
float wheel_ = 0;
std::vector<Vector2> taps_;
bool people_ = false, armed_ = false;
Mode mode_ = Mode::Menu;

Vector2 minus(Vector2 a, Vector2 b) { return {a.x - b.x, a.y - b.y}; }
float len(Vector2 v) { return std::hypot(v.x, v.y); }

Vector2 centre(const Button& b) { return {(float)GetScreenWidth() - b.right, (float)GetScreenHeight() - b.bottom}; }
Rectangle tabAt(int i) {
  const float n = (float)(sizeof(kTabs) / sizeof(kTabs[0]));
  return {(float)GetScreenWidth() - 16 - (n - (float)i) * (kTabW + 6) + 6, kTabY, kTabW, kTabH};
}
Vector2 stickRest() { return {150, (float)GetScreenHeight() - 140}; }
Rectangle closeAt() { return {(float)GetScreenWidth() - 74, 14, 58, 58}; }

#ifdef __ANDROID__
std::vector<Finger> fingers() {
  std::vector<Finger> out;
  const float k = (float)GetScreenHeight() / (float)std::max(1, ::GetScreenHeight());
  for (int i = 0; i < std::min(GetTouchPointCount(), 8); ++i) {
    const Vector2 p = GetTouchPosition(i);
    out.push_back({GetTouchPointId(i), {p.x * k, p.y * k}});
  }
  return out;
}
#else
// On the desktop, for trying it out: the mouse is a finger, and TEST_GOALS_FINGERS names a file with more of them, a line
// each: finger, from second, to second, from x y, to x y in interface units (less than zero: from the right or the bottom).
std::vector<Finger> fingers() {
  struct Move { int id; float t0, t1; Vector2 a, b; };
  static const std::vector<Move> moves = [] {
    std::vector<Move> m;
    if (const char* name = std::getenv("TEST_GOALS_FINGERS")) {
      std::ifstream f(name);
      for (std::string line; std::getline(f, line);) {
        std::istringstream s(line);
        Move v{};
        if (s >> v.id >> v.t0 >> v.t1 >> v.a.x >> v.a.y >> v.b.x >> v.b.y) m.push_back(v);
      }
    }
    return m;
  }();
  std::vector<Finger> out;
  static double begun = -1;
  if (mode_ == Mode::Play && begun < 0) begun = GetTime(), std::fprintf(stderr, "[fingers] go\n");  // the clock of the file starts with the game
  const float t = begun < 0 ? -1.f : (float)(GetTime() - begun);
  const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
  for (const Move& m : moves) {
    if (t < m.t0 || t > m.t1) continue;
    const float k = (t - m.t0) / std::max(0.01f, m.t1 - m.t0);
    auto in = [&](Vector2 v) { return Vector2{v.x < 0 ? W + v.x : v.x, v.y < 0 ? H + v.y : v.y}; };
    const Vector2 a = in(m.a), b = in(m.b);
    out.push_back({m.id, {a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k}});
  }
  const float k = H / (float)std::max(1, ::GetScreenHeight());
  if (::IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
    const Vector2 p = ::GetMousePosition();
    out.push_back({-1, {p.x * k, p.y * k}});
  }
  return out;
}
#endif

void press(int key) {
  if (key == kPeople) people_ = !people_;
  else if (key > 0 && key < (int)pressed_.size()) pressed_[(size_t)key] = down_[(size_t)key] = true;
}

int hintAt(Vector2 p) {
  for (size_t i = hints_.size(); i-- > 0;)
    if (CheckCollisionPointRec(p, hints_[i].r)) return hints_[i].key;
  return 0;
}

void land(Held& h) {  // a finger has just touched the screen
  const Vector2 p = h.at;
  if (mode_ == Mode::Menu) {
    if (const int key = hintAt(p)) {
      h.role = Role::Key, press(key);
      return;
    }
    h.role = Role::Mouse, pointer_ = p;
    return;
  }
  const Button* best = nullptr;
  float gap = kPad;
  for (const Button& b : kButtons) {
    if (armed_ ? !b.armed : !b.unarmed) continue;
    const float d = len(minus(p, centre(b))) - b.r;
    if (d < gap) gap = d, best = &b;
  }
  if (best) {
    h.role = best->role, h.key = best->key;
    if (h.role == Role::Button) press(h.key);
    return;
  }
  for (int i = 0; i < (int)(sizeof(kTabs) / sizeof(kTabs[0])); ++i) {
    const Rectangle r = tabAt(i);
    if (!CheckCollisionPointRec(p, {r.x - 3, r.y - 4, r.width + 6, r.height + 10})) continue;
    h.role = Role::Key, press(kTabs[i].key);
    return;
  }
  if (const int key = hintAt(p)) {
    h.role = Role::Key, press(key);
    return;
  }
  taps_.push_back(p);
  const bool walking = std::any_of(held_.begin(), held_.end(), [](const Held& o) { return o.role == Role::Stick; });
  h.role = !walking && p.x < (float)GetScreenWidth() * 0.4f && p.y > (float)GetScreenHeight() * 0.3f ? Role::Stick : Role::Look;
}

void mouseDown(int b) { mouse_[b] = mousePressed_[b] = true; }
void mouseUp(int b) {
  if (mouse_[b]) mouse_[b] = false, mouseReleased_[b] = true;
}

void drag(Held& h, Vector2 to, float dt) {
  const Vector2 d = minus(to, h.at), all = minus(to, h.from);
  h.at = to, h.age += dt;
  const float turn = 1080.f / (float)GetScreenHeight() * 0.95f;  // as far as a mouse would have to go
  switch (h.role) {
    case Role::Stick: {
      const float l = len(all);
      if (l > kStickR) {  // the stick follows a finger that goes too far
        h.from.x = to.x - all.x / l * kStickR, h.from.y = to.y - all.y / l * kStickR;
      }
      const float k = std::clamp((l / kStickR - 0.12f) / 0.88f, 0.f, 1.f);
      stick_ = l > 0.01f ? Vector2{all.x / l * k, -all.y / l * k} : Vector2{0, 0};
      break;
    }
    case Role::Look:
      look_.x += d.x * turn, look_.y += d.y * turn;
      break;
    case Role::Strike:
      push_.x += d.x * 3, push_.y += d.y * 3;
      if (!h.fired && (len(all) > 14 || h.age > 0.13f)) h.fired = true, mouseDown(0);
      break;
    case Role::Guard:
      push_.x += d.x * 3, push_.y += d.y * 3;
      if (!h.fired) h.fired = true, mouseDown(1);
      break;
    case Role::Mouse:
      if (!h.fired && !h.scrolls) {
        if (len(all) > 9) {
          if (std::fabs(all.y) > std::fabs(all.x)) h.scrolls = true;
          else h.fired = true, pointer_ = h.from, mouseDown(0);
        } else if (h.age > 0.25f) {
          h.fired = true, mouseDown(0);
        }
        break;
      }
      if (h.scrolls) wheel_ += d.y / 42.f;  // see App::drawEditor
      else pointer_ = to;
      break;
    default: break;
  }
}

void lift(Held& h) {
  if (h.role == Role::Stick) stick_ = {0, 0};
  if (h.role == Role::Button && h.key < (int)down_.size()) down_[(size_t)h.key] = false;
  if (h.role == Role::Key && h.key < (int)down_.size()) down_[(size_t)h.key] = false;
  if (h.role == Role::Guard) mouseUp(1);
  if (h.role == Role::Strike) {
    if (h.fired) mouseUp(0);
    else mouseDown(0), strikeUp_ = true;
  }
  if (h.role == Role::Mouse && !h.scrolls) {
    if (h.fired) mouseUp(0);
    else pointer_ = h.from, mouseDown(0), tapUp_ = true;  // a tap
  }
}

void round(Vector2 c, float r, const char* name, bool on, Color fill = {24, 27, 36, 120}) {
  if (on) fill = {236, 178, 86, 150};
  DrawCircleV(c, r, fill);
  DrawRing(c, r - 2, r, 0, 360, 36, {232, 234, 240, 130});
  const float size = std::min(17.f, r * 0.5f);
  ui::labelIn(name, {c.x - r, c.y - r, 2 * r, 2 * r}, size, {240, 240, 244, 235}, 1);
}

}  // namespace

void touchFrame(Mode mode, bool armed) {
  const float dt = std::min(::GetFrameTime(), 0.1f);
  pressed_.fill(false);
  mousePressed_[0] = mousePressed_[1] = mouseReleased_[0] = mouseReleased_[1] = false;
  look_ = push_ = {0, 0}, wheel_ = 0;
  taps_.clear();
  if (tapUp_ || strikeUp_) tapUp_ = strikeUp_ = false, mouseUp(0);
  hints_.swap(hintsNew_), hintsNew_.clear();
  if (mode != mode_ || armed != armed_) {  // the fingers on the screen were meant for something else
    const bool other = mode != mode_;
    for (Held& h : held_)
      if (other || (h.role != Role::Stick && h.role != Role::Look)) h.role = Role::Dead;
    if (other) stick_ = {0, 0};
    down_.fill(false);
    mouse_[0] = mouse_[1] = false;
    if (mode == Mode::Menu) pointer_ = {-1000, -1000};
    mode_ = mode, armed_ = armed;
  }
  for (Held& h : held_) h.seen = false;
  for (const Finger& f : fingers()) {
    auto it = std::find_if(held_.begin(), held_.end(), [&](const Held& h) { return h.id == f.id; });
    if (it != held_.end()) {
      it->seen = true, drag(*it, f.at, dt);
      continue;
    }
    Held h;
    h.id = f.id, h.from = h.at = f.at, h.seen = true;
    land(h);
    held_.push_back(h);
  }
  for (Held& h : held_)
    if (!h.seen) lift(h);
  held_.erase(std::remove_if(held_.begin(), held_.end(), [](const Held& h) { return !h.seen; }), held_.end());
}

void drawControls(Mode mode, bool canClose) {
  const NoHints plain;
  if (mode == Mode::Menu) {
    if (!canClose) return;
    const Rectangle r = closeAt();
    const Vector2 c{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
    round(c, 27, "", false, {24, 27, 36, 230});
    DrawLineEx({c.x - 9, c.y - 9}, {c.x + 9, c.y + 9}, 3, WHITE);
    DrawLineEx({c.x + 9, c.y - 9}, {c.x - 9, c.y + 9}, 3, WHITE);
    hintsNew_.push_back({{r.x - 8, r.y - 14, r.width + 24, r.height + 18}, KEY_ESCAPE});
    return;
  }
  const Held* walk = nullptr;
  for (const Held& h : held_)
    if (h.role == Role::Stick) walk = &h;
  const Vector2 c = walk ? walk->from : stickRest();
  DrawCircleV(c, kStickR, {24, 27, 36, 70});
  DrawRing(c, kStickR - 2, kStickR, 0, 360, 48, {232, 234, 240, running() ? (unsigned char)220 : (unsigned char)100});
  DrawCircleV({c.x + stick_.x * kStickR, c.y - stick_.y * kStickR}, 30, {232, 234, 240, 110});
  for (const Button& b : kButtons) {
    if (armed_ ? !b.armed : !b.unarmed) continue;
    const bool on = std::any_of(held_.begin(), held_.end(), [&](const Held& h) { return h.role == b.role && h.key == b.key; });
    round(centre(b), b.r, b.name, on);
  }
  for (int i = 0; i < (int)(sizeof(kTabs) / sizeof(kTabs[0])); ++i) {
    const Rectangle r = tabAt(i);
    DrawRectangleRounded(r, 0.3f, 6, kTabs[i].key == kPeople && people_ ? Color{236, 178, 86, 150} : Color{24, 27, 36, 150});
    DrawRectangleRoundedLinesEx(r, 0.3f, 6, 1.f, {232, 234, 240, 90});
    ui::labelIn(kTabs[i].name, r, 17, {240, 240, 244, 235}, 1);
  }
}

Vector2 stick() { return stick_; }
bool running() { return len(stick_) > 0.97f; }
Vector2 push() { return push_.x != 0 || push_.y != 0 || mouse_[0] || mouse_[1] ? push_ : look_; }
bool showPeople() { return people_; }
bool tapped(Rectangle r) {
  return std::any_of(taps_.begin(), taps_.end(), [&](Vector2 p) { return CheckCollisionPointRec(p, {r.x - 2, r.y - 10, r.width + 4, r.height + 20}); });
}

NoHints::NoHints() { ++noHints_; }
NoHints::~NoHints() { --noHints_; }

void hint(const char* text, float x, float y, float size) {
  if (noHints_) return;
  const char* tree = std::strstr(text, "T family tree");
  if (!tree && !std::strchr(text, '[')) return;
  struct Found { size_t at; int key; };
  std::vector<Found> found;
  for (const char* p = text; (p = std::strchr(p, '[')); ++p)
    if (p[1] && p[2] == ']' && std::isupper((unsigned char)p[1])) found.push_back({(size_t)(p - text), KEY_A + (p[1] - 'A')});
  if (tree) found.push_back({(size_t)(tree - text), KEY_T});
  const std::string all = text;
  for (size_t i = 0; i < found.size(); ++i) {
    const size_t end = i + 1 < found.size() ? found[i + 1].at : all.size();
    const float from = ui::textW(all.substr(0, found[i].at).c_str(), size), to = ui::textW(all.substr(0, end).c_str(), size);
    const float tall = std::max(size + 10.f, 26.f);
    hintsNew_.push_back({{x + from - 12, y + size * 0.5f - tall * 0.5f, to - from + 24, tall}, found[i].key});
  }
}

bool IsKeyPressed(int key) {
  if (key == KEY_ESCAPE && ::IsKeyPressed(KEY_BACK)) return true;  // the back button of the phone
  return (key > 0 && key < (int)pressed_.size() && pressed_[(size_t)key]) || ::IsKeyPressed(key);
}
bool IsKeyDown(int key) { return (key > 0 && key < (int)down_.size() && down_[(size_t)key]) || ::IsKeyDown(key); }
bool IsMouseButtonPressed(int b) { return b >= 0 && b < 2 && mousePressed_[b]; }
bool IsMouseButtonReleased(int b) { return b >= 0 && b < 2 && mouseReleased_[b]; }
bool IsMouseButtonDown(int b) { return b >= 0 && b < 2 && mouse_[b]; }
Vector2 GetMousePosition() { return mode_ == Mode::Play ? Vector2{(float)GetScreenWidth() * 0.5f, (float)GetScreenHeight() * 0.5f} : pointer_; }
int GetMouseX() { return (int)GetMousePosition().x; }
Vector2 GetMouseDelta() { return look_; }
float GetMouseWheelMove() { return wheel_; }
void SetMousePosition(int, int) {}
void EnableCursor() {}
void DisableCursor() {}

}  // namespace mobile
