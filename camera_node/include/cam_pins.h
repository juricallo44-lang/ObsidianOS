// cam_pins.h — OV7670 wiring of the camera node (see the table in README.md).
// The defaults match an ESP32-S3 DevKitC-1 (N16R8) wired as in the README.
// Change them here if your board is wired differently; every pin can be
// overridden with -D on the command line as well.
#pragma once

// Camera power-down / reset: -1 when the pin is tied (PWDN to GND, RESET to 3V3)
#ifndef CAM_PIN_PWDN
#define CAM_PIN_PWDN -1
#endif
#ifndef CAM_PIN_RESET
#define CAM_PIN_RESET -1
#endif

// SCCB (I2C-like) control bus
#ifndef CAM_PIN_SIOD
#define CAM_PIN_SIOD 4
#endif
#ifndef CAM_PIN_SIOC
#define CAM_PIN_SIOC 5
#endif

// Sync and clock
#ifndef CAM_PIN_VSYNC
#define CAM_PIN_VSYNC 6
#endif
#ifndef CAM_PIN_HREF
#define CAM_PIN_HREF 7
#endif
#ifndef CAM_PIN_PCLK
#define CAM_PIN_PCLK 9
#endif
#ifndef CAM_PIN_XCLK
#define CAM_PIN_XCLK 15
#endif

// Data D0..D7 (the OV7670 module's D0..D7)
#ifndef CAM_PIN_D0
#define CAM_PIN_D0 16
#endif
#ifndef CAM_PIN_D1
#define CAM_PIN_D1 17
#endif
#ifndef CAM_PIN_D2
#define CAM_PIN_D2 18
#endif
#ifndef CAM_PIN_D3
#define CAM_PIN_D3 47
#endif
#ifndef CAM_PIN_D4
#define CAM_PIN_D4 39
#endif
#ifndef CAM_PIN_D5
#define CAM_PIN_D5 40
#endif
#ifndef CAM_PIN_D6
#define CAM_PIN_D6 41
#endif
#ifndef CAM_PIN_D7
#define CAM_PIN_D7 42
#endif

// XCLK frequency fed to the sensor. 12 MHz is clean on jumper wires; try 20 MHz
// with short wires for more frames per second.
#ifndef CAM_XCLK_HZ
#define CAM_XCLK_HZ 12000000
#endif

// Status LED (searching: slow blue blink / connected: green / streaming: red).
// CAM_LED_PIN -1 = no LED. CAM_LED_RGB 1 = addressable RGB LED (WS2812, as on
// the DevKitC-1: GPIO48 on v1.0 boards, GPIO38 on v1.1), 0 = plain LED (on = high).
#ifndef CAM_LED_PIN
#define CAM_LED_PIN 48
#endif
#ifndef CAM_LED_RGB
#define CAM_LED_RGB 1
#endif
