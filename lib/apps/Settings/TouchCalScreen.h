// TouchCalScreen — full-screen touch calibration and touch test (Settings >
// Display), drawn on lv_layer_top above everything.
//
// Calibration: five crosshair targets (corners and centre) are tapped with the
// stored correction switched off; a least-squares fit (oslogic::touchCalFit)
// is checked for error and plausibility, then applied live so the user can
// try it. It is only kept when Save is tapped within 20 seconds; otherwise the
// previous calibration comes back on its own, so a bad fit can't lock anyone
// out. Saved in NVS touch/cal and loaded at boot.
//
// Test: a marker and crosshair follow the finger with its coordinates, over
// rings at the calibration points.
// UI task only.
#pragma once

namespace TouchCalScreen {
using SavedCb = void (*)(void *ud);
void startCalibration(SavedCb onSaved = nullptr, void *ud = nullptr); // onSaved after a Save
void startTest();
bool isOpen();
void close();      // same as Cancel: an unsaved calibration is dropped
bool calibrated(); // a correction is active
void reset();      // back to the factory mapping (removes touch/cal)
} // namespace TouchCalScreen
