#include "Overlays.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#include "AudioService.h"
#include "ChatService.h"
#include "Display.h"
#include "LedService.h"
#include "MessageStores.h"
#include "Power.h"
#include "Settings.h"
#include "SipService.h"
#include "Stores.h"
#include "Theme.h"
#include "TimeService.h"
#include "Toast.h"
#include "VectorIcons.h"
#include "Widgets.h"

namespace {
enum class Kind : uint8_t { None, Alarm, Timer, Call, SipCall };
Kind s_kind = Kind::None;
lv_obj_t *s_root = nullptr;
lv_obj_t *s_clock = nullptr;
lv_timer_t *s_tick = nullptr;
int s_alarmIdx = -1;
void (*s_onAccepted)(bool sip) = nullptr;

void stopFeedback() {
  AudioService::stop();
  LedService::clear(LedService::Layer::Alarm);
  LedService::clear(LedService::Layer::Call);
}

void close() {
  if (s_tick) {
    lv_timer_del(s_tick);
    s_tick = nullptr;
  }
  if (s_root) {
    lv_obj_del_async(s_root);
    s_root = nullptr;
  }
  if (s_kind != Kind::None) Power::keepAwake(false);
  s_kind = Kind::None;
  s_clock = nullptr;
  Display::fadeBacklight(Settings::get().bright, 300);
}

void updateClock(lv_timer_t *) {
  if (!s_clock) return;
  char c[12];
  if (TimeService::valid()) TimeService::formatClockNow(c, sizeof(c), Settings::get().h24);
  else strlcpy(c, "--:--", sizeof(c));
  lv_label_set_text(s_clock, c);
}

void pulse(lv_obj_t *ring) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, ring);
  lv_anim_set_values(&a, 120, 170);
  lv_anim_set_time(&a, 700);
  lv_anim_set_playback_time(&a, 700);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_set_exec_cb(&a, [](void *o, int32_t v) {
    lv_obj_t *r = static_cast<lv_obj_t *>(o);
    lv_obj_set_size(r, (lv_coord_t)v, (lv_coord_t)v);
    lv_obj_set_style_bg_opa(r, (lv_opa_t)(255 - (v - 120) * 4), 0);
  });
  lv_anim_start(&a);
}

lv_obj_t *bigButton(lv_obj_t *parent, const char *text, bool accent, lv_event_cb_t cb) {
  lv_obj_t *b = lv_btn_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_add_style(b, accent ? Theme::accent() : Theme::tile(), 0);
  lv_obj_add_style(b, accent ? Theme::accentPressed() : Theme::tilePressed(), LV_STATE_PRESSED);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_size(b, 136, 56);
  lv_obj_t *l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_font(l, Theme::font16(), 0);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  return b;
}

// Common frame: full screen, theme background, ring + icon + title + clock.
lv_obj_t *frame(IconId icon, const char *title, const char *subtitle, bool accentRing) {
  if (s_root) close();
  Power::keepAwake(true);
  Display::setScreenOff(false);
  Display::setBacklight(100);
  s_root = lv_obj_create(lv_layer_sys());
  lv_obj_remove_style_all(s_root);
  lv_obj_add_style(s_root, Theme::screen(), 0);
  lv_obj_set_size(s_root, 320, 480);
  lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

  s_clock = lv_label_create(s_root);
  lv_obj_add_style(s_clock, Theme::huge(), 0);
  lv_obj_align(s_clock, LV_ALIGN_TOP_MID, 0, 40);
  updateClock(nullptr);
  s_tick = lv_timer_create(updateClock, 1000, nullptr);

  lv_obj_t *holder = Ui::plain(s_root);
  lv_obj_set_size(holder, 180, 180);
  lv_obj_align(holder, LV_ALIGN_TOP_MID, 0, 120);
  lv_obj_t *ring = lv_obj_create(holder);
  lv_obj_remove_style_all(ring);
  lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(ring, accentRing ? Theme::pal().accent : Theme::pal().success, 0);
  lv_obj_set_style_bg_opa(ring, LV_OPA_50, 0);
  lv_obj_set_size(ring, 120, 120);
  lv_obj_center(ring);
  lv_obj_set_align(ring, LV_ALIGN_CENTER);
  pulse(ring);
  lv_obj_t *disc = lv_obj_create(holder);
  lv_obj_remove_style_all(disc);
  lv_obj_add_style(disc, accentRing ? Theme::accent() : Theme::tile(), 0);
  lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_size(disc, 104, 104);
  lv_obj_center(disc);
  lv_obj_t *ic = VectorIcons::create(disc, icon, 52, accentRing ? Theme::iconInk() : Theme::iconText());
  lv_obj_center(ic);

  lv_obj_t *t = lv_label_create(s_root);
  lv_obj_add_style(t, Theme::big(), 0);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_set_width(t, 290);
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(t, title);
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 310);
  if (subtitle) {
    lv_obj_t *s = lv_label_create(s_root);
    lv_obj_add_style(s, Theme::muted(), 0);
    lv_label_set_text(s, subtitle);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 350);
  }
  return s_root;
}

void snoozeCb(lv_event_t *) {
  stopFeedback();
  if (s_alarmIdx >= 0) AlarmStore::snooze(s_alarmIdx);
  Alarm items[AlarmStore::kMax];
  int n = AlarmStore::list(items);
  close();
  if (s_alarmIdx >= 0 && s_alarmIdx < n) {
    char buf[48];
    snprintf(buf, sizeof(buf), "Snoozed for %u min", (unsigned)items[s_alarmIdx].snooze);
    Toast::info(buf);
  }
}

