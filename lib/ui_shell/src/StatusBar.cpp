#include "StatusBar.h"

#include <stdio.h>
#include <string.h>

#include "ControlCenter.h"
#include "Power.h"
#include "Settings.h"
#include "SipService.h"
#include "SystemState.h"
#include "Theme.h"
#include "TimeService.h"

namespace {
lv_obj_t *s_bar = nullptr;
lv_obj_t *s_time = nullptr;
lv_obj_t *s_alarm = nullptr;
lv_obj_t *s_badge = nullptr;
lv_obj_t *s_spin = nullptr;
lv_obj_t *s_sd = nullptr;
lv_obj_t *s_wifi[4] = {nullptr};
lv_obj_t *s_wifiBox = nullptr;
lv_obj_t *s_media = nullptr; // note glyph while music plays, REC while recording
lv_obj_t *s_timer = nullptr; // countdown while the Clock timer runs
lv_obj_t *s_call = nullptr;  // handset while an internet (SIP) call rings or runs
lv_obj_t *s_cam = nullptr;   // camera while a camera node is connected
uint32_t s_lastTimer = 0xFFFFFFFFu;
lv_obj_t *s_batt = nullptr;
lv_obj_t *s_pct = nullptr;
char s_lastTime[12] = "";
int s_lastBars = -2;
int s_lastBadge = -1;
int s_lastPct = -1;
int s_lastFlags = -1;
lv_point_t s_pressPt = {0, 0};
bool s_pulled = false;

int barsFor(const SystemStateData &d) {
  if (!d.wifiConnected) return -1;
  if (d.rssi >= -55) return 4;
  if (d.rssi >= -67) return 3;
  if (d.rssi >= -75) return 2;
  if (d.rssi >= -85) return 1;
  return 0;
}

const char *battSymbol(uint8_t pct, bool usb) {
  if (usb) return LV_SYMBOL_CHARGE;
  if (pct > 80) return LV_SYMBOL_BATTERY_FULL;
  if (pct > 55) return LV_SYMBOL_BATTERY_3;
  if (pct > 30) return LV_SYMBOL_BATTERY_2;
  if (pct > 10) return LV_SYMBOL_BATTERY_1;
  return LV_SYMBOL_BATTERY_EMPTY;
}

void update(bool force) {
  SystemStateData d = SystemState::snapshot();
  SysSettings st = Settings::get();
  char t[12];
  if (TimeService::valid()) TimeService::formatClockNow(t, sizeof(t), st.h24);
  else strlcpy(t, "--:--", sizeof(t));
  if (force || strcmp(t, s_lastTime)) {
    strlcpy(s_lastTime, t, sizeof(s_lastTime));
    lv_label_set_text(s_time, t);
  }
  int flags = (d.alarmEnabled ? 1 : 0) | (((d.netBusy || !d.timeSynced) && d.wifiConnected) || d.wifiConnecting ? 2 : 0) |
              (d.sdMounted ? 4 : 0) | (d.dnd ? 8 : 0) | (d.musicPlaying ? 16 : 0) | (d.recording ? 32 : 0) |
              (SipService::busy() ? 64 : 0) | (d.camConnected ? 128 : 0);
  if (force || flags != s_lastFlags) {
    s_lastFlags = flags;
    if (flags & 1) lv_obj_clear_flag(s_alarm, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_alarm, LV_OBJ_FLAG_HIDDEN);
    if (flags & 2) lv_obj_clear_flag(s_spin, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_spin, LV_OBJ_FLAG_HIDDEN);
    if (flags & 4) lv_obj_clear_flag(s_sd, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_sd, LV_OBJ_FLAG_HIDDEN);
    if (flags & 48) {
      lv_label_set_text(s_media, (flags & 32) ? "REC" : LV_SYMBOL_AUDIO);
      lv_obj_set_style_text_color(s_media, (flags & 32) ? Theme::pal().error : Theme::pal().accent, 0);
      lv_obj_clear_flag(s_media, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_media, LV_OBJ_FLAG_HIDDEN);
    }
    if (flags & 64) lv_obj_clear_flag(s_call, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_call, LV_OBJ_FLAG_HIDDEN);
    if (flags & 128) lv_obj_clear_flag(s_cam, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_cam, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_alarm, (flags & 8) ? LV_SYMBOL_BELL " " LV_SYMBOL_MUTE : LV_SYMBOL_BELL);
    if ((flags & 8) && !(flags & 1)) {
      lv_label_set_text(s_alarm, LV_SYMBOL_MUTE);
      lv_obj_clear_flag(s_alarm, LV_OBJ_FLAG_HIDDEN);
    }
  }
  uint32_t rem = d.timerRunning ? CountdownTimer::remainingSeconds() : 0xFFFFFFFEu;
  if (force || rem != s_lastTimer) {
    s_lastTimer = rem;
    if (d.timerRunning) {
      lv_label_set_text_fmt(s_timer, "%lu:%02lu", (unsigned long)(rem / 60), (unsigned long)(rem % 60));
      lv_obj_set_style_text_color(s_timer, CountdownTimer::paused() ? Theme::pal().muted : Theme::pal().accent, 0);
      lv_obj_clear_flag(s_timer, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_timer, LV_OBJ_FLAG_HIDDEN);
    }
  }
  int badge = d.unreadMsgs + d.unreadMail + d.firedReminders + d.missedCalls;
  if (force || badge != s_lastBadge) {
    s_lastBadge = badge;
    if (badge > 0) {
      lv_label_set_text_fmt(s_badge, "%d", badge > 99 ? 99 : badge);
      lv_obj_clear_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
    }
  }
  int bars = barsFor(d);
  if (!d.wifiEnabled) bars = -2;
  if (force || bars != s_lastBars) {
    s_lastBars = bars;
    const Palette &p = Theme::pal();
    for (int i = 0; i < 4; ++i) {
      bool on = bars > i;
      lv_obj_set_style_bg_opa(s_wifi[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
      lv_obj_set_style_bg_color(s_wifi[i], p.text, 0);
      lv_obj_set_style_border_color(s_wifi[i], bars == -2 ? p.divider : p.muted, 0);
      lv_obj_set_style_border_width(s_wifi[i], on ? 0 : 1, 0);
    }
  }
  int pct = d.batteryPct | (d.usbPower ? 0x100 : 0);
  if (force || pct != s_lastPct) {
    s_lastPct = pct;
    lv_label_set_text(s_batt, battSymbol(d.batteryPct, d.usbPower));
    lv_label_set_text_fmt(s_pct, "%u%%", d.batteryPct);
    const Palette &p = Theme::pal();
    lv_obj_set_style_text_color(s_batt, (!d.usbPower && d.batteryPct <= 15) ? p.error : p.text, 0);
  }
}

void onPress(lv_event_t *e) {
  lv_indev_t *in = lv_indev_get_act();
  if (!in) return;
  lv_event_code_t code = lv_event_get_code(e);
  lv_point_t p;
  lv_indev_get_point(in, &p);
  if (code == LV_EVENT_PRESSED) {
    s_pressPt = p;
    s_pulled = false;
  } else if (code == LV_EVENT_PRESSING && !s_pulled && p.y - s_pressPt.y > 24) {
    s_pulled = true;
    lv_indev_wait_release(in);
    ControlCenter::open();
  }
}
} // namespace

namespace StatusBar {

void begin() {
  s_bar = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_bar);
  lv_obj_add_style(s_bar, Theme::screen(), 0);
  lv_obj_set_size(s_bar, 320, 28);
  lv_obj_set_pos(s_bar, 0, 0);
  lv_obj_set_style_pad_hor(s_bar, 12, 0);
  lv_obj_clear_flag(s_bar, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_text_font(s_bar, Theme::font14(), 0);

  s_time = lv_label_create(s_bar);
  lv_obj_align(s_time, LV_ALIGN_LEFT_MID, 0, 0);
  s_alarm = lv_label_create(s_bar);
  lv_obj_add_style(s_alarm, Theme::muted(), 0);
  lv_obj_set_style_text_font(s_alarm, Theme::font12(), 0);
  lv_obj_align(s_alarm, LV_ALIGN_LEFT_MID, 50, 0);
  s_badge = lv_label_create(s_bar);
  lv_obj_add_style(s_badge, Theme::accent(), 0);
  lv_obj_set_style_radius(s_badge, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_text_font(s_badge, Theme::font12(), 0);
  lv_obj_set_style_pad_hor(s_badge, 5, 0);
  lv_obj_set_style_min_width(s_badge, 16, 0);
  lv_obj_set_style_text_align(s_badge, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_badge, LV_ALIGN_LEFT_MID, 82, 0);

  // right cluster
  lv_obj_t *right = lv_obj_create(s_bar);
  lv_obj_remove_style_all(right);
  lv_obj_set_size(right, LV_SIZE_CONTENT, 28);
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(right, 7, 0);
  lv_obj_clear_flag(right, LV_OBJ_FLAG_CLICKABLE);
  s_spin = lv_spinner_create(right, 1000, 60);
  lv_obj_set_size(s_spin, 14, 14);
  lv_obj_set_style_arc_width(s_spin, 2, LV_PART_MAIN);
  lv_obj_set_style_arc_width(s_spin, 2, LV_PART_INDICATOR);
  lv_obj_add_style(s_spin, Theme::divider(), LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_spin, Theme::pal().divider, LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_spin, Theme::pal().accent, LV_PART_INDICATOR);
  s_call = lv_label_create(right);
  lv_obj_set_style_text_font(s_call, Theme::font12(), 0);
  lv_label_set_text(s_call, LV_SYMBOL_CALL);
  lv_obj_add_flag(s_call, LV_OBJ_FLAG_HIDDEN);
  s_cam = lv_label_create(right);
  lv_obj_set_style_text_font(s_cam, Theme::font12(), 0);
  lv_obj_add_style(s_cam, Theme::muted(), 0);
  lv_label_set_text(s_cam, LV_SYMBOL_VIDEO);
  lv_obj_add_flag(s_cam, LV_OBJ_FLAG_HIDDEN);
  s_media = lv_label_create(right);
  lv_obj_set_style_text_font(s_media, Theme::font12(), 0);
  lv_label_set_text(s_media, LV_SYMBOL_AUDIO);
  lv_obj_add_flag(s_media, LV_OBJ_FLAG_HIDDEN);
  s_timer = lv_label_create(right);
  lv_obj_set_style_text_font(s_timer, Theme::font12(), 0);
  lv_obj_add_flag(s_timer, LV_OBJ_FLAG_HIDDEN);
  s_sd = lv_label_create(right);
  lv_obj_set_style_text_font(s_sd, Theme::font12(), 0);
  lv_obj_add_style(s_sd, Theme::muted(), 0);
  lv_label_set_text(s_sd, LV_SYMBOL_SD_CARD);
  s_wifiBox = lv_obj_create(right);
  lv_obj_remove_style_all(s_wifiBox);
  lv_obj_set_size(s_wifiBox, 20, 14);
  for (int i = 0; i < 4; ++i) {
    s_wifi[i] = lv_obj_create(s_wifiBox);
    lv_obj_remove_style_all(s_wifi[i]);
    lv_obj_set_size(s_wifi[i], 3, 5 + i * 3);
    lv_obj_set_style_radius(s_wifi[i], 1, 0);
    lv_obj_align(s_wifi[i], LV_ALIGN_BOTTOM_LEFT, i * 5, 0);
  }
  lv_obj_set_style_text_color(s_call, Theme::pal().success, 0);
  s_batt = lv_label_create(right);
  s_pct = lv_label_create(right);
  lv_obj_set_style_text_font(s_pct, Theme::font12(), 0);

  lv_obj_add_event_cb(s_bar, onPress, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(s_bar, onPress, LV_EVENT_PRESSING, nullptr);
  update(true);
  lv_timer_create([](lv_timer_t *) {
    if (s_bar && !lv_obj_has_flag(s_bar, LV_OBJ_FLAG_HIDDEN)) update(false);
  }, 500, nullptr);
}

void setVisible(bool on) {
  if (on) lv_obj_clear_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
}

void refresh() {
  if (!s_bar) return;
  lv_obj_set_style_arc_color(s_spin, Theme::pal().divider, LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_spin, Theme::pal().accent, LV_PART_INDICATOR);
  lv_obj_set_style_text_color(s_call, Theme::pal().success, 0);
  update(true);
}

lv_obj_t *obj() { return s_bar; }

} // namespace StatusBar
