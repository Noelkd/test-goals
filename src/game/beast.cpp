#include "game/beast.h"

#include <algorithm>
#include <cmath>

#include "game/sculpt.h"
#include "raymath.h"
#include "rlgl.h"

using namespace shaping;
using namespace wild;

namespace {

// ---------------------------------------------------------------- what an animal is made of

struct Leg {
  Ring top, bulge, joint, ankle;  // shoulder or hip, thigh, knee or hock, above the foot
  float z;                        // from the middle
  float foot;                     // length of the hoof or paw
};
struct Coat { Color back, belly, legs, face, dark; };  // dark: nose, hooves, claws

struct Build {
  std::vector<Ring> body, neck, head;  // from rump to chest, chest to skull, skull to nose
  Leg fore, hind;
  std::vector<Ring> tail;
  float earLen, earWide, earSpread;
  Vector2 ear, eye;       // x, y
  float eyeSide, eyeSize;
  Coat coat;
  bool hoofed;
  bool eyeshine;          // eyes glow in the dark
};

bool ofHerd(Species s) { return s == SP_cow || s == SP_sheep || s == SP_goat || s == SP_horse; }  // their fourth coat is the bull, ram, billy or stallion

Build buildOf(Species s, bool male, int coat = 0) {
  Build b;
  b.eyeshine = false;
  switch (s) {
    case SP_deer:
      b.body = {{-0.74f, 1.00f, 0.05f, 0.05f}, {-0.70f, 0.98f, 0.17f, 0.12f}, {-0.52f, 0.96f, 0.23f, 0.18f}, {-0.22f, 0.93f, 0.225f, 0.185f},
                {0.08f, 0.91f, 0.245f, 0.185f}, {0.34f, 0.93f, 0.265f, 0.175f}, {0.52f, 0.97f, 0.235f, 0.14f}, {0.63f, 1.01f, 0.13f, 0.08f}};
      b.neck = {{0.40f, 1.00f, 0.21f, 0.13f}, {0.54f, 1.16f, 0.155f, 0.095f}, {0.65f, 1.33f, 0.115f, 0.075f}, {0.74f, 1.51f, 0.09f, 0.065f}};
      b.head = {{0.68f, 1.545f, 0.05f, 0.045f}, {0.75f, 1.55f, 0.088f, 0.072f}, {0.85f, 1.52f, 0.080f, 0.062f}, {0.97f, 1.465f, 0.054f, 0.042f},
                {1.06f, 1.425f, 0.043f, 0.038f}, {1.10f, 1.41f, 0.018f, 0.018f}};
      b.fore = {{0.36f, 0.92f, 0.15f, 0.07f}, {0.36f, 0.72f, 0.075f, 0.048f}, {0.38f, 0.46f, 0.038f, 0.032f}, {0.375f, 0.10f, 0.024f, 0.022f}, 0.105f, 0.085f};
      b.hind = {{-0.50f, 0.96f, 0.19f, 0.09f}, {-0.45f, 0.72f, 0.125f, 0.065f}, {-0.62f, 0.47f, 0.042f, 0.032f}, {-0.575f, 0.10f, 0.026f, 0.023f}, 0.105f, 0.085f};
      b.tail = {{-0.71f, 1.06f, 0.035f, 0.04f}, {-0.78f, 0.98f, 0.035f, 0.045f}, {-0.80f, 0.88f, 0.012f, 0.015f}};
      b.ear = {0.71f, 1.60f}, b.earLen = 0.17f, b.earWide = 0.045f, b.earSpread = 1.1f;
      b.eye = {0.835f, 1.55f}, b.eyeSide = 0.058f, b.eyeSize = 0.017f;
      b.coat = {{142, 92, 54, 255}, {198, 168, 130, 255}, {112, 78, 52, 255}, {130, 90, 60, 255}, {38, 30, 28, 255}};
      if (male) b.neck[1].up = 0.185f, b.neck[2].up = 0.15f, b.neck[1].side = 0.12f, b.neck[2].side = 0.10f;  // a stag's mane
      b.hoofed = true;
      break;
    case SP_hare:
      b.body = {{-0.24f, 0.13f, 0.02f, 0.02f}, {-0.225f, 0.14f, 0.07f, 0.055f}, {-0.15f, 0.165f, 0.098f, 0.078f}, {-0.05f, 0.175f, 0.090f, 0.072f},
                {0.06f, 0.165f, 0.074f, 0.058f}, {0.13f, 0.170f, 0.062f, 0.048f}, {0.17f, 0.18f, 0.035f, 0.03f}};
      b.neck = {{0.10f, 0.18f, 0.056f, 0.044f}, {0.145f, 0.215f, 0.046f, 0.038f}, {0.18f, 0.25f, 0.040f, 0.036f}};
      b.head = {{0.155f, 0.262f, 0.024f, 0.02f}, {0.185f, 0.27f, 0.043f, 0.037f}, {0.225f, 0.264f, 0.040f, 0.034f}, {0.262f, 0.25f, 0.027f, 0.024f}, {0.28f, 0.245f, 0.010f, 0.010f}};
      b.fore = {{0.10f, 0.16f, 0.036f, 0.022f}, {0.105f, 0.11f, 0.020f, 0.016f}, {0.105f, 0.07f, 0.014f, 0.012f}, {0.11f, 0.018f, 0.012f, 0.011f}, 0.030f, 0.035f};
      b.hind = {{-0.13f, 0.15f, 0.075f, 0.034f}, {-0.09f, 0.10f, 0.050f, 0.028f}, {-0.19f, 0.06f, 0.020f, 0.015f}, {-0.16f, 0.018f, 0.015f, 0.014f}, 0.052f, 0.09f};
      b.tail = {{-0.23f, 0.17f, 0.020f, 0.02f}, {-0.255f, 0.19f, 0.028f, 0.028f}, {-0.27f, 0.215f, 0.010f, 0.01f}};
      b.ear = {0.172f, 0.30f}, b.earLen = 0.135f, b.earWide = 0.021f, b.earSpread = 0.35f;
      b.eye = {0.222f, 0.277f}, b.eyeSide = 0.032f, b.eyeSize = 0.0095f;
      b.coat = {{146, 116, 80, 255}, {214, 200, 176, 255}, {156, 128, 92, 255}, {150, 120, 84, 255}, {44, 34, 30, 255}};
      b.hoofed = false;
      break;
    case SP_fox:
      b.body = {{-0.33f, 0.345f, 0.025f, 0.025f}, {-0.31f, 0.34f, 0.075f, 0.058f}, {-0.20f, 0.335f, 0.088f, 0.070f}, {-0.05f, 0.325f, 0.082f, 0.068f},
                {0.10f, 0.32f, 0.096f, 0.074f}, {0.22f, 0.33f, 0.092f, 0.066f}, {0.28f, 0.345f, 0.05f, 0.04f}};
      b.neck = {{0.17f, 0.35f, 0.082f, 0.060f}, {0.25f, 0.41f, 0.068f, 0.056f}, {0.31f, 0.465f, 0.055f, 0.052f}};
      b.head = {{0.275f, 0.485f, 0.03f, 0.03f}, {0.315f, 0.49f, 0.056f, 0.060f}, {0.365f, 0.478f, 0.048f, 0.050f}, {0.415f, 0.455f, 0.025f, 0.024f}, {0.475f, 0.442f, 0.017f, 0.016f}, {0.49f, 0.44f, 0.007f, 0.007f}};
      b.fore = {{0.17f, 0.33f, 0.060f, 0.030f}, {0.17f, 0.25f, 0.032f, 0.022f}, {0.165f, 0.16f, 0.018f, 0.016f}, {0.17f, 0.035f, 0.015f, 0.014f}, 0.045f, 0.055f};
      b.hind = {{-0.22f, 0.33f, 0.080f, 0.036f}, {-0.19f, 0.25f, 0.052f, 0.027f}, {-0.28f, 0.155f, 0.019f, 0.015f}, {-0.255f, 0.035f, 0.015f, 0.014f}, 0.045f, 0.055f};
      b.tail = {{-0.31f, 0.37f, 0.022f, 0.022f}, {-0.42f, 0.33f, 0.048f, 0.046f}, {-0.56f, 0.27f, 0.060f, 0.056f}, {-0.67f, 0.225f, 0.042f, 0.040f}, {-0.74f, 0.20f, 0.008f, 0.008f}};
      b.ear = {0.305f, 0.525f}, b.earLen = 0.085f, b.earWide = 0.030f, b.earSpread = 0.45f;
      b.eye = {0.378f, 0.49f}, b.eyeSide = 0.036f, b.eyeSize = 0.0095f;
      b.coat = {{188, 92, 40, 255}, {226, 214, 196, 255}, {58, 42, 36, 255}, {192, 100, 48, 255}, {30, 24, 24, 255}};
      b.hoofed = false, b.eyeshine = true;
      break;
    case SP_boar:
      b.body = {{-0.62f, 0.64f, 0.05f, 0.05f}, {-0.58f, 0.62f, 0.18f, 0.12f}, {-0.40f, 0.61f, 0.245f, 0.18f}, {-0.12f, 0.62f, 0.27f, 0.205f},
                {0.14f, 0.65f, 0.30f, 0.21f}, {0.34f, 0.67f, 0.295f, 0.185f}, {0.48f, 0.65f, 0.22f, 0.14f}, {0.54f, 0.64f, 0.12f, 0.09f}};
      b.neck = {{0.30f, 0.68f, 0.27f, 0.17f}, {0.44f, 0.65f, 0.235f, 0.15f}, {0.56f, 0.62f, 0.20f, 0.13f}};
      b.head = {{0.48f, 0.63f, 0.12f, 0.09f}, {0.56f, 0.62f, 0.185f, 0.125f}, {0.68f, 0.56f, 0.145f, 0.10f}, {0.82f, 0.48f, 0.088f, 0.064f}, {0.95f, 0.415f, 0.060f, 0.052f}, {0.985f, 0.40f, 0.056f, 0.052f}, {0.99f, 0.398f, 0.01f, 0.01f}};
      b.fore = {{0.28f, 0.60f, 0.155f, 0.075f}, {0.28f, 0.42f, 0.080f, 0.052f}, {0.285f, 0.26f, 0.045f, 0.038f}, {0.285f, 0.075f, 0.030f, 0.028f}, 0.115f, 0.075f};
      b.hind = {{-0.42f, 0.60f, 0.175f, 0.085f}, {-0.38f, 0.42f, 0.105f, 0.060f}, {-0.485f, 0.27f, 0.045f, 0.036f}, {-0.455f, 0.075f, 0.030f, 0.028f}, 0.115f, 0.075f};
      b.tail = {{-0.60f, 0.74f, 0.018f, 0.018f}, {-0.66f, 0.64f, 0.013f, 0.013f}, {-0.67f, 0.50f, 0.020f, 0.02f}, {-0.67f, 0.44f, 0.006f, 0.006f}};
      b.ear = {0.55f, 0.775f}, b.earLen = 0.13f, b.earWide = 0.045f, b.earSpread = 0.55f;
      b.eye = {0.715f, 0.605f}, b.eyeSide = 0.080f, b.eyeSize = 0.013f;
      b.coat = {{112, 90, 72, 255}, {126, 106, 88, 255}, {66, 54, 46, 255}, {118, 98, 80, 255}, {48, 38, 34, 255}};
      b.hoofed = true;
      break;
    case SP_wolf:
      b.body = {{-0.57f, 0.70f, 0.05f, 0.04f}, {-0.54f, 0.69f, 0.135f, 0.095f}, {-0.38f, 0.68f, 0.165f, 0.125f}, {-0.12f, 0.66f, 0.175f, 0.135f},
                {0.14f, 0.65f, 0.195f, 0.14f}, {0.34f, 0.665f, 0.195f, 0.125f}, {0.46f, 0.69f, 0.12f, 0.085f}};
      b.neck = {{0.26f, 0.70f, 0.185f, 0.125f}, {0.40f, 0.78f, 0.160f, 0.125f}, {0.53f, 0.865f, 0.120f, 0.105f}};
      b.head = {{0.47f, 0.885f, 0.06f, 0.055f}, {0.535f, 0.895f, 0.103f, 0.098f}, {0.62f, 0.875f, 0.086f, 0.080f}, {0.69f, 0.84f, 0.054f, 0.046f}, {0.80f, 0.815f, 0.042f, 0.036f}, {0.835f, 0.81f, 0.018f, 0.018f}};
      b.fore = {{0.29f, 0.66f, 0.125f, 0.055f}, {0.29f, 0.50f, 0.060f, 0.040f}, {0.28f, 0.33f, 0.034f, 0.029f}, {0.29f, 0.065f, 0.027f, 0.025f}, 0.085f, 0.105f};
      b.hind = {{-0.40f, 0.67f, 0.150f, 0.065f}, {-0.35f, 0.50f, 0.095f, 0.050f}, {-0.51f, 0.31f, 0.035f, 0.028f}, {-0.46f, 0.065f, 0.028f, 0.025f}, 0.085f, 0.105f};
      b.tail = {{-0.54f, 0.74f, 0.035f, 0.035f}, {-0.64f, 0.64f, 0.058f, 0.055f}, {-0.70f, 0.50f, 0.062f, 0.058f}, {-0.72f, 0.36f, 0.040f, 0.038f}, {-0.72f, 0.28f, 0.008f, 0.008f}};
      b.ear = {0.515f, 0.965f}, b.earLen = 0.115f, b.earWide = 0.042f, b.earSpread = 0.35f;
      b.eye = {0.655f, 0.892f}, b.eyeSide = 0.054f, b.eyeSize = 0.013f;
      b.coat = {{138, 131, 122, 255}, {206, 198, 184, 255}, {174, 162, 144, 255}, {158, 148, 136, 255}, {40, 36, 36, 255}};
      b.hoofed = false, b.eyeshine = true;
      break;
    case SP_unicorn:
    case SP_horse:
      b.body = {{-0.82f, 1.12f, 0.05f, 0.06f}, {-0.78f, 1.10f, 0.21f, 0.17f}, {-0.58f, 1.08f, 0.285f, 0.235f}, {-0.24f, 1.04f, 0.275f, 0.230f},
                {0.10f, 1.02f, 0.285f, 0.220f}, {0.40f, 1.05f, 0.295f, 0.205f}, {0.60f, 1.10f, 0.245f, 0.165f}, {0.72f, 1.13f, 0.13f, 0.09f}};
      b.neck = {{0.44f, 1.16f, 0.245f, 0.140f}, {0.62f, 1.36f, 0.190f, 0.105f}, {0.76f, 1.56f, 0.150f, 0.085f}, {0.86f, 1.74f, 0.115f, 0.075f}};
      b.head = {{0.78f, 1.785f, 0.06f, 0.05f}, {0.87f, 1.79f, 0.108f, 0.082f}, {0.99f, 1.74f, 0.105f, 0.076f}, {1.14f, 1.655f, 0.072f, 0.052f},
                {1.25f, 1.595f, 0.062f, 0.050f}, {1.30f, 1.575f, 0.025f, 0.025f}};
      b.fore = {{0.42f, 1.04f, 0.175f, 0.085f}, {0.42f, 0.80f, 0.090f, 0.060f}, {0.43f, 0.52f, 0.050f, 0.044f}, {0.42f, 0.13f, 0.034f, 0.032f}, 0.125f, 0.115f};
      b.hind = {{-0.56f, 1.06f, 0.225f, 0.115f}, {-0.50f, 0.80f, 0.145f, 0.080f}, {-0.68f, 0.53f, 0.055f, 0.044f}, {-0.63f, 0.13f, 0.036f, 0.034f}, 0.125f, 0.115f};
      b.tail = {{-0.80f, 1.22f, 0.040f, 0.040f}, {-0.93f, 1.16f, 0.065f, 0.060f}, {-1.02f, 0.92f, 0.085f, 0.075f}, {-1.03f, 0.62f, 0.070f, 0.060f}, {-1.00f, 0.38f, 0.015f, 0.015f}};
      b.ear = {0.84f, 1.865f}, b.earLen = 0.14f, b.earWide = 0.036f, b.earSpread = 0.45f;
      b.eye = {0.985f, 1.775f}, b.eyeSide = 0.070f, b.eyeSize = 0.018f;
      b.coat = {{240, 238, 234, 255}, {226, 222, 220, 255}, {232, 230, 228, 255}, {240, 238, 234, 255}, {150, 140, 146, 255}};
      if (s == SP_horse) {
        static const Coat coats[4] = {{{122, 72, 40, 255}, {134, 88, 54, 255}, {58, 42, 36, 255}, {112, 66, 38, 255}, {30, 25, 24, 255}},          // bay
                                      {{52, 46, 46, 255}, {60, 53, 52, 255}, {44, 39, 39, 255}, {50, 44, 44, 255}, {24, 21, 22, 255}},             // black
                                      {{176, 174, 172, 255}, {194, 192, 188, 255}, {112, 110, 112, 255}, {186, 184, 182, 255}, {62, 58, 60, 255}},  // grey
                                      {{158, 86, 42, 255}, {170, 104, 60, 255}, {140, 78, 42, 255}, {150, 82, 42, 255}, {60, 38, 28, 255}}};        // chestnut
        b.coat = coats[coat & 3];
        b.body[3].up += 0.02f, b.body[4].up += 0.02f, b.body[2].side += 0.02f;  // heavier than anything in a tale
      }
      if (male) b.neck[1].up = 0.215f, b.neck[2].up = 0.170f;
      b.hoofed = true;
      break;
    case SP_cat:
      b.body = {{-0.200f, 0.205f, 0.015f, 0.015f}, {-0.188f, 0.200f, 0.045f, 0.036f}, {-0.130f, 0.198f, 0.055f, 0.045f}, {-0.030f, 0.192f, 0.054f, 0.046f},
                {0.060f, 0.194f, 0.055f, 0.043f}, {0.130f, 0.200f, 0.050f, 0.037f}, {0.165f, 0.208f, 0.028f, 0.024f}};
      b.neck = {{0.100f, 0.212f, 0.044f, 0.034f}, {0.145f, 0.242f, 0.037f, 0.032f}, {0.180f, 0.268f, 0.034f, 0.033f}};
      b.head = {{0.150f, 0.288f, 0.024f, 0.024f}, {0.174f, 0.293f, 0.046f, 0.050f}, {0.210f, 0.289f, 0.045f, 0.050f}, {0.236f, 0.277f, 0.030f, 0.033f}, {0.249f, 0.271f, 0.019f, 0.021f}, {0.255f, 0.270f, 0.006f, 0.007f}};
      b.fore = {{0.105f, 0.200f, 0.036f, 0.018f}, {0.105f, 0.150f, 0.020f, 0.014f}, {0.100f, 0.100f, 0.0125f, 0.0115f}, {0.104f, 0.022f, 0.0105f, 0.0105f}, 0.026f, 0.030f};
      b.hind = {{-0.135f, 0.200f, 0.048f, 0.022f}, {-0.115f, 0.148f, 0.034f, 0.018f}, {-0.170f, 0.092f, 0.0135f, 0.0115f}, {-0.155f, 0.022f, 0.0110f, 0.0105f}, 0.027f, 0.033f};
      b.tail = {{-0.185f, 0.222f, 0.014f, 0.014f}, {-0.240f, 0.215f, 0.0135f, 0.0135f}, {-0.310f, 0.195f, 0.013f, 0.013f}, {-0.375f, 0.185f, 0.012f, 0.012f}, {-0.425f, 0.190f, 0.005f, 0.005f}};
      b.ear = {0.182f, 0.322f}, b.earLen = 0.056f, b.earWide = 0.025f, b.earSpread = 0.42f;
      b.eye = {0.228f, 0.299f}, b.eyeSide = 0.034f, b.eyeSize = 0.0098f;
      {
        static const Coat coats[4] = {{{120, 104, 84, 255}, {186, 172, 150, 255}, {128, 112, 92, 255}, {130, 114, 94, 255}, {48, 38, 32, 255}},   // tabby
                                      {{44, 42, 46, 255}, {52, 50, 54, 255}, {44, 42, 46, 255}, {46, 44, 48, 255}, {24, 22, 24, 255}},            // black
                                      {{204, 126, 58, 255}, {238, 214, 180, 255}, {212, 142, 78, 255}, {210, 136, 70, 255}, {140, 72, 34, 255}},  // ginger
                                      {{112, 112, 118, 255}, {238, 236, 232, 255}, {236, 234, 230, 255}, {178, 176, 178, 255}, {70, 66, 70, 255}}};  // grey and white
        b.coat = coats[coat & 3];
      }
      b.hoofed = false, b.eyeshine = true;
      break;
    case SP_dog:
      b.body = {{-0.385f, 0.485f, 0.035f, 0.03f}, {-0.365f, 0.480f, 0.092f, 0.068f}, {-0.260f, 0.478f, 0.110f, 0.086f}, {-0.090f, 0.462f, 0.108f, 0.090f},
                {0.090f, 0.450f, 0.132f, 0.098f}, {0.230f, 0.462f, 0.130f, 0.088f}, {0.310f, 0.485f, 0.078f, 0.058f}};
      b.neck = {{0.190f, 0.500f, 0.108f, 0.076f}, {0.285f, 0.575f, 0.086f, 0.072f}, {0.365f, 0.645f, 0.072f, 0.066f}};
      b.head = {{0.325f, 0.665f, 0.04f, 0.04f}, {0.370f, 0.672f, 0.073f, 0.068f}, {0.430f, 0.660f, 0.064f, 0.058f}, {0.482f, 0.632f, 0.043f, 0.037f}, {0.560f, 0.616f, 0.036f, 0.031f}, {0.582f, 0.614f, 0.014f, 0.014f}};
      b.fore = {{0.200f, 0.450f, 0.070f, 0.036f}, {0.200f, 0.350f, 0.042f, 0.029f}, {0.192f, 0.225f, 0.025f, 0.022f}, {0.200f, 0.045f, 0.020f, 0.019f}, 0.052f, 0.075f};
      b.hind = {{-0.275f, 0.470f, 0.100f, 0.046f}, {-0.240f, 0.345f, 0.066f, 0.036f}, {-0.350f, 0.215f, 0.026f, 0.021f}, {-0.318f, 0.045f, 0.021f, 0.019f}, 0.052f, 0.075f};
      b.tail = {{-0.365f, 0.520f, 0.026f, 0.026f}, {-0.440f, 0.505f, 0.028f, 0.028f}, {-0.530f, 0.470f, 0.028f, 0.028f}, {-0.610f, 0.455f, 0.020f, 0.020f}, {-0.650f, 0.455f, 0.007f, 0.007f}};
      b.ear = {0.362f, 0.725f}, b.earLen = 0.085f, b.earWide = 0.032f, b.earSpread = 0.45f;
      b.eye = {0.452f, 0.676f}, b.eyeSide = 0.039f, b.eyeSize = 0.0105f;
      {
        static const Coat coats[4] = {{{158, 112, 66, 255}, {206, 176, 134, 255}, {168, 124, 80, 255}, {150, 106, 64, 255}, {40, 32, 30, 255}},   // brown hound
                                      {{52, 46, 44, 255}, {168, 110, 62, 255}, {162, 106, 60, 255}, {96, 72, 54, 255}, {26, 22, 22, 255}},        // black and tan
                                      {{226, 218, 204, 255}, {240, 234, 224, 255}, {232, 226, 214, 255}, {146, 92, 56, 255}, {44, 34, 32, 255}},  // white, with patches
                                      {{128, 126, 124, 255}, {168, 164, 158, 255}, {136, 132, 128, 255}, {120, 116, 114, 255}, {38, 36, 38, 255}}};  // grey wolfhound
        b.coat = coats[coat & 3];
      }
      if (coat == 0 || coat == 2) b.ear = {0.372f, 0.706f}, b.earLen = 0.115f, b.earWide = 0.040f, b.earSpread = -1.f;  // hanging
      b.hoofed = false, b.eyeshine = true;
      break;
    case SP_mouse:
      b.body = {{-0.052f, 0.022f, 0.006f, 0.006f}, {-0.046f, 0.024f, 0.019f, 0.017f}, {-0.026f, 0.027f, 0.0245f, 0.022f}, {0.000f, 0.027f, 0.022f, 0.020f}, {0.022f, 0.027f, 0.017f, 0.0155f}, {0.034f, 0.028f, 0.011f, 0.011f}};
      b.neck = {{0.018f, 0.029f, 0.016f, 0.014f}, {0.030f, 0.032f, 0.0145f, 0.0135f}, {0.040f, 0.034f, 0.0135f, 0.013f}};
      b.head = {{0.034f, 0.035f, 0.008f, 0.008f}, {0.044f, 0.035f, 0.0135f, 0.0130f}, {0.056f, 0.032f, 0.0105f, 0.0100f}, {0.067f, 0.029f, 0.0055f, 0.0050f}, {0.073f, 0.028f, 0.0022f, 0.0022f}};
      b.fore = {{0.020f, 0.024f, 0.008f, 0.005f}, {0.021f, 0.018f, 0.005f, 0.004f}, {0.021f, 0.012f, 0.0034f, 0.003f}, {0.022f, 0.005f, 0.0028f, 0.0028f}, 0.010f, 0.010f};
      b.hind = {{-0.026f, 0.024f, 0.014f, 0.007f}, {-0.020f, 0.017f, 0.009f, 0.006f}, {-0.034f, 0.011f, 0.004f, 0.003f}, {-0.029f, 0.005f, 0.003f, 0.003f}, 0.012f, 0.016f};
      b.tail = {{-0.050f, 0.021f, 0.0042f, 0.0042f}, {-0.075f, 0.012f, 0.0034f, 0.0034f}, {-0.105f, 0.006f, 0.0028f, 0.0028f}, {-0.140f, 0.007f, 0.0012f, 0.0012f}};
      b.ear = {0.042f, 0.045f}, b.earLen = 0.021f, b.earWide = 0.0105f, b.earSpread = 0.7f;
      b.eye = {0.057f, 0.037f}, b.eyeSide = 0.0085f, b.eyeSize = 0.0030f;
      {
        static const Coat coats[4] = {{{128, 100, 76, 255}, {188, 170, 148, 255}, {186, 146, 130, 255}, {132, 104, 80, 255}, {56, 40, 38, 255}},
                                      {{112, 108, 106, 255}, {170, 164, 160, 255}, {184, 148, 138, 255}, {116, 112, 110, 255}, {54, 44, 44, 255}},
                                      {{92, 74, 60, 255}, {158, 140, 122, 255}, {176, 136, 122, 255}, {96, 78, 64, 255}, {44, 34, 32, 255}},
                                      {{226, 220, 212, 255}, {238, 234, 228, 255}, {222, 178, 168, 255}, {228, 222, 214, 255}, {190, 120, 116, 255}}};
        b.coat = coats[coat & 3];
      }
      b.hoofed = false;
      break;
    case SP_cow:
      b.body = {{-0.87f, 1.03f, 0.05f, 0.06f}, {-0.83f, 1.00f, 0.22f, 0.17f}, {-0.64f, 0.95f, 0.30f, 0.255f}, {-0.24f, 0.87f, 0.355f, 0.305f},
                {0.12f, 0.87f, 0.345f, 0.285f}, {0.42f, 0.92f, 0.32f, 0.215f}, {0.60f, 0.96f, 0.25f, 0.155f}, {0.70f, 0.98f, 0.12f, 0.08f}};
      b.neck = {{0.44f, 1.00f, 0.25f, 0.13f}, {0.66f, 1.08f, 0.19f, 0.10f}, {0.84f, 1.18f, 0.145f, 0.09f}};
      b.head = {{0.77f, 1.24f, 0.07f, 0.07f}, {0.85f, 1.25f, 0.120f, 0.105f}, {0.98f, 1.18f, 0.112f, 0.085f}, {1.13f, 1.07f, 0.084f, 0.064f}, {1.24f, 0.99f, 0.074f, 0.068f}, {1.285f, 0.965f, 0.058f, 0.055f}, {1.295f, 0.96f, 0.01f, 0.01f}};
      b.fore = {{0.42f, 0.90f, 0.18f, 0.085f}, {0.42f, 0.66f, 0.090f, 0.060f}, {0.43f, 0.42f, 0.053f, 0.047f}, {0.42f, 0.11f, 0.038f, 0.036f}, 0.130f, 0.105f};
      b.hind = {{-0.64f, 0.94f, 0.24f, 0.115f}, {-0.58f, 0.69f, 0.155f, 0.080f}, {-0.73f, 0.46f, 0.060f, 0.048f}, {-0.69f, 0.11f, 0.040f, 0.038f}, 0.140f, 0.105f};
      b.tail = {{-0.85f, 1.18f, 0.030f, 0.030f}, {-0.93f, 1.06f, 0.024f, 0.024f}, {-0.95f, 0.76f, 0.017f, 0.017f}, {-0.95f, 0.56f, 0.040f, 0.038f}, {-0.95f, 0.42f, 0.008f, 0.008f}};
      b.ear = {0.83f, 1.29f}, b.earLen = 0.17f, b.earWide = 0.048f, b.earSpread = 5.f;
      b.eye = {0.965f, 1.235f}, b.eyeSide = 0.082f, b.eyeSize = 0.018f;
      {
        static const Coat coats[4] = {{{140, 74, 40, 255}, {190, 146, 108, 255}, {124, 68, 40, 255}, {132, 72, 42, 255}, {52, 38, 34, 255}},     // red
                                      {{48, 42, 40, 255}, {70, 62, 58, 255}, {46, 40, 38, 255}, {50, 44, 42, 255}, {26, 22, 22, 255}},           // black
                                      {{222, 212, 194, 255}, {232, 224, 210, 255}, {214, 202, 184, 255}, {136, 78, 46, 255}, {60, 44, 38, 255}},  // white, with red patches
                                      {{94, 56, 36, 255}, {124, 88, 62, 255}, {66, 44, 32, 255}, {74, 46, 34, 255}, {32, 26, 24, 255}}};          // a brown bull
        b.coat = coats[coat & 3];
      }
      if (coat == 3) b.neck[0].up = 0.31f, b.neck[1].up = 0.265f, b.neck[2].up = 0.19f, b.neck[1].side = 0.145f, b.neck[2].side = 0.125f, b.body[5].up = 0.36f, b.body[6].up = 0.30f, b.body[5].side = 0.25f;
      b.hoofed = true;
      break;
    case SP_sheep:
      b.body = {{-0.47f, 0.52f, 0.05f, 0.05f}, {-0.45f, 0.52f, 0.150f, 0.130f}, {-0.34f, 0.51f, 0.200f, 0.185f}, {-0.12f, 0.50f, 0.215f, 0.205f},
                {0.10f, 0.50f, 0.215f, 0.200f}, {0.26f, 0.52f, 0.200f, 0.175f}, {0.36f, 0.54f, 0.160f, 0.130f}, {0.41f, 0.55f, 0.07f, 0.06f}};
      b.neck = {{0.24f, 0.57f, 0.150f, 0.115f}, {0.36f, 0.66f, 0.120f, 0.095f}, {0.45f, 0.74f, 0.088f, 0.078f}};
      b.head = {{0.41f, 0.775f, 0.045f, 0.045f}, {0.455f, 0.785f, 0.072f, 0.062f}, {0.525f, 0.750f, 0.066f, 0.050f}, {0.600f, 0.695f, 0.047f, 0.038f}, {0.650f, 0.660f, 0.036f, 0.032f}, {0.670f, 0.650f, 0.014f, 0.014f}};
      b.fore = {{0.24f, 0.48f, 0.090f, 0.045f}, {0.24f, 0.36f, 0.050f, 0.036f}, {0.245f, 0.22f, 0.026f, 0.023f}, {0.24f, 0.055f, 0.020f, 0.019f}, 0.080f, 0.058f};
      b.hind = {{-0.34f, 0.50f, 0.120f, 0.060f}, {-0.31f, 0.36f, 0.078f, 0.045f}, {-0.40f, 0.23f, 0.030f, 0.024f}, {-0.375f, 0.055f, 0.021f, 0.019f}, 0.085f, 0.058f};
      b.tail = {{-0.46f, 0.62f, 0.035f, 0.035f}, {-0.51f, 0.54f, 0.036f, 0.036f}, {-0.52f, 0.43f, 0.030f, 0.030f}, {-0.52f, 0.38f, 0.010f, 0.010f}};
      b.ear = {0.448f, 0.805f}, b.earLen = 0.095f, b.earWide = 0.026f, b.earSpread = 4.f;
      b.eye = {0.515f, 0.780f}, b.eyeSide = 0.049f, b.eyeSize = 0.011f;
      {
        static const Coat coats[4] = {{{222, 214, 194, 255}, {186, 176, 156, 255}, {208, 196, 174, 255}, {216, 206, 188, 255}, {70, 60, 54, 255}},  // white
                                      {{218, 210, 190, 255}, {182, 172, 152, 255}, {58, 50, 46, 255}, {52, 45, 42, 255}, {30, 26, 26, 255}},       // black-faced
                                      {{128, 104, 82, 255}, {104, 86, 70, 255}, {78, 60, 48, 255}, {84, 64, 50, 255}, {38, 30, 28, 255}},          // brown
                                      {{214, 204, 182, 255}, {178, 168, 146, 255}, {198, 184, 160, 255}, {204, 190, 168, 255}, {64, 54, 48, 255}}};  // a ram
        b.coat = coats[coat & 3];
      }
      b.hoofed = true;
      break;
    case SP_goat:
      b.body = {{-0.44f, 0.58f, 0.035f, 0.035f}, {-0.42f, 0.57f, 0.115f, 0.085f}, {-0.31f, 0.55f, 0.155f, 0.125f}, {-0.10f, 0.52f, 0.175f, 0.150f},
                {0.10f, 0.52f, 0.175f, 0.140f}, {0.25f, 0.55f, 0.165f, 0.115f}, {0.34f, 0.57f, 0.125f, 0.080f}, {0.39f, 0.58f, 0.06f, 0.045f}};
      b.neck = {{0.25f, 0.60f, 0.125f, 0.075f}, {0.35f, 0.70f, 0.090f, 0.057f}, {0.43f, 0.80f, 0.070f, 0.052f}};
      b.head = {{0.39f, 0.835f, 0.040f, 0.040f}, {0.435f, 0.845f, 0.064f, 0.055f}, {0.505f, 0.815f, 0.058f, 0.044f}, {0.585f, 0.760f, 0.040f, 0.031f}, {0.635f, 0.728f, 0.031f, 0.028f}, {0.655f, 0.718f, 0.012f, 0.012f}};
      b.fore = {{0.23f, 0.52f, 0.090f, 0.045f}, {0.23f, 0.40f, 0.048f, 0.034f}, {0.235f, 0.25f, 0.026f, 0.022f}, {0.23f, 0.060f, 0.018f, 0.017f}, 0.070f, 0.055f};
      b.hind = {{-0.31f, 0.54f, 0.115f, 0.055f}, {-0.28f, 0.40f, 0.075f, 0.040f}, {-0.375f, 0.26f, 0.028f, 0.022f}, {-0.35f, 0.060f, 0.019f, 0.017f}, 0.072f, 0.055f};
      b.tail = {{-0.43f, 0.65f, 0.024f, 0.028f}, {-0.48f, 0.70f, 0.024f, 0.030f}, {-0.52f, 0.75f, 0.008f, 0.010f}};
      b.ear = {0.428f, 0.870f}, b.earLen = 0.105f, b.earWide = 0.026f, b.earSpread = 2.6f;
      b.eye = {0.495f, 0.845f}, b.eyeSide = 0.043f, b.eyeSize = 0.0105f;
      {
        static const Coat coats[4] = {{{226, 220, 206, 255}, {232, 226, 214, 255}, {218, 210, 194, 255}, {222, 214, 200, 255}, {72, 62, 56, 255}},   // white
                                      {{136, 90, 54, 255}, {180, 144, 106, 255}, {84, 58, 40, 255}, {120, 80, 50, 255}, {38, 30, 28, 255}},         // brown
                                      {{112, 108, 104, 255}, {164, 158, 150, 255}, {62, 56, 54, 255}, {98, 92, 88, 255}, {34, 30, 30, 255}},        // grey
                                      {{70, 56, 48, 255}, {98, 80, 66, 255}, {48, 38, 34, 255}, {62, 48, 42, 255}, {28, 24, 24, 255}}};             // a dark billy
        b.coat = coats[coat & 3];
      }
      if (coat == 3) b.neck[0].up = 0.155f, b.neck[1].up = 0.125f, b.neck[1].side = 0.075f;
      b.hoofed = true;
      break;
    default:  // bear
      b.body = {{-0.92f, 0.80f, 0.08f, 0.08f}, {-0.87f, 0.78f, 0.26f, 0.21f}, {-0.64f, 0.79f, 0.36f, 0.30f}, {-0.25f, 0.78f, 0.36f, 0.325f},
                {0.12f, 0.80f, 0.37f, 0.32f}, {0.42f, 0.86f, 0.40f, 0.285f}, {0.64f, 0.84f, 0.30f, 0.22f}, {0.74f, 0.83f, 0.16f, 0.13f}};
      b.neck = {{0.42f, 0.90f, 0.34f, 0.26f}, {0.62f, 0.92f, 0.28f, 0.215f}, {0.82f, 0.95f, 0.215f, 0.185f}};
      b.head = {{0.72f, 0.97f, 0.13f, 0.12f}, {0.82f, 0.98f, 0.185f, 0.180f}, {0.94f, 0.955f, 0.155f, 0.150f}, {1.04f, 0.90f, 0.095f, 0.080f}, {1.17f, 0.865f, 0.072f, 0.064f}, {1.215f, 0.86f, 0.03f, 0.03f}};
      b.fore = {{0.44f, 0.78f, 0.23f, 0.12f}, {0.44f, 0.56f, 0.140f, 0.100f}, {0.44f, 0.36f, 0.095f, 0.080f}, {0.44f, 0.10f, 0.078f, 0.074f}, 0.205f, 0.20f};
      b.hind = {{-0.62f, 0.76f, 0.27f, 0.14f}, {-0.57f, 0.52f, 0.190f, 0.120f}, {-0.66f, 0.32f, 0.095f, 0.080f}, {-0.64f, 0.10f, 0.080f, 0.076f}, 0.205f, 0.23f};
      b.tail = {{-0.90f, 0.92f, 0.05f, 0.05f}, {-0.98f, 0.86f, 0.045f, 0.05f}, {-1.01f, 0.80f, 0.012f, 0.012f}};
      b.ear = {0.79f, 1.115f}, b.earLen = 0.10f, b.earWide = 0.062f, b.earSpread = 0.75f;
      b.eye = {1.005f, 0.985f}, b.eyeSide = 0.088f, b.eyeSize = 0.016f;
      b.coat = {{118, 82, 56, 255}, {98, 70, 50, 255}, {74, 54, 42, 255}, {124, 88, 62, 255}, {30, 25, 24, 255}};
      b.hoofed = false, b.eyeshine = true;
      break;
  }
  return b;
}

// Where each bone turns in the rest pose.
struct Skeleton { Vector3 pivot[BB_COUNT]; };
const int kParent[BB_COUNT] = {-1, BB_rump, BB_chest, BB_neck, BB_rump, BB_chest, BB_foreR, BB_kneeR, BB_chest, BB_foreL, BB_kneeL,
                               BB_rump, BB_thighR, BB_hockR, BB_rump, BB_thighL, BB_hockL};

Skeleton skeletonOf(const Build& b) {
  Skeleton s;
  auto at = [](const Ring& r, float z = 0) { return Vector3{r.x, r.y, z}; };
  s.pivot[BB_rump] = at(b.hind.top);
  const Ring& mid = b.body[b.body.size() / 2];
  s.pivot[BB_chest] = {mid.x, mid.y + mid.up * 0.4f, 0};
  s.pivot[BB_neck] = at(b.neck[0]);
  s.pivot[BB_head] = at(b.neck.back());
  s.pivot[BB_tail] = at(b.tail[0]);
  for (int side = 0; side < 2; ++side) {
    const float sg = side ? -1.f : 1.f;
    int k = side ? BB_foreL : BB_foreR;
    s.pivot[k] = {b.fore.top.x, b.fore.top.y, sg * b.fore.z}, s.pivot[k + 1] = at(b.fore.joint, sg * b.fore.z), s.pivot[k + 2] = at(b.fore.ankle, sg * b.fore.z);
    k = side ? BB_thighL : BB_thighR;
    s.pivot[k] = {b.hind.top.x, b.hind.top.y, sg * b.hind.z}, s.pivot[k + 1] = at(b.hind.joint, sg * b.hind.z), s.pivot[k + 2] = at(b.hind.ankle, sg * b.hind.z);
  }
  return s;
}

const Skeleton& skeleton(Species s) {
  static const std::vector<Skeleton> all = [] {
    std::vector<Skeleton> v;
    for (int i = 0; i < SP_ALL; ++i) v.push_back(skeletonOf(buildOf((Species)i, false)));
    return v;
  }();
  return all[(size_t)s];
}

// ---------------------------------------------------------------- mesh building

Mesh sculpt(Species s, bool male, int coat = 0) {
  Build b = buildOf(s, male, coat);
  const Skeleton sk = skeletonOf(b);
  Sculptor S;
  const Coat& c = b.coat;
  const float high = kind(s).height;
  S.grain = 1.1f / std::max(s == SP_mouse ? 0.08f : 0.3f, high);
  const bool canine = s == SP_fox || s == SP_wolf || s == SP_dog || s == SP_cat;
  const bool striped = s == SP_cat && (coat == 0 || coat == 2), patched = (s == SP_dog && coat == 2) || (s == SP_cat && coat == 3);
  const bool pied = s == SP_cow && coat == 2;
  const Color saddle = (patched && s == SP_dog) || pied || s == SP_sheep ? c.back : blend(c.back, c.dark, s == SP_wolf ? 0.55f : (s == SP_boar ? 0.4f : 0.22f));  // darker along the spine
  auto hide = [&](float up) { return up > 0.55f ? blend(c.back, saddle, (up - 0.55f) * 2.2f) : blend(c.belly, c.back, smooth(-0.85f, -0.15f, up)); };

  auto shade_ = [](int i) { return i & 1 ? Color{206, 200, 222, 255} : Color{226, 222, 238, 255}; };  // a unicorn's mane and tail

  auto mane = [&](int i) {
    if (s == SP_unicorn) return shade_(i);
    const Color hair = coat == 3 ? Color{196, 142, 84, 255} : (coat == 2 ? Color{92, 88, 90, 255} : Color{32, 27, 26, 255});
    return i & 1 ? blend(hair, c.back, 0.18f) : hair;
  };

  if (striped || pied || s == SP_sheep)  // enough rings to paint the stripes on, or for the locks of a fleece
    for (std::vector<Ring>* part : {&b.body, &b.tail}) {
      std::vector<Ring> fine;
      for (size_t i = 0; i + 1 < part->size(); ++i)
        for (int k = 0; k < 3; ++k) {
          const Ring &p = (*part)[i], &q = (*part)[i + 1];
          const float t = (float)k / 3.f;
          fine.push_back({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.up + (q.up - p.up) * t, p.side + (q.side - p.side) * t});
        }
      fine.push_back(part->back());
      *part = std::move(fine);
    }

  // ---- trunk, neck and head
  const float x0 = sk.pivot[BB_rump].x, x1 = striped ? b.fore.top.x : b.body[b.body.size() - 3].x;
  S.tube(b.body, 0, 12, [&](int i, float up) { 
           if (pied) return up > -0.75f && std::sin((float)i * 0.62f + 0.9f) + 0.55f * std::sin((float)i * 1.7f + up * 2.6f) > 0.35f ? c.face : c.back;
           if (striped && i > 2 && (i & 1) && up > -0.35f) return blend(c.back, c.dark, 0.62f);
           if (patched && s == SP_dog && up > -0.1f && (i == 2 || i == 5)) return c.face;  // the colour of its head again
           return i >= (int)b.body.size() - 2 && !canine ? c.back : hide(up);
         },
         [&](int i, Sculptor::Vert& v) {
           v.a = BB_chest, v.b = BB_rump, v.w = smooth(x0, x1, b.body[(size_t)i].x);
           if (s == SP_sheep) {  // locks of wool
             const Ring& r = b.body[(size_t)i];
             const float lock = 1.f + 0.055f * std::sin((float)i * 2.4f + 9.f * std::atan2(v.p.z, v.p.y - r.y));
             v.p.y = r.y + (v.p.y - r.y) * lock, v.p.z *= lock;
           }
         });
  std::vector<Ring> neck = b.neck;
  S.tube(neck, 0, 10, [&](int, float up) { return canine ? blend(c.belly, c.back, smooth(-0.5f, 0.2f, up)) : (male && s == SP_deer ? blend(c.back, c.dark, 0.35f) : hide(std::max(up, -0.3f))); },
         [&](int i, Sculptor::Vert& v) {
           const float k = (float)i / (float)(neck.size() - 1);
           if (i == 0) v.a = BB_chest, v.b = BB_neck, v.w = 0.75f;
           else v.a = BB_head, v.b = BB_neck, v.w = k >= 1.f ? 0.6f : 0.f;
         });
  const int nh = (int)b.head.size();
  S.tube(b.head, 0, 9,
         [&](int i, float up) {
           if (i == nh - 1 || (s == SP_boar && i >= nh - 2)) return s == SP_boar ? Color{122, 86, 78, 255} : c.dark;  // the nose
           const Color face = blend(c.face, c.belly, (canine || s == SP_deer) && up < 0.1f ? smooth(0.1f, -0.5f, up) : 0.f);
           if (s == SP_cat || s == SP_mouse) return i >= nh - 2 && s == SP_cat ? c.belly : face;
           if (s == SP_sheep || s == SP_goat) return face;
           return i >= nh - 3 && s != SP_fox ? blend(face, s == SP_bear ? Color{166, 134, 100, 255} : c.dark, s == SP_bear ? 0.75f : 0.25f) : face;
         },
         [&](int, Sculptor::Vert& v) { v.a = v.b = BB_head, v.w = 1; });
  S.tube(b.tail, 0, 7,
         [&](int i, float up) {
           if (s == SP_unicorn || s == SP_horse) return mane(i);
           if (s == SP_hare) return Color{236, 230, 218, 255};
           if (s == SP_deer) return up > 0 ? c.back : Color{232, 220, 200, 255};
           if (s == SP_mouse) return Color{196, 150, 140, 255};
           if (s == SP_cow && i >= (int)b.tail.size() - 2) return c.dark;  // the tuft
           if (striped) return i & 1 ? blend(c.back, c.dark, 0.5f) : c.back;
           if (patched && i >= (int)b.tail.size() - 2) return c.belly;
           if (s == SP_fox && i >= (int)b.tail.size() - 2) return Color{236, 228, 214, 255};
           return s == SP_wolf && i >= (int)b.tail.size() - 2 ? c.dark : c.back;
         },
         [&](int, Sculptor::Vert& v) { v.a = v.b = BB_tail, v.w = 1; });

  for (int side = 0; side < 2; ++side) {
    const float sg = side ? -1.f : 1.f;
    // ---- legs
    for (int hind = 0; hind < 2; ++hind) {
      const Leg& l = hind ? b.hind : b.fore;
      const int bone = hind ? (side ? BB_thighL : BB_thighR) : (side ? BB_foreL : BB_foreR);
      const Ring knee{l.joint.x + (hind ? 0.f : 0.004f), l.joint.y, l.joint.up, l.joint.side};
      auto between = [](const Ring& p, const Ring& q, float k, float fat) {
        return Ring{p.x + (q.x - p.x) * k, p.y + (q.y - p.y) * k, (p.up + (q.up - p.up) * k) * fat, (p.side + (q.side - p.side) * k) * fat};
      };
      Ring cap = l.top;  // rounded off inside the body
      cap.y += l.top.up * 0.55f, cap.up *= 0.35f, cap.side *= 0.3f;
      const std::vector<Ring> rs = {cap, l.top, l.bulge, between(l.bulge, knee, 0.6f, 0.92f), knee, between(knee, l.ankle, 0.35f, 0.88f), l.ankle, {l.ankle.x + 0.004f, l.ankle.y * 0.45f, l.ankle.up * 1.1f, l.ankle.side * 1.1f}};
      S.tube(rs, sg * l.z, 7,
             [&](int i, float) {
               if (i <= 2) return i == 2 ? blend(c.back, c.legs, 0.45f) : c.back;
               return blend(c.legs, c.dark, s == SP_boar && i > 4 ? 0.5f : 0.f);
             },
             [&](int i, Sculptor::Vert& v) {
               v.a = v.b = bone, v.w = 1;
               if (i == 4) v.b = bone + 1, v.w = 0.5f;
               else if (i == 5) v.a = v.b = bone + 1;
               else if (i == 6) v.a = bone + 1, v.b = bone + 2, v.w = 0.5f;
               else if (i == 7) v.a = v.b = bone + 2;
             });
      // ---- hooves and paws
      const float ax = l.ankle.x, h = l.ankle.y, r = l.ankle.side, f = l.foot;
      const Color toe = b.hoofed ? c.dark : c.legs;
      const std::vector<Ring> foot = b.hoofed ? std::vector<Ring>{{ax - r * 0.9f, h * 0.42f, h * 0.25f, r * 0.8f}, {ax + f * 0.15f, h * 0.36f, h * 0.36f, r * 1.25f}, {ax + f * 0.65f, h * 0.18f, h * 0.18f, r * 1.05f}}
                                              : std::vector<Ring>{{ax - r * 1.2f, h * 0.42f, h * 0.30f, r * 0.8f}, {ax + f * 0.15f, h * 0.45f, h * 0.45f, r * 1.30f}, {ax + f * 0.55f, h * 0.34f, h * 0.34f, r * 1.42f}, {ax + f * 0.80f, h * 0.18f, h * 0.16f, r * 0.9f}};
      S.tube(foot, sg * l.z, 7, [&](int, float) { return toe; }, [&](int, Sculptor::Vert& v) { v.a = v.b = bone + 2, v.w = 1; });
      if (s == SP_bear)
        for (int k = -2; k <= 2; ++k)
          S.spike({ax + f * 0.72f, h * 0.26f, sg * l.z + (float)k * r * 0.42f}, {ax + f * 1.08f, h * 0.04f, sg * l.z + (float)k * r * 0.46f}, 0.010f, 0.002f, bone + 2, {196, 184, 160, 255}, 4);
    }
    // ---- ears and eyes
    const Vector3 base{b.ear.x, b.ear.y, sg * b.eyeSide * 0.85f};
    const float lean = s == SP_hare ? -0.35f : (s == SP_boar ? -0.25f : -0.12f);
    const Vector3 up = b.earSpread < 0.f ? Vector3Normalize({0.05f, -0.9f, sg * 0.42f}) : Vector3Normalize({lean, 1.f, sg * b.earSpread});  // below 0 it hangs
    const Color inner = blend(c.belly, {190, 130, 116, 255}, 0.35f);
    S.ear(base, Vector3Add(base, Vector3Scale(up, b.earLen)), b.earWide, b.earSpread < 0.f ? Vector3{0.25f, 0.f, -0.97f * sg} : Vector3Normalize({1.f, 0.05f, sg * 0.55f}), BB_head,
          s == SP_fox ? c.dark : blend(s == SP_dog || ofHerd(s) ? c.face : c.back, c.dark, s == SP_hare || s == SP_mouse || s == SP_cat ? 0.15f : 0.3f), s == SP_mouse ? Color{206, 156, 146, 255} : inner);
    const Vector3 eye{b.eye.x, b.eye.y, sg * b.eyeSide};
    const Color pupil{22, 16, 14, (unsigned char)(b.eyeshine ? 60 : 160)};  // alpha below a half glows at night, below 200 glistens
    S.spike(Vector3Subtract(eye, {0, 0, sg * b.eyeSize * 0.8f}), Vector3Add(eye, {b.eyeSize * 0.1f, 0, sg * b.eyeSize * 0.35f}), b.eyeSize * 1.25f, b.eyeSize * 0.9f, BB_head, pupil, 6);
    S.spike(Vector3Add(eye, {b.eyeSize * 0.1f, 0, sg * b.eyeSize * 0.35f}), Vector3Add(eye, {b.eyeSize * 0.15f, 0, sg * b.eyeSize * 0.7f}), b.eyeSize * 0.9f, 0.0005f, BB_head, pupil, 6);

    // ---- weapons and finery
    const Color horn{198, 178, 142, 255}, ivory{226, 216, 190, 255};
    if (s == SP_deer && male) {
      const Vector3 root{0.735f, 1.625f, sg * 0.038f};
      const Vector3 beam[4] = {root, {0.60f, 1.80f, sg * 0.17f}, {0.60f, 2.02f, sg * 0.28f}, {0.72f, 2.22f, sg * 0.27f}};
      const float r[4] = {0.022f, 0.018f, 0.015f, 0.005f};
      for (int i = 0; i < 3; ++i) S.spike(beam[i], beam[i + 1], r[i], r[i + 1], BB_head, horn);
      S.spike({0.70f, 1.67f, sg * 0.065f}, {0.88f, 1.77f, sg * 0.11f}, 0.013f, 0.003f, BB_head, horn);  // brow tine
      S.spike(beam[1], {0.78f, 1.90f, sg * 0.24f}, 0.012f, 0.003f, BB_head, horn);
      S.spike(beam[2], {0.52f, 2.20f, sg * 0.36f}, 0.012f, 0.003f, BB_head, horn);
      S.spike(Vector3Lerp(beam[2], beam[3], 0.45f), {0.58f, 2.27f, sg * 0.20f}, 0.010f, 0.003f, BB_head, horn);
    }
    if (ofHerd(s) && s != SP_horse && (s != SP_sheep || coat == 3)) {  // horns, each as a chain of points from the brow
      static const std::vector<Vector3> cow = {{0.850f, 1.340f, 0.075f}, {0.860f, 1.375f, 0.185f}, {0.905f, 1.440f, 0.245f}, {0.945f, 1.530f, 0.235f}},
                                        bull = {{0.850f, 1.340f, 0.080f}, {0.870f, 1.350f, 0.215f}, {0.940f, 1.390f, 0.300f}, {1.010f, 1.480f, 0.290f}},
                                        ram = {{0.462f, 0.845f, 0.030f}, {0.420f, 0.890f, 0.075f}, {0.355f, 0.860f, 0.115f}, {0.345f, 0.780f, 0.140f}, {0.400f, 0.720f, 0.150f}, {0.465f, 0.735f, 0.150f}, {0.490f, 0.790f, 0.165f}},
                                        nanny = {{0.455f, 0.895f, 0.022f}, {0.430f, 0.965f, 0.034f}, {0.375f, 1.020f, 0.046f}},
                                        billy = {{0.460f, 0.890f, 0.026f}, {0.440f, 1.000f, 0.050f}, {0.370f, 1.090f, 0.085f}, {0.270f, 1.130f, 0.125f}, {0.180f, 1.110f, 0.160f}};
      const std::vector<Vector3>& way = s == SP_cow ? (coat == 3 ? bull : cow) : (s == SP_sheep ? ram : (coat == 3 ? billy : nanny));
      const float thick = s == SP_cow ? (coat == 3 ? 0.036f : 0.026f) : (s == SP_sheep ? 0.030f : (coat == 3 ? 0.024f : 0.015f));
      for (size_t i = 0; i + 1 < way.size(); ++i) {
        const float p = (float)i / (float)(way.size() - 1), q = (float)(i + 1) / (float)(way.size() - 1);
        const Color tint = s == SP_cow && i + 2 == way.size() ? blend(horn, c.dark, 0.6f) : (s == SP_goat ? blend(horn, {92, 78, 64, 255}, 0.6f) : horn);
        S.spike({way[i].x, way[i].y, sg * way[i].z}, {way[i + 1].x, way[i + 1].y, sg * way[i + 1].z}, thick * (1.f - 0.85f * p), thick * (1.f - 0.85f * q), BB_head, tint, 6);
      }
    }
    if (s == SP_boar) {
      const float k = male ? 1.f : 0.55f;
      const Vector3 p{0.86f, 0.425f, sg * 0.055f}, q{0.90f, 0.425f + 0.055f * k, sg * (0.055f + 0.045f * k)};
      S.spike(p, q, 0.014f, 0.011f, BB_head, ivory);
      S.spike(q, {0.875f, 0.425f + 0.135f * k, sg * (0.055f + 0.055f * k)}, 0.011f, 0.002f, BB_head, ivory);
    }
    if (s == SP_wolf) S.spike({0.80f, 0.80f, sg * 0.022f}, {0.803f, 0.755f, sg * 0.021f}, 0.006f, 0.001f, BB_head, ivory, 4);
  }
  if (s == SP_unicorn) {
    // the horn, turned like a candle
    const Vector3 root{1.000f, 1.835f, 0}, tip{1.330f, 2.390f, 0};
    for (int i = 0; i < 9; ++i) {
      const float a = (float)i / 9.f, r = 0.030f * (1.f - a);
      S.spike(Vector3Lerp(root, tip, a), Vector3Lerp(root, tip, a + 0.13f), r + 0.003f, r * 0.72f + 0.001f, BB_head, i & 1 ? Color{250, 232, 178, 255} : Color{226, 196, 122, 255}, 8);
    }
  }
  if (s == SP_unicorn || s == SP_horse) {
    // the mane falls to both sides, that of a horse not so far
    const float fall = s == SP_unicorn ? 1.f : 0.72f;
    for (int i = 0; i < 26; ++i) {
      const float k = (float)i / 25.f, side = i & 1 ? 1.f : -1.f;
      const Vector3 p{0.84f - 0.50f * k, 1.900f - 0.52f * k, 0}, q{p.x - 0.10f - 0.05f * (float)(i % 3), p.y - (0.30f + 0.05f * (float)(i * 7 % 4)) * fall, side * (0.120f + 0.045f * k)};
      S.spike(p, Vector3Lerp(p, Vector3{q.x, p.y - 0.05f, q.z}, 0.75f), 0.045f, 0.045f, i < 4 ? BB_head : BB_neck, mane(i / 2), 5);
      S.spike(Vector3Lerp(p, Vector3{q.x, p.y - 0.05f, q.z}, 0.75f), q, 0.045f, 0.006f, i < 4 ? BB_head : BB_neck, mane(i / 2), 5);
    }
    S.spike({0.94f, 1.885f, 0}, {1.09f, 1.750f, 0.03f}, 0.035f, 0.006f, BB_head, mane(0), 5);
  }
  if (s == SP_cat || s == SP_mouse)  // whiskers
    for (int k = 0; k < 6; ++k) {
      const float sg = k & 1 ? 1.f : -1.f, f = s == SP_cat ? 1.f : 0.32f, x = s == SP_cat ? 0.246f : 0.066f, y = s == SP_cat ? 0.264f : 0.0285f;
      S.spike({x, y, sg * 0.013f * f}, {x - 0.006f * f, y + (float)(k / 2 - 1) * 0.012f * f, sg * 0.062f * f}, 0.0008f * f, 0.0003f * f, BB_head, {222, 218, 210, 255}, 3);
    }
  if ((s == SP_cow || s == SP_goat) && coat != 3) {  // the udder
    const float k = s == SP_cow ? 1.f : 0.52f, x = s == SP_cow ? -0.46f : -0.24f, y = s == SP_cow ? 0.60f : 0.385f;
    const Color pink{214, 164, 146, 255};
    S.tube({{x - 0.13f * k, y + 0.05f * k, 0.03f * k, 0.04f * k}, {x - 0.08f * k, y, 0.105f * k, 0.115f * k}, {x + 0.04f * k, y + 0.01f * k, 0.100f * k, 0.110f * k}, {x + 0.14f * k, y + 0.07f * k, 0.04f * k, 0.05f * k}}, 0, 8,
           [&](int, float) { return pink; }, [&](int, Sculptor::Vert& v) { v.a = v.b = BB_rump, v.w = 1; });
    for (int q = 0; q < 4; ++q) {
      const float tx = x + (q & 1 ? 0.035f : -0.075f) * k, tz = (q & 2 ? 0.05f : -0.05f) * k;
      S.spike({tx, y - 0.08f * k, tz}, {tx, y - 0.145f * k, tz * 1.1f}, 0.017f * k, 0.011f * k, BB_rump, blend(pink, c.dark, 0.15f), 5);
    }
  }
  if (s == SP_goat)  // the beard
    S.spike({0.590f, 0.725f, 0}, {0.560f, coat == 3 ? 0.560f : 0.630f, 0}, 0.026f, 0.004f, BB_head, coat == 3 ? c.dark : c.back, 5);
  if (s == SP_boar)  // bristles along the back
    for (int i = 0; i < 34; ++i) {
      const float x = -0.36f + 0.027f * (float)i, k = smooth(-0.40f, 0.20f, x);
      float top = 0.85f;
      for (size_t r = 0; r + 1 < b.body.size(); ++r)
        if (x >= b.body[r].x && x < b.body[r + 1].x) {
          const float t = (x - b.body[r].x) / (b.body[r + 1].x - b.body[r].x);
          top = (b.body[r].y + b.body[r].up) * (1 - t) + (b.body[r + 1].y + b.body[r + 1].up) * t;
        }
      S.spike({x, top - 0.03f, 0}, {x - 0.10f, top + 0.012f + (0.040f + 0.010f * (float)(i * 7 % 5)) * k, (float)(i * 5 % 3 - 1) * 0.02f}, 0.036f, 0.006f, x < x0 + 0.25f ? BB_rump : BB_chest, blend(c.dark, c.back, 0.25f), 4);
    }
  return S.toMesh();
}

}  // namespace

