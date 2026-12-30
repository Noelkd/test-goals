#include "game/sprites.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

#include "core/rng.h"
#include "game/foliage.h"
#include "game/sign_art.h"
#include "world/signs.h"

namespace {

inline Color Cc(int r, int g, int b, int a = 255) { return Color{(unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)a}; }
inline Color darken(Color c, float f = 0.78f) { return Cc((int)(c.r * f), (int)(c.g * f), (int)(c.b * f), c.a); }
inline Color lighten(Color c, float f = 1.16f) { return Cc(std::min(255, (int)(c.r * f)), std::min(255, (int)(c.g * f)), std::min(255, (int)(c.b * f)), c.a); }

namespace pal {
const Color stone = Cc(152, 146, 136), stoneD = Cc(114, 108, 100), stoneL = Cc(186, 180, 168);
const Color plaster = Cc(216, 202, 172), plasterD = Cc(182, 166, 136), plasterL = Cc(236, 226, 202);
const Color timber = Cc(98, 70, 50), timberD = Cc(68, 46, 32), timberL = Cc(132, 98, 68);
const Color roofRed = Cc(150, 74, 60), roofRedD = Cc(108, 50, 42);
const Color roofBlue = Cc(74, 92, 132), roofBlueD = Cc(50, 64, 98);
const Color roofPurple = Cc(104, 78, 136), roofPurpleD = Cc(72, 52, 98);
const Color roofGreen = Cc(74, 108, 76), roofGreenD = Cc(50, 80, 56);
const Color roofBrown = Cc(114, 88, 64), roofBrownD = Cc(82, 62, 46);
const Color roofSlate = Cc(88, 96, 110), roofSlateD = Cc(62, 68, 82);
const Color roofGold = Cc(196, 152, 66), roofGoldD = Cc(144, 106, 42);
const Color roofBlack = Cc(56, 50, 62), roofBlackD = Cc(38, 34, 44);
const Color glass = Cc(250, 216, 124), glassDim = Cc(110, 118, 134), glow = Cc(255, 156, 60);
const Color door = Cc(78, 52, 36), doorD = Cc(54, 36, 26);
const Color trunk = Cc(88, 62, 42), trunkD = Cc(62, 44, 30);
const Color leaf1 = Cc(44, 92, 52), leaf2 = Cc(66, 120, 62), leaf3 = Cc(92, 144, 76), leafD = Cc(34, 72, 44);
const Color gold = Cc(232, 188, 92), red = Cc(184, 62, 52), green = Cc(84, 152, 88), blue = Cc(74, 116, 176);
const Color white = Cc(238, 232, 220), black = Cc(28, 28, 34);
}  // namespace pal

struct Art {
  Image im;
  Art() { im = GenImageColor(96, 128, BLANK); }
  ~Art() { UnloadImage(im); }
  void R(int x, int y, int w, int h, Color c) {
    if (w > 0 && h > 0) ImageDrawRectangle(&im, x, y, w, h, c);
  }
  void Tri(float x1, float y1, float x2, float y2, float x3, float y3, Color c) {
    ImageDrawTriangle(&im, {x1, y1}, {x2, y2}, {x3, y3}, c);
  }
  void Circ(int cx, int cy, int r, Color c) { ImageDrawCircle(&im, cx, cy, r, c); }
  void Ln(int x0, int y0, int x1, int y1, Color c) { ImageDrawLine(&im, x0, y0, x1, y1, c); }
  void LnEx(int x0, int y0, int x1, int y1, int thick, Color c) {
    ImageDrawLineEx(&im, {(float)x0, (float)y0}, {(float)x1, (float)y1}, thick, c);
  }
  void Speck(int x0, int y0, int w, int h, Rng& rng, int n, Color c, float a = 0.45f) {
    for (int k = 0; k < n; ++k) {
      int x = x0 + (int)(rng.next() % (uint64_t)std::max(1, w));
      int y = y0 + (int)(rng.next() % (uint64_t)std::max(1, h));
      if (x < 0 || y < 0 || x >= im.width || y >= im.height) continue;
      Color dst = GetImageColor(im, x, y);
      if (dst.a == 0) continue;
      Color m = {(unsigned char)(dst.r + (unsigned char)((c.r - dst.r) * a)),
                 (unsigned char)(dst.g + (unsigned char)((c.g - dst.g) * a)),
                 (unsigned char)(dst.b + (unsigned char)((c.b - dst.b) * a)), dst.a};
      ImageDrawPixel(&im, x, y, m);
    }
  }
};

const int CX = 48, BASE = 124;

struct Spec {
  Color wall = pal::plaster, wallD = pal::plasterD, roof = pal::roofRed, roofD = pal::roofRedD, trim = pal::timber;
  Color win = pal::glass, banner = pal::gold, flag = pal::gold;
  int roofStyle = 0;  // 0 gable front, 1 side gable, 2 flat with merlons, 3 cone, 4 dome
  int winCols = 2, winRows = 2;
  int bw = 56, bh = 36, roofH = 18;
  bool chimney = false, bannerOn = false, flagOn = false, glow = true, bars = false, steps = false, sign = false;
  int columns = 0;
};

void windows(Art& a, const Spec& s, Rng& rng, int yTop, int baseY) {
  int cols = std::max(1, s.winCols), rows = std::max(1, s.winRows);
  const int wx = 7, wy = 9;
  int usable = s.bw - 10;
  int cellW = usable / cols;
  for (int r = 0; r < rows; ++r) {
    int y = baseY - 30 - r * (wy + 5);
    if (y < yTop + 4) continue;
    for (int c = 0; c < cols; ++c) {
      int x = CX - usable / 2 + c * cellW + (cellW - wx) / 2;
      if (r == 0 && std::abs(x + wx / 2 - CX) < 9) continue;  // door lives here
      if (s.bars) {
        a.R(x - 1, y - 1, wx + 2, wy + 2, Cc(34, 34, 42));
        for (int k = 0; k <= wx + 1; k += 3) a.R(x - 1 + k, y - 1, 1, wy + 2, Cc(96, 98, 108));
      } else {
        a.R(x - 1, y - 1, wx + 2, wy + 2, s.trim);
        bool lit = rng.chance(0.6f);
        a.R(x, y, wx, wy, lit ? s.win : darken(s.win, 0.4f));
        a.R(x, y, wx, 2, darken(s.win, 0.65f));
        a.R(x + wx / 2, y, 1, wy, s.trim);
      }
    }
  }
}

// Generic building: gable/hip/flat/cone roof, windows, door and optional dressing.
void drawGeneric(Art& a, const Spec& s, Rng& rng) {
  const int bw = s.bw, bh = s.bh, roofH = s.roofH;
  const int x0 = CX - bw / 2, x1 = CX + bw / 2, yTop = BASE - bh;
  // wall
  a.R(x0, yTop, bw, bh, s.wall);
  a.R(x1 - bw / 4, yTop, bw / 4, bh, s.wallD);
  a.R(x0, BASE - 3, bw, 3, darken(s.wallD, 0.85f));
  a.R(x0, yTop, 1, bh, darken(s.wall, 0.8f));
  a.R(x1 - 1, yTop, 1, bh, darken(s.wallD, 0.8f));
  a.Speck(x0 + 1, yTop + 1, bw - 2, bh - 3, rng, bw * bh / 55, s.wallD, 0.5f);
  if (s.wall.r < 170) {  // half-timbering beams on darker walls
    a.R(x0, yTop + bh / 2 - 1, bw, 2, s.trim);
    for (int bx = x0 + 8; bx < x1 - 4; bx += 14) a.R(bx, yTop, 2, bh, s.trim);
  }
  // roof
  if (s.roofStyle == 0) {
    a.Tri((float)(x0 - 4), (float)yTop, (float)(x1 + 4), (float)yTop, (float)CX, (float)(yTop - roofH), s.roof);
    a.Tri((float)CX, (float)(yTop - roofH), (float)CX, (float)yTop, (float)(x1 + 4), (float)yTop, s.roofD);
    a.R(x0 - 4, yTop - 2, bw + 8, 3, s.roofD);
    a.Ln(CX, yTop - roofH, x0 - 4, yTop, s.roofD);
  } else if (s.roofStyle == 1) {
    a.Tri((float)(x0 - 4), (float)yTop, (float)(x1 + 6), (float)yTop, (float)(x1 - 6), (float)(yTop - roofH), s.roof);
    a.Tri((float)(x0 - 4), (float)yTop, (float)(x1 - 6), (float)(yTop - roofH), (float)(x0 + 4), (float)(yTop - roofH), s.roof);
    a.Tri((float)CX, (float)yTop, (float)(x1 + 6), (float)yTop, (float)(x1 - 6), (float)(yTop - roofH), s.roofD);
    a.R(x0 - 4, yTop - 2, bw + 8, 3, s.roofD);
    // ridge highlight
    a.R(x0 + 4, yTop - roofH, bw - 10, 2, lighten(s.roof, 1.12f));
  } else if (s.roofStyle == 2) {
    a.R(x0 - 3, yTop - roofH, bw + 6, roofH, s.roof);
    a.R(x1 - bw / 4, yTop - roofH, bw / 4 + 3, roofH, s.roofD);
    for (int mx = x0 - 3; mx < x1 + 3; mx += 10) a.R(mx, yTop - roofH - 5, 6, 5, s.roof);
    a.R(x0 - 3, yTop - 2, bw + 6, 3, s.roofD);
  } else if (s.roofStyle == 3) {
    a.Tri((float)(x0 - 5), (float)yTop, (float)(x1 + 5), (float)yTop, (float)CX, (float)(yTop - roofH), s.roof);
    a.Tri((float)CX, (float)(yTop - roofH), (float)CX, (float)yTop, (float)(x1 + 5), (float)yTop, s.roofD);
    a.R(x0 - 5, yTop - 2, bw + 10, 3, s.roofD);
  } else if (s.roofStyle == 4) {
    a.R(x0 - 2, yTop - roofH / 2, bw + 4, roofH / 2, s.roof);
    a.Circ(CX, yTop - roofH / 2, bw / 2 - 3, s.roof);
    a.R(x1 - bw / 4, yTop - roofH / 2, bw / 4 + 2, roofH / 2, s.roofD);
    a.R(x0 - 2, yTop - 2, bw + 4, 3, s.roofD);
    a.R(CX - 2, yTop - roofH - 2, 4, 6, pal::gold);
  }
  // chimneys
  if (s.chimney) {
    a.R(x1 - 18, yTop - roofH - 2, 8, 16, pal::stoneD);
    a.R(x1 - 19, yTop - roofH - 3, 10, 3, pal::stone);
  }
  // columns
  if (s.columns > 0) {
    for (int i = 0; i < s.columns; ++i) {
      int cx = x0 + 7 + (int)((float)(bw - 14) * i / std::max(1, s.columns - 1));
      a.R(cx - 3, yTop + 3, 6, bh - 6, lighten(s.wall, 1.1f));
      a.R(cx - 4, yTop + 3, 8, 2, lighten(s.wall, 1.22f));
      a.R(cx - 4, BASE - 5, 8, 2, s.wallD);
    }
  }
  windows(a, s, rng, yTop, BASE);
  // door
  int dw = 11, dh = 18;
  a.R(CX - dw / 2 - 1, BASE - dh - 2, dw + 2, dh + 2, s.trim);
  a.R(CX - dw / 2, BASE - dh - 1, dw, dh + 1, pal::door);
  a.R(CX - dw / 2, BASE - dh - 1, 2, dh + 1, pal::doorD);
  a.R(CX - 2, BASE - dh - 1, 1, dh + 1, pal::doorD);
  a.R(CX + 2, BASE - 10, 2, 2, pal::gold);
  if (s.steps) {
    a.R(CX - 14, BASE - 1, 28, 3, pal::stoneL);
    a.R(CX - 19, BASE + 1, 38, 3, pal::stone);
  }
  if (s.bannerOn) {
    a.R(CX + 12, yTop + 8, 9, 22, s.banner);
    a.Tri((float)(CX + 12), (float)(yTop + 30), (float)(CX + 21), (float)(yTop + 30), (float)(CX + 16), (float)(yTop + 35), s.banner);
    a.R(CX + 12, yTop + 8, 9, 2, darken(s.banner, 0.7f));
    a.R(CX - 21, yTop + 8, 9, 22, s.banner);
    a.Tri((float)(CX - 21), (float)(yTop + 30), (float)(CX - 12), (float)(yTop + 30), (float)(CX - 16), (float)(yTop + 35), s.banner);
    a.R(CX - 21, yTop + 8, 9, 2, darken(s.banner, 0.7f));
  }
  if (s.sign) {
    a.R(CX + 14, yTop + 8, 3, 12, pal::timberD);
    a.Ln(CX + 14, yTop + 8, CX + 30, yTop + 8, pal::timberD);
    a.R(CX + 22, yTop + 9, 11, 9, pal::timber);
    a.R(CX + 24, yTop + 11, 7, 5, pal::gold);
  }
  if (s.flagOn) {
    float fy = (float)(yTop - roofH - 2);
    a.Ln(CX, (int)fy, CX, (int)fy - 13, pal::timberD);
    a.Tri((float)CX + 1, fy - 13, (float)CX + 13, fy - 10, (float)CX + 1, fy - 6, s.flag);
  }
}

// Tall tapered tower (wizard towers, watchtowers, dark spires, keeps).
void drawTapered(Art& a, Color wall, Color wallD, Color roof, Color roofD, int bwBase, int bwTop, int bh, int roofH, int roofStyle, Color win, bool flag, Color flagCol, int bands, Color bandCol) {
  const int yTop = BASE - bh;
  int xb0 = CX - bwBase / 2, xb1 = CX + bwBase / 2, xt0 = CX - bwTop / 2, xt1 = CX + bwTop / 2;
  a.Tri((float)xb0, (float)BASE, (float)xb1, (float)BASE, (float)xt1, (float)yTop, wall);
  a.Tri((float)xb0, (float)BASE, (float)xt1, (float)yTop, (float)xt0, (float)yTop, wall);
  // shaded right third
  a.Tri((float)(CX + bwBase / 6), (float)BASE, (float)xb1, (float)BASE, (float)xt1, (float)yTop, wallD);
  a.Tri((float)(CX + bwBase / 6), (float)BASE, (float)xt1, (float)yTop, (float)(CX + bwTop / 6), (float)yTop, wallD);
  if (bands > 0) {
    for (int b = 0; b < bands; ++b) {
      int y0 = yTop + (bh * (b * 2 + 1)) / (bands * 2);
      float t0 = (float)(y0 - yTop) / (float)bh, t1 = (float)(y0 + 7 - yTop) / (float)bh;
      int l0 = (int)(xt0 + (xb0 - xt0) * t0), r0 = (int)(xt1 + (xb1 - xt1) * t0);
      int l1 = (int)(xt0 + (xb0 - xt0) * t1), r1 = (int)(xt1 + (xb1 - xt1) * t1);
      a.Tri((float)l0, (float)y0, (float)r0, (float)y0, (float)r1, (float)(y0 + 7), bandCol);
      a.Tri((float)l0, (float)y0, (float)r1, (float)(y0 + 7), (float)l1, (float)(y0 + 7), bandCol);
      a.Tri((float)CX, (float)y0, (float)r0, (float)y0, (float)r1, (float)(y0 + 7), darken(bandCol, 0.85f));
    }
  }
  // windows (slits)
  for (int r = 0; r < 4; ++r) {
    int y = yTop + 12 + r * (bh - 26) / 4;
    if (y > BASE - 14) break;
    a.R(CX - 4, y, 8, 11, darken(wall, 0.6f));
    a.R(CX - 3, y + 1, 6, 9, win);
    a.R(CX - 3, y + 1, 2, 9, darken(win, 0.75f));
    a.R(CX, y + 1, 1, 9, wallD);
  }
  // roof
  if (roofStyle == 3) {
    a.Tri((float)(xt0 - 4), (float)yTop, (float)(xt1 + 4), (float)yTop, (float)CX, (float)(yTop - roofH), roof);
    a.Tri((float)CX, (float)(yTop - roofH), (float)CX, (float)yTop, (float)(xt1 + 4), (float)yTop, roofD);
    a.R(xt0 - 4, yTop - 2, bwTop + 8, 3, roofD);
  } else if (roofStyle == 2) {
    a.R(xt0 - 4, yTop - roofH, bwTop + 8, roofH, roof);
    a.R(CX + bwTop / 6, yTop - roofH, bwTop / 3 + 4, roofH, roofD);
    for (int mx = xt0 - 4; mx < xt1 + 4; mx += 10) a.R(mx, yTop - roofH - 5, 6, 5, roof);
    a.R(xt0 - 4, yTop - 2, bwTop + 8, 3, roofD);
  }
  // door
  a.R(CX - 6, BASE - 18, 12, 18, roofD);
  a.R(CX - 4, BASE - 15, 8, 15, darken(wall, 0.55f));
  if (flag) {
    float fy = (float)(yTop - roofH - 2);
    a.Ln(CX, (int)fy, CX, (int)fy - 12, pal::timberD);
    a.Tri((float)CX + 1, fy - 12, (float)CX + 12, fy - 9, (float)CX + 1, fy - 6, flagCol);
  }
}

void drawWindmill(Art& a, Rng& rng) {
  const int yTop = BASE - 66;
  int xb0 = CX - 17, xb1 = CX + 17, xt0 = CX - 11, xt1 = CX + 11;
  a.Tri((float)xb0, (float)BASE, (float)xb1, (float)BASE, (float)xt1, (float)yTop, pal::plaster);
  a.Tri((float)xb0, (float)BASE, (float)xt1, (float)yTop, (float)xt0, (float)yTop, pal::plaster);
  a.Tri((float)(CX + 6), (float)BASE, (float)xb1, (float)BASE, (float)xt1, (float)yTop, pal::plasterD);
  a.Speck(xb0 + 4, yTop, 28, 60, rng, 90, pal::plasterD, 0.4f);
  // cap
  a.R(xt0 - 3, yTop - 8, 30, 8, pal::roofBrown);
  a.Tri((float)(xt0 - 3), (float)(yTop - 8), (float)(xt1 + 3), (float)(yTop - 8), (float)CX, (float)(yTop - 18), pal::roofBrownD);
  // door & window
  a.R(CX - 5, BASE - 15, 10, 15, pal::door);
  a.R(CX - 3, yTop + 14, 6, 8, pal::glassDim);
  // sails
  int hx = CX, hy = yTop - 6;
  for (int k = 0; k < 4; ++k) {
    float ang = 0.785f + k * 1.5708f;
    float dx = std::cos(ang), dy = std::sin(ang);
    a.LnEx(hx, hy, (int)(hx + dx * 30), (int)(hy + dy * 30), 2, pal::timberD);
    // blade: perpendicular lattice
    float px = -dy, py = dx;
    for (int s = 10; s <= 28; s += 6) {
      int bx = (int)(hx + dx * s), by = (int)(hy + dy * s);
      a.LnEx(bx, by, (int)(bx + px * 9), (int)(by + py * 9), 4, pal::white);
      a.LnEx((int)(bx + dx * 2), (int)(by + dy * 2), (int)(bx + px * 9 + dx * 2), (int)(by + py * 9 + dy * 2), 1, pal::timberL);
    }
  }
  a.Circ(hx, hy, 3, pal::timberD);
}

void drawShip(Art& a) {
  // hull
  a.Tri(12, 104, 84, 104, 76, 122, pal::timber);
  a.Tri(12, 104, 76, 122, 18, 122, pal::timberD);
  a.R(14, 100, 70, 5, pal::timberL);
  a.R(10, 98, 78, 3, pal::timberD);
  // mast
  a.R(47, 30, 3, 72, pal::timberD);
  // sails
  a.Tri(51, 36, 51, 76, 82, 70, pal::white);
  a.Tri(46, 42, 46, 78, 24, 72, Cc(226, 220, 206));
  a.R(52, 38, 2, 38, pal::timberL);
  a.R(30, 56, 16, 2, pal::timberL);
  a.R(24, 74, 60, 3, pal::timberD);
  // flag
  a.Tri(51, 30, 66, 34, 51, 39, pal::red);
  // stern castle
  a.R(14, 88, 18, 12, pal::timber);
  a.R(14, 86, 18, 3, pal::roofRed);
  a.R(18, 92, 3, 4, pal::glass);
  a.R(24, 92, 3, 4, pal::glass);
}

void drawDock(Art& a) {
  a.R(2, 112, 92, 9, pal::timber);
  for (int x = 4; x < 92; x += 7) a.R(x, 112, 1, 9, pal::timberD);
  a.R(2, 120, 92, 2, pal::timberD);
  for (int x = 8; x < 92; x += 22) {
    a.R(x, 118, 4, 10, pal::timberD);
    a.R(x, 108, 4, 6, pal::timber);
  }
  a.R(40, 110, 10, 3, pal::timberL);
}

void drawLighthouse(Art& a, Rng& rng) {
  const int yTop = BASE - 92;
  int xb0 = CX - 15, xb1 = CX + 15, xt0 = CX - 8, xt1 = CX + 8;
  a.Tri((float)xb0, (float)BASE, (float)xb1, (float)BASE, (float)xt1, (float)yTop, pal::white);
  a.Tri((float)xb0, (float)BASE, (float)xt1, (float)yTop, (float)xt0, (float)yTop, pal::white);
  a.Tri((float)(CX + 5), (float)BASE, (float)xb1, (float)BASE, (float)xt1, (float)yTop, Cc(206, 200, 190));
  for (int b = 0; b < 3; ++b) {
    int y0 = yTop + 12 + b * 26;
    float t0 = (float)(y0 - yTop) / 92.f, t1 = (float)(y0 + 11 - yTop) / 92.f;
    int l0 = (int)(xt0 + (xb0 - xt0) * t0), r0 = (int)(xt1 + (xb1 - xt1) * t0);
    int l1 = (int)(xt0 + (xb0 - xt0) * t1), r1 = (int)(xt1 + (xb1 - xt1) * t1);
    a.Tri((float)l0, (float)y0, (float)r0, (float)y0, (float)r1, (float)(y0 + 11), pal::red);
    a.Tri((float)l0, (float)y0, (float)r1, (float)(y0 + 11), (float)l1, (float)(y0 + 11), pal::red);
  }
  (void)rng;
  // lantern
  a.R(xt0 - 2, yTop - 14, 20, 14, pal::roofSlate);
  a.R(xt0 + 2, yTop - 12, 12, 10, pal::glow);
  a.R(CX - 1, yTop - 12, 2, 10, pal::roofSlateD);
  a.LnEx(xt0 - 2, yTop - 14, xt0 + 18, yTop - 14, 2, pal::roofSlateD);
  a.Tri((float)xt0 - 2, (float)(yTop - 14), (float)(xt1 + 2), (float)(yTop - 14), (float)CX, (float)(yTop - 27), pal::roofRedD);
  a.R(CX - 4, BASE - 14, 8, 14, pal::door);
}

void drawWell(Art& a) {
  a.Circ(CX, 116, 18, pal::stone);
  a.Circ(CX, 112, 15, pal::stoneD);
  a.Circ(CX, 112, 12, Cc(52, 110, 160));
  a.Circ(CX, 110, 8, Cc(84, 150, 196));
  a.R(CX - 17, 92, 4, 24, pal::timber);
  a.R(CX + 13, 92, 4, 24, pal::timber);
  a.R(CX - 20, 90, 40, 3, pal::timberD);
  a.Tri((float)(CX - 22), (float)90, (float)(CX + 22), (float)90, (float)CX, (float)76, pal::roofRed);
  a.Tri((float)CX, 76, (float)CX, 90, (float)(CX + 22), 90, pal::roofRedD);
  a.R(CX - 5, 96, 10, 2, pal::timberD);
}

void drawStall(Art& a, Color awning) {
  a.R(14, 118, 68, 6, pal::timber);
  a.R(14, 112, 68, 6, pal::timberL);
  for (int x = 16; x < 82; x += 11) a.R(x, 114, 6, 3, pal::gold);
  a.R(14, 112, 3, 12, pal::timberD);
  a.R(79, 112, 3, 12, pal::timberD);
  for (int x = 8; x < 88; x += 8) {
    Color c = ((x / 8) % 2 == 0) ? awning : pal::white;
    a.Tri((float)x, (float)100, (float)(x + 8), (float)100, (float)(x + 4), (float)92, c);
    a.R(x, 100, 8, 6, c);
  }
  a.R(8, 106, 80, 2, darken(awning, 0.7f));
  a.R(10, 92, 3, 20, pal::timberD);
  a.R(83, 92, 3, 20, pal::timberD);
  a.R(6, 88, 84, 4, darken(awning, 0.85f));
}

void drawCistern(Art& a) {
  a.Circ(CX, 114, 26, pal::stone);
  a.Circ(CX, 110, 22, pal::stoneD);
  a.Circ(CX, 110, 18, Cc(50, 104, 156));
  a.Circ(CX, 108, 14, Cc(78, 140, 190));
  a.Circ(CX, 106, 6, Cc(120, 176, 214));
  for (int k = 0; k < 8; ++k) a.R(CX - 26 + k * 7, 112, 4, 3, pal::stoneL);
}

void drawTrainingYard(Art& a) {
  a.Circ(CX, 118, 38, Cc(170, 148, 100));
  a.Circ(CX, 116, 34, Cc(190, 166, 112));
  for (int x = 12; x <= 84; x += 9) {
    a.R(x, 108, 2, 12, pal::timber);
    a.Tri((float)x, (float)106, (float)(x + 2), (float)106, (float)(x + 1), (float)100, pal::timberD);
  }
  for (int k = 0; k < 2; ++k) {
    int dx = 32 + k * 30;
    a.R(dx, 100, 3, 20, pal::timberD);
    a.R(dx - 8, 102, 19, 3, pal::timber);
    a.R(dx - 5, 105, 13, 12, Cc(200, 182, 140));
    a.Circ(dx + 1, 98, 5, Cc(214, 196, 154));
  }
}

void drawSprite(const std::string& name, Art& a, Rng& rng) {
  auto S = [&]() {
    Spec s;
    return s;
  };
  if (name == "house_small") {
    Spec s = S(); s.wall = pal::plaster; s.wallD = pal::plasterD; s.roof = pal::roofRed; s.roofD = pal::roofRedD; s.bw = 52; s.bh = 32; s.roofH = 18; s.winCols = 2; s.winRows = 1; s.chimney = true; drawGeneric(a, s, rng);
  } else if (name == "house_medium") {
    Spec s = S(); s.wall = pal::plaster; s.wallD = pal::plasterD; s.roof = pal::roofBrown; s.roofD = pal::roofBrownD; s.bw = 62; s.bh = 38; s.roofH = 20; s.winCols = 3; s.winRows = 2; s.chimney = true; drawGeneric(a, s, rng);
  } else if (name == "house_large") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofSlate; s.roofD = pal::roofSlateD; s.bw = 70; s.bh = 44; s.roofH = 22; s.winCols = 3; s.winRows = 2; s.chimney = true; s.bannerOn = true; s.banner = pal::blue; drawGeneric(a, s, rng);
  } else if (name == "tenement") {
    Spec s = S(); s.wall = pal::stoneD; s.wallD = pal::stoneD; s.wall = Cc(166, 152, 136); s.wallD = Cc(128, 116, 102); s.roof = pal::roofSlate; s.roofD = pal::roofSlateD; s.bw = 76; s.bh = 66; s.roofH = 16; s.winCols = 4; s.winRows = 4; s.chimney = true; s.sign = false; drawGeneric(a, s, rng);
  } else if (name == "farmhouse") {
    Spec s = S(); s.wall = pal::plaster; s.wallD = pal::plasterD; s.roof = Cc(176, 148, 92); s.roofD = Cc(136, 110, 64); s.roofStyle = 1; s.bw = 58; s.bh = 30; s.roofH = 20; s.winCols = 2; s.winRows = 1; s.chimney = true; drawGeneric(a, s, rng);
  } else if (name == "tavern") {
    Spec s = S(); s.wall = pal::plaster; s.wallD = pal::plasterD; s.roof = pal::roofRed; s.roofD = pal::roofRedD; s.bw = 70; s.bh = 40; s.roofH = 22; s.winCols = 3; s.winRows = 2; s.chimney = true; s.sign = true; drawGeneric(a, s, rng);
  } else if (name == "healer") {
    Spec s = S(); s.wall = pal::plasterL; s.wallD = pal::plasterD; s.roof = pal::roofGreen; s.roofD = pal::roofGreenD; s.bw = 50; s.bh = 34; s.roofH = 18; s.winCols = 2; s.winRows = 1; s.bannerOn = true; s.banner = pal::green; drawGeneric(a, s, rng);
  } else if (name == "temple") {
    Spec s = S(); s.wall = pal::stoneL; s.wallD = pal::stone; s.roof = pal::roofGold; s.roofD = pal::roofGoldD; s.bw = 66; s.bh = 44; s.roofH = 22; s.winCols = 3; s.winRows = 1; s.columns = 4; s.steps = true; s.flagOn = true; s.flag = pal::gold; drawGeneric(a, s, rng);
  } else if (name == "town_hall") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofSlate; s.roofD = pal::roofSlateD; s.bw = 86; s.bh = 48; s.roofH = 20; s.winCols = 4; s.winRows = 2; s.columns = 4; s.steps = true; s.flagOn = true; s.flag = pal::gold; s.bannerOn = true; s.banner = pal::blue; drawGeneric(a, s, rng);
  } else if (name == "courthouse" || name == "chancery") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = name == "courthouse" ? pal::roofBlue : pal::roofPurple; s.roofD = name == "courthouse" ? pal::roofBlueD : pal::roofPurpleD; s.bw = 70; s.bh = 42; s.roofH = 18; s.winCols = 3; s.winRows = 2; s.columns = 4; s.steps = true; s.bannerOn = true; s.banner = pal::blue; drawGeneric(a, s, rng);
  } else if (name == "guild_hall") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofPurple; s.roofD = pal::roofPurpleD; s.bw = 72; s.bh = 46; s.roofH = 22; s.winCols = 3; s.winRows = 2; s.bannerOn = true; s.banner = pal::gold; s.flagOn = true; s.flag = pal::red; drawGeneric(a, s, rng);
  } else if (name == "guild_hall_smith") {
    Spec s = S(); s.wall = Cc(146, 132, 122); s.wallD = pal::stoneD; s.roof = pal::roofRedD; s.roofD = Cc(84, 38, 32); s.bw = 72; s.bh = 44; s.roofH = 20; s.winCols = 3; s.winRows = 2; s.chimney = true; s.bannerOn = true; s.banner = pal::red; s.flagOn = true; s.flag = pal::red; drawGeneric(a, s, rng);
  } else if (name == "guild_hall_timber") {
    Spec s = S(); s.wall = pal::plaster; s.wallD = pal::plasterD; s.roof = pal::roofBrown; s.roofD = pal::roofBrownD; s.bw = 72; s.bh = 44; s.roofH = 22; s.winCols = 3; s.winRows = 2; s.bannerOn = true; s.banner = pal::green; s.flagOn = true; s.flag = pal::green; drawGeneric(a, s, rng);
  } else if (name == "forge") {
    Spec s = S(); s.wall = pal::stoneD; s.wallD = Cc(88, 82, 76); s.roof = pal::roofRedD; s.roofD = Cc(84, 38, 32); s.bw = 58; s.bh = 36; s.roofH = 18; s.winCols = 2; s.winRows = 1; s.chimney = true; s.bannerOn = true; s.banner = Cc(224, 140, 60); drawGeneric(a, s, rng);
    a.R(CX - 5, BASE - 12, 10, 12, pal::glow);
    a.R(CX - 5, BASE - 12, 10, 2, Cc(255, 210, 110));
  } else if (name == "grand_forge" || name == "crucible") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofRedD; s.roofD = Cc(84, 38, 32); s.bw = 78; s.bh = 48; s.roofH = 20; s.winCols = 3; s.winRows = 2; s.chimney = true; s.flagOn = true; s.flag = Cc(232, 120, 60); s.bannerOn = true; s.banner = pal::red; drawGeneric(a, s, rng);
    a.R(CX - 20, BASE - 40, 8, 16, pal::stoneD);  // second chimney
    a.R(CX - 6, BASE - 16, 12, 16, pal::glow);
    a.R(CX - 6, BASE - 16, 12, 3, Cc(255, 214, 120));
  } else if (name == "workshop") {
    Spec s = S(); s.wall = pal::plaster; s.wallD = pal::plasterD; s.roof = pal::roofBrown; s.roofD = pal::roofBrownD; s.roofStyle = 1; s.bw = 60; s.bh = 38; s.roofH = 18; s.winCols = 3; s.winRows = 1; s.chimney = true; drawGeneric(a, s, rng);
    a.R(CX - 26, BASE - 8, 12, 8, pal::timberL);
    a.R(CX - 24, BASE - 12, 8, 4, pal::timber);
  } else if (name == "sawmill" || name == "timber_yard") {
    Spec s = S(); s.wall = pal::timber; s.wallD = pal::timberD; s.roof = pal::roofBrown; s.roofD = pal::roofBrownD; s.roofStyle = 1; s.bw = 72; s.bh = 38; s.roofH = 20; s.winCols = 3; s.winRows = 1; s.trim = pal::plasterD; drawGeneric(a, s, rng);
    for (int k = 0; k < 3; ++k) {  // log pile
      a.Circ(18 + (k % 2) * 8, BASE - 5 - (k / 2) * 8, 5, pal::trunk);
      a.Circ(18 + (k % 2) * 8, BASE - 5 - (k / 2) * 8, 3, pal::timberL);
    }
  } else if (name == "granary" || name == "grange") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofBrown; s.roofD = pal::roofBrownD; s.roofStyle = 1; s.bw = 62; s.bh = 44; s.roofH = 20; s.winCols = 2; s.winRows = 1; s.bannerOn = true; s.banner = pal::gold; drawGeneric(a, s, rng);
    a.Circ(CX, BASE - 30, 8, pal::timber);
    a.Circ(CX, BASE - 30, 6, pal::gold);
  } else if (name == "windmill") {
    drawWindmill(a, rng);
  } else if (name == "wizard_tower") {
    drawTapered(a, Cc(152, 144, 176), Cc(110, 102, 136), pal::roofPurple, pal::roofPurpleD, 36, 28, 86, 26, 3, pal::glow, true, pal::gold, 0, pal::gold);
    a.Circ(CX, BASE - 62, 5, pal::glow);
    a.Circ(CX, BASE - 62, 3, Cc(255, 240, 180));
  } else if (name == "library") {
    Spec s = S(); s.wall = pal::stoneL; s.wallD = pal::stone; s.roof = pal::roofBlue; s.roofD = pal::roofBlueD; s.bw = 70; s.bh = 44; s.roofH = 18; s.winCols = 4; s.winRows = 2; s.columns = 4; s.steps = true; drawGeneric(a, s, rng);
  } else if (name == "academy") {
    Spec s = S(); s.wall = pal::stoneL; s.wallD = pal::stone; s.roof = pal::roofBlue; s.roofD = pal::roofBlueD; s.roofStyle = 4; s.bw = 80; s.bh = 46; s.roofH = 24; s.winCols = 4; s.winRows = 2; s.columns = 4; s.steps = true; s.flagOn = true; s.flag = pal::blue; drawGeneric(a, s, rng);
  } else if (name == "crypt") {
    Spec s = S(); s.wall = pal::stoneD; s.wallD = Cc(84, 80, 74); s.roof = pal::roofSlate; s.roofD = pal::roofSlateD; s.roofStyle = 2; s.bw = 60; s.bh = 26; s.roofH = 8; s.winCols = 2; s.winRows = 1; s.bars = true; drawGeneric(a, s, rng);
    a.R(CX - 3, BASE - 44, 6, 12, pal::stoneL);
    a.R(CX - 8, BASE - 40, 16, 5, pal::stoneL);
  } else if (name == "ossuary") {
    Spec s = S(); s.wall = Cc(128, 122, 106); s.wallD = Cc(96, 90, 78); s.roof = pal::roofBrown; s.roofD = pal::roofBrownD; s.bw = 60; s.bh = 34; s.roofH = 18; s.winCols = 2; s.winRows = 1; s.win = Cc(140, 190, 120); drawGeneric(a, s, rng);
    for (int k = 0; k < 3; ++k) a.Circ(CX - 18 + k * 18, BASE - 46, 4, pal::white);
  } else if (name == "dark_spire") {
    drawTapered(a, Cc(64, 60, 74), Cc(42, 40, 52), pal::roofBlack, pal::roofBlackD, 30, 16, 94, 28, 3, Cc(150, 200, 110), true, Cc(120, 170, 100), 0, pal::red);
    a.Circ(CX, BASE - 66, 4, Cc(200, 80, 70));
  } else if (name == "watchtower") {
    drawTapered(a, pal::stone, pal::stoneD, pal::roofSlate, pal::roofSlateD, 30, 24, 70, 10, 2, pal::glow, true, pal::red, 0, pal::gold);
  } else if (name == "citadel" || name == "watch_keep") {
    drawGeneric(a, [] {
      Spec s; s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofSlate; s.roofD = pal::roofSlateD; s.roofStyle = 2; s.bw = 78; s.bh = 62; s.roofH = 10; s.winCols = 4; s.winRows = 3; s.bars = true; s.flagOn = true; s.flag = pal::red; s.bannerOn = true; s.banner = pal::red; return s;
    }(), rng);
    drawTapered(a, pal::stone, pal::stoneD, pal::roofSlate, pal::roofSlateD, 22, 18, 78, 10, 2, pal::glow, false, pal::red, 0, pal::gold);  // central tower
    a.R(CX - 44, BASE - 48, 14, 48, pal::stone);
    a.R(CX - 44, BASE - 53, 16, 6, pal::roofSlate);
    a.R(CX + 30, BASE - 48, 14, 48, pal::stoneD);
    a.R(CX + 30, BASE - 53, 16, 6, pal::roofSlateD);
  } else if (name == "barracks") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofRed; s.roofD = pal::roofRedD; s.roofStyle = 2; s.bw = 80; s.bh = 40; s.roofH = 8; s.winCols = 4; s.winRows = 2; s.flagOn = true; s.flag = pal::red; s.steps = true; drawGeneric(a, s, rng);
  } else if (name == "armory") {
    Spec s = S(); s.wall = Cc(140, 134, 128); s.wallD = pal::stoneD; s.roof = pal::roofSlate; s.roofD = pal::roofSlateD; s.bw = 62; s.bh = 38; s.roofH = 18; s.winCols = 3; s.winRows = 1; s.bars = true; s.bannerOn = true; s.banner = pal::red; drawGeneric(a, s, rng);
  } else if (name == "watch_house") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofBlue; s.roofD = pal::roofBlueD; s.bw = 64; s.bh = 40; s.roofH = 20; s.winCols = 3; s.winRows = 2; s.bannerOn = true; s.banner = pal::blue; s.sign = true; drawGeneric(a, s, rng);
  } else if (name == "jail") {
    Spec s = S(); s.wall = pal::stoneD; s.wallD = Cc(86, 82, 76); s.roof = pal::roofSlate; s.roofD = pal::roofSlateD; s.roofStyle = 2; s.bw = 64; s.bh = 36; s.roofH = 8; s.winCols = 3; s.winRows = 2; s.bars = true; drawGeneric(a, s, rng);
  } else if (name == "fire_station") {
    Spec s = S(); s.wall = Cc(176, 160, 140); s.wallD = pal::stoneD; s.roof = pal::roofRed; s.roofD = pal::roofRedD; s.bw = 72; s.bh = 42; s.roofH = 20; s.winCols = 3; s.winRows = 2; s.chimney = true; s.bannerOn = true; s.banner = pal::red; drawGeneric(a, s, rng);
    a.R(CX - 12, BASE - 20, 24, 20, pal::roofRedD);
    a.R(CX - 10, BASE - 18, 20, 18, Cc(150, 60, 46));
    a.R(CX - 1, BASE - 18, 2, 18, Cc(110, 44, 34));
  } else if (name == "engine_house") {
    Spec s = S(); s.wall = pal::timber; s.wallD = pal::timberD; s.roof = pal::roofRed; s.roofD = pal::roofRedD; s.roofStyle = 1; s.bw = 68; s.bh = 40; s.roofH = 20; s.winCols = 3; s.winRows = 1; s.trim = pal::plasterD; drawGeneric(a, s, rng);
    a.Circ(CX + 22, BASE - 12, 7, pal::timberD);
    a.Circ(CX + 22, BASE - 12, 4, pal::gold);
  } else if (name == "lodge" || name == "grand_lodge") {
    Spec s = S(); s.wall = pal::timber; s.wallD = pal::timberD; s.roof = pal::roofGreen; s.roofD = pal::roofGreenD; s.roofStyle = 1; s.bw = name == "lodge" ? 68 : 80; s.bh = 40; s.roofH = 20; s.winCols = 3; s.winRows = 2; s.chimney = true; s.trim = pal::plasterD; s.bannerOn = true; s.banner = pal::green; drawGeneric(a, s, rng);
  } else if (name == "map_room") {
    Spec s = S(); s.wall = pal::plasterL; s.wallD = pal::plasterD; s.roof = pal::roofBlue; s.roofD = pal::roofBlueD; s.bw = 54; s.bh = 38; s.roofH = 18; s.winCols = 2; s.winRows = 1; s.sign = true; drawGeneric(a, s, rng);
  } else if (name == "adventurers_hall") {
    Spec s = S(); s.wall = pal::timber; s.wallD = pal::timberD; s.roof = pal::roofGold; s.roofD = pal::roofGoldD; s.bw = 76; s.bh = 46; s.roofH = 22; s.winCols = 3; s.winRows = 2; s.bannerOn = true; s.banner = pal::gold; s.flagOn = true; s.flag = pal::gold; s.trim = pal::plasterD; drawGeneric(a, s, rng);
    a.R(CX - 12, BASE - 44, 24, 5, pal::gold);  // shield sign
  } else if (name == "trophy_hall") {
    Spec s = S(); s.wall = pal::stone; s.wallD = pal::stoneD; s.roof = pal::roofGold; s.roofD = pal::roofGoldD; s.bw = 68; s.bh = 44; s.roofH = 20; s.winCols = 3; s.winRows = 2; s.bannerOn = true; s.banner = pal::gold; s.flagOn = true; s.flag = pal::gold; drawGeneric(a, s, rng);
  } else if (name == "training_yard") {
    drawTrainingYard(a);
  } else if (name == "cistern") {
    drawCistern(a);
  } else if (name == "well") {
    drawWell(a);
  } else if (name == "stall_red") {
    drawStall(a, pal::red);
  } else if (name == "stall_gold") {
    drawStall(a, pal::gold);
  } else if (name == "stall_green") {
    drawStall(a, pal::green);
  } else if (name == "dock") {
    drawDock(a);
  } else if (name == "ship") {
    drawShip(a);
  } else if (name == "lighthouse") {
    drawLighthouse(a, rng);
  } else if (name == "bubble") {
    // white speech bubble with a tail (tinted per conversation by the renderer)
    const Color white = Cc(255, 255, 255), edge = Cc(176, 182, 196);
    a.R(24, 22, 48, 62, edge); a.R(16, 30, 64, 46, edge);
    a.Circ(32, 36, 12, edge); a.Circ(64, 36, 12, edge); a.Circ(32, 70, 12, edge); a.Circ(64, 70, 12, edge);
    a.R(24, 24, 48, 58, white); a.R(18, 32, 60, 42, white);
    a.Circ(32, 36, 10, white); a.Circ(64, 36, 10, white); a.Circ(32, 70, 10, white); a.Circ(64, 70, 10, white);
    a.Tri(28, 80, 24, 104, 48, 81, edge);
    a.Tri(31, 78, 28, 98, 40, 79, white);
  } else if (name == "bubble_d1" || name == "bubble_d2" || name == "bubble_d3") {
    // typing dots inside the bubble: 1, 2 or 3 lit
    const int lit = (name == "bubble_d1") ? 1 : (name == "bubble_d2" ? 2 : 3);
    const Color on = Cc(42, 46, 60), off = Cc(178, 184, 198);
    for (int k = 0; k < 3; ++k) a.Circ(32 + k * 16, 54, 5, k < lit ? on : off);
  } else if (name == "bubble_mug") {  // a drink, please
    drawSprite("bubble", a, rng);
    const Color wood = Cc(150, 100, 54), band = Cc(84, 62, 44), foam = Cc(250, 240, 214), rim = Cc(214, 196, 158);
    a.R(58, 44, 13, 24, wood); a.R(58, 49, 8, 14, Cc(255, 255, 255));  // the handle
    a.R(30, 40, 30, 34, wood); a.R(30, 47, 30, 3, band); a.R(30, 66, 30, 3, band);
    for (int k = 0; k < 4; ++k) a.Circ(33 + k * 8, 38, 6, rim);
    for (int k = 0; k < 4; ++k) a.Circ(33 + k * 8, 38, 5, foam);
  } else if (name == "smoke1" || name == "smoke2") {
    const bool b = name == "smoke2";
    const Color lo = Cc(178, 180, 186), hi = Cc(214, 216, 220);
    if (!b) {
      a.Circ(48, 66, 22, lo); a.Circ(36, 78, 15, lo); a.Circ(60, 80, 14, lo); a.Circ(48, 62, 15, hi); a.Circ(44, 58, 8, Cc(226, 228, 232));
    } else {
      a.Circ(48, 58, 26, lo); a.Circ(32, 74, 18, lo); a.Circ(64, 76, 17, lo); a.Circ(48, 54, 17, hi); a.Circ(52, 48, 9, Cc(230, 232, 236)); a.Circ(28, 88, 10, lo);
    }
  } else {
    // fallback: small hut
    Spec s = S(); drawGeneric(a, s, rng);
  }
}

