#include "os_logic/qr.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace oslogic {
namespace {

constexpr int kMaxVersion = 10;
constexpr int kMaxSize = 17 + 4 * kMaxVersion; // 57
constexpr int kMaxCands = 32;
constexpr int kMaxRaw = 400;                    // raw codewords of version 10: 346

// Tables for versions 1..10 (index 0 unused), rows L, M, Q, H.
const int8_t kEccPerBlock[4][kMaxVersion + 1] = {
    {-1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18},
    {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26},
    {-1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24},
    {-1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28},
};
const int8_t kNumBlocks[4][kMaxVersion + 1] = {
    {-1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4},
    {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5},
    {-1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8},
    {-1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8},
};
const char kEcName[4] = {'L', 'M', 'Q', 'H'};

// ------------------------------------------------------------ GF(256), polynomial 0x11D
struct Gf {
  uint8_t exp[512];
  uint8_t log[256];
  constexpr Gf() : exp(), log() {
    int x = 1;
    for (int i = 0; i < 255; ++i) {
      exp[i] = (uint8_t)x;
      log[x] = (uint8_t)i;
      x <<= 1;
      if (x & 0x100) x ^= 0x11D;
    }
    for (int i = 255; i < 512; ++i) exp[i] = exp[i - 255];
  }
};
constexpr Gf kGf;

inline uint8_t gmul(uint8_t a, uint8_t b) { return (a && b) ? kGf.exp[kGf.log[a] + kGf.log[b]] : 0; }
inline uint8_t gdiv(uint8_t a, uint8_t b) { return a ? kGf.exp[(kGf.log[a] + 255 - kGf.log[b]) % 255] : 0; }
inline uint8_t gpow(int e) { return kGf.exp[((e % 255) + 255) % 255]; }

// Corrects up to ecc/2 byte errors in place; returns the number fixed, or -1.
int rsCorrect(uint8_t *cw, int n, int ecc) {
  uint8_t S[64];
  bool any = false;
  for (int j = 0; j < ecc; ++j) {
    uint8_t s = 0, a = gpow(j);
    for (int i = 0; i < n; ++i) s = (uint8_t)(gmul(s, a) ^ cw[i]);
    S[j] = s;
    any |= s != 0;
  }
  if (!any) return 0;
  uint8_t C[65] = {1}, B[65] = {1}, T[65];
  int L = 0, m = 1;
  uint8_t b = 1;
  for (int k = 0; k < ecc; ++k) {
    uint8_t d = S[k];
    for (int i = 1; i <= L; ++i) d ^= gmul(C[i], S[k - i]);
    if (d == 0) {
      ++m;
      continue;
    }
    uint8_t coef = gdiv(d, b);
    if (2 * L <= k) {
      memcpy(T, C, sizeof(C));
      for (int i = 0; i + m <= ecc; ++i) C[i + m] ^= gmul(coef, B[i]);
      L = k + 1 - L;
      memcpy(B, T, sizeof(B));
      b = d;
      m = 1;
    } else {
      for (int i = 0; i + m <= ecc; ++i) C[i + m] ^= gmul(coef, B[i]);
      ++m;
    }
  }
  if (L == 0 || 2 * L > ecc) return -1;
  // Omega = S * Lambda mod x^ecc
  uint8_t Om[64] = {0};
  for (int i = 0; i < ecc; ++i)
    for (int j = 0; j <= L && j <= i; ++j) Om[i] ^= gmul(S[i - j], C[j]);
  int found = 0;
  for (int pos = 0; pos < n; ++pos) {
    int power = n - 1 - pos; // degree of this codeword
    uint8_t xinv = gpow(-power);
    uint8_t v = 0, xp = 1;
    for (int i = 0; i <= L; ++i) {
      v ^= gmul(C[i], xp);
      xp = gmul(xp, xinv);
    }
    if (v) continue;
    uint8_t om = 0, der = 0;
    xp = 1;
    for (int i = 0; i < ecc; ++i) {
      om ^= gmul(Om[i], xp);
      xp = gmul(xp, xinv);
    }
    xp = 1; // Lambda'(x) = sum of odd terms C[i] x^(i-1)
    for (int i = 1; i <= L; i += 2) {
      der ^= gmul(C[i], xp);
      xp = gmul(xp, gmul(xinv, xinv));
    }
    if (!der) return -1;
    cw[pos] ^= gmul(gpow(power), gdiv(om, der));
    ++found;
  }
  if (found != L) return -1;
  for (int j = 0; j < ecc; ++j) { // must be a codeword now
    uint8_t s = 0, a = gpow(j);
    for (int i = 0; i < n; ++i) s = (uint8_t)(gmul(s, a) ^ cw[i]);
    if (s) return -1;
  }
  return found;
}

// ------------------------------------------------------------ geometry
struct Pt {
  double x, y;
};
inline Pt operator+(Pt a, Pt b) { return {a.x + b.x, a.y + b.y}; }
inline Pt operator-(Pt a, Pt b) { return {a.x - b.x, a.y - b.y}; }
inline Pt operator*(Pt a, double k) { return {a.x * k, a.y * k}; }
inline double dist(Pt a, Pt b) { return sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }

struct Cand {
  double x, y, ms;
  int count;
};

struct Img {
  const uint8_t *bin; // 1 = dark
  int w, h;
  bool dark(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h && bin[y * w + x]; }
};

bool ratioOk(const int c[5]) {
  int total = c[0] + c[1] + c[2] + c[3] + c[4];
  if (total < 7) return false;
  double m = total / 7.0, v = m * 0.5 + 0.5;
  return fabs(m - c[0]) < v && fabs(m - c[1]) < v && fabs(3 * m - c[2]) < 3 * v && fabs(m - c[3]) < v &&
         fabs(m - c[4]) < v;
}

// Runs along a line through (cx, cy) in direction (dx, dy); returns the center
// offset along the line, or NAN, and the run total.
double crossCheck(const Img &im, int cx, int cy, int dx, int dy, int maxRun, int &total) {
  int c[5] = {0};
  int x = cx, y = cy;
  while (im.dark(x, y)) { // center, backwards
    ++c[2];
    x -= dx;
    y -= dy;
  }
  if (!c[2]) return NAN;
  while (x >= 0 && y >= 0 && x < im.w && y < im.h && !im.dark(x, y) && c[1] <= maxRun) {
    ++c[1];
    x -= dx;
    y -= dy;
  }
  if (!c[1] || c[1] > maxRun) return NAN;
  while (im.dark(x, y) && c[0] <= maxRun) {
    ++c[0];
    x -= dx;
    y -= dy;
  }
  if (!c[0] || c[0] > maxRun) return NAN;
  x = cx + dx;
  y = cy + dy;
  while (im.dark(x, y)) { // center, forwards
    ++c[2];
    x += dx;
    y += dy;
  }
  int fwdCenterEnd = dx ? x - cx : y - cy; // offset of the first light pixel after the center
  while (x >= 0 && y >= 0 && x < im.w && y < im.h && !im.dark(x, y) && c[3] <= maxRun) {
    ++c[3];
    x += dx;
    y += dy;
  }
  if (!c[3] || c[3] > maxRun) return NAN;
  while (im.dark(x, y) && c[4] <= maxRun) {
    ++c[4];
    x += dx;
    y += dy;
  }
  if (!c[4] || c[4] > maxRun) return NAN;
  if (!ratioOk(c)) return NAN;
  total = c[0] + c[1] + c[2] + c[3] + c[4];
  return fwdCenterEnd - c[2] / 2.0;
}

void addCand(Cand *cs, int &n, double x, double y, double ms) {
  for (int i = 0; i < n; ++i) {
    Cand &c = cs[i];
    if (fabs(c.x - x) <= c.ms * 1.5 && fabs(c.y - y) <= c.ms * 1.5 && fabs(c.ms - ms) <= c.ms * 0.6 + 1) {
      c.x = (c.x * c.count + x) / (c.count + 1);
      c.y = (c.y * c.count + y) / (c.count + 1);
      c.ms = (c.ms * c.count + ms) / (c.count + 1);
      ++c.count;
      return;
    }
  }
  if (n < kMaxCands) cs[n++] = Cand{x, y, ms, 1};
}

void findFinders(const Img &im, Cand *cs, int &n) {
  n = 0;
  for (int y = 0; y < im.h; ++y) {
    int c[5] = {0}, st = 0;
    for (int x = 0; x <= im.w; ++x) {
      bool d = x < im.w && im.bin[y * im.w + x];
      if (d) {
        if (st & 1) ++st;
        ++c[st];
        continue;
      }
      if (st & 1) {
        ++c[st];
        continue;
      }
      if (st == 0) {
        if (c[0]) {
          st = 1;
          c[1] = 1;
        }
        continue;
      }
      if (st < 4) {
        ++st;
        ++c[st];
        continue;
      }
      // st == 4 and a light pixel: five runs are complete
      if (ratioOk(c)) {
        int totalH = c[0] + c[1] + c[2] + c[3] + c[4];
        double cx = x - c[4] - c[3] - c[2] / 2.0;
        int tv = 0;
        double oy = crossCheck(im, (int)cx, y, 0, 1, c[2] + 2, tv);
        if (!isnan(oy) && 5 * abs(tv - totalH) < 2 * totalH) {
          double cy = y + oy;
          int th = 0;
          double ox = crossCheck(im, (int)cx, (int)cy, 1, 0, c[2] + 2, th);
          if (!isnan(ox) && 5 * abs(th - totalH) < 2 * totalH) {
            double fx = (int)cx + ox;
            addCand(cs, n, fx, cy, (th + tv) / 14.0);
          }
        }
      }
      c[0] = c[2];
      c[1] = c[3];
      c[2] = c[4];
      c[3] = 1;
      c[4] = 0;
      st = 3;
    }
  }
}

// ------------------------------------------------------------ perspective transform
struct Homo {
  double a, b, c, d, e, f, g, h;
  Pt map(double x, double y) const {
    double z = g * x + h * y + 1;
    return {(a * x + b * y + c) / z, (d * x + e * y + f) / z};
  }
};

bool solveHomo(const Pt src[4], const Pt dst[4], Homo &H) {
  double M[8][9];
  for (int i = 0; i < 4; ++i) {
    double x = src[i].x, y = src[i].y, u = dst[i].x, v = dst[i].y;
    double r0[9] = {x, y, 1, 0, 0, 0, -x * u, -y * u, u};
    double r1[9] = {0, 0, 0, x, y, 1, -x * v, -y * v, v};
    memcpy(M[2 * i], r0, sizeof(r0));
    memcpy(M[2 * i + 1], r1, sizeof(r1));
  }
  for (int col = 0; col < 8; ++col) {
    int piv = col;
    for (int r = col + 1; r < 8; ++r)
      if (fabs(M[r][col]) > fabs(M[piv][col])) piv = r;
    if (fabs(M[piv][col]) < 1e-12) return false;
    if (piv != col)
      for (int k = 0; k < 9; ++k) {
        double t = M[col][k];
        M[col][k] = M[piv][k];
        M[piv][k] = t;
      }
    for (int r = 0; r < 8; ++r) {
      if (r == col) continue;
      double f = M[r][col] / M[col][col];
      for (int k = col; k < 9; ++k) M[r][k] -= f * M[col][k];
    }
  }
  double s[8];
  for (int i = 0; i < 8; ++i) s[i] = M[i][8] / M[i][i];
  H = Homo{s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]};
  return true;
}

