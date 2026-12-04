// FsJobs — Core 0 task for long file operations (copy, move across
// filesystems, recursive delete, book pagination). Progress and results come
// back as FsProgress / FsDone UiEvents keyed by requestId.
#pragma once
#include <stdint.h>

#include "ServiceTypes.h"

namespace FsJobs {
void task(void *);
uint32_t copy(const char *src, const char *dst);
uint32_t move(const char *src, const char *dst);
uint32_t removeTree(const char *path);
// FsDone payload = PageTable* (offsets of page starts); i0 = 1 ok
uint32_t paginate(const char *path, int cols, int rows);
void cancel(uint32_t requestId);
bool busy();
} // namespace FsJobs
