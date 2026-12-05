// Progressive JPEG decoder (also reads baseline files) that decodes straight
// to 1/1, 1/2, 1/4 or 1/8 of the size. Pure logic.
//
// A progressive JPEG sends every coefficient of the picture several times over
// before any pixel can be drawn, so a normal decoder must keep all 64
// coefficients of every 8x8 block: about 6 MB for a 1200x1600 photo. This one
// keeps only the low-frequency coefficients a reduced picture needs (4 of 64
// for 1/4 size) plus one 64-bit "is nonzero" mask per block, which refinement
// scans need; the same photo at 1/4 size takes about 0.9 MB in all.
//
// Supported: Huffman-coded progressive (SOF2) and baseline/extended (SOF0/1)
// files, 8-bit samples, grayscale or three components (YCbCr, or RGB per the
// Adobe marker), any sampling factors 1..4, restart intervals, up to 48
// megapixels. Truncated progressive files still give the picture decoded so
// far.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

enum class PjpegStatus : uint8_t { Ok, NotJpeg, Unsupported, Damaged, NoMemory, Stopped };

struct PjpegInfo {
  int width;
  int height;
  int components;
  bool progressive;
};

// Reads the frame header. False when this is not a JPEG we can decode.
bool pjpegInfo(const uint8_t *data, size_t len, PjpegInfo &info);

struct PjpegOptions {
  int scale = 0;                       // 0 full size, 1 = 1/2, 2 = 1/4, 3 = 1/8
  size_t maxMemory = 0;                // working memory limit, the scale is raised to fit; 0 = none
  void *(*alloc)(size_t) = nullptr;    // nullptr: malloc
  void (*release)(void *) = nullptr;   // nullptr: free
  bool (*keepGoing)(void *) = nullptr; // polled while decoding; false stops it
  void *ctx = nullptr;
};

struct PjpegResult {
  PjpegStatus status;
  uint8_t *rgb; // width*height*3 bytes (RGB888, top row first), from opt.alloc; nullptr unless Ok
  int width;    // ceil(original / 2^scale)
  int height;
  int scale; // the scale used
};

PjpegResult pjpegDecode(const uint8_t *data, size_t len, const PjpegOptions &opt);

// Working memory pjpegDecode needs at a scale (frame header only).
size_t pjpegMemory(const uint8_t *data, size_t len, int scale);

} // namespace oslogic
