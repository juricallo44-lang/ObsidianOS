#include "ClockApp.h"

#include <esp_timer.h>
#include <initializer_list>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Power.h"
#include "Settings.h"
#include "Stores.h"
#include "TimeService.h"
#include "Toast.h"
#include "os_logic/timeutil.h"

namespace {
constexpr int kMaxCities = 8;
constexpr int kMaxLaps = 99;

// ---------------------------------------------------------------- stopwatch
// Lives outside the app object so it keeps running when the app is closed.
struct Stopwatch {
  bool running = false;
  int64_t startUs = 0;   // esp_timer time of the last start
  int64_t accUs = 0;     // time accumulated before the last start
  int laps = 0;
  int64_t split[kMaxLaps]; // total time at each lap
  int64_t elapsed() const { return accUs + (running ? esp_timer_get_time() - startUs : 0); }
};
Stopwatch s_sw;

void fmtSw(int64_t us, char *out, size_t cap) { // mm:ss.cc (h:mm:ss.cc past an hour)
  int64_t cs = us / 10000;
  int h = (int)(cs / 360000), m = (int)(cs / 6000 % 60), s = (int)(cs / 100 % 60), c = (int)(cs % 100);
  if (h) snprintf(out, cap, "%d:%02d:%02d.%02d", h, m, s, c);
  else snprintf(out, cap, "%02d:%02d.%02d", m, s, c);
}

const char *dayMask(uint8_t days, char *buf, size_t cap) {
  if (!days) return "Once";
  if (days == 0x7F) return "Every day";
  if (days == 0x1F) return "Weekdays";
  if (days == 0x60) return "Weekends";
  static const char *const kD[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  buf[0] = 0;
  for (int i = 0; i < 7; ++i)
    if (days & (1u << i)) {
      if (buf[0]) strlcat(buf, " ", cap);
      strlcat(buf, kD[i], cap);
    }
  return buf;
}

// minutes east of UTC for this device's TZ right now (no tm_gmtoff in newlib)
int localOffsetMin(time_t now) {
  struct tm t;
  TimeService::localFrom(now, t);
  int64_t local = oslogic::daysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) * 86400 + t.tm_hour * 3600 +
                  t.tm_min * 60 + t.tm_sec;
  return (int)((local - (int64_t)now) / 60);
}

class ClockApp : public AppBase {
public:
  AppId id() const override { return AppId::Clock; }
  const char *title() const override { return "Clock"; }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    root_ = root;
    Ui::header(root, "Clock");
    static const char *const kTabs[] = {"World", "Alarms", "Stopwatch", "Timer"};
    int start = (int)Settings::getInt("clock", "tab", 0) & 3;
    if (intentIs(in, "timer")) start = 3;
    if (intentIs(in, "alarms")) start = 1;
    tabs_ = Ui::tabs(root, kTabs, 4, start, [](void *ud, int i) { static_cast<ClockApp *>(ud)->show(i); }, this);
    lv_obj_set_width(tabs_, 304);
    lv_obj_set_pos(tabs_, 8, Ui::kHeaderH);
    for (int i = 0; i < 4; ++i) {
      pages_[i] = Ui::column(root, 8);
      lv_obj_set_size(pages_[i], 320, 432 - Ui::kHeaderH - 44);
      lv_obj_set_pos(pages_[i], 0, Ui::kHeaderH + 44);
    }
    loadCities();
    buildWorld();
    buildAlarms();
    buildStopwatch();
    buildTimer();
    show(start);
    tick_ = lv_timer_create([](lv_timer_t *t) { static_cast<ClockApp *>(t->user_data)->onTick(); }, 40, this);
  }

  void onIntent(const Intent &in) override {
    int t = intentIs(in, "timer") ? 3 : intentIs(in, "alarms") ? 1 : -1;
    if (t < 0) return;
    show(t);
    Ui::tabsSelect(tabs_, t);
  }

  void onResume() override {
    refreshAlarms();
    refreshWorld();
  }
  void onPause() override { Settings::setInt("clock", "tab", tab_); }
  void onDestroy() override {
    onPause();
    lv_async_call_cancel(asyncAlarms, this);
    if (tick_) lv_timer_del(tick_);
    tick_ = nullptr;
  }

private:
  struct Ctx {
    ClockApp *app;
    int idx;
  };
  lv_obj_t *root_ = nullptr;
  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *pages_[4] = {nullptr};
  lv_timer_t *tick_ = nullptr;
  int tab_ = 0;
  uint32_t lastSec_ = 0;

