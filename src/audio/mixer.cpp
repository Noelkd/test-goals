#include "audio/mixer.h"

#include <algorithm>
#include <cmath>

namespace audio {

namespace {
constexpr size_t kWaiting = 64;                       // shots that nobody has fetched yet; more are dropped
constexpr int kLine[4] = {1433, 1601, 1867, 2053};    // samples; no common divisors, so that echoes do not pile up

// Two ears: equal loudness wherever it comes from. pan: -1 left .. 1 right
void ears(float gain, float pan, float& l, float& r) {
  const float a = (pan + 1.f) * 0.78539816f;
  l = gain * std::cos(a) * 1.41421356f;
  r = gain * std::sin(a) * 1.41421356f;
}
float cutoff(float hz) { return 1.f - std::exp(-6.2831853f * hz / (float)kRate); }
float muffled(float m) { return cutoff(18000.f * std::pow(0.03f, std::clamp(m, 0.f, 1.f))); }  // 540 Hz behind walls
}  // namespace

void Mixer::setBank(std::shared_ptr<const Bank> bank) {
  std::lock_guard<std::mutex> lk(mu_);
  next_.bank = std::move(bank);
  ready_ = next_.bank != nullptr;
}

void Mixer::setListener(Vec2 at, float yaw) {
  std::lock_guard<std::mutex> lk(mu_);
  next_.ear = at;
  next_.yaw = yaw;
}

void Mixer::setVolume(float v) {
  std::lock_guard<std::mutex> lk(mu_);
  next_.volume = std::clamp(v, 0.f, 1.f);
}

void Mixer::setRoom(float wet, float seconds) {
  std::lock_guard<std::mutex> lk(mu_);
  next_.wet = wet;
  next_.seconds = seconds;
}

void Mixer::setBed(SoundId id, float gain, float muffle, Vec2 towards, float focus) {
  beds_[id] = {gain, muffle, focus, towards};
  std::lock_guard<std::mutex> lk(mu_);
  next_.beds[id] = beds_[id];
}

void Mixer::play(const Shot& s) {
  if (!ready_ || s.id >= SND_COUNT || s.gain <= 0.f) return;
  std::lock_guard<std::mutex> lk(mu_);
  const int takes = (int)next_.bank->clips[s.id].size();
  if (takes == 0 || queue_.size() >= kWaiting) return;
  int t = rng_.irange(0, takes - 1);
  if (t == lastTake_[s.id] && takes > 1) t = (t + 1) % takes;
  if (s.take >= 0) t = s.take % takes;
  lastTake_[s.id] = t;
  ++played_[s.id];
  queue_.push_back({s, t});
}

void Mixer::render(float* out, int frames) {
  {
    std::unique_lock<std::mutex> lk(mu_, std::try_to_lock);
    if (lk.owns_lock()) {  // otherwise the game is just writing: next time
      now_ = next_;
      arrived_.swap(queue_);
    }
  }
  if (lines_[0].empty())
    for (int k = 0; k < 4; ++k) lines_[(size_t)k].assign((size_t)kLine[k], 0.f);
  for (auto& [shot, take] : arrived_) {
    Voice v;
    v.shot = shot;
    v.clip = &now_.bank->clips[shot.id][(size_t)take];
    v.wait = (int)(shot.delay * (float)kRate);
    if (voices_.size() < kVoices) {
      voices_.push_back(v);
      continue;
    }
    // all voices are taken: the faintest makes room, unless it is only waiting for its turn
    auto faint = std::min_element(voices_.begin(), voices_.end(), [](const Voice& a, const Voice& b) { return (a.wait > 0 ? 9.f : a.l + a.r) < (b.wait > 0 ? 9.f : b.l + b.r); });
    *faint = v;
  }
  arrived_.clear();
  for (int done = 0; done < frames; done += kBlock) block(out + 2 * done, std::min(kBlock, frames - done));
}

// Four delays that feed each other; what comes round is duller every time.
void Mixer::echo(float in, float& l, float& r) {
  float d[4];
  for (size_t k = 0; k < 4; ++k) {
    d[k] = lines_[k][at_[k]];
    damp_[k] += 0.45f * (d[k] - damp_[k]) + 1e-20f;
    d[k] = damp_[k] * feed_[k];
  }
  l += d[0] + d[2];
  r += d[1] + d[3];
  const float mix[4] = {d[0] + d[1] + d[2] + d[3], d[0] - d[1] + d[2] - d[3], d[0] + d[1] - d[2] - d[3], d[0] - d[1] - d[2] + d[3]};
  for (size_t k = 0; k < 4; ++k) {
    lines_[k][at_[k]] = in + 0.5f * mix[k];
    if (++at_[k] == lines_[k].size()) at_[k] = 0;
  }
}

void Mixer::block(float* out, int frames) {
  std::fill(out, out + 2 * frames, 0.f);
  if (!now_.bank) return;
  const float step = 1.f / (float)frames, sec = (float)frames / (float)kRate;
  const Vec2 right{-std::sin(now_.yaw), std::cos(now_.yaw)}, ahead{std::cos(now_.yaw), std::sin(now_.yaw)};
  float send[kBlock] = {};

  // the beds. Both ears hear the same circle, half a round apart, which makes it wide.
  const float glide = 1.f - std::exp(-sec / 0.35f);
  for (size_t id = 0; id < SND_BEDS; ++id) {
    const Bed& b = now_.beds[id];
    BedVoice& v = bedVoices_[id];
    const Samples& s = now_.bank->clips[id][0];
    float l, r;
    const float len = std::sqrt(b.towards.x * b.towards.x + b.towards.y * b.towards.y);
    ears(b.gain, len > 0.01f ? 0.75f * b.focus * (b.towards.x * right.x + b.towards.y * right.y) / len : 0.f, l, r);
    l = v.l + (l - v.l) * glide, r = v.r + (r - v.r) * glide;
    v.cut += (muffled(b.muffle) - v.cut) * glide;
    const size_t n = s.size(), half = n / 2;
    size_t p = (size_t)v.pos;
    if (l + r + v.l + v.r > 1e-5f) {
      for (int i = 0; i < frames; ++i) {
        const float k = (float)i * step;
        const size_t a = (p + (size_t)i) % n, c = (a + half) % n;
        v.lowL += v.cut * (s[a] - v.lowL);
        v.lowR += v.cut * (s[c] - v.lowR);
        const float x = v.lowL * (v.l + (l - v.l) * k), y = v.lowR * (v.r + (r - v.r) * k);
        out[2 * i] += x, out[2 * i + 1] += y;
        if (id == SND_murmur || id == SND_fire) send[i] += 0.5f * (x + y);  // the rest is outside the room
      }
    }
    v.pos = (double)((p + (size_t)frames) % n);
    v.l = l, v.r = r;
  }

  for (size_t k = 0; k < voices_.size();) {
    Voice& v = voices_[k];
    if (v.wait >= frames) {
      v.wait -= frames;
      ++k;
      continue;
    }
    const Shot& s = v.shot;
    const Vec2 to = s.at - now_.ear;
    const float d = std::sqrt(to.x * to.x + to.y * to.y + s.up * s.up);
    const float fade = std::max(0.f, 1.f - d / s.range);
    float gain = s.gain * s.near / std::max(s.near, d) * std::min(1.f, fade * 2.f) * (1.f - 0.55f * s.muffle), pan = 0, back = 0;
    if (d > 0.05f) {
      const float closeUp = std::min(1.f, d / 1.5f);
      pan = 0.85f * closeUp * (to.x * right.x + to.y * right.y) / d;
      back = closeUp * std::max(0.f, -(to.x * ahead.x + to.y * ahead.y) / d);
    }
    float l, r;
    ears(gain * (1.f - 0.15f * back), pan, l, r);
    if (v.fresh) v.l = l, v.r = r, v.fresh = false;
    const float cut = muffled(std::min(1.f, s.muffle * 0.75f + 0.12f * back + d / 900.f));
    const Samples& c = *v.clip;
    bool over = false;
    for (int i = v.wait; i < frames; ++i) {
      const size_t p = (size_t)v.pos;
      if (p + 1 >= c.size()) {
        over = true;
        break;
      }
      const float f = (float)(v.pos - (double)p), t = (float)i * step;
      v.low += cut * (c[p] + (c[p + 1] - c[p]) * f - v.low);
      const float x = v.low * (v.l + (l - v.l) * t), y = v.low * (v.r + (r - v.r) * t);
      out[2 * i] += x, out[2 * i + 1] += y;
      send[i] += 0.5f * (x + y);
      v.pos += (double)s.rate;
    }
    v.l = l, v.r = r, v.wait = 0;
    if (over) {
      voices_[k] = voices_.back();
      voices_.pop_back();
    } else {
      ++k;
    }
  }

  // the room, the volume, and a soft ceiling instead of a crackle when it all gets too loud
  for (int k = 0; k < 4; ++k) feed_[(size_t)k] = std::pow(0.001f, (float)kLine[k] / ((float)kRate * std::max(0.1f, now_.seconds)));
  const float wet = wet_ + (now_.wet - wet_) * std::min(1.f, sec / 0.2f), vol = volume_ + (now_.volume * now_.volume - volume_) * std::min(1.f, sec / 0.05f);
  auto ceiling = [](float x) {
    const float a = std::fabs(x);
    return a < 0.7f ? x : std::copysign(0.7f + 0.29f * std::tanh((a - 0.7f) / 0.29f), x);
  };
  for (int i = 0; i < frames; ++i) {
    const float k = (float)i * step, g = volume_ + (vol - volume_) * k;
    float l = 0, r = 0;
    echo(send[i], l, r);
    const float w = wet_ + (wet - wet_) * k;
    out[2 * i] = ceiling((out[2 * i] + w * l) * g);
    out[2 * i + 1] = ceiling((out[2 * i + 1] + w * r) * g);
  }
  wet_ = wet, volume_ = vol;
}

}  // namespace audio
