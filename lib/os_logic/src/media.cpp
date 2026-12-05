#include "os_logic/media.h"

#include <limits.h>
#include <math.h>
#include <string.h>

namespace oslogic {

namespace {
inline int slotOf(int32_t frame, int slots) { return (int)(((frame % slots) + slots) % slots); }

inline int16_t sat16(float v) {
  if (v > 32767.f) return 32767;
  if (v < -32768.f) return -32768;
  return (int16_t)lrintf(v);
}

float blackman(float x, float m) { // |x| <= m
  const float pi = 3.14159265358979f;
  return 0.42f + 0.5f * cosf(pi * x / m) + 0.08f * cosf(2.f * pi * x / m);
}

float sinc(float x) {
  const float pi = 3.14159265358979f;
  return fabsf(x) < 1e-6f ? 1.f : sinf(pi * x) / (pi * x);
}
} // namespace

// ================================================================ jitter buffer
void JitterBuffer::reset() {
  for (int i = 0; i < kSlots; ++i) clearSlot(i);
  anchored_ = started_ = false;
  anchor_ = 0;
  playFrame_ = 0;
  newestFrame_ = -1;
  haveTransit_ = false;
  lastTransit_ = 0;
  jitterQ4_ = 0;
  boost_ = 0;
  calmPops_ = 0;
  sinceDrop_ = 0;
  memset(&stats_, 0, sizeof(stats_));
}

void JitterBuffer::clearSlot(int slot) {
  tag_[slot] = INT32_MIN;
  fill_[slot] = 0;
}

int32_t JitterBuffer::frameOf(uint32_t ts) const {
  int32_t d = (int32_t)(ts - anchor_);
  return d >= 0 ? d / kFrame : -((-d + kFrame - 1) / kFrame);
}

int JitterBuffer::targetFrames() const {
  int base = 1 + (int)((3 * (jitterQ4_ >> 4) + kFrame - 1) / kFrame);
  int t = base + boost_;
  return t < kMinTarget ? kMinTarget : (t > kMaxTarget ? kMaxTarget : t);
}

int JitterBuffer::bufferedFrames() const {
  int d = newestFrame_ - playFrame_ + 1;
  return d > 0 ? d : 0;
}

JitterBuffer::Push JitterBuffer::push(uint32_t ts, const uint8_t *payload, size_t len, uint32_t arrivalMs) {
  ++stats_.received;
  if (!len) return Push::Ok;
  if (len > (size_t)(kSlots * kFrame)) len = (size_t)(kSlots * kFrame);
  Push result = Push::Ok;
  auto restart = [&]() {
    for (int i = 0; i < kSlots; ++i) clearSlot(i);
    anchor_ = ts;
    playFrame_ = 0;
    newestFrame_ = -1;
    started_ = false;
    ++stats_.resets;
    result = Push::Reset;
  };
  if (!anchored_) {
    anchored_ = true;
    anchor_ = ts;
    playFrame_ = 0;
    newestFrame_ = -1;
  }

  // RFC 3550 interarrival jitter, in timestamp units (8 per ms)
  int32_t transit = (int32_t)(arrivalMs * 8u - ts);
  if (haveTransit_) {
    int32_t d = transit - lastTransit_;
    if (d < 0) d = -d;
    if (d > 8000) d = 8000; // one wild sample (clock jump) must not dominate
    jitterQ4_ += d - ((jitterQ4_ + 8) >> 4);
  }
  lastTransit_ = transit;
  haveTransit_ = true;

  int32_t f0 = frameOf(ts), f1 = frameOf(ts + (uint32_t)len - 1);
  // before playout starts an earlier packet may still move the start back
  if (!started_ && f0 < playFrame_ && newestFrame_ - f0 < kSlots && playFrame_ - f0 < kSlots) playFrame_ = f0;
  if (f1 < playFrame_) {
    if (playFrame_ - f1 > 4 * kSlots) {
      restart(); // far in the past: the sender restarted its timestamps
    } else {
      ++stats_.late;
      return Push::Late;
    }
  } else if (f1 - playFrame_ >= kSlots) {
    restart(); // far ahead: a jump in the stream
  }

  bool wrote = false;
  uint32_t t = ts;
  size_t i = 0;
  while (i < len) {
    int32_t f = frameOf(t);
    int32_t off = (int32_t)(t - anchor_) - f * kFrame;
    size_t n = len - i;
    if (n > (size_t)(kFrame - off)) n = (size_t)(kFrame - off);
    if (f >= playFrame_) {
      int slot = slotOf(f, kSlots);
      if (tag_[slot] != f) {
        tag_[slot] = f;
        fill_[slot] = 0;
      }
      if (fill_[slot] + n <= (size_t)kFrame) {
        memcpy(data_[slot] + off, payload + i, n);
        fill_[slot] = (uint8_t)(fill_[slot] + n);
        wrote = true;
      }
    }
    i += n;
    t += (uint32_t)n;
  }
  if (f1 > newestFrame_) newestFrame_ = f1;
  if (!wrote && result == Push::Ok) {
    ++stats_.duplicate;
    return Push::Duplicate;
  }
  return result;
}

JitterBuffer::Pop JitterBuffer::pop(uint8_t out[kFrame]) {
  if (!anchored_) return Pop::Buffering;
  int depth = bufferedFrames();
  if (!started_) {
    if (depth < targetFrames()) return Pop::Buffering;
    started_ = true;
  }
  if (depth <= 0) { // underrun: rebuild the cushion, a little deeper than before
    ++stats_.underruns;
    if (boost_ < kMaxTarget) ++boost_;
    calmPops_ = 0;
    started_ = false;
    return Pop::Lost;
  }
  if (++calmPops_ >= 250) { // 5 s without an underrun: relax one frame
    calmPops_ = 0;
    if (boost_ > 0) --boost_;
  }
  // too much audio queued (after a burst): skip one frame every 200 ms
  if (++sinceDrop_ >= 10 && depth > targetFrames() + 3) {
    int s = slotOf(playFrame_, kSlots);
    if (tag_[s] == playFrame_) clearSlot(s);
    ++playFrame_;
    ++stats_.dropped;
    sinceDrop_ = 0;
  }
  int s = slotOf(playFrame_, kSlots);
  Pop r;
  if (tag_[s] == playFrame_ && fill_[s] == kFrame) {
    memcpy(out, data_[s], kFrame);
    r = Pop::Frame;
  } else {
    ++stats_.lost;
    r = Pop::Lost;
  }
  if (tag_[s] == playFrame_) clearSlot(s);
  ++playFrame_;
  return r;
}

// ================================================================ concealment
void Plc::reset() {
  memset(hist_, 0, sizeof(hist_));
  lostRun_ = 0;
  pitch_ = 80;
  phase_ = 0;
  lostSamples_ = 0;
}

int Plc::findPitch() const {
  // best normalised correlation of the last 10 ms against lags of 5-15 ms
  constexpr int kWin = 80;
  int best = 80;
  double bestScore = -1e30;
  for (int lag = 40; lag <= 120; ++lag) {
    double c = 0, e = 1;
    for (int i = 0; i < kWin; ++i) {
      double a = hist_[kHist - kWin + i], b = hist_[kHist - kWin - lag + i];
      c += a * b;
      e += b * b;
    }
    double score = c * fabs(c) / e;
    if (score > bestScore) {
      bestScore = score;
      best = lag;
    }
  }
  return best;
}

int16_t Plc::next() {
  float g = 1.f;
  if (lostSamples_ >= 80) {
    g = 1.f - (float)(lostSamples_ - 80) / 400.f; // -20 % per 10 ms, silent after 60 ms
    if (g < 0) g = 0;
  }
  int16_t s = hist_[kHist - pitch_ + phase_];
  phase_ = (phase_ + 1) % pitch_;
  ++lostSamples_;
  return sat16(s * g);
}

void Plc::conceal(int16_t out[kFrame]) {
  if (lostRun_ == 0) {
    pitch_ = findPitch();
    phase_ = 0;
    lostSamples_ = 0;
  }
  for (int i = 0; i < kFrame; ++i) out[i] = next();
  ++lostRun_;
}

void Plc::good(int16_t frame[kFrame]) {
  if (lostRun_ > 0) {
    for (int i = 0; i < 32; ++i) {
      float w = (float)(i + 1) / 33.f;
      frame[i] = sat16(next() * (1.f - w) + frame[i] * w);
    }
    lostRun_ = 0;
  }
  memmove(hist_, hist_ + kFrame, sizeof(int16_t) * (kHist - kFrame));
  memcpy(hist_ + kHist - kFrame, frame, sizeof(int16_t) * kFrame);
}

// ================================================================ resampling
Upsampler2x::Upsampler2x() {
  // tap i sits at distance (i - 7.5) input samples from the half-way point
  float sum = 0;
  for (int i = 0; i < kTaps; ++i) {
    float d = (float)i - 7.5f;
    coef_[i] = sinc(d) * blackman(d, 8.5f);
    sum += coef_[i];
  }
  for (int i = 0; i < kTaps; ++i) coef_[i] /= sum;
  reset();
}

void Upsampler2x::reset() { memset(hist_, 0, sizeof(hist_)); }

void Upsampler2x::process(const int16_t *in, int n, int16_t *out) {
  for (int k = 0; k < n; ++k) {
    memmove(hist_, hist_ + 1, sizeof(int16_t) * (kTaps - 1));
    hist_[kTaps - 1] = in[k];
    float acc = 0;
    for (int i = 0; i < kTaps; ++i) acc += coef_[i] * hist_[i];
    out[2 * k] = hist_[7];
    out[2 * k + 1] = sat16(acc);
  }
}

Downsampler2x::Downsampler2x() {
  float sum = 0;
  for (int i = 0; i < kTaps; ++i) {
    int nidx = i - 15;
    coef_[i] = (nidx != 0 && nidx % 2 == 0) ? 0.f : 0.5f * sinc(nidx / 2.f) * blackman((float)nidx, 16.f);
    sum += coef_[i];
  }
  for (int i = 0; i < kTaps; ++i) coef_[i] /= sum;
  reset();
}

void Downsampler2x::reset() { memset(hist_, 0, sizeof(hist_)); }

void Downsampler2x::process(const int16_t *in, int n, int16_t *out) {
  for (int k = 0; k + 1 < n; k += 2) {
    memmove(hist_, hist_ + 2, sizeof(int16_t) * (kTaps - 2));
    hist_[kTaps - 2] = in[k];
    hist_[kTaps - 1] = in[k + 1];
    float acc = 0;
    for (int i = 0; i < kTaps; ++i)
      if (coef_[i] != 0.f) acc += coef_[i] * hist_[i];
    out[k / 2] = sat16(acc);
  }
}

} // namespace oslogic
