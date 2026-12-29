#include "audio/sounds.h"

#include <algorithm>
#include <cmath>
#include <fstream>

#include "core/rng.h"

// GUESS: every pitch, length and loudness below was set from how such sounds are built and from measurements,
// not by ear; tune them by listening (test_goals_sim --sounds DIR writes them all to files).
namespace audio {

namespace {
constexpr float kTau = 6.2831853f;

int samples(float seconds) { return (int)(seconds * (float)kRate); }
float noise(Rng& r) { return r.f() * 2.f - 1.f; }
float smooth(float x) { return x <= 0.f ? 0.f : (x >= 1.f ? 1.f : x * x * (3.f - 2.f * x)); }

// ---- filters
struct OnePole {
  float a = 1.f, y = 0.f;
  explicit OnePole(float hz) { set(hz); }
  void set(float hz) { a = 1.f - std::exp(-kTau * hz / (float)kRate); }
  float low(float x) { return y += a * (x - y); }
  float high(float x) { return x - low(x); }
};

struct Resonator {  // band-pass with a peak of 1 at its centre
  float b = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  void set(float hz, float q) {
    const float w = kTau * std::min(hz, 0.45f * (float)kRate) / (float)kRate, al = std::sin(w) / (2.f * q), n = 1.f / (1.f + al);
    b = al * n;
    a1 = -2.f * std::cos(w) * n;
    a2 = (1.f - al) * n;
  }
  float operator()(float x) {
    const float y = b * (x - x2) - a1 * y1 - a2 * y2;
    x2 = x1, x1 = x, y2 = y1, y1 = y;
    return y;
  }
};

// ---- building blocks. Those with `wrap` run over the end into the beginning, which is what a bed needs.
void put(Samples& s, int i, float v, bool wrap = false) {
  if (wrap) i %= (int)s.size();
  if (i >= 0 && i < (int)s.size()) s[(size_t)i] += v;
}

// A short rush of noise between two pitches that dies away.
void burst(Samples& s, float at, float decay, float gain, float lo, float hi, Rng& r, bool wrap = false) {
  OnePole h(lo), l(hi), l2(hi);
  const int n = samples(decay * 7.f), i0 = samples(at), rise = std::max(8, samples(0.0008f));
  for (int i = 0; i < n; ++i) {
    const float env = std::exp(-(float)i / ((float)kRate * decay)) * std::min(1.f, (float)i / (float)rise);
    put(s, i0 + i, gain * env * l2.low(l.low(h.high(noise(r)))), wrap);
  }
}

// One way in which a struck thing rings.
void ring(Samples& s, float at, float hz, float decay, float gain, Rng& r) {
  const int n = std::min((int)s.size() - samples(at), samples(decay * 7.f)), i0 = samples(at);
  const float w = kTau * hz / (float)kRate, ph = r.f() * kTau, rise = 0.0006f * (float)kRate;
  for (int i = 0; i < n; ++i)
    put(s, i0 + i, gain * std::min(1.f, (float)i / rise) * std::exp(-(float)i / ((float)kRate * decay)) * std::sin(w * (float)i + ph));
}

// A dull blow: a low tone that drops as it dies.
void thud(Samples& s, float at, float hz, float decay, float gain) {
  const int n = samples(decay * 7.f), i0 = samples(at);
  float ph = 0;
  for (int i = 0; i < n; ++i) {
    const float t = (float)i / (float)kRate;
    ph += kTau * hz * (0.55f + 0.9f * std::exp(-t / (decay * 0.5f))) / (float)kRate;
    put(s, i0 + i, gain * std::exp(-t / decay) * std::min(1.f, t / 0.002f) * std::sin(ph));
  }
}

// One pulse of a pure tone.
void pip(Samples& s, float at, float len, float hz) {
  const int n = samples(len), i0 = samples(at);
  for (int i = 0; i < n; ++i) put(s, i0 + i, std::sin(3.14159f * (float)i / (float)n) * std::sin(kTau * hz * (float)i / (float)kRate));
}

// A whistled note gliding between two pitches; warble shakes it. Birds are made of these.
float whistle(Samples& s, float at, float len, float from, float to, float gain, float warbleHz = 0, float warble = 0, float edge = 0.1f) {
  const int n = samples(len), i0 = samples(at);
  float ph = 0;
  for (int i = 0; i < n; ++i) {
    const float k = (float)i / (float)n, t = (float)i / (float)kRate;
    const float hz = from + (to - from) * smooth(k) + warble * std::sin(kTau * warbleHz * t);
    ph += kTau * hz / (float)kRate;
    const float env = std::sin(k * 3.14159f);
    put(s, i0 + i, gain * std::sqrt(std::max(0.f, env)) * (std::sin(ph) + edge * std::sin(2.f * ph)));
  }
  return at + len;
}

// Slow ups and downs, 0..1, that come round again after `n` samples.
struct Swell {
  float ph[4], w[4], gain[4], sum = 0;
  Swell(int n, int slowest, Rng& r) {
    for (int k = 0; k < 4; ++k) {
      w[k] = kTau * (float)(slowest * (k + 1) + r.irange(0, slowest)) / (float)n;
      ph[k] = r.f() * kTau;
      gain[k] = 1.f / (float)(k + 1);
      sum += gain[k];
    }
  }
  float at(int i) const {
    float v = 0;
    for (int k = 0; k < 4; ++k) v += gain[k] * std::sin(w[k] * (float)i + ph[k]);
    return 0.5f + 0.5f * v / sum;
  }
};

// Joins the end of a steady noise to its beginning: `extra` samples past the end fade out over the start.
Samples closeCircle(Samples s, int extra) {
  const int n = (int)s.size() - extra;
  for (int i = 0; i < extra; ++i) {
    const float k = (float)i / (float)extra;
    s[(size_t)i] = s[(size_t)i] * std::sqrt(k) + s[(size_t)(n + i)] * std::sqrt(1.f - k);
  }
  s.resize((size_t)n);
  return s;
}

// The loudest twentieth of a second (or the whole of a bed) is brought to `level`. Deep tones count for less, as they do to the ear.
void setLevel(Samples& s, float level, bool bed) {
  OnePole h(220.f);
  const int win = bed ? (int)s.size() : samples(0.05f);
  double e = 0, best = 1e-12;
  std::vector<float> sq(s.size());
  float peak = 1e-6f;
  for (size_t i = 0; i < s.size(); ++i) {
    const float v = h.high(s[i]);
    sq[i] = v * v + 0.1f * s[i] * s[i];
    e += sq[i];
    if (i >= (size_t)win) e -= sq[i - (size_t)win];
    best = std::max(best, e);
    peak = std::max(peak, std::fabs(s[i]));
  }
  const float g = std::min(level / (float)std::sqrt(best / win), 0.95f / peak);
  for (float& v : s) v *= g;
}

Samples take(Samples s, float level = 0.2f) {
  setLevel(s, level, false);
  const int out = std::min((int)s.size() / 4, samples(0.02f));
  for (int i = 0; i < out; ++i) s[s.size() - 1 - (size_t)i] *= (float)i / (float)out;
  for (int i = 0; i < 24 && i < (int)s.size(); ++i) s[(size_t)i] *= (float)i / 24.f;
  return s;
}
Samples blank(float seconds) { return Samples((size_t)samples(seconds), 0.f); }

// ---- voices: a buzzing source through the resonances of a mouth that moves from vowel to vowel
struct Vowel { float f1, f2, f3; };
const Vowel kVowels[] = {{700, 1150, 2500}, {550, 1750, 2500}, {320, 2200, 2900}, {480, 900, 2400}, {340, 850, 2300}, {500, 1450, 2450}, {620, 1350, 2500}};

Samples voice(const std::vector<Vowel>& syl, const std::vector<float>& len, float pitch0, float pitch1, float size, float breath, Rng& r) {
  float total = 0;
  for (float l : len) total += l;
  Samples s = blank(total + 0.05f);
  Resonator f1, f2, f3, hiss;
  hiss.set(3200.f * size, 1.f);
  float ph = 0, last = 0, t0 = 0;
  size_t k = 0;
  const int n = samples(total);
  Vowel v = syl[0];
  const float shake = r.range(0.7f, 1.3f);
  for (int i = 0; i < n; ++i) {
    const float t = (float)i / (float)kRate;
    while (k + 1 < len.size() && t >= t0 + len[k]) t0 += len[k++];
    if (i % 32 == 0) {  // the mouth takes some 30 ms to get anywhere
      const float g = 0.025f;
      v.f1 += (syl[k].f1 - v.f1) * g, v.f2 += (syl[k].f2 - v.f2) * g, v.f3 += (syl[k].f3 - v.f3) * g;
      f1.set(v.f1 * size, 6.f), f2.set(v.f2 * size, 9.f), f3.set(v.f3 * size, 10.f);
    }
    const float u = (t - t0) / len[k], env = smooth(u / 0.22f) * smooth((1.f - u) / 0.3f);
    const float hz = (pitch0 + (pitch1 - pitch0) * t / total) * (1.f + 0.05f * std::sin(u * 3.14159f) + 0.012f * std::sin(kTau * 5.f * shake * t));
    ph += hz / (float)kRate;
    ph -= std::floor(ph);
    const float open = ph < 0.4f ? smooth(ph / 0.4f) : (ph < 0.56f ? 1.f - (ph - 0.4f) * (ph - 0.4f) / 0.0256f : 0.f);
    const float src = (open - last) * 9.f + breath * noise(r) * (0.3f + open);
    last = open;
    const float onset = u < 0.12f ? 0.10f * hiss(noise(r)) : 0.f;
    s[(size_t)i] = env * (f1(src) + 0.55f * f2(src) + 0.25f * f3(src)) + onset * env;
  }
  return s;
}

Samples phrase(Rng& r) {  // somebody saying something, too far off to follow
  const bool high = r.chance(0.5f);
  const int n = r.irange(3, 8);
  std::vector<Vowel> syl;
  std::vector<float> len;
  for (int i = 0; i < n; ++i) {
    syl.push_back(kVowels[r.irange(0, 6)]);
    len.push_back(r.range(0.11f, 0.2f) * (i + 1 == n ? 1.5f : 1.f));
  }
  const float p = high ? r.range(185.f, 235.f) : r.range(95.f, 135.f);
  return voice(syl, len, p * 1.08f, p * (r.chance(0.25f) ? 1.2f : 0.85f), high ? 1.16f : 1.f, 0.08f, r);
}

// ---- the beds
// Steady on purpose: noise that swells every few seconds is heard as surf, however far the sea is.
Samples windBed(Rng& r) {
  const int n = samples(23.f), x = samples(2.f);
  Swell pitch(n, 1, r);
  Samples s((size_t)(n + x));
  Resonator a;
  OnePole low(110.f), dull(700.f);
  for (int i = 0; i < n + x; ++i) {
    const float p = pitch.at(i), w = noise(r);
    if (i % 64 == 0) a.set(190.f + 110.f * p, 0.9f);
    s[(size_t)i] = dull.low(a(w)) + 0.3f * low.low(w);
  }
  return closeCircle(std::move(s), x);
}

Samples seaBed(Rng& r) {
  const int n = samples(23.f), x = samples(2.f);
  Samples s((size_t)(n + x));
  OnePole l(420.f), l2(420.f), h(50.f);
  for (auto& v : s) v = 0.55f * h.high(l2.low(l.low(noise(r))));
  s = closeCircle(std::move(s), x);
  // four waves: each swells, breaks and hisses back over the shingle
  float at = 0;
  for (int k = 0; k < 4; ++k, at += 23.f / 4.f) {
    const int i0 = samples(at + r.range(-0.7f, 0.7f) + 1.f), len = samples(6.2f);
    const float g = r.range(0.6f, 1.f), crest = r.range(1.7f, 2.3f);
    OnePole a(500.f), b(500.f), c(60.f), d(1800.f);
    for (int i = 0; i < len; ++i) {
      const float t = (float)i / (float)kRate;
      const float swell = t < crest ? std::pow(t / crest, 2.2f) : std::exp(-(t - crest) / 1.1f);
      const float back = t < crest ? 0.f : smooth((t - crest) / 0.8f) * std::exp(-(t - crest) / 1.5f);
      if (i % 32 == 0) a.set(300.f + 3200.f * swell), b.set(500.f + 4500.f * swell);
      const float w = noise(r), end = smooth((6.2f - t) / 0.8f);
      put(s, i0 + i, end * g * (0.55f * swell * c.high(b.low(a.low(w))) + 0.07f * back * d.high(w)), true);
    }
  }
  return s;
}

Samples riverBed(Rng& r) {
  const int n = samples(11.f), x = samples(1.f);
  Swell sw(n, 9, r);
  Samples s((size_t)(n + x));
  OnePole l(1500.f), l2(2600.f), h(260.f);
  for (int i = 0; i < n + x; ++i) s[(size_t)i] = (0.7f + 0.3f * sw.at(i)) * 0.30f * h.high(l2.low(l.low(noise(r))));
  s = closeCircle(std::move(s), x);
  for (int k = 0; k < 900; ++k) {  // bubbles
    const float hz = 380.f * std::pow(5.f, r.f()), len = r.range(0.012f, 0.05f), g = 0.09f * r.f() * r.f();
    const int i0 = r.irange(0, n - 1), m = samples(len);
    float ph = 0;
    for (int i = 0; i < m; ++i) {
      const float u = (float)i / (float)m;
      ph += kTau * hz * (1.f + 0.35f * u) / (float)kRate;
      put(s, i0 + i, g * std::sin(ph) * u * (1.f - u) * (1.f - u) * 6.7f, true);
    }
  }
  return s;
}

Samples leavesBed(Rng& r) {  // thousands of leaves touching, not a hiss
  const float len = 19.f;
  Samples s = blank(len);
  for (int k = 0; k < 5200; ++k)
    burst(s, r.range(0.f, len - 0.001f), r.range(0.0015f, 0.007f), 0.05f + 0.6f * std::pow(r.f(), 4.f), 1100.f, r.range(2600.f, 6500.f), r, true);
  return s;
}

Samples cricket(Rng& r) {  // one insect: a chirp or two
  Samples s = blank(1.5f);
  const float hz = r.range(3700.f, 4500.f), trill = r.range(27.f, 33.f);
  float t = 0.01f;
  for (int c = 0, n = r.irange(1, 2); c < n; ++c, t += r.range(0.45f, 0.6f))
    for (int p = 0; p < 4; ++p) pip(s, t + (float)p / trill, 0.018f, hz);
  return s;
}

Samples murmurBed(const std::vector<Samples>& phrases, Rng& r) {
  const int n = samples(15.f);
  Samples s((size_t)n, 0.f);
  for (int k = 0; k < 130; ++k) {
    const Samples& p = phrases[(size_t)r.irange(0, (int)phrases.size() - 1)];
    const float rate = r.range(0.88f, 1.14f), g = r.range(0.25f, 1.f);
    const int i0 = r.irange(0, n - 1), m = (int)((float)p.size() / rate) - 2;
    OnePole l(r.range(900.f, 2600.f));  // farther off, duller
    for (int i = 0; i < m; ++i) {
      const float x = (float)i * rate;
      const size_t j = (size_t)x;
      put(s, i0 + i, g * l.low(p[j] + (p[j + 1] - p[j]) * (x - (float)j)), true);
    }
  }
  return s;
}

Samples fireBed(Rng& r) {
  const int n = samples(12.f), x = samples(1.f);
  Swell sw(n, 14, r);
  Samples s((size_t)(n + x));
  OnePole l(260.f), l2(420.f), h(60.f), air(1200.f);
  for (int i = 0; i < n + x; ++i) {
    const float w = noise(r);
    s[(size_t)i] = (0.5f + 0.5f * sw.at(i)) * (1.1f * h.high(l2.low(l.low(w))) + 0.02f * air.high(w));
  }
  s = closeCircle(std::move(s), x);
  for (int k = 0; k < 150; ++k) burst(s, r.range(0.f, 11.99f), r.range(0.001f, 0.007f), 0.08f + 1.1f * std::pow(r.f(), 5.f), 700.f, r.range(2500.f, 9000.f), r, true);
  return s;
}

// ---- birds
Samples songbird(int kind, Rng& r) {
  Samples s = blank(2.6f);
  float t = 0.01f;
  if (kind == 0) {  // falling whistles, faster and faster
    const float hz = r.range(3600.f, 4300.f);
    for (int k = 0; k < 9; ++k) t = whistle(s, t, 0.13f - 0.008f * (float)k, hz * (1.12f - 0.03f * (float)k), hz * (0.8f - 0.03f * (float)k), 1.f) + 0.05f;
  } else if (kind == 1) {  // two notes, over and over
    const float hz = r.range(3300.f, 3900.f);
    for (int k = 0, n = r.irange(3, 5); k < n; ++k) {
      t = whistle(s, t, 0.12f, hz * 1.3f, hz * 1.27f, 0.9f) + 0.03f;
      t = whistle(s, t, 0.16f, hz, hz * 0.97f, 1.f) + 0.07f;
    }
  } else if (kind == 2) {  // a slow, rich song that ends in a twitter
    for (int k = 0, n = r.irange(4, 6); k < n; ++k)
      t = whistle(s, t, r.range(0.12f, 0.26f), r.range(1700.f, 2500.f), r.range(1700.f, 2600.f), 1.f, r.range(14.f, 24.f), 60.f, 0.2f) + r.range(0.03f, 0.08f);
    for (int k = 0; k < 6; ++k) t = whistle(s, t, 0.035f, r.range(4200.f, 5400.f), r.range(3400.f, 5000.f), 0.35f) + 0.018f;
  } else {  // a trill
    const float hz = r.range(4300.f, 5200.f);
    t = whistle(s, t, 0.18f, hz * 0.8f, hz * 0.86f, 0.7f) + 0.05f;
    whistle(s, t, r.range(0.7f, 1.1f), hz, hz * 0.93f, 1.f, 24.f, 420.f);
  }
  return s;
}

Samples owl(Rng& r) {
  Samples s = blank(3.3f);
  const float hz = r.range(330.f, 390.f);
  const float at[] = {0.05f, 1.15f, 1.5f, 1.85f}, len[] = {0.62f, 0.2f, 0.22f, 1.1f};
  for (int k = 0; k < 4; ++k) whistle(s, at[k], len[k], hz * 1.04f, hz * 0.95f, k == 1 || k == 2 ? 0.6f : 1.f, 6.f, k == 3 ? 7.f : 0.f, 0.12f);
  return s;
}

Samples gull(Rng& r) {
  Samples s = blank(2.4f);
  float t = 0.02f;
  Resonator m;
  m.set(1900.f, 1.4f);
  for (int k = 0, n = r.irange(2, 5); k < n; ++k) {
    const float len = r.range(0.28f, 0.42f), hz = r.range(820.f, 980.f);
    const int m0 = samples(t), c = samples(len);
    float ph = 0;
    for (int i = 0; i < c; ++i) {
      const float u = (float)i / (float)c, f = hz * (0.85f + 0.42f * smooth(u / 0.2f) - 0.4f * u);
      ph += f / (float)kRate;
      ph -= std::floor(ph);
      // a rough, throaty tone rich in overtones
      float v = 0;
      for (int o = 1; o <= 6; ++o) v += std::sin(kTau * ph * (float)o) / std::sqrt((float)o);
      put(s, m0 + i, std::sin(u * 3.14159f) * m(v * (0.85f + 0.15f * noise(r))));
    }
    t += len + r.range(0.04f, 0.12f);
  }
  return s;
}

Samples rooster(Rng& r) {
  Vowel a{650, 1500, 2600}, o{750, 1250, 2700}, u{500, 1150, 2500};
  Samples s;
  auto say = [&](Vowel v, float len, float p0, float p1) {
    Samples c = voice({v}, {len}, p0, p1, 1.5f, 0.12f, r);
    s.insert(s.end(), c.begin(), c.end() - samples(0.03f));
  };
  say(a, 0.16f, 430.f, 480.f), say(u, 0.13f, 520.f, 560.f), say(o, 0.3f, 640.f, 760.f), say(u, 0.95f, 740.f, 430.f);
  return s;
}

Samples crow(bool alarm, Rng& r) {
  Samples s = blank(2.2f);
  Resonator lo, hi;
  lo.set(1250.f, 2.2f), hi.set(2300.f, 2.5f);
  float t = 0.01f;
  for (int k = 0, n = alarm ? r.irange(4, 6) : r.irange(2, 3); k < n; ++k) {
    const float len = alarm ? 0.14f : r.range(0.26f, 0.34f), hz = r.range(440.f, 500.f) * (alarm ? 1.15f : 1.f);
    const int i0 = samples(t), c = samples(len);
    float ph = 0;
    for (int i = 0; i < c; ++i) {
      const float u = (float)i / (float)c, f = hz * (1.05f - 0.25f * u) * (1.f + 0.03f * noise(r));
      ph += f / (float)kRate;
      ph -= std::floor(ph);
      const float v = (ph * 2.f - 1.f) + 0.5f * noise(r) * (0.4f + ph);  // a rattling throat
      put(s, i0 + i, smooth(u / 0.1f) * smooth((1.f - u) / 0.35f) * (lo(v) + 0.6f * hi(v)));
    }
    t += len + (alarm ? 0.06f : r.range(0.14f, 0.2f));
  }
  return s;
}

Samples hen(bool alarm, Rng& r) {  // clucks; frightened, a squawk on top
  const Vowel uh{620, 1350, 2600}, ah{950, 1700, 3000};
  Samples s;
  auto say = [&](Vowel v, float len, float p0, float p1, float gap) {
    const Samples c = voice({v}, {len}, p0, p1, 1.3f, 0.2f, r);
    s.insert(s.end(), c.begin(), c.begin() + samples(len));
    s.resize(s.size() + (size_t)samples(gap), 0.f);
  };
  for (int k = 0, n = alarm ? 3 : r.irange(3, 6); k < n; ++k) say(uh, r.range(0.05f, 0.08f), r.range(330.f, 390.f), 290.f, alarm ? 0.05f : r.range(0.1f, 0.24f));
  if (alarm || r.chance(0.4f)) say(ah, alarm ? 0.42f : 0.26f, 480.f, alarm ? 720.f : 560.f, 0.02f);
  return s;
}

Samples lowing(Rng& r) {  // a cow: the mouth opens, and closes again
  return voice({{260, 700, 2100}, {520, 1000, 2300}, {300, 760, 2100}}, {0.35f, r.range(0.7f, 1.1f), 0.35f}, r.range(120.f, 150.f), r.range(100.f, 115.f), 0.62f, 0.25f, r);
}

Samples bleat(bool goat, Rng& r) {  // the voice trembles
  const float len = r.range(0.55f, 0.9f), rate = goat ? 11.f : 8.f;
  Samples s = voice({goat ? Vowel{800, 1900, 3000} : Vowel{640, 1500, 2600}}, {len}, goat ? r.range(330.f, 400.f) : r.range(230.f, 280.f), goat ? 290.f : 205.f, goat ? 1.15f : 0.95f, 0.3f, r);
  for (size_t i = 0; i < s.size(); ++i) s[i] *= 0.62f + 0.38f * std::sin(kTau * rate * (float)i / (float)kRate);
  return s;
}

Samples songbirdAlarm(Rng& r) {  // hard, quick notes
  Samples s = blank(0.8f);
  float t = 0.01f;
  for (int k = 0, n = r.irange(5, 8); k < n; ++k) t = whistle(s, t, 0.028f, r.range(5000.f, 5600.f), 3300.f, 1.f, 0, 0, 0.3f) + r.range(0.045f, 0.06f);
  return s;
}

// ---- things that are struck
Samples bell(Rng& r) {
  Samples s = blank(7.f);
  const float f = 294.f;
  const struct { float ratio, decay, gain; } m[] = {{0.5f, 3.2f, 0.5f}, {1.f, 2.2f, 0.75f}, {1.19f, 1.8f, 0.6f}, {1.5f, 1.1f, 0.3f}, {2.f, 1.3f, 0.8f},
                                                     {2.52f, 0.6f, 0.3f}, {2.67f, 0.55f, 0.25f}, {3.01f, 0.5f, 0.35f}, {4.17f, 0.3f, 0.25f}, {5.43f, 0.18f, 0.18f}};
  for (auto& k : m) ring(s, 0, f * k.ratio, k.decay, k.gain, r), ring(s, 0, f * k.ratio * 1.0022f, k.decay, k.gain * 0.5f, r);
  burst(s, 0, 0.012f, 0.6f, 500.f, 5000.f, r);
  return s;
}

Samples metal(float seconds, float lo, float hi, int modes, float decay, Rng& r) {
  Samples s = blank(seconds);
  for (int k = 0; k < modes; ++k) {
    const float u = ((float)k + r.f()) / (float)modes, hz = lo * std::pow(hi / lo, u);
    ring(s, 0, hz, decay * r.range(0.5f, 1.3f) * (1.f - 0.6f * u), r.range(0.4f, 1.f) * (1.f - 0.4f * u), r);
  }
  return s;
}

Samples anvil(Rng& r) {
  Samples s = metal(1.1f, 1500.f, 7000.f, 7, 0.16f, r);
  thud(s, 0, 190.f, 0.03f, 1.6f);
  burst(s, 0, 0.004f, 2.5f, 900.f, 8000.f, r);
  return s;
}

Samples wood(float base, float decay, float gain, float seconds, Rng& r) {
  Samples s = blank(seconds);
  for (float k : {1.f, 2.1f, 3.4f, 5.2f}) ring(s, 0, base * k * r.range(0.95f, 1.05f), decay / std::sqrt(k), gain / k, r);
  burst(s, 0, 0.006f, gain * 1.2f, 300.f, 4500.f, r);
  return s;
}

Samples saw(Rng& r) {
  Samples s = blank(2.4f);
  Resonator a, b;
  a.set(1500.f, 1.2f), b.set(3300.f, 1.5f);
  const int strokes = 5;
  const float len = 0.44f;
  float ph = 0;
  for (int i = 0; i < samples(len * strokes); ++i) {
    const float t = (float)i / (float)kRate, u = std::fmod(t, len) / len;
    const bool push = ((int)(t / len) & 1) == 0;
    ph += (60.f + 70.f * std::sin(3.14159f * u)) / (float)kRate;
    const float teeth = 0.35f + 0.65f * std::pow(0.5f + 0.5f * std::sin(kTau * ph), 2.f), w = noise(r);
    s[(size_t)i] = std::pow(std::sin(3.14159f * u), 0.7f) * teeth * (push ? 1.f : 0.6f) * (a(w) + (push ? 0.7f : 1.1f) * b(w));
  }
  return s;
}

// ---- music
// A tune in an old mode: two lines of four bars, the first played twice. Pitches are steps of the scale, -1 rests.
struct Note { float at, len; int step; };
std::vector<Note> tune(float beat, Rng& r, float* total) {
  std::vector<Note> line[2], all;
  for (auto& l : line) {
    int step = r.irange(2, 5);
    for (int bar = 0; bar < 4; ++bar)
      for (float t = 0; t < 2.99f;) {  // three beats to the bar: long and short, or three even ones
        const bool last = bar == 3;
        const float len = last ? 3.f : (r.chance(0.35f) ? 2.f : (r.chance(0.3f) ? 0.5f : 1.f));
        const float fit = std::min(len, 3.f - t);
        l.push_back({((float)bar * 3.f + t) * beat, fit * beat, last ? 0 : step});
        step = std::clamp(step + r.irange(-2, 2), 0, 8);
        t += fit;
      }
  }
  float at = 0;
  for (int k : {0, 0, 1}) {
    for (Note n : line[k]) n.at += at, all.push_back(n);
    at += 12.f * beat;
  }
  *total = at;
  return all;
}
float dorian(float base, int step) {
  static const int kSemis[7] = {0, 2, 3, 5, 7, 9, 10};
  return base * std::pow(2.f, ((float)kSemis[step % 7] + 12.f * (float)(step / 7)) / 12.f);
}

// A plucked string: a burst of noise that goes round and round, duller each time.
void pluck(Samples& s, float at, float hz, float gain, float decay, Rng& r) {
  std::vector<float> loop((size_t)std::max(2, (int)((float)kRate / hz)));
  OnePole soft(3800.f);
  float mean = 0;
  for (float& v : loop) v = soft.low(noise(r)), mean += v;
  for (float& v : loop) v -= mean / (float)loop.size();
  const float keep = std::pow(0.001f, 1.f / (decay * hz));
  size_t k = 0;
  for (int i = 0, i0 = samples(at), n = samples(decay); i < n; ++i) {
    const size_t next = (k + 1) % loop.size();
    put(s, i0 + i, gain * loop[k] * smooth((float)(n - i) / 2000.f));
    loop[k] = keep * 0.5f * (loop[k] + loop[next]);
    k = next;
  }
}

Samples lute(Rng& r) {
  float total = 0;
  const float beat = r.range(0.30f, 0.36f), base = r.range(210.f, 235.f);
  const std::vector<Note> notes = tune(beat, r, &total);
  Samples s = blank(total + 1.2f);
  for (const Note& n : notes) pluck(s, n.at, dorian(base, n.step), 1.f, 1.1f, r);
  for (float t = 0; t < total - 0.1f; t += 3.f * beat) pluck(s, t, base * (r.chance(0.7f) ? 0.5f : 0.75f), 0.9f, 1.6f, r);  // the bass string
  return s;
}

Samples pipe(Rng& r) {
  float total = 0;
  const float beat = r.range(0.27f, 0.33f), base = r.range(560.f, 620.f);
  const std::vector<Note> notes = tune(beat, r, &total);
  Samples s = blank(total + 0.3f);
  for (const Note& n : notes) {
    const float hz = dorian(base, n.step);
    whistle(s, n.at, n.len * 0.94f, hz * 0.985f, hz, 1.f, 5.2f, n.len > beat * 1.5f ? hz * 0.008f : 0.f, 0.22f);
    burst(s, n.at, 0.012f, 0.25f, hz, 5000.f, r);  // the breath
  }
  return s;
}

Samples drum(Rng& r) {
  const float beat = r.range(0.21f, 0.25f);
  Samples s = blank(beat * 48.f + 0.4f);
  bool hit[12];
  for (int k = 0; k < 12; ++k) hit[k] = k % 6 == 0 || (k % 6 == 3 ? r.chance(0.8f) : r.chance(0.5f));
  for (int k = 0; k < 48; ++k) {
    const bool roll = k >= 44;
    if (!hit[k % 12] && !roll) continue;
    const bool heavy = k % 6 == 0;
    thud(s, (float)k * beat, heavy ? 125.f : 210.f, heavy ? 0.10f : 0.05f, heavy ? 1.5f : 0.8f);
    burst(s, (float)k * beat, 0.012f, heavy ? 0.9f : 1.3f, 300.f, 3200.f, r);
  }
  return s;
}

Samples applause(Rng& r) {
  const float len = 3.6f;
  Samples s = blank(len);
  for (int p = 0; p < 9; ++p) {
    const float every = r.range(0.19f, 0.28f), lo = r.range(500.f, 900.f), loud = r.range(0.5f, 1.f), stop = r.range(2.2f, 3.3f);
    for (float t = r.range(0.f, 0.5f); t < stop; t += every * r.range(0.93f, 1.07f)) burst(s, t, 0.009f, loud, lo, lo * 3.2f, r);
  }
  return s;
}

// ---- weapons
Samples swish(float len, float lo, float hi, Rng& r) {
  Samples s = blank(len);
  Resonator a, b;
  OnePole h(150.f);
  const float mid = r.range(0.45f, 0.58f);
  for (size_t i = 0; i < s.size(); ++i) {
    const float u = (float)i / (float)s.size(), z = (u - mid) / 0.2f, e = std::exp(-z * z);
    if (i % 16 == 0) a.set(lo + (hi - lo) * e, 1.6f), b.set((lo + (hi - lo) * e) * 2.1f, 2.f);
    const float w = noise(r);
    s[i] = e * smooth(u * 8.f) * smooth((1.f - u) * 8.f) * h.high(a(w) + 0.4f * b(w));
  }
  return s;
}

Samples clang(Rng& r) {
  Samples s = metal(1.0f, 1100.f, 8500.f, 14, 0.14f, r);
  burst(s, 0, 0.005f, 5.f, 800.f, 9000.f, r);
  burst(s, r.range(0.018f, 0.035f), 0.012f, 1.6f, 2500.f, 9000.f, r);  // blades grate on each other
  thud(s, 0, 170.f, 0.035f, 2.2f);
  return s;
}

Samples cut(Rng& r) {
  Samples s = blank(0.45f);
  burst(s, 0, 0.012f, 1.6f, 1200.f, 6500.f, r);
  burst(s, 0.006f, 0.045f, 2.4f, 180.f, 1500.f, r);
  for (int k = 0; k < 5; ++k) burst(s, 0.02f + r.range(0.f, 0.08f), 0.006f, 0.7f, 500.f, 2600.f, r);
  thud(s, 0, 105.f, 0.05f, 1.0f);
  return s;
}

Samples thump(Rng& r) {
  Samples s = blank(0.45f);
  thud(s, 0, r.range(95.f, 120.f), 0.07f, 1.4f);
  burst(s, 0, 0.022f, 3.0f, 120.f, 900.f, r);
  burst(s, 0.003f, 0.02f, 0.5f, 900.f, 3500.f, r);
  return s;
}

Samples rustle(float seconds, Rng& r) {
  Samples s = blank(seconds);
  for (int k = 0; k < (int)(seconds * 30.f); ++k) burst(s, r.range(0.f, seconds * 0.75f), r.range(0.01f, 0.03f), r.range(0.2f, 0.8f), 700.f, 3800.f, r);
  return s;
}

Samples fall(Rng& r) {
  Samples s = rustle(0.8f, r);
  for (float& v : s) v *= 0.35f;
  thud(s, 0.08f, 85.f, 0.09f, 1.5f), burst(s, 0.08f, 0.04f, 2.2f, 100.f, 800.f, r);
  const float t = r.range(0.22f, 0.32f);
  thud(s, t, 70.f, 0.08f, 1.0f), burst(s, t, 0.03f, 1.2f, 100.f, 700.f, r);
  return s;
}

Samples steelSlide(bool out, Rng& r) {  // a blade leaving its sheath, or going back
  Samples s = blank(out ? 0.95f : 0.6f);
  Resonator a, b;
  const float len = out ? 0.3f : 0.34f;
  for (int i = 0; i < samples(len); ++i) {
    const float u = (float)i / (float)samples(len), k = out ? u : 1.f - u;
    if (i % 16 == 0) a.set(1700.f + 2600.f * k, 3.f), b.set(4200.f + 2600.f * k, 5.f);
    const float w = noise(r);
    s[(size_t)i] = smooth(u / 0.15f) * smooth((1.f - u) / 0.08f) * (0.4f + 0.6f * k) * (a(w) + 0.8f * b(w));
  }
  if (out) {
    for (int k = 0; k < 7; ++k) ring(s, len * 0.92f, r.range(2300.f, 7200.f), r.range(0.06f, 0.16f), 0.06f, r);
  } else {
    thud(s, len, 210.f, 0.025f, 0.6f), burst(s, len, 0.008f, 0.8f, 400.f, 3000.f, r);
  }
  return s;
}

Samples grunt(int k, Rng& r) {
  const bool high = (k & 1) != 0;
  const float p = high ? r.range(230.f, 270.f) : r.range(125.f, 155.f);
  return voice({{600, 1150, 2400}, {450, 1000, 2300}}, {r.range(0.07f, 0.1f), r.range(0.12f, 0.2f)}, p * 1.15f, p * 0.7f, high ? 1.15f : 1.f, 0.35f, r);
}
}  // namespace

const char* soundName(uint8_t id) {
  static const char* n[] = {"wind", "sea", "river", "leaves", "murmur", "fire", "songbird", "songbird_alarm", "crow", "crow_alarm", "gull", "owl", "hen", "hen_alarm",
                            "rooster", "moo", "baa", "bleat", "cricket", "bell", "voice",
                            "anvil", "hammer", "saw", "chisel", "lute", "pipe", "drum", "applause", "coin", "swish", "swish_heavy", "clang", "knock", "cut", "thump", "fall", "grunt", "draw",
                            "sheathe", "rustle"};
  static_assert(sizeof(n) / sizeof(n[0]) == SND_COUNT);
  return id < SND_COUNT ? n[id] : "?";
}

Bank makeBank(uint64_t seed) {
  Bank b;
  // every sound has its own stream of chance, so that changing one leaves the others alone
  auto make = [&](SoundId id, int takes, auto&& f) {
    Rng r = Rng::fromSeed(seed, (uint64_t)id + 1);
    for (int k = 0; k < takes; ++k) b.clips[id].push_back(take(f(k, r)));
  };
  auto bed = [&](SoundId id, auto&& f) {
    Rng r = Rng::fromSeed(seed, (uint64_t)id + 1);
    Samples s = f(r);
    setLevel(s, 0.1f, true);
    b.clips[id].push_back(std::move(s));
  };
  make(SND_cricket, 5, [](int, Rng& r) { return cricket(r); });
  make(SND_songbird, 8, [](int k, Rng& r) { return songbird(k & 3, r); });  // four kinds of song, see Soundscape::birds
  make(SND_songbirdAlarm, 3, [](int, Rng& r) { return songbirdAlarm(r); });
  make(SND_crow, 4, [](int, Rng& r) { return crow(false, r); });
  make(SND_crowAlarm, 2, [](int, Rng& r) { return crow(true, r); });
  make(SND_gull, 4, [](int, Rng& r) { return gull(r); });
  make(SND_owl, 2, [](int, Rng& r) { return owl(r); });
  make(SND_hen, 5, [](int, Rng& r) { return hen(false, r); });
  make(SND_henAlarm, 3, [](int, Rng& r) { return hen(true, r); });
  make(SND_moo, 4, [](int, Rng& r) { return lowing(r); });
  make(SND_baa, 5, [](int, Rng& r) { return bleat(false, r); });
  make(SND_bleat, 4, [](int, Rng& r) { return bleat(true, r); });
  make(SND_rooster, 1, [](int, Rng& r) { return rooster(r); });
  make(SND_bell, 1, [](int, Rng& r) { return bell(r); });
  make(SND_voice, 14, [](int, Rng& r) { return phrase(r); });
  make(SND_anvil, 4, [](int, Rng& r) { return anvil(r); });
  make(SND_hammer, 4, [](int, Rng& r) { return wood(r.range(300.f, 380.f), 0.035f, 1.f, 0.3f, r); });
  make(SND_saw, 2, [](int, Rng& r) { return saw(r); });
  make(SND_chisel, 3, [](int, Rng& r) {
    Samples s = metal(0.25f, 2100.f, 6000.f, 4, 0.03f, r);
    burst(s, 0, 0.004f, 3.f, 1200.f, 7000.f, r);
    return s;
  });
  make(SND_lute, 4, [](int, Rng& r) { return lute(r); });
  make(SND_pipe, 4, [](int, Rng& r) { return pipe(r); });
  make(SND_drum, 3, [](int, Rng& r) { return drum(r); });
  make(SND_applause, 2, [](int, Rng& r) { return applause(r); });
  make(SND_coin, 3, [](int, Rng& r) { return metal(0.5f, 3200.f, 8200.f, 4, 0.07f, r); });
  make(SND_swish, 4, [](int, Rng& r) { return swish(0.24f, 500.f, r.range(1500.f, 1900.f), r); });
  make(SND_swishHeavy, 4, [](int, Rng& r) { return swish(0.34f, 260.f, r.range(850.f, 1100.f), r); });
  make(SND_clang, 5, [](int, Rng& r) { return clang(r); });
  make(SND_knock, 4, [](int, Rng& r) { return wood(r.range(380.f, 520.f), 0.05f, 1.f, 0.4f, r); });
  make(SND_cut, 4, [](int, Rng& r) { return cut(r); });
  make(SND_thump, 4, [](int, Rng& r) { return thump(r); });
  make(SND_fall, 3, [](int, Rng& r) { return fall(r); });
  make(SND_grunt, 8, grunt);
  make(SND_draw, 2, [](int, Rng& r) { return steelSlide(true, r); });
  make(SND_sheathe, 2, [](int, Rng& r) { return steelSlide(false, r); });
  make(SND_rustle, 3, [](int, Rng& r) { return rustle(0.3f, r); });
  bed(SND_wind, windBed);
  bed(SND_sea, seaBed);
  bed(SND_river, riverBed);
  bed(SND_leaves, leavesBed);
  bed(SND_murmur, [&](Rng& r) { return murmurBed(b.clips[SND_voice], r); });
  bed(SND_fire, fireBed);
  return b;
}

bool writeWav(const std::string& path, const Samples& s, int channels) {
  std::ofstream f(path, std::ios::binary);
  auto u = [&](uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) f.put((char)((v >> (8 * i)) & 255));
  };
  const uint32_t bytes = (uint32_t)s.size() * 2;
  f << "RIFF", u(36 + bytes, 4), f << "WAVEfmt ", u(16, 4), u(1, 2), u((uint32_t)channels, 2), u(kRate, 4);
  u((uint32_t)(kRate * channels * 2), 4), u((uint32_t)channels * 2, 2), u(16, 2), f << "data", u(bytes, 4);
  for (float v : s) u((uint32_t)(int32_t)std::lround(std::clamp(v, -1.f, 1.f) * 32767.f), 2);
  return (bool)f;
}

}  // namespace audio
