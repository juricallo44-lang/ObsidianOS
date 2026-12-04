// LedService — status LED animator on an esp_timer (20 ms tick, no task).
// Layers by priority: Flashlight > Alarm > Call > App (breathe / colour /
// custom) > Notification blink > Charging > Off. Global brightness and the
// on/off switch come from Settings.
#pragma once
#include <stdint.h>

namespace LedService {
enum class Layer : uint8_t { Charging = 0, Notify, App, Call, Alarm, Flashlight, Count };
enum class Effect : uint8_t { Off = 0, Solid, Blink, Breathe, Pulse, Rainbow, Strobe, Sos };

void begin();
void set(Layer layer, Effect fx, uint8_t r, uint8_t g, uint8_t b, uint16_t periodMs = 1000);
void clear(Layer layer);
void notifyBlink(uint8_t r, uint8_t g, uint8_t b, uint8_t count = 3);
void setEnabled(bool on);
void setBrightness(uint8_t pct);
void preview(uint8_t r, uint8_t g, uint8_t b); // 1.5 s solid on the App layer
// Breathe app: drive phase directly (0..255 = brightness), period-free
void setLevel(uint8_t r, uint8_t g, uint8_t b, uint8_t level);
void currentColor(uint8_t &r, uint8_t &g, uint8_t &b);
} // namespace LedService
