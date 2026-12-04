// Power — keep-awake requests (apps that must not auto-lock) and countdown
// timer state shared between the UI and the daemon.
#pragma once
#include <stdint.h>

namespace Power {
void keepAwake(bool on);   // reference counted
bool awakeRequested();
} // namespace Power

namespace CountdownTimer {
void start(uint32_t seconds);
void addSeconds(uint32_t seconds); // starts a timer if none is running
void pause();
void resume();
void cancel();
bool running();
bool paused();
uint32_t remainingSeconds();
uint32_t totalSeconds();
bool pollFinished();       // daemon: true once when the timer reaches zero
} // namespace CountdownTimer
