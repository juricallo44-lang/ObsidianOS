#include "CompassApp.h"

#include <math.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "I2CBus.h"
#include "Settings.h"
#include "Toast.h"
#include "os_logic/geo.h"

// Mounting of an optional external magnetometer on the expansion header. The
// Live tab shows raw X/Y/Z so the right values can be found on the device.
#ifndef COMPASS_MAG_ROTATION_DEG
#define COMPASS_MAG_ROTATION_DEG 0 // added to the computed heading
#endif
#ifndef COMPASS_MAG_MIRROR
#define COMPASS_MAG_MIRROR 0 // 1 when the module is mounted upside down
#endif

namespace {
constexpr uint8_t kQmcAddr = 0x0D;
constexpr uint8_t kHmcAddr = 0x1E;
constexpr lv_coord_t kDial = 220;
constexpr uint32_t kCalMs = 15000;
constexpr float kNoCoord = 999.0f;
const char *const kDeg = "\xC2\xB0";

enum Mode : int { Manual = 0, Target = 1, Live = 2 };
enum class Sensor : uint8_t { None, Qmc, Hmc };

double wrap360(double a) {
  a = fmod(a, 360.0);
  return a < 0 ? a + 360.0 : a;
}
double wrap180(double a) { // (-180, 180]
  a = wrap360(a);
  return a > 180.0 ? a - 360.0 : a;
}

class CompassApp : public AppBase {
public:
  AppId id() const override { return AppId::Compass; }
  const char *title() const override { return "Compass"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    detectSensor();
    heading_ = Settings::getFloat("compass", "hdg", 0.0f);
    offX_ = Settings::getFloat("compass", "ox", 0.0f);
    offY_ = Settings::getFloat("compass", "oy", 0.0f);
    sclX_ = Settings::getFloat("compass", "sx", 1.0f);
    sclY_ = Settings::getFloat("compass", "sy", 1.0f);
    calibrated_ = Settings::getInt("compass", "cal", 0) != 0;
    pinCount_ = Kit::loadMapPins(pins_, Kit::kMaxMapPins);
    mode_ = sensor_ != Sensor::None ? Live : Manual;

    Ui::header(root, "Compass");
    lv_obj_t *body = Ui::body(root);
    lv_obj_set_style_pad_row(body, 6, 0);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    static const char *const kTabs3[] = {"Manual", "Target", "Live"};
    tabs_ = Ui::tabs(body, kTabs3, sensor_ != Sensor::None ? 3 : 2, mode_,
                     [](void *ud, int i) { static_cast<CompassApp *>(ud)->setMode(i); }, this);
    lv_obj_set_width(tabs_, lv_pct(100));
    modeLbl_ = Ui::labelWrap(body, "", Theme::small());
    lv_obj_set_style_text_align(modeLbl_, LV_TEXT_ALIGN_CENTER, 0);

    buildDial(body);

    headLbl_ = Ui::label(body, "", Theme::big());
    devRow_ = Ui::row(body, 6);
    devArrow_ = Ui::label(devRow_, "");
    devLbl_ = Ui::label(devRow_, "");

    buildManualPanel(body);
    buildTargetPanel(body);
    buildLivePanel(body);

    timer_ = lv_timer_create([](lv_timer_t *t) { static_cast<CompassApp *>(t->user_data)->tick(); }, 100, this);
    setMode(mode_);
  }

  void onPause() override {
    if (timer_) lv_timer_pause(timer_);
    Settings::setFloat("compass", "hdg", (float)heading_);
  }

  void onResume() override {
    pinCount_ = Kit::loadMapPins(pins_, Kit::kMaxMapPins); // Maps may have changed them
    fillPinDropdown();
    if (timer_) lv_timer_resume(timer_);
    refresh();
  }