// ------------------------------------------------------------ code layout
int numRawModules(int ver) {
  int r = (16 * ver + 128) * ver + 64;
  if (ver >= 2) {
    int na = ver / 7 + 2;
    r -= (25 * na - 10) * na - 55;
    if (ver >= 7) r -= 36;
  }
  return r;
}

int alignPositions(int ver, int out[7]) {
  if (ver == 1) return 0;
  int na = ver / 7 + 2;
  int step = (ver * 4 + na * 2 + 1) / (na * 2 - 2) * 2;
  for (int i = na - 1, pos = ver * 4 + 10; i >= 1; --i, pos -= step) out[i] = pos;
  out[0] = 6;
  return na;
}

void markFunction(uint8_t *fn, int size, int ver) {
  memset(fn, 0, (size_t)size * size);
  auto fill = [&](int l, int t, int w, int h) {
    for (int y = t; y < t + h; ++y)
      for (int x = l; x < l + w; ++x) fn[y * size + x] = 1;
  };
  fill(6, 0, 1, size);
  fill(0, 6, size, 1);
  fill(0, 0, 9, 9);
  fill(size - 8, 0, 8, 9);
  fill(0, size - 8, 9, 8);
  int ap[7];
  int na = alignPositions(ver, ap);
  for (int i = 0; i < na; ++i)
    for (int j = 0; j < na; ++j)
      if (!((i == 0 && j == 0) || (i == 0 && j == na - 1) || (i == na - 1 && j == 0))) fill(ap[i] - 2, ap[j] - 2, 5, 5);
  if (ver >= 7) {
    fill(size - 11, 0, 3, 6);
    fill(0, size - 11, 6, 3);
  }
}

