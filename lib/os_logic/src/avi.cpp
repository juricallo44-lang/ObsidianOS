#include "os_logic/avi.h"

#include <string.h>

namespace oslogic {
namespace {

struct Out {
  uint8_t *p;
  size_t n;
  void u32(uint32_t v) {
    p[n++] = (uint8_t)v;
    p[n++] = (uint8_t)(v >> 8);
    p[n++] = (uint8_t)(v >> 16);
    p[n++] = (uint8_t)(v >> 24);
  }
  void u16(uint16_t v) {
    p[n++] = (uint8_t)v;
    p[n++] = (uint8_t)(v >> 8);
  }
  void cc(const char *f) {
    memcpy(p + n, f, 4);
    n += 4;
  }
};

constexpr uint32_t kStrlSize = 4 + (8 + 56) + (8 + 40);   // 'strl' + strh + strf
constexpr uint32_t kHdrlSize = 4 + (8 + 56) + (8 + kStrlSize); // 'hdrl' + avih + LIST strl
constexpr uint32_t kAvifHasIndex = 0x10;
constexpr uint32_t kAviifKeyframe = 0x10;

} // namespace

uint32_t aviFrameBytes(uint32_t jpegLen) { return (uint32_t)kAviChunkHeader + jpegLen + (jpegLen & 1); }

uint64_t aviFileSize(uint32_t frames, uint32_t moviBytes) {
  return (uint64_t)kAviHeaderSize + moviBytes + 8 + (uint64_t)frames * kAviIndexEntry;
}

bool aviHeader(const AviInfo &in, uint8_t *out, size_t cap) {
  if (!out || cap < kAviHeaderSize) return false;
  memset(out, 0, kAviHeaderSize);
  Out o{out, 0};
  uint32_t bufSize = in.maxFrame ? in.maxFrame + (uint32_t)kAviChunkHeader : 0;
  uint32_t durUs = in.usPerFrame ? in.usPerFrame : 100000;
  uint64_t bytesPerSec = in.frames ? (uint64_t)in.moviBytes * 1000000u / ((uint64_t)durUs * in.frames) : 0;

  o.cc("RIFF");
  o.u32((uint32_t)(aviFileSize(in.frames, in.moviBytes) - 8));
  o.cc("AVI ");

  o.cc("LIST");
  o.u32(kHdrlSize);
  o.cc("hdrl");

  o.cc("avih"); // MainAVIHeader
  o.u32(56);
  o.u32(durUs);
  o.u32((uint32_t)bytesPerSec);
  o.u32(0);              // padding granularity
  o.u32(kAvifHasIndex);  // flags
  o.u32(in.frames);
  o.u32(0);              // initial frames
  o.u32(1);              // streams
  o.u32(bufSize);
  o.u32(in.width);
  o.u32(in.height);
  for (int i = 0; i < 4; ++i) o.u32(0);

  o.cc("LIST");
  o.u32(kStrlSize);
  o.cc("strl");

  o.cc("strh"); // AVIStreamHeader
  o.u32(56);
  o.cc("vids");
  o.cc("MJPG");
  o.u32(0); // flags
  o.u16(0); // priority
  o.u16(0); // language
  o.u32(0); // initial frames
  o.u32(durUs);   // scale: rate / scale = frames per second
  o.u32(1000000); // rate
  o.u32(0);       // start
  o.u32(in.frames);
  o.u32(bufSize);
  o.u32(0xFFFFFFFFu); // quality: default
  o.u32(0);           // sample size: varies
  o.u16(0);
  o.u16(0);
  o.u16(in.width);
  o.u16(in.height);

  o.cc("strf"); // BITMAPINFOHEADER
  o.u32(40);
  o.u32(40);
  o.u32(in.width);
  o.u32(in.height);
  o.u16(1);  // planes
  o.u16(24); // bits per pixel
  o.cc("MJPG");
  o.u32((uint32_t)in.width * in.height * 3);
  o.u32(0);
  o.u32(0);
  o.u32(0);
  o.u32(0);

  o.cc("LIST");
  o.u32(4 + in.moviBytes);
  o.cc("movi");
  return o.n == kAviHeaderSize;
}

void aviFrameHeader(uint32_t jpegLen, uint8_t out[kAviChunkHeader]) {
  Out o{out, 0};
  o.cc("00dc");
  o.u32(jpegLen);
}

void aviIndexHeader(uint32_t frames, uint8_t out[8]) {
  Out o{out, 0};
  o.cc("idx1");
  o.u32(frames * (uint32_t)kAviIndexEntry);
}

void aviIndexEntry(uint32_t moviOffset, uint32_t jpegLen, uint8_t out[kAviIndexEntry]) {
  Out o{out, 0};
  o.cc("00dc");
  o.u32(kAviifKeyframe);
  o.u32(moviOffset);
  o.u32(jpegLen);
}

} // namespace oslogic
