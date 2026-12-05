// I2CBus — the only owner of Wire. Touch (Core 1), ES8311 (Core 0) and the
// expansion header share SDA 38 / SCL 39, so every transaction takes a mutex
// with a 5 ms timeout. Never call Wire directly anywhere else.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace I2CBus {
bool begin(int sda, int scl, uint32_t hz);
bool probe(uint8_t addr);
bool writeReg(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len);
bool writeReg8(uint8_t addr, uint8_t reg, uint8_t value);
bool readRegs(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len);
bool readReg8(uint8_t addr, uint8_t reg, uint8_t &value);
// 16-bit register address, sent big-endian (Sitronix ST7123 touch)
bool readRegs16(uint8_t addr, uint16_t reg, uint8_t *buf, size_t len);
// scan 0x08..0x77, fills up to max addresses, returns count found
int scan(uint8_t *found, int max);
uint32_t timeoutCount();
uint32_t errorCount();
} // namespace I2CBus
