#include <string.h>
#include <unity.h>

#include "os_logic/weather.h"

using namespace oslogic;

static void test_uv_and_pressure() {
  TEST_ASSERT_EQUAL_STRING("Low", uvLevel(2.9f));
  TEST_ASSERT_EQUAL_STRING("Moderate", uvLevel(3.0f));
  TEST_ASSERT_EQUAL_STRING("High", uvLevel(7.9f));
  TEST_ASSERT_EQUAL_STRING("Very high", uvLevel(10.0f));
  TEST_ASSERT_EQUAL_STRING("Extreme", uvLevel(11.5f));
  TEST_ASSERT_EQUAL_STRING("Steady", pressureTrend(0.5f));
  TEST_ASSERT_EQUAL_STRING("Rising", pressureTrend(1.2f));
  TEST_ASSERT_EQUAL_STRING("Falling fast", pressureTrend(-3.4f));
  TEST_ASSERT_EQUAL_STRING("Snow", precipWord(73));
  TEST_ASSERT_EQUAL_STRING("Thunderstorms", precipWord(95));
  TEST_ASSERT_EQUAL_STRING("Rain", precipWord(61));
}

static void test_headline() {
  float pop[12] = {0, 10, 20, 70, 80, 0, 0, 0, 0, 0, 0, 0};
  int code[12] = {1, 1, 2, 61, 63, 3, 3, 3, 3, 3, 3, 3};
  FcDay days[7] = {{6, 61, 10, 80}, {0, 3, 11, 10}, {1, 3, 12, 0}, {2, 3, 16, 0},
                   {3, 3, 15, 0},   {4, 3, 9, 0},   {5, 3, 10, 0}};
  char out[160];
  weatherHeadline(pop, code, 12, days, 7, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Rain likely in about 3 hours. Warming to 16\xC2\xB0 by Tuesday.", out);

  float dry[12] = {0};
  int clear[12] = {0};
  days[2].pop = 75;
  days[2].code = 71;
  weatherHeadline(dry, clear, 12, days, 7, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Snow likely on Monday. Warming to 16\xC2\xB0 by Tuesday.", out);

  days[2].pop = 0;
  for (int d = 1; d < 7; ++d) days[d].tmax = 9;
  days[1].pop = 65;
  weatherHeadline(dry, clear, 12, days, 7, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Rain likely tomorrow.", out);

  days[1].pop = 0;
  days[4].tmax = 3;
  weatherHeadline(dry, clear, 12, days, 7, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Dry for the next 7 days. Cooling to 3\xC2\xB0 by Wednesday.", out);

  pop[0] = 90;
  code[0] = 95;
  weatherHeadline(pop, code, 12, days, 1, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Thunderstorms likely now.", out);
}

void runWeatherTests() {
  RUN_TEST(test_uv_and_pressure);
  RUN_TEST(test_headline);
}
