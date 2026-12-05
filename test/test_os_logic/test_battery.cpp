// Battery gauge tests (os_logic/battery.h).
#include <stdint.h>
#include <unity.h>

#include "os_logic/battery.h"

using oslogic::BatteryGauge;
using oslogic::BatteryModel;
using oslogic::lipoPercent;

namespace {
constexpr uint32_t kStep = 5000; // the daemon samples every 5 s

// Terminal voltage on battery for a resting voltage and backlight level
uint16_t loadedMv(uint16_t restMv, uint8_t bl) {
  BatteryModel m;
  int32_t ma = m.baseMa + (int32_t)m.backlightMa * bl / 100;
  return (uint16_t)(restMv - ma * m.resistanceMohm / 1000);
}

// Feeds n samples of the same reading; returns the time after the last one
uint32_t feed(BatteryGauge &g, uint32_t t, int n, uint16_t mv, uint8_t bl, bool usb) {
  for (int i = 0; i < n; ++i) {
    g.update(mv, bl, usb, t);
    t += kStep;
  }
  return t;
}
} // namespace

void test_battery_curve() {
  TEST_ASSERT_EQUAL_UINT8(0, lipoPercent(3000));
  TEST_ASSERT_EQUAL_UINT8(0, lipoPercent(3300));
  TEST_ASSERT_EQUAL_UINT8(50, lipoPercent(3840));
  TEST_ASSERT_EQUAL_UINT8(100, lipoPercent(4200));
  TEST_ASSERT_EQUAL_UINT8(100, lipoPercent(4300));
  uint8_t last = 0;
  for (uint16_t mv = 3000; mv <= 4300; mv += 5) {
    uint8_t p = lipoPercent(mv);
    TEST_ASSERT_TRUE(p >= last);
    last = p;
  }
}

void test_battery_load_compensation() {
  BatteryGauge a, b;
  feed(a, 0, 40, loadedMv(3840, 100), 100, false);
  feed(b, 0, 40, loadedMv(3840, 0), 0, false);
  TEST_ASSERT_TRUE(a.valid());
  TEST_ASSERT_EQUAL_UINT8(50, a.percent());
  TEST_ASSERT_EQUAL_UINT8(50, b.percent());
  TEST_ASSERT_UINT16_WITHIN(2, 3840, a.restMv());
  TEST_ASSERT_FALSE(a.external());
}

void test_battery_screen_off_no_rise() {
  BatteryGauge g;
  uint32_t t = feed(g, 0, 40, loadedMv(3800, 100), 100, false);
  uint8_t before = g.percent();
  // The screen turns off: the terminal voltage recovers by more than the
  // model expects (the cell relaxes too); the shown charge must not rise
  t = feed(g, t, 20, (uint16_t)(loadedMv(3800, 0) + 15), 0, false);
  TEST_ASSERT_TRUE(g.percent() <= before);
  TEST_ASSERT_FALSE(g.external());
  // Noise around a slow discharge never moves it up either
  uint8_t last = g.percent();
  for (int i = 0; i < 200; ++i) {
    uint16_t rest = (uint16_t)(3800 - i / 4);
    uint16_t mv = (uint16_t)(loadedMv(rest, 60) + ((i % 3) - 1) * 20);
    g.update(mv, 60, false, t);
    t += kStep;
    TEST_ASSERT_TRUE(g.percent() <= last);
    last = g.percent();
  }
  TEST_ASSERT_TRUE(last < before);
}

void test_battery_boot_settles() {
  BatteryGauge g;
  // The first reading at boot catches Wi-Fi starting up (60 mV extra sag)
  uint32_t t = feed(g, 0, 1, (uint16_t)(loadedMv(3870, 100) - 60), 100, false);
  TEST_ASSERT_TRUE(g.percent() < 50);
  // The shown value recovers during the settling minute, then only falls
  t = feed(g, t, 40, loadedMv(3870, 100), 100, false);
  TEST_ASSERT_UINT8_WITHIN(2, 60, g.percent());
}

