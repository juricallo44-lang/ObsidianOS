#include "TouchDriver.h"

#include <Arduino.h>
#include <stdio.h>

#include "I2CBus.h"
#include "board_pins.h"

namespace {
enum MapKind : uint8_t { kFocalTech = 0, kSitronix = 1 };
const char *const kMapNames[TouchDriver::kMapCount] = {"FocalTech FT5x/FT6x", "Sitronix ST16xx"};

uint8_t s_addr = 0;
uint8_t s_map = 0;
bool s_present = false;
bool s_swap = TOUCH_SWAP_XY, s_invX = TOUCH_INVERT_X, s_invY = TOUCH_INVERT_Y;
int s_invalidRun = 0;
bool s_validated = false;
bool s_mapChanged = false;
uint32_t s_reads = 0, s_invalid = 0, s_switches = 0;
bool s_intEverLow = false;
uint32_t s_lastBusMs = 0;
int s_lastCount = 0;
TouchPoint s_last[TouchDriver::kMaxPoints];

void applyMapSetup() {
  if (s_map == kFocalTech) {
    // G_MODE = polling: INT stays low for as long as a finger is down.
    I2CBus::writeReg8(s_addr, 0xA4, 0x00);
  }
}

void transform(TouchPoint &p) {
  int x = p.x, y = p.y;
  if (s_swap) {
    // raw axes are swapped: map the 480 axis onto y
    int t = x;
    x = y * LCD_WIDTH / LCD_HEIGHT;
    y = t * LCD_HEIGHT / LCD_WIDTH;
  }
  if (s_invX) x = LCD_WIDTH - 1 - x;
  if (s_invY) y = LCD_HEIGHT - 1 - y;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x >= LCD_WIDTH) x = LCD_WIDTH - 1;
  if (y >= LCD_HEIGHT) y = LCD_HEIGHT - 1;
  p.x = (int16_t)x;
  p.y = (int16_t)y;
}

bool inRange(int x, int y) {
  int maxX = s_swap ? LCD_HEIGHT : LCD_WIDTH;
  int maxY = s_swap ? LCD_WIDTH : LCD_HEIGHT;
  return x >= 0 && y >= 0 && x < maxX && y < maxY;
}

// returns -1 = invalid frame, else number of points
int readFocal(TouchPoint *pts) {
  uint8_t b[13];
  if (!I2CBus::readRegs(s_addr, 0x02, b, sizeof(b))) return -2;
  int count = b[0] & 0x0F;
  if (count > 5) return -1;
  int n = 0;
  for (int i = 0; i < count && i < TouchDriver::kMaxPoints; ++i) {
    const uint8_t *p = &b[1 + i * 6];
    int x = ((p[0] & 0x0F) << 8) | p[1];
    int y = ((p[2] & 0x0F) << 8) | p[3];
    if (!inRange(x, y)) return -1;
    pts[n].x = (int16_t)x;
    pts[n].y = (int16_t)y;
    pts[n].id = (uint8_t)(p[2] >> 4);
    ++n;
  }
  return n;
}

int readSitronix(TouchPoint *pts) {
  uint8_t b[8];
  if (!I2CBus::readRegs(s_addr, 0x12, b, sizeof(b))) return -2;
  int n = 0;
  for (int i = 0; i < TouchDriver::kMaxPoints; ++i) {
    const uint8_t *p = &b[i * 4];
    if (!(p[0] & 0x80)) continue;
    int x = ((p[0] & 0x70) << 4) | p[1];
    int y = ((p[0] & 0x07) << 8) | p[2];
    if (!inRange(x, y)) return -1;
    pts[n].x = (int16_t)x;
    pts[n].y = (int16_t)y;
    pts[n].id = (uint8_t)i;
    ++n;
  }
  return n;
}

void dumpAndSwitch() {
  uint8_t raw[16] = {0};
  I2CBus::readRegs(s_addr, 0x00, raw, sizeof(raw));
  char line[64];
  int k = 0;
  for (int i = 0; i < 16; ++i) k += snprintf(line + k, sizeof(line) - k, "%02X ", raw[i]);
  log_w("touch: map '%s' rejected after %d invalid reads; regs 00..0F: %s", kMapNames[s_map], TOUCH_INVALID_LIMIT,
        line);
  s_map = (uint8_t)((s_map + 1) % TouchDriver::kMapCount);
  s_invalidRun = 0;
  s_validated = false;
  ++s_switches;
  applyMapSetup();
  log_w("touch: switching to map '%s'", kMapNames[s_map]);
}
} // namespace

