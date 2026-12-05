#include "StressTest.h"

#ifdef STRESS_TEST

#include <esp_heap_caps.h>
#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#include "AppManager.h"
#include "Log.h"
#include "Power.h"
#include "Storage.h"
#include "Widgets.h"

namespace {
constexpr int kCycles = 20;
constexpr int32_t kToleranceBytes = 2048;
constexpr uint32_t kTickMs = 60;
constexpr int kOpenTicks = 4;     // let onCreate's async work and first timers run
constexpr int kCloseTicks = 2;
constexpr int kSettleTicks = 15;  // ~0.9 s for queued events and deferred deletes
const char *kReportPath = FS_ROOT "/stress_report.txt";

enum class Phase : uint8_t { Begin, WarmOpen, WarmClose, Measure, Open, Close, Settle, Next, Done };

struct Result {
  int32_t dInternal; // bytes lost (positive = leak)
  int32_t dPsram;
};

lv_timer_t *s_timer = nullptr;
Phase s_phase = Phase::Begin;
int s_app = 0;
int s_cycle = 0;
int s_wait = 0;
size_t s_intBefore = 0, s_psBefore = 0;
Result s_res[kAppCount];
int s_failed = 0;

size_t internalFree() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }
size_t psramFree() { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); }

AppId appAt(int i) { return AppManager::at(i)->id; }
const char *nameAt(int i) { return AppManager::at(i)->name; }

void wait(int ticks, Phase next) {
  s_wait = ticks;
  s_phase = next;
}

void finish() {
  char line[96];
  char *report = static_cast<char *>(heap_caps_malloc(8192, MALLOC_CAP_SPIRAM));
  size_t used = 0;
  if (report) report[0] = 0;
  Log::printf("stress: %d of %d apps within %ld bytes\n", AppManager::count() - s_failed, AppManager::count(),
              (long)kToleranceBytes);
  for (int i = 0; i < AppManager::count(); ++i) {
    bool ok = s_res[i].dInternal <= kToleranceBytes && s_res[i].dPsram <= kToleranceBytes;
    snprintf(line, sizeof(line), "%-12s internal %+6ld  psram %+6ld  %s\n", nameAt(i), (long)-s_res[i].dInternal,
             (long)-s_res[i].dPsram, ok ? "OK" : "LEAK");
    Log::printf("stress: %s", line);
    if (report && used + strlen(line) < 8192) {
      memcpy(report + used, line, strlen(line) + 1);
      used += strlen(line);
    }
  }
  if (report) {
    Storage::writeTextAtomic(kReportPath, report);
    heap_caps_free(report);
  }
  Power::keepAwake(false);
  char msg[160];
  if (!s_failed) {
    snprintf(msg, sizeof(msg), "All %d apps opened and closed %d times with heap deltas within %ld bytes.",
             AppManager::count(), kCycles, (long)kToleranceBytes);
  } else {
    snprintf(msg, sizeof(msg), "%d app(s) lost more than %ld bytes. See the serial log or %s.", s_failed,
             (long)kToleranceBytes, kReportPath);
  }
  Ui::info(s_failed ? "Stress test: FAILED" : "Stress test: passed", msg);
}

void step(lv_timer_t *) {
  if (s_wait > 0) {
    --s_wait;
    return;
  }
  switch (s_phase) {
  case Phase::Begin:
    s_app = 0;
    s_failed = 0;
    Log::printf("stress: %d apps x %d cycles, tolerance %ld bytes\n", AppManager::count(), kCycles,
                (long)kToleranceBytes);
    wait(0, Phase::WarmOpen);
    break;
  case Phase::WarmOpen: // first open allocates lazily-created shared state (icon cache, files, statics)
    AppManager::launch(appAt(s_app));
    wait(kOpenTicks, Phase::WarmClose);
    break;
  case Phase::WarmClose:
    AppManager::closeRecent(appAt(s_app));
    wait(kSettleTicks, Phase::Measure);
    break;
  case Phase::Measure:
    s_intBefore = internalFree();
    s_psBefore = psramFree();
    s_cycle = 0;
    wait(0, Phase::Open);
    break;
  case Phase::Open:
    AppManager::launch(appAt(s_app));
    wait(kOpenTicks, Phase::Close);
    break;
  case Phase::Close:
    AppManager::closeRecent(appAt(s_app));
    if (++s_cycle < kCycles)
      wait(kCloseTicks, Phase::Open);
    else
      wait(kSettleTicks, Phase::Settle);
    break;
  case Phase::Settle: {
    Result &r = s_res[s_app];
    r.dInternal = (int32_t)s_intBefore - (int32_t)internalFree();
    r.dPsram = (int32_t)s_psBefore - (int32_t)psramFree();
    bool ok = r.dInternal <= kToleranceBytes && r.dPsram <= kToleranceBytes;
    if (!ok) ++s_failed;
    Log::printf("stress: %-12s %dx  internal %+ld  psram %+ld  %s\n", nameAt(s_app), kCycles, (long)-r.dInternal,
                (long)-r.dPsram, ok ? "OK" : "LEAK");
    wait(0, Phase::Next);
    break;
  }
  case Phase::Next:
    if (++s_app < AppManager::count() && s_app < kAppCount)
      wait(0, Phase::WarmOpen);
    else
      wait(0, Phase::Done);
    break;
  case Phase::Done:
    lv_timer_del(s_timer);
    s_timer = nullptr;
    finish();
    break;
  }
}
} // namespace

namespace StressTest {
void start() {
  if (s_timer) return;
  Power::keepAwake(true); // no auto-lock in the middle of a run
  s_phase = Phase::Begin;
  s_wait = 30; // let the boot finish settling first
  s_timer = lv_timer_create(step, kTickMs, nullptr);
}

bool running() { return s_timer != nullptr; }
} // namespace StressTest

#endif // STRESS_TEST
