// LVGL heap hooks: all LVGL allocations go to the 8 MB OPI PSRAM.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void *lv_psram_malloc(size_t size);
void lv_psram_free(void *p);
void *lv_psram_realloc(void *p, size_t size);
#ifdef __cplusplus
}
#endif
