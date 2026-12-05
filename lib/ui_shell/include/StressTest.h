// StressTest — debug-only leak check, compiled in with -DSTRESS_TEST
// (`pio run -e stress`). After boot it opens and closes every registered app
// 20 times (after one warm-up cycle) and compares internal and PSRAM free
// heap before and after; a delta above 2 KB fails the app. Results go to the
// serial log, to /littlefs/stress_report.txt and to an on-screen summary.
#pragma once

namespace StressTest {
void start();
bool running();
} // namespace StressTest
