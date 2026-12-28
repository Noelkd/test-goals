#include "game/sprites.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/rng.h"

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

void drawTree(Art& a, const std::string& kind, Rng& rng) {
  if (kind == "tree_oak") {
    a.R(CX - 4, 92, 8, 32, pal::trunk);
    a.R(CX - 2, 92, 4, 32, pal::trunkD);
    a.LnEx(CX, 100, CX - 14, 86, 3, pal::trunk);
    a.LnEx(CX, 96, CX + 14, 84, 3, pal::trunk);
    a.Circ(CX - 16, 74, 17, pal::leaf1);
    a.Circ(CX + 16, 72, 18, pal::leaf1);
    a.Circ(CX, 58, 24, pal::leaf1);
    a.Circ(CX - 9, 66, 16, pal::leaf2);
    a.Circ(CX + 11, 60, 17, pal::leaf2);
    a.Circ(CX - 2, 46, 15, pal::leaf3);
    a.Circ(CX + 4, 58, 12, pal::leaf2);
    a.Speck(CX - 26, 34, 52, 50, rng, 260, pal::leaf3, 0.55f);
    a.Speck(CX - 26, 50, 52, 40, rng, 180, pal::leafD, 0.5f);
  } else if (kind == "tree_pine") {
    a.R(CX - 3, 98, 6, 26, pal::trunkD);
    for (int k = 0; k < 4; ++k) {
      int yb = 100 - k * 18, top = yb - 34, half = 26 - k * 5;
      a.Tri((float)(CX - half), (float)yb, (float)(CX + half), (float)yb, (float)CX, (float)top, k % 2 ? Cc(38, 82, 54) : Cc(44, 94, 60));
      a.Tri((float)CX, (float)top, (float)CX, (float)yb, (float)(CX + half), (float)yb, Cc(30, 66, 44));
    }
    a.Speck(CX - 24, 20, 48, 80, rng, 160, Cc(62, 118, 76), 0.5f);
  } else if (kind == "tree_birch") {
    a.R(CX - 3, 84, 6, 40, Cc(214, 206, 190));
    for (int k = 0; k < 5; ++k) a.R(CX - 3, 90 + k * 7, 6, 2, Cc(60, 56, 52));
    a.Circ(CX - 14, 70, 16, Cc(126, 156, 84));
    a.Circ(CX + 14, 66, 17, Cc(126, 156, 84));
    a.Circ(CX, 52, 22, Cc(146, 174, 96));
    a.Circ(CX - 6, 60, 14, Cc(160, 186, 104));
    a.Circ(CX + 8, 44, 14, Cc(170, 194, 112));
    a.Speck(CX - 26, 28, 52, 56, rng, 220, Cc(190, 208, 128), 0.5f);
    a.Speck(CX - 26, 44, 52, 40, rng, 140, Cc(92, 122, 66), 0.5f);
  } else if (kind == "tree_dead") {
    a.R(CX - 4, 74, 8, 50, Cc(86, 76, 68));
    a.R(CX - 2, 74, 4, 50, Cc(62, 54, 48));
    a.LnEx(CX, 92, CX - 22, 70, 4, Cc(86, 76, 68));
    a.LnEx(CX, 84, CX + 20, 62, 4, Cc(86, 76, 68));
    a.LnEx(CX - 16, 76, CX - 26, 56, 3, Cc(86, 76, 68));
    a.LnEx(CX + 14, 68, CX + 28, 50, 3, Cc(86, 76, 68));
    a.LnEx(CX, 76, CX + 6, 50, 3, Cc(86, 76, 68));
    a.LnEx(CX - 6, 68, CX - 4, 56, 2, Cc(62, 54, 48));
  } else {  // bush
    a.Circ(CX - 10, 112, 11, pal::leaf1);
    a.Circ(CX + 10, 112, 12, pal::leaf2);
    a.Circ(CX, 104, 14, pal::leaf2);
    a.Circ(CX - 4, 104, 8, pal::leaf3);
    a.Speck(CX - 22, 92, 44, 30, rng, 90, pal::leaf3, 0.5f);
  }
}

