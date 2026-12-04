// Buttons — BOOT (IO0) as a hardware key after boot: short press = Home,
// long press (1 s) = lock screen. Polled from the UI loop, debounced.
#pragma once
#include <stdint.h>

namespace Buttons {
enum class Event : uint8_t { None, Short, Long };
void begin();
Event poll(uint32_t nowMs);
bool rawPressed();
} // namespace Buttons
