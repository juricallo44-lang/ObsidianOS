#include "os_logic/eq.h"

#include <math.h>
#include <string.h>

namespace oslogic {

const uint16_t kEqFreqs[kEqBands] = {60, 150, 400, 1000, 2400, 6000, 12000};

namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kBandQ = 1.0f;

const char *const kPresetNames[kEqPresetCount + 1] = {"Flat",  "Pop",   "Rock",   "Jazz",  "Classical",
                                                      "Bass",  "Vocal", "Treble", "Custom"};
const int8_t kPresetGains[kEqPresetCount][kEqBands] = {
    {0, 0, 0, 0, 0, 0, 0},      // Flat
    {-1, 2, 4, 4, 2, 0, -1},    // Pop
    {5, 3, -2, -3, 1, 4, 5},    // Rock
    {3, 2, -1, 1, -1, 2, 3},    // Jazz
    {4, 3, 0, 0, 0, 2, 4},      // Classical
    {7, 5, 2, 0, 0, 0, 0},      // Bass
    {-2, -1, 2, 4, 3, 1, 0},    // Vocal
    {0, 0, 0, 1, 3, 5, 6},      // Treble
};

Biquad shelf(float fs, float f0, float gainDb, bool low) {
  // RBJ cookbook shelf, slope S = 1
  float A = powf(10.0f, gainDb / 40.0f);
  float w0 = 2.0f * kPi * f0 / fs;
  float cw = cosf(w0), sw = sinf(w0);
  float alpha = sw / 2.0f * sqrtf(2.0f);
  float sA = 2.0f * sqrtf(A) * alpha;
  float b0, b1, b2, a0, a1, a2;
  if (low) {
    b0 = A * ((A + 1) - (A - 1) * cw + sA);
    b1 = 2 * A * ((A - 1) - (A + 1) * cw);
    b2 = A * ((A + 1) - (A - 1) * cw - sA);
    a0 = (A + 1) + (A - 1) * cw + sA;
    a1 = -2 * ((A - 1) + (A + 1) * cw);
    a2 = (A + 1) + (A - 1) * cw - sA;
  } else {
    b0 = A * ((A + 1) + (A - 1) * cw + sA);
    b1 = -2 * A * ((A - 1) + (A + 1) * cw);
    b2 = A * ((A + 1) + (A - 1) * cw - sA);
    a0 = (A + 1) - (A - 1) * cw + sA;
    a1 = 2 * ((A - 1) - (A + 1) * cw);
    a2 = (A + 1) - (A - 1) * cw - sA;
  }
  return Biquad{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

int clampDb(int v) { return v < -kEqMaxDb ? -kEqMaxDb : (v > kEqMaxDb ? kEqMaxDb : v); }
} // namespace

const char *eqPresetName(int idx) {
  if (idx < 0 || idx > kEqPresetCount) return "Custom";
  return kPresetNames[idx];
}

void eqPresetGains(int idx, int8_t out[kEqBands]) {
  if (idx < 0 || idx >= kEqPresetCount) idx = 0;
  memcpy(out, kPresetGains[idx], kEqBands);
}

EqSettings eqDefaults() {
  EqSettings s;
  memset(&s, 0, sizeof(s));
  return s;
}

void eqSanitize(EqSettings &s) {
  s.on = s.on ? 1 : 0;
  s.bass = s.bass ? 1 : 0;
  s.loudness = s.loudness ? 1 : 0;
  if (s.preset > kEqPresetCount) s.preset = kEqPresetCount;
  for (int i = 0; i < kEqBands; ++i) s.gain[i] = (int8_t)clampDb(s.gain[i]);
}

Biquad biquadPeaking(float fs, float f0, float gainDb, float q) {
  float A = powf(10.0f, gainDb / 40.0f);
  float w0 = 2.0f * kPi * f0 / fs;
  float alpha = sinf(w0) / (2.0f * q);
  float cw = cosf(w0);
  float a0 = 1 + alpha / A;
  return Biquad{(1 + alpha * A) / a0, (-2 * cw) / a0, (1 - alpha * A) / a0, (-2 * cw) / a0, (1 - alpha / A) / a0};
}

Biquad biquadLowShelf(float fs, float f0, float gainDb) { return shelf(fs, f0, gainDb, true); }
Biquad biquadHighShelf(float fs, float f0, float gainDb) { return shelf(fs, f0, gainDb, false); }

float biquadResponseDb(const Biquad &b, float f, float fs) {
  float w = 2.0f * kPi * f / fs;
  float c1 = cosf(w), s1 = sinf(w), c2 = cosf(2 * w), s2 = sinf(2 * w);
  float nr = b.b0 + b.b1 * c1 + b.b2 * c2, ni = -(b.b1 * s1 + b.b2 * s2);
  float dr = 1 + b.a1 * c1 + b.a2 * c2, di = -(b.a1 * s1 + b.a2 * s2);
  float num = nr * nr + ni * ni, den = dr * dr + di * di;
  if (den <= 0 || num <= 0) return -120.0f;
  return 10.0f * log10f(num / den);
}

void Equalizer::configure(const EqSettings &in, uint32_t rate) {
  EqSettings s = in;
  eqSanitize(s);
  fs_ = rate ? (float)rate : 44100.0f;
  n_ = 0;
  if (s.on) {
    for (int i = 0; i < kEqBands; ++i) {
      if (s.gain[i] == 0 || kEqFreqs[i] > 0.45f * fs_) continue;
      f_[n_++] = biquadPeaking(fs_, kEqFreqs[i], s.gain[i], kBandQ);
    }
  }
  if (s.bass) f_[n_++] = biquadLowShelf(fs_, 100.0f, 6.0f);
  if (s.loudness) {
    f_[n_++] = biquadLowShelf(fs_, 80.0f, 4.0f);
    if (8000.0f < 0.45f * fs_) f_[n_++] = biquadHighShelf(fs_, 8000.0f, 3.0f);
  }
  // pre-gain: the loudest point of the chain's response sits at 0 dB
  pre_ = 1.0f;
  float peak = 0.0f;
  for (int k = 0; k <= 48; ++k) {
    float f = 25.0f * powf(2.0f, (float)k / 48.0f * 9.6f); // 25 Hz .. ~19 kHz
    if (f > 0.48f * fs_) break;
    float db = 0.0f;
    for (int i = 0; i < n_; ++i) db += biquadResponseDb(f_[i], f, fs_);
    if (db > peak) peak = db;
  }
  if (peak > 0.0f) pre_ = powf(10.0f, -peak / 20.0f);
  reset();
}

float Equalizer::responseDb(float f) const {
  float db = 20.0f * log10f(pre_);
  for (int i = 0; i < n_; ++i) db += biquadResponseDb(f_[i], f, fs_);
  return db;
}

void Equalizer::reset() { memset(z_, 0, sizeof(z_)); }

void Equalizer::process(int16_t *s, int frames) {
  if (n_ == 0) return;
  for (int i = 0; i < frames; ++i) {
    for (int ch = 0; ch < 2; ++ch) {
      float x = (float)s[i * 2 + ch] * pre_;
      for (int k = 0; k < n_; ++k) { // transposed direct form II
        const Biquad &b = f_[k];
        float *z = z_[k][ch];
        float y = b.b0 * x + z[0];
        z[0] = b.b1 * x - b.a1 * y + z[1];
        z[1] = b.b2 * x - b.a2 * y;
        x = y;
      }
      if (x > 32767.0f) x = 32767.0f;
      if (x < -32768.0f) x = -32768.0f;
      s[i * 2 + ch] = (int16_t)lrintf(x);
    }
  }
}

} // namespace oslogic