// The tool of a trade: carried at the side, raised (frame 0) or in use (frame 1).
template <class F>
void drawTool(F&& Bx, const std::string& tool, int frame) {
  const Color steel = Cc(158, 164, 174), wood = pal::timberL, dark = pal::timberD, spark = Cc(255, 226, 120), paper = Cc(236, 224, 190);
  const bool up = frame == 0, down = frame == 1;
  if (tool == "tools") {
    if (up) { Bx(15, 36, 1, 11, wood); Bx(13, 47, 5, 3, steel); }
    else if (down) { Bx(15, 23, 1, 11, wood); Bx(13, 20, 5, 3, steel); Bx(12, 18, 1, 1, spark); Bx(18, 19, 1, 1, spark); }
    else { Bx(15, 10, 1, 20, wood); Bx(13, 29, 5, 3, steel); }
  } else if (tool == "knives") {
    const int y = up ? 34 : (down ? 21 : 14);
    Bx(15, y, 1, 3, dark); Bx(15, y + 3, 1, 7, steel);
    if (down) Bx(11, 20, 8, 1, wood);
  } else if (tool == "needles") {
    Bx(10, up ? 22 : 20, 7, 6, Cc(222, 206, 180)); Bx(10, up ? 22 : 20, 7, 1, Cc(180, 150, 120));
    Bx(up ? 17 : 14, up ? 33 : 24, 1, 3, steel);
  } else if (tool == "spindle") {
    Bx(15, 20, 1, 24, wood); Bx(14, 38, 3, 7, Cc(236, 230, 214)); Bx(down ? 18 : 17, down ? 10 : 18, 1, down ? 20 : 12, Cc(236, 230, 214)); Bx(down ? 17 : 16, down ? 8 : 16, 3, 3, dark);
  } else if (tool == "loom") {
    if (frame < 0) { Bx(14, 14, 3, 12, Cc(206, 190, 160)); Bx(14, 26, 3, 1, dark); }
    else {
      Bx(12, 4, 1, 34, dark); Bx(20, 4, 1, 34, dark); Bx(12, 37, 9, 1, dark);
      Bx(13, 8, 7, 29, Cc(214, 204, 180)); Bx(13, 8, 7, 9, Cc(140, 112, 160)); Bx(up ? 13 : 18, 18, 2, 1, wood);
    }
  } else if (tool == "nets") {
    Bx(15, 8, 1, 40, wood);
    const int y = down ? 4 : 40;
    for (int k = 0; k < 4; ++k) { Bx(15 + k * 2, y, 1, 9, Cc(190, 186, 170)); Bx(15, y + k * 3, 8, 1, Cc(190, 186, 170)); }
    if (down) Bx(18, y + 4, 3, 2, Cc(120, 170, 200));
  } else if (tool == "cauldron") {
    if (frame < 0) { Bx(13, 8, 6, 6, Cc(60, 58, 62)); Bx(13, 14, 1, 4, steel); Bx(18, 14, 1, 4, steel); }
    else {
      Bx(12, 3, 9, 8, Cc(60, 58, 62)); Bx(11, 11, 11, 1, Cc(90, 88, 92)); Bx(13, 0, 2, 3, Cc(232, 130, 60)); Bx(17, 0, 2, 3, Cc(250, 190, 80));
      Bx(up ? 15 : 18, 11, 1, 16, wood); Bx(up ? 14 : 17, up ? 30 : 32, 2, 2, Cc(220, 224, 230));
    }
  } else if (tool == "books") {
    const int y = frame < 0 ? 20 : 24;
    Bx(11, y, 7, 6, Cc(126, 60, 54)); Bx(12, y + 1, 5, 4, paper); Bx(14, y, 1, 6, Cc(90, 40, 40));
    if (down) Bx(15, y + 7, 2, 1, spark);
  } else if (tool == "quills") {
    const int y = frame < 0 ? 20 : 22;
    Bx(11, y, 6, 7, paper); Bx(12, y + 4, 4, 1, Cc(90, 84, 80)); Bx(12, y + 2, 3, 1, Cc(90, 84, 80));
    Bx(down ? 16 : 14, y + 5, 1, 6, Cc(248, 248, 252));
  } else if (tool == "instruments") {
    Bx(9, 20, 6, 7, Cc(178, 112, 58)); Bx(11, 22, 2, 2, Cc(60, 40, 30)); Bx(15, 25, 5, 2, dark);
    if (frame >= 0) { Bx(up ? 17 : 19, up ? 38 : 34, 1, 4, pal::gold); Bx(up ? 16 : 18, up ? 38 : 34, 1, 1, pal::gold); }
  } else if (tool == "boats") {
    Bx(15, 4, 1, 40, wood); Bx(14, down ? 0 : 2, 3, 8, dark);
    if (down) { Bx(12, 0, 2, 1, Cc(150, 200, 240)); Bx(18, 1, 2, 1, Cc(150, 200, 240)); }
  } else if (tool == "carts") {
    Bx(13, 12, 9, 6, wood); Bx(13, 18, 9, 1, dark); Bx(17, 6, 4, 4, dark); Bx(18, 7, 2, 2, wood); Bx(14, 19, 6, down ? 3 : 4, Cc(200, 180, 130));
  } else if (tool == "sacks") {
    Bx(12, frame < 0 ? 26 : 28, 7, 10, Cc(196, 172, 124)); Bx(14, frame < 0 ? 36 : 38, 3, 2, Cc(150, 126, 84));
    if (down) Bx(14, 24, 1, 3, Cc(230, 214, 170));
  } else if (tool == "barrels") {
    Bx(13, 9, 6, 8, wood); Bx(13, 11, 6, 1, steel); Bx(13, 15, 6, 1, steel); if (down) Bx(15, 6, 1, 3, Cc(150, 200, 240));
  } else if (tool == "baskets") {
    Bx(12, 14, 8, 5, Cc(184, 146, 84)); Bx(13, 19, 6, 2, up ? Cc(200, 90, 70) : Cc(150, 180, 90)); Bx(12, 21, 1, 3, Cc(150, 116, 66)); Bx(19, 21, 1, 3, Cc(150, 116, 66));
  } else if (tool == "cards") {
    Bx(12, 24, 4, 4, wood); Bx(up ? 17 : 15, 25, 4, 4, dark); Bx(13, 28, 6, 1, Cc(236, 230, 214));
  } else if (tool == "bows") {
    Bx(16, 14, 1, 26, wood); Bx(15, 12, 1, 2, wood); Bx(15, 40, 1, 2, wood); Bx(up ? 13 : 15, 14, 1, 26, Cc(230, 228, 220)); if (up) Bx(13, 27, 8, 1, steel);
  } else if (tool == "weapons") {
    if (up) { Bx(15, 36, 1, 14, steel); Bx(14, 34, 3, 2, dark); }
    else { Bx(15, 20, 1, 16, steel); Bx(14, 19, 3, 2, dark); }
  } else if (tool == "rope") {
    Bx(12, 18, 6, 7, Cc(190, 160, 110)); Bx(14, 20, 2, 3, dark); if (frame >= 0) Bx(15, up ? 25 : 8, 1, 12, Cc(190, 160, 110));
  } else if (tool == "dyestuff") {
    Bx(15, up ? 34 : 22, 1, 9, wood); Bx(14, up ? 43 : 31, 3, 3, up ? Cc(196, 70, 70) : Cc(70, 110, 190)); Bx(12, 8, 5, 5, Cc(120, 90, 150));
  } else if (tool == "horses") {
    Bx(15, 18, 1, 16, dark); Bx(16, 18, 4, 1, Cc(150, 116, 66)); Bx(20, 12, 1, 7, Cc(150, 116, 66));
  } else if (tool == "lanterns") {
    Bx(14, up ? 34 : 14, 4, 6, dark); Bx(15, up ? 35 : 15, 2, 4, spark);
  } else if (frame >= 0) {  // bare hands: gestures
    Bx(up ? 15 : 17, up ? 38 : 24, 2, 2, pal::gold);
  }
}

