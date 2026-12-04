// LedHal — single WS2812B on IO40 via the core's RMT-based rgbLedWrite.
#pragma once
#include <stdint.h>

namespace LedHal {
void begin();
void set(uint8_t r, uint8_t g, uint8_t b); // raw, no global brightness
void setOrder(uint8_t order);              // rgb_led_color_order_t
uint8_t order();
const char *orderName(uint8_t order);
} // namespace LedHal
