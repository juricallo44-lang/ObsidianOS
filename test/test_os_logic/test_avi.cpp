// MJPEG AVI writer tests (os_logic/avi.h): build a small file in memory the way
// CameraLink does and walk it with an independent RIFF reader.
#include <stdint.h>
#include <string.h>
#include <unity.h>

#include "os_logic/avi.h"

using namespace oslogic;

namespace {
uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
bool cc(const uint8_t *p, const char *f) { return memcmp(p, f, 4) == 0; }

uint8_t s_file[4096];

// Writes header, frames and index like CameraLink, then patches the header.
size_t buildAvi(const uint32_t *lens, int n, uint16_t w, uint16_t h, uint32_t usPerFrame) {
  AviInfo info = {w, h, 0, usPerFrame, 0, 0};
  TEST_ASSERT_TRUE(aviHeader(info, s_file, sizeof(s_file)));
  size_t pos = kAviHeaderSize;
  uint32_t offsets[8];
  for (int i = 0; i < n; ++i) {
    offsets[i] = 4 + info.moviBytes;
    aviFrameHeader(lens[i], s_file + pos);
    pos += kAviChunkHeader;
    for (uint32_t k = 0; k < lens[i]; ++k) s_file[pos + k] = (uint8_t)(0xA0 + i);
    pos += lens[i];
    if (lens[i] & 1) s_file[pos++] = 0;
    info.moviBytes += aviFrameBytes(lens[i]);
    if (lens[i] > info.maxFrame) info.maxFrame = lens[i];
    ++info.frames;
  }
  aviIndexHeader((uint32_t)n, s_file + pos);
  pos += 8;
  for (int i = 0; i < n; ++i) {
    aviIndexEntry(offsets[i], lens[i], s_file + pos);
    pos += kAviIndexEntry;
  }
  TEST_ASSERT_TRUE(aviHeader(info, s_file, sizeof(s_file)));
  TEST_ASSERT_EQUAL_UINT64(aviFileSize(info.frames, info.moviBytes), pos);
  return pos;
}
} // namespace