void drawNpc(Art& a, const std::string& job, int workFrame = -1, const NpcLook* look = nullptr) {
  // 2-px pixel blocks; figure is 16 blocks wide and 46 tall, feet at BASE.
  const int u = 2;
  auto Bx = [&](int x, int y, int w, int h, Color c) { a.R(CX + (x - 8) * u, BASE - (y + h) * u, w * u, h * u, c); };
  Color tunic = Cc(120, 140, 90), legs = Cc(74, 66, 60), skin = Cc(226, 184, 146), hair = Cc(92, 62, 40), hat = Cc(150, 130, 90), accent = pal::gold;
  bool hatOn = true, dressRobe = false, apron = false, cape = false;
  if (job == "farm") { tunic = Cc(120, 150, 84); hat = Cc(214, 184, 112); legs = Cc(96, 82, 60); }
  else if (job == "blacksmith") { tunic = Cc(96, 78, 66); hat = Cc(60, 54, 52); legs = Cc(56, 52, 50); apron = true; accent = Cc(214, 150, 70); }
  else if (job == "carpenter") { tunic = Cc(150, 118, 78); hat = Cc(112, 78, 50); legs = Cc(84, 66, 48); apron = true; accent = Cc(170, 140, 96); }
  else if (job == "wizard") { tunic = Cc(92, 76, 158); hat = Cc(76, 62, 140); dressRobe = true; legs = Cc(76, 62, 140); accent = Cc(180, 200, 255); }
  else if (job == "necromancer") { tunic = Cc(58, 66, 54); hat = Cc(40, 44, 40); dressRobe = true; legs = Cc(40, 44, 40); accent = Cc(140, 190, 110); }
  else if (job == "explorer") { tunic = Cc(70, 128, 110); hat = Cc(96, 84, 54); legs = Cc(84, 72, 54); cape = true; accent = Cc(190, 160, 90); }
  else if (job == "adventurer") { tunic = Cc(150, 104, 62); hat = Cc(176, 180, 188); legs = Cc(70, 62, 56); accent = Cc(212, 216, 224); }
  else if (job == "government") { tunic = Cc(184, 164, 96); hat = Cc(70, 60, 48); legs = Cc(70, 62, 56); accent = Cc(240, 226, 180); }
  else if (job == "army") { tunic = Cc(150, 62, 54); hat = Cc(150, 154, 162); legs = Cc(64, 58, 54); accent = Cc(190, 194, 202); }
  else if (job == "police") { tunic = Cc(64, 92, 150); hat = Cc(48, 64, 110); legs = Cc(50, 52, 62); accent = Cc(200, 206, 216); }
  else if (job == "fire") { tunic = Cc(186, 84, 54); hat = Cc(200, 168, 72); legs = Cc(60, 52, 50); accent = Cc(230, 200, 110); }
  else if (job == "player") { tunic = Cc(52, 104, 132); hat = Cc(60, 46, 36); legs = Cc(70, 60, 52); cape = true; accent = Cc(232, 196, 120); }

  int hatStyle = 0;
  if (look) {
    const uint64_t h = hash64(std::hash<std::string>{}(look->id));
    const float shade = 0.80f + 0.36f * (float)(h & 255u) / 255.f;
    auto sh = [&](unsigned char v) { return (int)std::min(255.f, (float)v * shade); };
    tunic = Cc(sh(look->cloth.r), sh(look->cloth.g), sh(look->cloth.b));
    static const unsigned char kLegs[6][3] = {{74, 66, 60}, {96, 82, 60}, {60, 58, 66}, {88, 62, 50}, {64, 74, 62}, {104, 92, 78}};
    static const unsigned char kHats[7][3] = {{206, 190, 160}, {112, 78, 50}, {60, 54, 52}, {150, 62, 54}, {70, 92, 120}, {92, 112, 70}, {214, 184, 112}};
    static const unsigned char kHair[5][3] = {{92, 62, 40}, {54, 42, 36}, {150, 104, 58}, {196, 160, 96}, {150, 146, 142}};
    const unsigned char* l = kLegs[(h >> 8) % 6];
    const unsigned char* t = kHats[(h >> 16) % 7];
    const unsigned char* k = kHair[(h >> 24) % 5];
    legs = Cc(l[0], l[1], l[2]);
    hat = Cc(t[0], t[1], t[2]);
    hair = Cc(k[0], k[1], k[2]);
    hatStyle = 1 + (int)((h >> 32) % 5);  // cap, straw, hood, coif, bare
    if (look->guild == "farm" || (look->outdoors && hatStyle == 5)) { hatStyle = 2; hat = Cc(214, 184, 112); }
    dressRobe = ((h >> 40) % 5) < 2 || look->guild == "clergy" || look->guild == "lawyers" || look->guild == "physicians";
    apron = !dressRobe && (look->tool == "tools" || look->tool == "knives" || look->tool == "cauldron");
    if (look->guild == "clergy") hatStyle = look->tool == "quills" ? 5 : 3, hat = darken(tunic, 0.8f);
  }

  // legs / robe
  if (dressRobe) {
    Bx(3, 0, 10, 20, tunic);
    Bx(3, 0, 10, 2, darken(tunic, 0.7f));
    Bx(4, 0, 3, 14, darken(tunic, 0.85f));
    Bx(9, 0, 3, 14, darken(tunic, 0.75f));
  } else {
    Bx(4, 0, 3, 16, legs);
    Bx(9, 0, 3, 16, legs);
    Bx(4, 0, 3, 3, Cc(52, 42, 34));
    Bx(9, 0, 3, 3, Cc(52, 42, 34));
  }
  // torso
  Bx(3, 16, 10, 17, tunic);
  Bx(3, 16, 3, 17, darken(tunic, 0.86f));
  Bx(10, 16, 3, 17, darken(tunic, 0.8f));
  Bx(3, 19, 10, 2, darken(tunic, 0.6f));  // belt
  Bx(7, 19, 2, 2, accent);
  if (apron) {
    Bx(6, 15, 4, 15, Cc(64, 48, 38));
    Bx(6, 26, 4, 3, Cc(46, 34, 28));
  }
  if (cape) {
    Bx(1, 14, 3, 22, darken(tunic, 0.66f));
    Bx(12, 14, 3, 22, darken(tunic, 0.66f));
  }
  // arms (a working figure swings the tool arm: frame 0 raised, frame 1 forward/down)
  Bx(1, 18, 2, 12, tunic);
  Bx(1, 16, 2, 2, skin);
  if (workFrame == 0) {
    Bx(13, 28, 2, 10, darken(tunic, 0.86f));
    Bx(14, 38, 2, 2, darken(skin, 0.9f));
  } else if (workFrame == 1) {
    Bx(13, 21, 4, 2, darken(tunic, 0.86f));
    Bx(17, 21, 2, 2, darken(skin, 0.9f));
  } else {
    Bx(13, 18, 2, 12, darken(tunic, 0.86f));
    Bx(13, 16, 2, 2, darken(skin, 0.9f));
  }
  // head
  Bx(4, 34, 8, 9, skin);
  Bx(11, 34, 1, 9, darken(skin, 0.86f));
  Bx(5, 37, 1, 1, Cc(40, 34, 32));
  Bx(8, 37, 1, 1, Cc(40, 34, 32));
  Bx(6, 40, 4, 1, darken(skin, 0.7f));
  Bx(4, 41, 8, 2, hair);
  Bx(3, 36, 1, 6, hair);
  // hats
  if (look) {
    if (hatStyle == 1) { Bx(3, 42, 10, 3, hat); Bx(2, 42, 12, 1, darken(hat, 0.7f)); }
    else if (hatStyle == 2) { Bx(1, 43, 14, 2, hat); Bx(4, 43, 8, 4, darken(hat, 0.92f)); }
    else if (hatStyle == 3) { Bx(3, 41, 10, 5, hat); Bx(2, 33, 2, 11, hat); Bx(12, 33, 2, 11, darken(hat, 0.85f)); }
    else if (hatStyle == 4) { Bx(3, 41, 10, 4, Cc(236, 230, 218)); Bx(3, 35, 1, 7, Cc(220, 212, 198)); Bx(12, 35, 1, 7, Cc(206, 198, 184)); }
    else { Bx(3, 41, 10, 4, hair); Bx(12, 35, 1, 7, hair); }
  } else if (hatOn) {
    if (job == "wizard") {
      Bx(3, 43, 10, 2, hat);
      a.Tri((float)(CX - 12), (float)(BASE - 45 * u), (float)(CX + 12), (float)(BASE - 45 * u), (float)(CX + 3), (float)(BASE - 58 * u), hat);
      a.Tri((float)CX + 3, (float)(BASE - 58 * u), (float)CX + 3, (float)(BASE - 45 * u), (float)(CX + 12), (float)(BASE - 45 * u), darken(hat, 0.8f));
      Bx(7, 48, 2, 2, accent);
    } else if (job == "farm") {
      Bx(1, 43, 14, 2, hat);
      Bx(4, 43, 8, 4, darken(hat, 0.92f));
      Bx(4, 46, 8, 1, accent);
    } else if (job == "necromancer" || job == "explorer" || job == "police" || job == "fire") {
      Bx(3, 42, 10, 4, hat);
      Bx(2, 42, 2, 8, hat);
      Bx(12, 42, 2, 8, darken(hat, 0.85f));
      Bx(3, 45, 10, 1, accent);
    } else if (job == "army" || job == "adventurer") {
      Bx(3, 42, 10, 4, hat);
      Bx(7, 45, 2, 3, accent);
      Bx(3, 45, 10, 1, darken(hat, 0.7f));
    } else {
      Bx(3, 42, 10, 3, hat);
      Bx(2, 42, 12, 1, darken(hat, 0.7f));
    }
  }
  if (look) {
    drawTool(Bx, look->tool, workFrame);
    return;
  }
  // work pose: the tool moves between the two frames, with sparks/dust on the down stroke
  if (workFrame >= 0) {
    const Color steel = Cc(158, 164, 174), wood = pal::timberL, spark = Cc(255, 226, 120), dust = Cc(206, 184, 140);
    if (job == "blacksmith") {
      if (workFrame == 0) { Bx(15, 36, 1, 12, wood); Bx(13, 48, 5, 3, steel); }
      else { Bx(15, 22, 1, 14, wood); Bx(12, 21, 5, 3, steel); Bx(11, 18, 1, 1, spark); Bx(17, 19, 1, 1, spark); Bx(14, 17, 1, 1, pal::gold); Bx(19, 17, 1, 1, spark); }
    } else if (job == "farm") {
      if (workFrame == 0) { Bx(15, 34, 1, 14, wood); Bx(13, 48, 5, 1, steel); }
      else { Bx(15, 14, 1, 18, wood); Bx(13, 13, 5, 1, steel); Bx(12, 11, 1, 1, dust); Bx(17, 12, 1, 1, dust); Bx(19, 10, 1, 1, dust); }
    } else if (job == "carpenter") {
      if (workFrame == 0) { Bx(15, 34, 1, 12, wood); Bx(13, 46, 5, 2, steel); Bx(9, 24, 8, 2, Cc(150, 116, 78)); }
      else { Bx(15, 24, 1, 10, wood); Bx(11, 22, 5, 2, steel); Bx(10, 20, 8, 2, Cc(150, 116, 78)); Bx(12, 19, 1, 1, dust); Bx(16, 19, 1, 1, dust); Bx(18, 20, 1, 1, dust); }
    } else if (job == "wizard" || job == "necromancer") {
      Bx(15, 8, 1, 40, Cc(104, 78, 54));
      if (workFrame == 0) { Bx(14, 47, 3, 3, accent); Bx(13, 48, 1, 1, accent); Bx(17, 48, 1, 1, accent); Bx(15, 50, 1, 1, accent); }
      else { Bx(14, 47, 3, 3, pal::gold); Bx(12, 44, 1, 1, accent); Bx(18, 43, 1, 1, accent); Bx(14, 52, 1, 1, accent); Bx(16, 41, 1, 1, accent); }
    } else if (job == "army" || job == "police") {
      if (workFrame == 0) { Bx(15, 36, 1, 14, steel); Bx(14, 34, 3, 2, pal::timberD); }
      else { Bx(15, 22, 1, 14, steel); Bx(14, 20, 3, 2, pal::timberD); Bx(18, 24, 1, 1, spark); Bx(19, 28, 1, 1, spark); }
    } else if (job == "fire") {
      if (workFrame == 0) { Bx(15, 32, 1, 12, wood); Bx(13, 42, 4, 3, Cc(140, 146, 156)); }
      else { Bx(15, 24, 1, 10, wood); Bx(14, 25, 4, 3, Cc(140, 146, 156)); Bx(13, 21, 1, 1, Cc(150, 200, 240)); Bx(17, 20, 1, 1, Cc(150, 200, 240)); Bx(15, 18, 1, 1, Cc(150, 200, 240)); Bx(19, 22, 1, 1, Cc(150, 200, 240)); }
    } else if (job == "government") {
      if (workFrame == 0) { Bx(14, 32, 3, 4, Cc(236, 224, 190)); }
      else { Bx(14, 24, 3, 4, Cc(236, 224, 190)); Bx(16, 27, 1, 3, Cc(60, 50, 44)); }
    } else if (job == "explorer" || job == "adventurer") {
      if (workFrame == 0) { Bx(15, 36, 1, 12, wood); Bx(13, 48, 5, 2, steel); }
      else { Bx(15, 24, 1, 12, wood); Bx(12, 22, 5, 2, steel); Bx(11, 19, 1, 1, spark); Bx(17, 20, 1, 1, spark); Bx(19, 18, 1, 1, dust); }
    }
    return;
  }
  // tools
  if (job == "wizard" || job == "necromancer") {
    Bx(15, 6, 1, 38, Cc(104, 78, 54));
    Bx(14, 43, 3, 3, accent);
  } else if (job == "adventurer" || job == "player" || job == "army" || job == "police") {
    Bx(15, 20, 1, 18, accent);
    Bx(14, 19, 3, 2, pal::timberD);
  } else if (job == "blacksmith") {
    Bx(14, 8, 1, 30, pal::timberL);
    Bx(13, 37, 4, 3, Cc(140, 144, 152));
  } else if (job == "farm") {
    Bx(15, 10, 1, 34, pal::timberL);
    Bx(13, 42, 5, 1, Cc(170, 174, 180));
  } else if (job == "carpenter") {
    Bx(15, 14, 1, 28, pal::timberL);
    Bx(13, 40, 4, 3, Cc(170, 174, 180));
  } else if (job == "government") {
    Bx(14, 24, 3, 4, Cc(236, 224, 190));
  } else if (job == "explorer") {
    Bx(0, 20, 2, 10, Cc(120, 96, 62));
  } else if (job == "fire") {
    Bx(15, 30, 1, 14, pal::timberL);
    Bx(14, 28, 3, 3, Cc(190, 194, 202));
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
  } else if (name.rfind("tree_", 0) == 0 || name == "bush") {
    drawTree(a, name, rng);
  } else if (name.rfind("npc_", 0) == 0) {
    std::string job = name.substr(4);
    int workFrame = -1;
    size_t wpos = job.rfind("_w");
    if (wpos != std::string::npos && wpos + 2 < job.size()) {
      workFrame = job[wpos + 2] - '1';
      job = job.substr(0, wpos);
    }
    drawNpc(a, job, workFrame);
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
    "well", "stall_red", "stall_gold", "stall_green", "dock", "ship", "lighthouse", "tree_oak", "tree_pine", "tree_birch",
    "tree_dead", "bush", "npc_player", "npc_farm", "npc_blacksmith", "npc_carpenter", "npc_wizard", "npc_necromancer", "npc_explorer", "npc_adventurer",
    "npc_government", "npc_army", "npc_police", "npc_fire",
    "npc_farm_w1", "npc_farm_w2", "npc_blacksmith_w1", "npc_blacksmith_w2", "npc_carpenter_w1", "npc_carpenter_w2",
    "npc_wizard_w1", "npc_wizard_w2", "npc_necromancer_w1", "npc_necromancer_w2", "npc_explorer_w1", "npc_explorer_w2",
    "npc_adventurer_w1", "npc_adventurer_w2", "npc_government_w1", "npc_government_w2", "npc_army_w1", "npc_army_w2",
    "npc_police_w1", "npc_police_w2", "npc_fire_w1", "npc_fire_w2", "smoke1", "smoke2",
    "bubble", "bubble_d1", "bubble_d2", "bubble_d3"};

}  // namespace

