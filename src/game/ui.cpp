#include "game/ui.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

#ifdef TEST_GOALS_MOBILE
#include "mobile/mobile.h"
#define PLAIN_TEXT const mobile::NoHints plainText
#else
#define PLAIN_TEXT (void)0
#endif

namespace ui {

Theme th;
Font font;

namespace {
std::string gActive;      // widget currently being dragged / edited
std::string gFocus;       // text field currently being edited
double gBlink = 0;
float gSpacing = 1.0f;

std::string widgetId(const char* kind, const char* label, Rectangle r) {
  return std::string(kind) + ":" + (label ? label : "") + "@" + std::to_string((int)r.x) + "," + std::to_string((int)r.y);
}

void drawText(const char* text, float x, float y, float size, Color c) {
  DrawTextEx(font, text, {x, y}, size * 1.02f, gSpacing, c);
}

Color blend(Color a, Color b, float t) {
  auto m = [&](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
  return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

void fillRound(Rectangle r, float roundness, Color c) {
  DrawRectangleRounded({r.x, r.y, r.width, r.height}, roundness, 6, c);
}
}  // namespace

void init() {
  font = GetFontDefault();
}

void resetFrame() {
  gBlink += GetFrameTime();
  if (gActive.empty()) return;
  if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) gActive.clear();
}

float textW(const char* s, float size) { return MeasureTextEx(font, s, size * 1.02f, gSpacing).x; }
float textH(float size) { return size * 1.25f; }

void label(const char* text, float x, float y, float size, Color c) {
  drawText(text, x + 1, y + 1, size, {0, 0, 0, 150});
  drawText(text, x, y, size, c);
#ifdef TEST_GOALS_MOBILE
  mobile::hint(text, x, y, size);
#endif
}

void labelf(float x, float y, float size, Color c, const char* fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  label(buf, x, y, size, c);
}

void labelIn(const char* text, Rectangle r, float size, Color c, int align) {
  float w = textW(text, size);
  float x = r.x;
  if (align == 1) x = r.x + (r.width - w) * 0.5f;
  else if (align == 2) x = r.x + r.width - w;
  float y = r.y + (r.height - size) * 0.5f - 1;
  label(text, x, y, size, c);
}

// Wraps the text into r, draws it if asked to, and returns the height it takes.
static float wrap(const char* text, Rectangle r, float size, Color c, float lineGap, bool draw) {
  PLAIN_TEXT;
  std::string line, word;
  float y = r.y;
  auto flush = [&](bool force) {
    if (line.empty() && !force) return;
    if (draw) label(line.c_str(), r.x, y, size, c);
    y += size * lineGap;
    line.clear();
  };
  const char* p = text;
  while (true) {
    char ch = *p;
    if (ch == '\n' || ch == '\0') {
      if (!word.empty()) {
        if (!line.empty() && textW((line + " " + word).c_str(), size) > r.width) flush(true);
        if (!line.empty()) line += " ";
        line += word;
        word.clear();
      }
      if (ch == '\n') flush(true);
      if (ch == '\0') break;
    } else if (ch == ' ') {
      if (!word.empty()) {
        if (!line.empty() && textW((line + " " + word).c_str(), size) > r.width) flush(true);
        if (!line.empty()) line += " ";
        line += word;
        word.clear();
      } else if (!line.empty()) {
        line += " ";
      }
    } else {
      word += ch;
    }
    ++p;
  }
  if (!line.empty()) flush(true);
  return y - r.y;
}

void wrapText(const char* text, Rectangle r, float size, Color c, float lineGap) { wrap(text, r, size, c, lineGap, true); }

float wrapHeight(const char* text, float width, float size, float lineGap) { return wrap(text, {0, 0, width, 0}, size, BLANK, lineGap, false); }

bool hovered(Rectangle r) {
  Vector2 m = GetMousePosition();
  return CheckCollisionPointRec(m, r);
}

bool button(Rectangle r, const char* text, bool enabled, bool primary) {
  PLAIN_TEXT;
  std::string id = widgetId("btn", text, r);
  bool hov = enabled && hovered(r);
  if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gActive = id;
  bool clicked = false;
  if (enabled && gActive == id && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
    clicked = hov;
    gActive.clear();
  }
  bool down = enabled && gActive == id && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
  Color base = primary ? Color{120, 86, 40, 255} : th.button;
  Color hi = primary ? th.accent : th.buttonHi;
  Color c = !enabled ? Color{30, 33, 42, 255} : (down ? th.buttonDown : (hov ? hi : base));
  fillRound(r, 0.22f, c);
  DrawRectangleRoundedLinesEx({r.x, r.y, r.width, r.height}, 0.22f, 6, 1.0f, enabled ? (primary ? Color{255, 214, 140, 200} : th.border) : Color{44, 48, 58, 255});
  Color tc = !enabled ? th.faint : (primary ? Color{255, 248, 230, 255} : th.text);
  labelIn(text, r, std::min(r.height * 0.5f, 20.f), tc, 1);
  return clicked;
}

bool toggle(Rectangle r, const char* text, bool& value) {
  std::string id = widgetId("tg", text, r);
  Rectangle box{r.x, r.y + (r.height - 22) * 0.5f, 22, 22};
  if (hovered(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gActive = id;
  bool changed = false;
  if (gActive == id && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
    if (hovered(r)) {
      value = !value;
      changed = true;
    }
    gActive.clear();
  }
  fillRound(box, 0.25f, value ? th.accent : th.button);
  DrawRectangleRoundedLinesEx(box, 0.25f, 6, 1.0f, th.border);
  if (value) labelIn("x", box, 18, {30, 22, 10, 255}, 1);
  labelIn(text, {r.x + 30, r.y, r.width - 30, r.height}, 17, th.text, 0);
  return changed;
}

bool sliderF(Rectangle r, const char* text, float& value, float lo, float hi, int decimals, const char* suffix) {
  std::string id = widgetId("sl", text, r);
  float labelH = 22;
  Rectangle track{r.x, r.y + labelH, r.width, r.height - labelH - 4};
  if (hovered(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gActive = id;
  bool changed = false;
  if (gActive == id && !IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gActive.clear();  // let go
  if (gActive == id) {
    float t = std::clamp((GetMouseX() - track.x - 6) / std::max(1.f, track.width - 12), 0.f, 1.f);
    float nv = lo + (hi - lo) * t;
    if (std::fabs(nv - value) > 1e-7f) {
      value = nv;
      changed = true;
    }
  }
  bool hov = hovered(r);
  float t = hi > lo ? std::clamp((value - lo) / (hi - lo), 0.f, 1.f) : 0.f;
  char val[64];
  snprintf(val, sizeof(val), "%.*f%s", decimals, (double)value, suffix ? suffix : "");
  label(text, r.x, r.y + 1, 16, hov || gActive == id ? th.text : th.dim);
  labelIn(val, {r.x, r.y, r.width, labelH}, 16, th.accent, 2);
  fillRound(track, 0.5f, {34, 38, 50, 255});
  Rectangle fill{track.x, track.y, std::max(4.f, track.width * t), track.height};
  fillRound(fill, 0.5f, gActive == id ? th.accent : Color{140, 110, 60, 255});
  float kx = track.x + std::clamp(track.width * t, 6.f, track.width - 6.f);
  DrawCircle((int)kx, (int)(track.y + track.height * 0.5f), 7, hov || gActive == id ? Color{255, 236, 200, 255} : Color{200, 200, 210, 255});
  DrawRectangleLinesEx(r, 1.0f, gActive == id ? Color{90, 80, 60, 160} : Color{0, 0, 0, 0});
  return changed;
}

bool sliderI(Rectangle r, const char* text, int& value, int lo, int hi) {
  float f = (float)value;
  bool ch = sliderF(r, text, f, (float)lo, (float)hi, 0, "");
  int nv = std::clamp((int)std::lround(f), lo, hi);
  if (nv != value) {
    value = nv;
    return true;
  }
  return ch && false;
}

bool textInput(Rectangle r, const char* id, std::string& text, int maxChars, bool numeric, bool* committedOut) {
  bool committed = false;
  std::string wid = widgetId("ti", id, r);
  bool hov = hovered(r);
  if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
    if (hov) gFocus = wid;
    else if (gFocus == wid) gFocus.clear();
  }
  bool active = gFocus == wid;
  if (active) {
    int ch;
    while ((ch = GetCharPressed()) > 0) {
      if ((int)text.size() >= maxChars) break;
      if (numeric && !(ch >= '0' && ch <= '9')) continue;
      text.push_back((char)ch);
    }
    if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) {
      if (!text.empty()) text.pop_back();
    }
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_TAB)) {
      committed = true;
      gFocus.clear();
      active = false;
    }
  }
  fillRound(r, 0.2f, active ? Color{32, 36, 50, 255} : Color{22, 25, 34, 255});
  DrawRectangleRoundedLinesEx(r, 0.2f, 6, 1.0f, active ? th.accent : th.border);
  std::string shown = text;
  if (active && std::fmod(gBlink, 1.0) < 0.5) shown += "|";
  labelIn(shown.c_str(), {r.x + 8, r.y, r.width - 16, r.height}, 18, th.text, 0);
  if (committed && committedOut) *committedOut = true;
  (void)committedOut;
  return active;
}

void panel(Rectangle r) {
  DrawRectangleRounded({r.x + 2, r.y + 3, r.width, r.height}, 0.035f, 8, {0, 0, 0, 110});
  fillRound(r, 0.035f, th.panel);
  DrawRectangleRoundedLinesEx(r, 0.035f, 8, 1.0f, th.border);
}

void panelTitle(Rectangle r, const char* title) {
  panel(r);
  DrawLineEx({r.x + 14, r.y + 38}, {r.x + r.width - 14, r.y + 38}, 1.0f, th.border);
  label(title, r.x + 16, r.y + 10, 20, th.accent);
}

void bar(Rectangle r, float v01, Color fillc, const char* leftCap, const char* rightCap) {
  v01 = std::clamp(v01, 0.f, 1.f);
  fillRound(r, 0.4f, {34, 38, 50, 255});
  if (v01 > 0.004f) {
    Rectangle f{r.x, r.y, std::max(3.f, r.width * v01), r.height};
    fillRound(f, 0.4f, fillc);
  }
  DrawRectangleRoundedLinesEx(r, 0.4f, 6, 1.0f, {0, 0, 0, 90});
  if (leftCap) labelIn(leftCap, {r.x + 6, r.y, r.width - 12, r.height}, std::min(r.height - 3, 15.f), {255, 255, 255, 235}, 0);
  if (rightCap) labelIn(rightCap, {r.x + 6, r.y, r.width - 12, r.height}, std::min(r.height - 3, 15.f), {255, 255, 255, 235}, 2);
}

void progress(Rectangle r, float v01, Color fillc) {
  fillRound(r, 0.5f, {30, 34, 46, 255});
  v01 = std::clamp(v01, 0.f, 1.f);
  if (v01 > 0.002f) fillRound({r.x, r.y, std::max(6.f, r.width * v01), r.height}, 0.5f, fillc);
  DrawRectangleRoundedLinesEx(r, 0.5f, 6, 1.0f, th.border);
}

void dim(Rectangle r, float alpha) { DrawRectangleRec(r, {0, 0, 0, (unsigned char)(alpha * 255)}); }

void scrollText(const char* text, Rectangle r, float size, Color c) { wrapText(text, r, size, c); }

}  // namespace ui