  void onDestroy() override {
    if (timer_) lv_timer_del(timer_);
    timer_ = nullptr;
    Settings::setFloat("compass", "hdg", (float)heading_);
  }

private:
  // ------------------------------------------------------------ sensor
  void detectSensor() {
    if (I2CBus::probe(kQmcAddr)) {
      // QMC5883L: soft reset period, then continuous 200 Hz, 8 G, OSR 512
      if (I2CBus::writeReg8(kQmcAddr, 0x0B, 0x01) && I2CBus::writeReg8(kQmcAddr, 0x09, 0x1D)) sensor_ = Sensor::Qmc;
    } else if (I2CBus::probe(kHmcAddr)) {
      // HMC5883L: 8-sample average 15 Hz, gain 1.3 Ga, continuous
      if (I2CBus::writeReg8(kHmcAddr, 0x00, 0x70) && I2CBus::writeReg8(kHmcAddr, 0x01, 0x20) &&
          I2CBus::writeReg8(kHmcAddr, 0x02, 0x00))
        sensor_ = Sensor::Hmc;
    }
  }

  bool readSensor(int16_t &x, int16_t &y, int16_t &z) {
    uint8_t b[6];
    if (sensor_ == Sensor::Qmc) {
      if (!I2CBus::readRegs(kQmcAddr, 0x00, b, 6)) return false;
      x = (int16_t)(b[0] | (b[1] << 8));
      y = (int16_t)(b[2] | (b[3] << 8));
      z = (int16_t)(b[4] | (b[5] << 8));
      return true;
    }
    if (sensor_ == Sensor::Hmc) {
      if (!I2CBus::readRegs(kHmcAddr, 0x03, b, 6)) return false; // X, Z, Y big-endian
      x = (int16_t)((b[0] << 8) | b[1]);
      z = (int16_t)((b[2] << 8) | b[3]);
      y = (int16_t)((b[4] << 8) | b[5]);
      return true;
    }
    return false;
  }

  bool useSensor() const { return sensor_ != Sensor::None && (mode_ == Live || mode_ == Target); }

  void tick() {
    if (sensor_ == Sensor::None) return;
    int16_t x, y, z;
    if (!readSensor(x, y, z)) {
      ++readErrors_;
      if (mode_ == Live) lv_label_set_text_fmt(rawLbl_, "Sensor read failed (%lu errors)", (unsigned long)readErrors_);
      return;
    }
    rawX_ = x;
    rawY_ = y;
    rawZ_ = z;
    if (calibrating_) calibrateStep(x, y);
    double fx = (x - offX_) * sclX_, fy = (y - offY_) * sclY_;
    if (COMPASS_MAG_MIRROR) fy = -fy;
    double h = wrap360(atan2(fy, fx) * 180.0 / M_PI + COMPASS_MAG_ROTATION_DEG);
    // circular low-pass filter
    double k = 0.25, r = h * M_PI / 180.0;
    filtC_ = filtC_ * (1 - k) + cos(r) * k;
    filtS_ = filtS_ * (1 - k) + sin(r) * k;
    if (useSensor()) {
      heading_ = wrap360(atan2(filtS_, filtC_) * 180.0 / M_PI);
      refresh();
    }
    if (mode_ == Live)
      lv_label_set_text_fmt(rawLbl_, "Raw X %d  Y %d  Z %d\n%s", rawX_, rawY_, rawZ_,
                            calibrated_ ? "Calibrated" : "Not calibrated: run the figure-8 routine");
  }

  // ------------------------------------------------------------ calibration
  void startCalibration() {
    if (sensor_ == Sensor::None || calibrating_) return;
    calibrating_ = true;
    calStart_ = lv_tick_get();
    minX_ = minY_ = 32767;
    maxX_ = maxY_ = -32768;
    lv_obj_clear_flag(calBox_, LV_OBJ_FLAG_HIDDEN);
    Ui::setButtonText(calBtn_, "Calibrating...");
  }

