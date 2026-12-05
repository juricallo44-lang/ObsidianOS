// Battery gauge for a 1-cell LiPo measured only by its terminal voltage
// (ES3C35P: IO8 through a 1:2 divider, no charge-status or VBUS pin).
//
// The terminal voltage is not the state of charge: under load it sags by
// I x R, and while charging it rises by I x R. The gauge estimates the
// resting (open-circuit) voltage from the known loads, smooths it, maps it
// through a resting-voltage LiPo table, and only lets the shown percentage
// move one way: down on battery, up while charging. Pure logic.
#pragma once
#include <stdint.h>

namespace oslogic {

// Resting voltage (mV) of a 1-cell LiPo -> state of charge, 0..100.
uint8_t lipoPercent(uint16_t restMv);

struct BatteryModel {
  // From the ES3C35P specification (sections 3.4 and 3.5)
  uint16_t chargeMa = 290;     // charging current, module actual
  uint16_t fullMv = 4240;      // charging saturation voltage (charger CV level)
  uint16_t backlightMa = 120;  // backlight at full brightness
  // Estimates; refine from "batt:" log lines of a real discharge
  uint16_t baseMa = 110;       // ESP32-S3 at 240 MHz with the radio on, panel, codec
  uint16_t resistanceMohm = 250; // cell + protection FETs + connector and wires
  uint16_t taperStartMv = 4100;  // terminal voltage where the charge current starts to fall
};

class BatteryGauge {
public:
  static constexpr uint16_t kExternalMv = 4300; // above any cell voltage: no battery / charger output
  static constexpr int kEmaDiv = 12;            // EMA weight 1/12: about 1 min at one sample per 5 s
  static constexpr int kJumpPct = 8;            // on external power: a lasting fall this large is real
  static constexpr uint32_t kRiseMs = 120000;   // a rise on battery (10 points) this long -> a charger was plugged in
  static constexpr uint32_t kFallMs = 30000;    // a fall on a charger this long -> it was unplugged
  static constexpr uint32_t kSettleMs = 60000;  // after a (re)seed the shown value follows both ways
  static constexpr int kSettleDiv = 3;          // EMA weight while settling

  explicit BatteryGauge(const BatteryModel &m = BatteryModel()) : m_(m) {}

  // One reading. mv: battery terminal voltage; backlightPct: 0..100;
  // usbHost: a USB host is connected (the board is then powered and charging).
  void update(uint16_t mv, uint8_t backlightPct, bool usbHost, uint32_t nowMs);
  // Forget everything (next update seeds the gauge again).
  void reset();

  bool valid() const { return seeded_; }
  uint8_t percent() const { return shown_; }
  uint16_t terminalMv() const { return mv_; }
  uint16_t restMv() const { return (uint16_t)((emaX16_ + 8) / 16); }
  bool external() const { return external_; }
  // Estimated resting voltage of a single reading (no smoothing)
  uint16_t restEstimate(uint16_t mv, uint8_t backlightPct, bool charging) const;

private:
  BatteryModel m_;
  bool seeded_ = false;
  bool external_ = false;
  bool wallCharger_ = false; // external power found from a sustained rise
  int32_t emaX16_ = 0;
  uint16_t mv_ = 0;
  uint8_t shown_ = 0;
  uint32_t awaySince_ = 0; // when the raw percentage first moved far against the allowed direction
  uint32_t lastRiseAt_ = 0; // on external power: when the shown percentage last rose
  uint32_t seededAt_ = 0;   // boot or the last change of power source
  bool away_ = false;

  void seed(int32_t rest, uint32_t nowMs);
};

} // namespace oslogic