// ---------------------------------------------------------------- poses

void BeastPose::blendTo(const BeastPose& to, float k) {
  k = std::clamp(k, 0.f, 1.f);
  for (int i = 0; i < BB_COUNT; ++i) {
    j[i].pitch += (to.j[i].pitch - j[i].pitch) * k;
    j[i].yaw += (to.j[i].yaw - j[i].yaw) * k;
    j[i].roll += (to.j[i].roll - j[i].roll) * k;
  }
  lift += (to.lift - lift) * k;
  shift += (to.shift - shift) * k;
  grounded = to.grounded;
}

BeastPose poseFor(const Animal& a, float time) {
  BeastPose p;
  auto& j = p.j;
  const Species s = a.species;
  const float t = time + (float)(a.id % 991) * 0.63f, breathe = std::sin(t * 2.f);
  const bool herd = ofHerd(s), deer = s == SP_deer || s == SP_unicorn || herd, hare = s == SP_hare, cat = s == SP_cat, dog = s == SP_wolf || s == SP_fox || s == SP_dog || cat, bear = s == SP_bear;
  const bool tame = s == SP_dog;
  // legs as (upper, joint, foot): a front knee bends back, a hock folds forward
  auto fore = [&](bool left, float up, float knee, float foot) {
    const int k = left ? BB_foreL : BB_foreR;
    j[k].pitch = up, j[k + 1].pitch = -knee, j[k + 2].pitch = -foot;
  };
  auto hind = [&](bool left, float up, float hock, float foot) {
    const int k = left ? BB_thighL : BB_thighR;
    j[k].pitch = up, j[k + 1].pitch = -hock, j[k + 2].pitch = foot;
  };

  if (a.mood == MD_dead) {  // on its side
    const float k = std::min(1.f, a.deadFor / 0.55f), fall = k * k;
    p.grounded = false;
    j[BB_rump].roll = 1.5f * fall;
    j[BB_neck] = {0.25f * fall, 0.f, 0.f};
    j[BB_head].pitch = 0.2f * fall;
    fore(false, 0.35f * fall, 0.5f * fall, 0.3f * fall), fore(true, 0.05f * fall, 0.2f * fall, 0.2f * fall);
    hind(false, -0.10f * fall, 0.2f * fall, 0.f), hind(true, -0.35f * fall, 0.1f * fall, 0.f);
    return p;
  }

  // ---- at rest
  j[BB_chest].pitch = 0.008f * breathe;
  j[BB_tail].pitch = dog ? 0.05f * breathe : 0.f;
  j[BB_tail].yaw = (dog ? 0.18f : 0.10f) * std::sin(t * 1.3f);
  if (a.mood == MD_graze) {
    // down to the grass, now and then a little to the side
    const float chew = 0.06f * std::sin(t * 6.f), wander = 0.30f * std::sin(t * 0.37f);
    if (herd && s != SP_horse) j[BB_chest].pitch = -0.10f, j[BB_neck] = {-1.42f, wander * 0.5f, 0}, j[BB_head] = {0.42f + chew, wander * 0.4f, 0}, fore(false, 0.16f, 0, 0), fore(true, -0.10f, 0, 0);
    else if (deer) j[BB_chest].pitch = -0.16f, j[BB_neck] = {-1.62f, wander * 0.5f, 0}, j[BB_head] = {0.50f + chew, wander * 0.5f, 0}, fore(false, 0.24f, 0, 0), fore(true, -0.14f, 0, 0);
    else if (hare) j[BB_neck] = {-0.45f, wander, 0}, j[BB_head] = {-0.10f + chew, 0, 0};
    else if (dog) j[BB_chest].pitch = -0.10f, j[BB_neck] = {-1.05f, wander, 0}, j[BB_head] = {0.30f + 0.5f * chew, 0, 0};
    else if (bear) j[BB_chest].pitch = -0.06f, j[BB_neck] = {-0.72f, wander, 0}, j[BB_head] = {0.10f + chew, 0, 0};
    else j[BB_chest].pitch = -0.05f, j[BB_neck] = {-0.42f, wander * 0.6f, 0}, j[BB_head] = {0.12f + chew, 0, 0};
  } else if (a.mood == MD_sit && s != SP_mouse) {  // on its haunches
    const float up = 0.52f, look = 0.25f * std::sin(t * 0.45f);
    j[BB_rump].pitch = up;
    hind(false, 1.02f, 2.84f, 1.30f), hind(true, 1.02f, 2.84f, 1.30f);
    fore(false, -up, 0.f, 0.f), fore(true, -up, 0.f, 0.f);
    j[BB_neck] = {-0.10f, look, 0}, j[BB_head].pitch = -0.42f;
    j[BB_tail] = {cat ? 0.25f : 0.05f, (cat ? 0.5f : 0.35f) * std::sin(t * (cat ? 1.1f : 9.f)), 0};
  } else if (a.mood == MD_sit) {  // a mouse washes its face
    j[BB_rump].pitch = 0.60f, hind(false, -0.40f, 0, 0), hind(true, -0.40f, 0, 0);
    fore(false, 0.55f + 0.12f * std::sin(t * 14.f), -0.5f, 0), fore(true, 0.55f + 0.12f * std::sin(t * 14.f + 0.8f), -0.5f, 0);
    j[BB_head].pitch = -0.35f + 0.08f * std::sin(t * 14.f);
  } else if (a.mood == MD_lie && herd) {  // on its belly with the legs folded under, chewing the cud
    hind(false, 1.45f, 2.95f, 1.50f), hind(true, 1.45f, 2.95f, 1.50f);
    fore(false, 0.95f, 2.75f, 0.4f), fore(true, 0.80f, 2.65f, 0.4f);
    j[BB_neck] = {-0.12f, 0.30f * std::sin(t * 0.17f), 0}, j[BB_head] = {0.05f + 0.03f * std::sin(t * 5.f), 0.05f * std::sin(t * 5.f), 0};
  } else if (a.mood == MD_lie) {  // on its belly, the head on its paws
    const float doze = 0.5f + 0.5f * std::sin(t * 0.21f);
    hind(false, 1.58f, 3.10f, 1.52f), hind(true, 1.58f, 3.10f, 1.52f);
    fore(false, -1.10f, -2.60f, 1.50f), fore(true, -1.10f, -2.60f, 1.50f);
    j[BB_neck] = {-0.15f - 0.60f * doze, cat ? 0.35f : 0.12f, 0}, j[BB_head].pitch = 0.05f + 0.45f * doze;
    j[BB_tail] = {0.30f, cat ? 0.7f : 0.25f, 0};
  } else if (a.mood == MD_alert) {
    j[BB_neck] = {deer ? 0.12f : 0.18f, 0.35f * std::sin(t * 0.6f), 0};
    j[BB_head].pitch = -0.10f;
    if (hare) j[BB_rump].pitch = 0.55f, hind(false, -0.45f, 0, 0), hind(true, -0.45f, 0, 0), fore(false, -0.35f, 0.3f, 0), fore(true, -0.35f, 0.3f, 0), j[BB_head].pitch = -0.6f;
  } else if (a.mood == MD_warn) {
    if (bear) {  // up on the hind legs
      const float up = std::min(1.f, a.moodFor / 0.7f), k = up * up * (3.f - 2.f * up), sway = 0.05f * std::sin(t * 2.2f);
      j[BB_rump] = {1.10f * k, sway, 0};
      hind(false, -1.02f * k, 0.05f * k, 0.f), hind(true, -1.02f * k, 0.05f * k, 0.f);
      j[BB_chest].pitch = 0.18f * k;
      j[BB_neck].pitch = -0.55f * k, j[BB_head] = {-0.55f * k, 2.f * sway, 0};
      fore(false, -0.55f * k + sway, 0.75f * k, 0.5f * k), fore(true, -0.65f * k - sway, 0.85f * k, 0.5f * k);
    } else {  // head down, pawing the ground
      const float paw = std::max(0.f, std::sin(t * 5.f));
      j[BB_chest].pitch = -0.10f, j[BB_neck].pitch = -0.22f, j[BB_head] = {-0.10f + 0.10f * std::sin(t * 9.f), 0, 0};
      fore(false, 0.15f + 0.35f * std::sin(t * 5.f + 1.2f), 0.8f * paw, 0.4f * paw);
    }
  } else if (a.mood == MD_hunt && dog) {  // stalking low, hackles up
    j[BB_neck].pitch = -0.42f, j[BB_head].pitch = 0.30f, j[BB_tail].pitch = -0.55f;
    j[BB_chest].pitch = -0.05f;
  }

  // ---- on the move
  const float leg = kind(s).height * a.size, brisk = a.speed / std::sqrt(leg * 9.81f);  // 1 is a fast trot for any size
  const float go = std::clamp(a.speed / 0.4f, 0.f, 1.f), gallop = hare ? 1.f : smooth(1.0f, 1.55f, brisk), q = a.stride;
  if (go > 0.f) {
    const float reach = (0.34f + 0.16f * std::min(1.f, brisk)) * (bear ? 0.85f : 1.f), wide = hare ? 0.95f : 0.80f;
    // when each foot sets off: one after the other at a walk, in diagonal pairs at a trot, front and back at a gallop
    const float trot = smooth(0.45f, 0.75f, brisk) * PI * 0.5f;
    const float walkAt[4] = {PI * 0.5f + trot, PI * 1.5f + trot, 0.f + PI, 0.f};  // front right, front left, hind right, hind left
    const float runAt[4] = {PI * 0.95f, PI * 1.18f, 0.f, 0.22f};
    for (int f = 0; f < 4; ++f) {
      const bool front = f < 2, left = f & 1;
      auto swing = [&](float at, float amp, float fold, float* up, float* bend) {
        const float ph = q + at;
        *up = amp * std::sin(ph);
        *bend = fold * std::pow(std::max(0.f, std::cos(ph + 0.25f)), 1.4f);  // folded while it comes forward
      };
      float u0, b0, u1, b1;
      swing(walkAt[f], reach, 0.75f, &u0, &b0);
      swing(runAt[f], wide, 1.35f, &u1, &b1);
      const float u = (u0 + (u1 - u0) * gallop) * go, k = (b0 + (b1 - b0) * gallop) * go;
      if (front) fore(left, u, k, k * 0.6f);
      else hind(left, u * 0.92f, k * 0.75f, k * 0.5f - std::min(0.f, u) * 0.3f);
    }
    const float beat = std::sin(q), g = gallop * go, w = (1.f - gallop) * go;
    j[BB_rump].pitch += g * (hare ? 0.26f : 0.12f) * std::cos(q + 0.4f);
    j[BB_chest].pitch += g * (hare ? -0.42f : -0.20f) * std::cos(q);  // the back bends and stretches
    j[BB_rump].yaw += w * 0.05f * beat, j[BB_rump].roll += w * 0.03f * beat * (bear ? 2.f : 1.f);
    p.lift = g * (hare ? 0.30f : 0.10f) * std::max(0.f, std::sin(q * 1.f + 2.2f));
    if (a.mood == MD_graze || a.mood == MD_roam) {
      j[BB_neck].pitch += w * ((deer ? -0.30f : -0.15f) + 0.05f * std::sin(2.f * q));
      j[BB_head].pitch += w * 0.10f;
    }
    j[BB_neck].pitch += g * (deer ? -0.35f : (hare ? 0.f : -0.18f)) - g * 0.10f * std::cos(q);
    j[BB_head].pitch += g * (deer ? 0.20f : 0.10f);
    if (deer && a.mood == MD_flee) j[BB_tail].pitch = -1.5f;  // the white flag
    if (cat) j[BB_tail].pitch = -1.05f * w - 0.15f * g, j[BB_tail].yaw = 0.15f * std::sin(q);  // held up high at a walk
    else if (tame) j[BB_tail].pitch = -0.45f * w - 0.1f * g, j[BB_tail].yaw = 0.35f * std::sin(t * 8.f);
    else if (dog) j[BB_tail].pitch = -0.6f * std::max(g, 0.4f * go);
  }

  // ---- blows
  const combat::Fighter& f = a.f;
  const combat::Weapon& wp = combat::weapon(f.weapon);
  const float side = f.dir == combat::DIR_right ? 1.f : (f.dir == combat::DIR_left ? -1.f : 0.f);
  if (f.phase == combat::PH_windup || f.phase == combat::PH_swing || f.phase == combat::PH_recover) {
    // back: 1 fully drawn back; out: 1 fully thrown forward
    float back = 0, out = 0;
    if (f.phase == combat::PH_windup) back = smooth(0.f, wp.windup, f.t);
    else if (f.phase == combat::PH_swing) out = smooth(0.f, wp.swing * 0.45f, f.t), back = 1.f - out;
    else out = 1.f - smooth(0.f, wp.recover, f.t);
    if (bear) {
      const float up = std::max(back, 0.55f * out) * (side == 0 ? 1.f : 0.75f);
      j[BB_rump] = {0.95f * up, 0.25f * side * (back - out), 0};
      hind(false, -0.85f * up, 0.05f, 0.f), hind(true, -0.85f * up, 0.05f, 0.f);
      j[BB_neck].pitch = -0.45f * up, j[BB_head].pitch = -0.35f * up;
      const bool r = side >= 0, l = side <= 0;  // from above with both paws
      fore(false, r ? 0.95f * back + 0.75f * out : -0.2f, r ? 0.9f * back : 0.6f * up, 0.f);
      fore(true, l ? 0.95f * back + 0.75f * out : -0.2f, l ? 0.9f * back : 0.6f * up, 0.f);
      if (r) j[BB_foreR].roll = -0.7f * back * (side != 0 ? 1.f : 0.3f) + 0.6f * out * side;
      if (l) j[BB_foreL].roll = 0.7f * back * (side != 0 ? 1.f : 0.3f) + 0.6f * out * side;
    } else if (s == SP_unicorn) {  // the horn goes down, then in
      j[BB_neck].pitch = -0.95f * back - 0.75f * out, j[BB_head].pitch = -0.30f * back - 0.45f * out;
      j[BB_neck].yaw = 0.35f * side * (back - out);
      j[BB_chest].pitch = -0.10f * back;
      p.shift = -0.10f * back + 0.22f * out;
    } else if (s == SP_boar) {
      j[BB_neck].pitch = -0.50f * back + 0.42f * out;  // hooks upward
      j[BB_head].pitch = -0.30f * back + 0.40f * out;
      j[BB_chest].pitch += -0.10f * back + 0.12f * out;
    } else {
      // crouches, then leaps with the head to one side
      j[BB_rump].pitch = -0.06f * back + 0.30f * out;
      j[BB_chest].pitch = -0.16f * back + 0.10f * out;
      j[BB_neck] = {-0.20f * back - 0.10f * out, side * (0.75f * back - 0.55f * out), 0};
      j[BB_head] = {0.30f * back - 0.15f * out, side * 0.2f * back, side * 0.35f * out};
      if (out > 0.f) fore(false, 0.95f * out, 0.5f * out, 0.f), fore(true, 0.80f * out, 0.5f * out, 0.f), hind(false, -0.55f * out, 0, 0), hind(true, -0.65f * out, 0, 0);
      p.shift = -0.12f * back + 0.18f * out;
    }
  } else if (f.phase == combat::PH_stagger) {
    const float k = 1.f - std::min(1.f, f.t / std::max(0.05f, f.stagger));
    j[BB_neck].yaw += 0.7f * k, j[BB_neck].pitch += 0.25f * k, j[BB_chest].yaw += 0.2f * k, j[BB_rump].roll += 0.14f * k;
    p.shift = -0.10f * k;
  }
  return p;
}

