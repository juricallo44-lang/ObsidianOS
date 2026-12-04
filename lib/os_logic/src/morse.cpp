#include "os_logic/morse.h"

#include <ctype.h>
#include <string.h>

namespace oslogic {
namespace {
struct M {
  char c;
  const char *code;
};
const M kTable[] = {{'A', ".-"},     {'B', "-..."},   {'C', "-.-."},   {'D', "-.."},    {'E', "."},      {'F', "..-."},
                    {'G', "--."},    {'H', "...."},   {'I', ".."},     {'J', ".---"},   {'K', "-.-"},    {'L', ".-.."},
                    {'M', "--"},     {'N', "-."},     {'O', "---"},    {'P', ".--."},   {'Q', "--.-"},   {'R', ".-."},
                    {'S', "..."},    {'T', "-"},      {'U', "..-"},    {'V', "...-"},   {'W', ".--"},    {'X', "-..-"},
                    {'Y', "-.--"},   {'Z', "--.."},   {'0', "-----"},  {'1', ".----"},  {'2', "..---"},  {'3', "...--"},
                    {'4', "....-"},  {'5', "....."},  {'6', "-...."},  {'7', "--..."},  {'8', "---.."},  {'9', "----."},
                    {'.', ".-.-.-"}, {',', "--..--"}, {'?', "..--.."}, {'\'', ".----."}, {'!', "-.-.--"}, {'/', "-..-."},
                    {'(', "-.--."},  {')', "-.--.-"}, {'&', ".-..."},  {':', "---..."}, {';', "-.-.-."}, {'=', "-...-"},
                    {'+', ".-.-."},  {'-', "-....-"}, {'_', "..--.-"}, {'"', ".-..-."}, {'$', "...-..-"}, {'@', ".--.-."}};
const int kN = sizeof(kTable) / sizeof(kTable[0]);

void append(char *out, size_t cap, size_t &n, const char *s) {
  while (*s && n + 1 < cap) out[n++] = *s++;
  out[n] = 0;
}
} // namespace

const char *morseFor(char c) {
  c = (char)toupper((unsigned char)c);
  for (const auto &m : kTable)
    if (m.c == c) return m.code;
  return nullptr;
}

char charForMorse(const char *code) {
  for (const auto &m : kTable)
    if (!strcmp(m.code, code)) return m.c;
  return 0;
}

size_t morseEncode(const char *text, char *out, size_t cap) {
  size_t n = 0;
  if (cap) out[0] = 0;
  bool needSpace = false, pendingWord = false;
  for (const char *p = text; *p; ++p) {
    if (isspace((unsigned char)*p)) {
      if (needSpace) pendingWord = true;
      continue;
    }
    const char *code = morseFor(*p);
    if (!code) continue;
    if (pendingWord) {
      append(out, cap, n, " / ");
      pendingWord = false;
    } else if (needSpace) {
      append(out, cap, n, " ");
    }
    append(out, cap, n, code);
    needSpace = true;
  }
  return n;
}

size_t morseDecode(const char *morse, char *out, size_t cap) {
  size_t n = 0;
  if (cap) out[0] = 0;
  char sym[10];
  size_t sl = 0;
  auto flush = [&]() {
    if (sl == 0) return;
    sym[sl] = 0;
    char c = sl < sizeof(sym) - 1 ? charForMorse(sym) : 0;
    if (n + 1 < cap) out[n++] = c ? c : '?';
    out[n] = 0;
    sl = 0;
  };
  for (const char *p = morse;; ++p) {
    char c = *p;
    if (c == '.' || c == '-') {
      if (sl < sizeof(sym) - 1) sym[sl++] = c;
      else sl = sizeof(sym) - 1; // overflow -> unknown
    } else if (c == '/' || c == '|') {
      flush();
      if (n > 0 && out[n - 1] != ' ' && n + 1 < cap) {
        out[n++] = ' ';
        out[n] = 0;
      }
    } else {
      flush();
      if (!c) break;
    }
  }
  while (n > 0 && out[n - 1] == ' ') out[--n] = 0;
  return n;
}

MorseTiming morseTiming(int wpm, int effWpm) {
  if (wpm < 1) wpm = 1;
  if (effWpm < 1 || effWpm > wpm) effWpm = wpm;
  MorseTiming t;
  t.dotMs = 1200 / wpm;
  t.dashMs = t.dotMs * 3;
  t.intraMs = t.dotMs;
  if (effWpm == wpm) {
    t.charGapMs = t.dotMs * 3;
    t.wordGapMs = t.dotMs * 7;
  } else {
    // ARRL Farnsworth: ta = (60*c - 37.2*s) / (s*c) seconds, gaps = 3ta/19 and 7ta/19
    double c = wpm, s = effWpm;
    double ta = (60.0 * c - 37.2 * s) / (s * c) * 1000.0;
    t.charGapMs = (int)(3.0 * ta / 19.0);
    t.wordGapMs = (int)(7.0 * ta / 19.0);
  }
  return t;
}

int morseTableSize() { return kN; }
char morseTableChar(int i) { return kTable[i].c; }

} // namespace oslogic
