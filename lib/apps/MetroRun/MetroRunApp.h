// Metro Run - original full-screen 3-lane endless runner. The deterministic
// simulation lives in os_logic (fixed 60 Hz steps, unit tested); this file
// renders it with pooled lv_objs in a pseudo-3D perspective and maps swipes
// to lane changes, jumps and slides.
#pragma once
#include "AppBase.h"

AppBase *createMetroRunApp();