bool SpriteAtlas::build(const std::vector<NpcLook>& looks) {
  names_.clear();
  byName_.clear();
  infos_.clear();
  for (auto* n : kSpriteNames) names_.push_back(n);
  const size_t firstLook = names_.size();
  for (auto& l : looks)
    for (const char* f : {"", "_w1", "_w2"}) names_.push_back("occ_" + l.id + f);
  // close to square, so that hundreds of trades still fit a 4096-pixel texture
  cols = std::clamp((int)std::ceil(std::sqrt((double)names_.size() * 128.0 / 96.0)), 8, 42);
  rows = ((int)names_.size() + cols - 1) / cols;
  slotW = 96;
  slotH = 128;
  Image atlas = GenImageColor(cols * slotW, rows * slotH, BLANK);
  for (size_t i = 0; i < names_.size(); ++i) {
    Art a;
    Rng rng = Rng::fromSeed(hash64(i * 7919 + 13), 3);
    if (i >= firstLook) drawNpc(a, "", (int)((i - firstLook) % 3) - 1, &looks[(i - firstLook) / 3]);
    else drawSprite(names_[i], a, rng);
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

// Paints one 64x64 tile at (ox, oy): wall sides, wall fronts (with a door), roof shingles and flat colours.
void paintFacadeTile(Image& im, int ox, int oy, const std::string& name) {
  auto R = [&](int x, int y, int w, int h, Color c) {
    if (x + w > 64) w = 64 - x;
    if (y + h > 64) h = 64 - y;
    if (w > 0 && h > 0) ImageDrawRectangle(&im, ox + x, oy + y, w, h, c);
  };
  auto P = [&](int x, int y, Color c) { ImageDrawPixel(&im, ox + x, oy + y, c); };
  Rng rng = Rng::fromSeed(hash64(std::hash<std::string>{}(name)), 5);
  if (name == "flat") {
    R(0, 0, 64, 64, Cc(250, 250, 250));
    return;
  }
  if (name == "water") {
    for (int y = 0; y < 64; ++y) R(0, y, 64, 1, Cc(70 - y / 4, 130 - y / 5, 180 - y / 6));
    for (int k = 0; k < 26; ++k) P((int)(rng.next() % 64), (int)(rng.next() % 64), Cc(150, 200, 230));
    return;
  }
  if (name == "sail") {
    R(0, 0, 64, 64, Cc(236, 230, 214));
    for (int x = 0; x < 64; x += 12) R(x, 0, 1, 64, Cc(196, 188, 170));
    for (int y = 8; y < 64; y += 22) R(0, y, 64, 2, Cc(206, 198, 180));
    return;
  }
  if (name == "shingle") {
    // greyscale shingles, tinted by vertex colour on the 3D roofs
    R(0, 0, 64, 64, Cc(205, 205, 205));
    for (int row = 0; row < 8; ++row) {
      int y = row * 8;
      for (int x = ((row & 1) ? 0 : 8) - 8; x < 64; x += 16) {
        int shade = 186 + (int)(rng.next() % 34);
        R(x + 1, y, 14, 7, Cc(shade, shade, shade));
        R(x, y + 7, 16, 1, Cc(120, 120, 120));
      }
      R(0, y, 64, 1, Cc(140, 140, 140));
    }
    return;
  }
  // walls
  bool front = name.size() > 6 && name.compare(name.size() - 6, 6, "_front") == 0;
  const bool plain = name.size() > 6 && name.compare(name.size() - 6, 6, "_plain") == 0;  // no windows: beams, doors, footings
  std::string style = front || plain ? name.substr(0, name.size() - 6) : name;
  Color base = Cc(150, 144, 134), dark = Cc(112, 106, 98);
  int pattern = 1;  // 1 blocks, 2 bricks, 3 planks, 4 plaster+timber, 0 smooth
  if (style == "plaster") { base = Cc(214, 200, 170); dark = Cc(176, 160, 130); pattern = 4; }
  else if (style == "timberframe") { base = Cc(214, 200, 170); dark = Cc(96, 70, 50); pattern = 5; }
  else if (style == "brick") { base = Cc(152, 92, 72); dark = Cc(104, 60, 48); pattern = 2; }
  else if (style == "whitewash") { base = Cc(230, 224, 210); dark = Cc(190, 184, 170); pattern = 0; }
  else if (style == "wood") { base = Cc(118, 92, 68); dark = Cc(80, 60, 44); pattern = 3; }
  else if (style == "darkstone") { base = Cc(94, 90, 84); dark = Cc(64, 60, 56); pattern = 1; }
  else if (style == "arcane") { base = Cc(122, 114, 156); dark = Cc(84, 78, 116); pattern = 1; }
  R(0, 0, 64, 64, base);
  if (pattern == 1) {  // stone blocks
    for (int row = 0; row < 8; ++row) {
      int y = row * 8;
      R(0, y, 64, 1, dark);
      int off = (row & 1) ? 0 : 10;
      for (int x = off; x < 64; x += 20) R(x, y, 1, 8, dark);
      for (int k = 0; k < 10; ++k) P((int)(rng.next() % 64), y + 1 + (int)(rng.next() % 7), Cc(base.r + 14, base.g + 14, base.b + 14));
    }
  } else if (pattern == 2) {  // bricks
    for (int row = 0; row < 11; ++row) {
      int y = row * 6;
      R(0, y, 64, 1, dark);
      int off = (row & 1) ? 0 : 8;
      for (int x = off; x < 64; x += 16) R(x, y, 1, 6, dark);
      if (row % 2) R(0, y + 1, 64, 1, Cc(base.r + 12, base.g + 8, base.b + 6));
    }
  } else if (pattern == 3) {  // planks
    for (int x = 0; x < 64; x += 8) {
      R(x, 0, 1, 64, dark);
      if ((x / 8) & 1) R(x + 1, 0, 7, 64, Cc(base.r - 10, base.g - 8, base.b - 6));
    }
    for (int k = 0; k < 40; ++k) R((int)(rng.next() % 64), (int)(rng.next() % 64), 1, 3, dark);
  } else if (pattern == 4 || pattern == 5) {  // plaster with timber beams
    R(0, 0, 64, 5, dark);
    R(0, 59, 64, 5, dark);
    R(0, 0, 5, 64, dark);
    R(59, 0, 5, 64, dark);
    R(0, 30, 64, 4, dark);
    if (pattern == 5) {
      ImageDrawLineEx(&im, {(float)(ox + 6), (float)(oy + 34)}, {(float)(ox + 30), (float)(oy + 58)}, 4, dark);
      ImageDrawLineEx(&im, {(float)(ox + 34), (float)(oy + 34)}, {(float)(ox + 58), (float)(oy + 58)}, 4, dark);
      ImageDrawLineEx(&im, {(float)(ox + 6), (float)(oy + 7)}, {(float)(ox + 30), (float)(oy + 29)}, 4, dark);
      ImageDrawLineEx(&im, {(float)(ox + 34), (float)(oy + 7)}, {(float)(ox + 58), (float)(oy + 29)}, 4, dark);
    }
    for (int k = 0; k < 70; ++k) P((int)(rng.next() % 64), (int)(rng.next() % 64), dark);
  } else {
    for (int k = 0; k < 90; ++k) P((int)(rng.next() % 64), (int)(rng.next() % 64), dark);
  }
  if (style == "arcane") {  // glowing runes
    for (int k = 0; k < 10; ++k) R(6 + (int)(rng.next() % 50), 6 + (int)(rng.next() % 50), 2, 2, Cc(180, 214, 255));
  }
  auto window = [&](int x, int y) {
    R(x - 2, y - 2, 16, 18, dark);
    R(x, y, 12, 14, Cc(250, 214, 120));
    R(x, y, 12, 3, Cc(150, 120, 70));
    R(x + 5, y, 2, 14, dark);
    R(x, y + 9, 12, 2, dark);
    R(x - 2, y + 16, 16, 2, Cc(dark.r + 30, dark.g + 30, dark.b + 30));
  };
  if (front) {
    window(9, 10);
    window(43, 10);
    // door
    R(22, 38, 22, 26, Cc(56, 42, 32));
    R(24, 40, 18, 24, Cc(92, 62, 42));
    R(31, 40, 2, 24, Cc(66, 46, 32));
    R(38, 52, 2, 2, pal::gold);
  } else if (!plain) {
    window(10, 12);
    window(40, 12);
    window(25, 38);
  }
}

}  // namespace

static const char* kFacadeTiles[32] = {
    "stone", "plaster", "timberframe", "brick", "whitewash", "wood", "darkstone", "arcane",
    "stone_front", "plaster_front", "timberframe_front", "brick_front", "whitewash_front", "wood_front", "darkstone_front", "arcane_front",
    "shingle", "flat", "water", "sail", "wood_plain", "stone_plain", "flat", "flat",
    "flat", "flat", "flat", "flat", "flat", "flat", "flat", "flat"};

bool SpriteAtlas::buildFacades() {
  tile = 64;
  tileCols = 8;
  tileRows = 4;
  Image im = GenImageColor(tileCols * tile, tileRows * tile, Cc(200, 200, 200));
  for (int i = 0; i < tileCols * tileRows; ++i) {
    int c = i % tileCols, r = i / tileCols;
    paintFacadeTile(im, c * tile, r * tile, kFacadeTiles[i]);
  }
  facadeTex = LoadTextureFromImage(im);
  SetTextureFilter(facadeTex, TEXTURE_FILTER_BILINEAR);
  SetTextureWrap(facadeTex, TEXTURE_WRAP_CLAMP);
  UnloadImage(im);
  return facadeTex.id != 0;
}

Rectangle SpriteAtlas::tileUv(const std::string& name) const {
  for (int i = 0; i < tileCols * tileRows; ++i) {
    if (name == kFacadeTiles[i]) {
      int c = i % tileCols, r = i / tileCols;
      float e = 0.5f / (float)(tileCols * tile);
      float ev = 0.5f / (float)(tileRows * tile);
      return {(float)c / tileCols + e, (float)r / tileRows + ev, 1.f / tileCols - 2 * e, 1.f / tileRows - 2 * ev};
    }
  }
  return {0, 0, 1.f / tileCols, 1.f / tileRows};
}

int SpriteAtlas::find(const std::string& name) const {
  auto it = byName_.find(name);
  return it == byName_.end() ? -1 : it->second;
}
