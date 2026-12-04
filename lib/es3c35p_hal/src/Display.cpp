#include "Display.h"

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Arduino_ST77922.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>

#include "TouchDriver.h"
#include "board_pins.h"
#include "lv_mem_psram.h"

extern "C" {
void *lv_psram_malloc(size_t size) { return heap_caps_malloc(size ? size : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void lv_psram_free(void *p) { heap_caps_free(p); }
void *lv_psram_realloc(void *p, size_t size) {
  return heap_caps_realloc(p, size ? size : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
}

namespace {
constexpr int kBufLines = 120;
Arduino_DataBus *s_bus = nullptr;
Arduino_ST77922 *s_gfx = nullptr;
bool s_swap = true;
uint8_t s_variant = 0;

lv_disp_draw_buf_t s_drawBuf;
lv_disp_drv_t s_dispDrv;
lv_indev_drv_t s_indevDrv;
lv_indev_t *s_indev = nullptr;

// stats
volatile uint32_t s_lastFlushUs = 0;
volatile uint32_t s_maxFlushUs = 0;
volatile int64_t s_frameDoneUs = 0;
volatile uint32_t s_frames = 0;
uint32_t s_fps = 0;
uint32_t s_fpsWindowStart = 0;
uint32_t s_fpsFramesAtStart = 0;
bool s_firstFrame = false;

// backlight
uint8_t s_bl = 0;
uint8_t s_blFrom = 0, s_blTo = 0;
uint32_t s_blStart = 0, s_blDur = 0;
bool s_blFading = false;

// touch
volatile int64_t s_pressUs = 0;
volatile uint32_t s_touchMs = 0;
bool s_wasPressed = false;
volatile bool s_screenOff = false;
bool s_swallow = false;
volatile bool s_wakeReq = false;
lv_coord_t s_lastX = 0, s_lastY = 0;

void writeBacklight(uint8_t pct) {
  uint32_t duty = (uint32_t)pct * ((1u << LCD_BL_RES_BITS) - 1) / 100u;
  ledcWrite(LCD_BL, duty);
  s_bl = pct;
}

void flushCb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *color_p) {
  int64_t t0 = esp_timer_get_time();
  int16_t w = (int16_t)(a->x2 - a->x1 + 1);
  int16_t h = (int16_t)(a->y2 - a->y1 + 1);
  if (s_swap) s_gfx->draw16bitBeRGBBitmap(a->x1, a->y1, reinterpret_cast<uint16_t *>(color_p), w, h);
  else s_gfx->draw16bitRGBBitmap(a->x1, a->y1, reinterpret_cast<uint16_t *>(color_p), w, h);
  int64_t t1 = esp_timer_get_time();
  s_lastFlushUs = (uint32_t)(t1 - t0);
  if (s_lastFlushUs > s_maxFlushUs) s_maxFlushUs = s_lastFlushUs;
  if (lv_disp_flush_is_last(drv)) {
    s_frameDoneUs = t1;
    s_frames = s_frames + 1;
    s_firstFrame = true;
  }
  lv_disp_flush_ready(drv);
}

// ST77922: every flushed area must start at x = 4N and end at x = 4N+3.
void rounderCb(lv_disp_drv_t *, lv_area_t *area) {
  area->x1 &= ~3;
  area->x2 |= 3;
  if (area->x2 > LCD_WIDTH - 1) area->x2 = LCD_WIDTH - 1;
}

void readCb(lv_indev_drv_t *, lv_indev_data_t *data) {
  TouchPoint pts[TouchDriver::kMaxPoints];
  int n = TouchDriver::read(pts);
  if (n > 0) {
    s_touchMs = millis();
    if (!s_wasPressed) s_pressUs = esp_timer_get_time();
    s_wasPressed = true;
    if (s_screenOff || s_swallow) {
      // first touch only wakes the screen: swallow it until release
      s_swallow = true;
      s_wakeReq = true;
      data->point.x = s_lastX;
      data->point.y = s_lastY;
      data->state = LV_INDEV_STATE_REL;
      return;
    }
    s_lastX = pts[0].x;
    s_lastY = pts[0].y;
    data->point.x = s_lastX;
    data->point.y = s_lastY;
    data->state = LV_INDEV_STATE_PR;
  } else {
    s_wasPressed = false;
    s_swallow = false;
    data->point.x = s_lastX;
    data->point.y = s_lastY;
    data->state = LV_INDEV_STATE_REL;
  }
}

void lvLogCb(const char *buf) { Serial.print(buf); }
} // namespace

namespace Display {

bool begin(const Config &cfg) {
  s_swap = cfg.byteSwap;
  s_variant = cfg.initVariant < LCD_INIT_VARIANT_COUNT ? cfg.initVariant : 0;
  s_bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCLK, LCD_D0, LCD_D1, LCD_D2, LCD_D3);
  s_gfx = new Arduino_ST77922(s_bus, s_variant, cfg.invert, cfg.bgr, LCD_WIDTH, LCD_HEIGHT, LCD_COL_OFFSET,
                              LCD_ROW_OFFSET);
  if (!s_gfx->begin(LCD_QSPI_HZ)) {
    log_e("display: panel begin failed");
    return false;
  }
  s_gfx->setRotation(0);
  log_i("display: ST77922 %dx%d QSPI %d Hz, init '%s', invert=%d bgr=%d swap=%d", LCD_WIDTH, LCD_HEIGHT,
        LCD_QSPI_HZ, Arduino_ST77922::variantName(s_variant), cfg.invert, cfg.bgr, cfg.byteSwap);
  return true;
}

void fillRaw(uint16_t rgb565) {
  if (s_gfx) s_gfx->fillScreen(rgb565);
}

void fatal(const char *title, const char *msg) {
  backlightBegin();
  if (s_gfx) {
    s_gfx->fillScreen(0x0000);
    s_gfx->setTextColor(0xFB20);
    s_gfx->setTextSize(3);
    s_gfx->setCursor(12, 40);
    s_gfx->println(title);
    s_gfx->setTextColor(0xFFFF);
    s_gfx->setTextSize(2);
    s_gfx->setCursor(12, 100);
    s_gfx->println(msg);
  }
  writeBacklight(100);
}

bool lvglBegin() {
  lv_init();
  lv_log_register_print_cb(lvLogCb);
  const size_t px = (size_t)LCD_WIDTH * kBufLines;
  auto *b1 = static_cast<lv_color_t *>(heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  auto *b2 = static_cast<lv_color_t *>(heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!b1 || !b2) {
    log_e("display: draw buffer allocation failed");
    return false;
  }
  lv_disp_draw_buf_init(&s_drawBuf, b1, b2, px);
  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = LCD_WIDTH;
  s_dispDrv.ver_res = LCD_HEIGHT;
  s_dispDrv.flush_cb = flushCb;
  s_dispDrv.rounder_cb = rounderCb;
  s_dispDrv.draw_buf = &s_drawBuf;
  s_dispDrv.full_refresh = 0;
  lv_disp_drv_register(&s_dispDrv);

  lv_indev_drv_init(&s_indevDrv);
  s_indevDrv.type = LV_INDEV_TYPE_POINTER;
  s_indevDrv.read_cb = readCb;
  s_indev = lv_indev_drv_register(&s_indevDrv);
  return true;
}

lv_indev_t *touchIndev() { return s_indev; }

void backlightBegin() {
  static bool attached = false;
  if (!attached) {
    ledcAttach(LCD_BL, LCD_BL_FREQ_HZ, LCD_BL_RES_BITS);
    attached = true;
  }
  writeBacklight(0);
}

void setBacklight(uint8_t pct) {
  s_blFading = false;
  writeBacklight(pct > 100 ? 100 : pct);
}

void fadeBacklight(uint8_t pct, uint32_t ms) {
  s_blFrom = s_bl;
  s_blTo = pct > 100 ? 100 : pct;
  s_blStart = millis();
  s_blDur = ms ? ms : 1;
  s_blFading = true;
}

uint8_t backlight() { return s_bl; }

void tick(uint32_t now) {
  if (s_blFading) {
    uint32_t el = now - s_blStart;
    if (el >= s_blDur) {
      s_blFading = false;
      writeBacklight(s_blTo);
    } else {
      int v = s_blFrom + (int)((int32_t)(s_blTo - s_blFrom) * (int32_t)el / (int32_t)s_blDur);
      if (v != s_bl) writeBacklight((uint8_t)v);
    }
  }
  if (now - s_fpsWindowStart >= 1000) {
    uint32_t f = s_frames;
    s_fps = (f - s_fpsFramesAtStart) * 1000u / (now - s_fpsWindowStart);
    s_fpsFramesAtStart = f;
    s_fpsWindowStart = now;
  }
}

bool firstFrameFlushed() { return s_firstFrame; }

void setInvert(bool on) {
  if (s_gfx) s_gfx->setInversionOn(on);
}
bool invert() { return s_gfx ? s_gfx->inversionOn() : (LCD_INVERT != 0); }
void setBGR(bool on) {
  if (s_gfx) s_gfx->setBGR(on);
}
bool bgr() { return s_gfx ? s_gfx->bgr() : LCD_BGR; }
void setByteSwap(bool on) { s_swap = on; }
bool byteSwap() { return s_swap; }
uint8_t initVariant() { return s_variant; }
const char *initVariantName(uint8_t v) { return Arduino_ST77922::variantName(v); }

uint32_t fps() { return s_fps; }
uint32_t lastFlushUs() { return s_lastFlushUs; }
uint32_t maxFlushUs() { return s_maxFlushUs; }
int64_t lastFrameDoneUs() { return s_frameDoneUs; }
uint32_t frameCount() { return s_frames; }

int64_t lastPressUs() { return s_pressUs; }
uint32_t lastTouchMs() { return s_touchMs; }
void setScreenOff(bool off) { s_screenOff = off; }
bool screenOff() { return s_screenOff; }
bool consumeWakeRequest() {
  if (!s_wakeReq) return false;
  s_wakeReq = false;
  return true;
}

} // namespace Display