int popcount32(uint32_t v) {
  int n = 0;
  for (; v; v &= v - 1) ++n;
  return n;
}

uint32_t formatCode(int f) {
  int rem = f;
  for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
  return (uint32_t)((f << 10 | rem) ^ 0x5412) & 0x7FFF;
}

uint32_t versionCode(int v) {
  int rem = v;
  for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
  return (uint32_t)(v << 12 | rem);
}

bool maskBit(int mask, int x, int y) {
  switch (mask) {
  case 0: return (x + y) % 2 == 0;
  case 1: return y % 2 == 0;
  case 2: return x % 3 == 0;
  case 3: return (x + y) % 3 == 0;
  case 4: return (x / 3 + y / 2) % 2 == 0;
  case 5: return x * y % 2 + x * y % 3 == 0;
  case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
  default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
  }
}

// ------------------------------------------------------------ bit stream
struct Bits {
  const uint8_t *d;
  int nbits;
  int pos;
  int left() const { return nbits - pos; }
  uint32_t get(int k) {
    uint32_t v = 0;
    for (int i = 0; i < k; ++i, ++pos) v = v << 1 | ((d[pos >> 3] >> (7 - (pos & 7))) & 1);
    return v;
  }
};

bool parseData(const uint8_t *data, int len, int ver, QrResult &out) {
  static const char kAlnum[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
  Bits b{data, len * 8, 0};
  size_t o = 0;
  auto put = [&](char ch) {
    if (o < kQrMaxText) out.text[o++] = ch;
  };
  bool big = ver >= 10;
  while (b.left() >= 4) {
    uint32_t mode = b.get(4);
    if (mode == 0) break;
    if (mode == 7) { // ECI designator: 1, 2 or 3 bytes
      if (b.left() < 8) return false;
      uint32_t first = b.get(8);
      if ((first & 0xC0) == 0x80) {
        if (b.left() < 8) return false;
        b.get(8);
      } else if ((first & 0xE0) == 0xC0) {
        if (b.left() < 16) return false;
        b.get(16);
      }
      continue;
    }
    int cbits = mode == 1 ? (big ? 12 : 10) : mode == 2 ? (big ? 11 : 9) : mode == 4 ? (big ? 16 : 8)
                : mode == 8 ? (big ? 10 : 8) : 0;
    if (!cbits || b.left() < cbits) return false;
    uint32_t count = b.get(cbits);
    if (mode == 1) {
      while (count >= 3) {
        if (b.left() < 10) return false;
        uint32_t v = b.get(10);
        if (v > 999) return false;
        put((char)('0' + v / 100));
        put((char)('0' + v / 10 % 10));
        put((char)('0' + v % 10));
        count -= 3;
      }
      if (count == 2) {
        if (b.left() < 7) return false;
        uint32_t v = b.get(7);
        if (v > 99) return false;
        put((char)('0' + v / 10));
        put((char)('0' + v % 10));
      } else if (count == 1) {
        if (b.left() < 4) return false;
        uint32_t v = b.get(4);
        if (v > 9) return false;
        put((char)('0' + v));
      }
    } else if (mode == 2) {
      while (count >= 2) {
        if (b.left() < 11) return false;
        uint32_t v = b.get(11);
        if (v >= 45 * 45) return false;
        put(kAlnum[v / 45]);
        put(kAlnum[v % 45]);
        count -= 2;
      }
      if (count) {
        if (b.left() < 6) return false;
        uint32_t v = b.get(6);
        if (v >= 45) return false;
        put(kAlnum[v]);
      }
    } else if (mode == 4) {
      if (b.left() < (int)count * 8) return false;
      for (uint32_t i = 0; i < count; ++i) put((char)b.get(8));
    } else { // Kanji: not in the fonts
      if (b.left() < (int)count * 13) return false;
      for (uint32_t i = 0; i < count; ++i) {
        b.get(13);
        put('?');
      }
    }
  }
  out.text[o] = 0;
  out.len = o;
  return true;
}

// ------------------------------------------------------------ one decode attempt
struct Attempt {
  const Img *im;
  Pt tl, tr, bl;
  double msTl, msTr, msBl; // module size measured at each finder
  uint8_t *grid; // kMaxSize^2
  uint8_t *fn;   // kMaxSize^2
};

// Finds the bottom-right alignment pattern near its predicted place by
// matching its 5x5-module template. Under perspective the pattern looks larger
// or smaller than at the top-left finder, so the template is also tried at the
// scale the finders suggest for that corner.
bool findAlign(const Img &im, Pt pred, Pt ex, Pt ey, double cornerScale, Pt &out) {
  double mod = (sqrt(ex.x * ex.x + ex.y * ex.y) + sqrt(ey.x * ey.x + ey.y * ey.y)) / 2;
  int r = (int)(mod * cornerScale * 6) + 2;
  const double scales[3] = {1.0, cornerScale, (1.0 + cornerScale) / 2};
  int nScales = fabs(cornerScale - 1.0) < 0.06 ? 1 : 3;
  int best = -1;
  double sx = 0, sy = 0, bestDist = 1e18;
  for (int si = 0; si < nScales; ++si) {
    Pt sxv = ex * scales[si], syv = ey * scales[si];
    for (int cy = (int)pred.y - r; cy <= (int)pred.y + r; ++cy)
      for (int cx = (int)pred.x - r; cx <= (int)pred.x + r; ++cx) {
        int score = 0;
        for (int j = -2; j <= 2; ++j)
          for (int i = -2; i <= 2; ++i) {
            bool want = !((i >= -1 && i <= 1 && j >= -1 && j <= 1) && !(i == 0 && j == 0));
            int px = (int)lround(cx + i * sxv.x + j * syv.x), py = (int)lround(cy + i * sxv.y + j * syv.y);
            if (im.dark(px, py) == want) ++score;
          }
        double d = (cx - pred.x) * (cx - pred.x) + (cy - pred.y) * (cy - pred.y);
        if (score > best || (score == best && d < bestDist)) {
          best = score;
          bestDist = d;
          sx = cx;
          sy = cy;
        }
      }
  }
  if (best < 23) return false;
  // center of the matching spot: average the positions that score as well around the best one
  double ax = 0, ay = 0;
  int na = 0;
  Pt sxv = ex * cornerScale, syv = ey * cornerScale;
  int rr = (int)(mod * cornerScale / 2) + 1;
  for (int cy = (int)sy - rr; cy <= (int)sy + rr; ++cy)
    for (int cx = (int)sx - rr; cx <= (int)sx + rr; ++cx) {
      int score = 0;
      for (int j = -2; j <= 2; ++j)
        for (int i = -2; i <= 2; ++i) {
          bool want = !((i >= -1 && i <= 1 && j >= -1 && j <= 1) && !(i == 0 && j == 0));
          int px = (int)lround(cx + i * sxv.x + j * syv.x), py = (int)lround(cy + i * sxv.y + j * syv.y);
          if (im.dark(px, py) == want) ++score;
        }
      if (score >= best - 1) {
        ax += cx;
        ay += cy;
        ++na;
      }
    }
  out = na ? Pt{ax / na, ay / na} : Pt{sx, sy};
  return true;
}

// Returns 1 on success, 0 on failure, or -(version) when the version bits name another version.
int tryVersion(Attempt &at, int ver, QrResult &res) {
  const Img &im = *at.im;
  int size = 17 + 4 * ver;
  Pt ex = (at.tr - at.tl) * (1.0 / (size - 7)), ey = (at.bl - at.tl) * (1.0 / (size - 7));
  Pt src[4] = {{3.5, 3.5}, {size - 3.5, 3.5}, {3.5, size - 3.5}, {0, 0}};
  Pt dst[4] = {at.tl, at.tr, at.bl, {0, 0}};
  Pt ap;
  // a projective map scales the bottom-right corner by about (TR scale) x (BL scale)
  double corner = at.msTr * at.msBl / (at.msTl * at.msTl);
  if (corner < 0.6) corner = 0.6;
  if (corner > 1.7) corner = 1.7;
  Pt pred = at.tl + ex * (size - 10) + ey * (size - 10);
  // the far corner moves outwards when it is closer to the camera: shift the guess by the extra scale
  pred = pred + (pred - at.tl) * ((corner - 1) * 0.5);
  if (ver >= 2 && findAlign(im, pred, ex, ey, corner, ap)) {
    src[3] = {size - 6.5, size - 6.5};
    dst[3] = ap;
  } else {
    src[3] = {size - 3.5, size - 3.5};
    dst[3] = at.tr + at.bl - at.tl;
  }
  Homo H;
  if (!solveHomo(src, dst, H)) return 0;
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
      Pt p = H.map(x + 0.5, y + 0.5);
      at.grid[y * size + x] = im.dark((int)floor(p.x), (int)floor(p.y)) ? 1 : 0;
    }
  auto mod = [&](int x, int y) -> uint32_t { return at.grid[y * size + x]; };
  // format: two copies
  uint32_t f1 = 0, f2 = 0;
  for (int i = 0; i <= 5; ++i) f1 |= mod(8, i) << i;
  f1 |= mod(8, 7) << 6;
  f1 |= mod(8, 8) << 7;
  f1 |= mod(7, 8) << 8;
  for (int i = 9; i < 15; ++i) f1 |= mod(14 - i, 8) << i;
  for (int i = 0; i < 8; ++i) f2 |= mod(size - 1 - i, 8) << i;
  for (int i = 8; i < 15; ++i) f2 |= mod(8, size - 15 + i) << i;
  int fmt = -1, bestD = 99;
  for (int f = 0; f < 32; ++f) {
    uint32_t c = formatCode(f);
    int d = popcount32(c ^ f1) < popcount32(c ^ f2) ? popcount32(c ^ f1) : popcount32(c ^ f2);
    if (d < bestD) {
      bestD = d;
      fmt = f;
    }
  }
  if (bestD > 3) return 0;
  if (ver >= 7) {
    uint32_t v1 = 0, v2 = 0;
    for (int i = 0; i < 18; ++i) {
      int a = size - 11 + i % 3, b = i / 3;
      v1 |= mod(a, b) << i;
      v2 |= mod(b, a) << i;
    }
    int bv = -1, bd = 99;
    for (int v = 7; v <= kMaxVersion; ++v) {
      uint32_t c = versionCode(v);
      int d = popcount32(c ^ v1) < popcount32(c ^ v2) ? popcount32(c ^ v1) : popcount32(c ^ v2);
      if (d < bd) {
        bd = d;
        bv = v;
      }
    }
    if (bd <= 3 && bv != ver) return -bv;
  }
  static const int kEclFromBits[4] = {1, 0, 3, 2}; // format bits M=0 L=1 H=2 Q=3 -> table row L M Q H
  int ecl = kEclFromBits[fmt >> 3], mask = fmt & 7;
  markFunction(at.fn, size, ver);
  int rawCw = numRawModules(ver) / 8;
  uint8_t raw[kMaxRaw] = {0};
  int bit = 0;
  for (int right = size - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int vert = 0; vert < size; ++vert)
      for (int j = 0; j < 2; ++j) {
        int x = right - j;
        bool upward = ((right + 1) & 2) == 0;
        int y = upward ? size - 1 - vert : vert;
        if (at.fn[y * size + x] || bit >= rawCw * 8) continue;
        int v = at.grid[y * size + x] ^ (maskBit(mask, x, y) ? 1 : 0);
        if (v) raw[bit >> 3] |= (uint8_t)(0x80 >> (bit & 7));
        ++bit;
      }
  }
  int nb = kNumBlocks[ecl][ver], ecc = kEccPerBlock[ecl][ver];
  int dataLen = rawCw - ecc * nb;
  int nShort = nb - rawCw % nb;
  int shortData = rawCw / nb - ecc;
  uint8_t data[kMaxRaw];
  int outPos = 0, fixed = 0;
  for (int i = 0; i < nb; ++i) {
    int datLen = shortData + (i < nShort ? 0 : 1);
    uint8_t blk[256];
    for (int j = 0, k = i; j < datLen; ++j, k += nb) {
      if (j == shortData) k -= nShort;
      blk[j] = raw[k];
    }
    for (int j = 0, k = dataLen + i; j < ecc; ++j, k += nb) blk[datLen + j] = raw[k];
    int r = rsCorrect(blk, datLen + ecc, ecc);
    if (r < 0) return 0;
    fixed += r;
    memcpy(data + outPos, blk, (size_t)datLen);
    outPos += datLen;
  }
  if (!parseData(data, outPos, ver, res)) return 0;
  res.version = ver;
  res.ecLevel = kEcName[ecl];
  res.corrected = fixed;
  return 1;
}

