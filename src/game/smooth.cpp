#include "game/smooth.h"
#include "external/glad.h"
#include "rlgl.h"

void SmoothScene::begin(int width, int height) {
  if (failed_ || width <= 0 || height <= 0) return;
  rlDrawRenderBatchActive();
  if (!fbo_ || width != w_ || height != h_) {
    unload();
    w_ = width, h_ = height;
    int most = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &most);
    glGenFramebuffers(1, &fbo_);
    glGenRenderbuffers(1, &colour_);
    glGenRenderbuffers(1, &depth_);
    glBindRenderbuffer(GL_RENDERBUFFER, colour_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, w_, h_);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH_COMPONENT24, w_, h_);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    if (most < 4 || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {  // then the edges stay as they are
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      unload();
      failed_ = true;
      return;
    }
  }
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  glEnable(GL_MULTISAMPLE);
  on_ = true;
}

void SmoothScene::end() {
  if (!on_) return;
  rlDrawRenderBatchActive();
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  on_ = false;
}

void SmoothScene::unload() {
  if (fbo_) glDeleteFramebuffers(1, &fbo_);
  if (colour_) glDeleteRenderbuffers(1, &colour_);
  if (depth_) glDeleteRenderbuffers(1, &depth_);
  fbo_ = colour_ = depth_ = 0;
  on_ = false;
}
