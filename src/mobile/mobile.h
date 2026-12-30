#pragma once
// What the game asks of the phone build directly; only behind TEST_GOALS_MOBILE.
#include <string>

#include "raylib.h"

struct RenderTuning;

namespace mobile {

// ---- screen.cpp
void layout(float unitsHigh);  // how tall the interface is: fewer units make everything larger
void beginScene();             // from here on GetRenderWidth() and its like are those of the scene
void endScene();
void sceneSize(int* w, int* h);  // follows the speed of the phone
void measure(float dt);          // once per frame
int trianglesDrawn();            // in the last frame
bool awake();                    // false while the game is in the background, for the sound

enum class Detail { Low, Medium, High };
Detail detail();
void setDetail(Detail d);
extern bool showSpeed;           // the frame rate, on the screen
void tune(RenderTuning& t);  // how far things are drawn at that detail

// ---- assets.cpp
void startLog();             // on Android, what goes to stderr is kept in a file, for the report after a crash
std::string unpackAssets();  // the folder they are in; on Android they come out of the APK first

// ---- touch.cpp
enum class Mode { Menu, Play };          // Menu: a finger is a mouse. Play: stick, buttons and looking around
void touchFrame(Mode mode, bool armed);  // once per frame, before anything asks for keys
void drawControls(Mode mode, bool canClose);
Vector2 stick();     // x to the right, y ahead, up to 1 long
bool running();      // the stick is pushed all the way
Vector2 push();      // which way the fighter is told to strike or guard
bool tapped(Rectangle r);  // in Play, on something that is no button of ours
bool showPeople();   // the card about whoever is near is asked for
// Text with a key in brackets, such as "[E]  Talk to Wren", can be touched instead of pressing it.
void hint(const char* text, float x, float y, float size);
struct NoHints {     // while one of these lives, text is only text
  NoHints();
  ~NoHints();
};

}  // namespace mobile
