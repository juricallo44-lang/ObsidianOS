// LockScreen — big clock, date, weather pill (from the Weather cache),
// up to 3 notifications, slide-to-unlock (280x56 track, 48 px knob, unlock at
// >= 90 %, spring back otherwise, shimmering hint) and, with a PIN set, a
// 4-digit keypad with shake on error and a 30 s lockout after 5 failures.
#pragma once
#include <lvgl.h>

namespace LockScreen {
void begin(void (*onUnlocked)());
void show();
void hide();
bool visible();
void refresh(); // clock / notifications / weather
} // namespace LockScreen