const char* kSpriteNames[] = {
    "house_small", "house_medium", "house_large", "tenement", "farmhouse", "tavern", "healer", "temple", "town_hall", "courthouse",
    "chancery", "guild_hall", "guild_hall_smith", "guild_hall_timber", "forge", "grand_forge", "workshop", "sawmill", "granary", "windmill",
    "wizard_tower", "library", "academy", "crypt", "ossuary", "dark_spire", "watchtower", "citadel", "barracks", "armory",
    "watch_house", "jail", "fire_station", "engine_house", "lodge", "map_room", "adventurers_hall", "trophy_hall", "training_yard", "cistern",
    "well", "stall_red", "stall_gold", "stall_green", "dock", "ship", "lighthouse", "smoke1", "smoke2",
    "bubble", "bubble_d1", "bubble_d2", "bubble_d3", "bubble_mug"};

}  // namespace

bool SpriteAtlas::build() {
  names_.clear();
  byName_.clear();
  infos_.clear();
  for (auto* n : kSpriteNames) names_.push_back(n);
  cols = 8;
  rows = ((int)names_.size() + cols - 1) / cols;
  slotW = 96;
  slotH = 128;
  Image atlas = GenImageColor(cols * slotW, rows * slotH, BLANK);
  for (size_t i = 0; i < names_.size(); ++i) {
    Art a;
    Rng rng = Rng::fromSeed(hash64(i * 7919 + 13), 3);
    drawSprite(names_[i], a, rng);
    int col = (int)(i % cols), row = (int)(i / cols);
    ImageDraw(&atlas, a.im, {0, 0, (float)slotW, (float)slotH}, {(float)col * slotW, (float)row * slotH, (float)slotW, (float)slotH}, WHITE);
    Rectangle bb = GetImageAlphaBorder(a.im, 2.0f);
    if (bb.width < 1 || bb.height < 1) bb = {0, 0, (float)slotW, (float)slotH};
    SpriteInfo si;
    si.uv = {(float)col * slotW + bb.x, (float)row * slotH + bb.y, bb.width, bb.height};
    si.w = bb.width;
    si.h = bb.height;
    si.aspect = bb.width / bb.height;
    byName_[names_[i]] = (int)i;
    infos_.push_back(si);
  }
  tex = LoadTextureFromImage(atlas);
  SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
  SetTextureWrap(tex, TEXTURE_WRAP_CLAMP);
  UnloadImage(atlas);
  return tex.id != 0;
}