namespace TouchDriver {

void resetPulse() {
  pinMode(TOUCH_INT, INPUT_PULLUP);
  pinMode(TOUCH_RST, OUTPUT);
  digitalWrite(TOUCH_RST, LOW);
  delay(20);
  digitalWrite(TOUCH_RST, HIGH);
  delay(100);
}

bool begin(uint8_t preferredMap) {
  s_map = preferredMap < kMapCount ? preferredMap : 0;
  if (I2CBus::probe(TOUCH_ADDR_PRIMARY)) {
    s_addr = TOUCH_ADDR_PRIMARY;
  } else if (I2CBus::probe(TOUCH_ADDR_FALLBACK)) {
    s_addr = TOUCH_ADDR_FALLBACK;
  } else {
    s_present = false;
    log_e("touch: no controller at 0x%02X or 0x%02X", TOUCH_ADDR_PRIMARY, TOUCH_ADDR_FALLBACK);
    return false;
  }
  s_present = true;
  applyMapSetup();
  char id[96];
  chipIdString(id, sizeof(id));
  log_i("touch: addr 0x%02X map '%s' id %s", s_addr, kMapNames[s_map], id);
  return true;
}

bool present() { return s_present; }
uint8_t address() { return s_addr; }
uint8_t mapIndex() { return s_map; }
const char *mapName(uint8_t idx) { return idx < kMapCount ? kMapNames[idx] : "?"; }

void setTransform(bool swapXY, bool invertX, bool invertY) {
  s_swap = swapXY;
  s_invX = invertX;
  s_invY = invertY;
}

void getTransform(bool &swapXY, bool &invertX, bool &invertY) {
  swapXY = s_swap;
  invertX = s_invX;
  invertY = s_invY;
}

bool intAsserted() { return digitalRead(TOUCH_INT) == LOW; }

int read(TouchPoint *pts) {
  if (!s_present) return 0;
  bool asserted = intAsserted();
  if (asserted) s_intEverLow = true;
  uint32_t now = millis();
  if (!asserted && s_lastCount == 0 && (now - s_lastBusMs) < 50) return 0;
  s_lastBusMs = now;
  ++s_reads;
  TouchPoint raw[kMaxPoints];
  int n = (s_map == kFocalTech) ? readFocal(raw) : readSitronix(raw);
  if (n == -2) return s_lastCount; // bus busy/timeout: keep previous state for this poll
  bool invalid = (n < 0) || (asserted && n == 0 && !s_validated);
  if (invalid) {
    ++s_invalid;
    if (++s_invalidRun >= TOUCH_INVALID_LIMIT) dumpAndSwitch();
    s_lastCount = 0;
    return 0;
  }
  if (n > 0) {
    s_invalidRun = 0;
    if (!s_validated) {
      s_validated = true;
      s_mapChanged = true;
    }
  }
  for (int i = 0; i < n; ++i) {
    transform(raw[i]);
    pts[i] = raw[i];
    s_last[i] = raw[i];
  }
  s_lastCount = n;
  return n;
}

int lastPoints(TouchPoint *pts) {
  for (int i = 0; i < s_lastCount; ++i) pts[i] = s_last[i];
  return s_lastCount;
}

bool mapValidated() { return s_validated; }

bool consumeMapChanged(uint8_t &newMap) {
  if (!s_mapChanged) return false;
  s_mapChanged = false;
  newMap = s_map;
  return true;
}

int chipIdString(char *out, int cap) {
  if (!s_present) return snprintf(out, cap, "not detected");
  if (s_map == kFocalTech) {
    uint8_t a3 = 0, a8 = 0, a6 = 0;
    I2CBus::readReg8(s_addr, 0xA3, a3);
    I2CBus::readReg8(s_addr, 0xA8, a8);
    I2CBus::readReg8(s_addr, 0xA6, a6);
    return snprintf(out, cap, "A3=%02X A8=%02X A6=%02X", a3, a8, a6);
  }
  uint8_t r[7] = {0};
  I2CBus::readRegs(s_addr, 0x00, r, sizeof(r));
  int xres = ((r[4] & 0x70) << 4) | r[5];
  int yres = ((r[4] & 0x07) << 8) | r[6];
  return snprintf(out, cap, "FW=%02X ST=%02X RES=%dx%d", r[0], r[1], xres, yres);
}

bool rawDump(uint8_t startReg, uint8_t *buf16) { return I2CBus::readRegs(s_addr, startReg, buf16, 16); }

uint32_t readCount() { return s_reads; }
uint32_t invalidCount() { return s_invalid; }
uint32_t mapSwitches() { return s_switches; }
bool intEverLow() { return s_intEverLow; }

} // namespace TouchDriver
