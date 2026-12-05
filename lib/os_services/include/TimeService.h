// TimeService — system clock: POSIX TZ + SNTP (resync every 6 h), manual set
// when offline, and formatting helpers.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <time.h>

namespace TimeService {
void begin(const char *posixTz, const char *ntpServer);
void startSntp();                 // call when the network comes up
void syncNow();
void setTimezone(const char *posixTz);
void setNtpServer(const char *server);
bool valid();                     // clock holds a plausible date (>= 2024)
bool synced();
time_t now();
void localNow(struct tm &out);
void displayDate(struct tm &out); // today when valid(), else the firmware build date
void localFrom(time_t t, struct tm &out);
bool setManual(int year, int month, int day, int hour, int minute);
void formatClock(char *out, size_t cap, bool h24, const struct tm &t); // "14:05" / "2:05 PM"
void formatClockNow(char *out, size_t cap, bool h24);
void formatDate(char *out, size_t cap, const struct tm &t);            // "Mon, 4 Dec"
void formatDateLong(char *out, size_t cap, const struct tm &t);        // "Monday, 4 December 2026"
const char *monthName(int m0);
const char *monthShort(int m0);
const char *weekdayName(int wd0Sunday);
const char *weekdayShort(int wd0Sunday);
void formatAgo(char *out, size_t cap, time_t then); // "just now", "5 min ago", ...
int64_t daysSinceEpochLocal(time_t t);
} // namespace TimeService
