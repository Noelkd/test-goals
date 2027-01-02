#include "game/wares.h"

#include <cmath>
#include <unordered_map>

#include "world/roomlamps.h"
#include "raymath.h"

Vector3 dyeColor(int dye) {
  static const unsigned char k[D_END - D_wood][3] = {{132, 98, 66}, {158, 162, 170}, {62, 46, 36}, {226, 214, 184}, {204, 172, 108}, {255, 214, 120}, {138, 58, 48}, {64, 92, 142},
                                                     {92, 122, 66}, {184, 124, 66}, {176, 74, 66}, {190, 112, 70}, {168, 104, 74}, {238, 226, 196}, {112, 74, 122}, {170, 164, 154}, {222, 178, 70}, {104, 70, 46}, {40, 38, 40}, {186, 148, 70}};
  const unsigned char* c = k[(dye < D_wood || dye >= D_END ? D_wood : dye) - D_wood];
  return {c[0] / 255.f, c[1] / 255.f, c[2] / 255.f};
}

namespace {
enum Shape : unsigned char {
  Crate, Bowl, Crock, Ring, Relief, Loaf, Pie, Cheese, Heap, Greens, Fish, Bird, Joint, Jug, Bottle, Pewter, Candles, Candle, Bars, Folded, Bolt, Skein, Shoes, Clogs, Hat, Belt, Coil,
  Pouch, Book, Scroll, Casket, Beads, Tray, Lock, Picture, Hanging, Clock, Sword, Knife, Bow, Arrows, Lantern, Basket, Pot, Keg, Sack, Logs, Boards,
  Hammer, Lute, Wheel, Helmet, Hide, Stool, Saddle, Bunch, Vial, Coins, Panes
};
struct Look { Shape shape; Dye one, two; Load load = Load::Thing; };

const std::unordered_map<std::string, Look>& looks() {
  constexpr Load S = Load::Sack, B = Load::Barrel;
  static const std::unordered_map<std::string, Look> k = {
      // food and drink
      {"grain", {Sack, D_straw, D_ochre, S}}, {"vegetables", {Greens, D_green, D_ochre}}, {"fish", {Fish, D_steel, D_blue}}, {"meat", {Joint, D_meat, D_cream}},
      {"bread", {Loaf, D_crust, D_cream}}, {"pies", {Pie, D_crust, D_clay}}, {"cheese", {Cheese, D_gold, D_ochre}}, {"butter", {Crock, D_clay, D_gold}}, {"fruit", {Heap, D_red, D_green}},
      {"wild_greens", {Greens, D_green, D_green}}, {"berries", {Heap, D_purple, D_red}}, {"nuts", {Heap, D_leather, D_ochre}}, {"seaweed", {Greens, D_green, D_dark}},
      {"wafers", {Pie, D_cream, D_wood}}, {"poultry", {Bird, D_cream, D_crust}}, {"stockfish", {Fish, D_cream, D_ochre}}, {"hens", {Bird, D_crust, D_red}},
      {"ale", {Jug, D_clay, D_cream, B}}, {"beer", {Jug, D_leather, D_cream, B}}, {"wine", {Jug, D_green, D_red, B}}, {"milk", {Jug, D_cream, D_paper, B}},
      // materials
      {"wood", {Logs, D_wood, D_straw}}, {"offcuts", {Logs, D_straw, D_wood}}, {"planks", {Boards, D_straw, D_wood}}, {"wood_frames", {Boards, D_wood, D_leather}}, {"arrowheads", {Tray, D_wood, D_steel}}, {"bowstrings", {Skein, D_straw, D_cream}}, {"bits", {Tray, D_leather, D_steel}}, {"iron", {Bars, D_steel, D_dark}}, {"copper", {Bars, D_copper, D_copper}},
      {"lead", {Bars, D_stone, D_dark}}, {"tin", {Bars, D_steel, D_steel}}, {"brass", {Bars, D_gold, D_ochre}}, {"silver", {Bars, D_steel, D_paper}}, {"gold", {Bars, D_gold, D_gold}}, {"soap", {Bars, D_cream, D_cream}},
      {"iron_ore", {Heap, D_crust, D_stone, S}}, {"copper_ore", {Heap, D_green, D_stone, S}}, {"tin_ore", {Heap, D_dark, D_stone, S}}, {"lead_ore", {Heap, D_steel, D_dark, S}}, {"silver_ore", {Heap, D_stone, D_steel, S}}, {"slag", {Heap, D_dark, D_stone, S}},
      {"honey", {Crock, D_ochre, D_gold}}, {"fish_oil", {Keg, D_wood, D_gold, B}}, {"linseed_oil", {Keg, D_straw, D_gold, B}}, {"tow", {Bunch, D_straw, D_cream, S}}, {"dye_plants", {Bunch, D_blue, D_red, S}}, {"alum", {Pouch, D_paper, D_steel, S}},
      {"wool_rags", {Sack, D_ochre, D_stone, S}}, {"scrap_leather", {Heap, D_leather, D_dark, S}}, {"scrap_iron", {Heap, D_dark, D_crust, S}}, {"scrap_copper", {Heap, D_copper, D_gold, S}},
      {"wax", {Bars, D_gold, D_gold}}, {"tallow", {Bars, D_paper, D_cream, B}}, {"clay", {Heap, D_clay, D_clay, S}}, {"sand", {Heap, D_straw, D_cream, S}}, {"stone", {Heap, D_stone, D_stone, S}}, {"lime", {Sack, D_cream, D_paper, S}},
      {"coal", {Heap, D_coal, D_coal, S}}, {"bark", {Heap, D_wood, D_leather, S}}, {"tar", {Keg, D_dark, D_coal, B}}, {"ash", {Sack, D_stone, D_cream, S}}, {"soot", {Sack, D_coal, D_dark, S}}, {"oak_galls", {Heap, D_wood, D_ochre, S}}, {"mussels", {Heap, D_dark, D_blue, S}}, {"malt", {Sack, D_ochre, D_straw, S}}, {"flour", {Sack, D_paper, D_cream, S}}, {"salt", {Pouch, D_paper, D_cream, S}}, {"spices", {Pouch, D_red, D_ochre}},
      {"dyestuff", {Pouch, D_blue, D_purple}}, {"feathers", {Sack, D_cream, D_paper, S}}, {"horn", {Heap, D_cream, D_leather, S}}, {"bones", {Heap, D_paper, D_cream, S}}, {"hay", {Bunch, D_straw, D_straw, S}}, {"straw", {Bunch, D_straw, D_ochre, S}}, {"bran", {Sack, D_ochre, D_straw, S}}, {"draff", {Heap, D_ochre, D_crust, S}}, {"osiers", {Bunch, D_ochre, D_green}}, {"hops", {Sack, D_green, D_straw, S}}, {"whey", {Keg, D_wood, D_cream, B}},
      {"wild_flowers", {Bunch, D_green, D_purple}}, {"wool", {Sack, D_cream, D_straw, S}}, {"flax", {Bunch, D_straw, D_ochre, S}}, {"hemp", {Bunch, D_ochre, D_green, S}}, {"silk", {Skein, D_cream, D_gold}},
      {"yarn", {Skein, D_paper, D_red}}, {"linen_yarn", {Skein, D_cream, D_cream}}, {"silk_thread", {Skein, D_gold, D_purple}}, {"wire", {Skein, D_steel, D_steel}},
      {"hides", {Hide, D_leather, D_cream}}, {"skins", {Hide, D_ochre, D_cream}}, {"calfskins", {Hide, D_crust, D_cream}}, {"pelts", {Hide, D_leather, D_dark}}, {"tanned", {Hide, D_leather, D_leather}},
      {"leather", {Bolt, D_leather, D_crust}}, {"white_leather", {Bolt, D_cream, D_paper}}, {"grey_cloth", {Bolt, D_stone, D_ochre}}, {"fulled_cloth", {Bolt, D_stone, D_paper}}, {"cloth", {Bolt, D_cream, D_stone}}, {"dyed_cloth", {Bolt, D_blue, D_red}}, {"linen", {Bolt, D_paper, D_cream}},
      {"felt", {Folded, D_stone, D_dark}}, {"furs", {Folded, D_leather, D_dark}}, {"parchment", {Scroll, D_paper, D_cream}}, {"paper", {Scroll, D_paper, D_paper}}, {"rags", {Sack, D_cream, D_stone, S}}, {"vellum", {Scroll, D_cream, D_red}}, {"gems", {Casket, D_leather, D_purple}},
      {"glass", {Panes, D_steel, D_green}}, {"tiles", {Boards, D_clay, D_clay}}, {"hardware", {Tray, D_wood, D_steel}}, {"buckles", {Tray, D_wood, D_gold}}, {"laces", {Skein, D_red, D_blue}},
      {"wheels", {Wheel, D_wood, D_dark}},
      // clothes
      {"garments", {Folded, D_cream, D_stone}}, {"dyed_garments", {Folded, D_red, D_blue}}, {"linen_garments", {Folded, D_paper, D_green}}, {"fur_garments", {Folded, D_leather, D_cream}}, {"old_clothes", {Folded, D_ochre, D_stone}}, {"cast_offs", {Folded, D_stone, D_dark}}, {"hose", {Folded, D_cream, D_ochre}}, {"dyed_hose", {Folded, D_green, D_blue}}, {"veils", {Folded, D_paper, D_cream}}, {"silk_veils", {Folded, D_purple, D_gold}}, {"gloves", {Folded, D_leather, D_leather}},
      {"embroidery", {Folded, D_cream, D_gold}}, {"bedding", {Folded, D_paper, D_stone}}, {"dyed_bedding", {Folded, D_red, D_blue}}, {"feather_bedding", {Folded, D_cream, D_paper}}, {"sheepskin_bedding", {Folded, D_cream, D_ochre}}, {"straw_bedding", {Folded, D_straw, D_cream}}, {"hats", {Hat, D_leather, D_red}}, {"wool_hats", {Hat, D_stone, D_dark}}, {"dyed_hats", {Hat, D_blue, D_red}}, {"shoes", {Shoes, D_leather, D_dark}}, {"pattens", {Clogs, D_straw, D_leather}},
      {"belts", {Belt, D_leather, D_gold}}, {"purses", {Pouch, D_leather, D_gold}}, {"sheaths", {Knife, D_leather, D_leather}}, {"armour", {Helmet, D_steel, D_gold}}, {"linen_armour", {Folded, D_straw, D_leather}},
      // things of the house
      {"cups", {Bowl, D_wood, D_leather}}, {"clay_cups", {Bowl, D_clay, D_leather}}, {"horn_cups", {Bowl, D_cream, D_ochre}}, {"iron_cups", {Bowl, D_dark, D_coal}},
      {"copper_cups", {Bowl, D_copper, D_leather}}, {"silver_cups", {Bowl, D_steel, D_stone}},
      {"tableware", {Pewter, D_steel, D_steel}}, {"clay_tableware", {Pewter, D_clay, D_clay}}, {"wood_tableware", {Pewter, D_wood, D_straw}}, {"bottles", {Bottle, D_leather, D_dark}}, {"candles", {Candles, D_cream, D_paper}}, {"candle", {Candle, D_cream, D_paper}}, {"lanterns", {Lantern, D_dark, D_glow}},
      {"cauldron", {Pot, D_copper, D_dark}}, {"iron_cauldron", {Pot, D_dark, D_steel}}, {"brass_cauldron", {Pot, D_gold, D_ochre}}, {"clay_cauldron", {Crock, D_clay, D_ochre}}, {"baskets", {Basket, D_straw, D_ochre}}, {"barrels", {Keg, D_wood, D_dark}}, {"sacks", {Folded, D_straw, D_straw}}, {"furniture", {Stool, D_wood, D_straw}},
      {"chests", {Casket, D_wood, D_dark}}, {"tapestry", {Hanging, D_red, D_gold}}, {"linen_tapestry", {Hanging, D_cream, D_blue}}, {"paintings", {Picture, D_gold, D_green}}, {"stone_carvings", {Relief, D_stone, D_paper}}, {"wood_carvings", {Relief, D_wood, D_straw}}, {"clocks", {Clock, D_wood, D_paper}}, {"locks", {Lock, D_steel, D_dark}},
      {"jewellery", {Ring, D_steel, D_red}}, {"gold_jewellery", {Ring, D_gold, D_purple}}, {"copper_jewellery", {Ring, D_copper, D_blue}}, {"brass_jewellery", {Ring, D_ochre, D_green}},
      {"horn_jewellery", {Ring, D_cream, D_leather}}, {"wood_jewellery", {Ring, D_wood, D_straw}}, {"bone_jewellery", {Ring, D_paper, D_stone}}, {"seals", {Tray, D_wood, D_red}}, {"beads", {Beads, D_cream, D_gold}}, {"wood_beads", {Beads, D_wood, D_dark}}, {"bone_beads", {Beads, D_paper, D_dark}}, {"pins", {Tray, D_red, D_steel}}, {"needles", {Tray, D_blue, D_steel}}, {"fish_hooks", {Tray, D_wood, D_steel}}, {"trinkets", {Beads, D_blue, D_gold}},
      {"books", {Book, D_red, D_paper}}, {"paper_books", {Book, D_blue, D_paper}}, {"wood_tablets", {Book, D_wood, D_gold}}, {"maps", {Scroll, D_paper, D_blue}}, {"quills", {Vial, D_dark, D_paper}}, {"potions", {Vial, D_green, D_wood}}, {"elixirs", {Vial, D_purple, D_gold}},
      {"instruments", {Lute, D_wood, D_dark}}, {"contraband", {Pouch, D_coal, D_leather}}, {"silk_contraband", {Skein, D_purple, D_coal}}, {"wine_contraband", {Keg, D_dark, D_coal}},
      // tools and gear
      {"tools", {Hammer, D_wood, D_steel}}, {"weapons", {Sword, D_steel, D_gold}}, {"knives", {Knife, D_dark, D_steel}}, {"bows", {Bow, D_wood, D_paper}}, {"arrows", {Arrows, D_straw, D_paper}},
      {"rope", {Coil, D_straw, D_straw}}, {"nets", {Coil, D_ochre, D_ochre}}, {"saddlery", {Saddle, D_leather, D_red}}, {"spindle", {Skein, D_cream, D_wood}}, {"cards", {Clogs, D_wood, D_steel}},
      {"flint", {Heap, D_dark, D_stone, S}}, {"food_pack", {Pouch, D_cream, D_red}}, {"waterskin", {Bottle, D_leather, D_crust}}, {"backpack", {Saddle, D_ochre, D_leather}}, {"spade", {Hammer, D_wood, D_steel}},
      {"climbing_hooks", {Lock, D_steel, D_dark}}, {"camp_roll", {Bolt, D_green, D_leather}}, {"tinderbox", {Casket, D_steel, D_dark}},
      {"tents", {Bolt, D_cream, D_red, S}}, {"livestock", {Joint, D_meat, D_cream}},
      {"coins", {Coins, D_gold, D_gold}}, {"roll", {Scroll, D_paper, D_red}}};
  return k;
}
}  // namespace