// ---------------------------------------------------------------- renderer

static bool tame(int s) { return s == SP_cat || s == SP_dog || s == SP_mouse || ofHerd((Species)s); }

bool BeastRenderer::init(std::string* err) {
  if (!lit_.load(kBeastVS, kBeastFS) || !depth_.load(kBeastVS, "")) {
    if (err) *err = "animal shader failed";
    return false;
  }
  bonesLoc_[0] = lit_.loc("uBones"), bonesLoc_[1] = depth_.loc("uBones"), tintLoc_ = lit_.loc("uTint");
  tex_ = strokesTexture();
  mat_ = LoadMaterialDefault();
  mat_.maps[MATERIAL_MAP_DIFFUSE].texture = tex_;
  for (int s = 0; s < SP_ALL; ++s)
    for (int m = 0; m < (tame(s) ? kLooks : 2); ++m) meshes_[s][m] = tame(s) ? sculpt((Species)s, false, m) : sculpt((Species)s, m == 1);
  return true;
}

void BeastRenderer::unload() {
  for (auto& s : meshes_)
    for (Mesh& m : s) {
      if (m.vaoId || m.vertices) UnloadMesh(m);
      m = {};
    }
  if (tex_.id) UnloadTexture(tex_);
  tex_ = {};
  if (mat_.maps) MemFree(mat_.maps);
  mat_ = {};
  lit_.unload();
  depth_.unload();
}

