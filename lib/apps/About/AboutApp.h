// About & Help - live telemetry (1 s), hardware diagnostics (I2C scan, touch
// chip ID + raw register dump + transform knobs, ES8311 ID, tones, mic meter,
// SD, battery, LED colour-order test), display test patterns with the
// LCD_INVERT / LCD_BGR / LV_COLOR_16_SWAP knobs, a full-screen multi-touch
// digitizer and an animated gesture guide.
#pragma once
#include "AppBase.h"

AppBase *createAboutApp();
