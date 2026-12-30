// Sound: opens the sound card, hands it what the mixer makes, and keeps the volume the player chose.
// What is heard when is decided in src/audio.
#include <algorithm>
#include <chrono>
#include <cstdlib>

#include "game/app.h"
#include "game/ui.h"
#ifdef TEST_GOALS_MOBILE
#include "mobile/mobile.h"
#endif

static audio::Mixer* gMixer = nullptr;  // raylib's callback carries no pointer of ours

std::string App::soundFile() const { return util::pathJoin(opt_.assets, "params/sound.xml"); }

void App::initSound() {
  xml::Node n;
  std::string text, err;
  if (util::readTextFile(soundFile(), text) && xml::parse(text, n, err)) volume_ = std::clamp((float)std::atof(n.attr("volume").c_str()), 0.f, 100.f);
  mixer_.setVolume(volume_ / 100.f);
  InitAudioDevice();
  if (!IsAudioDeviceReady()) {
    sim_.log.warn("No sound device: the island stays silent.");
    return;
  }
  gMixer = &mixer_;
  soundOut_ = LoadAudioStream(audio::kRate, 32, 2);
  SetAudioStreamCallback(soundOut_, [](void* out, unsigned int frames) {
#ifdef TEST_GOALS_MOBILE
    if (!mobile::awake()) return (void)std::fill_n((float*)out, (size_t)frames * 2, 0.f);  // somebody uses the phone for something else
#endif
    gMixer->render((float*)out, (int)frames);
  });
  PlayAudioStream(soundOut_);
  soundBank_ = std::async(std::launch::async, [] { return std::make_shared<const audio::Bank>(audio::makeBank()); });
}

void App::closeSound() {
  if (!IsAudioDeviceReady()) return;
  UnloadAudioStream(soundOut_);
  CloseAudioDevice();
  gMixer = nullptr;
}

void App::updateSound(float dt) {
  if (soundBank_.valid() && soundBank_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) mixer_.setBank(soundBank_.get());
  if (scene_ == Scene::Game) {
    soundscape_.update(mixer_, sim_, crowd_, combat_, dt, (float)speed_);
    soundscape_.birds(mixer_, sim_, birds_.takeCalls());
    soundscape_.herds(mixer_, sim_, herds_.all(), dt, (float)speed_);
  } else {
    audio::Soundscape::silence(mixer_);
  }
  if (volumeChanged_ && modal_ != Modal::Pause) {
    volumeChanged_ = false;
    util::writeTextFile(soundFile(), util::fmt("<sound volume=\"%.0f\"/>\n", volume_));
  }
}

void App::drawVolume(Rectangle r) {
  if (!ui::sliderF(r, "Sound volume", volume_, 0, 100, 0, "%")) return;
  mixer_.setVolume(volume_ / 100.f);
  volumeChanged_ = true;
}
