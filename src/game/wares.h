#pragma once
// What goods look like, on a shelf and in the hand: a few boxes, rods and balls for each. About 40 shapes serve all of
// them, similar goods sharing one in another colour.
//
// To give a new resource its look: add a line to kLooks in wares.cpp. Without one it is a small wooden box.
#include <string>
#include <vector>

#include "raylib.h"

// Paints, numbered as the slots of the figures' palette that nobody's clothes change (figure.cpp).
enum Dye : unsigned char {
  D_wood = 8, D_steel, D_dark, D_paper, D_straw, D_glow, D_red, D_blue,
  D_green, D_crust, D_meat, D_copper, D_clay, D_cream, D_purple, D_stone, D_gold, D_leather, D_coal, D_ochre, D_END
};
Vector3 dyeColor(int dye);  // 0 .. 1

// In metres, with the foot of the thing at the origin: x to its right, y up, z towards whoever looks at it.
struct WarePart {
  enum Kind : unsigned char { Box, Rod, Ball } kind = Box;
  Vector3 a{}, b{};         // Box: the middle and half the size; Rod: its ends; Ball: the middle and the radii
  float r0 = 0, r1 = 0;     // Rod: the radius at each end
  unsigned char dye = D_wood, sides = 6;
};
// About as big as a hand's breadth or two, to fit side by side on a shelf; pictures lie flat against z = 0.
// "coins", "coins 1" .. "coins 3" are heaps of money, "roll" a sealed document.
std::vector<WarePart> warePartsOf(const std::string& resource);

// How somebody carries a load of it.
enum class Load : unsigned char { Thing, Sack, Barrel };
Load loadOf(const std::string& resource);
