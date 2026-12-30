#pragma once

// The scene is drawn into a buffer with four samples to a pixel, which smooths the edges of everything: without it the
// houses of a far town, two or three pixels wide, are noise. The interface is drawn after end(), straight on the window.
class SmoothScene {
public:
  void begin(int width, int height);  // from here on everything goes into the buffer
  void end();                         // and from here on to the window again, after the scene has been copied there
  void unload();
  unsigned target() const { return on_ ? fbo_ : 0; }  // what to draw into after drawing elsewhere

private:
  unsigned fbo_ = 0, colour_ = 0, depth_ = 0;
  int w_ = 0, h_ = 0;
  bool on_ = false, failed_ = false;
};