void SpriteAtlas::unload() {
  if (tex.id) UnloadTexture(tex);
  tex = {};
  if (facadeTex.id) UnloadTexture(facadeTex);
  facadeTex = {};
}

// ---------------------------------------------------------------- building facade tiles

namespace {

constexpr int kTile = 256;

float vnoise(float x, float y, uint32_t seed) {
  const int xi = (int)std::floor(x), yi = (int)std::floor(y);
  float fx = x - (float)xi, fy = y - (float)yi;
  fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
  auto h = [&](int i, int j) { return hashFloat(i, j, seed); };
  return (h(xi, yi) * (1 - fx) + h(xi + 1, yi) * fx) * (1 - fy) + (h(xi, yi + 1) * (1 - fx) + h(xi + 1, yi + 1) * fx) * fy;
}

// Paints one wall tile at (ox, oy): wall sides, wall fronts (with a door) and flat colours. Positions are in
// 64ths of the tile, as laid out by the building meshes. Window panes get alpha 153, which the wall shader
// draws as dark glass by day and as lamplight by night.
void paintFacadeTile(Image& im, int ox, int oy, const std::string& name) {
  const uint32_t seed = (uint32_t)hash64((uint64_t)name.size() * 131 + (unsigned char)name[0] * 7 + (unsigned char)name[name.size() / 2]);
  const bool front = name.size() > 6 && name.compare(name.size() - 6, 6, "_front") == 0;
  const bool plain = name.size() > 6 && name.compare(name.size() - 6, 6, "_plain") == 0;  // no windows: beams, doors, footings
  const std::string style = front || plain ? name.substr(0, name.size() - 6) : name;
  enum { Smooth, Blocks, Bricks, Planks } pattern = Smooth;
  Vector3 base{214, 200, 172};
  int timber = 0;  // 1 frame, 2 frame and braces
  if (style == "stone") base = {152, 145, 133}, pattern = Blocks;
  else if (style == "darkstone") base = {104, 99, 93}, pattern = Blocks;
  else if (style == "arcane") base = {126, 118, 150}, pattern = Blocks;
  else if (style == "brick") base = {146, 94, 74}, pattern = Bricks;
  else if (style == "wood") base = {126, 100, 74}, pattern = Planks;
  else if (style == "plaster") base = {206, 192, 162}, timber = 1;
  else if (style == "timberframe") base = {212, 200, 172}, timber = 2;
  else if (style == "whitewash") base = {222, 216, 202};

  const Vector3 oak{92, 68, 49};
  auto grain = [&](float along, float across, uint32_t s) { return 0.74f + 0.34f * vnoise(across * 2.6f, along * 0.22f, s) + 0.12f * vnoise(across * 7.f, along * 0.6f, s + 1); };
  struct Beam { float x0, y0, x1, y1, w; };
  std::vector<Beam> beams;
  if (timber) beams = {{0, 2.2f, 64, 2.2f, 2.4f}, {0, 61.6f, 64, 61.6f, 2.6f}, {2.2f, 0, 2.2f, 64, 2.4f}, {61.8f, 0, 61.8f, 64, 2.4f}, {0, 32, 64, 32, 2.1f}, {32, 0, 32, 32, 1.7f}};
  if (timber == 2) for (const Beam& b : {Beam{5, 58, 29, 35, 1.8f}, Beam{59, 58, 35, 35, 1.8f}, Beam{4, 30, 8, 5, 1.4f}, Beam{60, 30, 56, 5, 1.4f}}) beams.push_back(b);
  struct Win { float x, y; };
  std::vector<Win> wins;
  if (front) wins = {{9, 10}, {43, 10}};
  else if (!plain) wins = {{10, 12}, {42, 12}};

  for (int py = 0; py < kTile; ++py)
    for (int px = 0; px < kTile; ++px) {
      const float x = ((float)px + 0.5f) * 64.f / kTile, y = ((float)py + 0.5f) * 64.f / kTile;
      const float fine = hashFloat(px, py, seed), blotch = vnoise(x * 0.11f, y * 0.11f, seed + 1), mid = vnoise(x * 0.6f, y * 0.6f, seed + 2);
      Vector3 c = base;
      float k = 1.f, alpha = 255.f;
      if (name == "flat") {
        const unsigned char g = (unsigned char)(238 + 12 * mid + 5 * fine);
        ImageDrawPixel(&im, ox + px, oy + py, {g, g, g, 255});
        continue;
      }
      if (name == "water") c = {62, 84, 88}, k = 0.8f + 0.4f * vnoise(x * 0.3f, y * 1.1f, seed);
      else if (name == "sail") c = {222, 212, 188}, k = (std::fmod(x, 12.f) < 0.5f ? 0.84f : 1.f) * (0.90f + 0.12f * blotch) * (((px / 2 + py / 2) & 1) ? 0.98f : 1.f);
      else if (pattern == Blocks) {
        const int row = (int)(y / 8.f);
        // courses of uneven stones; every row closes at the edge of the tile
        float left = 0, right = 64;
        int id = 0;
        for (float at = -20.f * hashFloat(row, 3, seed); at < 64.f; ++id) {
          const float wd = 11.f + 12.f * hashFloat(row, id, seed + 4);
          if (x < at + wd) { left = at, right = at + wd; break; }
          at += wd;
        }
        const float wob = 0.5f * (mid - 0.5f), ex = std::min(x - left, right - x) + wob, ey = std::min(y - row * 8.f, row * 8.f + 8.f - y) + wob, e = std::min(ex, ey);
        const float tone = hashFloat(row, id, seed + 5);
        k = 0.80f + 0.28f * tone + 0.16f * (mid - 0.5f) + 0.12f * (vnoise(x * 2.2f, y * 2.2f, seed + 6) - 0.5f) + 0.06f * (fine - 0.5f);
        c = {base.x + 10 * (tone - 0.4f), base.y + 4 * (tone - 0.5f), base.z - 10 * (tone - 0.6f)};
        if (e < 0.45f) k *= 0.52f;
        else if (e < 1.1f) k *= (y - row * 8.f < 4.f && ey < ex) || (x - left < right - x && ex < ey) ? 1.12f : 0.84f;  // lit from the upper left
        if (style == "arcane") {
          const float rx = std::fmod(x + 5.f * row, 16.f) - 8.f, ry = std::fmod(y, 16.f) - 8.f, ring = std::fabs(std::sqrt(rx * rx + ry * ry) - 3.4f);
          if ((ring < 0.3f || (std::fabs(rx) < 0.25f && std::fabs(ry) < 3.4f)) && hashFloat((int)(x / 16), (int)(y / 16), seed + 9) > 0.55f) c = {172, 200, 232}, k = 1.05f;
        }
      } else if (pattern == Bricks) {
        const int row = (int)(y / 4.f), col = (int)((x + (row & 1) * 4.f) / 8.f);
        const float ex = std::fmod(x + (row & 1) * 4.f, 8.f), ey = std::fmod(y, 4.f), e = std::min(std::min(ex, 8.f - ex), std::min(ey, 4.f - ey)) + 0.25f * (mid - 0.5f), tone = hashFloat(col % 8, row, seed + 5);
        k = 0.76f + 0.36f * tone + 0.18f * (mid - 0.5f) + 0.08f * (fine - 0.5f);
        c = {base.x + 16 * (tone - 0.5f), base.y, base.z};
        if (e < 0.36f) c = {150, 140, 124}, k = 0.78f + 0.15f * mid;
        else if (e < 0.7f) k *= ey < 2.f ? 1.10f : 0.86f;
      } else if (pattern == Planks) {
        const int col = (int)(x / 8.f);
        const float ex = std::fmod(x, 8.f), e = std::min(ex, 8.f - ex), tone = hashFloat(col, 2, seed + 5);
        k = grain(y, x + (float)col * 9.f, seed + 7) * (0.80f + 0.30f * tone);
        const float kx = ex - 2.f - 4.f * tone, ky = std::fmod(y + tone * 40.f, 34.f) - 17.f, knot = std::sqrt(kx * kx + ky * ky * 0.3f);
        if (knot < 1.1f) k *= 0.62f + 0.2f * knot;
        if (e < 0.32f) k *= 0.42f;
        else if (e < 0.7f) k *= ex < 4.f ? 1.10f : 0.86f;
        if (std::fabs(ex - 4.f) < 0.3f && (std::fabs(y - 4.f) < 0.3f || std::fabs(y - 60.f) < 0.3f)) k *= 0.35f;  // nails
      } else {  // plaster: trowelled, stained and cracked
        k = 0.88f + 0.16f * blotch + 0.08f * (mid - 0.5f) + 0.05f * (vnoise(x * 2.4f, y * 2.4f, seed + 6) - 0.5f) + 0.03f * (fine - 0.5f);
        if (std::fabs(vnoise(x * 0.16f + 9.f, y * 0.16f, seed + 8) - 0.5f) < 0.006f && blotch > 0.5f) k *= 0.80f;
        if (blotch + 0.3f * mid > 1.06f) c = {168, 140, 112};  // the daub shows where plaster has come off
      }
      if (!plain) {  // damp and dirt rise from the ground, rain leaves streaks
        k *= 1.f - 0.22f * std::clamp((y - 52.f) / 12.f + 0.5f * (mid - 0.5f), 0.f, 1.f);
        k *= 0.93f + 0.10f * vnoise(x * 0.9f, y * 0.06f, seed + 10);
      }
      auto wood = [&](float along, float across, float edge, uint32_t s) {
        c = oak;
        k = grain(along, across, s) * 1.02f;
        if (edge < 0.35f) k *= 0.60f;
      };
      for (size_t b = 0; b < beams.size(); ++b) {
        const Beam& q = beams[b];
        const float dx = q.x1 - q.x0, dy = q.y1 - q.y0, len = std::sqrt(dx * dx + dy * dy), t = ((x - q.x0) * dx + (y - q.y0) * dy) / len, d = ((x - q.x0) * dy - (y - q.y0) * dx) / len + 0.25f * (vnoise(t * 0.3f, (float)b, seed + 11) - 0.5f);
        if (t < -0.5f || t > len + 0.5f || std::fabs(d) > q.w + 0.5f) continue;
        if (std::fabs(d) > q.w) k *= 0.78f;  // a line of shadow beside the beam
        else wood(t, d + (float)b * 13.f, q.w - std::fabs(d), seed + 12);
      }
      for (const Win& v : wins) {
        const float u = x - v.x, t = y - v.y;  // the pane is 12 by 14
        if (u > -7.2f && u < 19.2f && t > -0.6f && t < 14.6f && (u < -1.8f || u > 13.8f)) {  // shutters
          const float su = u < 0 ? u + 7.2f : u - 13.8f, e = std::min(std::min(su, 5.4f - su), std::min(t + 0.6f, 14.6f - t));
          c = {104, 88, 66}, k = grain(t, su + v.x, seed + 13);
          if (e < 0.3f) k *= 0.5f;
          if (std::fabs(std::fmod(su, 1.8f)) < 0.14f) k *= 0.6f;
          if (std::fabs(t - 2.6f) < 0.6f || std::fabs(t - 11.4f) < 0.6f) c = {80, 66, 50}, k *= 1.05f;
        }
        if (u > -2.f && u < 14.f && t > -2.2f && t < 16.f) {
          if (u >= 0 && u < 12 && t >= 0 && t < 14) {
            // leaded panes in a wooden cross
            const float du = std::fabs(std::fmod(u + t + 20.f, 2.6f) - 1.3f), dv = std::fabs(std::fmod(u - t + 26.f, 2.6f) - 1.3f);
            if (std::fabs(u - 6.f) < 0.55f || std::fabs(t - 5.2f) < 0.45f) wood(t, u, 1.f, seed + 14);
            else if (du > 1.16f || dv > 1.16f) c = {62, 60, 58}, k = 1.f;
            else c = {250, 212, 136}, k = 0.82f + 0.22f * hashFloat((int)((u + t + 20.f) / 2.6f), (int)((u - t + 26.f) / 2.6f), seed + 15), alpha = 153.f;
            if (t < 0.8f && alpha > 200.f) k *= 0.7f;
          } else {
            wood(t < 0 || t > 14 ? u : t, (t < 0 || t > 14 ? t : u) + 30.f, std::min(std::min(u + 2.f, 14.f - u), std::min(t + 2.2f, 16.f - t)), seed + 16);
            if (t >= 14.f) k *= 1.25f;  // the sill catches the light
          }
        } else if (u > -2.f && u < 14.f && t >= 16.f && t < 17.2f) {
          k *= 0.72f;
        }
      }
      if (front) {  // the door, for the buildings one cannot enter
        const float u = x - 33.f, t = y - 38.f;
        if (std::fabs(u) < 11.f && t > 0) {
          const float au = std::fabs(u);
          if (au > 9.f || t < 2.f) wood(t < 2.f ? u : t, t < 2.f ? t : u, std::min(11.f - au, t), seed + 17);
          else {
            const float pl = std::fmod(u + 18.f, 3.f);
            c = {112, 80, 54}, k = grain(t, u + 50.f, seed + 18) * (pl < 0.25f ? 0.5f : 1.f);
            if (std::fabs(t - 6.f) < 0.7f || std::fabs(t - 20.f) < 0.7f) c = {66, 64, 66}, k = 0.9f + 0.2f * mid;
            const float hx = u - 6.4f, hy = t - 13.f, ring = std::sqrt(hx * hx + hy * hy);
            if (ring > 0.7f && ring < 1.3f) c = {58, 56, 58}, k = 1.f;
          }
        }
      }
      auto b = [&](float v) { return (unsigned char)std::clamp(v * k, 0.f, 255.f); };
      ImageDrawPixel(&im, ox + px, oy + py, {b(c.x), b(c.y), b(c.z), (unsigned char)alpha});
    }
}

}  // namespace

