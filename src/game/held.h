#pragma once
// What somebody has in their hands instead of the tool of their trade: goods they fetch, a debtor's belongings, a tray of
// ale, a mug, a flask. It is always worked out from the simulation and never kept by the renderer, so what one sees in a hand is
// something that somebody really has.
//
// What goods look like is in wares.cpp. Something that is held in a way of its own, like a mug, needs a model in
// kToolNames / buildTool (figure.cpp) and a line in kModels (held.cpp).
#include <cstdint>

class Sim;
struct Agent;
struct Body;

struct Held {
  int res = -1;       // Economy resource, -1 when it is of no one kind
  int model = -1;     // FigureRenderer::toolIndex; -1 = nothing
  uint8_t carry = 0;  // FigureMotion::carry
  bool busy = false;  // their hands are taken up even if there is nothing in them: the tool of the trade stays at home
  bool sips = false;  // drinks from it
};

Held heldBy(const Sim& sim, const Agent& a, const Body& body);
