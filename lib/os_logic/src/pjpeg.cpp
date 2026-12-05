#include "os_logic/pjpeg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace oslogic {

namespace {

// zigzag index -> natural (row-major) index, padded for damaged run lengths
const uint8_t kZigzag[64 + 16] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                                  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                                  35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                                  58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
                                  63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63};

constexpr int kFastBits = 9;
constexpr uint64_t kMaxPixels = 48ull * 1000ull * 1000ull;

struct Huff {
  bool present;
  uint16_t fast[1 << kFastBits]; // (length << 8) | value; 0 = longer code
  int32_t maxcode[17];           // -1 when no code has this length
  int32_t mincode[17];
  int32_t valptr[17];
  uint8_t vals[256];
};

bool buildHuff(Huff &h, const uint8_t *counts, const uint8_t *vals, int nvals) {
  memset(&h, 0, sizeof(h));
  memcpy(h.vals, vals, (size_t)nvals);
  int32_t code = 0;
  int k = 0;
  for (int len = 1; len <= 16; ++len) {
    int n = counts[len - 1];
    h.valptr[len] = k;
    h.mincode[len] = code;
    h.maxcode[len] = n ? code + n - 1 : -1;
    if (n && len <= kFastBits) {
      int shift = kFastBits - len;
      for (int i = 0; i < n; ++i)
        for (int j = 0; j < (1 << shift); ++j)
          h.fast[((code + i) << shift) | j] = (uint16_t)(len << 8 | vals[k + i]);
    }
    code += n;
    k += n;
    if (code > (1 << len)) return false; // over-subscribed
    code <<= 1;
  }
  h.present = true;
  return true;
}

// Entropy-coded data reader: removes byte stuffing and stops at markers,
// feeding zero bits from there on (as decoders do for short scans).
struct Bits {
  const uint8_t *p;
  const uint8_t *end;
  uint32_t acc;
  int n;
  bool atMarker;

  void reset(const uint8_t *s, const uint8_t *e) {
    p = s;
    end = e;
    acc = 0;
    n = 0;
    atMarker = false;
  }
  void fill() {
    while (n <= 24) {
      uint32_t b = 0;
      if (!atMarker && p < end) {
        b = *p;
        if (b == 0xFF) {
          uint8_t nb = p + 1 < end ? p[1] : 0xD9;
          if (nb == 0x00) {
            p += 2;
          } else {
            atMarker = true; // leave p on the marker
            b = 0;
          }
        } else {
          ++p;
        }
      }
      acc |= b << (24 - n);
      n += 8;
    }
  }
  uint32_t get(int k) {
    if (k <= 0) return 0;
    fill();
    uint32_t v = acc >> (32 - k);
    acc <<= k;
    n -= k;
    return v;
  }
};

int extend(uint32_t v, int s) { return v < (1u << (s - 1)) ? (int)v - (1 << s) + 1 : (int)v; }

int decodeSym(Bits &b, const Huff &h) {
  b.fill();
  uint16_t f = h.fast[b.acc >> (32 - kFastBits)];
  if (f) {
    int len = f >> 8;
    b.acc <<= len;
    b.n -= len;
    return f & 0xFF;
  }
  for (int len = kFastBits + 1; len <= 16; ++len) {
    int32_t code = (int32_t)(b.acc >> (32 - len));
    if (code <= h.maxcode[len]) {
      b.acc <<= len;
      b.n -= len;
      int idx = h.valptr[len] + code - h.mincode[len];
      return (idx >= 0 && idx < 256) ? h.vals[idx] : -1;
    }
  }
  return -1;
}

struct Comp {
  int id;
  int h, v;   // sampling factors
  int tq;     // quantization table
  int bw, bh; // blocks per line / column, padded to whole MCUs
  int cw, ch; // blocks covered by the picture (non-interleaved scans)
  int dcTable, acTable;
  int dcPred;
  int16_t *coef;  // bw*bh blocks of K kept coefficients
  uint64_t *mask; // bw*bh: which zigzag coefficients are nonzero (progressive only)
  uint8_t *plane; // bw*N x bh*N samples
};

