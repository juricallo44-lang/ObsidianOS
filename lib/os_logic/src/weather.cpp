#include "os_logic/weather.h"

#include <stdio.h>
#include <string.h>

#include "os_logic/misc.h"

namespace oslogic {
namespace {
const char *const kWeekdays[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

const char *dayName(int wd) { return wd >= 0 && wd < 7 ? kWeekdays[wd] : "later"; }
} // namespace

const char *uvLevel(float uv) {
  if (uv < 3.0f) return "Low";
  if (uv < 6.0f) return "Moderate";
  if (uv < 8.0f) return "High";
  if (uv < 11.0f) return "Very high";
  return "Extreme";
}

const char *pressureTrend(float d) {
  if (d >= 3.0f) return "Rising fast";
  if (d >= 1.0f) return "Rising";
  if (d <= -3.0f) return "Falling fast";
  if (d <= -1.0f) return "Falling";
  return "Steady";
}

const char *precipWord(int code) {
  switch (weatherGroup(code)) {
  case WeatherGroup::Snow: return "Snow";
  case WeatherGroup::Thunder: return "Thunderstorms";
  default: return "Rain";
  }
}

void weatherHeadline(const float *hourPop, const int *hourCode, int nHours, const FcDay *days, int nDays, char *out,
                     size_t cap) {
  if (!cap) return;
  out[0] = 0;
  char a[96] = "", b[64] = "";
  // 1) precipitation: within the next 12 hours, otherwise the first wet day this week
  int wetHour = -1;
  for (int h = 0; h < nHours && h < 12; ++h)
    if (hourPop[h] >= 50.0f) {
      wetHour = h;
      break;
    }
  if (wetHour == 0) {
    snprintf(a, sizeof(a), "%s likely now.", precipWord(hourCode[0]));
  } else if (wetHour > 0) {
    snprintf(a, sizeof(a), "%s likely in about %d hour%s.", precipWord(hourCode[wetHour]), wetHour, wetHour == 1 ? "" : "s");
  } else {
    int wetDay = -1;
    for (int d = 1; d < nDays && d < 7; ++d)
      if (days[d].pop >= 60.0f) {
        wetDay = d;
        break;
      }
    if (wetDay > 0)
      snprintf(a, sizeof(a), "%s likely %s%s.", precipWord(days[wetDay].code), wetDay == 1 ? "" : "on ",
               wetDay == 1 ? "tomorrow" : dayName(days[wetDay].wday));
    else if (nDays >= 2)
      snprintf(a, sizeof(a), "Dry for the next %d days.", nDays < 7 ? nDays : 7);
  }
  // 2) temperature trend: the biggest change of today's high within 6 days (at least 4 degrees)
  if (nDays >= 2) {
    int best = -1;
    float bestDiff = 0;
    for (int d = 1; d < nDays && d < 7; ++d) {
      float diff = days[d].tmax - days[0].tmax;
      float mag = diff < 0 ? -diff : diff, bestMag = bestDiff < 0 ? -bestDiff : bestDiff;
      if (mag >= 4.0f && mag > bestMag) {
        best = d;
        bestDiff = diff;
      }
    }
    if (best > 0) {
      int t = (int)(days[best].tmax + (days[best].tmax >= 0 ? 0.5f : -0.5f));
      snprintf(b, sizeof(b), "%s to %d\xC2\xB0 by %s.", bestDiff > 0 ? "Warming" : "Cooling", t,
               best == 1 ? "tomorrow" : dayName(days[best].wday));
    }
  }
  snprintf(out, cap, "%s%s%s", a, a[0] && b[0] ? " " : "", b);
}

} // namespace oslogic
