#include "LedHal.h"

#include <Arduino.h>

#include "board_pins.h"

namespace {
uint8_t s_order = (uint8_t)LED_ORDER;
const char *const kNames[] = {"RGB", "BGR", "BRG", "RBG", "GBR", "GRB"};
} // namespace

namespace LedHal {
void begin() { set(0, 0, 0); }
void set(uint8_t r, uint8_t g, uint8_t b) { rgbLedWriteOrdered(RGB_LED_PIN, (rgb_led_color_order_t)s_order, r, g, b); }
void setOrder(uint8_t order) { s_order = order <= LED_COLOR_ORDER_GRB ? order : (uint8_t)LED_COLOR_ORDER_GRB; }
uint8_t order() { return s_order; }
const char *orderName(uint8_t order) { return order < 6 ? kNames[order] : "?"; }
} // namespace LedHal
