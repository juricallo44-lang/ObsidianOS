// Music equalizer: a 7-band graphic EQ (RBJ peaking biquads) plus optional
// Bass boost and Loudness shelves, with automatic pre-gain so boosted bands
// can't clip. Processes interleaved stereo int16 in place (float maths, one
// state per channel). Pure C++17, no allocations.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

constexpr int kEqBands = 7;
constexpr int kEqMaxDb = 12;
extern const uint16_t kEqFreqs[kEqBands]; // 60, 150, 400, 1k, 2.4k, 6k, 12k Hz

// Built-in presets; index kEqPresetCount means "Custom".
constexpr int kEqPresetCount = 8;
const char *eqPresetName(int idx); // "Flat", "Pop", "Rock", "Jazz", "Classical", "Bass", "Vocal", "Treble", "Custom"
void eqPresetGains(int idx, int8_t out[kEqBands]);

// Stored as an NVS blob by the Music app and read by the audio engine.
struct EqSettings {
  uint8_t on;        // graphic EQ enabled
  uint8_t bass;      // bass boost shelf
  uint8_t loudness;  // loudness contour (low + high shelf)
  uint8_t preset;    // 0..kEqPresetCount (Custom)
  int8_t gain[kEqBands]; // dB, -12..+12
};
EqSettings eqDefaults();
void eqSanitize(EqSettings &s); // clamps everything into range

struct Biquad {
  float b0, b1, b2, a1, a2; // normalised (a0 = 1)
};
Biquad biquadPeaking(float fs, float f0, float gainDb, float q);
Biquad biquadLowShelf(float fs, float f0, float gainDb);
Biquad biquadHighShelf(float fs, float f0, float gainDb);
float biquadResponseDb(const Biquad &b, float f, float fs);

class Equalizer {
public:
  // Designs the filter chain for `rate`; bands above 0.45 * rate are left out.
  void configure(const EqSettings &s, uint32_t rate);
  bool active() const { return n_ > 0; }
  float preGain() const { return pre_; }
  float responseDb(float f) const; // whole chain including pre-gain
  void reset();                    // clear filter memory (new track, seek)
  void process(int16_t *stereo, int frames);

private:
  static constexpr int kMax = kEqBands + 3;
  Biquad f_[kMax] = {};
  float z_[kMax][2][2] = {};
  int n_ = 0;
  float pre_ = 1.0f;
  float fs_ = 44100.0f;
};

} // namespace oslogic