void BeastRenderer::begin(const Vector3& cam, const Vector3& forward, float time, float dt) {
  cam_ = cam, fwd_ = forward, time_ = time, dt_ = dt;
  queue_.clear();
  for (auto it = memory_.begin(); it != memory_.end();) {
    if (!it->second.seen) it = memory_.erase(it);
    else it->second.seen = false, ++it;
  }
}

void BeastRenderer::add(const Animal& a, const World& w, const float* floor) {
  const float dx = a.f.pos.x - cam_.x, dz = a.f.pos.y - cam_.z, d = std::sqrt(dx * dx + dz * dz);
  // a hare cannot be made out as far away as a bear
  const float far = tame(a.species) && !ofHerd(a.species) ? 320.f * kind(a.species).height + 12.f : std::min(radius, 100.f + 500.f * kind(a.species).height);
#ifdef TEST_GOALS_MOBILE
  if (d > (ofHerd(a.species) || !tame(a.species) ? far * 0.5f : far * 0.3f)) return;
#else
  if (d > far) return;
#endif
  Memory& mem = memory_[a.id];
  const BeastPose want = poseFor(a, time_);
  const bool quick = a.f.phase == combat::PH_windup || a.f.phase == combat::PH_swing || a.speed > 1.f;
  if (mem.fresh || a.mood == MD_dead) mem.pose = want;
  else mem.pose.blendTo(want, dt_ * (quick ? 20.f : 6.f));

  const float c = std::cos(a.f.yaw), s = std::sin(a.f.yaw), half = kind(a.species).bodyHalf * a.size;
  const float front = floor ? *floor : w.surfaceAt(a.f.pos.x + c * half, a.f.pos.y + s * half), rear = floor ? *floor : w.surfaceAt(a.f.pos.x - c * half, a.f.pos.y - s * half);
  const float slope = std::atan2(front - rear, 2.f * half);
  mem.slope += (slope - mem.slope) * (mem.fresh ? 1.f : std::min(1.f, dt_ * 10.f));
  mem.fresh = false;
  mem.seen = true;

  Queued q;
  q.mesh = &meshes_[a.species][tame(a.species) ? a.coat % kLooks : (a.male ? 1 : 0)];
  q.distance = d;
  q.visible = d < 5.f || dx * fwd_.x + dz * fwd_.z > -2.f;
  q.tint = 0.86f + 0.28f * (float)(hash64(a.id) & 255) / 255.f;

  // ---- bones
  const Skeleton& sk = skeleton(a.species);
  for (int b = 0; b < BB_COUNT; ++b) {
    const Vector3 v = sk.pivot[b];
    const BeastPose::Joint& o = mem.pose.j[b];
    const Matrix turn = MatrixMultiply(MatrixMultiply(MatrixRotateX(o.roll), MatrixRotateZ(o.pitch)), MatrixRotateY(-o.yaw));
    const Matrix m = MatrixMultiply(MatrixMultiply(MatrixTranslate(-v.x, -v.y, -v.z), turn), MatrixTranslate(v.x, v.y, v.z));
    q.bones[b] = kParent[b] < 0 ? m : MatrixMultiply(m, q.bones[kParent[b]]);
  }
  const float high = kind(a.species).height;
  float up = mem.pose.lift * high;
  if (mem.pose.grounded) {
    float low = 1e9f;
    for (int b : {BB_hoofR, BB_hoofL, BB_pawR, BB_pawL}) low = std::min(low, Vector3Transform({sk.pivot[b].x + 0.04f * high, 0, sk.pivot[b].z}, q.bones[b]).y);
    up -= low;
  } else {  // lying on its flank
    up = -(sk.pivot[BB_rump].y - 0.17f * high) * std::min(1.f, a.deadFor / 0.55f);
  }
  const float ground = (front + rear) * 0.5f;
  Matrix place = MatrixMultiply(MatrixTranslate(mem.pose.shift * high, up, 0), MatrixScale(a.size, a.size, a.size));
  place = MatrixMultiply(MatrixMultiply(place, MatrixRotateZ(mem.slope)), MatrixRotateY(-a.f.yaw));
  place = MatrixMultiply(place, MatrixTranslate(dx, ground - cam_.y - (tame(a.species) ? 0.f : 0.01f), dz));
  for (Matrix& b : q.bones) b = MatrixMultiply(b, place);
  queue_.push_back(q);
}

#ifdef TEST_GOALS_MOBILE
static constexpr float kShadowFar = 16.f;
#else
static constexpr float kShadowFar = 110.f;  // a whole herd further off has no shadows one could make out
#endif

void BeastRenderer::drawList(LitShader& sh, bool shadow) {
  mat_.shader = sh.sh;
  for (const Queued& q : queue_) {
    if (shadow ? q.distance > kShadowFar : !q.visible) continue;
    rlEnableShader(sh.sh.id);  // DrawMesh leaves no shader bound
    rlSetUniformMatrices(bonesLoc_[shadow ? 1 : 0], q.bones, BB_COUNT);
    if (!shadow) rlSetUniform(tintLoc_, &q.tint, SHADER_UNIFORM_FLOAT, 1);
    DrawMesh(*q.mesh, mat_, MatrixIdentity());
  }
}

void BeastRenderer::drawShadow(const SceneLight& s, int cascade) {
  if (queue_.empty()) return;
  depth_.use(s, cascade);
  drawList(depth_, true);
}

void BeastRenderer::draw(const SceneLight& s) {
  if (queue_.empty()) return;
  lit_.use(s);
  drawList(lit_, false);
}
