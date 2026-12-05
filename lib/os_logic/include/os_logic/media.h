// Voice media helpers for SIP calls: an adaptive jitter buffer keyed by RTP
// timestamp (40-200 ms), packet-loss concealment by pitch repetition
// (after ITU-T G.711 Appendix I), and 2x resamplers between 8 and 16 kHz.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

class JitterBuffer {
public:
  static constexpr int kFrame = 160;    // samples per playout frame (20 ms at 8 kHz)
  static constexpr int kSlots = 16;     // 320 ms of storage
  static constexpr int kMinTarget = 2;  // 40 ms
  static constexpr int kMaxTarget = 10; // 200 ms

  enum class Push : uint8_t { Ok, Late, Duplicate, Reset };
  enum class Pop : uint8_t { Frame, Lost, Buffering };

  struct Stats {
    uint32_t received, late, duplicate, lost, underruns, dropped, resets;
  };

  JitterBuffer() { reset(); }
  void reset();
  // payload: one byte per sample (G.711), any packet size up to kSlots frames.
  // arrivalMs: local receive clock, used for the RFC 3550 jitter estimate.
  Push push(uint32_t timestamp, const uint8_t *payload, size_t len, uint32_t arrivalMs);
  // Call once per 20 ms playout tick. Frame: out holds 160 samples.
  // Lost: a frame is missing (conceal it). Buffering: not playing yet (conceal / silence).
  Pop pop(uint8_t out[kFrame]);

  int targetFrames() const;
  int bufferedFrames() const; // frames from the playout point to the newest one received
  uint32_t jitterSamples() const { return (uint32_t)(jitterQ4_ >> 4); }
  bool playing() const { return started_; }
  const Stats &stats() const { return stats_; }

private:
  int32_t frameOf(uint32_t ts) const;
  void clearSlot(int slot);

  uint8_t data_[kSlots][kFrame];
  int32_t tag_[kSlots];   // frame number held by each slot
  uint8_t fill_[kSlots];  // samples present in the slot
  bool anchored_ = false, started_ = false;
  uint32_t anchor_ = 0;   // timestamp of frame 0
  int32_t playFrame_ = 0, newestFrame_ = 0;
  int32_t lastTransit_ = 0;
  bool haveTransit_ = false;
  int32_t jitterQ4_ = 0;  // RFC 3550 interarrival jitter x16, in samples
  int boost_ = 0;         // extra frames after underruns
  int calmPops_ = 0;      // pops since the last underrun
  int sinceDrop_ = 0;
  Stats stats_;
};

class Plc {
public:
  static constexpr int kFrame = 160;
  static constexpr int kHist = 390; // 48.75 ms at 8 kHz
  Plc() { reset(); }
  void reset();
  // Each good decoded frame goes through here; right after a loss its first
  // 4 ms are cross-faded from the concealment (out is modified in place).
  void good(int16_t frame[kFrame]);
  // Synthesises one missing frame; fades out to silence after 60 ms.
  void conceal(int16_t out[kFrame]);
  int lostRun() const { return lostRun_; }

private:
  int16_t next(); // next concealment sample (advances the phase and the fade)
  int findPitch() const;
  int16_t hist_[kHist];
  int lostRun_ = 0;   // consecutive concealed frames
  int pitch_ = 80;
  int phase_ = 0;
  int lostSamples_ = 0;
};

// 8 kHz -> 16 kHz: windowed-sinc interpolation (16 taps), 8 input samples delay.
class Upsampler2x {
public:
  static constexpr int kTaps = 16;
  Upsampler2x();
  void reset();
  void process(const int16_t *in, int n, int16_t *out); // out: 2n samples
private:
  float coef_[kTaps];
  int16_t hist_[kTaps];
};

// 16 kHz -> 8 kHz: 31-tap half-band low-pass, then every second sample.
class Downsampler2x {
public:
  static constexpr int kTaps = 31;
  Downsampler2x();
  void reset();
  void process(const int16_t *in, int n, int16_t *out); // n even, out: n/2 samples
private:
  float coef_[kTaps];
  int16_t hist_[kTaps];
};

} // namespace oslogic
