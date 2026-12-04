// ES8311 mono codec (I2C 0x18). Register sequence ported from Espressif's
// Apache-2.0 es8311 driver (esp-bsp / esp-adf): slave mode, MCLK = 256 x fs,
// I2S Philips 16-bit, DAC + ADC (analog mic) enabled.
#pragma once
#include <stdint.h>

namespace Es8311 {
bool begin();                 // full init, DAC volume 0 and soft-muted
bool present();
bool chipId(uint8_t &id1, uint8_t &id2); // expect 0x83 / 0x11
bool setVolume(uint8_t pct);  // 0..100 -> DAC reg 0x32
bool setMute(bool mute);      // DAC soft mute (reg 0x31)
bool setMicGain(uint8_t step); // 0..7 -> 0..42 dB PGA
bool powerDown();
bool powerUp();
} // namespace Es8311
