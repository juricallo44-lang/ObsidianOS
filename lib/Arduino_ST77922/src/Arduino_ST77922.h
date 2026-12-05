// Arduino_ST77922 — Arduino_GFX panel driver for the Sitronix ST77922 over
// 4-lane QSPI (Arduino_ESP32QSPI frames commands as 0x02 / pixels as 0x32).
// Arduino_GFX ships no ST77922 class; this one is modelled on Arduino_ST77916.
#pragma once
#include <Arduino_GFX.h>
#include <Arduino_TFT.h>

#define ST77922_TFTWIDTH 320
#define ST77922_TFTHEIGHT 480

#define ST77922_SWRESET 0x01
#define ST77922_SLPIN 0x10
#define ST77922_SLPOUT 0x11
#define ST77922_INVOFF 0x20
#define ST77922_INVON 0x21
#define ST77922_DISPOFF 0x28
#define ST77922_DISPON 0x29
#define ST77922_CASET 0x2A
#define ST77922_RASET 0x2B
#define ST77922_RAMWR 0x2C
#define ST77922_MADCTL 0x36
#define ST77922_COLMOD 0x3A
#define ST77922_MADCTL_MY 0x80
#define ST77922_MADCTL_MX 0x40
#define ST77922_MADCTL_BGR 0x08
#define ST77922_RST_DELAY 120

class Arduino_ST77922 : public Arduino_TFT {
public:
  // variant: 0 = ES3C35P factory table, 1 = same with alternate voltages, 2 = minimal OTP-default sequence
  Arduino_ST77922(Arduino_DataBus *bus, uint8_t variant, bool ips, bool bgr, int16_t w = ST77922_TFTWIDTH,
                  int16_t h = ST77922_TFTHEIGHT, uint8_t col_offset = 0, uint8_t row_offset = 0);

  bool begin(int32_t speed = GFX_NOT_DEFINED) override;
  // Only portrait (0) and portrait-flipped (2) are supported: MADCTL MV is
  // documented by Espressif as unreliable on this controller.
  void setRotation(uint8_t r) override;
  void writeAddrWindow(int16_t x, int16_t y, uint16_t w, uint16_t h) override;
  void invertDisplay(bool i) override;
  void displayOn() override;
  void displayOff() override;

  void setBGR(bool bgr);
  bool bgr() const { return _bgr; }
  bool inverted() const { return _inverted; }
  // Effective panel inversion (INVON) independent of the ips default.
  void setInversionOn(bool on) { invertDisplay(on != _ips); }
  bool inversionOn() const { return _ips != _inverted; }
  uint8_t variant() const { return _variant; }
  static const char *variantName(uint8_t v);

protected:
  void tftInit() override;

private:
  void writeMadctl();
  uint8_t _variant;
  bool _bgr;
  bool _inverted = false;
  uint8_t _rotBits = 0;
};
