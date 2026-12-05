#include "HabitsApp.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Storage.h"
#include "TimeService.h"
#include "Toast.h"
#include "os_logic/misc.h"

namespace {
constexpr int kMax = 8;
constexpr int kDays = 7;
constexpr const char *kPath = FS_ROOT "/habits.json";
constexpr lv_coord_t kCell = 26;

struct Habit {
  char name[24];
  uint64_t history; // bit i = done i days ago
};

class HabitsApp : public AppBase {
public:
  AppId id() const override { return AppId::Habits; }
  const char *title() const override { return "Habits"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    Ui::header(root, "Habits", LV_SYMBOL_PLUS, [](void *ud) { static_cast<HabitsApp *>(ud)->addHabit(); }, this);
    body_ = Ui::body(root);
    load();
    refresh();
  }

  void onResume() override {
    if (TimeService::daysSinceEpochLocal(TimeService::now()) != day_) { // the day changed while paused
      load();
      refresh();
    }
  }
  void onDestroy() override { lv_async_call_cancel(asyncRefresh, this); }

private:
  struct Ctx {
    HabitsApp *app;
    int idx;
  };
  lv_obj_t *body_ = nullptr;
  Habit habits_[kMax];
  int count_ = 0;
  int64_t day_ = 0;
  Ctx cellCtx_[kMax * kDays];
  Ctx nameCtx_[kMax];
  int menuFor_ = -1;

  static void asyncRefresh(void *ud) { static_cast<HabitsApp *>(ud)->refresh(); }

  void load() {
    count_ = 0;
    day_ = TimeService::daysSinceEpochLocal(TimeService::now());
    JsonDocument doc(Json::psram());
    Storage::loadJson(kPath, doc);
    int64_t saved = doc["day"] | day_;
    int shift = (int)(day_ - saved);
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (count_ >= kMax) break;
      Habit &h = habits_[count_++];
      strlcpy(h.name, o["n"] | "Habit", sizeof(h.name));
      uint64_t bits = o["h"] | (uint64_t)0;
      h.history = shift > 0 ? oslogic::habitShiftDays(bits, shift) : bits;
    }
    if (shift > 0) save();
  }

  void save() {
    JsonDocument doc(Json::psram());
    doc["day"] = day_;
    JsonArray arr = doc["items"].to<JsonArray>();
    for (int i = 0; i < count_; ++i) {
      JsonObject o = arr.add<JsonObject>();
      o["n"] = habits_[i].name;
      o["h"] = habits_[i].history;
    }
    if (!Storage::saveJson(kPath, doc)) Toast::error("Could not save habits");
  }

