#include "Buttons.h"

#include <Arduino.h>

#include "board_pins.h"

namespace {
bool s_stable = false;
bool s_lastRaw = false;
uint32_t s_changeMs = 0;
uint32_t s_downMs = 0;
bool s_longFired = false;
} // namespace

namespace Buttons {

void begin() { pinMode(BOOT_BTN, INPUT_PULLUP); }

bool rawPressed() { return digitalRead(BOOT_BTN) == LOW; }

Event poll(uint32_t now) {
  bool raw = rawPressed();
  if (raw != s_lastRaw) {
    s_lastRaw = raw;
    s_changeMs = now;
  }
  if (now - s_changeMs < 30 || raw == s_stable) {
    if (s_stable && !s_longFired && now - s_downMs >= 1000) {
      s_longFired = true;
      return Event::Long;
    }
    return Event::None;
  }
  s_stable = raw;
  if (s_stable) {
    s_downMs = now;
    s_longFired = false;
    return Event::None;
  }
  return s_longFired ? Event::None : Event::Short;
}

} // namespace Buttons
