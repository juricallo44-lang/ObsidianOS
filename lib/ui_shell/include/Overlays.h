// Overlays — full-screen system overlays on lv_layer_sys(), above the lock
// screen and every app: the alarm (Snooze / Dismiss, pulsing ring, backlight
// forced to 100 %), the countdown-timer finish screen, and the incoming
// intercom call (Accept / Decline).
#pragma once
#include <stdint.h>

namespace Overlays {
void showAlarm(int alarmIdx, const char *label);
void showTimerDone();
void showIncomingCall(const uint8_t mac[6], const char *nick);
void hideCall();                 // caller hung up / ring timed out
bool active();
void setOnCallAccepted(void (*cb)());
} // namespace Overlays
