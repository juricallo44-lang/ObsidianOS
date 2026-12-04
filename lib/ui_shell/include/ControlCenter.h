// ControlCenter — pull-down panel (320x380, rounded bottom) with toggles
// (Wi-Fi, LED, Do Not Disturb, Dark/Light), brightness and volume sliders,
// quick actions (Flashlight, Lock now, Timer +5 min, Calculator) and the
// notification list with "Clear all". Swipe up or tap outside to dismiss.
#pragma once

namespace ControlCenter {
void open();
void close();
bool isOpen();
void refresh(); // notifications / toggles changed while open
} // namespace ControlCenter