  void show(int i) {
    tab_ = i;
    for (int k = 0; k < 4; ++k) {
      if (k == i) lv_obj_clear_flag(pages_[k], LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(pages_[k], LV_OBJ_FLAG_HIDDEN);
    }
  }

  void onTick() {
    if (tab_ == 2) updateStopwatch();
    uint32_t sec = lv_tick_get() / 250;
    if (sec == lastSec_) return;
    lastSec_ = sec;
    if (tab_ == 0 && sec % 4 == 0) updateWorldTimes();
    if (tab_ == 3) updateTimer();
  }

  // ================================================================ World
  uint8_t cities_[kMaxCities];
  int cityCount_ = 0;
  lv_obj_t *localLbl_ = nullptr;
  lv_obj_t *localDate_ = nullptr;
  lv_obj_t *cityList_ = nullptr;
  lv_obj_t *cityTime_[kMaxCities] = {nullptr};
  lv_obj_t *citySub_[kMaxCities] = {nullptr};
  Ctx cityCtx_[kMaxCities];
  Ctx pickCtx_[64];

  void loadCities() {
    cityCount_ = (int)Settings::getBlob("clock", "cities", cities_, sizeof(cities_));
    if (cityCount_ <= 0 || cityCount_ > kMaxCities) {
      // defaults: London, New York, Tokyo (looked up by name)
      static const char *const kDef[] = {"London", "New York", "Tokyo"};
      cityCount_ = 0;
      for (const char *n : kDef)
        for (int i = 0; i < oslogic::worldCityCount(); ++i)
          if (!strcmp(oslogic::worldCity(i).name, n)) cities_[cityCount_++] = (uint8_t)i;
    }
    for (int i = 0; i < cityCount_; ++i)
      if (cities_[i] >= oslogic::worldCityCount()) cities_[i] = 0;
  }

  void saveCities() { Settings::setBlob("clock", "cities", cities_, (size_t)cityCount_); }

  void buildWorld() {
    lv_obj_t *p = pages_[0];
    lv_obj_t *card = Ui::card(p);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    localLbl_ = Ui::label(card, "", Theme::huge());
    localDate_ = Ui::label(card, "", Theme::muted());
    cityList_ = Ui::plain(p);
    lv_obj_set_size(cityList_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cityList_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(cityList_, 6, 0);
    lv_obj_t *add = Ui::button(p, LV_SYMBOL_PLUS " Add city", false,
                               [](void *ud) { static_cast<ClockApp *>(ud)->pickCity(); }, this);
    lv_obj_set_width(add, lv_pct(100));
    Ui::label(p, "Hold a city to remove it.", Theme::small());
    refreshWorld();
  }

  void refreshWorld() {
    if (!cityList_) return;
    lv_obj_clean(cityList_);
    for (int i = 0; i < kMaxCities; ++i) cityTime_[i] = citySub_[i] = nullptr;
    for (int i = 0; i < cityCount_; ++i) {
      const oslogic::WorldCity &c = oslogic::worldCity(cities_[i]);
      Ui::RowOpts o;
      o.subtitle = " ";
      o.right = " ";
      cityCtx_[i] = Ctx{this, i};
      lv_obj_t *row = Ui::listRow(cityList_, c.name, o, nullptr, nullptr);
      cityTime_[i] = Ui::rowRight(row);
      lv_obj_set_style_text_font(cityTime_[i], Theme::font28(), 0);
      citySub_[i] = Ui::rowSubtitle(row);
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *e) {
            lv_indev_wait_release(lv_indev_get_act());
            Ctx *x = static_cast<Ctx *>(lv_event_get_user_data(e));
            ClockApp *self = x->app;
            int k = x->idx;
            memmove(&self->cities_[k], &self->cities_[k + 1], (size_t)(self->cityCount_ - k - 1));
            --self->cityCount_;
            self->saveCities();
            lv_async_call(asyncWorld, self);
          },
          LV_EVENT_LONG_PRESSED, &cityCtx_[i]);
    }
    updateWorldTimes();
  }

  static void asyncWorld(void *ud) { static_cast<ClockApp *>(ud)->refreshWorld(); }

