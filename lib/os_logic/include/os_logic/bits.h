// Base conversion and 32-bit bit manipulation.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {
size_t toBase(uint32_t v, int base, char *out, size_t cap, int minDigits = 1);
bool parseBase(const char *s, int base, uint32_t &out); // false on invalid digit/overflow
bool parseSigned(const char *s, int32_t &out);
uint32_t rol32(uint32_t v, unsigned n);
uint32_t ror32(uint32_t v, unsigned n);
int popcount32(uint32_t v);
int highestSetBit(uint32_t v); // -1 if zero
} // namespace oslogic