  void calibrateStep(int16_t x, int16_t y) {
    if (x < minX_) minX_ = x;
    if (x > maxX_) maxX_ = x;
    if (y < minY_) minY_ = y;
    if (y > maxY_) maxY_ = y;
    uint32_t el = lv_tick_elaps(calStart_);
    lv_bar_set_value(calBar_, (int32_t)(el * 100 / kCalMs), LV_ANIM_OFF);
    // the dot traces a figure 8 to show the motion
    double t = el / 1000.0 * 2.0;
    lv_obj_set_pos(calDot_, (lv_coord_t)(56 + 50 * cos(t)), (lv_coord_t)(24 + 40 * sin(t) * cos(t)));
    if (el < kCalMs) return;
    calibrating_ = false;
    lv_obj_add_flag(calBox_, LV_OBJ_FLAG_HIDDEN);
    Ui::setButtonText(calBtn_, "Calibrate (figure 8)");
    int rx = maxX_ - minX_, ry = maxY_ - minY_;
    if (rx < 50 || ry < 50) {
      Toast::warning("Not enough motion - try again, rotating the board in a figure 8");
      return;
    }
    offX_ = (maxX_ + minX_) / 2.0f;
    offY_ = (maxY_ + minY_) / 2.0f;
    float avg = (rx + ry) / 2.0f;
    sclX_ = avg / rx;
    sclY_ = avg / ry;
    calibrated_ = true;
    Settings::setFloat("compass", "ox", offX_);
    Settings::setFloat("compass", "oy", offY_);
    Settings::setFloat("compass", "sx", sclX_);
    Settings::setFloat("compass", "sy", sclY_);
    Settings::setInt("compass", "cal", 1);
    Toast::success("Compass calibrated");
  }