struct Dec {
  const uint8_t *data;
  size_t len;
  PjpegOptions opt;
  int W, H, ncomp;
  bool progressive;
  bool frame;
  bool allocated;
  Comp comp[3];
  int hmax, vmax, mcusX, mcusY;
  uint16_t q[4][64]; // natural order
  Huff dc[4];
  Huff ac[4];
  int restart;
  int adobe; // Adobe transform flag, -1 when absent
  int scale, N, K;
  int8_t slot[64]; // zigzag index -> kept slot, -1 when dropped
  int eobrun;
  int scans;
  Bits bits;
  // current scan
  int ns;
  Comp *sc[3];
  int ss, se, ah, al;
};

void *doAlloc(const Dec &d, size_t n) { return d.opt.alloc ? d.opt.alloc(n) : malloc(n); }
void doFree(const Dec &d, void *p) {
  if (!p) return;
  if (d.opt.release) d.opt.release(p);
  else free(p);
}
bool keepGoing(const Dec &d) { return !d.opt.keepGoing || d.opt.keepGoing(d.opt.ctx); }

int be16(const uint8_t *p) { return p[0] << 8 | p[1]; }

int outDim(int v, int scale) { return (v + (1 << scale) - 1) >> scale; }

// Frame geometry from the SOF segment (seg points after the length field).
bool parseFrame(Dec &d, const uint8_t *seg, int segLen, bool progressive) {
  if (segLen < 6 || seg[0] != 8) return false; // 8-bit samples only
  d.H = be16(seg + 1);
  d.W = be16(seg + 3);
  d.ncomp = seg[5];
  if (d.W <= 0 || d.H <= 0 || (d.ncomp != 1 && d.ncomp != 3) || segLen < 6 + 3 * d.ncomp) return false;
  // keeps every size computation far below 4 GB on a 32-bit chip
  if ((uint64_t)d.W * (uint64_t)d.H > kMaxPixels) return false;
  d.progressive = progressive;
  d.hmax = d.vmax = 1;
  for (int i = 0; i < d.ncomp; ++i) {
    Comp &c = d.comp[i];
    memset(&c, 0, sizeof(c));
    c.id = seg[6 + 3 * i];
    c.h = seg[7 + 3 * i] >> 4;
    c.v = seg[7 + 3 * i] & 15;
    c.tq = seg[8 + 3 * i];
    if (c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4 || c.tq > 3) return false;
    if (d.ncomp == 1) c.h = c.v = 1; // a single component is never interleaved
    if (c.h > d.hmax) d.hmax = c.h;
    if (c.v > d.vmax) d.vmax = c.v;
  }
  d.mcusX = (d.W + 8 * d.hmax - 1) / (8 * d.hmax);
  d.mcusY = (d.H + 8 * d.vmax - 1) / (8 * d.vmax);
  for (int i = 0; i < d.ncomp; ++i) {
    Comp &c = d.comp[i];
    c.bw = d.mcusX * c.h;
    c.bh = d.mcusY * c.v;
    int pw = (d.W * c.h + d.hmax - 1) / d.hmax;
    int ph = (d.H * c.v + d.vmax - 1) / d.vmax;
    c.cw = (pw + 7) / 8;
    c.ch = (ph + 7) / 8;
  }
  d.frame = true;
  return true;
}

size_t memoryAt(const Dec &d, int scale) {
  size_t n = 8 >> scale, k = n * n, coefs = 0, planes = 0;
  for (int i = 0; i < d.ncomp; ++i) {
    size_t blocks = (size_t)d.comp[i].bw * (size_t)d.comp[i].bh;
    coefs += blocks * (k * sizeof(int16_t) + (d.progressive ? sizeof(uint64_t) : 0));
    planes += blocks * k;
  }
  size_t out = (size_t)outDim(d.W, scale) * (size_t)outDim(d.H, scale) * 3;
  size_t a = coefs + planes, b = planes + out;
  return sizeof(Dec) + (a > b ? a : b);
}

bool allocCoefs(Dec &d) {
  for (int i = 0; i < d.ncomp; ++i) {
    Comp &c = d.comp[i];
    size_t blocks = (size_t)c.bw * (size_t)c.bh;
    c.coef = static_cast<int16_t *>(doAlloc(d, blocks * (size_t)d.K * sizeof(int16_t)));
    if (!c.coef) return false;
    memset(c.coef, 0, blocks * (size_t)d.K * sizeof(int16_t));
    if (d.progressive) {
      c.mask = static_cast<uint64_t *>(doAlloc(d, blocks * sizeof(uint64_t)));
      if (!c.mask) return false;
      memset(c.mask, 0, blocks * sizeof(uint64_t));
    }
  }
  d.allocated = true;
  return true;
}

