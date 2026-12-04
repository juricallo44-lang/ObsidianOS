// Battery — IO8 through a 100K/100K divider (Vbat = 2 x Vpin). There is no
// charge-status pin: above 4.25 V the board is treated as USB powered.
#pragma once
#include <stdint.h>

namespace Battery {
void begin();
void sample();          // call every 5 s (daemon task)
uint16_t millivolts();  // 16-sample moving average
uint8_t percent();
bool usbPowered();
uint8_t percentFromMv(uint16_t mv); // LiPo curve, 3300..4200 mV
} // namespace Battery
