#include "CalendarApp.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "Settings.h"
#include "AppManager.h"
#include "Storage.h"
#include "Stores.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
constexpr int kMax = 120; // events per month
constexpr int kRemindOpts = 6;
const int kRemindMin[kRemindOpts] = {-1, 0, 5, 15, 60, 1440};
const char *const kRemindName = "No reminder\nAt start\n5 min before\n15 min before\n1 hour before\n1 day before";

struct Event {
  uint32_t id;
  char title[48];
  char note[80];
  time_t when;
  bool allDay;
  int16_t remind; // minutes before, -1 = none
  uint32_t remId; // ReminderStore id of the linked reminder (0 = none)
};

class CalendarApp : public AppBase {
public:
  AppId id() const override { return AppId::Calendar; }
  const char *title() const override { return "Calendar"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    struct tm now;
    TimeService::displayDate(now);
    year_ = now.tm_year + 1900;
    month_ = now.tm_mon + 1;
    selDay_ = now.tm_mday;
    Ui::header(root, "Calendar", LV_SYMBOL_PLUS, [](void *ud) { static_cast<CalendarApp *>(ud)->edit(-1); }, this);
    body_ = Ui::body(root);
    lv_obj_t *mr = Ui::row(body_, 8);
    lv_obj_set_width(mr, lv_pct(100));
    lv_obj_set_flex_align(mr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::iconButton(mr, LV_SYMBOL_LEFT, [](void *ud) { static_cast<CalendarApp *>(ud)->step(-1); }, this);
    monthLbl_ = Ui::label(mr, "", Theme::title());
    Ui::iconButton(mr, LV_SYMBOL_RIGHT, [](void *ud) { static_cast<CalendarApp *>(ud)->step(1); }, this);
    cal_ = lv_calendar_create(body_);
    lv_obj_set_size(cal_, lv_pct(100), 250);
    styleCalendar();
    lv_obj_clear_flag(cal_, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(
        cal_, [](lv_event_t *e) { static_cast<CalendarApp *>(lv_event_get_user_data(e))->onCalendar(e); },
        LV_EVENT_ALL, this);
    dayTitle_ = Ui::sectionTitle(body_, "");
    agenda_ = Ui::plain(body_);
    lv_obj_set_size(agenda_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(agenda_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(agenda_, 6, 0);
    showMonth();
  }

  void onDestroy() override { lv_async_call_cancel(asyncMonth, this); }

private:
  struct Ctx {
    CalendarApp *app;
    int idx;
  };
  lv_obj_t *body_ = nullptr;
  lv_obj_t *cal_ = nullptr;
  lv_obj_t *monthLbl_ = nullptr;
  lv_obj_t *dayTitle_ = nullptr;
  lv_obj_t *agenda_ = nullptr;
  int year_ = 2026, month_ = 1, selDay_ = 1;
  Event ev_[kMax];
  int count_ = 0;
  uint32_t nextId_ = 1;
  lv_calendar_date_t marks_[32];
  Ctx ctx_[kMax];
  // editor
  int editIdx_ = -1;
  Event edit_;
  lv_obj_t *eTitle_ = nullptr;
  lv_obj_t *eNote_ = nullptr;
  lv_obj_t *eWhen_ = nullptr;
  lv_obj_t *eTimeBtn_ = nullptr;

  static void asyncMonth(void *ud) { static_cast<CalendarApp *>(ud)->showMonth(); }

  void styleCalendar() {
    lv_obj_add_style(cal_, Theme::card(), 0);
    lv_obj_set_style_pad_all(cal_, 4, 0);
    lv_obj_t *bm = lv_calendar_get_btnmatrix(cal_);
    lv_obj_set_style_text_color(bm, Theme::pal().text, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bm, 0, 0);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(bm, Theme::pal().accent, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(bm, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(bm, Theme::pal().ink, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_radius(bm, LV_RADIUS_CIRCLE, LV_PART_ITEMS);
    lv_obj_set_style_text_font(bm, Theme::font14(), 0);
  }

  char path_[48];
  const char *monthPath() {
    snprintf(path_, sizeof(path_), FS_ROOT "/calendar/%04d-%02d.json", year_ % 10000, month_ % 100);
    return path_;
  }

  void load() {
    count_ = 0;
    JsonDocument doc(Json::psram());
    Storage::loadJson(monthPath(), doc);
    nextId_ = doc["next"] | 1u;
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (count_ >= kMax) break;
      Event &e = ev_[count_++];
      e.id = o["id"] | 0u;
      strlcpy(e.title, o["t"] | "", sizeof(e.title));
      strlcpy(e.note, o["n"] | "", sizeof(e.note));
      e.when = (time_t)(o["w"] | 0LL);
      e.allDay = o["a"] | false;
      e.remind = (int16_t)(o["r"] | -1);
      e.remId = o["rid"] | 0u;
      if (e.id >= nextId_) nextId_ = e.id + 1;
    }
  }

  void save() {
    JsonDocument doc(Json::psram());
    doc["next"] = nextId_;
    JsonArray arr = doc["items"].to<JsonArray>();
    for (int i = 0; i < count_; ++i) {
      JsonObject o = arr.add<JsonObject>();
      o["id"] = ev_[i].id;
      o["t"] = ev_[i].title;
      if (ev_[i].note[0]) o["n"] = ev_[i].note;
      o["w"] = (long long)ev_[i].when;
      o["a"] = ev_[i].allDay;
      o["r"] = ev_[i].remind;
      if (ev_[i].remId) o["rid"] = ev_[i].remId;
    }
    if (count_ == 0) Storage::remove(monthPath());
    else if (!Storage::saveJson(monthPath(), doc)) Toast::error("Could not save the calendar");
  }

  void onCalendar(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
      lv_calendar_date_t d;
      if (lv_calendar_get_pressed_date(cal_, &d) != LV_RES_OK) return;
      if (d.year != year_ || d.month != month_) { // a greyed day of the next/previous month
        year_ = d.year;
        month_ = d.month;
        selDay_ = d.day;
        lv_async_call(asyncMonth, this);
        return;
      }
      selDay_ = d.day;
      highlight();
      showAgenda();
    } else if (code == LV_EVENT_GESTURE) {
      lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
      if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return;
      lv_indev_wait_release(lv_indev_get_act());
      step(dir == LV_DIR_LEFT ? 1 : -1);
    }
  }

  void step(int d) {
    month_ += d;
    if (month_ < 1) {
      month_ = 12;
      --year_;
    } else if (month_ > 12) {
      month_ = 1;
      ++year_;
    }
    selDay_ = 1;
    showMonth();
  }

  void showMonth() {
    load();
    lv_calendar_set_showed_date(cal_, (uint32_t)year_, (uint32_t)month_);
    lv_label_set_text_fmt(monthLbl_, "%s %d", TimeService::monthName(month_ - 1), year_);
    struct tm now;
    TimeService::displayDate(now);
    // no "today" ring while the clock is unset
    if (TimeService::valid())
      lv_calendar_set_today_date(cal_, (uint32_t)(now.tm_year + 1900), (uint32_t)(now.tm_mon + 1), (uint32_t)now.tm_mday);
    else
      lv_calendar_set_today_date(cal_, 0, 1, 1);
    if (now.tm_year + 1900 == year_ && now.tm_mon + 1 == month_ && selDay_ == 1) selDay_ = now.tm_mday;
    highlight();
    showAgenda();
  }

  // days with events get the highlight style; the selected day is marked by the agenda title
  void highlight() {
    int n = 0;
    bool seen[32] = {false};
    for (int i = 0; i < count_; ++i) {
      struct tm t;
      TimeService::localFrom(ev_[i].when, t);
      if (seen[t.tm_mday]) continue;
      seen[t.tm_mday] = true;
      marks_[n].year = (uint16_t)year_;
      marks_[n].month = (int8_t)month_;
      marks_[n].day = (int8_t)t.tm_mday;
      ++n;
    }
    lv_calendar_set_highlighted_dates(cal_, marks_, (uint16_t)n);
  }

  void showAgenda() {
    lv_obj_clean(agenda_);
    struct tm d = {};
    d.tm_year = year_ - 1900;
    d.tm_mon = month_ - 1;
    d.tm_mday = selDay_;
    d.tm_isdst = -1;
    time_t dayT = mktime(&d);
    char t[48];
    TimeService::localFrom(dayT, d);
    TimeService::formatDateLong(t, sizeof(t), d);
    lv_label_set_text(dayTitle_, t);
    // events of the selected day by time
    int idx[kMax], n = 0;
    for (int i = 0; i < count_; ++i) {
      struct tm et;
      TimeService::localFrom(ev_[i].when, et);
      if (et.tm_mday == selDay_) idx[n++] = i;
    }
    for (int a = 1; a < n; ++a) {
      int v = idx[a], b = a - 1;
      while (b >= 0 && ev_[idx[b]].when > ev_[v].when) {
        idx[b + 1] = idx[b];
        --b;
      }
      idx[b + 1] = v;
    }
    if (!n) {
      Ui::label(agenda_, "No events. Tap + to add one.", Theme::muted());
      return;
    }
    bool h24 = Settings::get().h24;
    for (int k = 0; k < n; ++k) {
      Event &e = ev_[idx[k]];
      char tm[16], sub[100];
      if (e.allDay) strlcpy(tm, "All day", sizeof(tm));
      else {
        struct tm et;
        TimeService::localFrom(e.when, et);
        TimeService::formatClock(tm, sizeof(tm), h24, et);
      }
      snprintf(sub, sizeof(sub), "%s%s%s%s", tm, e.note[0] ? " \xE2\x80\xA2 " : "", e.note,
               e.remind >= 0 ? " \xE2\x80\xA2 " LV_SYMBOL_BELL : "");
      Ui::RowOpts o;
      o.icon = IconId::Calendar;
      o.subtitle = sub;
      ctx_[idx[k]] = Ctx{this, idx[k]};
      Ui::listRow(agenda_, e.title, o,
                  [](void *ud) {
                    Ctx *c = static_cast<Ctx *>(ud);
                    c->app->edit(c->idx);
                  },
                  &ctx_[idx[k]]);
    }
  }

  // ------------------------------------------------------------ editor
  void edit(int i) {
    if (i < 0 && count_ >= kMax) {
      Toast::warning("This month is full");
      return;
    }
    editIdx_ = i;
    if (i >= 0) edit_ = ev_[i];
    else {
      memset(&edit_, 0, sizeof(edit_));
      struct tm d = {};
      d.tm_year = year_ - 1900;
      d.tm_mon = month_ - 1;
      d.tm_mday = selDay_;
      d.tm_hour = 9;
      d.tm_isdst = -1;
      edit_.when = mktime(&d);
      edit_.remind = -1;
    }
    lv_obj_t *box = Ui::sheet(i >= 0 ? "Edit event" : "New event", 440);
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) {
          CalendarApp *self = static_cast<CalendarApp *>(lv_event_get_user_data(e));
          self->eTitle_ = self->eNote_ = self->eWhen_ = self->eTimeBtn_ = nullptr;
        },
        LV_EVENT_DELETE, this);
    eTitle_ = Ui::input(box, "Title", Ui::InputKind::Text, sizeof(Event::title) - 1);
    lv_textarea_set_text(eTitle_, edit_.title);
    eWhen_ = Ui::label(box, "", Theme::text());
    lv_obj_set_style_text_font(eWhen_, Theme::font16(), 0);
    lv_obj_t *r = Ui::row(box, 8);
    lv_obj_set_width(r, lv_pct(100));
    lv_obj_t *db = Ui::button(r, "Date", false,
                              [](void *ud) {
                                CalendarApp *s = static_cast<CalendarApp *>(ud);
                                Kit::pickDate("Date", s->edit_.when,
                                              [](void *u, time_t t) {
                                                CalendarApp *x = static_cast<CalendarApp *>(u);
                                                x->edit_.when = t;
                                                x->showWhen();
                                              },
                                              s);
                              },
                              this);
    lv_obj_set_flex_grow(db, 1);
    eTimeBtn_ = Ui::button(r, "Time", false,
                           [](void *ud) {
                             CalendarApp *s = static_cast<CalendarApp *>(ud);
                             Kit::pickTime("Time", s->edit_.when, Settings::get().h24,
                                           [](void *u, time_t t) {
                                             CalendarApp *x = static_cast<CalendarApp *>(u);
                                             x->edit_.when = t;
                                             x->showWhen();
                                           },
                                           s);
                           },
                           this);
    lv_obj_set_flex_grow(eTimeBtn_, 1);
    Ui::toggleRow(box, "All day", edit_.allDay,
                  [](void *ud, int on) {
                    CalendarApp *s = static_cast<CalendarApp *>(ud);
                    s->edit_.allDay = on != 0;
                    s->showWhen();
                  },
                  this);
    int sel = 0;
    for (int k = 0; k < kRemindOpts; ++k)
      if (kRemindMin[k] == edit_.remind) sel = k;
    Ui::dropdown(box, kRemindName, sel, [](void *ud, int k) { static_cast<CalendarApp *>(ud)->edit_.remind = (int16_t)kRemindMin[k]; },
                 this);
    eNote_ = Ui::input(box, "Note (optional)", Ui::InputKind::Text, sizeof(Event::note) - 1);
    lv_textarea_set_text(eNote_, edit_.note);
    lv_obj_t *br = Ui::row(box, 8);
    lv_obj_set_width(br, lv_pct(100));
    if (i >= 0) {
      lv_obj_t *del = Ui::button(br, LV_SYMBOL_TRASH, false,
                                 [](void *ud) {
                                   CalendarApp *s = static_cast<CalendarApp *>(ud);
                                   if (s->edit_.remId) ReminderStore::remove(s->edit_.remId);
                                   memmove(&s->ev_[s->editIdx_], &s->ev_[s->editIdx_ + 1],
                                           sizeof(Event) * (size_t)(s->count_ - s->editIdx_ - 1));
                                   --s->count_;
                                   s->save();
                                   Ui::closeModal();
                                   s->highlight();
                                   s->showAgenda();
                                 },
                                 this);
      lv_obj_set_style_text_color(del, Theme::pal().error, 0);
      // hand the event to Reminders for an extra, independently editable reminder
      Ui::button(br, LV_SYMBOL_BELL, false,
                 [](void *ud) {
                   CalendarApp *s = static_cast<CalendarApp *>(ud);
                   Ui::closeModal();
                   AppManager::launch(AppId::Reminders,
                                      makeIntent("create", s->edit_.title, (int32_t)s->edit_.when));
                 },
                 this);
    }
    lv_obj_t *save = Ui::button(br, "Save", true, [](void *ud) { static_cast<CalendarApp *>(ud)->commit(); }, this);
    lv_obj_set_flex_grow(save, 1);
    showWhen();
    if (i < 0) lv_event_send(eTitle_, LV_EVENT_FOCUSED, nullptr);
  }

  void showWhen() {
    if (!eWhen_) return;
    struct tm t;
    TimeService::localFrom(edit_.when, t);
    char d[32], c[16];
    TimeService::formatDate(d, sizeof(d), t);
    TimeService::formatClock(c, sizeof(c), Settings::get().h24, t);
    if (edit_.allDay) lv_label_set_text_fmt(eWhen_, "%s, all day", d);
    else lv_label_set_text_fmt(eWhen_, "%s, %s", d, c);
    if (edit_.allDay) lv_obj_add_state(eTimeBtn_, LV_STATE_DISABLED);
    else lv_obj_clear_state(eTimeBtn_, LV_STATE_DISABLED);
  }

  void commit() {
    if (!eTitle_) return;
    Kit::firstLine(lv_textarea_get_text(eTitle_), edit_.title, sizeof(edit_.title));
    if (!edit_.title[0]) {
      Toast::warning("Give the event a title");
      return;
    }
    Kit::firstLine(lv_textarea_get_text(eNote_), edit_.note, sizeof(edit_.note));
    if (edit_.allDay) edit_.when = Kit::dayStart(edit_.when) + 9 * 3600; // reminders count from 09:00
    struct tm t;
    TimeService::localFrom(edit_.when, t);
    bool otherMonth = t.tm_year + 1900 != year_ || t.tm_mon + 1 != month_;
    if (editIdx_ >= 0) { // remove from this month; re-added below (possibly into another month's file)
      memmove(&ev_[editIdx_], &ev_[editIdx_ + 1], sizeof(Event) * (size_t)(count_ - editIdx_ - 1));
      --count_;
      save();
    }
    if (otherMonth) {
      year_ = t.tm_year + 1900;
      month_ = t.tm_mon + 1;
      load();
    }
    if (count_ >= kMax) {
      Toast::warning("That month is full");
      return;
    }
    if (edit_.remId) ReminderStore::remove(edit_.remId); // replaced by the new time below
    edit_.remId = 0;
    if (edit_.remind >= 0) {
      time_t at = edit_.when - (time_t)edit_.remind * 60;
      if (at > TimeService::now()) edit_.remId = ReminderStore::add(edit_.title, at, 0);
      if (edit_.remId) Toast::success("Event saved with a reminder");
      else Toast::info("Event saved. The reminder time has already passed.");
    }
    if (!edit_.id) edit_.id = nextId_++;
    ev_[count_++] = edit_;
    save();
    Ui::closeModal();
    selDay_ = t.tm_mday;
    showMonth();
  }
};
} // namespace

AppBase *createCalendarApp() { return new (std::nothrow) CalendarApp(); }
