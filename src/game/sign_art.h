#pragma once
// The pictures on the signs over the doors (world/signs.h), painted in code.
#include "raylib.h"

// Paints one sign, `size` pixels square, with its upper left corner at (ox, oy).
void paintSign(Image& im, int ox, int oy, int size, int sign);