void freeAll(Dec &d) {
  for (int i = 0; i < d.ncomp && i < 3; ++i) {
    doFree(d, d.comp[i].coef);
    doFree(d, d.comp[i].mask);
    doFree(d, d.comp[i].plane);
    d.comp[i].coef = nullptr;
    d.comp[i].mask = nullptr;
    d.comp[i].plane = nullptr;
  }
}

// ---------------------------------------------------------------- blocks
bool blockBaseline(Dec &d, Comp &c, int16_t *co) {
  int t = decodeSym(d.bits, d.dc[c.dcTable]);
  if (t < 0 || t > 11) return false;
  int diff = t ? extend(d.bits.get(t), t) : 0;
  c.dcPred += diff;
  co[0] = (int16_t)c.dcPred;
  const Huff &ac = d.ac[c.acTable];
  for (int k = 1; k < 64;) {
    int rs = decodeSym(d.bits, ac);
    if (rs < 0) return false;
    int r = rs >> 4, s = rs & 15;
    if (s == 0) {
      if (r != 15) break; // end of block
      k += 16;
      continue;
    }
    k += r;
    if (k > 63) return false;
    int val = extend(d.bits.get(s), s);
    if (d.slot[k] >= 0) co[d.slot[k]] = (int16_t)val;
    ++k;
  }
  return true;
}

bool blockDcFirst(Dec &d, Comp &c, int16_t *co) {
  int t = decodeSym(d.bits, d.dc[c.dcTable]);
  if (t < 0 || t > 11) return false;
  int diff = t ? extend(d.bits.get(t), t) : 0;
  c.dcPred += diff;
  co[0] = (int16_t)(c.dcPred * (1 << d.al));
  return true;
}

void blockDcRefine(Dec &d, int16_t *co) {
  if (d.bits.get(1)) co[0] = (int16_t)(co[0] | (1 << d.al));
}

bool blockAcFirst(Dec &d, Comp &c, int16_t *co, uint64_t &mask) {
  if (d.eobrun > 0) {
    --d.eobrun;
    return true;
  }
  const Huff &ac = d.ac[c.acTable];
  for (int k = d.ss; k <= d.se;) {
    int rs = decodeSym(d.bits, ac);
    if (rs < 0) return false;
    int r = rs >> 4, s = rs & 15;
    if (s == 0) {
      if (r < 15) {
        d.eobrun = (1 << r) - 1;
        if (r) d.eobrun += (int)d.bits.get(r);
        break;
      }
      k += 16;
      continue;
    }
    k += r;
    if (k > 63) return false;
    int val = extend(d.bits.get(s), s) * (1 << d.al);
    mask |= 1ull << k;
    if (d.slot[k] >= 0) co[d.slot[k]] = (int16_t)val;
    ++k;
  }
  return true;
}

// Successive-approximation AC refinement (ITU T.81 G.1.2.3, as libjpeg).
bool blockAcRefine(Dec &d, Comp &c, int16_t *co, uint64_t &mask) {
  const int p1 = 1 << d.al, m1 = -p1;
  const Huff &ac = d.ac[c.acTable];
  int k = d.ss;
  auto refine = [&](int kk) {
    if (d.bits.get(1) && d.slot[kk] >= 0) {
      int16_t &v = co[d.slot[kk]];
      if ((v & p1) == 0) v = (int16_t)(v >= 0 ? v + p1 : v + m1);
    }
  };
  if (d.eobrun == 0) {
    for (; k <= d.se; ++k) {
      int rs = decodeSym(d.bits, ac);
      if (rs < 0) return false;
      int r = rs >> 4, s = rs & 15;
      int val = 0;
      if (s) {
        if (s != 1) return false;
        val = d.bits.get(1) ? p1 : m1;
      } else if (r != 15) {
        d.eobrun = 1 << r;
        if (r) d.eobrun += (int)d.bits.get(r);
        break;
      }
      // pass r zero coefficients, refining the nonzero ones on the way
      while (k <= d.se) {
        if (mask >> k & 1) {
          refine(k);
        } else {
          if (r == 0) break;
          --r;
        }
        ++k;
      }
      if (val && k <= d.se) {
        mask |= 1ull << k;
        if (d.slot[k] >= 0) co[d.slot[k]] = (int16_t)val;
      }
    }
  }
  if (d.eobrun > 0) {
    for (; k <= d.se; ++k)
      if (mask >> k & 1) refine(k);
    --d.eobrun;
  }
  return true;
}