double cosAngle(Pt a, Pt b, Pt c) { // angle at a
  Pt u = b - a, v = c - a;
  double nu = sqrt(u.x * u.x + u.y * u.y), nv = sqrt(v.x * v.x + v.y * v.y);
  if (nu < 1e-9 || nv < 1e-9) return 1;
  return (u.x * v.x + u.y * v.y) / (nu * nv);
}

} // namespace

size_t qrWorkSize(int w, int h) {
  if (w <= 0 || h <= 0) return 0;
  return (size_t)(w + 1) * (size_t)(h + 1) * 4 + (size_t)w * h + 2u * kMaxSize * kMaxSize;
}

bool qrDecode(const uint8_t *gray, int w, int h, void *work, size_t workLen, QrResult &out) {
  memset(&out, 0, sizeof(out));
  if (!gray || w < 21 || h < 21 || !work || workLen < qrWorkSize(w, h)) return false;
  uint32_t *ii = static_cast<uint32_t *>(work);
  uint8_t *bin = reinterpret_cast<uint8_t *>(ii + (size_t)(w + 1) * (h + 1));
  uint8_t *grid = bin + (size_t)w * h;
  uint8_t *fn = grid + kMaxSize * kMaxSize;
  // integral image, then a local-mean threshold
  for (int x = 0; x <= w; ++x) ii[x] = 0;
  for (int y = 1; y <= h; ++y) {
    uint32_t rowSum = 0;
    ii[(size_t)y * (w + 1)] = 0;
    for (int x = 1; x <= w; ++x) {
      rowSum += gray[(size_t)(y - 1) * w + (x - 1)];
      ii[(size_t)y * (w + 1) + x] = ii[(size_t)(y - 1) * (w + 1) + x] + rowSum;
    }
  }
  int r = (w < h ? w : h) / 8;
  if (r < 8) r = 8;
  for (int y = 0; y < h; ++y) {
    int y0 = y - r < 0 ? 0 : y - r, y1 = y + r + 1 > h ? h : y + r + 1;
    for (int x = 0; x < w; ++x) {
      int x0 = x - r < 0 ? 0 : x - r, x1 = x + r + 1 > w ? w : x + r + 1;
      uint32_t area = (uint32_t)(x1 - x0) * (uint32_t)(y1 - y0);
      uint32_t sum = ii[(size_t)y1 * (w + 1) + x1] - ii[(size_t)y0 * (w + 1) + x1] - ii[(size_t)y1 * (w + 1) + x0] +
                     ii[(size_t)y0 * (w + 1) + x0];
      bin[(size_t)y * w + x] = (uint32_t)gray[(size_t)y * w + x] * area * 100u < sum * 92u ? 1 : 0;
    }
  }
  Img im{bin, w, h};
  Cand cs[kMaxCands];
  int n = 0;
  findFinders(im, cs, n);
  if (n < 3) return false;
  // strongest candidates first
  for (int i = 1; i < n; ++i)
    for (int j = i; j > 0 && cs[j].count > cs[j - 1].count; --j) {
      Cand t = cs[j];
      cs[j] = cs[j - 1];
      cs[j - 1] = t;
    }
  if (n > 10) n = 10;
  struct Tri {
    int a, b, c;
    double score;
  } tris[16];
  int nt = 0;
  for (int i = 0; i < n; ++i)
    for (int j = i + 1; j < n; ++j)
      for (int k = j + 1; k < n; ++k) {
        int idx[3] = {i, j, k};
        double msMin = cs[i].ms, msMax = cs[i].ms;
        for (int q : idx) {
          if (cs[q].ms < msMin) msMin = cs[q].ms;
          if (cs[q].ms > msMax) msMax = cs[q].ms;
        }
        if (msMax > msMin * 1.6) continue;
        for (int corner = 0; corner < 3; ++corner) {
          const Cand &A = cs[idx[corner]], &B = cs[idx[(corner + 1) % 3]], &C = cs[idx[(corner + 2) % 3]];
          Pt a{A.x, A.y}, b{B.x, B.y}, c{C.x, C.y};
          double dab = dist(a, b), dac = dist(a, c);
          double ms = (A.ms + B.ms + C.ms) / 3;
          if (dab < ms * 14 || dac < ms * 14) continue; // version 1 is 21 modules: centers 14 apart
          double ratio = dab > dac ? dab / dac : dac / dab;
          double cs_ = fabs(cosAngle(a, b, c));
          if (ratio > 1.45 || cs_ > 0.35) continue;
          double score = (ratio - 1) + cs_;
          Tri t{idx[corner], idx[(corner + 1) % 3], idx[(corner + 2) % 3], score};
          if (nt < 16) tris[nt++] = t;
          else {
            int worst = 0;
            for (int q = 1; q < 16; ++q)
              if (tris[q].score > tris[worst].score) worst = q;
            if (score < tris[worst].score) tris[worst] = t;
          }
        }
      }
  for (int i = 1; i < nt; ++i)
    for (int j = i; j > 0 && tris[j].score < tris[j - 1].score; --j) {
      Tri t = tris[j];
      tris[j] = tris[j - 1];
      tris[j - 1] = t;
    }
  for (int t = 0; t < nt && t < 6; ++t) {
    Attempt at;
    at.im = &im;
    at.grid = grid;
    at.fn = fn;
    at.tl = {cs[tris[t].a].x, cs[tris[t].a].y};
    Pt p1{cs[tris[t].b].x, cs[tris[t].b].y}, p2{cs[tris[t].c].x, cs[tris[t].c].y};
    Pt u = p1 - at.tl, v = p2 - at.tl;
    if (u.x * v.y - u.y * v.x > 0) { // image y points down: TR x BL is positive
      at.tr = p1;
      at.bl = p2;
    } else {
      at.tr = p2;
      at.bl = p1;
    }
    at.msTl = cs[tris[t].a].ms;
    at.msTr = u.x * v.y - u.y * v.x > 0 ? cs[tris[t].b].ms : cs[tris[t].c].ms;
    at.msBl = u.x * v.y - u.y * v.x > 0 ? cs[tris[t].c].ms : cs[tris[t].b].ms;
    double ms = (cs[tris[t].a].ms + cs[tris[t].b].ms + cs[tris[t].c].ms) / 3;
    double d = (dist(at.tl, at.tr) + dist(at.tl, at.bl)) / 2;
    int est = (int)lround((d / ms + 7 - 17) / 4);
    const int tryList[3] = {est, est - 1, est + 1};
    for (int ver : tryList) {
      if (ver < 1 || ver > kMaxVersion) continue;
      int r2 = tryVersion(at, ver, out);
      if (r2 == 1) return true;
      if (r2 < 0) { // the version bits name another version: trust them
        if (tryVersion(at, -r2, out) == 1) return true;
        break;
      }
    }
  }
  memset(&out, 0, sizeof(out));
  return false;
}

