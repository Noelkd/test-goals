#pragma once
// Lets a graphics card do the villagers' thinking, over OpenCL. The library is looked for when it is asked for, so
// building needs nothing and a computer without one simply goes on thinking on the CPU.
#include <memory>
#include <string>

class Minds;

namespace gpu {

class Thinker {
 public:
  static std::unique_ptr<Thinker> open(std::string& why);  // null, and why, when there is no card to use
  ~Thinker();

  // One minute of thinking for everybody who has noticed something. False when the card fails; then nothing in the
  // minds has changed, they lie in ordinary memory again, and the caller thinks for itself.
  bool think(Minds& minds, std::string& why);
  void release(Minds& minds);  // before this goes away
  const std::string& device() const { return device_; }

  struct Impl;

 private:
  Thinker() = default;
  std::unique_ptr<Impl> impl_;
  std::string device_;
};

}  // namespace gpu
