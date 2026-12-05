# ObsidianOS

A phone-style operating system for the LCDWIKI / Hosyond **ES3C35P** board:
ESP32-S3-N16R8 (16 MB flash, 8 MB OPI PSRAM), 3.5" 320x480 IPS on an ST77922
QSPI controller, capacitive touch, ES8311 audio codec with speaker and mic,
one WS2812B LED and a microSD slot.

PlatformIO + Arduino (pioarduino 55.03.39 / arduino-esp32 3.3.9), LVGL 8.3.11,
Arduino_GFX with an in-tree ST77922 driver, ArduinoJson 7.

## What is in it

- **Shell**: lock screen with optional 4-digit PIN, a 4-page launcher with a
  dock, status bar, home bar gestures (tap = Home, edge swipe = Back, swipe up
  = Recents), Control Center (pull down from the status bar), toasts, an
  on-screen keyboard and three themes: Obsidian, Ember and Light.
- **44 apps**: Phone (T9, call log, ESP-NOW intercom, SIP internet calls), Messages, Weather,
  News, Clock, Calculator, Notes, Files, Calendar, Contacts, Mail, Browser,
  Maps, Tasks, Reminders, Journal, Shopping, Habits, Health & Water, Breathe,
  Wallet, Books, Compass, Bookmarks, Convert, Tip Split, Percent, Password,
  Morse, Binary, Colors, Flashlight, Dice, Coin, Random, Multiply, Metro Run,
  Reaction, 2048, Music, Photos, Camera / QR, Settings, About & Help.
- Device-to-device Messages, Mail and calls over ESP-NOW, with no router
  needed. Weather, News and Browser need Wi-Fi.
- All bundled content (books, pictures, music, map outlines) is original or
  public domain.

## Commands

| What | Command |
|---|---|
| Build | `pio run` |
| Flash firmware | `pio run -t upload` (port not found: hold BOOT, tap RESET, release BOOT, retry) |
| Flash LittleFS content (`data/`) | `pio run -t uploadfs` (replaces the internal file system) |
| Serial monitor | `pio device monitor -b 115200` |
| Host unit tests (`lib/os_logic`) | `pio test -e native` (needs a host gcc/g++ on PATH) |
| Leak check build | `pio run -e stress -t upload`, then watch the serial log |

## First boot checklist

1. Serial log: `boot: ESP32-S3 rev 0.x, 2 cores, flash 16 MB, PSRAM 8192 KB`, then
   `i2c: device at 0x18` (codec) and `0x55` or `0x38` (touch). The splash
   follows, then onboarding.
2. **Colours**. Open About & Help > Screen > Show patterns. The colour bars
   read white, yellow, cyan, green, magenta, red, blue and black.
   - Black looks white: toggle **Invert** (`LCD_INVERT`).
   - Red and blue are swapped: toggle **BGR** (`LCD_BGR`).
   - Speckled or wrong colours everywhere: toggle **Byte swap**
     (`LV_COLOR_16_SWAP` in `include/lv_conf.h`).
   - Garbage or a blank panel: the second init sequence (`LCD_INIT_VARIANT 1`).
     Select it in About & Help, or press BOOT 3 times during the splash.
3. **Touch**. Open About & Help > Hardware > Digitizer and reach the 8 edge
   targets. If the dot moves the wrong way, set **Swap X/Y** or **Invert X/Y**
   (`TOUCH_SWAP_XY`, `TOUCH_INVERT_X`, `TOUCH_INVERT_Y`).
4. **Flicker or tearing** on a long cable: lower `LCD_QSPI_HZ` (default
   40 MHz) in `lib/es3c35p_hal/include/board_pins.h`.
5. **LED**. Open About & Help > Hardware > LED colour order and tap Red. If the
   LED shows another colour, change the order (`LED_ORDER`).

Every knob in About & Help applies at once and is saved in NVS. To bake a
value into the firmware, set the macro in `board_pins.h` (or pass `-D...` in
`platformio.ini`).

## Layout

```
src/main.cpp            boot sequence, task creation
include/lv_conf.h       LVGL configuration
lib/es3c35p_hal/        board pins, display + LVGL glue, touch, I2C, codec, LED, battery, SD
lib/Arduino_ST77922/    QSPI panel driver for Arduino_GFX
lib/os_services/        storage, settings, network, time, audio, LED, ESP-NOW chat, stores, daemon
lib/ui_shell/           theme, widgets, keyboard, launcher, status bar, lock screen, app manager
lib/os_logic/           pure C++ logic (unit tested on the host)
lib/apps/               the 44 apps and the shared app kit
test/                   Unity tests for os_logic
data/                   LittleFS image content
docs/INTENTS.md         inter-app intent contract
DECISIONS.md            design decisions and hardware assumptions
PROGRESS.md             build phases and results
```