Load loadOf(const std::string& resource) {
  const auto it = looks().find(resource);
  return it == looks().end() ? Load::Thing : it->second.load;
}

std::vector<WarePart> warePartsOf(const std::string& name) {
  const size_t space = name.find(' ');
  const int size = space == std::string::npos ? 0 : std::atoi(name.c_str() + space);
  const auto it = looks().find(name.substr(0, space));
  const Look k = it == looks().end() ? Look{Crate, D_wood, D_dark} : it->second;
  const unsigned char one = k.one, two = k.two;
  std::vector<WarePart> p;
  auto box = [&](float x, float y, float z, float hx, float hy, float hz, unsigned char dye) { p.push_back({WarePart::Box, {x, y + hy, z}, {hx, hy, hz}, 0, 0, dye, 4}); };  // y: its foot
  auto rod = [&](Vector3 a, Vector3 b, float r0, float r1, unsigned char dye, unsigned char sides = 6) { p.push_back({WarePart::Rod, a, b, r0, r1, dye, sides}); };
  auto ball = [&](float x, float y, float z, float rx, float ry, float rz, unsigned char dye, unsigned char sides = 6) { p.push_back({WarePart::Ball, {x, y, z}, {rx, ry, rz}, 0, 0, dye, sides}); };
  auto up = [&](float y0, float y1, float r0, float r1, unsigned char dye, unsigned char sides = 7) { rod({0, y0, 0}, {0, y1, 0}, r0, r1, dye, sides); };
  auto ring = [&](float x, float y, float z, float r, float thick, unsigned char dye, int n, bool flat) {  // lying down, or upright
    for (int i = 0; i < n; ++i) {
      const float a = 2 * PI * (float)i / (float)n, b = 2 * PI * (float)(i + 1) / (float)n;
      auto at = [&](float t) { return flat ? Vector3{x + r * std::cos(t), y, z + r * std::sin(t)} : Vector3{x + r * std::cos(t), y + r * std::sin(t), z}; };
      rod(at(a), at(b), thick, thick, dye, 4);
    }
  };
  const int whole = size > 0 ? size : 7;
  switch (k.shape) {
    case Crate: box(0, 0, 0, 0.06f, 0.05f, 0.05f, one), box(0, 0.04f, 0, 0.062f, 0.01f, 0.052f, two); break;
    case Loaf:
      ball(0, 0.036f, 0, 0.066f, 0.042f, 0.046f, one, 8);
      for (float x : {-0.026f, 0.f, 0.026f}) box(x, 0.066f, 0, 0.004f, 0.007f, 0.026f, two);
      break;
    case Pie: up(0, 0.035f, 0.050f, 0.066f, two, 9), up(0.035f, 0.052f, 0.066f, 0.035f, one, 9); break;
    case Cheese: up(0, 0.055f, 0.062f, 0.062f, one, 9), box(0.03f, 0.001f, 0.046f, 0.016f, 0.024f, 0.012f, two); break;
    case Heap: {  // a bowl of round things
      up(0, 0.04f, 0.036f, 0.066f, D_wood, 8);
      static const float at[6][3] = {{-0.03f, 0.05f, 0.02f}, {0.028f, 0.05f, 0.024f}, {0.f, 0.05f, -0.032f}, {0.f, 0.052f, 0.034f}, {0.034f, 0.05f, -0.016f}, {0.f, 0.075f, 0.f}};
      for (int i = 0; i < 6; ++i) ball(at[i][0], at[i][1], at[i][2], 0.023f, 0.022f, 0.023f, i % 3 == 2 ? two : one, 5);
    } break;
    case Greens:
      ball(-0.03f, 0.036f, 0.01f, 0.040f, 0.038f, 0.040f, one), ball(0.036f, 0.03f, 0.02f, 0.030f, 0.030f, 0.032f, one);
      rod({-0.02f, 0.016f, 0.055f}, {0.062f, 0.012f, 0.05f}, 0.013f, 0.004f, two, 5), rod({0.0f, 0.016f, -0.05f}, {0.06f, 0.05f, -0.04f}, 0.012f, 0.004f, two, 5);
      break;
    case Fish:
      for (float z : {-0.024f, 0.026f}) {
        ball(-0.006f, 0.02f, z, 0.058f, 0.017f, 0.021f, one, 6);
        rod({0.045f, 0.02f, z}, {0.076f, 0.02f, z}, 0.004f, 0.020f, two, 4);
      }
      break;
    case Bird: ball(0, 0.042f, 0, 0.060f, 0.042f, 0.044f, one, 7), rod({0.045f, 0.06f, 0}, {0.07f, 0.085f, 0}, 0.013f, 0.014f, two, 5), rod({-0.04f, 0.03f, 0.03f}, {-0.075f, 0.035f, 0.04f}, 0.012f, 0.007f, two, 5); break;
    case Joint: ball(-0.012f, 0.040f, 0, 0.052f, 0.040f, 0.044f, one, 7), rod({0.02f, 0.045f, 0}, {0.076f, 0.05f, 0}, 0.012f, 0.010f, two, 5); break;
    case Jug:
      up(0, 0.075f, 0.036f, 0.052f, one, 8), up(0.075f, 0.13f, 0.052f, 0.026f, one, 8), up(0.13f, 0.155f, 0.026f, 0.032f, one, 8), up(0.153f, 0.157f, 0.025f, 0.025f, two, 8);
      rod({0.045f, 0.075f, 0}, {0.072f, 0.105f, 0}, 0.007f, 0.007f, one, 4), rod({0.072f, 0.105f, 0}, {0.028f, 0.142f, 0}, 0.007f, 0.007f, one, 4);
      break;
    case Bottle: up(0, 0.10f, 0.042f, 0.046f, one, 7), up(0.10f, 0.13f, 0.046f, 0.016f, one, 7), up(0.13f, 0.17f, 0.014f, 0.016f, two, 6); break;
    case Bowl: up(0, 0.008f, 0.024f, 0.026f, two, 9), up(0.008f, 0.034f, 0.028f, 0.054f, one, 10), up(0.034f, 0.054f, 0.054f, 0.060f, one, 10), up(0.0535f, 0.056f, 0.052f, 0.052f, two, 10); break;
    case Crock:  // stands on its flat foot at the edge of the fire
      up(0, 0.09f, 0.062f, 0.105f, one, 9), up(0.09f, 0.16f, 0.105f, 0.070f, one, 9), up(0.16f, 0.185f, 0.070f, 0.085f, two, 9), up(0.184f, 0.187f, 0.068f, 0.068f, D_coal, 9);
      rod({0.095f, 0.11f, 0}, {0.13f, 0.14f, 0}, 0.011f, 0.011f, one, 4), rod({0.13f, 0.14f, 0}, {0.078f, 0.172f, 0}, 0.011f, 0.011f, one, 4);
      break;
    case Ring:  // an arm ring with a stone or a knob on it, a finger ring and a brooch
      ring(-0.022f, 0.008f, 0, 0.038f, 0.008f, one, 9, true), ball(-0.022f, 0.016f, 0.038f, 0.012f, 0.010f, 0.012f, two, 5);
      ring(0.044f, 0.006f, 0.030f, 0.014f, 0.005f, one, 7, true), ball(0.044f, 0.011f, 0.044f, 0.007f, 0.006f, 0.007f, two, 4);
      rod({0.044f, 0, -0.026f}, {0.044f, 0.008f, -0.026f}, 0.021f, 0.018f, one, 8), ball(0.044f, 0.010f, -0.026f, 0.009f, 0.007f, 0.009f, two, 5);
      break;
    case Relief:  // a figure in a niche
      box(0, 0, 0, 0.17f, 0.24f, 0.016f, one), box(0, 0.05f, 0.014f, 0.12f, 0.19f, 0.006f, two), box(0, 0.06f, 0.026f, 0.055f, 0.10f, 0.016f, one), ball(0, 0.31f, 0.028f, 0.040f, 0.048f, 0.026f, one, 7), box(0, 0.19f, 0.03f, 0.085f, 0.025f, 0.012f, one);
      break;
    case Pewter: up(0, 0.008f, 0.040f, 0.064f, one, 10), up(0.010f, 0.018f, 0.040f, 0.062f, two, 10), up(0.018f, 0.07f, 0.024f, 0.029f, one, 8), up(0.069f, 0.072f, 0.024f, 0.024f, D_dark, 8); break;
    case Candles:
      // "candles 3": what is left of the bundle
      for (int i = 0; i < std::min(4, whole); ++i) rod({-0.036f + 0.024f * (float)i, 0.012f, -0.055f}, {-0.036f + 0.024f * (float)i, 0.012f, 0.055f}, 0.011f, 0.011f, one, 5);
      for (int i = 0; i < whole - 4; ++i) rod({-0.024f + 0.024f * (float)i, 0.032f, -0.05f}, {-0.024f + 0.024f * (float)i, 0.032f, 0.058f}, 0.011f, 0.011f, two, 5);
      break;
    case Candle: {  // "candle 24" is new, "candle 1" a stub in what has run down from it
      if (size <= 0) break;
      const float left = (float)size / (float)kCandleSteps, h = kCandleTall * left, pool = 0.021f + 0.017f * (1.f - left);
      up(0, 0.004f + 0.010f * (1.f - left), pool, pool * 0.8f, two, 9), up(0, h, 0.019f, 0.0175f, one, 9);
      if (left < 0.9f) {  // the wax that has run down one side of it
        const float a = 2.f * (float)(size % 3);
        rod({0.019f * std::cos(a), 0, 0.019f * std::sin(a)}, {0.0165f * std::cos(a), h * 0.8f, 0.0165f * std::sin(a)}, 0.007f, 0.003f, two, 5);
      }
      up(h - 0.001f, h + 0.012f, 0.0022f, 0.0018f, D_coal, 4);
    } break;
    case Bars: box(-0.032f, 0, 0, 0.028f, 0.017f, 0.055f, one), box(0.032f, 0, 0, 0.028f, 0.017f, 0.055f, one), box(0, 0.034f, 0, 0.028f, 0.017f, 0.055f, two); break;
    case Folded: box(0, 0, 0, 0.070f, 0.016f, 0.056f, one), box(0.002f, 0.032f, -0.002f, 0.066f, 0.010f, 0.053f, one), box(0.002f, 0.028f, 0.0f, 0.071f, 0.004f, 0.057f, two); break;
    case Bolt:
      rod({-0.072f, 0.038f, 0}, {0.072f, 0.038f, 0}, 0.038f, 0.038f, one, 8), rod({-0.078f, 0.038f, 0}, {0.078f, 0.038f, 0}, 0.012f, 0.012f, two, 5);
      box(0, 0, 0.036f, 0.070f, 0.004f, 0.022f, one);
      break;
    case Skein:
      for (float x : {-0.036f, 0.036f}) rod({x, 0, 0}, {x, 0.10f, 0}, 0.008f, 0.008f, D_wood, 5), rod({x, 0.015f, 0}, {x, 0.05f, 0}, 0.018f, 0.032f, x < 0 ? one : two, 7), rod({x, 0.05f, 0}, {x, 0.085f, 0}, 0.032f, 0.018f, x < 0 ? one : two, 7);
      break;
    case Shoes:
      for (float x : {-0.034f, 0.034f}) box(x, 0, 0.0f, 0.026f, 0.006f, 0.068f, two), ball(x, 0.022f, 0.030f, 0.025f, 0.024f, 0.036f, one, 6), rod({x, 0.012f, -0.034f}, {x, 0.075f, -0.036f}, 0.027f, 0.025f, one, 6), rod({x, 0.0745f, -0.036f}, {x, 0.077f, -0.036f}, 0.019f, 0.019f, D_dark, 6);
      break;
    case Clogs:
      for (float x : {-0.034f, 0.034f}) box(x, 0, 0.03f, 0.024f, 0.012f, 0.010f, one), box(x, 0, -0.03f, 0.024f, 0.012f, 0.010f, one), box(x, 0.024f, 0, 0.026f, 0.007f, 0.066f, one), box(x, 0.036f, 0.022f, 0.027f, 0.010f, 0.014f, two);
      break;
    case Hat: up(0, 0.007f, 0.072f, 0.072f, one, 10), up(0.007f, 0.022f, 0.043f, 0.043f, two, 9), up(0.022f, 0.065f, 0.043f, 0.030f, one, 9); break;
    case Belt: ring(0, 0.014f, 0, 0.044f, 0.014f, one, 8, true), box(0.0f, 0.0f, 0.054f, 0.017f, 0.015f, 0.007f, two); break;
    case Coil:
      for (int i = 0; i < 3; ++i) ring(0.003f * (float)(i % 2), 0.013f + 0.022f * (float)i, 0, 0.055f - 0.004f * (float)i, 0.012f, i == 1 ? two : one, 9, true);
      break;
    case Pouch: ball(0, 0.036f, 0, 0.046f, 0.037f, 0.042f, one, 8), up(0.062f, 0.070f, 0.020f, 0.014f, two, 6), up(0.070f, 0.088f, 0.012f, 0.028f, one, 7); break;
    case Book: box(0, 0, 0, 0.056f, 0.005f, 0.072f, one), box(0.004f, 0.010f, 0, 0.050f, 0.013f, 0.067f, two), box(0, 0.036f, 0, 0.056f, 0.005f, 0.072f, one), box(-0.054f, 0.004f, 0, 0.005f, 0.018f, 0.072f, one), box(0, 0.046f, 0, 0.012f, 0.001f, 0.016f, D_gold); break;
    case Scroll: rod({-0.066f, 0.017f, 0.012f}, {0.066f, 0.017f, 0.012f}, 0.017f, 0.017f, one, 7), rod({-0.06f, 0.015f, -0.026f}, {0.06f, 0.015f, -0.024f}, 0.015f, 0.015f, one, 7), rod({-0.006f, 0.017f, 0.012f}, {0.006f, 0.017f, 0.012f}, 0.019f, 0.019f, two, 7); break;
    case Casket:
      box(0, 0, 0, 0.060f, 0.022f, 0.042f, one), box(0, 0.044f, -0.040f, 0.060f, 0.026f, 0.005f, one);  // the lid stands open
      box(0, 0.044f, 0.002f, 0.052f, 0.002f, 0.034f, two), ball(-0.02f, 0.05f, 0.01f, 0.012f, 0.011f, 0.012f, two, 5), ball(0.022f, 0.05f, 0.004f, 0.014f, 0.011f, 0.014f, two, 5), box(0, 0.022f, 0.042f, 0.010f, 0.010f, 0.003f, D_dark);
      break;
    case Beads:
      for (int i = 0; i < 10; ++i) { const float a = 0.6283f * (float)i; ball(0.044f * std::cos(a), 0.010f, 0.044f * std::sin(a), 0.011f, 0.010f, 0.011f, i % 5 ? one : two, 4); }
      box(0, 0, 0.066f, 0.005f, 0.004f, 0.016f, two);
      break;
    case Tray:
      box(0, 0, 0, 0.064f, 0.007f, 0.048f, one);
      for (int i = 0; i < 8; ++i) box(-0.048f + 0.032f * (float)(i % 4), 0.014f, i < 4 ? -0.02f : 0.02f, 0.009f, 0.006f, 0.011f, two);
      break;
    case Lock: box(0, 0, 0, 0.038f, 0.034f, 0.016f, one), box(0, 0.018f, 0.016f, 0.006f, 0.012f, 0.002f, two), rod({-0.024f, 0.065f, 0}, {-0.02f, 0.10f, 0}, 0.007f, 0.007f, one, 5), rod({-0.02f, 0.10f, 0}, {0.02f, 0.10f, 0}, 0.007f, 0.007f, one, 5), rod({0.02f, 0.10f, 0}, {0.024f, 0.065f, 0}, 0.007f, 0.007f, one, 5); break;
    case Picture:  // a field under the sky
      box(0, 0, 0, 0.27f, 0.21f, 0.014f, one), box(0, 0.035f, 0.004f, 0.235f, 0.075f, 0.013f, two), box(0, 0.185f, 0.004f, 0.235f, 0.10f, 0.013f, D_blue), box(0.08f, 0.15f, 0.006f, 0.05f, 0.05f, 0.013f, D_clay);
      break;
    case Hanging:
      box(0, 0.02f, 0, 0.33f, 0.31f, 0.008f, one), box(0, 0.10f, 0.002f, 0.27f, 0.23f, 0.008f, D_blue), box(0, 0.24f, 0.004f, 0.09f, 0.09f, 0.008f, two), rod({-0.37f, 0.645f, 0.004f}, {0.37f, 0.645f, 0.004f}, 0.013f, 0.013f, D_wood, 5);
      for (int i = 0; i < 9; ++i) box(-0.29f + 0.0725f * (float)i, -0.02f, 0, 0.010f, 0.02f, 0.006f, two);
      break;
    case Clock:
      box(0, 0.06f, 0.05f, 0.12f, 0.17f, 0.05f, one), rod({0, 0.27f, 0.10f}, {0, 0.27f, 0.108f}, 0.092f, 0.092f, two, 12), box(0, 0.268f, 0.110f, 0.005f, 0.036f, 0.002f, D_dark), box(0.022f, 0.265f, 0.110f, 0.026f, 0.005f, 0.002f, D_dark);
      box(0, 0.40f, 0.05f, 0.14f, 0.012f, 0.06f, one), rod({0, -0.10f, 0.05f}, {0, 0.06f, 0.05f}, 0.004f, 0.004f, D_dark, 4), rod({0, -0.12f, 0.045f}, {0, -0.12f, 0.055f}, 0.032f, 0.032f, D_gold, 8);
      break;
    case Sword: box(0.02f, 0.006f, 0, 0.14f, 0.003f, 0.013f, one), box(-0.122f, 0, 0, 0.007f, 0.009f, 0.040f, two), rod({-0.18f, 0.01f, 0}, {-0.125f, 0.01f, 0}, 0.009f, 0.009f, D_leather, 5), ball(-0.185f, 0.012f, 0, 0.013f, 0.012f, 0.013f, two, 5); break;
    case Knife: box(0.030f, 0.004f, 0, 0.042f, 0.003f, 0.010f, two), rod({-0.07f, 0.010f, 0}, {-0.01f, 0.010f, 0}, 0.010f, 0.010f, one, 5); break;
    case Bow: {  // hung up by its string
      Vector3 last{};
      for (int i = 0; i <= 6; ++i) {
        const float a = -1.f + (float)i / 3.f;
        const Vector3 q{0.13f * (1.f - a * a) - 0.05f, 0.30f + 0.42f * a, 0.02f};
        if (i) rod(last, q, 0.010f, 0.010f, one, 5);
        last = q;
      }
      rod({-0.05f, -0.12f, 0.02f}, {-0.05f, 0.72f, 0.02f}, 0.003f, 0.003f, two, 4);
    } break;
    case Arrows:
      for (int i = 0; i < 5; ++i) rod({-0.024f + 0.012f * (float)i, 0.010f + 0.008f * (float)(i % 2), -0.17f}, {-0.024f + 0.012f * (float)i, 0.010f + 0.008f * (float)(i % 2), 0.17f}, 0.004f, 0.004f, one, 4), box(-0.024f + 0.012f * (float)i, 0.004f, -0.15f, 0.003f, 0.012f, 0.02f, two);
      break;
    case Lantern: up(0, 0.014f, 0.042f, 0.042f, one, 6), box(0, 0.014f, 0, 0.030f, 0.050f, 0.030f, two), up(0.114f, 0.15f, 0.046f, 0.010f, one, 6), ring(0, 0.165f, 0, 0.016f, 0.004f, one, 6, false); break;
    case Basket: up(0, 0.13f, 0.095f, 0.135f, one, 9), up(0.125f, 0.145f, 0.140f, 0.140f, two, 9), up(0.144f, 0.147f, 0.118f, 0.118f, D_dark, 9), rod({-0.13f, 0.14f, 0}, {-0.07f, 0.25f, 0}, 0.008f, 0.008f, two, 4), rod({-0.07f, 0.25f, 0}, {0.07f, 0.25f, 0}, 0.008f, 0.008f, two, 4), rod({0.07f, 0.25f, 0}, {0.13f, 0.14f, 0}, 0.008f, 0.008f, two, 4); break;
    case Pot: up(0.03f, 0.10f, 0.075f, 0.120f, one, 9), up(0.10f, 0.18f, 0.120f, 0.100f, one, 9), up(0.18f, 0.20f, 0.115f, 0.115f, two, 9), up(0.199f, 0.202f, 0.095f, 0.095f, D_coal, 9);
      for (int i = 0; i < 3; ++i) { const float a = 2.094f * (float)i; rod({0.07f * std::cos(a), 0, 0.07f * std::sin(a)}, {0.06f * std::cos(a), 0.05f, 0.06f * std::sin(a)}, 0.012f, 0.012f, one, 4); }
      break;
    case Keg: up(0, 0.09f, 0.062f, 0.076f, one, 9), up(0.09f, 0.18f, 0.076f, 0.062f, one, 9), up(0.03f, 0.042f, 0.072f, 0.074f, two, 9), up(0.138f, 0.15f, 0.074f, 0.072f, two, 9); break;
    case Sack: up(0, 0.06f, 0.050f, 0.064f, one, 7), up(0.06f, 0.115f, 0.064f, 0.022f, one, 7), up(0.115f, 0.122f, 0.020f, 0.020f, D_dark, 6), up(0.12f, 0.145f, 0.020f, 0.036f, two, 7); break;
    case Logs:
      for (int i = 0; i < 3; ++i) { const float x = i < 2 ? -0.05f + 0.10f * (float)i : 0.f, y = i < 2 ? 0.048f : 0.13f; rod({x, y, -0.15f}, {x, y, 0.15f}, 0.048f, 0.044f, one, 7), rod({x, y, 0.15f}, {x, y, 0.153f}, 0.036f, 0.034f, two, 7); }
      break;
    case Boards:
      for (int i = 0; i < 3; ++i) box(0.006f * (float)(i % 2), 0.018f * (float)i, 0, 0.062f, 0.008f, 0.075f, i == 1 ? two : one);
      break;
    case Hammer: rod({-0.10f, 0.02f, 0}, {0.08f, 0.02f, 0}, 0.012f, 0.012f, one, 5), box(0.085f, 0, 0, 0.018f, 0.020f, 0.042f, two), rod({-0.09f, 0.012f, 0.06f}, {-0.01f, 0.012f, 0.055f}, 0.013f, 0.013f, one, 5), box(0.045f, 0.008f, 0.053f, 0.055f, 0.004f, 0.012f, two); break;
    case Lute: rod({0, 0.13f, 0.0f}, {0, 0.13f, 0.07f}, 0.11f, 0.13f, one, 10), rod({0, 0.13f, 0.07f}, {0, 0.13f, 0.073f}, 0.035f, 0.035f, two, 8), box(0, 0.24f, 0.055f, 0.017f, 0.16f, 0.010f, two), box(0, 0.55f, 0.045f, 0.026f, 0.035f, 0.010f, two); break;
    case Wheel: ring(0, 0.076f, 0, 0.066f, 0.011f, two, 9, false), rod({0, 0.076f, -0.018f}, {0, 0.076f, 0.018f}, 0.016f, 0.016f, one, 6);
      for (int i = 0; i < 3; ++i) { const float a = 1.047f * (float)i; rod({0.062f * std::cos(a), 0.076f + 0.062f * std::sin(a), 0}, {-0.062f * std::cos(a), 0.076f - 0.062f * std::sin(a), 0}, 0.006f, 0.006f, one, 4); }
      break;
    case Helmet: up(0, 0.055f, 0.056f, 0.056f, one, 9), ball(0, 0.052f, 0, 0.056f, 0.052f, 0.056f, one, 9), box(0, 0.040f, 0.054f, 0.036f, 0.005f, 0.006f, D_coal), box(0, 0.015f, 0.056f, 0.005f, 0.045f, 0.005f, two); break;
    case Hide: box(0, 0, 0, 0.072f, 0.007f, 0.060f, one), box(-0.004f, 0.014f, 0.004f, 0.066f, 0.007f, 0.055f, two), rod({-0.07f, 0.042f, -0.01f}, {0.07f, 0.042f, -0.01f}, 0.016f, 0.016f, one, 6); break;
    case Stool:
      up(0.10f, 0.118f, 0.066f, 0.066f, two, 8);
      for (int i = 0; i < 3; ++i) { const float a = 2.094f * (float)i + 0.5f; rod({0.056f * std::cos(a), 0, 0.056f * std::sin(a)}, {0.038f * std::cos(a), 0.105f, 0.038f * std::sin(a)}, 0.009f, 0.010f, one, 5); }
      break;
    case Saddle: rod({0, 0.06f, -0.12f}, {0, 0.06f, 0.12f}, 0.075f, 0.075f, one, 7), box(0, 0.11f, -0.12f, 0.07f, 0.045f, 0.012f, one), box(0, 0.11f, 0.12f, 0.03f, 0.035f, 0.012f, one), rod({0, 0.062f, -0.05f}, {0, 0.062f, 0.05f}, 0.079f, 0.079f, two, 7); break;
    case Bunch:
      for (int i = 0; i < 6; ++i) { const float a = 1.047f * (float)i, c = std::cos(a), s = std::sin(a); rod({0.018f * c, 0, 0.018f * s}, {0.036f * c, 0.15f, 0.036f * s}, 0.008f, 0.006f, one, 4), ball(0.038f * c, 0.155f, 0.038f * s, 0.016f, 0.016f, 0.016f, two, 4); }
      up(0.05f, 0.064f, 0.034f, 0.034f, D_leather, 7);
      break;
    case Vial:
      for (float x : {-0.034f, 0.034f}) rod({x, 0, 0}, {x, 0.055f, 0}, 0.029f, 0.026f, one, 7), rod({x, 0.055f, 0}, {x, 0.075f, 0}, 0.026f, 0.010f, one, 7), rod({x, 0.075f, 0}, {x, 0.098f, 0}, 0.010f, 0.012f, two, 5);
      break;
    case Coins:
      for (int i = 0; i < 3 + 4 * size; ++i) {
        const float a = 2.4f * (float)i, r = 0.018f * std::sqrt((float)i), h = 0.006f * (float)(1 + (i * 5) % 4);
        rod({r * std::cos(a), 0, r * std::sin(a)}, {r * std::cos(a), h, r * std::sin(a)}, 0.014f, 0.014f, i % 4 == 3 ? (unsigned char)D_steel : one, 7);
      }
      break;
    case Panes:
      for (int i = 0; i < 3; ++i) box(0, 0, -0.03f + 0.03f * (float)i, 0.060f, 0.065f, 0.004f, i == 1 ? two : one);
      break;
  }
  return p;
}
