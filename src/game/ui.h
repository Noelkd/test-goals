#pragma once
// Tiny immediate-mode UI helpers drawn with raylib (panels, buttons, sliders, text fields).
#include <string>

#include "raylib.h"

namespace ui {

struct Theme {
  Color bg{16, 18, 24, 245};
  Color panel{24, 27, 36, 246};
  Color panelHi{34, 38, 52, 255};
  Color border{60, 68, 88, 255};
  Color text{232, 234, 240, 255};
  Color dim{146, 154, 172, 255};
  Color faint{96, 104, 122, 255};
  Color accent{236, 178, 86, 255};
  Color accent2{94, 164, 214, 255};
  Color good{110, 190, 120, 255};
  Color warn{230, 170, 80, 255};
  Color bad{214, 95, 85, 255};
  Color button{44, 50, 66, 255};
  Color buttonHi{60, 70, 92, 255};
  Color buttonDown{82, 96, 128, 255};
  Color overlay{0, 0, 0, 150};
};
extern Theme th;
extern Font font;

void init();
void resetFrame();  // call once per frame before widgets (releases finished drags)

float textW(const char* s, float size);
float textH(float size);
void label(const char* text, float x, float y, float size = 18, Color c = th.text);
void labelf(float x, float y, float size, Color c, const char* fmt, ...);
// align: 0 left, 1 centre, 2 right; vertically centred in r
void labelIn(const char* text, Rectangle r, float size, Color c, int align);
void wrapText(const char* text, Rectangle r, float size, Color c, float lineGap = 1.25f);
float wrapHeight(const char* text, float width, float size, float lineGap = 1.25f);  // of the same text wrapped

// All ui:: widgets below take a real screen-space rectangle (x, y, width, height). The App::draw*
// overlay helpers in app.h take a ScreenSize{W, H} instead.
bool hovered(Rectangle r);
bool button(Rectangle r, const char* label, bool enabled = true, bool primary = false);
bool toggle(Rectangle r, const char* label, bool& value);
bool sliderF(Rectangle r, const char* label, float& value, float lo, float hi, int decimals = 2, const char* suffix = "");
bool sliderI(Rectangle r, const char* label, int& value, int lo, int hi);
bool textInput(Rectangle r, const char* id, std::string& text, int maxChars, bool numeric = false, bool* committed = nullptr);
void panel(Rectangle r);
void panelTitle(Rectangle r, const char* title);
void bar(Rectangle r, float v01, Color fill, const char* leftCap = nullptr, const char* rightCap = nullptr);
void progress(Rectangle r, float v01, Color fill = th.accent);
void dim(Rectangle r, float alpha = 0.5f);
void scrollText(const char* text, Rectangle r, float size, Color c);

}  // namespace ui