  void updateWorldTimes() {
    time_t now = TimeService::now();
    bool h24 = Settings::get().h24;
    struct tm lt;
    TimeService::localFrom(now, lt);
    char buf[48];
    TimeService::formatClock(buf, sizeof(buf), h24, lt);
    lv_label_set_text(localLbl_, buf);
    char d[40];
    TimeService::formatDateLong(d, sizeof(d), lt);
    lv_label_set_text_fmt(localDate_, "%s \xE2\x80\xA2 %s", d, Settings::get().tzName);
    int localOff = localOffsetMin(now);
    int64_t localDay = oslogic::daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    for (int i = 0; i < cityCount_; ++i) {
      if (!cityTime_[i]) continue;
      const oslogic::WorldCity &c = oslogic::worldCity(cities_[i]);
      int off = oslogic::utcOffsetMinutes(c.rule, c.stdOffsetMin, (int64_t)now);
      int64_t t = (int64_t)now + off * 60;
      int64_t day = t >= 0 ? t / 86400 : (t - 86399) / 86400;
      int sod = (int)(t - day * 86400);
      oslogic::CivilDate cd = oslogic::civilFromDays(day);
      struct tm ct = {};
      ct.tm_hour = sod / 3600;
      ct.tm_min = sod / 60 % 60;
      ct.tm_year = cd.year - 1900;
      ct.tm_mon = cd.month - 1;
      ct.tm_mday = cd.day;
      TimeService::formatClock(buf, sizeof(buf), h24, ct);
      lv_label_set_text(cityTime_[i], buf);
      int diff = off - localOff;
      int64_t dd = day - localDay;
      const char *rel = dd == 0 ? "Today" : dd == 1 ? "Tomorrow" : dd == -1 ? "Yesterday" : (dd > 0 ? "+2 days" : "-2 days");
      char sub[64];
      if (diff == 0) snprintf(sub, sizeof(sub), "%s, same time \xE2\x80\xA2 %s", rel, c.country);
      else if (diff % 60 == 0)
        snprintf(sub, sizeof(sub), "%s, %+d h \xE2\x80\xA2 %s", rel, diff / 60, c.country);
      else
        snprintf(sub, sizeof(sub), "%s, %s%d:%02d h \xE2\x80\xA2 %s", rel, diff < 0 ? "-" : "+", (diff < 0 ? -diff : diff) / 60,
                 (diff < 0 ? -diff : diff) % 60, c.country);
      lv_label_set_text(citySub_[i], sub);
    }
  }

  void pickCity() {
    if (cityCount_ >= kMaxCities) {
      Toast::warning("Up to 8 cities");
      return;
    }
    lv_obj_t *box = Ui::sheet("Add a city", 420);
    int n = oslogic::worldCityCount();
    if (n > 64) n = 64;
    for (int i = 0; i < n; ++i) {
      const oslogic::WorldCity &c = oslogic::worldCity(i);
      pickCtx_[i] = Ctx{this, i};
      Ui::RowOpts o;
      o.subtitle = c.country;
      Ui::listRow(box, c.name, o,
                  [](void *ud) {
                    Ctx *x = static_cast<Ctx *>(ud);
                    ClockApp *self = x->app;
                    for (int k = 0; k < self->cityCount_; ++k)
                      if (self->cities_[k] == x->idx) {
                        Ui::closeModal();
                        Toast::info("Already in the list");
                        return;
                      }
                    self->cities_[self->cityCount_++] = (uint8_t)x->idx;
                    self->saveCities();
                    Ui::closeModal();
                    self->refreshWorld();
                  },
                  &pickCtx_[i]);
    }
  }

  // ================================================================ Alarms
  Alarm alarms_[AlarmStore::kMax];
  int alarmCount_ = 0;
  lv_obj_t *alarmList_ = nullptr;
  Ctx alarmCtx_[AlarmStore::kMax];
  // editor
  int editIdx_ = -1;
  Alarm edit_;
  lv_obj_t *rollH_ = nullptr;
  lv_obj_t *rollM_ = nullptr;
  lv_obj_t *editLabel_ = nullptr;

  static void asyncAlarms(void *ud) { static_cast<ClockApp *>(ud)->refreshAlarms(); }