bool decodeBlock(Dec &d, Comp &c, int bx, int by) {
  size_t bi = (size_t)by * (size_t)c.bw + (size_t)bx;
  int16_t *co = c.coef + bi * (size_t)d.K;
  if (!d.progressive) return blockBaseline(d, c, co);
  if (d.ss == 0) {
    if (d.ah == 0) return blockDcFirst(d, c, co);
    blockDcRefine(d, co);
    return true;
  }
  return d.ah == 0 ? blockAcFirst(d, c, co, c.mask[bi]) : blockAcRefine(d, c, co, c.mask[bi]);
}

void restartReader(Dec &d) {
  const uint8_t *p = d.bits.p, *end = d.data + d.len;
  while (p + 1 < end && !(p[0] == 0xFF && p[1] >= 0xD0 && p[1] <= 0xD7)) ++p;
  if (p + 1 < end) p += 2;
  d.bits.reset(p, end);
  d.eobrun = 0;
  for (int i = 0; i < d.ncomp; ++i) d.comp[i].dcPred = 0;
}

// Decodes one scan; returns the offset of the next marker, or 0 on failure.
size_t decodeScan(Dec &d, size_t pos, PjpegStatus &status) {
  d.bits.reset(d.data + pos, d.data + d.len);
  d.eobrun = 0;
  for (int i = 0; i < d.ncomp; ++i) d.comp[i].dcPred = 0;
  int todo = d.restart;
  bool ok = true;
  if (d.ns == 1) {
    Comp &c = *d.sc[0];
    for (int by = 0; by < c.ch && ok; ++by) {
      if (!keepGoing(d)) {
        status = PjpegStatus::Stopped;
        return 0;
      }
      for (int bx = 0; bx < c.cw; ++bx) {
        if (d.restart) {
          if (todo == 0) {
            restartReader(d);
            todo = d.restart;
          }
          --todo;
        }
        if (!decodeBlock(d, c, bx, by)) {
          ok = false;
          break;
        }
      }
    }
  } else {
    for (int my = 0; my < d.mcusY && ok; ++my) {
      if (!keepGoing(d)) {
        status = PjpegStatus::Stopped;
        return 0;
      }
      for (int mx = 0; mx < d.mcusX && ok; ++mx) {
        if (d.restart) {
          if (todo == 0) {
            restartReader(d);
            todo = d.restart;
          }
          --todo;
        }
        for (int i = 0; i < d.ns && ok; ++i) {
          Comp &c = *d.sc[i];
          for (int v = 0; v < c.v && ok; ++v)
            for (int h = 0; h < c.h && ok; ++h) ok = decodeBlock(d, c, mx * c.h + h, my * c.v + v);
        }
      }
    }
  }
  if (!ok) {
    status = PjpegStatus::Damaged;
    return 0;
  }
  ++d.scans;
  // find the marker that ends the entropy-coded data
  const uint8_t *p = d.bits.p, *end = d.data + d.len;
  while (p + 1 < end && !(p[0] == 0xFF && p[1] != 0 && p[1] != 0xFF && !(p[1] >= 0xD0 && p[1] <= 0xD7))) ++p;
  return (size_t)(p - d.data);
}

bool parseScanHeader(Dec &d, const uint8_t *seg, int segLen) {
  if (segLen < 1) return false;
  d.ns = seg[0];
  if (d.ns < 1 || d.ns > d.ncomp || segLen < 1 + 2 * d.ns + 3) return false;
  for (int i = 0; i < d.ns; ++i) {
    int id = seg[1 + 2 * i], t = seg[2 + 2 * i];
    Comp *c = nullptr;
    for (int j = 0; j < d.ncomp; ++j)
      if (d.comp[j].id == id) c = &d.comp[j];
    if (!c) return false;
    c->dcTable = t >> 4;
    c->acTable = t & 15;
    if (c->dcTable > 3 || c->acTable > 3) return false;
    d.sc[i] = c;
  }
  const uint8_t *s = seg + 1 + 2 * d.ns;
  d.ss = s[0];
  d.se = s[1];
  d.ah = s[2] >> 4;
  d.al = s[2] & 15;
  if (d.progressive) {
    if (d.ss > d.se || d.se > 63 || d.al > 13 || d.ah > 13) return false;
    if (d.ss == 0 && d.se != 0) return false;
    if (d.ss > 0 && d.ns != 1) return false;
  } else {
    d.ss = 0;
    d.se = 63;
    d.ah = d.al = 0;
  }
  for (int i = 0; i < d.ns; ++i) {
    const Comp &c = *d.sc[i];
    bool needDc = !d.progressive || (d.ss == 0 && d.ah == 0);
    bool needAc = !d.progressive || d.ss > 0;
    if (needDc && !d.dc[c.dcTable].present) return false;
    if (needAc && !d.ac[c.acTable].present) return false;
  }
  return true;
}

