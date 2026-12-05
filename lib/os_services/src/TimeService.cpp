#include "TimeService.h"

#include <Arduino.h>
#include <esp_sntp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "EventBus.h"
#include "SystemState.h"

namespace {
char s_tz[64] = "UTC0";
char s_ntp[48] = "pool.ntp.org";
volatile bool s_synced = false;

void onSync(struct timeval *) {
  s_synced = true;
  SystemState::update([](SystemStateData &d) { d.timeSynced = true; });
  EventBus::postUi(EventType::TimeSynced);
}
} // namespace

namespace TimeService {

void begin(const char *tz, const char *ntp) {
  strncpy(s_tz, tz, sizeof(s_tz) - 1);
  strncpy(s_ntp, ntp, sizeof(s_ntp) - 1);
  setenv("TZ", s_tz, 1);
  tzset();
  sntp_set_time_sync_notification_cb(onSync);
}

void startSntp() {
  sntp_set_sync_interval(6UL * 3600UL * 1000UL);
  configTzTime(s_tz, s_ntp);
}

void syncNow() {
  if (esp_sntp_enabled()) esp_sntp_restart();
  else startSntp();
}

void setTimezone(const char *tz) {
  strncpy(s_tz, tz, sizeof(s_tz) - 1);
  s_tz[sizeof(s_tz) - 1] = 0;
  setenv("TZ", s_tz, 1);
  tzset();
}

void setNtpServer(const char *server) {
  strncpy(s_ntp, server, sizeof(s_ntp) - 1);
  s_ntp[sizeof(s_ntp) - 1] = 0;
  if (esp_sntp_enabled()) {
    esp_sntp_stop();
    startSntp();
  }
}

bool valid() { return time(nullptr) > 1704067200; } // 2024-01-01
bool synced() { return s_synced; }

void displayDate(struct tm &out) {
  if (valid()) {
    localNow(out);
    return;
  }
  // __DATE__ is "Mmm dd yyyy"
  static const char kMon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char *d = __DATE__;
  out = {};
  out.tm_mon = 0;
  for (int i = 0; i < 12; ++i)
    if (strncmp(kMon + i * 3, d, 3) == 0) out.tm_mon = i;
  out.tm_mday = atoi(d + 4);
  out.tm_year = atoi(d + 7) - 1900;
  out.tm_hour = 12;
  out.tm_isdst = -1;
  mktime(&out); // fills in the weekday
}
time_t now() { return time(nullptr); }

void localNow(struct tm &out) {
  time_t t = time(nullptr);
  localtime_r(&t, &out);
}

void localFrom(time_t t, struct tm &out) { localtime_r(&t, &out); }

bool setManual(int year, int month, int day, int hour, int minute) {
  struct tm t = {};
  t.tm_year = year - 1900;
  t.tm_mon = month - 1;
  t.tm_mday = day;
  t.tm_hour = hour;
  t.tm_min = minute;
  t.tm_isdst = -1;
  time_t e = mktime(&t);
  if (e < 0) return false;
  struct timeval tv = {e, 0};
  return settimeofday(&tv, nullptr) == 0;
}

void formatClock(char *out, size_t cap, bool h24, const struct tm &t) {
  if (h24) {
    snprintf(out, cap, "%02d:%02d", t.tm_hour, t.tm_min);
  } else {
    int h = t.tm_hour % 12;
    if (h == 0) h = 12;
    snprintf(out, cap, "%d:%02d %s", h, t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
  }
}

void formatClockNow(char *out, size_t cap, bool h24) {
  struct tm t;
  localNow(t);
  formatClock(out, cap, h24, t);
}

const char *monthName(int m) {
  static const char *const k[] = {"January", "February", "March",     "April",   "May",      "June",
                                  "July",    "August",   "September", "October", "November", "December"};
  return k[(m % 12 + 12) % 12];
}
const char *monthShort(int m) {
  static const char *const k[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  return k[(m % 12 + 12) % 12];
}
const char *weekdayName(int d) {
  static const char *const k[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  return k[(d % 7 + 7) % 7];
}
const char *weekdayShort(int d) {
  static const char *const k[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  return k[(d % 7 + 7) % 7];
}

void formatDate(char *out, size_t cap, const struct tm &t) {
  snprintf(out, cap, "%s, %d %s", weekdayShort(t.tm_wday), t.tm_mday, monthShort(t.tm_mon));
}

void formatDateLong(char *out, size_t cap, const struct tm &t) {
  snprintf(out, cap, "%s, %d %s %d", weekdayName(t.tm_wday), t.tm_mday, monthName(t.tm_mon), t.tm_year + 1900);
}

void formatAgo(char *out, size_t cap, time_t then) {
  time_t n = time(nullptr);
  long d = (long)(n - then);
  if (then <= 0 || d < 0) snprintf(out, cap, "unknown");
  else if (d < 60) snprintf(out, cap, "just now");
  else if (d < 3600) snprintf(out, cap, "%ld min ago", d / 60);
  else if (d < 86400) snprintf(out, cap, "%ld h ago", d / 3600);
  else snprintf(out, cap, "%ld d ago", d / 86400);
}

int64_t daysSinceEpochLocal(time_t t) {
  struct tm lt;
  localtime_r(&t, &lt);
  int y = lt.tm_year + 1900, m = lt.tm_mon + 1, d = lt.tm_mday;
  y -= m <= 2;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

} // namespace TimeService
