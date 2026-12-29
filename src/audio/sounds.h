#pragma once
// Every sound of the game, computed when it starts: there are no recordings. Nothing here plays anything;
// see audio/mixer.h for that and audio/soundscape.h for what is heard when.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace audio {

constexpr int kRate = 44100;  // samples per second, one channel

enum SoundId : uint8_t {
  // beds: they run in a circle for as long as the game does, louder or softer
  SND_wind = 0, SND_sea, SND_river, SND_leaves, SND_murmur, SND_fire,
  SND_BEDS,
  // birds
  SND_songbird = SND_BEDS, SND_songbirdAlarm, SND_crow, SND_crowAlarm, SND_gull, SND_owl, SND_hen, SND_henAlarm, SND_rooster,
  // the fields and the town
  SND_moo, SND_baa, SND_bleat, SND_cricket, SND_bell, SND_voice, SND_anvil, SND_hammer, SND_saw, SND_chisel,
  // performers and their crowd (whole tunes, each take another one)
  SND_lute, SND_pipe, SND_drum, SND_applause, SND_coin,
  // fighting
  SND_swish, SND_swishHeavy, SND_clang, SND_knock, SND_cut, SND_thump, SND_fall, SND_grunt, SND_draw, SND_sheathe, SND_rustle,
  SND_COUNT
};
const char* soundName(uint8_t id);

using Samples = std::vector<float>;  // -1..1

struct Bank {
  std::array<std::vector<Samples>, SND_COUNT> clips;  // a few takes of each sound, so that it does not repeat itself
};
// The same seed always gives the same sounds. Takes a moment: call it away from the frame loop.
Bank makeBank(uint64_t seed = 1);

// 16-bit WAV file; false if it cannot be written. Two channels are interleaved.
bool writeWav(const std::string& path, const Samples& samples, int channels);

}  // namespace audio