// ------------------------------------------------------------ content
namespace {
void copyStr(char *d, const char *s, size_t cap) { // strlcpy is not on every host libc
  size_t n = strlen(s);
  if (n >= cap) n = cap - 1;
  memcpy(d, s, n);
  d[n] = 0;
}

// "a b", cut to fit
void joinWords(char *d, size_t cap, const char *a, const char *b) {
  copyStr(d, a, cap);
  size_t n = strlen(d);
  if (n + 1 < cap) {
    d[n] = ' ';
    copyStr(d + n + 1, b, cap - n - 1);
  }
}

bool startsWithI(const char *s, const char *p) {
  for (; *p; ++s, ++p) {
    char a = *s, b = *p;
    if (a >= 'a' && a <= 'z') a = (char)(a - 32);
    if (b >= 'a' && b <= 'z') b = (char)(b - 32);
    if (a != b) return false;
  }
  return true;
}

// Reads a MECARD/WIFI field value up to an unescaped ';' (backslash escapes).
const char *readField(const char *p, char *out, size_t cap) {
  size_t n = 0;
  while (*p && *p != ';') {
    if (*p == '\\' && p[1]) ++p;
    if (n + 1 < cap) out[n++] = *p;
    ++p;
  }
  if (cap) out[n] = 0;
  return *p == ';' ? p + 1 : p;
}

void copyLine(const char *p, char *out, size_t cap) { // up to CR/LF
  size_t n = 0;
  while (*p && *p != '\r' && *p != '\n') {
    if (n + 1 < cap) out[n++] = *p;
    ++p;
  }
  out[n] = 0;
}
} // namespace

