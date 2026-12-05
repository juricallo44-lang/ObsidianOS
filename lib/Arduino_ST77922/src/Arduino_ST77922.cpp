#include "Arduino_ST77922.h"

namespace {
// Init tables are {cmd, data...} lists for the ES3C35P's own glass. The
// Espressif esp_lcd_st77922 default table targets a different 532x300 panel
// and leaves this module black, so it is not used.
//
// Variant 0: the module's factory table (the 63-entry lcd_init_cmd_t list the
// board ships with, also used by LCDwiki's Arduino example), without INVON,
// COLMOD, MADCTL, RAMWR, SLPOUT, DISPON and TE, which tftInit() sends itself.
#define ST77922_COMMON_HEAD                                                                                  \
  WRITE_C8_D8, 0xF1, 0x00,                                                                                  \
  WRITE_C8_BYTES, 0x60, 3, 0x00, 0x00, 0x00,                                                                \
  WRITE_C8_D8, 0x65, 0x80,                                                                                  \
  WRITE_C8_D8, 0x79, 0x06,                                                                                  \
  WRITE_C8_BYTES, 0x7B, 3, 0x00, 0x08, 0x08,                                                                \
  WRITE_C8_BYTES, 0x80, 11, 0x55, 0x62, 0x2F, 0x17, 0xF0, 0x52, 0x70, 0xD2, 0x52, 0x62, 0xEA,             \
  WRITE_C8_BYTES, 0x81, 4, 0x26, 0x52, 0x72, 0x27,                                                          \
  WRITE_C8_BYTES, 0x84, 2, 0x92, 0x25,                                                                      \
  WRITE_C8_BYTES, 0x87, 6, 0x10, 0x10, 0x58, 0x00, 0x02, 0x3A,                                              \
  WRITE_C8_BYTES, 0x88, 15, 0x00, 0x00, 0x2C, 0x10, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01,  \
      0x00, 0x06,                                                                                           \
  WRITE_C8_BYTES, 0x89, 3, 0x00, 0x00, 0x00,                                                                \
  WRITE_C8_BYTES, 0x8A, 11, 0x13, 0x00, 0x2C, 0x00, 0x00, 0x2C, 0x10, 0x10, 0x00, 0x3E, 0x19,             \
  WRITE_C8_BYTES, 0x8B, 9, 0x15, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x97, 0x8E,                           \
  WRITE_C8_BYTES, 0x8C, 13, 0x1D, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x50, 0x0F, 0x01, 0xC5, 0x12, 0x09, \
  WRITE_C8_D8, 0x8D, 0x0C,                                                                                  \
  WRITE_C8_BYTES, 0x8E, 6, 0x33, 0x01, 0x0C, 0x13, 0x01, 0x01,                                              \
  WRITE_C8_BYTES, 0xB3, 2, 0x00, 0x30,                                                                      \
  WRITE_C8_D8, 0xF1, 0x00,                                                                                  \
  WRITE_C8_D8, 0x71, 0xD0,                                                                                  \
  WRITE_C8_BYTES, 0x66, 2, 0x02, 0x3F,                                                                      \
  WRITE_C8_BYTES, 0xBE, 3, 0x26, 0x00, 0x9D

#define ST77922_COMMON_MID                                                                                   \
  WRITE_C8_BYTES, 0x94, 6, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                                              \
  WRITE_C8_BYTES, 0x95, 5, 0x96, 0x16, 0x00, 0x00, 0xFF

#define ST77922_COMMON_GATE                                                                                  \
  WRITE_C8_BYTES, 0x9A, 7, 0x40, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00,                                        \
  WRITE_C8_BYTES, 0x9B, 7, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00,                                        \
  WRITE_C8_BYTES, 0x9C, 13, 0x5C, 0x12, 0x00, 0x00, 0x10, 0x12, 0x00, 0x00, 0x10, 0x02, 0x00, 0x00, 0x00, \
  WRITE_C8_BYTES, 0x9D, 8, 0x8A, 0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01,                                  \
  WRITE_C8_BYTES, 0x9E, 7, 0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01,                                        \
  WRITE_C8_BYTES, 0xB4, 12, 0x1D, 0x1C, 0x1E, 0x0B, 0x14, 0x02, 0x13, 0x09, 0x1E, 0x00, 0x1E, 0x10,       \
  WRITE_C8_BYTES, 0xB5, 12, 0x1D, 0x1C, 0x1E, 0x0A, 0x15, 0x03, 0x11, 0x08, 0x1E, 0x01, 0x1E, 0x12,       \
  WRITE_C8_BYTES, 0xB6, 7, 0x77, 0x77, 0x00, 0x0A, 0xFF, 0x0A, 0xFF

#define ST77922_COMMON_TAIL                                                                                  \
  WRITE_C8_BYTES, 0xB7, 16, 0x07, 0x0A, 0x0E, 0x06, 0x05, 0x03, 0x2B, 0x03, 0x03, 0x42, 0x07, 0x10, 0x10,  \
      0x2E, 0x3F, 0x0D,                                                                                     \
  WRITE_C8_BYTES, 0xB8, 16, 0x07, 0x0A, 0x0D, 0x05, 0x05, 0x02, 0x2B, 0x02, 0x03, 0x42, 0x06, 0x10, 0x0F,  \
      0x2E, 0x3F, 0x0D,                                                                                     \
  WRITE_C8_BYTES, 0xB9, 2, 0x23, 0x23,                                                                      \
  WRITE_C8_BYTES, 0xBF, 6, 0x10, 0x14, 0x14, 0x0B, 0x0B, 0x0B,                                              \
  WRITE_C8_D8, 0xF2, 0x00,                                                                                  \
  WRITE_C8_BYTES, 0x73, 5, 0x04, 0xDA, 0x12, 0x54, 0x47,                                                    \
  WRITE_C8_BYTES, 0x77, 5, 0x6B, 0x5B, 0xFD, 0xC3, 0xC5,                                                    \
  WRITE_C8_BYTES, 0x7A, 2, 0x15, 0x27,                                                                      \
  WRITE_C8_BYTES, 0x7B, 2, 0x04, 0x57,                                                                      \
  WRITE_C8_BYTES, 0x7E, 2, 0x01, 0x0E,                                                                      \
  WRITE_C8_D8, 0xBF, 0x36,                                                                                  \
  WRITE_C8_BYTES, 0xE3, 2, 0x40, 0x40,                                                                      \
  WRITE_C8_D8, 0xF0, 0x00,                                                                                  \
  WRITE_C8_D8, 0xD0, 0x00

const uint8_t kInitFactory[] = {
    BEGIN_WRITE,
    ST77922_COMMON_HEAD,
    WRITE_C8_BYTES, 0x70, 12, 0x01, 0xA6, 0x11, 0x40, 0xE0, 0x00, 0x11, 0x60, 0x11, 0x00, 0x00, 0x1A,
    WRITE_C8_BYTES, 0x90, 9, 0x04, 0x04, 0x55, 0x74, 0x00, 0x40, 0x43, 0x2D, 0x2D,
    WRITE_C8_BYTES, 0x91, 9, 0x04, 0x04, 0x55, 0x75, 0x00, 0x40, 0x42, 0x2D, 0x2D,
    WRITE_C8_BYTES, 0x92, 10, 0x04, 0x44, 0x55, 0xC0, 0x06, 0x00, 0x07, 0x05, 0x90, 0x2D,
    WRITE_C8_BYTES, 0x93, 10, 0x04, 0x43, 0x11, 0x00, 0x00, 0x00, 0x00, 0x05, 0x90, 0x2D,
    ST77922_COMMON_MID,
    WRITE_C8_BYTES, 0x96, 12, 0x44, 0x53, 0x03, 0x12, 0x23, 0x24, 0x06, 0x05, 0x9A, 0x2D, 0x00, 0x44,
    WRITE_C8_BYTES, 0x97, 12, 0x44, 0x53, 0x47, 0x56, 0x20, 0x20, 0x02, 0x01, 0x9A, 0x2D, 0x00, 0x44,
    WRITE_C8_BYTES, 0xBA, 5, 0x55, 0x9A, 0x2D, 0x9A, 0x2D,
    ST77922_COMMON_GATE,
    WRITE_C8_BYTES, 0x86, 14, 0xC6, 0x04, 0xB1, 0x02, 0x58, 0x12, 0x58, 0x0C, 0x13, 0x01, 0xA5, 0x00, 0xA5, 0xA5,
    ST77922_COMMON_TAIL,
    END_WRITE,
};

// Variant 1: the same table with the voltage values a second published
// ES3C35P driver uses (entries 70h, 86h, 90h-93h, 96h, 97h, BAh), for panel
// batches that stay dark or wash out on the factory values.
const uint8_t kInitAlt[] = {
    BEGIN_WRITE,
    ST77922_COMMON_HEAD,
    WRITE_C8_BYTES, 0x70, 12, 0x01, 0xA0, 0x11, 0x40, 0xE0, 0x00, 0x11, 0x69, 0x11, 0x00, 0x00, 0x1A,
    WRITE_C8_BYTES, 0x90, 9, 0x04, 0x04, 0x55, 0x74, 0x00, 0x40, 0x43, 0x27, 0x27,
    WRITE_C8_BYTES, 0x91, 9, 0x04, 0x04, 0x55, 0x75, 0x00, 0x40, 0x42, 0x27, 0x27,
    WRITE_C8_BYTES, 0x92, 10, 0x04, 0x44, 0x55, 0xC0, 0x06, 0x00, 0x07, 0x05, 0x90, 0x27,
    WRITE_C8_BYTES, 0x93, 10, 0x04, 0x43, 0x11, 0x00, 0x00, 0x00, 0x00, 0x05, 0x90, 0x27,
    ST77922_COMMON_MID,
    WRITE_C8_BYTES, 0x96, 12, 0x44, 0x53, 0x03, 0x12, 0x23, 0x24, 0x06, 0x05, 0x94, 0x27, 0x00, 0x44,
    WRITE_C8_BYTES, 0x97, 12, 0x44, 0x53, 0x47, 0x56, 0x20, 0x20, 0x02, 0x01, 0x94, 0x27, 0x00, 0x44,
    WRITE_C8_BYTES, 0xBA, 5, 0x55, 0x94, 0x2D, 0x94, 0x27,
    ST77922_COMMON_GATE,
    WRITE_C8_BYTES, 0x86, 14, 0xCD, 0x04, 0xB1, 0x02, 0x58, 0x12, 0x58, 0x0C, 0x13, 0x01, 0xA5, 0x00, 0xA5, 0xA5,
    ST77922_COMMON_TAIL,
    END_WRITE,
};

#undef ST77922_COMMON_HEAD
#undef ST77922_COMMON_MID
#undef ST77922_COMMON_GATE
#undef ST77922_COMMON_TAIL

// Variant 2: minimal bring-up for modules whose OTP already holds the panel
// timing/power settings.
const uint8_t kInitMinimal[] = {
    BEGIN_WRITE,
    WRITE_C8_D8, 0x3A, 0x55,
    WRITE_C8_D8, 0x36, 0x00,
    WRITE_C8_BYTES, 0x2A, 4, 0x00, 0x00, 0x01, 0x3F,
    WRITE_C8_BYTES, 0x2B, 4, 0x00, 0x00, 0x01, 0xDF,
    WRITE_COMMAND_8, 0x11,
    END_WRITE, DELAY, 120, BEGIN_WRITE,
    WRITE_COMMAND_8, 0x13,
    END_WRITE,
};
} // namespace

