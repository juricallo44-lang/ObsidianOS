// Calendar math (proleptic Gregorian, days since 1970-01-01), DST rules and a
// world-city table. Never touches the process TZ.
#pragma once
#include <stdint.h>

namespace oslogic {

struct CivilDate {
  int year;
  int month; // 1..12
  int day;   // 1..31
};

int64_t daysFromCivil(int y, int m, int d);
CivilDate civilFromDays(int64_t days);
int weekdayFromDays(int64_t days); // 0 = Monday .. 6 = Sunday
int daysInMonth(int y, int m);
bool isLeap(int y);
// n-th (1..5) weekday (0=Mon) of month; n = -1 means last
int nthWeekdayOfMonth(int y, int m, int weekday, int n);

enum class DstRule : uint8_t { None = 0, EU, US, AU_SOUTH, NZ, CHILE };

// true if DST is in effect at the given UTC instant for a zone with the given
// standard offset (minutes east of UTC).
bool dstActive(DstRule rule, int64_t utcSeconds, int stdOffsetMin);
int utcOffsetMinutes(DstRule rule, int stdOffsetMin, int64_t utcSeconds);

struct WorldCity {
  const char *name;
  const char *country;
  int16_t stdOffsetMin;
  DstRule rule;
};
int worldCityCount();
const WorldCity &worldCity(int i);

struct PosixZone {
  const char *name;  // e.g. "Europe/Tirane"
  const char *posix; // e.g. "CET-1CEST,M3.5.0,M10.5.0/3"
};
int posixZoneCount();
const PosixZone &posixZone(int i);

} // namespace oslogic
