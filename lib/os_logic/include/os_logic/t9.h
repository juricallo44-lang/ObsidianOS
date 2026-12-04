// T9 keypad helpers: 2=ABC ... 9=WXYZ.
#pragma once

namespace oslogic {
char t9Digit(char c);                 // letter/digit -> keypad digit, 0 if none
// true if any word of `name` starts with the T9 sequence `digits`, or if the
// phone number contains `digits` as a substring.
bool t9Matches(const char *name, const char *number, const char *digits);
} // namespace oslogic
