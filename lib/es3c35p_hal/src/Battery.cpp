#include "Battery.h"

#include <Arduino.h>

#include "board_pins.h"

namespace {
constexpr int kN = 16;
uint16_t s_hist[kN];
int s_idx = 0;
int s_count = 0;
volatile uint16_t s_avg = 0;

struct Pt {
  uint16_t mv;
  uint8_t pct;
};
// Typical 1-cell LiPo discharge curve at light load
const Pt kCurve[] = {{3300, 0},  {3500, 5},  {3600, 10}, {3680, 20}, {3740, 30}, {3780, 40},
                     {3820, 50}, {3870, 60}, {3930, 70}, {4000, 80}, {4080, 90}, {4200, 100}};
} // namespace

namespace Battery {

void begin() {
  analogReadResolution(12);
  // the first read attaches the pin as an ADC channel; attenuation can only
  // be set on an attached channel (arduino-esp32 3.x)
  (void)analogReadMilliVolts(BAT_ADC);
  analogSetPinAttenuation(BAT_ADC, ADC_11db);
  sample();
}

void sample() {
  uint32_t mv = analogReadMilliVolts(BAT_ADC) * 2u;
  s_hist[s_idx] = (uint16_t)mv;
  s_idx = (s_idx + 1) % kN;
  if (s_count < kN) ++s_count;
  uint32_t sum = 0;
  for (int i = 0; i < s_count; ++i) sum += s_hist[i];
  s_avg = (uint16_t)(sum / (uint32_t)s_count);
}

uint16_t millivolts() { return s_avg; }

uint8_t percentFromMv(uint16_t mv) {
  const int n = sizeof(kCurve) / sizeof(kCurve[0]);
  if (mv <= kCurve[0].mv) return 0;
  if (mv >= kCurve[n - 1].mv) return 100;
  for (int i = 1; i < n; ++i) {
    if (mv < kCurve[i].mv) {
      const Pt &a = kCurve[i - 1];
      const Pt &b = kCurve[i];
      return (uint8_t)(a.pct + (uint32_t)(mv - a.mv) * (b.pct - a.pct) / (b.mv - a.mv));
    }
  }
  return 100;
}

uint8_t percent() { return percentFromMv(s_avg); }
bool usbPowered() { return s_avg > 4250; }

} // namespace Battery
