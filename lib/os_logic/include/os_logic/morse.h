// International Morse code: encode/decode and PARIS timing.
#pragma once
#include <stddef.h>

namespace oslogic {

const char *morseFor(char c);          // nullptr if unsupported
char charForMorse(const char *code);   // 0 if unknown
// "SOS HELP" -> "... --- ... / .... . .-.. .--."
size_t morseEncode(const char *text, char *out, size_t cap);
// ".- -... / -.-." -> "AB C"; unknown symbols become '?'
size_t morseDecode(const char *morse, char *out, size_t cap);

struct MorseTiming {
  int dotMs;
  int dashMs;
  int intraMs;  // between elements of a character
  int charGapMs;
  int wordGapMs;
};
// Farnsworth: characters at `wpm`, spacing stretched to an effective `effWpm` (<= wpm)
MorseTiming morseTiming(int wpm, int effWpm);

int morseTableSize();
char morseTableChar(int i);

} // namespace oslogic