static const char* kFacadeTiles[32] = {
    "stone", "plaster", "timberframe", "brick", "whitewash", "wood", "darkstone", "arcane",
    "stone_front", "plaster_front", "timberframe_front", "brick_front", "whitewash_front", "wood_front", "darkstone_front", "arcane_front",
    "flat", "flat", "water", "sail", "wood_plain", "stone_plain", "flat", "flat",
    "flat", "flat", "flat", "flat", "flat", "flat", "flat", "flat"};

bool SpriteAtlas::buildFacades() {
  tile = kTile;
  tileCols = 8;
  tileRows = 4;
  const int across = tileCols * tile / signTile, signRows = (signs::kCount + across - 1) / across;
  Image im = GenImageColor(tileCols * tile, tileRows * tile + signRows * signTile, Cc(200, 200, 200));
  for (int i = 0; i < tileCols * tileRows; ++i) {
    int c = i % tileCols, r = i / tileCols;
    paintFacadeTile(im, c * tile, r * tile, kFacadeTiles[i]);
  }
  std::vector<std::thread> painters;
  for (int t = 0; t < 4; ++t)
    painters.emplace_back([&, t] {
      for (int i = t; i < signs::kCount; i += 4) paintSign(im, i % across * signTile, tileRows * tile + i / across * signTile, signTile, i);
    });
  for (auto& t : painters) t.join();
  facadeTex = loadTiledTexture(im, false);
  SetTextureFilter(facadeTex, TEXTURE_FILTER_ANISOTROPIC_4X);
  SetTextureWrap(facadeTex, TEXTURE_WRAP_CLAMP);
  return facadeTex.id != 0;
}

// A square of the texture, half a texel in from its edges.
static Rectangle texels(const Texture2D& t, int x, int y, int size) {
  const float w = (float)t.width, h = (float)t.height;
  return {((float)x + 0.5f) / w, ((float)y + 0.5f) / h, (float)(size - 1) / w, (float)(size - 1) / h};
}

Rectangle SpriteAtlas::tileUv(const std::string& name) const {
  for (int i = 0; i < tileCols * tileRows; ++i) {
    if (name == kFacadeTiles[i]) {
      int c = i % tileCols, r = i / tileCols;
      return texels(facadeTex, c * tile, r * tile, tile);
    }
  }
  return texels(facadeTex, 0, 0, tile);
}

Rectangle SpriteAtlas::signUv(int sign) const {
  const int across = tileCols * tile / signTile;
  return texels(facadeTex, sign % across * signTile, tileRows * tile + sign / across * signTile, signTile);
}

int SpriteAtlas::find(const std::string& name) const {
  auto it = byName_.find(name);
  return it == byName_.end() ? -1 : it->second;
}
