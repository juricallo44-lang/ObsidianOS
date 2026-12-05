// Small pure helpers: unbiased RNG reduction, password entropy, integer-cents
// money math, habit streaks, mu-law codec, WMO weather groups, FNV-1a, text
// sanitising for the Montserrat glyph set, and text pagination.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

// ---- random: unbiased integer in [0, n) by rejection sampling
using Rng32 = uint32_t (*)(void *ctx);
uint32_t uniformBelow(Rng32 rng, void *ctx, uint32_t n);
int32_t uniformRange(Rng32 rng, void *ctx, int32_t lo, int32_t hi); // inclusive

// ---- passwords
double passwordEntropyBits(size_t length, size_t poolSize);
const char *passwordStrength(double bits); // Weak / Fair / Strong / Very strong
int passwordStrengthLevel(double bits);    // 0..3
size_t buildCharPool(bool upper, bool lower, bool digits, bool symbols, bool excludeAmbiguous, char *pool, size_t cap);

// ---- money (integer cents)
bool parseCents(const char *s, int64_t &cents); // "12", "12.5", "-3.07", "1,234.50"
void formatCents(int64_t cents, char *out, size_t cap, bool thousands = true);
int64_t percentOfCents(int64_t cents, int32_t basisPoints); // rounds half away from zero

// ---- habits: history bit i = done (i days ago; bit 0 = today)
int habitCurrentStreak(uint64_t history);
int habitBestStreak(uint64_t history);
uint64_t habitShiftDays(uint64_t history, int days); // advance the day index

// ---- mu-law (G.711)
uint8_t mulawEncode(int16_t pcm);
int16_t mulawDecode(uint8_t u);

// ---- WMO weather codes
enum class WeatherGroup : uint8_t { Clear = 0, PartlyCloudy, Cloudy, Fog, Drizzle, Rain, Snow, Showers, Thunder };
WeatherGroup weatherGroup(int wmoCode);
const char *weatherGroupName(WeatherGroup g);

// ---- hashing
uint32_t fnv1a32(const char *s);
void fnvHex8(const char *s, char out[9]);

// ---- text
// Converts UTF-8 to the glyph set of LVGL's built-in Montserrat fonts:
// printable ASCII plus the degree sign, bullet and the OK/close symbols;
// accented Latin letters are folded to ASCII, typographic quotes/dashes/
// ellipsis and middle dots mapped, decoration (arrows, shapes, dingbats,
// icon-font and emoji code points) dropped, other letters -> '?'.
size_t sanitizeText(const char *in, char *out, size_t cap);
// Word-wrapped pagination over a text buffer. Returns the byte offset where the
// next page starts (<= len). cols = characters per line, rows = lines per page.
size_t nextPageBreak(const char *buf, size_t len, int cols, int rows);

} // namespace oslogic
