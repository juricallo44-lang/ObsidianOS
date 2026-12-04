#include "os_logic/bits.h"

#include <ctype.h>

namespace oslogic {

size_t toBase(uint32_t v, int base, char *out, size_t cap, int minDigits) {
  static const char kDigits[] = "0123456789ABCDEF";
  char tmp[40];
  int n = 0;
  do {
    tmp[n++] = kDigits[v % (uint32_t)base];
    v /= (uint32_t)base;
  } while (v && n < 39);
  while (n < minDigits && n < 39) tmp[n++] = '0';
  size_t k = 0;
  while (n > 0 && k + 1 < cap) out[k++] = tmp[--n];
  if (cap) out[k] = 0;
  return k;
}

bool parseBase(const char *s, int base, uint32_t &out) {
  uint64_t v = 0;
  bool any = false;
  for (const char *p = s; *p; ++p) {
    char c = (char)toupper((unsigned char)*p);
    if (c == ' ' || c == '_') continue;
    int d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
    else return false;
    if (d >= base) return false;
    v = v * (uint64_t)base + (uint64_t)d;
    if (v > 0xFFFFFFFFull) return false;
    any = true;
  }
  out = (uint32_t)v;
  return any;
}

bool parseSigned(const char *s, int32_t &out) {
  bool neg = false;
  while (*s == ' ') ++s;
  if (*s == '-') {
    neg = true;
    ++s;
  } else if (*s == '+') {
    ++s;
  }
  uint32_t mag;
  if (!parseBase(s, 10, mag)) return false;
  if (neg) {
    if (mag > 0x80000000u) return false;
    out = (int32_t)(0u - mag);
  } else {
    if (mag > 0x7FFFFFFFu) return false;
    out = (int32_t)mag;
  }
  return true;
}

uint32_t rol32(uint32_t v, unsigned n) {
  n &= 31;
  return n ? (v << n) | (v >> (32 - n)) : v;
}
uint32_t ror32(uint32_t v, unsigned n) {
  n &= 31;
  return n ? (v >> n) | (v << (32 - n)) : v;
}
int popcount32(uint32_t v) {
  int c = 0;
  while (v) {
    v &= v - 1;
    ++c;
  }
  return c;
}
int highestSetBit(uint32_t v) {
  int b = -1;
  while (v) {
    ++b;
    v >>= 1;
  }
  return b;
}

} // namespace oslogic