QrKind qrClassify(const char *t) {
  if (!t) return QrKind::Text;
  if (startsWithI(t, "WIFI:")) return QrKind::Wifi;
  if (startsWithI(t, "MECARD:") || startsWithI(t, "BEGIN:VCARD")) return QrKind::Contact;
  if (startsWithI(t, "http://") || startsWithI(t, "https://")) {
    for (const char *p = t; *p; ++p)
      if (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') return QrKind::Text;
    return QrKind::Url;
  }
  return QrKind::Text;
}

bool qrParseWifi(const char *t, QrWifi &w) {
  memset(&w, 0, sizeof(w));
  if (!t || !startsWithI(t, "WIFI:")) return false;
  const char *p = t + 5;
  while (*p && *p != ';') {
    char key[4] = {0};
    int k = 0;
    while (*p && *p != ':' && *p != ';' && k < 3) key[k++] = *p++;
    if (*p != ':') { // not "key:"; skip to the next field
      while (*p && *p != ';') ++p;
      if (*p == ';') ++p;
      continue;
    }
    ++p;
    char val[96];
    p = readField(p, val, sizeof(val));
    if (!strcmp(key, "S")) copyStr(w.ssid, val, sizeof(w.ssid));
    else if (!strcmp(key, "P")) copyStr(w.pass, val, sizeof(w.pass));
    else if (!strcmp(key, "T")) copyStr(w.security, val, sizeof(w.security));
    else if (!strcmp(key, "H")) w.hidden = startsWithI(val, "true");
  }
  if (!strcmp(w.security, "nopass")) w.pass[0] = 0;
  return w.ssid[0] != 0;
}

bool qrParseContact(const char *t, QrContact &c) {
  memset(&c, 0, sizeof(c));
  if (!t) return false;
  if (startsWithI(t, "MECARD:")) {
    const char *p = t + 7;
    while (*p && *p != ';') {
      char key[8] = {0};
      int k = 0;
      while (*p && *p != ':' && *p != ';' && k < 7) key[k++] = *p++;
      if (*p != ':') {
        while (*p && *p != ';') ++p;
        if (*p == ';') ++p;
        continue;
      }
      ++p;
      char val[128];
      p = readField(p, val, sizeof(val));
      if (!strcmp(key, "N")) {
        // MECARD names are "Last,First"; show them as "First Last"
        char *comma = strchr(val, ',');
        if (comma && comma[1]) {
          *comma = 0;
          joinWords(c.name, sizeof(c.name), comma + 1, val);
        } else {
          if (comma) *comma = 0;
          copyStr(c.name, val, sizeof(c.name));
        }
      } else if (!strcmp(key, "TEL") && !c.phone[0]) copyStr(c.phone, val, sizeof(c.phone));
      else if (!strcmp(key, "EMAIL") && !c.email[0]) copyStr(c.email, val, sizeof(c.email));
      else if (!strcmp(key, "NOTE") && !c.note[0]) copyStr(c.note, val, sizeof(c.note));
    }
  } else if (startsWithI(t, "BEGIN:VCARD")) {
    char n[64] = {0};
    for (const char *p = t; *p;) {
      // property name up to ':' (parameters after ';' ignored)
      const char *colon = p;
      while (*colon && *colon != ':' && *colon != '\n') ++colon;
      if (*colon == ':') {
        const char *v = colon + 1;
        if (startsWithI(p, "FN:") || startsWithI(p, "FN;")) copyLine(v, c.name, sizeof(c.name));
        else if (startsWithI(p, "N:") || startsWithI(p, "N;")) copyLine(v, n, sizeof(n));
        else if ((startsWithI(p, "TEL:") || startsWithI(p, "TEL;")) && !c.phone[0]) copyLine(v, c.phone, sizeof(c.phone));
        else if ((startsWithI(p, "EMAIL:") || startsWithI(p, "EMAIL;")) && !c.email[0])
          copyLine(v, c.email, sizeof(c.email));
        else if ((startsWithI(p, "NOTE:") || startsWithI(p, "NOTE;")) && !c.note[0]) copyLine(v, c.note, sizeof(c.note));
      }
      while (*p && *p != '\n') ++p;
      if (*p) ++p;
    }
    if (!c.name[0] && n[0]) { // N:Last;First;...
      char last[64] = {0}, first[64] = {0};
      const char *q = readField(n, last, sizeof(last));
      readField(q, first, sizeof(first));
      if (first[0]) joinWords(c.name, sizeof(c.name), first, last);
      else copyStr(c.name, last, sizeof(c.name));
    }
  } else {
    return false;
  }
  return c.name[0] || c.phone[0] || c.email[0];
}

} // namespace oslogic
