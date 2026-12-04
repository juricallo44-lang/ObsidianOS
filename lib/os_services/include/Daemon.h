// Daemon — Core 0 housekeeping task (250 ms tick): BOOT button, battery,
// alarms, reminders, countdown timer, water reminders, midnight rollover,
// auto-lock (dim to 20% for 10 s, then off + lock) and the heap log.
#pragma once
#include <stdint.h>

namespace Daemon {
void task(void *);
void setLocked(bool locked);   // UI reports lock-screen state
bool locked();
void setUiHeartbeat();         // UI task calls once per loop (watchdog evidence in About)
uint32_t uiStallMaxMs();
uint32_t minInternalFree();
uint32_t lastHeapLogMs();
} // namespace Daemon
