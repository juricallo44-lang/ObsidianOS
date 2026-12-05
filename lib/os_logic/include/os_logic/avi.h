// MJPEG in AVI (RIFF, AVI 1.0) — the container ESP32 camera recorders use and
// every desktop and phone player opens. Pure logic: these build the bytes, the
// caller writes them. File layout:
//
//   [header, kAviHeaderSize bytes]  RIFF 'AVI ' / LIST 'hdrl' (avih, strl) / LIST 'movi'
//   [frames]                        '00dc' <len> <JPEG> [pad byte to even length] ...
//   [index]                         'idx1' <16 * frames> then one entry per frame
//
// Write the header with frames = 0 first, then the frames, then the index, and
// finally write the header again at offset 0 with the real counts.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

constexpr size_t kAviHeaderSize = 224;
constexpr size_t kAviChunkHeader = 8;  // '00dc' + length
constexpr size_t kAviIndexEntry = 16;  // '00dc', flags, offset, length
// AVI 1.0 keeps sizes in 32 bits and many players stop at 1 GB
constexpr uint32_t kAviMaxMovi = 1000u * 1000u * 1000u;

struct AviInfo {
  uint16_t width, height;
  uint32_t frames;
  uint32_t usPerFrame; // average frame interval
  uint32_t moviBytes;  // bytes after the 'movi' list header: all frame chunks with padding
  uint32_t maxFrame;   // largest JPEG, bytes
};

// The fixed header (kAviHeaderSize bytes). False if cap is too small.
bool aviHeader(const AviInfo &info, uint8_t *out, size_t cap);
// Bytes a frame of jpegLen takes in the file: chunk header + data + pad.
uint32_t aviFrameBytes(uint32_t jpegLen);
// The chunk header in front of a frame's JPEG data.
void aviFrameHeader(uint32_t jpegLen, uint8_t out[kAviChunkHeader]);
// The index header ('idx1' + size) for this many frames.
void aviIndexHeader(uint32_t frames, uint8_t out[8]);
// One index entry. moviOffset is where the frame's chunk header starts,
// counted from the 'movi' fourcc (the first frame is at 4).
void aviIndexEntry(uint32_t moviOffset, uint32_t jpegLen, uint8_t out[kAviIndexEntry]);
// Size of the whole file for these counts (header + frames + index).
uint64_t aviFileSize(uint32_t frames, uint32_t moviBytes);

} // namespace oslogic
