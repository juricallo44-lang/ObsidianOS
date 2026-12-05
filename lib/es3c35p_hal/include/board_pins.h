// board_pins.h — single source of truth for the LCDWIKI / Hosyond ES3C35P
// (ESP32-S3-N16R8, ST77922 QSPI 320x480, capacitive touch, ES8311 codec).
// Every hardware unknown is a macro here; override with -D in platformio.ini.
#pragma once

// ---------------------------------------------------------------- display
#define LCD_CS 10
#define LCD_SCLK 12
#define LCD_D0 11
#define LCD_D1 13
#define LCD_D2 14
#define LCD_D3 9
#define LCD_RST -1 // tied to EN / CHIP_PU: software reset 0x01 only
#define LCD_BL 41  // high = on, LEDC PWM
#define LCD_WIDTH 320
#define LCD_HEIGHT 480

#ifndef LCD_QSPI_HZ
#define LCD_QSPI_HZ 40000000
#endif
#ifndef LCD_INVERT // IPS glass normally needs INVON
#define LCD_INVERT 1
#endif
#ifndef LCD_BGR
#define LCD_BGR 0
#endif
#ifndef LCD_COL_OFFSET
#define LCD_COL_OFFSET 0
#endif
#ifndef LCD_ROW_OFFSET
#define LCD_ROW_OFFSET 0
#endif
// 0 = the ES3C35P factory init table
// 1 = the factory table with a second published set of panel voltages
// 2 = minimal sequence relying on the module's OTP defaults
// Press BOOT 3 times within 6 s of power-on to step to the next one.
#ifndef LCD_INIT_VARIANT
#define LCD_INIT_VARIANT 0
#endif
#define LCD_INIT_VARIANT_COUNT 3
#define LCD_BL_FREQ_HZ 20000
#define LCD_BL_RES_BITS 10
#define LCD_BL_MIN_PCT 5

// ---------------------------------------------------------------- I2C bus (touch + codec + expansion)
#define I2C_SDA 38
#define I2C_SCL 39
#define I2C_HZ 400000

// ---------------------------------------------------------------- touch
#define TOUCH_RST 48
#define TOUCH_INT 47
#define TOUCH_ADDR_PRIMARY 0x55
#define TOUCH_ADDR_FALLBACK 0x38
#ifndef TOUCH_SWAP_XY
#define TOUCH_SWAP_XY 0
#endif
#ifndef TOUCH_INVERT_X
#define TOUCH_INVERT_X 0
#endif
#ifndef TOUCH_INVERT_Y
#define TOUCH_INVERT_Y 0
#endif
// index into TouchDriver's register-map table (0 = Sitronix ST7123, 1 = FocalTech, 2 = Sitronix ST16xx)
#ifndef TOUCH_MAP_DEFAULT
#define TOUCH_MAP_DEFAULT 0
#endif
#define TOUCH_INVALID_LIMIT 20

// ---------------------------------------------------------------- audio
#define ES8311_ADDR 0x18
#define I2S_MCLK 17
#define I2S_BCLK 18
#define I2S_LRCK 21
#define I2S_DOUT 15 // to codec DAC
#define I2S_DIN 16  // from codec ADC (mic)
#define AMP_EN 1    // SC8002B shutdown: LOW = amp ON, HIGH = muted
#define AMP_ON_LEVEL 0
#define AMP_OFF_LEVEL 1
#define AUDIO_DEFAULT_RATE 16000

// ---------------------------------------------------------------- misc
#define RGB_LED_PIN 40
#ifndef LED_ORDER // rgb_led_color_order_t; WS2812B is GRB
#define LED_ORDER LED_COLOR_ORDER_GRB
#endif
#define BAT_ADC 8 // 100K/100K divider: Vbat = 2 x Vpin
#define BOOT_BTN 0

#define SD_CLK 5
#define SD_CMD 4
#define SD_D0 6
#define SD_D1 7
#define SD_D2 2
#define SD_D3 3

// UART0 44/43 reserved, expansion 45/46 (strapping) left unconfigured,
// OPI PSRAM / flash 26-37 never touched.

// ---------------------------------------------------------------- UI geometry
#define UI_STATUS_H 28
#define UI_HOMEBAR_H 20
#define UI_CONTENT_Y UI_STATUS_H
#define UI_CONTENT_H (LCD_HEIGHT - UI_STATUS_H - UI_HOMEBAR_H) // 432
