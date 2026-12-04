#include "os_logic/t9.h"

#include <ctype.h>
#include <string.h>

namespace oslogic {

char t9Digit(char c) {
  c = (char)toupper((unsigned char)c);
  if (c >= '0' && c <= '9') return c;
  static const char *const kKeys[] = {"ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ"};
  for (int k = 0; k < 8; ++k)
    if (strchr(kKeys[k], c) && c) return (char)('2' + k);
  return 0;
}

bool t9Matches(const char *name, const char *number, const char *digits) {
  if (!digits || !*digits) return false;
  size_t dl = strlen(digits);
  if (number) {
    // compare against the number's digits only
    char nd[40];
    size_t k = 0;
    for (const char *p = number; *p && k < sizeof(nd) - 1; ++p)
      if (isdigit((unsigned char)*p) || *p == '*' || *p == '#') nd[k++] = *p;
    nd[k] = 0;
    if (strstr(nd, digits)) return true;
  }
  if (!name) return false;
  const char *p = name;
  while (*p) {
    while (*p && !isalnum((unsigned char)*p)) ++p;
    if (!*p) break;
    size_t i = 0;
    const char *q = p;
    while (i < dl && *q && isalnum((unsigned char)*q) && t9Digit(*q) == digits[i]) {
      ++i;
      ++q;
    }
    if (i == dl) return true;
    while (*p && isalnum((unsigned char)*p)) ++p;
  }
  return false;
}

} // namespace oslogic