  void buildAlarms() {
    lv_obj_t *p = pages_[1];
    alarmList_ = Ui::plain(p);
    lv_obj_set_size(alarmList_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(alarmList_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(alarmList_, 6, 0);
    lv_obj_t *add = Ui::button(p, LV_SYMBOL_PLUS " New alarm", true,
                               [](void *ud) { static_cast<ClockApp *>(ud)->editAlarm(-1); }, this);
    lv_obj_set_width(add, lv_pct(100));
    refreshAlarms();
  }

  void refreshAlarms() {
    if (!alarmList_) return;
    lv_obj_clean(alarmList_);
    alarmCount_ = AlarmStore::list(alarms_);
    if (!alarmCount_) {
      Ui::emptyState(alarmList_, IconId::Clock, "No alarms set.");
      return;
    }
    bool h24 = Settings::get().h24;
    for (int i = 0; i < alarmCount_; ++i) {
      Alarm &a = alarms_[i];
      alarmCtx_[i] = Ctx{this, i};
      struct tm t = {};
      t.tm_hour = a.hour;
      t.tm_min = a.minute;
      char tm[16], db[40], sub[80];
      TimeService::formatClock(tm, sizeof(tm), h24, t);
      time_t snz = AlarmStore::snoozeUntil(i);
      snprintf(sub, sizeof(sub), "%s%s%s%s", a.label[0] ? a.label : "Alarm", " \xE2\x80\xA2 ", dayMask(a.days, db, sizeof(db)),
               snz ? " \xE2\x80\xA2 snoozed" : "");
      Ui::RowOpts o;
      o.subtitle = sub;
      lv_obj_t *row = Ui::listRow(alarmList_, tm, o,
                                  [](void *ud) {
                                    Ctx *x = static_cast<Ctx *>(ud);
                                    x->app->editAlarm(x->idx);
                                  },
                                  &alarmCtx_[i]);
      lv_obj_t *title = Ui::rowTitle(row);
      lv_obj_set_style_text_font(title, Theme::font28(), 0);
      if (!a.enabled) lv_obj_add_style(title, Theme::muted(), 0);
      lv_obj_t *sw = lv_switch_create(row);
      lv_obj_add_style(sw, Theme::btn(), LV_PART_MAIN);
      lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_MAIN);
      lv_obj_set_style_pad_all(sw, 0, LV_PART_MAIN);
      lv_obj_add_style(sw, Theme::indicator(), LV_PART_INDICATOR | LV_STATE_CHECKED);
      lv_obj_add_style(sw, Theme::knob(), LV_PART_KNOB);
      lv_obj_set_size(sw, 48, 26);
      if (a.enabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
      lv_obj_add_event_cb(
          sw,
          [](lv_event_t *e) {
            Ctx *x = static_cast<Ctx *>(lv_event_get_user_data(e));
            AlarmStore::setEnabled(x->idx, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
            lv_async_call(asyncAlarms, x->app);
          },
          LV_EVENT_VALUE_CHANGED, &alarmCtx_[i]);
    }
  }

  void editAlarm(int i) {
    if (i < 0 && alarmCount_ >= AlarmStore::kMax) {
      Toast::warning("Up to 10 alarms");
      return;
    }
    editIdx_ = i;
    if (i >= 0) edit_ = alarms_[i];
    else {
      memset(&edit_, 0, sizeof(edit_));
      edit_.hour = 7;
      edit_.enabled = 1;
      edit_.snooze = 10;
      edit_.days = 0x1F;
    }
    lv_obj_t *box = Ui::sheet(i >= 0 ? "Edit alarm" : "New alarm", 440);
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) {
          ClockApp *self = static_cast<ClockApp *>(lv_event_get_user_data(e));
          self->rollH_ = self->rollM_ = self->editLabel_ = nullptr;
        },
        LV_EVENT_DELETE, this);
    lv_obj_t *r = Ui::row(box, 12);
    lv_obj_set_width(r, lv_pct(100));
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    static char hours[24 * 3], mins[60 * 3];
    if (!hours[0]) {
      for (int h = 0; h < 24; ++h) {
        char it[5];
        snprintf(it, sizeof(it), "%s%02d", h ? "\n" : "", h);
        strlcat(hours, it, sizeof(hours));
      }
      for (int m = 0; m < 60; ++m) {
        char it[5];
        snprintf(it, sizeof(it), "%s%02d", m ? "\n" : "", m);
        strlcat(mins, it, sizeof(mins));
      }
    }
    rollH_ = lv_roller_create(r);
    lv_roller_set_options(rollH_, hours, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_selected(rollH_, edit_.hour, LV_ANIM_OFF);
    rollM_ = lv_roller_create(r);
    lv_roller_set_options(rollM_, mins, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_selected(rollM_, edit_.minute, LV_ANIM_OFF);
    for (lv_obj_t *ro : {rollH_, rollM_}) {
      lv_roller_set_visible_row_count(ro, 3);
      lv_obj_set_width(ro, 100);
      lv_obj_add_style(ro, Theme::card(), 0);
      lv_obj_set_style_text_font(ro, Theme::font28(), 0);
      lv_obj_set_style_text_color(ro, Theme::pal().text, 0);
      lv_obj_set_style_bg_color(ro, Theme::pal().accent, LV_PART_SELECTED);
      lv_obj_set_style_text_color(ro, Theme::pal().ink, LV_PART_SELECTED);
    }
    // weekday chips
    static const char *const kDays[] = {"M", "T", "W", "T", "F", "S", "S", ""};
    lv_obj_t *chips = Kit::keypad(box, kDays, 296, 40, 4);
    for (int d = 0; d < 7; ++d) {
      lv_btnmatrix_set_btn_ctrl(chips, (uint16_t)d, LV_BTNMATRIX_CTRL_CHECKABLE);
      if (edit_.days & (1u << d)) lv_btnmatrix_set_btn_ctrl(chips, (uint16_t)d, LV_BTNMATRIX_CTRL_CHECKED);
    }
    lv_obj_add_event_cb(
        chips,
        [](lv_event_t *e) {
          ClockApp *self = static_cast<ClockApp *>(lv_event_get_user_data(e));
          lv_obj_t *bm = lv_event_get_target(e);
          uint8_t days = 0;
          for (int d = 0; d < 7; ++d)
            if (lv_btnmatrix_has_btn_ctrl(bm, (uint16_t)d, LV_BTNMATRIX_CTRL_CHECKED)) days |= (uint8_t)(1u << d);
          self->edit_.days = days;
        },
        LV_EVENT_VALUE_CHANGED, this);
    Ui::label(box, "No day selected = rings once", Theme::small());
    editLabel_ = Ui::input(box, "Label", Ui::InputKind::Text, sizeof(Alarm::label) - 1);
    lv_textarea_set_text(editLabel_, edit_.label);
    char tones[64] = "";
    for (int t = 0; t < 4; ++t) {
      if (t) strlcat(tones, "\n", sizeof(tones));
      strlcat(tones, AlarmStore::toneName((uint8_t)t), sizeof(tones));
    }
    lv_obj_t *tr = Ui::row(box, 8);
    lv_obj_set_width(tr, lv_pct(100));
    lv_obj_t *dd = Ui::dropdown(tr, tones, edit_.tone & 3,
                                [](void *ud, int t) {
                                  ClockApp *self = static_cast<ClockApp *>(ud);
                                  self->edit_.tone = (uint8_t)t;
                                  static const SoundId kPreview[4] = {SoundId::Alarm, SoundId::AlarmSoft,
                                                                      SoundId::AlarmBeep, SoundId::AlarmBell};
                                  AudioService::playSequence(kPreview[t & 3]);
                                },
                                this);
    lv_obj_set_flex_grow(dd, 1);
    static const char *const kSnz[] = {"5 min", "10 min", "15 min"};
    lv_obj_t *sn = Ui::tabs(tr, kSnz, 3, edit_.snooze == 5 ? 0 : edit_.snooze == 15 ? 2 : 1,
                            [](void *ud, int k) { static_cast<ClockApp *>(ud)->edit_.snooze = (uint8_t)(5 + 5 * k); },
                            this);
    lv_obj_set_width(sn, 170);
    lv_obj_t *br = Ui::row(box, 8);
    lv_obj_set_width(br, lv_pct(100));
    if (i >= 0) {
      lv_obj_t *del = Ui::button(br, LV_SYMBOL_TRASH, false,
                                 [](void *ud) { static_cast<ClockApp *>(ud)->deleteAlarm(); }, this);
      lv_obj_set_style_text_color(del, Theme::pal().error, 0);
    }
    lv_obj_t *save = Ui::button(br, "Save", true, [](void *ud) { static_cast<ClockApp *>(ud)->saveAlarm(); }, this);
    lv_obj_set_flex_grow(save, 1);
  }

  void saveAlarm() {
    if (!rollH_) return;
    AudioService::stop();
    edit_.hour = (uint8_t)lv_roller_get_selected(rollH_);
    edit_.minute = (uint8_t)lv_roller_get_selected(rollM_);
    strlcpy(edit_.label, lv_textarea_get_text(editLabel_), sizeof(edit_.label));
    edit_.enabled = 1;
    if (editIdx_ >= 0) alarms_[editIdx_] = edit_;
    else alarms_[alarmCount_++] = edit_;
    AlarmStore::save(alarms_, alarmCount_);
    Ui::closeModal();
    // say how long until it rings
    time_t now = TimeService::now();
    struct tm lt;
    TimeService::localFrom(now, lt);
    int nowMin = lt.tm_hour * 60 + lt.tm_min;
    int target = edit_.hour * 60 + edit_.minute;
    int wd = (lt.tm_wday + 6) % 7; // 0 = Monday
    int best = -1;
    for (int d = 0; d < 8 && best < 0; ++d) {
      int day = (wd + d) % 7;
      bool dayOk = !edit_.days || (edit_.days & (1u << day));
      int mins = d * 1440 + target - nowMin;
      if (dayOk && mins > 0) best = mins;
    }
    if (best > 0) {
      char msg[64];
      if (best >= 1440) snprintf(msg, sizeof(msg), "Alarm in %d d %d h %d min", best / 1440, best / 60 % 24, best % 60);
      else snprintf(msg, sizeof(msg), "Alarm in %d h %d min", best / 60, best % 60);
      Toast::info(msg);
    }
    refreshAlarms();
  }

  void deleteAlarm() {
    if (editIdx_ < 0) return;
    AudioService::stop();
    memmove(&alarms_[editIdx_], &alarms_[editIdx_ + 1], sizeof(Alarm) * (size_t)(alarmCount_ - editIdx_ - 1));
    --alarmCount_;
    AlarmStore::save(alarms_, alarmCount_);
    Ui::closeModal();
    refreshAlarms();
  }

  // ================================================================ Stopwatch
  lv_obj_t *swLbl_ = nullptr;
  lv_obj_t *swStart_ = nullptr;
  lv_obj_t *swLap_ = nullptr;
  lv_obj_t *lapList_ = nullptr;
  int lapsShown_ = -1;
  int swState_ = -1;
  Ctx lapCtx_[kMaxLaps];

  void buildStopwatch() {
    lv_obj_t *p = pages_[2];
    lv_obj_t *card = Ui::card(p);
    lv_obj_set_height(card, 110);
    swLbl_ = Ui::label(card, "00:00.00", Theme::huge());
    lv_obj_center(swLbl_);
    lv_obj_t *r = Ui::row(p, 8);
    lv_obj_set_width(r, lv_pct(100));
    swLap_ = Ui::button(r, "Lap", false, [](void *ud) { static_cast<ClockApp *>(ud)->lapOrReset(); }, this);
    lv_obj_set_flex_grow(swLap_, 1);
    swStart_ = Ui::button(r, "Start", true, [](void *ud) { static_cast<ClockApp *>(ud)->startStop(); }, this);
    lv_obj_set_flex_grow(swStart_, 1);
    lapList_ = Ui::plain(p);
    lv_obj_set_size(lapList_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(lapList_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(lapList_, 4, 0);
    updateStopwatch();
  }

  void startStop() {
    if (s_sw.running) {
      s_sw.accUs += esp_timer_get_time() - s_sw.startUs;
      s_sw.running = false;
    } else {
      s_sw.startUs = esp_timer_get_time();
      s_sw.running = true;
    }
    updateStopwatch();
  }

  void lapOrReset() {
    if (s_sw.running) {
      if (s_sw.laps >= kMaxLaps) {
        Toast::warning("99 laps recorded");
        return;
      }
      s_sw.split[s_sw.laps++] = s_sw.elapsed();
      AudioService::keyClick();
    } else {
      s_sw.accUs = 0;
      s_sw.laps = 0;
    }
    updateStopwatch();
  }

  void updateStopwatch() {
    if (!swLbl_) return;
    char b[24];
    fmtSw(s_sw.elapsed(), b, sizeof(b));
    lv_label_set_text(swLbl_, b);
    int state = s_sw.running ? 2 : (s_sw.elapsed() ? 1 : 0);
    if (state != swState_) { // relabel only on a change, not every frame
      swState_ = state;
      static const char *const kStart[] = {"Start", "Resume", "Stop"};
      Ui::setButtonText(swStart_, kStart[state]);
      Ui::setButtonText(swLap_, s_sw.running ? "Lap" : "Reset");
    }
    if (lapsShown_ != s_sw.laps) rebuildLaps();
  }

  void rebuildLaps() {
    lapsShown_ = s_sw.laps;
    lv_obj_clean(lapList_);
    if (!s_sw.laps) return;
    int fast = 0, slow = 0;
    for (int i = 0; i < s_sw.laps; ++i) {
      int64_t l = s_sw.split[i] - (i ? s_sw.split[i - 1] : 0);
      int64_t lf = s_sw.split[fast] - (fast ? s_sw.split[fast - 1] : 0);
      int64_t ls = s_sw.split[slow] - (slow ? s_sw.split[slow - 1] : 0);
      if (l < lf) fast = i;
      if (l > ls) slow = i;
    }
    for (int i = s_sw.laps - 1; i >= 0; --i) { // newest first
      int64_t l = s_sw.split[i] - (i ? s_sw.split[i - 1] : 0);
      char title[16], lap[24], split[32];
      snprintf(title, sizeof(title), "Lap %d", i + 1);
      fmtSw(l, lap, sizeof(lap));
      char sp[24];
      fmtSw(s_sw.split[i], sp, sizeof(sp));
      snprintf(split, sizeof(split), "Split %s", sp);
      Ui::RowOpts o;
      o.subtitle = split;
      o.right = lap;
      lapCtx_[i] = Ctx{this, i};
      lv_obj_t *row = Ui::listRow(lapList_, title, o,
                                  [](void *ud) {
                                    int i = static_cast<Ctx *>(ud)->idx;
                                    int64_t l = s_sw.split[i] - (i ? s_sw.split[i - 1] : 0);
                                    char msg[96];
                                    snprintf(msg, sizeof(msg), "Lap time %lld.%06lld s\nSplit %lld.%06lld s",
                                             (long long)(l / 1000000), (long long)(l % 1000000),
                                             (long long)(s_sw.split[i] / 1000000), (long long)(s_sw.split[i] % 1000000));
                                    char t[16];
                                    snprintf(t, sizeof(t), "Lap %d", i + 1);
                                    Ui::info(t, msg);
                                  },
                                  &lapCtx_[i]);
      if (s_sw.laps > 1 && (i == fast || i == slow))
        lv_obj_set_style_text_color(Ui::rowRight(row), i == fast ? Theme::pal().success : Theme::pal().error, 0);
    }
  }

  // ================================================================ Timer
  lv_obj_t *setupBox_ = nullptr;
  lv_obj_t *runBox_ = nullptr;
  lv_obj_t *tH_ = nullptr;
  lv_obj_t *tM_ = nullptr;
  lv_obj_t *tS_ = nullptr;
  lv_obj_t *tArc_ = nullptr;
  lv_obj_t *tLbl_ = nullptr;
  lv_obj_t *tPause_ = nullptr;

  static lv_obj_t *numRoller(lv_obj_t *parent, int max, int sel) {
    static char opts[3][60 * 3];
    char *o = opts[max == 23 ? 0 : 1];
    if (!o[0])
      for (int v = 0; v <= max; ++v) {
        char it[5];
        snprintf(it, sizeof(it), "%s%02d", v ? "\n" : "", v);
        strlcat(o, it, sizeof(opts[0]));
      }
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, o, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_selected(r, (uint16_t)sel, LV_ANIM_OFF);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, 80);
    lv_obj_add_style(r, Theme::card(), 0);
    lv_obj_set_style_text_font(r, Theme::font20(), 0);
    lv_obj_set_style_text_color(r, Theme::pal().text, 0);
    lv_obj_set_style_bg_color(r, Theme::pal().accent, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, Theme::pal().ink, LV_PART_SELECTED);
    return r;
  }

  void buildTimer() {
    lv_obj_t *p = pages_[3];
    setupBox_ = Ui::plain(p);
    lv_obj_set_size(setupBox_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(setupBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(setupBox_, 8, 0);
    lv_obj_t *r = Ui::row(setupBox_, 8);
    lv_obj_set_width(r, lv_pct(100));
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    int last = (int)Settings::getInt("clock", "tlast", 300);
    tH_ = numRoller(r, 23, last / 3600);
    Ui::label(r, ":", Theme::title());
    tM_ = numRoller(r, 59, last / 60 % 60);
    Ui::label(r, ":", Theme::title());
    tS_ = numRoller(r, 59, last % 60);
    lv_obj_t *pr = Ui::row(setupBox_, 6);
    lv_obj_set_width(pr, lv_pct(100));
    static const int kPresets[] = {1, 3, 5, 10, 25};
    for (int m : kPresets) {
      char t[8];
      snprintf(t, sizeof(t), "%d m", m);
      lv_obj_t *b = Ui::button(pr, t, false,
                               [](void *ud) {
                                 uint32_t secs = (uint32_t)(intptr_t)ud * 60u;
                                 CountdownTimer::start(secs);
                                 Settings::setInt("clock", "tlast", (int32_t)secs);
                               },
                               (void *)(intptr_t)m);
      lv_obj_set_flex_grow(b, 1);
      lv_obj_add_event_cb(
          b, [](lv_event_t *e) { static_cast<ClockApp *>(lv_event_get_user_data(e))->updateTimer(); },
          LV_EVENT_CLICKED, this);
    }
    lv_obj_t *go = Ui::button(setupBox_, LV_SYMBOL_PLAY " Start", true,
                              [](void *ud) { static_cast<ClockApp *>(ud)->startTimer(); }, this);
    lv_obj_set_width(go, lv_pct(100));
    Ui::labelWrap(setupBox_, "The timer keeps running when you leave the app or lock the screen.", Theme::small());

    runBox_ = Ui::plain(p);
    lv_obj_set_size(runBox_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(runBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(runBox_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(runBox_, 10, 0);
    lv_obj_t *ring = Ui::plain(runBox_);
    lv_obj_set_size(ring, 220, 220);
    tArc_ = lv_arc_create(ring);
    lv_obj_set_size(tArc_, 220, 220);
    lv_obj_center(tArc_);
    lv_arc_set_rotation(tArc_, 270);
    lv_arc_set_bg_angles(tArc_, 0, 360);
    lv_arc_set_range(tArc_, 0, 1000);
    lv_obj_remove_style(tArc_, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(tArc_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(tArc_, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_width(tArc_, 12, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(tArc_, Theme::pal().tile, LV_PART_MAIN);
    lv_obj_set_style_arc_color(tArc_, Theme::pal().accent, LV_PART_INDICATOR);
    tLbl_ = Ui::label(ring, "", Theme::big());
    lv_obj_center(tLbl_);
    lv_obj_t *br = Ui::row(runBox_, 8);
    lv_obj_set_width(br, lv_pct(100));
    lv_obj_t *cancel = Ui::button(br, "Cancel", false,
                                  [](void *ud) {
                                    CountdownTimer::cancel();
                                    static_cast<ClockApp *>(ud)->updateTimer();
                                  },
                                  this);
    lv_obj_set_flex_grow(cancel, 1);
    tPause_ = Ui::button(br, "Pause", true,
                         [](void *ud) {
                           if (CountdownTimer::paused()) CountdownTimer::resume();
                           else CountdownTimer::pause();
                           static_cast<ClockApp *>(ud)->updateTimer();
                         },
                         this);
    lv_obj_set_flex_grow(tPause_, 1);
    lv_obj_t *plus = Ui::button(runBox_, "+1 min", false,
                                [](void *ud) {
                                  CountdownTimer::addSeconds(60);
                                  static_cast<ClockApp *>(ud)->updateTimer();
                                },
                                this);
    lv_obj_set_width(plus, lv_pct(100));
    updateTimer();
  }

  void startTimer() {
    uint32_t secs = lv_roller_get_selected(tH_) * 3600u + lv_roller_get_selected(tM_) * 60u + lv_roller_get_selected(tS_);
    if (!secs) {
      Toast::info("Set a duration first");
      return;
    }
    Settings::setInt("clock", "tlast", (int32_t)secs);
    CountdownTimer::start(secs);
    updateTimer();
  }

  void updateTimer() {
    if (!runBox_) return;
    bool active = CountdownTimer::running() || CountdownTimer::paused();
    if (active) {
      lv_obj_add_flag(setupBox_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(runBox_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(setupBox_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(runBox_, LV_OBJ_FLAG_HIDDEN);
      return;
    }
    uint32_t rem = CountdownTimer::remainingSeconds(), tot = CountdownTimer::totalSeconds();
    lv_arc_set_value(tArc_, (int16_t)(tot ? rem * 1000u / tot : 0));
    if (rem >= 3600) lv_label_set_text_fmt(tLbl_, "%lu:%02lu:%02lu", (unsigned long)(rem / 3600), (unsigned long)(rem / 60 % 60), (unsigned long)(rem % 60));
    else lv_label_set_text_fmt(tLbl_, "%02lu:%02lu", (unsigned long)(rem / 60), (unsigned long)(rem % 60));
    Ui::setButtonText(tPause_, CountdownTimer::paused() ? "Resume" : "Pause");
  }
};
} // namespace

AppBase *createClockApp() { return new (std::nothrow) ClockApp(); }