void dismissCb(lv_event_t *) {
  stopFeedback();
  if (s_alarmIdx >= 0) AlarmStore::dismiss(s_alarmIdx);
  close();
}

void timerOkCb(lv_event_t *) {
  stopFeedback();
  close();
}

void timerRestartCb(lv_event_t *) {
  stopFeedback();
  uint32_t total = CountdownTimer::totalSeconds();
  close();
  if (total) CountdownTimer::start(total);
}

void acceptCb(lv_event_t *) {
  stopFeedback();
  ChatService::accept();
  close();
  if (s_onAccepted) s_onAccepted(false);
}

void declineCb(lv_event_t *) {
  stopFeedback();
  ChatService::decline();
  close();
}

void sipAcceptCb(lv_event_t *) {
  stopFeedback();
  SipService::answer();
  close();
  if (s_onAccepted) s_onAccepted(true);
}

void sipDeclineCb(lv_event_t *) {
  stopFeedback();
  SipService::decline();
  close();
}

void callButtons(lv_event_cb_t decline, lv_event_cb_t accept) {
  lv_obj_t *dc = bigButton(s_root, LV_SYMBOL_CLOSE " Decline", false, decline);
  lv_obj_set_style_bg_color(dc, Theme::pal().error, 0);
  lv_obj_set_style_text_color(dc, lv_color_white(), 0);
  lv_obj_align(dc, LV_ALIGN_BOTTOM_LEFT, 16, -40);
  lv_obj_t *ac = bigButton(s_root, LV_SYMBOL_CALL " Accept", true, accept);
  lv_obj_set_style_bg_color(ac, Theme::pal().success, 0);
  lv_obj_align(ac, LV_ALIGN_BOTTOM_RIGHT, -16, -40);
}
} // namespace

namespace Overlays {

void showAlarm(int alarmIdx, const char *label) {
  if (s_kind == Kind::Call || s_kind == Kind::SipCall) return; // an active call wins; the daemon keeps the tone looping
  s_alarmIdx = alarmIdx;
  frame(IconId::Clock, label && label[0] ? label : "Alarm", "Alarm", true);
  s_kind = Kind::Alarm;
  lv_obj_t *sn = bigButton(s_root, "Snooze", false, snoozeCb);
  lv_obj_align(sn, LV_ALIGN_BOTTOM_LEFT, 16, -40);
  lv_obj_t *ds = bigButton(s_root, "Dismiss", true, dismissCb);
  lv_obj_align(ds, LV_ALIGN_BOTTOM_RIGHT, -16, -40);
}

void showTimerDone() {
  if (s_kind == Kind::Call || s_kind == Kind::SipCall || s_kind == Kind::Alarm) return;
  frame(IconId::Clock, "Time's up", "Countdown finished", true);
  s_kind = Kind::Timer;
  lv_obj_t *rs = bigButton(s_root, LV_SYMBOL_REFRESH " Again", false, timerRestartCb);
  lv_obj_align(rs, LV_ALIGN_BOTTOM_LEFT, 16, -40);
  lv_obj_t *ok = bigButton(s_root, "Stop", true, timerOkCb);
  lv_obj_align(ok, LV_ALIGN_BOTTOM_RIGHT, -16, -40);
}

void showIncomingCall(const uint8_t mac[6], const char *nick) {
  char name[48];
  Contact c;
  if (ContactsStore::findByMac(mac, c)) strlcpy(name, c.name, sizeof(name));
  else if (nick && nick[0]) strlcpy(name, nick, sizeof(name));
  else macToStr(mac, name);
  if (s_kind == Kind::Alarm) stopFeedback();
  frame(IconId::Phone, name, "Intercom call", false);
  s_kind = Kind::Call;
  AudioService::loopSequence(SoundId::Ringtone);
  LedService::set(LedService::Layer::Call, LedService::Effect::Pulse, 40, 220, 120, 800);
  callButtons(declineCb, acceptCb);
}

void showIncomingSip(const char *name, const char *address) {
  if (s_kind == Kind::Alarm) stopFeedback();
  frame(IconId::Phone, name && name[0] ? name : "Unknown caller", "Internet call", false);
  s_kind = Kind::SipCall;
  if (address && address[0] && strcmp(address, name ? name : "")) {
    lv_obj_t *a = lv_label_create(s_root);
    lv_obj_add_style(a, Theme::small(), 0);
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    lv_obj_set_width(a, 290);
    lv_obj_set_style_text_align(a, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(a, address);
    lv_obj_align(a, LV_ALIGN_TOP_MID, 0, 374);
  }
  AudioService::loopSequence(SoundId::Ringtone);
  LedService::set(LedService::Layer::Call, LedService::Effect::Pulse, 40, 220, 120, 800);
  callButtons(sipDeclineCb, sipAcceptCb);
}

void hideCall() {
  if (s_kind != Kind::Call) return;
  stopFeedback();
  close();
}

void hideSipCall() {
  if (s_kind != Kind::SipCall) return;
  stopFeedback();
  close();
}

bool active() { return s_kind != Kind::None; }

void setOnCallAccepted(void (*cb)(bool sip)) { s_onAccepted = cb; }

} // namespace Overlays