// ---------------------------------------------------------------- output
void buildIdctTable(int n, float t[8][8]) {
  const float kPi = 3.14159265358979f;
  for (int x = 0; x < n; ++x)
    for (int u = 0; u < n; ++u)
      t[x][u] = (u == 0 ? 0.70710678f : 1.0f) * cosf((2 * x + 1) * u * kPi / (2.0f * n)) * 0.5f;
}

uint8_t clamp255(float v) {
  if (v <= 0.0f) return 0;
  if (v >= 255.0f) return 255;
  return (uint8_t)(v + 0.5f);
}

bool reconstruct(Dec &d, PjpegStatus &status) {
  const int n = d.N;
  float t[8][8];
  buildIdctTable(n, t);
  int nat[64]; // slot -> natural index for dequantization
  for (int r = 0; r < n; ++r)
    for (int c = 0; c < n; ++c) nat[r * n + c] = r * 8 + c;
  for (int ci = 0; ci < d.ncomp; ++ci) {
    Comp &c = d.comp[ci];
    int pw = c.bw * n;
    c.plane = static_cast<uint8_t *>(doAlloc(d, (size_t)pw * (size_t)c.bh * (size_t)n));
    if (!c.plane) {
      status = PjpegStatus::NoMemory;
      return false;
    }
    const uint16_t *q = d.q[c.tq];
    for (int by = 0; by < c.bh; ++by) {
      if (!keepGoing(d)) {
        status = PjpegStatus::Stopped;
        return false;
      }
      for (int bx = 0; bx < c.bw; ++bx) {
        const int16_t *co = c.coef + ((size_t)by * (size_t)c.bw + (size_t)bx) * (size_t)d.K;
        float f[64], tmp[64];
        for (int i = 0; i < d.K; ++i) f[i] = (float)co[i] * (float)q[nat[i]];
        // rows (vertical frequency r): tmp[r][x] = sum_u f[r][u] t[x][u]
        for (int r = 0; r < n; ++r)
          for (int x = 0; x < n; ++x) {
            float acc = 0;
            for (int u = 0; u < n; ++u) acc += f[r * n + u] * t[x][u];
            tmp[r * n + x] = acc;
          }
        uint8_t *dst = c.plane + (size_t)by * n * pw + (size_t)bx * n;
        for (int y = 0; y < n; ++y)
          for (int x = 0; x < n; ++x) {
            float acc = 128.0f;
            for (int r = 0; r < n; ++r) acc += tmp[r * n + x] * t[y][r];
            dst[(size_t)y * pw + x] = clamp255(acc);
          }
      }
    }
    doFree(d, c.coef);
    doFree(d, c.mask);
    c.coef = nullptr;
    c.mask = nullptr;
  }
  return true;
}

