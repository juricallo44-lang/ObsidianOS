#include "os_logic/battery.h"

namespace oslogic {

namespace {
struct Pt {
  uint16_t mv;
  uint8_t pct;
};
// Resting (open-circuit) voltage of a 1-cell LiPo against state of charge
const Pt kRest[] = {{3300, 0},  {3610, 5},  {3690, 10}, {3710, 15}, {3730, 20}, {3750, 25}, {3770, 30},
                    {3790, 35}, {3800, 40}, {3820, 45}, {3840, 50}, {3850, 55}, {3870, 60}, {3910, 65},
                    {3950, 70}, {3980, 75}, {4020, 80}, {4080, 85}, {4110, 90}, {4150, 95}, {4200, 100}};
constexpr int kRestN = sizeof(kRest) / sizeof(kRest[0]);
constexpr int kRisePct = 10;               // on battery: a rise this large that persists means a charger
constexpr uint32_t kStallMs = 15u * 60000u; // on a charger found by its rise: no progress for this long -> not charging
constexpr uint8_t kStallBelowPct = 90;      // ... unless nearly full (the charge current tapers there)
} // namespace

uint8_t lipoPercent(uint16_t mv) {
  if (mv <= kRest[0].mv) return 0;
  if (mv >= kRest[kRestN - 1].mv) return 100;
  for (int i = 1; i < kRestN; ++i) {
    if (mv < kRest[i].mv) {
      const Pt &a = kRest[i - 1];
      const Pt &b = kRest[i];
      return (uint8_t)(a.pct + (uint32_t)(mv - a.mv) * (b.pct - a.pct) / (b.mv - a.mv));
    }
  }
  return 100;
}

uint16_t BatteryGauge::restEstimate(uint16_t mv, uint8_t backlightPct, bool charging) const {
  int32_t v = mv;
  if (backlightPct > 100) backlightPct = 100;
  if (charging) {
    // Constant current up to taperStartMv, then the current falls towards
    // zero as the charger holds fullMv.
    int32_t ma;
    if (mv <= m_.taperStartMv) ma = m_.chargeMa;
    else if (mv >= m_.fullMv || m_.fullMv <= m_.taperStartMv) ma = 0;
    else ma = (int32_t)m_.chargeMa * (m_.fullMv - mv) / (m_.fullMv - m_.taperStartMv);
    v -= ma * m_.resistanceMohm / 1000;
  } else {
    int32_t ma = m_.baseMa + (int32_t)m_.backlightMa * backlightPct / 100;
    v += ma * m_.resistanceMohm / 1000;
  }
  if (v < 0) v = 0;
  if (v > 65535) v = 65535;
  return (uint16_t)v;
}

void BatteryGauge::reset() {
  seeded_ = false;
  external_ = false;
  wallCharger_ = false;
  away_ = false;
  awaySince_ = 0;
  lastRiseAt_ = 0;
  seededAt_ = 0;
  emaX16_ = 0;
  mv_ = 0;
  shown_ = 0;
}

void BatteryGauge::seed(int32_t rest, uint32_t nowMs) {
  seededAt_ = nowMs;
  seeded_ = true;
  emaX16_ = rest * 16;
  shown_ = lipoPercent((uint16_t)rest);
  away_ = false;
}

void BatteryGauge::update(uint16_t mv, uint8_t backlightPct, bool usbHost, uint32_t nowMs) {
  mv_ = mv;
  bool hard = usbHost || mv >= kExternalMv;
  if (hard) wallCharger_ = false; // the hard signal takes over; when it goes, so does external power
  bool ext = hard || wallCharger_;
  int32_t rest = restEstimate(mv, backlightPct, ext);
  if (!seeded_ || ext != external_) {
    external_ = ext;
    lastRiseAt_ = nowMs;
    seed(rest, nowMs);
    return;
  }
  // Just after boot or a change of power source the first readings may have
  // caught a passing load (Wi-Fi start, a charge just removed): for a while
  // smooth less and let the shown value follow both ways
  bool settling = !wallCharger_ && nowMs - seededAt_ < kSettleMs;
  emaX16_ += (rest * 16 - emaX16_) / (settling ? kSettleDiv : kEmaDiv);
  uint8_t raw = lipoPercent(restMv());

  if (settling) {
    shown_ = raw;
    away_ = false;
    return;
  }

  if (!external_) {
    // On battery the charge only falls; a lasting large rise is a charger
    if (raw < shown_) {
      shown_ = raw;
      away_ = false;
    } else if (raw >= shown_ + kRisePct) {
      if (!away_) {
        away_ = true;
        awaySince_ = nowMs;
      } else if (nowMs - awaySince_ >= kRiseMs) {
        // Keep showing the last on-battery value (the best estimate of the
        // charge when the charger was plugged in) and let charging raise it.
        // If this was not a charger, the charging estimate sits well below it
        // and the fall check below ends wall-charger mode within a minute.
        uint8_t prev = shown_;
        wallCharger_ = true;
        external_ = true;
        lastRiseAt_ = nowMs;
        seed(restEstimate(mv, backlightPct, true), nowMs);
        shown_ = prev;
      }
    } else {
      away_ = false;
    }
    return;
  }

  // On external power the charge only rises; a lasting large fall means
  // the charger was unplugged (or cannot keep up with the load)
  if (raw > shown_) {
    shown_ = raw;
    lastRiseAt_ = nowMs;
    away_ = false;
  } else if (raw + kJumpPct <= shown_) {
    if (!away_) {
      away_ = true;
      awaySince_ = nowMs;
    } else if (nowMs - awaySince_ >= (wallCharger_ ? kFallMs : kRiseMs)) {
      if (wallCharger_) {
        wallCharger_ = false;
        external_ = false;
        seed(restEstimate(mv, backlightPct, false), nowMs);
      } else {
        shown_ = raw;
        away_ = false;
      }
    }
  } else {
    away_ = false;
  }
  if (wallCharger_ && external_ && shown_ < kStallBelowPct && nowMs - lastRiseAt_ >= kStallMs) {
    // Found by a rise but no longer gaining: the battery was recovering
    // from a heavy load, or the charger was unplugged without a clear drop
    wallCharger_ = false;
    external_ = false;
    seed(restEstimate(mv, backlightPct, false), nowMs);
  }
}

} // namespace oslogic
