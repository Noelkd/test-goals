#pragma once
// Mixes the sounds into what the two ears hear: distance, direction, walls and the echo of a room.
// The game calls everything but render(), which belongs to the audio thread and never waits for the game.
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "audio/sounds.h"
#include "core/rng.h"
#include "world/world.h"

namespace audio {

struct Shot {
  SoundId id = SND_COUNT;
  Vec2 at;               // where it is made, world metres
  float gain = 1;        // at `near` metres and closer
  float near = 3;
  float range = 60;      // silent from here on
  float rate = 1;        // faster is higher
  float muffle = 0;      // 0 in the open .. 1 behind walls
  float delay = 0;       // seconds
  float up = 0;          // metres above the listener
  int take = -1;         // which of its takes, or any
};

class Mixer {
 public:
  // ---- the game's side
  void setBank(std::shared_ptr<const Bank> bank);  // nothing is heard before
  bool ready() const { return ready_; }
  void setListener(Vec2 at, float yaw);            // faces (cos yaw, sin yaw); their right is (-sin yaw, cos yaw)
  void setVolume(float v);                         // 0..1
  void setRoom(float wet, float seconds);          // how much of the sound echoes, and for how long
  // How loud a bed is from now on (it glides there). focus: 0 all around .. 1 clearly from the direction `towards`.
  void setBed(SoundId id, float gain, float muffle = 0, Vec2 towards = {}, float focus = 0);
  void play(const Shot& s);

  float bedGain(SoundId id) const { return beds_[id].gain; }  // as last set
  int played(SoundId id) const { return played_[id]; }        // shots so far

  // ---- the audio thread's side: interleaved left and right
  void render(float* out, int frames);

 private:
  struct Bed {
    float gain = 0, muffle = 0, focus = 0;
    Vec2 towards;
  };
  struct State {
    Vec2 ear;
    float yaw = 0, volume = 1, wet = 0, seconds = 0.4f;
    std::array<Bed, SND_BEDS> beds;
    std::shared_ptr<const Bank> bank;
  };
  struct Voice {
    Shot shot;
    const Samples* clip = nullptr;
    double pos = 0;
    int wait = 0;
    float l = 0, r = 0, low = 0;
    bool fresh = true;
  };
  struct BedVoice {
    double pos = 0;
    float l = 0, r = 0, cut = 1, lowL = 0, lowR = 0;
  };
  static constexpr int kBlock = 256;
  static constexpr size_t kVoices = 40;
  void block(float* out, int frames);
  void echo(float in, float& l, float& r);

  // the game's side
  bool ready_ = false;
  std::array<Bed, SND_BEDS> beds_;
  std::array<int, SND_COUNT> played_{}, lastTake_{};
  Rng rng_;
  // handed over
  std::mutex mu_;
  State next_;
  std::vector<std::pair<Shot, int>> queue_;  // with the take to play
  // the audio thread's side
  State now_;
  std::vector<std::pair<Shot, int>> arrived_;
  std::vector<Voice> voices_;
  std::array<BedVoice, SND_BEDS> bedVoices_;
  float volume_ = 0, wet_ = 0;
  std::array<std::vector<float>, 4> lines_;  // the echo
  std::array<size_t, 4> at_{};
  std::array<float, 4> damp_{}, feed_{};
};

}  // namespace audio
