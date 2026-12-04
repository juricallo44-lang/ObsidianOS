#include "Power.h"

#include <Arduino.h>

#include "SystemState.h"

namespace {
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
int s_awake = 0;
uint32_t s_endMs = 0;
uint32_t s_total = 0;
uint32_t s_pausedRemain = 0;
bool s_running = false;
bool s_paused = false;
bool s_finished = false;

void publish() {
  bool r = s_running;
  SystemState::update([r](SystemStateData &d) { d.timerRunning = r; });
}
} // namespace

namespace Power {
void keepAwake(bool on) {
  portENTER_CRITICAL(&s_mux);
  s_awake += on ? 1 : -1;
  if (s_awake < 0) s_awake = 0;
  portEXIT_CRITICAL(&s_mux);
}
bool awakeRequested() { return s_awake > 0; }
} // namespace Power

namespace CountdownTimer {
void start(uint32_t seconds) {
  portENTER_CRITICAL(&s_mux);
  s_total = seconds;
  s_endMs = millis() + seconds * 1000u;
  s_running = seconds > 0;
  s_paused = false;
  s_finished = false;
  portEXIT_CRITICAL(&s_mux);
  publish();
}

void addSeconds(uint32_t seconds) {
  if (!s_running) {
    start(seconds);
    return;
  }
  portENTER_CRITICAL(&s_mux);
  s_total += seconds;
  if (s_paused) s_pausedRemain += seconds * 1000u;
  else s_endMs += seconds * 1000u;
  portEXIT_CRITICAL(&s_mux);
}

void pause() {
  portENTER_CRITICAL(&s_mux);
  if (s_running && !s_paused) {
    int32_t rem = (int32_t)(s_endMs - millis());
    s_pausedRemain = rem > 0 ? (uint32_t)rem : 0;
    s_paused = true;
  }
  portEXIT_CRITICAL(&s_mux);
}

void resume() {
  portENTER_CRITICAL(&s_mux);
  if (s_running && s_paused) {
    s_endMs = millis() + s_pausedRemain;
    s_paused = false;
  }
  portEXIT_CRITICAL(&s_mux);
}

void cancel() {
  portENTER_CRITICAL(&s_mux);
  s_running = false;
  s_paused = false;
  portEXIT_CRITICAL(&s_mux);
  publish();
}

bool running() { return s_running; }
bool paused() { return s_paused; }

uint32_t remainingSeconds() {
  if (!s_running) return 0;
  if (s_paused) return (s_pausedRemain + 999) / 1000;
  int32_t rem = (int32_t)(s_endMs - millis());
  return rem > 0 ? ((uint32_t)rem + 999) / 1000 : 0;
}

uint32_t totalSeconds() { return s_total; }

bool pollFinished() {
  bool fire = false;
  portENTER_CRITICAL(&s_mux);
  if (s_running && !s_paused && (int32_t)(s_endMs - millis()) <= 0) {
    s_running = false;
    s_finished = true;
    fire = true;
  }
  portEXIT_CRITICAL(&s_mux);
  if (fire) publish();
  return fire;
}
} // namespace CountdownTimer