Arduino_ST77922::Arduino_ST77922(Arduino_DataBus *bus, uint8_t variant, bool ips, bool bgr, int16_t w, int16_t h,
                                 uint8_t col_offset, uint8_t row_offset)
    : Arduino_TFT(bus, GFX_NOT_DEFINED, 0, ips, w, h, col_offset, row_offset, col_offset, row_offset),
      _variant(variant > 2 ? 0 : variant), _bgr(bgr) {}

const char *Arduino_ST77922::variantName(uint8_t v) {
  switch (v) {
  case 1: return "ES3C35P alternate values";
  case 2: return "Minimal (OTP defaults)";
  default: return "ES3C35P factory table";
  }
}

bool Arduino_ST77922::begin(int32_t speed) { return Arduino_TFT::begin(speed); }

void Arduino_ST77922::writeMadctl() {
  _bus->beginWrite();
  _bus->writeC8D8(ST77922_MADCTL, (uint8_t)(_rotBits | (_bgr ? ST77922_MADCTL_BGR : 0)));
  _bus->endWrite();
}

void Arduino_ST77922::setRotation(uint8_t r) {
  Arduino_TFT::setRotation(r);
  _rotBits = (_rotation == 2) ? (ST77922_MADCTL_MX | ST77922_MADCTL_MY) : 0;
  writeMadctl();
}