void test_battery_usb_host_charging() {
  BatteryModel m;
  BatteryGauge g;
  uint32_t t = feed(g, 0, 20, loadedMv(3840, 100), 100, false);
  TEST_ASSERT_EQUAL_UINT8(50, g.percent());
  // Plugged into a computer: constant-current charge lifts the terminal
  // voltage by I x R; the gauge takes that back off
  uint16_t lift = (uint16_t)(m.chargeMa * m.resistanceMohm / 1000);
  t = feed(g, t, 20, (uint16_t)(3840 + lift), 100, true);
  TEST_ASSERT_TRUE(g.external());
  TEST_ASSERT_UINT8_WITHIN(1, 50, g.percent());
  // Charging: the percentage rises with the voltage, small dips do not lower it
  t = feed(g, t, 40, (uint16_t)(3950 + lift), 100, true);
  uint8_t high = g.percent();
  TEST_ASSERT_UINT8_WITHIN(1, 70, high);
  t = feed(g, t, 3, (uint16_t)(3930 + lift), 100, true);
  TEST_ASSERT_EQUAL_UINT8(high, g.percent());
  // Holding the saturation voltage at the end of the charge: full
  t = feed(g, t, 60, m.fullMv, 100, true);
  TEST_ASSERT_EQUAL_UINT8(100, g.percent());
  // Unplugged: back on battery at once
  feed(g, t, 1, loadedMv(4180, 100), 100, false);
  TEST_ASSERT_FALSE(g.external());
  TEST_ASSERT_UINT8_WITHIN(2, 98, g.percent());
}

void test_battery_no_battery() {
  BatteryGauge g;
  feed(g, 0, 3, 4350, 100, false); // charger output with no cell attached
  TEST_ASSERT_TRUE(g.external());
}

void test_battery_wall_charger() {
  BatteryModel m;
  BatteryGauge g;
  uint32_t t = feed(g, 0, 20, loadedMv(3840, 100), 100, false);
  TEST_ASSERT_EQUAL_UINT8(50, g.percent());
  // A phone charger: no USB host, so only the voltage tells. The cell now
  // takes the charge current instead of supplying the load.
  uint16_t lift = (uint16_t)(m.chargeMa * m.resistanceMohm / 1000);
  t = feed(g, t, 12, (uint16_t)(3840 + lift), 100, false);
  TEST_ASSERT_FALSE(g.external()); // not after one minute
  t = feed(g, t, 40, (uint16_t)(3840 + lift), 100, false);
  TEST_ASSERT_TRUE(g.external());
  TEST_ASSERT_UINT8_WITHIN(2, 50, g.percent());
  // Charging on
  t = feed(g, t, 60, (uint16_t)(3900 + lift), 100, false);
  TEST_ASSERT_TRUE(g.external());
  uint8_t charged = g.percent();
  TEST_ASSERT_TRUE(charged > 55);
  // Unplugged: the voltage drops under load; within a couple of minutes the
  // gauge is back on battery
  t = feed(g, t, 30, loadedMv(3900, 100), 100, false);
  TEST_ASSERT_FALSE(g.external());
  TEST_ASSERT_UINT8_WITHIN(3, lipoPercent(3900), g.percent());
}

void test_battery_false_charger_times_out() {
  BatteryGauge g;
  // After a heavy load the cell recovers by more than the rise threshold:
  // it looks like a charger for a moment, but the charging estimate then
  // sits far below the shown value and the gauge returns to battery
  uint32_t t = feed(g, 0, 20, loadedMv(3780, 100), 100, false);
  uint8_t before = g.percent();
  bool sawExternal = false;
  for (int i = 0; i < 120; ++i) {
    t = feed(g, t, 1, loadedMv(3850, 100), 100, false);
    if (g.external()) {
      sawExternal = true;
      TEST_ASSERT_EQUAL_UINT8(before, g.percent()); // no jump while it decides
    }
  }
  TEST_ASSERT_TRUE(sawExternal);
  TEST_ASSERT_FALSE(g.external());
  TEST_ASSERT_UINT8_WITHIN(2, lipoPercent(3850), g.percent());
}

void test_battery_charger_stall() {
  BatteryModel m;
  BatteryGauge g;
  uint16_t lift = (uint16_t)(m.chargeMa * m.resistanceMohm / 1000);
  uint32_t t = feed(g, 0, 20, loadedMv(3840, 100), 100, false);
  t = feed(g, t, 40, (uint16_t)(3840 + lift), 100, false);
  TEST_ASSERT_TRUE(g.external());
  // The voltage stays put (no charge going in) for longer than the stall time
  t = feed(g, t, 15 * 12 + 2, (uint16_t)(3840 + lift), 100, false);
  TEST_ASSERT_FALSE(g.external());
}

void runBatteryTests() {
  RUN_TEST(test_battery_curve);
  RUN_TEST(test_battery_load_compensation);
  RUN_TEST(test_battery_screen_off_no_rise);
  RUN_TEST(test_battery_boot_settles);
  RUN_TEST(test_battery_usb_host_charging);
  RUN_TEST(test_battery_no_battery);
  RUN_TEST(test_battery_wall_charger);
  RUN_TEST(test_battery_false_charger_times_out);
  RUN_TEST(test_battery_charger_stall);
}
