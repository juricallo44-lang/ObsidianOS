// Clock - World (up to 8 cities, os_logic DST math), Alarms (AlarmStore,
// fired by the Daemon), Stopwatch (esp_timer, 99 laps, keeps running in the
// background) and Timer (CountdownTimer service). Intents: "timer", "alarms".
#pragma once
#include "AppBase.h"

AppBase *createClockApp();
