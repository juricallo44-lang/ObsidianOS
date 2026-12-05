// WebImage — turns a downloaded JPEG or PNG into an RGB565 picture that fits
// inside maxW x maxH (never enlarged), on a low-priority background task so the
// UI keeps running while a large picture decodes.
//
// Baseline JPEGs are decoded with TJpgDec's built-in 1/2, 1/4, 1/8 scaling, so
// even a 12-megapixel photo needs well under 1 MB; progressive JPEGs go through
// oslogic::pjpegDecode, which also decodes at reduced size (at most 3 MB of
// working memory, else a smaller size is used); PNGs are decoded with lodepng and
// are limited to kMaxPngPixels. Both are then box-filtered to the final size.
// Transparent PNG pixels are blended over `background`.
//
// The job is shared by the task and the app: whichever side finishes with it
// last frees it, so the app can drop a job that is still decoding (leaving the
// page, closing the app) without waiting.
//
// Only plain C/C++ and FreeRTOS run on the task; no LVGL calls.
#pragma once
#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>

namespace WebImage {

constexpr uint32_t kMaxPngPixels = 1500 * 1000;

enum class State : uint8_t { Running, Done, Failed };
struct Job;

// Takes ownership of data (allocated with heap_caps_malloc). Returns nullptr
// when the job can't start; data has then been freed and *why says why.
Job *start(uint8_t *data, size_t len, int maxW, int maxH, lv_color_t background, const char **why);
State state(const Job *job);
// After Done: hands over the pixels (free them with heap_caps_free) and their size.
lv_color_t *takePixels(Job *job, int &w, int &h);
// After Failed: a short reason for the user.
const char *error(const Job *job);
// The app is finished with the job; a running decode stops at its next block.
void release(Job *job);

// nullptr for JPEG and PNG, which can be shown; otherwise the format's short
// name for messages ("GIF", "WebP", "SVG", "AVIF", ... or "unknown").
const char *unsupportedKind(const uint8_t *data, size_t len);

} // namespace WebImage