uint8_t clampInt(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

uint8_t *toRgb(Dec &d, int ow, int oh) {
  uint8_t *rgb = static_cast<uint8_t *>(doAlloc(d, (size_t)ow * (size_t)oh * 3));
  if (!rgb) return nullptr;
  bool isRgb = d.ncomp == 3 && (d.adobe == 0 || (d.comp[0].id == 'R' && d.comp[1].id == 'G' && d.comp[2].id == 'B'));
  int pw[3], ph[3];
  for (int i = 0; i < d.ncomp; ++i) {
    pw[i] = d.comp[i].bw * d.N;
    ph[i] = d.comp[i].bh * d.N;
  }
  uint8_t *o = rgb;
  for (int y = 0; y < oh; ++y) {
    int sy[3];
    for (int i = 0; i < d.ncomp; ++i) {
      sy[i] = y * d.comp[i].v / d.vmax;
      if (sy[i] >= ph[i]) sy[i] = ph[i] - 1;
    }
    for (int x = 0; x < ow; ++x) {
      int s[3];
      for (int i = 0; i < d.ncomp; ++i) {
        int sx = x * d.comp[i].h / d.hmax;
        if (sx >= pw[i]) sx = pw[i] - 1;
        s[i] = d.comp[i].plane[(size_t)sy[i] * pw[i] + sx];
      }
      if (d.ncomp == 1) {
        o[0] = o[1] = o[2] = (uint8_t)s[0];
      } else if (isRgb) {
        o[0] = (uint8_t)s[0];
        o[1] = (uint8_t)s[1];
        o[2] = (uint8_t)s[2];
      } else {
        int yy = s[0], cb = s[1] - 128, cr = s[2] - 128;
        o[0] = clampInt(yy + ((91881 * cr + 32768) >> 16));
        o[1] = clampInt(yy - ((22554 * cb + 46802 * cr - 32768) >> 16));
        o[2] = clampInt(yy + ((116130 * cb + 32768) >> 16));
      }
      o += 3;
    }
  }
  return rgb;
}

// Walks the marker segments. With headerOnly it stops after the frame header.
PjpegStatus run(Dec &d, bool headerOnly) {
  const uint8_t *data = d.data;
  size_t len = d.len, pos = 2;
  if (len < 4 || data[0] != 0xFF || data[1] != 0xD8) return PjpegStatus::NotJpeg;
  PjpegStatus status = PjpegStatus::Ok;
  while (pos + 4 <= len) {
    if (data[pos] != 0xFF) {
      ++pos; // garbage between segments
      continue;
    }
    uint8_t m = data[pos + 1];
    if (m == 0xFF || m == 0x00) {
      ++pos;
      continue;
    }
    pos += 2;
    if (m == 0xD9) break;                 // EOI
    if (m >= 0xD0 && m <= 0xD7) continue; // stray restart marker
    if (m == 0x01) continue;
    if (pos + 2 > len) break;
    int segLen = be16(data + pos);
    if (segLen < 2 || pos + (size_t)segLen > len) {
      if (m != 0xDA) return d.scans ? PjpegStatus::Ok : PjpegStatus::Damaged;
    }
    const uint8_t *seg = data + pos + 2;
    int body = segLen - 2;
    switch (m) {
    case 0xC0:
    case 0xC1:
    case 0xC2:
      if (d.frame) return PjpegStatus::Damaged;
      if (!parseFrame(d, seg, body, m == 0xC2)) return PjpegStatus::Unsupported;
      if (headerOnly) return PjpegStatus::Ok;
      break;
    case 0xC3:
    case 0xC5:
    case 0xC6:
    case 0xC7:
    case 0xC9:
    case 0xCA:
    case 0xCB:
    case 0xCD:
    case 0xCE:
    case 0xCF:
      return PjpegStatus::Unsupported; // lossless, hierarchical or arithmetic coding
    case 0xC4: {
      int p = 0;
      while (p + 17 <= body) {
        int tc = seg[p] >> 4, th = seg[p] & 15;
        const uint8_t *counts = seg + p + 1;
        int total = 0;
        for (int i = 0; i < 16; ++i) total += counts[i];
        if (tc > 1 || th > 3 || total > 256 || p + 17 + total > body) return PjpegStatus::Damaged;
        Huff &h = tc ? d.ac[th] : d.dc[th];
        if (!buildHuff(h, counts, seg + p + 17, total)) return PjpegStatus::Damaged;
        p += 17 + total;
      }
      break;
    }
    case 0xDB: {
      int p = 0;
      while (p < body) {
        int pq = seg[p] >> 4, tq = seg[p] & 15;
        int need = pq ? 128 : 64;
        if (tq > 3 || pq > 1 || p + 1 + need > body) return PjpegStatus::Damaged;
        for (int i = 0; i < 64; ++i)
          d.q[tq][kZigzag[i]] = pq ? (uint16_t)be16(seg + p + 1 + 2 * i) : seg[p + 1 + i];
        p += 1 + need;
      }
      break;
    }
    case 0xDD:
      if (body >= 2) d.restart = be16(seg);
      break;
    case 0xEE:
      if (body >= 12 && !memcmp(seg, "Adobe", 5)) d.adobe = seg[11];
      break;
    case 0xDA: {
      if (!d.frame) return PjpegStatus::Damaged;
      if (segLen < 2 || pos + (size_t)segLen > len) return d.scans ? PjpegStatus::Ok : PjpegStatus::Damaged;
      if (!d.allocated && !allocCoefs(d)) return PjpegStatus::NoMemory;
      if (!parseScanHeader(d, seg, body)) return d.scans ? PjpegStatus::Ok : PjpegStatus::Damaged;
      size_t next = decodeScan(d, pos + (size_t)segLen, status);
      if (!next) {
        if (status == PjpegStatus::Stopped) return status;
        // a damaged later scan still leaves a usable progressive picture
        return d.progressive && d.scans ? PjpegStatus::Ok : PjpegStatus::Damaged;
      }
      pos = next;
      continue;
    }
    default:
      break; // APPn, COM, DNL and the rest are skipped
    }
    pos += (size_t)segLen;
  }
  if (headerOnly) return PjpegStatus::Damaged; // no frame header
  return d.scans ? PjpegStatus::Ok : PjpegStatus::Damaged;
}

void initDec(Dec &d, const uint8_t *data, size_t len, const PjpegOptions &opt) {
  memset(static_cast<void *>(&d), 0, sizeof(Dec)); // plain data apart from the options, copied in below
  d.data = data;
  d.len = len;
  d.opt = opt;
  d.adobe = -1;
}

void setScale(Dec &d, int scale) {
  d.scale = scale;
  d.N = 8 >> scale;
  d.K = d.N * d.N;
  for (int k = 0; k < 64; ++k) {
    int nat = kZigzag[k], r = nat / 8, c = nat % 8;
    d.slot[k] = (int8_t)(r < d.N && c < d.N ? r * d.N + c : -1);
  }
}

} // namespace