void Arduino_ST77922::setBGR(bool bgr) {
  _bgr = bgr;
  writeMadctl();
}

void Arduino_ST77922::writeAddrWindow(int16_t x, int16_t y, uint16_t w, uint16_t h) {
  if ((x != _currentX) || (w != _currentW)) {
    _currentX = x;
    _currentW = w;
    x += _xStart;
    _bus->writeC8D16D16(ST77922_CASET, x, x + w - 1);
  }
  if ((y != _currentY) || (h != _currentH)) {
    _currentY = y;
    _currentH = h;
    y += _yStart;
    _bus->writeC8D16D16(ST77922_RASET, y, y + h - 1);
  }
  _bus->writeCommand(ST77922_RAMWR);
}

void Arduino_ST77922::invertDisplay(bool i) {
  _inverted = i;
  _bus->sendCommand((_ips ^ i) ? ST77922_INVON : ST77922_INVOFF);
}

void Arduino_ST77922::displayOn() { _bus->sendCommand(ST77922_DISPON); }

void Arduino_ST77922::displayOff() { _bus->sendCommand(ST77922_DISPOFF); }

void Arduino_ST77922::tftInit() {
  // LCD reset is tied to CHIP_PU: software reset only (setup()-time delay allowed).
  _bus->sendCommand(ST77922_SWRESET);
  delay(ST77922_RST_DELAY);

  if (_variant == 2) _bus->batchOperation(kInitMinimal, sizeof(kInitMinimal));
  else if (_variant == 1) _bus->batchOperation(kInitAlt, sizeof(kInitAlt));
  else _bus->batchOperation(kInitFactory, sizeof(kInitFactory));
  // Common tail: RGB565, orientation/colour order, full window, display on.
  _bus->beginWrite();
  _bus->writeC8D8(ST77922_COLMOD, 0x55);
  _bus->writeC8D8(ST77922_MADCTL, _bgr ? ST77922_MADCTL_BGR : 0x00);
  _bus->writeC8D16D16(ST77922_CASET, 0, ST77922_TFTWIDTH - 1);
  _bus->writeC8D16D16(ST77922_RASET, 0, ST77922_TFTHEIGHT - 1);
  _bus->endWrite();
  invertDisplay(false);
  _bus->sendCommand(ST77922_SLPOUT);
  delay(ST77922_RST_DELAY);
  _bus->sendCommand(ST77922_DISPON);
  delay(20);
}
