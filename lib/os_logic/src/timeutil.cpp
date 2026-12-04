#include "os_logic/timeutil.h"

namespace oslogic {

// Howard Hinnant's civil-date algorithms
int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

CivilDate civilFromDays(int64_t z) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t y = (int64_t)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;
  CivilDate c;
  c.year = (int)(y + (m <= 2));
  c.month = (int)m;
  c.day = (int)d;
  return c;
}

int weekdayFromDays(int64_t days) {
  // 1970-01-01 was a Thursday (3 when Monday = 0)
  int64_t w = (days + 3) % 7;
  if (w < 0) w += 7;
  return (int)w;
}

bool isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int daysInMonth(int y, int m) {
  static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && isLeap(y)) return 29;
  return kDays[(m - 1) % 12];
}

int nthWeekdayOfMonth(int y, int m, int weekday, int n) {
  if (n < 0) {
    int last = daysInMonth(y, m);
    int wd = weekdayFromDays(daysFromCivil(y, m, last));
    return last - ((wd - weekday + 7) % 7);
  }
  int wd1 = weekdayFromDays(daysFromCivil(y, m, 1));
  int first = 1 + ((weekday - wd1 + 7) % 7);
  return first + (n - 1) * 7;
}

namespace {
int64_t utcAt(int y, int m, int d, int hour, int minute, int offsetMin) {
  return (daysFromCivil(y, m, d) * 86400) + hour * 3600 + minute * 60 - (int64_t)offsetMin * 60;
}
constexpr int kSun = 6;
} // namespace

bool dstActive(DstRule rule, int64_t utc, int stdOff) {
  if (rule == DstRule::None) return false;
  int64_t localDays = (utc + (int64_t)stdOff * 60) / 86400;
  if (utc + (int64_t)stdOff * 60 < 0) --localDays;
  int y = civilFromDays(localDays).year;
  int64_t start = 0, end = 0;
  switch (rule) {
  case DstRule::EU:
    // last Sunday March 01:00 UTC -> last Sunday October 01:00 UTC
    start = utcAt(y, 3, nthWeekdayOfMonth(y, 3, kSun, -1), 1, 0, 0);
    end = utcAt(y, 10, nthWeekdayOfMonth(y, 10, kSun, -1), 1, 0, 0);
    return utc >= start && utc < end;
  case DstRule::US:
    // second Sunday March 02:00 local standard -> first Sunday November 02:00 local daylight
    start = utcAt(y, 3, nthWeekdayOfMonth(y, 3, kSun, 2), 2, 0, stdOff);
    end = utcAt(y, 11, nthWeekdayOfMonth(y, 11, kSun, 1), 2, 0, stdOff + 60);
    return utc >= start && utc < end;
  case DstRule::AU_SOUTH:
    // first Sunday October 02:00 standard -> first Sunday April 03:00 daylight (southern hemisphere)
    start = utcAt(y, 10, nthWeekdayOfMonth(y, 10, kSun, 1), 2, 0, stdOff);
    end = utcAt(y, 4, nthWeekdayOfMonth(y, 4, kSun, 1), 3, 0, stdOff + 60);
    return utc >= start || utc < end;
  case DstRule::NZ:
    // last Sunday September 02:00 standard -> first Sunday April 03:00 daylight
    start = utcAt(y, 9, nthWeekdayOfMonth(y, 9, kSun, -1), 2, 0, stdOff);
    end = utcAt(y, 4, nthWeekdayOfMonth(y, 4, kSun, 1), 3, 0, stdOff + 60);
    return utc >= start || utc < end;
  case DstRule::CHILE:
    // first Sunday September 04:00 UTC -> first Sunday April 03:00 UTC
    start = utcAt(y, 9, nthWeekdayOfMonth(y, 9, kSun, 1), 4, 0, 0);
    end = utcAt(y, 4, nthWeekdayOfMonth(y, 4, kSun, 1), 3, 0, 0);
    return utc >= start || utc < end;
  default: return false;
  }
}

int utcOffsetMinutes(DstRule rule, int stdOff, int64_t utc) { return stdOff + (dstActive(rule, utc, stdOff) ? 60 : 0); }