  // ------------------------------------------------------------ UI
  void buildDial(lv_obj_t *body) {
    lv_obj_t *wrap = Ui::plain(body);
    lv_obj_set_size(wrap, kDial, kDial + 14);

    // lubber line: fixed marker at the top of the dial
    lv_obj_t *mark = lv_obj_create(wrap);
    lv_obj_remove_style_all(mark);
    lv_obj_set_size(mark, 6, 18);
    lv_obj_set_style_radius(mark, 3, 0);
    lv_obj_set_style_bg_color(mark, Theme::pal().accent, 0);
    lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
    lv_obj_align(mark, LV_ALIGN_TOP_MID, 0, 0);

    const Palette &p = Theme::pal();
    meter_ = lv_meter_create(wrap);
    lv_obj_set_size(meter_, kDial, kDial);
    lv_obj_align(meter_, LV_ALIGN_TOP_MID, 0, 14);
    lv_obj_set_style_bg_color(meter_, p.tile, 0);
    lv_obj_set_style_border_color(meter_, p.tileBorder, 0);
    lv_obj_set_style_border_width(meter_, 2, 0);
    lv_obj_set_style_text_color(meter_, p.text, 0);
    lv_obj_set_style_text_font(meter_, Theme::font14(), 0);
    lv_obj_set_style_pad_all(meter_, 18, 0);
    lv_obj_set_style_size(meter_, 10, LV_PART_INDICATOR); // needle hub
    lv_obj_set_style_bg_color(meter_, p.accent, LV_PART_INDICATOR);
    lv_obj_clear_flag(meter_, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_clear_flag(meter_, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_add_flag(meter_, LV_OBJ_FLAG_CLICKABLE);
    scale_ = lv_meter_add_scale(meter_);
    lv_meter_set_scale_ticks(meter_, scale_, 72, 1, 8, p.muted);
    lv_meter_set_scale_major_ticks(meter_, scale_, 6, 2, 14, p.text, 12);
    needle_ = lv_meter_add_needle_line(meter_, scale_, 4, p.warning, -12);
    KIT_EVENT(meter_, CompassApp, onDialDraw, LV_EVENT_DRAW_PART_BEGIN);
    KIT_EVENT(meter_, CompassApp, onDialPressed, LV_EVENT_PRESSED);
    KIT_EVENT(meter_, CompassApp, onDialPressing, LV_EVENT_PRESSING);
  }

  void buildManualPanel(lv_obj_t *body) {
    manualPanel_ = Ui::plain(body);
    lv_obj_set_width(manualPanel_, lv_pct(100));
    lv_obj_set_height(manualPanel_, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(manualPanel_, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(manualPanel_, 8, 0);
    lockBtn_ = Ui::button(manualPanel_, "Lock bearing", true,
                          [](void *ud) { static_cast<CompassApp *>(ud)->toggleLock(); }, this);
    lv_obj_set_flex_grow(lockBtn_, 1);
    lv_obj_t *n = Ui::button(manualPanel_, "Face north", false,
                             [](void *ud) {
                               CompassApp *self = static_cast<CompassApp *>(ud);
                               self->heading_ = 0;
                               self->refresh();
                             },
                             this);
    lv_obj_set_flex_grow(n, 1);
  }

  void buildTargetPanel(lv_obj_t *body) {
    targetPanel_ = Ui::column(body, 6);
    lv_obj_set_width(targetPanel_, lv_pct(100));
    lv_obj_set_height(targetPanel_, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(targetPanel_, 0, 0);
    lv_obj_clear_flag(targetPanel_, LV_OBJ_FLAG_SCROLLABLE);
    fromLbl_ = Ui::labelWrap(targetPanel_, "", Theme::small());
    pinDrop_ = Ui::dropdown(targetPanel_, "", 0, [](void *ud, int i) {
      CompassApp *self = static_cast<CompassApp *>(ud);
      self->pinSel_ = i;
      self->refresh();
    }, this);
    lv_obj_set_width(pinDrop_, lv_pct(100));
    targetLbl_ = Ui::labelWrap(targetPanel_, "");
    fillPinDropdown();
  }

  void buildLivePanel(lv_obj_t *body) {
    livePanel_ = Ui::column(body, 6);
    lv_obj_set_width(livePanel_, lv_pct(100));
    lv_obj_set_height(livePanel_, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(livePanel_, 0, 0);
    lv_obj_clear_flag(livePanel_, LV_OBJ_FLAG_SCROLLABLE);
    rawLbl_ = Ui::labelWrap(livePanel_, "Waiting for the sensor...", Theme::small());
    calBtn_ = Ui::button(livePanel_, "Calibrate (figure 8)", true,
                         [](void *ud) { static_cast<CompassApp *>(ud)->startCalibration(); }, this);
    lv_obj_set_width(calBtn_, lv_pct(100));
    calBox_ = lv_obj_create(livePanel_);
    lv_obj_remove_style_all(calBox_);
    lv_obj_set_size(calBox_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(calBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(calBox_, 6, 0);
    lv_obj_set_flex_align(calBox_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::labelWrap(calBox_, "Move the board slowly in a figure 8, tilting it through every direction, for 15 s.",
                  Theme::small());
    lv_obj_t *track = lv_obj_create(calBox_);
    lv_obj_remove_style_all(track);
    lv_obj_add_style(track, Theme::tile(), 0);
    lv_obj_set_style_radius(track, 10, 0);
    lv_obj_set_size(track, 124, 60);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_SCROLLABLE);
    calDot_ = lv_obj_create(track);
    lv_obj_remove_style_all(calDot_);
    lv_obj_set_size(calDot_, 12, 12);
    lv_obj_set_style_radius(calDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(calDot_, Theme::pal().accent, 0);
    lv_obj_set_style_bg_opa(calDot_, LV_OPA_COVER, 0);
    calBar_ = Ui::progressBar(calBox_, 240, 8);
    lv_obj_add_flag(calBox_, LV_OBJ_FLAG_HIDDEN);
  }

  void fillPinDropdown() {
    if (!pinDrop_) return;
    if (!pinCount_) {
      lv_dropdown_set_options(pinDrop_, "No pins yet - add some in Maps");
      pinSel_ = -1;
      return;
    }
    char opts[Kit::kMaxMapPins * 33];
    size_t n = 0;
    opts[0] = 0;
    for (int i = 0; i < pinCount_; ++i) {
      int w = snprintf(opts + n, sizeof(opts) - n, "%s%s", i ? "\n" : "", pins_[i].name);
      if (w < 0 || (size_t)w >= sizeof(opts) - n) break;
      n += (size_t)w;
    }
    lv_dropdown_set_options(pinDrop_, opts);
    if (pinSel_ < 0 || pinSel_ >= pinCount_) pinSel_ = 0;
    lv_dropdown_set_selected(pinDrop_, (uint16_t)pinSel_);
  }

  void setMode(int m) {
    if (m == Live && sensor_ == Sensor::None) m = Manual;
    mode_ = m;
    if (mode_ != Manual) locked_ = false;
    Ui::tabsSelect(tabs_, mode_);
    show(manualPanel_, mode_ == Manual);
    show(targetPanel_, mode_ == Target);
    show(livePanel_, mode_ == Live);
    const char *sensorName = sensor_ == Sensor::Qmc ? "QMC5883L at 0x0D" : "HMC5883L at 0x1E";
    switch (mode_) {
    case Manual:
      lv_label_set_text(modeLbl_, sensor_ == Sensor::None
                                      ? "MANUAL mode - no magnetometer found. Drag the dial until N points north."
                                      : "MANUAL mode - drag the dial until N points north.");
      break;
    case Target:
      if (sensor_ != Sensor::None)
        lv_label_set_text_fmt(modeLbl_, "TARGET mode - heading from the %s.", sensorName);
      else
        lv_label_set_text(modeLbl_, "TARGET mode - drag the dial until N points north.");
      break;
    default:
      lv_label_set_text_fmt(modeLbl_, "LIVE mode - heading from the %s.", sensorName);
      break;
    }
    refresh();
  }

  static void show(lv_obj_t *o, bool on) {
    if (on)
      lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
      lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  }

  void toggleLock() {
    locked_ = !locked_;
    lockTarget_ = heading_;
    Ui::setButtonText(lockBtn_, locked_ ? "Unlock" : "Lock bearing");
    refresh();
  }

  // ------------------------------------------------------------ dial input
  double touchAngle() {
    lv_indev_t *in = lv_indev_get_act();
    lv_point_t pt{0, 0};
    if (in) lv_indev_get_point(in, &pt);
    lv_area_t a;
    lv_obj_get_coords(meter_, &a);
    double cx = (a.x1 + a.x2) / 2.0, cy = (a.y1 + a.y2) / 2.0;
    return atan2(pt.y - cy, pt.x - cx) * 180.0 / M_PI;
  }

  void onDialPressed(lv_event_t *) { lastAngle_ = touchAngle(); }

  void onDialPressing(lv_event_t *) {
    double a = touchAngle();
    double d = wrap180(a - lastAngle_);
    lastAngle_ = a;
    if (useSensor()) return; // the sensor drives the dial
    heading_ = wrap360(heading_ - d); // turning the card clockwise lowers the heading at the top
    refresh();
  }

  void onDialDraw(lv_event_t *e) {
    lv_obj_draw_part_dsc_t *d = lv_event_get_draw_part_dsc(e);
    if (!d || d->type != LV_METER_DRAW_PART_TICK || !d->text || !d->label_dsc) return;
    static const char *const kCard[] = {"N", "E", "S", "W"};
    int v = (int)d->value;
    if (v % 90 == 0) {
      snprintf(d->text, 16, "%s", kCard[(v / 90) & 3]);
      d->label_dsc->color = v == 0 ? Theme::pal().accent : Theme::pal().text;
      d->label_dsc->font = Theme::font16();
    } else {
      d->label_dsc->color = Theme::pal().muted;
      d->label_dsc->font = Theme::font12();
    }
  }

  // ------------------------------------------------------------ readouts
  void refresh() {
    // value v sits at angle rotation + v; put the current heading under the marker (270 = top)
    uint32_t rot = (uint32_t)lround(wrap360(270.0 - heading_)) % 360;
    lv_meter_set_scale_range(meter_, scale_, 0, 355, 355, rot);
    int h = (int)lround(heading_) % 360;
    lv_label_set_text_fmt(headLbl_, "%d%s %s", h, kDeg, oslogic::compassPoint16(heading_));

    bool needle = false;
    double target = 0;
    if (mode_ == Manual && locked_) {
      needle = true;
      target = lockTarget_;
    } else if (mode_ == Target) {
      needle = targetBearing(target);
    }
    needle_->opa = needle ? LV_OPA_COVER : LV_OPA_TRANSP;
    lv_meter_set_indicator_value(meter_, needle_, (int32_t)lround(target) % 360);
    lv_obj_invalidate(meter_);

    if (!needle) {
      lv_label_set_text(devArrow_, "");
      lv_label_set_text(devLbl_, mode_ == Manual ? "Lock a bearing to hold a course" : "");
      lv_obj_set_style_text_color(devLbl_, Theme::pal().muted, 0);
      return;
    }
    double dev = wrap180(target - heading_);
    const Palette &p = Theme::pal();
    if (fabs(dev) < 3) {
      lv_label_set_text(devArrow_, LV_SYMBOL_OK);
      lv_label_set_text(devLbl_, "On course");
      lv_obj_set_style_text_color(devArrow_, p.success, 0);
      lv_obj_set_style_text_color(devLbl_, p.success, 0);
    } else {
      lv_label_set_text(devArrow_, dev > 0 ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT);
      lv_label_set_text_fmt(devLbl_, "Turn %d%s %s", (int)lround(fabs(dev)), kDeg, dev > 0 ? "right" : "left");
      lv_color_t c = fabs(dev) > 45 ? p.error : p.warning;
      lv_obj_set_style_text_color(devArrow_, c, 0);
      lv_obj_set_style_text_color(devLbl_, c, 0);
    }
  }

  // Bearing from the saved location (Weather / Maps) to the selected pin.
  bool targetBearing(double &brg) {
    char city[40];
    Settings::getStr("weather", "city", city, sizeof(city), "");
    float lat = Settings::getFloat("weather", "lat", kNoCoord), lon = Settings::getFloat("weather", "lon", kNoCoord);
    if (lat == kNoCoord || lon == kNoCoord) {
      lv_label_set_text(fromLbl_, "No saved location yet. Pick one in Weather, or use \"Weather\" on a place in Maps.");
      lv_label_set_text(targetLbl_, "");
      return false;
    }
    lv_label_set_text_fmt(fromLbl_, "From: %s (your saved location)", city[0] ? city : "saved location");
    if (pinSel_ < 0 || pinSel_ >= pinCount_) {
      lv_label_set_text(targetLbl_, "Long-press the map in Maps to drop a pin, then pick it here.");
      return false;
    }
    const Kit::MapPin &pin = pins_[pinSel_];
    brg = oslogic::initialBearingDeg(lat, lon, pin.lat, pin.lon);
    double km = oslogic::haversineKm(lat, lon, pin.lat, pin.lon);
    char dist[32];
    if (km < 100)
      snprintf(dist, sizeof(dist), "%.1f km (%.1f mi)", km, km * 0.621371);
    else
      snprintf(dist, sizeof(dist), "%.0f km (%.0f mi)", km, km * 0.621371);
    lv_label_set_text_fmt(targetLbl_, "%s: %s, bearing %d%s %s", pin.name, dist, (int)lround(brg) % 360, kDeg,
                          oslogic::compassPoint16(brg));
    return true;
  }

  // state
  Sensor sensor_ = Sensor::None;
  int mode_ = Manual;
  double heading_ = 0;
  bool locked_ = false;
  double lockTarget_ = 0;
  double lastAngle_ = 0;
  double filtC_ = 1, filtS_ = 0;
  int16_t rawX_ = 0, rawY_ = 0, rawZ_ = 0;
  uint32_t readErrors_ = 0;
  float offX_ = 0, offY_ = 0, sclX_ = 1, sclY_ = 1;
  bool calibrated_ = false, calibrating_ = false;
  uint32_t calStart_ = 0;
  int16_t minX_ = 0, maxX_ = 0, minY_ = 0, maxY_ = 0;
  Kit::MapPin pins_[Kit::kMaxMapPins];
  int pinCount_ = 0, pinSel_ = 0;

  // widgets
  lv_timer_t *timer_ = nullptr;
  lv_obj_t *tabs_ = nullptr, *modeLbl_ = nullptr, *meter_ = nullptr, *headLbl_ = nullptr;
  lv_meter_scale_t *scale_ = nullptr;
  lv_meter_indicator_t *needle_ = nullptr;
  lv_obj_t *devRow_ = nullptr, *devArrow_ = nullptr, *devLbl_ = nullptr;
  lv_obj_t *manualPanel_ = nullptr, *lockBtn_ = nullptr;
  lv_obj_t *targetPanel_ = nullptr, *fromLbl_ = nullptr, *pinDrop_ = nullptr, *targetLbl_ = nullptr;
  lv_obj_t *livePanel_ = nullptr, *rawLbl_ = nullptr, *calBtn_ = nullptr, *calBox_ = nullptr, *calDot_ = nullptr,
           *calBar_ = nullptr;
};
} // namespace

AppBase *createCompassApp() { return new (std::nothrow) CompassApp(); }
