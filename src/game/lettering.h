#pragma once
// Painted capitals for signposts and notice boards, drawn stroke by stroke in code. Small letters come out as capitals.
#include <string>

#include "raylib.h"

namespace lettering {

float width(const std::string& text, float height);  // of a line of capitals this high, in the same unit
void paint(Image& im, const std::string& text, float x, float y, float height, Color c);  // (x, y): the upper left corner, pixels
// Boards of the colour of the wood of the buildings, with a dark edge.
void plank(Image& im, int x, int y, int w, int h, Color c, unsigned seed);

}  // namespace lettering
