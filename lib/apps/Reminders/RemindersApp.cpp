#include "RemindersApp.h"

#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "Notifications.h"
#include "Settings.h"
#include "Stores.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
const char *const kRepeat[4] = {"Once", "Daily", "Weekly", "Monthly"};

class RemindersApp : public AppBase {
public:
  AppId id() const override { return AppId::Reminders; }
  const char *title() const override { return "Reminders"; }

  ~RemindersApp() override { heap_caps_free(items_); }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    items_ = static_cast<Reminder *>(heap_caps_calloc(ReminderStore::kMax, sizeof(Reminder), MALLOC_CAP_SPIRAM));
    Ui::header(root, "Reminders", LV_SYMBOL_PLUS, [](void *ud) { static_cast<RemindersApp *>(ud)->edit(-1); }, this);
    static const char *const kTabs[] = {"Upcoming", "Past"};
    lv_obj_t *tabs = Ui::tabs(root, kTabs, 2, 0,
                              [](void *ud, int i) {
                                RemindersApp *self = static_cast<RemindersApp *>(ud);
                                self->tab_ = i;
                                self->refresh();
                              },
                              this);
    lv_obj_set_width(tabs, 296);
    lv_obj_set_pos(tabs, 12, Ui::kHeaderH);
    list_ = Ui::column(root, 6);
    lv_obj_set_size(list_, 320, 432 - Ui::kHeaderH - 44);
    lv_obj_set_pos(list_, 0, Ui::kHeaderH + 44);
    ticker_ = lv_timer_create([](lv_timer_t *t) { static_cast<RemindersApp *>(t->user_data)->refresh(); }, 30000, this);
    refresh();
    if (in.action) onIntent(in);
  }

  void onIntent(const Intent &in) override {
    if (!intentIs(in, "create")) return;
    edit(-1);
    if (editTitle_) lv_textarea_set_text(editTitle_, in.str);
    if (in.i0 > 0) {
      editWhen_ = (time_t)in.i0;
      showWhen();
    }
  }

  void onResume() override {
    NotificationCenter::clearApp("Reminders");
    refresh();
  }
  void onDestroy() override {
    lv_async_call_cancel(asyncRefresh, this);
    if (ticker_) lv_timer_del(ticker_);
    ticker_ = nullptr;
  }

