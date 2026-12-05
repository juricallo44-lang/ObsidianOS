// Forecast helpers for the Weather app: UV and pressure-trend wording and a
// plain-language headline built from the hourly and daily forecast.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

const char *uvLevel(float uvIndex);            // "Low", "Moderate", "High", "Very high", "Extreme"
const char *pressureTrend(float deltaHpa3h);   // "Rising fast", "Rising", "Steady", "Falling", "Falling fast"
const char *precipWord(int wmoCode);           // "Snow", "Thunderstorms" or "Rain"

struct FcDay {
  int wday;   // 0 = Sunday
  int code;   // WMO weather code
  float tmax; // already in display units
  float pop;  // precipitation probability, %
};

// e.g. "Rain likely in about 3 hours. Warming to 18° by Friday."
// hourPop/hourCode start at the current hour; days[0] is today.
void weatherHeadline(const float *hourPop, const int *hourCode, int nHours, const FcDay *days, int nDays, char *out,
                     size_t cap);

} // namespace oslogic