void test_avi_structure() {
  const uint32_t lens[3] = {101, 64, 7}; // odd lengths get a pad byte
  size_t size = buildAvi(lens, 3, 320, 240, 100000);
  const uint8_t *f = s_file;
  TEST_ASSERT_TRUE(cc(f, "RIFF"));
  TEST_ASSERT_EQUAL_UINT32(size - 8, rd32(f + 4));
  TEST_ASSERT_TRUE(cc(f + 8, "AVI "));

  // top-level chunks: LIST hdrl, LIST movi, idx1, and nothing else
  size_t p = 12;
  const uint8_t *hdrl = nullptr, *movi = nullptr, *idx = nullptr;
  uint32_t moviSize = 0, idxSize = 0;
  while (p + 8 <= size) {
    uint32_t len = rd32(f + p + 4);
    if (cc(f + p, "LIST") && cc(f + p + 8, "hdrl")) hdrl = f + p;
    else if (cc(f + p, "LIST") && cc(f + p + 8, "movi")) {
      movi = f + p + 8; // offsets in idx1 count from the 'movi' fourcc
      moviSize = len;
    } else if (cc(f + p, "idx1")) {
      idx = f + p + 8;
      idxSize = len;
    } else TEST_FAIL_MESSAGE("unexpected top-level chunk");
    p += 8 + len + (len & 1);
  }
  TEST_ASSERT_EQUAL(size, p);
  TEST_ASSERT_NOT_NULL(hdrl);
  TEST_ASSERT_NOT_NULL(movi);
  TEST_ASSERT_NOT_NULL(idx);

  // main header and stream header
  const uint8_t *avih = hdrl + 12;
  TEST_ASSERT_TRUE(cc(avih, "avih"));
  TEST_ASSERT_EQUAL_UINT32(56, rd32(avih + 4));
  TEST_ASSERT_EQUAL_UINT32(100000, rd32(avih + 8));  // us per frame
  TEST_ASSERT_EQUAL_UINT32(0x10, rd32(avih + 20));   // has index
  TEST_ASSERT_EQUAL_UINT32(3, rd32(avih + 24));      // frames
  TEST_ASSERT_EQUAL_UINT32(1, rd32(avih + 32));      // streams
  TEST_ASSERT_EQUAL_UINT32(101 + 8, rd32(avih + 36)); // suggested buffer
  TEST_ASSERT_EQUAL_UINT32(320, rd32(avih + 40));
  TEST_ASSERT_EQUAL_UINT32(240, rd32(avih + 44));
  const uint8_t *strl = avih + 64;
  TEST_ASSERT_TRUE(cc(strl, "LIST"));
  TEST_ASSERT_TRUE(cc(strl + 8, "strl"));
  const uint8_t *strh = strl + 12;
  TEST_ASSERT_TRUE(cc(strh, "strh"));
  TEST_ASSERT_TRUE(cc(strh + 8, "vids"));
  TEST_ASSERT_TRUE(cc(strh + 12, "MJPG"));
  TEST_ASSERT_EQUAL_UINT32(100000, rd32(strh + 28));  // scale
  TEST_ASSERT_EQUAL_UINT32(1000000, rd32(strh + 32)); // rate: 10 fps
  TEST_ASSERT_EQUAL_UINT32(3, rd32(strh + 40));       // length
  TEST_ASSERT_EQUAL_UINT16(320, rd16(strh + 60));
  TEST_ASSERT_EQUAL_UINT16(240, rd16(strh + 62));
  const uint8_t *strf = strh + 64;
  TEST_ASSERT_TRUE(cc(strf, "strf"));
  TEST_ASSERT_EQUAL_UINT32(40, rd32(strf + 4));
  TEST_ASSERT_EQUAL_UINT32(320, rd32(strf + 12));
  TEST_ASSERT_TRUE(cc(strf + 24, "MJPG"));
  TEST_ASSERT_EQUAL_UINT32(rd32(f + 16), 4 + 64 + 8 + rd32(strl + 4)); // hdrl size adds up

  // frames: walk the movi list, then check every index entry points at its frame
  size_t q = 4;
  int n = 0;
  while (q < moviSize) {
    TEST_ASSERT_TRUE(cc(movi + q, "00dc"));
    uint32_t len = rd32(movi + q + 4);
    TEST_ASSERT_EQUAL_UINT32(lens[n], len);
    TEST_ASSERT_EQUAL_UINT8(0xA0 + n, movi[q + 8]);
    TEST_ASSERT_EQUAL_UINT8(0xA0 + n, movi[q + 8 + len - 1]);
    q += 8 + len + (len & 1);
    ++n;
  }
  TEST_ASSERT_EQUAL(moviSize, q);
  TEST_ASSERT_EQUAL(3, n);
  TEST_ASSERT_EQUAL_UINT32(3 * 16, idxSize);
  for (int i = 0; i < 3; ++i) {
    const uint8_t *e = idx + 16 * i;
    TEST_ASSERT_TRUE(cc(e, "00dc"));
    TEST_ASSERT_EQUAL_UINT32(0x10, rd32(e + 4)); // keyframe
    uint32_t off = rd32(e + 8);
    TEST_ASSERT_TRUE(cc(movi + off, "00dc"));
    TEST_ASSERT_EQUAL_UINT32(lens[i], rd32(movi + off + 4));
    TEST_ASSERT_EQUAL_UINT32(lens[i], rd32(e + 12));
  }
}

void test_avi_sizes() {
  TEST_ASSERT_EQUAL_UINT32(8 + 10, aviFrameBytes(10));
  TEST_ASSERT_EQUAL_UINT32(8 + 11 + 1, aviFrameBytes(11));
  TEST_ASSERT_EQUAL_UINT64(kAviHeaderSize + 8, aviFileSize(0, 0)); // empty: header + empty index
  uint8_t small[16];
  AviInfo info = {160, 120, 0, 0, 0, 0};
  TEST_ASSERT_FALSE(aviHeader(info, small, sizeof(small)));
  uint8_t hdr[kAviHeaderSize];
  TEST_ASSERT_TRUE(aviHeader(info, hdr, sizeof(hdr))); // no frames yet: still a valid header
  TEST_ASSERT_EQUAL_UINT32(100000, rd32(hdr + 32));   // a default frame interval, never 0
}

void runAviTests() {
  RUN_TEST(test_avi_structure);
  RUN_TEST(test_avi_sizes);
}
