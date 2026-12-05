// Touch calibration: a least-squares affine correction from the points the
// touch panel reports to where the targets really are on the screen
//   x' = a*x + b*y + c,   y' = d*x + e*y + f
// which covers offset, scale, slight rotation and skew. Pure logic.
#pragma once

namespace oslogic {

struct TouchCal {
  float a, b, c, d, e, f;
};

TouchCal touchCalIdentity();
bool touchCalIsIdentity(const TouchCal &cal);

// Fits n >= 3 point pairs (raw -> target). False when the raw points are
// (nearly) on one line and no unique fit exists.
bool touchCalFit(const float *rawX, const float *rawY, const float *targetX, const float *targetY, int n,
                 TouchCal &out);
void touchCalApply(const TouchCal &cal, float x, float y, float &outX, float &outY);
// Largest and mean distance (px) between corrected raw points and targets.
void touchCalError(const TouchCal &cal, const float *rawX, const float *rawY, const float *targetX,
                   const float *targetY, int n, float &maxErr, float &meanErr);
// Rejects fits that would make the screen unusable: scale outside 0.6..1.6,
// strong rotation/skew, or a screen corner mapped far off the screen.
bool touchCalPlausible(const TouchCal &cal, int width, int height);

} // namespace oslogic
