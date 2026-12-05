// Compass - 360 degree dial. Manual mode (drag to rotate, Lock bearing with a
// deviation arrow), Target mode (bearing and distance from the saved location
// to a Maps pin) and, when an external QMC5883L (0x0D) or HMC5883L (0x1E) is
// found on the I2C port, Live mode with a figure-8 calibration.
#pragma once
#include "AppBase.h"

AppBase *createCompassApp();