bool pjpegInfo(const uint8_t *data, size_t len, PjpegInfo &info) {
  PjpegOptions opt;
  Dec *d = static_cast<Dec *>(malloc(sizeof(Dec)));
  if (!d) return false;
  initDec(*d, data, len, opt);
  bool ok = run(*d, true) == PjpegStatus::Ok && d->frame;
  if (ok) {
    info.width = d->W;
    info.height = d->H;
    info.components = d->ncomp;
    info.progressive = d->progressive;
  }
  free(d);
  return ok;
}

size_t pjpegMemory(const uint8_t *data, size_t len, int scale) {
  PjpegOptions opt;
  Dec *d = static_cast<Dec *>(malloc(sizeof(Dec)));
  if (!d) return 0;
  initDec(*d, data, len, opt);
  size_t n = 0;
  if (run(*d, true) == PjpegStatus::Ok && d->frame) n = memoryAt(*d, scale < 0 ? 0 : scale > 3 ? 3 : scale);
  free(d);
  return n;
}

PjpegResult pjpegDecode(const uint8_t *data, size_t len, const PjpegOptions &opt) {
  PjpegResult res{PjpegStatus::NoMemory, nullptr, 0, 0, 0};
  Dec *d = static_cast<Dec *>(opt.alloc ? opt.alloc(sizeof(Dec)) : malloc(sizeof(Dec)));
  if (!d) return res;
  initDec(*d, data, len, opt);
  // header first, to settle the scale before anything big is allocated
  PjpegStatus st = run(*d, true);
  if (st == PjpegStatus::Ok && d->frame) {
    int scale = opt.scale < 0 ? 0 : opt.scale > 3 ? 3 : opt.scale;
    while (opt.maxMemory && scale < 3 && memoryAt(*d, scale) > opt.maxMemory) ++scale;
    if (opt.maxMemory && memoryAt(*d, scale) > opt.maxMemory) {
      st = PjpegStatus::NoMemory;
    } else {
      initDec(*d, data, len, opt);
      setScale(*d, scale);
      st = run(*d, false);
      if (st == PjpegStatus::Ok && reconstruct(*d, st)) {
        int ow = outDim(d->W, scale), oh = outDim(d->H, scale);
        res.rgb = toRgb(*d, ow, oh);
        if (res.rgb) {
          res.width = ow;
          res.height = oh;
          res.scale = scale;
        } else {
          st = PjpegStatus::NoMemory;
        }
      }
    }
  }
  res.status = res.rgb ? PjpegStatus::Ok : (st == PjpegStatus::Ok ? PjpegStatus::Damaged : st);
  freeAll(*d);
  doFree(*d, d);
  return res;
}

} // namespace oslogic
