// Log — Serial logging plus a small in-RAM ring of recent lines (About & Help).
#pragma once
#include <stddef.h>

namespace Log {
void begin();
void printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int lineCount();
bool line(int idxFromNewest, char *out, size_t cap);
} // namespace Log
