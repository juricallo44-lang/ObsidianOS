#include "os_logic/touchcal.h"

#include <math.h>

namespace oslogic {

namespace {
// Solves the 3x3 system m * s = v (Gaussian elimination with pivoting).
bool solve3(double m[3][3], double v[3], double s[3]) {
  for (int col = 0; col < 3; ++col) {
    int piv = col;
    for (int r = col + 1; r < 3; ++r)
      if (fabs(m[r][col]) > fabs(m[piv][col])) piv = r;
    if (fabs(m[piv][col]) < 1e-9) return false;
    if (piv != col) {
      for (int k = 0; k < 3; ++k) {
        double t = m[col][k];
        m[col][k] = m[piv][k];
        m[piv][k] = t;
      }
      double t = v[col];
      v[col] = v[piv];
      v[piv] = t;
    }
    for (int r = col + 1; r < 3; ++r) {
      double f = m[r][col] / m[col][col];
      for (int k = col; k < 3; ++k) m[r][k] -= f * m[col][k];
      v[r] -= f * v[col];
    }
  }
  for (int r = 2; r >= 0; --r) {
    double acc = v[r];
    for (int k = r + 1; k < 3; ++k) acc -= m[r][k] * s[k];
    s[r] = acc / m[r][r];
  }
  return true;
}
} // namespace

TouchCal touchCalIdentity() { return TouchCal{1, 0, 0, 0, 1, 0}; }

bool touchCalIsIdentity(const TouchCal &c) {
  return fabsf(c.a - 1) < 1e-4f && fabsf(c.b) < 1e-4f && fabsf(c.c) < 0.05f && fabsf(c.d) < 1e-4f &&
         fabsf(c.e - 1) < 1e-4f && fabsf(c.f) < 0.05f;
}

bool touchCalFit(const float *rx, const float *ry, const float *tx, const float *ty, int n, TouchCal &out) {
  if (n < 3) return false;
  // Normal equations, centred on the mean for numerical stability.
  double mx = 0, my = 0;
  for (int i = 0; i < n; ++i) {
    mx += rx[i];
    my += ry[i];
  }
  mx /= n;
  my /= n;
  double m[3][3] = {}, vx[3] = {}, vy[3] = {};
  for (int i = 0; i < n; ++i) {
    double x = rx[i] - mx, y = ry[i] - my;
    double row[3] = {x, y, 1.0};
    for (int r = 0; r < 3; ++r) {
      for (int k = 0; k < 3; ++k) m[r][k] += row[r] * row[k];
      vx[r] += row[r] * tx[i];
      vy[r] += row[r] * ty[i];
    }
  }
  double m2[3][3];
  for (int r = 0; r < 3; ++r)
    for (int k = 0; k < 3; ++k) m2[r][k] = m[r][k];
  double sx[3], sy[3];
  if (!solve3(m, vx, sx) || !solve3(m2, vy, sy)) return false;
  // undo the centring: x' = a(x - mx) + b(y - my) + c0
  out.a = (float)sx[0];
  out.b = (float)sx[1];
  out.c = (float)(sx[2] - sx[0] * mx - sx[1] * my);
  out.d = (float)sy[0];
  out.e = (float)sy[1];
  out.f = (float)(sy[2] - sy[0] * mx - sy[1] * my);
  return true;
}

void touchCalApply(const TouchCal &c, float x, float y, float &ox, float &oy) {
  ox = c.a * x + c.b * y + c.c;
  oy = c.d * x + c.e * y + c.f;
}

void touchCalError(const TouchCal &c, const float *rx, const float *ry, const float *tx, const float *ty, int n,
                   float &maxErr, float &meanErr) {
  maxErr = 0;
  meanErr = 0;
  for (int i = 0; i < n; ++i) {
    float x, y;
    touchCalApply(c, rx[i], ry[i], x, y);
    float e = sqrtf((x - tx[i]) * (x - tx[i]) + (y - ty[i]) * (y - ty[i]));
    if (e > maxErr) maxErr = e;
    meanErr += e;
  }
  if (n > 0) meanErr /= (float)n;
}

bool touchCalPlausible(const TouchCal &c, int w, int h) {
  if (!(c.a > 0.6f && c.a < 1.6f && c.e > 0.6f && c.e < 1.6f)) return false; // also rejects NaN
  if (fabsf(c.b) > 0.25f || fabsf(c.d) > 0.25f) return false;
  const float cx[4] = {0, (float)w, 0, (float)w}, cy[4] = {0, 0, (float)h, (float)h};
  for (int i = 0; i < 4; ++i) {
    float x, y;
    touchCalApply(c, cx[i], cy[i], x, y);
    if (x < -0.25f * w || x > 1.25f * w || y < -0.25f * h || y > 1.25f * h) return false;
  }
  return true;
}

} // namespace oslogic