private:
  struct RowCtx {
    RemindersApp *app;
    int idx;
  };
  lv_obj_t *list_ = nullptr;
  lv_timer_t *ticker_ = nullptr;
  Reminder *items_ = nullptr;
  int count_ = 0;
  int tab_ = 0;
  RowCtx ctx_[ReminderStore::kMax];
  // editor
  int editIdx_ = -1;
  time_t editWhen_ = 0;
  int editRepeat_ = 0;
  lv_obj_t *editTitle_ = nullptr;
  lv_obj_t *editWhenLbl_ = nullptr;

  static void asyncRefresh(void *ud) { static_cast<RemindersApp *>(ud)->refresh(); }

  bool isPast(const Reminder &r, time_t now) const { return r.fired || (r.repeat == 0 && r.when <= now); }

  void fmtWhen(time_t when, char *out, size_t cap) const {
    struct tm t;
    TimeService::localFrom(when, t);
    char d[24], c[16];
    TimeService::formatDate(d, sizeof(d), t);
    TimeService::formatClock(c, sizeof(c), Settings::get().h24, t);
    snprintf(out, cap, "%s, %s", d, c);
  }

  void refresh() {
    lv_obj_clean(list_);
    if (!items_) {
      Ui::labelWrap(list_, "Not enough memory to open Reminders.", Theme::error());
      return;
    }
    count_ = ReminderStore::list(items_, ReminderStore::kMax);
    time_t now = TimeService::now();
    int shown = 0;
    // upcoming: soonest first; past: most recent first
    for (int k = 0; k < count_; ++k) {
      int i = tab_ == 0 ? k : count_ - 1 - k;
      Reminder &r = items_[i];
      if (isPast(r, now) != (tab_ == 1)) continue;
      ++shown;
      ctx_[i] = RowCtx{this, i};
      char when[48], sub[80];
      fmtWhen(r.when, when, sizeof(when));
      snprintf(sub, sizeof(sub), "%s%s%s", when, r.repeat ? " \xE2\x80\xA2 " : "", r.repeat ? kRepeat[r.repeat] : "");
      if (tab_ == 0) {
        Ui::RowOpts o;
        o.icon = IconId::Reminders;
        o.subtitle = sub;
        lv_obj_t *row = Ui::listRow(list_, r.title, o,
                                    [](void *ud) {
                                      RowCtx *c = static_cast<RowCtx *>(ud);
                                      c->app->edit(c->idx);
                                    },
                                    &ctx_[i]);
        lv_obj_t *sw = lv_switch_create(row);
        lv_obj_add_style(sw, Theme::btn(), LV_PART_MAIN);
        lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_pad_all(sw, 0, LV_PART_MAIN);
        lv_obj_add_style(sw, Theme::indicator(), LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_style(sw, Theme::knob(), LV_PART_KNOB);
        lv_obj_set_size(sw, 48, 26);
        if (r.enabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
        lv_obj_add_event_cb(
            sw,
            [](lv_event_t *e) {
              RowCtx *c = static_cast<RowCtx *>(lv_event_get_user_data(e));
              c->app->setEnabled(c->idx, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
            },
            LV_EVENT_VALUE_CHANGED, &ctx_[i]);
      } else {
        Ui::RowOpts o;
        o.icon = IconId::Reminders;
        o.subtitle = sub;
        o.right = r.fired ? "Done" : "Missed";
        Ui::listRow(list_, r.title, o,
                    [](void *ud) {
                      RowCtx *c = static_cast<RowCtx *>(ud);
                      c->app->edit(c->idx);
                    },
                    &ctx_[i]);
      }
    }
    if (!shown) {
      Ui::emptyState(list_, IconId::Reminders, tab_ == 0 ? "Nothing coming up. Tap + to add a reminder." :
                                                         "No past reminders.");
      return;
    }
    if (tab_ == 1) {
      lv_obj_t *b = Ui::button(list_, "Clear past reminders", false,
                               [](void *ud) {
                                 Ui::confirm("Clear past", "Delete every past one-time reminder?", "Clear",
                                             [](void *u) { static_cast<RemindersApp *>(u)->clearPast(); }, ud, true);
                               },
                               this);
      lv_obj_set_width(b, lv_pct(100));
    }
  }

  void setEnabled(int i, bool on) {
    Reminder r = items_[i];
    r.enabled = on;
    if (on && r.repeat == 0 && r.when <= TimeService::now()) {
      Toast::warning("That time has passed. Edit the reminder to set a new time.");
      lv_async_call(asyncRefresh, this);
      return;
    }
    ReminderStore::update(r);
  }

  void clearPast() {
    time_t now = TimeService::now();
    int n = 0;
    for (int i = 0; i < count_; ++i)
      if (isPast(items_[i], now) && items_[i].repeat == 0 && ReminderStore::remove(items_[i].id)) ++n;
    char msg[40];
    snprintf(msg, sizeof(msg), "Removed %d reminder%s", n, n == 1 ? "" : "s");
    Toast::info(msg);
    refresh();
  }

  // ------------------------------------------------------------ editor
  void edit(int i) {
    if (i < 0 && count_ >= ReminderStore::kMax) {
      Toast::warning("Reminder list is full (64)");
      return;
    }
    editIdx_ = i;
    if (i >= 0) {
      editWhen_ = items_[i].when;
      editRepeat_ = items_[i].repeat;
    } else {
      // next full hour
      editWhen_ = (TimeService::now() / 3600 + 1) * 3600;
      editRepeat_ = 0;
    }
    lv_obj_t *box = Ui::sheet(i >= 0 ? "Edit reminder" : "New reminder", i >= 0 ? 380 : 330);
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) {
          RemindersApp *self = static_cast<RemindersApp *>(lv_event_get_user_data(e));
          self->editTitle_ = self->editWhenLbl_ = nullptr;
        },
        LV_EVENT_DELETE, this);
    editTitle_ = Ui::input(box, "Remind me to...", Ui::InputKind::Text, sizeof(Reminder::title) - 1);
    if (i >= 0) lv_textarea_set_text(editTitle_, items_[i].title);
    editWhenLbl_ = Ui::label(box, "", Theme::text());
    lv_obj_set_style_text_font(editWhenLbl_, Theme::font16(), 0);
    showWhen();
    lv_obj_t *r = Ui::row(box, 8);
    lv_obj_t *db = Ui::button(r, "Date", false,
                              [](void *ud) {
                                RemindersApp *self = static_cast<RemindersApp *>(ud);
                                Kit::pickDate("Date", self->editWhen_,
                                              [](void *u, time_t t) {
                                                RemindersApp *s = static_cast<RemindersApp *>(u);
                                                s->editWhen_ = t;
                                                s->showWhen();
                                              },
                                              self);
                              },
                              this);
    lv_obj_set_flex_grow(db, 1);
    lv_obj_t *tb = Ui::button(r, "Time", false,
                              [](void *ud) {
                                RemindersApp *self = static_cast<RemindersApp *>(ud);
                                Kit::pickTime("Time", self->editWhen_, Settings::get().h24,
                                              [](void *u, time_t t) {
                                                RemindersApp *s = static_cast<RemindersApp *>(u);
                                                s->editWhen_ = t;
                                                s->showWhen();
                                              },
                                              self);
                              },
                              this);
    lv_obj_set_flex_grow(tb, 1);
    Ui::tabs(box, kRepeat, 4, editRepeat_, [](void *ud, int k) { static_cast<RemindersApp *>(ud)->editRepeat_ = k; },
             this);
    lv_obj_t *save = Ui::button(box, "Save", true, [](void *ud) { static_cast<RemindersApp *>(ud)->commit(); }, this);
    lv_obj_set_width(save, lv_pct(100));
    if (i >= 0) {
      lv_obj_t *del = Ui::button(box, LV_SYMBOL_TRASH " Delete", false,
                                 [](void *ud) {
                                   RemindersApp *self = static_cast<RemindersApp *>(ud);
                                   ReminderStore::remove(self->items_[self->editIdx_].id);
                                   Ui::closeModal();
                                   self->refresh();
                                 },
                                 this);
      lv_obj_set_width(del, lv_pct(100));
      lv_obj_set_style_text_color(del, Theme::pal().error, 0);
    } else {
      lv_event_send(editTitle_, LV_EVENT_FOCUSED, nullptr);
    }
  }

  void showWhen() {
    if (!editWhenLbl_) return;
    char w[48];
    fmtWhen(editWhen_, w, sizeof(w));
    lv_label_set_text_fmt(editWhenLbl_, LV_SYMBOL_BELL " %s", w);
  }

  void commit() {
    if (!editTitle_) return;
    char title[64];
    Kit::firstLine(lv_textarea_get_text(editTitle_), title, sizeof(title));
    if (!title[0]) {
      Toast::warning("Give the reminder a title");
      return;
    }
    if (editRepeat_ == 0 && editWhen_ <= TimeService::now()) {
      Toast::warning("Pick a time in the future");
      return;
    }
    if (editIdx_ >= 0) {
      Reminder r = items_[editIdx_];
      strlcpy(r.title, title, sizeof(r.title));
      r.when = editWhen_;
      r.repeat = (uint8_t)editRepeat_;
      r.enabled = true;
      r.fired = false;
      ReminderStore::update(r);
    } else if (!ReminderStore::add(title, editWhen_, (uint8_t)editRepeat_)) {
      Toast::error("Could not add the reminder");
      return;
    }
    Ui::closeModal();
    Toast::success("Reminder saved");
    refresh();
  }
};
} // namespace

AppBase *createRemindersApp() { return new (std::nothrow) RemindersApp(); }