  void refresh() {
    lv_obj_clean(body_);
    if (!count_) {
      Ui::emptyState(body_, IconId::Habits, "Track up to 8 daily habits. Tap + to add the first one.");
      return;
    }
    // column headings: weekday letters, oldest on the left, today on the right
    lv_obj_t *head = Ui::row(body_, 4);
    lv_obj_set_width(head, lv_pct(100));
    lv_obj_t *sp = Ui::label(head, "Last 7 days", Theme::small());
    lv_obj_set_width(sp, 100);
    time_t now = TimeService::now();
    for (int c = 0; c < kDays; ++c) {
      struct tm t;
      TimeService::localFrom(now - (time_t)(kDays - 1 - c) * 86400, t);
      char wd[3] = {TimeService::weekdayShort(t.tm_wday)[0], TimeService::weekdayShort(t.tm_wday)[1], 0};
      lv_obj_t *l = Ui::label(head, c == kDays - 1 ? "Now" : wd, c == kDays - 1 ? Theme::accentText() : Theme::small());
      lv_obj_set_width(l, kCell);
      lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    for (int i = 0; i < count_; ++i) addHabitRow(i);
    int doneToday = 0;
    for (int i = 0; i < count_; ++i) doneToday += (int)(habits_[i].history & 1u);
    char foot[80];
    snprintf(foot, sizeof(foot), "%d of %d done today \xE2\x80\xA2 tap a day to toggle, hold a name to edit", doneToday,
             count_);
    Ui::labelWrap(body_, foot, Theme::small());
  }

  void addHabitRow(int i) {
    Habit &h = habits_[i];
    lv_obj_t *card = Ui::card(body_);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(card, 8, 0);
    lv_obj_t *r = Ui::row(card, 4);
    lv_obj_set_width(r, lv_pct(100));
    lv_obj_t *nm = Ui::label(r, h.name, Theme::text());
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    lv_obj_set_width(nm, 96);
    lv_obj_add_flag(nm, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(nm, 8);
    nameCtx_[i] = Ctx{this, i};
    lv_obj_add_event_cb(
        nm,
        [](lv_event_t *e) {
          lv_indev_wait_release(lv_indev_get_act());
          Ctx *c = static_cast<Ctx *>(lv_event_get_user_data(e));
          c->app->habitMenu(c->idx);
        },
        LV_EVENT_LONG_PRESSED, &nameCtx_[i]);
    for (int c = 0; c < kDays; ++c) {
      int ago = kDays - 1 - c;
      bool done = (h.history >> ago) & 1u;
      lv_obj_t *cell = lv_obj_create(r);
      lv_obj_remove_style_all(cell);
      lv_obj_set_size(cell, kCell, kCell);
      lv_obj_set_style_radius(cell, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
      lv_obj_set_style_bg_color(cell, done ? Theme::pal().accent : Theme::pal().bg, 0);
      lv_obj_set_style_border_width(cell, ago == 0 ? 2 : 1, 0);
      lv_obj_set_style_border_color(cell, ago == 0 ? Theme::pal().accent : Theme::pal().divider, 0);
      lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_ext_click_area(cell, 3);
      if (done) {
        lv_obj_t *ck = lv_label_create(cell);
        lv_label_set_text(ck, LV_SYMBOL_OK);
        lv_obj_set_style_text_font(ck, Theme::font12(), 0);
        lv_obj_set_style_text_color(ck, Theme::pal().ink, 0);
        lv_obj_center(ck);
      }
      cellCtx_[i * kDays + c] = Ctx{this, i * kDays + ago};
      lv_obj_add_event_cb(
          cell,
          [](lv_event_t *e) {
            Ctx *x = static_cast<Ctx *>(lv_event_get_user_data(e));
            x->app->toggle(x->idx / kDays, x->idx % kDays);
          },
          LV_EVENT_CLICKED, &cellCtx_[i * kDays + c]);
    }
    int cur = oslogic::habitCurrentStreak(h.history);
    int best = oslogic::habitBestStreak(h.history);
    char st[64];
    snprintf(st, sizeof(st), "Streak %d day%s \xE2\x80\xA2 best %d \xE2\x80\xA2 %d of last 30 days", cur,
             cur == 1 ? "" : "s", best, __builtin_popcountll(h.history & ((1ull << 30) - 1)));
    lv_obj_t *sl = Ui::label(card, st, cur ? Theme::accentText() : Theme::small());
    lv_obj_set_style_text_font(sl, Theme::font12(), 0);
  }

  void toggle(int habit, int ago) {
    habits_[habit].history ^= (uint64_t)1 << ago;
    if (ago == 0 && (habits_[habit].history & 1u)) AudioService::playSequence(SoundId::Success);
    save();
    lv_async_call(asyncRefresh, this);
  }

  void addHabit() {
    if (count_ >= kMax) {
      Toast::warning("Up to 8 habits");
      return;
    }
    Ui::prompt("New habit", "", "Add",
               [](void *ud, const char *text) {
                 HabitsApp *self = static_cast<HabitsApp *>(ud);
                 char n[24];
                 Kit::firstLine(text, n, sizeof(n));
                 if (!n[0] || self->count_ >= kMax) return;
                 Habit &h = self->habits_[self->count_++];
                 strlcpy(h.name, n, sizeof(h.name));
                 h.history = 0;
                 self->save();
                 self->refresh();
               },
               this);
  }

  void habitMenu(int i) {
    menuFor_ = i;
    static const char *const kItems[] = {"Rename", "Clear history", "Delete"};
    Ui::actionSheet(habits_[i].name, kItems, 3, [](void *ud, int k) { static_cast<HabitsApp *>(ud)->menuPick(k); },
                    this);
  }

  void menuPick(int k) {
    if (menuFor_ < 0 || menuFor_ >= count_) return;
    if (k == 0) {
      Ui::prompt("Rename habit", habits_[menuFor_].name, "Save",
                 [](void *ud, const char *text) {
                   HabitsApp *self = static_cast<HabitsApp *>(ud);
                   char n[24];
                   Kit::firstLine(text, n, sizeof(n));
                   if (!n[0]) return;
                   strlcpy(self->habits_[self->menuFor_].name, n, sizeof(n));
                   self->save();
                   self->refresh();
                 },
                 this);
    } else if (k == 1) {
      Ui::confirm("Clear history", "Remove every check mark of this habit?", "Clear",
                  [](void *ud) {
                    HabitsApp *self = static_cast<HabitsApp *>(ud);
                    self->habits_[self->menuFor_].history = 0;
                    self->save();
                    self->refresh();
                  },
                  this, true);
    } else {
      Ui::confirm("Delete habit", "Delete this habit and its history?", "Delete",
                  [](void *ud) {
                    HabitsApp *self = static_cast<HabitsApp *>(ud);
                    int i = self->menuFor_;
                    memmove(&self->habits_[i], &self->habits_[i + 1], sizeof(Habit) * (size_t)(self->count_ - i - 1));
                    --self->count_;
                    self->menuFor_ = -1;
                    self->save();
                    self->refresh();
                  },
                  this, true);
    }
  }
};
} // namespace

AppBase *createHabitsApp() { return new (std::nothrow) HabitsApp(); }