namespace {
const WorldCity kCities[] = {
    {"Tirana", "Albania", 60, DstRule::EU},        {"London", "UK", 0, DstRule::EU},
    {"Lisbon", "Portugal", 0, DstRule::EU},        {"Paris", "France", 60, DstRule::EU},
    {"Berlin", "Germany", 60, DstRule::EU},        {"Rome", "Italy", 60, DstRule::EU},
    {"Madrid", "Spain", 60, DstRule::EU},          {"Athens", "Greece", 120, DstRule::EU},
    {"Helsinki", "Finland", 120, DstRule::EU},     {"Istanbul", "Turkey", 180, DstRule::None},
    {"Moscow", "Russia", 180, DstRule::None},      {"Cairo", "Egypt", 120, DstRule::None},
    {"Nairobi", "Kenya", 180, DstRule::None},      {"Johannesburg", "South Africa", 120, DstRule::None},
    {"Lagos", "Nigeria", 60, DstRule::None},       {"Dubai", "UAE", 240, DstRule::None},
    {"Karachi", "Pakistan", 300, DstRule::None},   {"Mumbai", "India", 330, DstRule::None},
    {"Kathmandu", "Nepal", 345, DstRule::None},    {"Dhaka", "Bangladesh", 360, DstRule::None},
    {"Bangkok", "Thailand", 420, DstRule::None},   {"Singapore", "Singapore", 480, DstRule::None},
    {"Beijing", "China", 480, DstRule::None},      {"Hong Kong", "China", 480, DstRule::None},
    {"Seoul", "South Korea", 540, DstRule::None},  {"Tokyo", "Japan", 540, DstRule::None},
    {"Adelaide", "Australia", 570, DstRule::AU_SOUTH}, {"Sydney", "Australia", 600, DstRule::AU_SOUTH},
    {"Brisbane", "Australia", 600, DstRule::None}, {"Auckland", "New Zealand", 720, DstRule::NZ},
    {"Honolulu", "USA", -600, DstRule::None},      {"Anchorage", "USA", -540, DstRule::US},
    {"Los Angeles", "USA", -480, DstRule::US},     {"Denver", "USA", -420, DstRule::US},
    {"Phoenix", "USA", -420, DstRule::None},       {"Chicago", "USA", -360, DstRule::US},
    {"Mexico City", "Mexico", -360, DstRule::None}, {"New York", "USA", -300, DstRule::US},
    {"Toronto", "Canada", -300, DstRule::US},      {"Bogota", "Colombia", -300, DstRule::None},
    {"Santiago", "Chile", -240, DstRule::CHILE},   {"Sao Paulo", "Brazil", -180, DstRule::None},
    {"Buenos Aires", "Argentina", -180, DstRule::None}, {"Reykjavik", "Iceland", 0, DstRule::None},
};

const PosixZone kZones[] = {
    {"Europe/Tirane", "CET-1CEST,M3.5.0,M10.5.0/3"},     {"Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Europe/Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"},      {"Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"},     {"Europe/Rome", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Madrid", "CET-1CEST,M3.5.0,M10.5.0/3"},     {"Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4"}, {"Europe/Istanbul", "<+03>-3"},
    {"Europe/Moscow", "MSK-3"},                          {"Africa/Cairo", "EET-2"},
    {"Africa/Nairobi", "EAT-3"},                         {"Africa/Johannesburg", "SAST-2"},
    {"Africa/Lagos", "WAT-1"},                           {"Asia/Dubai", "<+04>-4"},
    {"Asia/Karachi", "PKT-5"},                           {"Asia/Kolkata", "IST-5:30"},
    {"Asia/Kathmandu", "<+0545>-5:45"},                  {"Asia/Dhaka", "<+06>-6"},
    {"Asia/Bangkok", "<+07>-7"},                         {"Asia/Singapore", "<+08>-8"},
    {"Asia/Shanghai", "CST-8"},                          {"Asia/Hong_Kong", "HKT-8"},
    {"Asia/Seoul", "KST-9"},                             {"Asia/Tokyo", "JST-9"},
    {"Australia/Adelaide", "ACST-9:30ACDT,M10.1.0,M4.1.0/3"}, {"Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia/Brisbane", "AEST-10"},                   {"Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"Pacific/Honolulu", "HST10"},                       {"America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"},   {"America/Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"America/Phoenix", "MST7"},                         {"America/Chicago", "CST6CDT,M3.2.0,M11.1.0"},
    {"America/Mexico_City", "CST6"},                     {"America/New_York", "EST5EDT,M3.2.0,M11.1.0"},
    {"America/Toronto", "EST5EDT,M3.2.0,M11.1.0"},       {"America/Bogota", "<-05>5"},
    {"America/Santiago", "<-04>4<-03>,M9.1.6/24,M4.1.6/24"}, {"America/Sao_Paulo", "<-03>3"},
    {"America/Argentina/Buenos_Aires", "<-03>3"},        {"Atlantic/Reykjavik", "GMT0"},
    {"UTC", "UTC0"},
};
} // namespace

int worldCityCount() { return (int)(sizeof(kCities) / sizeof(kCities[0])); }
const WorldCity &worldCity(int i) { return kCities[i]; }
int posixZoneCount() { return (int)(sizeof(kZones) / sizeof(kZones[0])); }
const PosixZone &posixZone(int i) { return kZones[i]; }

} // namespace oslogic
