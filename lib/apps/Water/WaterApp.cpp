#include "WaterApp.h"

#include <initializer_list>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Notifications.h"
#include "Settings.h"
#include "Stores.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
constexpr int kLog = 24;
constexpr int kHist = 7;

class WaterApp : public AppBase {
public:
  AppId id() const override { return AppId::Water; }
  const char *title() const override { return "Water"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    Ui::header(root, "Health & Water");
    static const char *const kTabs[] = {"Water", "BMI"};
    lv_obj_t *tabs = Ui::tabs(root, kTabs, 2, 0, [](void *ud, int i) { static_cast<WaterApp *>(ud)->show(i); }, this);
    lv_obj_set_width(tabs, 296);
    lv_obj_set_pos(tabs, 12, Ui::kHeaderH);
    for (int i = 0; i < 2; ++i) {
      pages_[i] = Ui::column(root, 8);
      lv_obj_set_size(pages_[i], 320, 432 - Ui::kHeaderH - 44);
      lv_obj_set_pos(pages_[i], 0, Ui::kHeaderH + 44);
    }
    buildWater(pages_[0]);
    buildBmi(pages_[1]);
    show(0);
  }

  void onResume() override {
    NotificationCenter::clearApp("Water");
    WaterLog::rollover();
    refreshWater();
  }

private:
  lv_obj_t *pages_[2] = {nullptr};
  // water
  lv_obj_t *arc_ = nullptr;
  lv_obj_t *pct_ = nullptr;
  lv_obj_t *amount_ = nullptr;
  lv_obj_t *logList_ = nullptr;
  lv_obj_t *chart_ = nullptr;
  lv_chart_series_t *series_ = nullptr;
  lv_obj_t *goalRow_ = nullptr;
  // bmi
  bool imperial_ = false;
  lv_obj_t *hIn_ = nullptr;
  lv_obj_t *h2In_ = nullptr;
  lv_obj_t *wIn_ = nullptr;
  lv_obj_t *hLbl_ = nullptr;
  lv_obj_t *wLbl_ = nullptr;
  lv_obj_t *bmiVal_ = nullptr;
  lv_obj_t *bmiCat_ = nullptr;
  lv_obj_t *bmiBar_ = nullptr;

  void show(int i) {
    for (int k = 0; k < 2; ++k) {
      if (k == i) lv_obj_clear_flag(pages_[k], LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(pages_[k], LV_OBJ_FLAG_HIDDEN);
    }
  }

  // ------------------------------------------------------------ water
  void buildWater(lv_obj_t *p) {
    lv_obj_t *ring = Ui::plain(p);
    lv_obj_set_size(ring, lv_pct(100), 180);
    arc_ = lv_arc_create(ring);
    lv_obj_set_size(arc_, 176, 176);
    lv_obj_center(arc_);
    lv_arc_set_rotation(arc_, 135);
    lv_arc_set_bg_angles(arc_, 0, 270);
    lv_arc_set_range(arc_, 0, 1000);
    lv_obj_remove_style(arc_, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(arc_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc_, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_, 14, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc_, Theme::pal().tile, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_, lv_color_hex(0x3E9BF7), LV_PART_INDICATOR);
    pct_ = Ui::label(ring, "0%", Theme::big());
    lv_obj_align(pct_, LV_ALIGN_CENTER, 0, -10);
    amount_ = Ui::label(ring, "", Theme::small());
    lv_obj_align(amount_, LV_ALIGN_CENTER, 0, 22);

    lv_obj_t *q = Ui::row(p, 6);
    lv_obj_set_width(q, lv_pct(100));
    static const int kQuick[] = {150, 250, 500};
    for (int k = 0; k < 3; ++k) {
      char t[16];
      snprintf(t, sizeof(t), "+%d", kQuick[k]);
      lv_obj_t *b = Ui::button(q, t, k == 1,
                               [](void *ud) {
                                 int ml = (int)(intptr_t)ud;
                                 WaterLog::add((uint32_t)ml, TimeService::now());
                                 AudioService::playTone(880, 40, 40);
                               },
                               (void *)(intptr_t)kQuick[k]);
      lv_obj_set_flex_grow(b, 1);
      lv_obj_add_event_cb(
          b, [](lv_event_t *e) { static_cast<WaterApp *>(lv_event_get_user_data(e))->afterAdd(); }, LV_EVENT_CLICKED,
          this);
    }
    lv_obj_t *custom = Ui::button(q, "Custom", false,
                                  [](void *ud) {
                                    Ui::prompt("Add water (ml)", "", "Add",
                                               [](void *u, const char *text) {
                                                 int ml = atoi(text);
                                                 if (ml < 1 || ml > 3000) {
                                                   Toast::warning("Enter 1 to 3000 ml");
                                                   return;
                                                 }
                                                 WaterLog::add((uint32_t)ml, TimeService::now());
                                                 static_cast<WaterApp *>(u)->afterAdd();
                                               },
                                               ud, Ui::InputKind::Number);
                                  },
                                  this);
    lv_obj_set_flex_grow(custom, 1);

    lv_obj_t *r2 = Ui::row(p, 6);
    lv_obj_set_width(r2, lv_pct(100));
    lv_obj_t *undo = Ui::button(r2, LV_SYMBOL_LEFT " Undo last", false,
                                [](void *ud) {
                                  if (!WaterLog::undoLast()) Toast::info("Nothing to undo today");
                                  static_cast<WaterApp *>(ud)->refreshWater();
                                },
                                this);
    lv_obj_set_flex_grow(undo, 1);
    lv_obj_t *goal = Ui::button(r2, "Daily goal", false,
                                [](void *ud) {
                                  char cur[12];
                                  snprintf(cur, sizeof(cur), "%lu", (unsigned long)WaterLog::goal());
                                  Ui::prompt("Daily goal (ml)", cur, "Save",
                                             [](void *u, const char *text) {
                                               int ml = atoi(text);
                                               if (ml < 500 || ml > 6000) {
                                                 Toast::warning("Choose 500 to 6000 ml");
                                                 return;
                                               }
                                               WaterLog::setGoal((uint32_t)ml);
                                               static_cast<WaterApp *>(u)->refreshWater();
                                             },
                                             ud, Ui::InputKind::Number);
                                },
                                this);
    lv_obj_set_flex_grow(goal, 1);

    Ui::toggleRow(p, "Reminders every 2 hours", Settings::get().waterRemind,
                  [](void *, int on) { Settings::update([on](SysSettings &s) { s.waterRemind = on != 0; }); }, nullptr);

    Ui::sectionTitle(p, "Last 7 days");
    lv_obj_t *cc = Ui::card(p);
    lv_obj_set_height(cc, 130);
    chart_ = lv_chart_create(cc);
    lv_obj_set_size(chart_, lv_pct(100), 100);
    lv_chart_set_type(chart_, LV_CHART_TYPE_BAR);
    lv_chart_set_point_count(chart_, kHist);
    lv_chart_set_div_line_count(chart_, 3, 0);
    lv_obj_set_style_bg_opa(chart_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chart_, 0, 0);
    lv_obj_set_style_line_color(chart_, Theme::pal().divider, 0);
    lv_obj_set_style_pad_column(chart_, 10, 0);
    lv_obj_set_style_radius(chart_, 4, LV_PART_ITEMS);
    series_ = lv_chart_add_series(chart_, lv_color_hex(0x3E9BF7), LV_CHART_AXIS_PRIMARY_Y);
    goalRow_ = Ui::label(cc, "", Theme::small());
    lv_obj_align(goalRow_, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    Ui::sectionTitle(p, "Today");
    logList_ = Ui::plain(p);
    lv_obj_set_size(logList_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(logList_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(logList_, 4, 0);
    refreshWater();
  }

  void afterAdd() {
    refreshWater();
    if (WaterLog::today() >= WaterLog::goal()) {
      static int64_t s_celebrated = -1; // once per day
      int64_t d = TimeService::daysSinceEpochLocal(TimeService::now());
      if (s_celebrated != d) {
        s_celebrated = d;
        Toast::success("Daily water goal reached!");
        AudioService::playSequence(SoundId::Success);
      }
    }
  }

  void refreshWater() {
    if (!arc_) return;
    uint32_t today = WaterLog::today(), goal = WaterLog::goal();
    uint32_t permille = goal ? today * 1000u / goal : 0;
    lv_arc_set_value(arc_, (int16_t)(permille > 1000 ? 1000 : permille));
    lv_label_set_text_fmt(pct_, "%lu%%", (unsigned long)(permille / 10));
    lv_label_set_text_fmt(amount_, "%lu / %lu ml", (unsigned long)today, (unsigned long)goal);

    WaterLog::Day days[kHist];
    int n = WaterLog::history(days, kHist);
    uint32_t mx = goal;
    for (int i = 0; i < n; ++i)
      if (days[i].ml > mx) mx = days[i].ml;
    lv_chart_set_range(chart_, LV_CHART_AXIS_PRIMARY_Y, 0, (lv_coord_t)(mx > 0 ? mx : 1));
    int met = 0;
    for (int k = 0; k < kHist; ++k) {
      int i = k - (kHist - n); // right-aligned: today is the last bar
      lv_coord_t v = i >= 0 ? (lv_coord_t)days[i].ml : 0;
      if (i >= 0 && days[i].ml >= goal) ++met;
      lv_chart_set_value_by_id(chart_, series_, (uint16_t)k, v);
    }
    lv_chart_refresh(chart_);
    lv_label_set_text_fmt(goalRow_, "Goal met on %d of the last %d days", met, n);

    lv_obj_clean(logList_);
    time_t times[kLog];
    uint32_t ml[kLog];
    int m = WaterLog::entries(times, ml, kLog);
    if (!m) {
      Ui::label(logList_, "Nothing logged yet today.", Theme::muted());
      return;
    }
    bool h24 = Settings::get().h24;
    for (int i = m - 1; i >= 0; --i) {
      char t[16], a[16];
      struct tm tm;
      TimeService::localFrom(times[i], tm);
      TimeService::formatClock(t, sizeof(t), h24, tm);
      snprintf(a, sizeof(a), "%lu ml", (unsigned long)ml[i]);
      Kit::kvRow(logList_, t, a);
    }
  }

  // ------------------------------------------------------------ BMI
  void buildBmi(lv_obj_t *p) {
    imperial_ = Settings::getInt("bmi", "imp", 0) != 0;
    static const char *const kUnits[] = {"Metric", "Imperial"};
    Ui::tabs(p, kUnits, 2, imperial_ ? 1 : 0,
             [](void *ud, int i) {
               WaterApp *self = static_cast<WaterApp *>(ud);
               self->imperial_ = i == 1;
               Settings::setInt("bmi", "imp", i);
               self->relabel();
             },
             this);
    hLbl_ = Ui::label(p, "", Theme::small());
    lv_obj_t *hr = Ui::row(p, 8);
    lv_obj_set_width(hr, lv_pct(100));
    hIn_ = Ui::input(hr, "", Ui::InputKind::Decimal, 6);
    lv_obj_set_flex_grow(hIn_, 1);
    h2In_ = Ui::input(hr, "in", Ui::InputKind::Decimal, 4);
    lv_obj_set_width(h2In_, 90);
    wLbl_ = Ui::label(p, "", Theme::small());
    wIn_ = Ui::input(p, "", Ui::InputKind::Decimal, 6);
    for (lv_obj_t *ta : {hIn_, h2In_, wIn_})
      Ui::onInputChanged(ta, [](void *ud) { static_cast<WaterApp *>(ud)->calcBmi(); }, this);
    lv_obj_t *card = Ui::card(p);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 6, 0);
    bmiVal_ = Ui::label(card, "-", Theme::huge());
    bmiCat_ = Ui::label(card, "Enter height and weight", Theme::muted());
    bmiBar_ = lv_bar_create(card);
    lv_obj_set_size(bmiBar_, lv_pct(100), 10);
    lv_bar_set_range(bmiBar_, 150, 400); // BMI x10
    lv_obj_set_style_bg_color(bmiBar_, Theme::pal().bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bmiBar_, LV_OPA_COVER, LV_PART_MAIN);
    Ui::labelWrap(p,
                  "WHO adult categories: under 18.5 underweight, 18.5 to 24.9 normal, 25 to 29.9 overweight, 30 and "
                  "above obese. Informational, not medical advice.",
                  Theme::small());
    relabel();
  }

  void relabel() {
    lv_textarea_set_text(hIn_, "");
    lv_textarea_set_text(h2In_, "");
    lv_textarea_set_text(wIn_, "");
    if (imperial_) {
      lv_label_set_text(hLbl_, "Height (feet and inches)");
      lv_textarea_set_placeholder_text(hIn_, "ft");
      lv_obj_clear_flag(h2In_, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(wLbl_, "Weight (lb)");
      lv_textarea_set_placeholder_text(wIn_, "lb");
    } else {
      lv_label_set_text(hLbl_, "Height (cm)");
      lv_textarea_set_placeholder_text(hIn_, "cm");
      lv_obj_add_flag(h2In_, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(wLbl_, "Weight (kg)");
      lv_textarea_set_placeholder_text(wIn_, "kg");
    }
    calcBmi();
  }

  void calcBmi() {
    double h = 0, h2 = 0, w = 0;
    bool okH = Kit::parseDouble(lv_textarea_get_text(hIn_), h);
    if (!Kit::parseDouble(lv_textarea_get_text(h2In_), h2)) h2 = 0;
    bool okW = Kit::parseDouble(lv_textarea_get_text(wIn_), w);
    double meters = imperial_ ? (h * 12.0 + h2) * 0.0254 : h / 100.0;
    double kg = imperial_ ? w * 0.45359237 : w;
    if (!okH || !okW || meters < 0.5 || meters > 2.6 || kg < 10 || kg > 400) {
      lv_label_set_text(bmiVal_, "-");
      lv_label_set_text(bmiCat_, "Enter height and weight");
      lv_obj_set_style_text_color(bmiCat_, Theme::pal().muted, 0);
      lv_bar_set_value(bmiBar_, 150, LV_ANIM_OFF);
      return;
    }
    double bmi = kg / (meters * meters);
    char v[16];
    Kit::fmtFixed(bmi, 1, false, v, sizeof(v));
    lv_label_set_text(bmiVal_, v);
    const char *cat;
    lv_color_t col;
    if (bmi < 18.5) {
      cat = "Underweight";
      col = Theme::pal().warning;
    } else if (bmi < 25) {
      cat = "Normal weight";
      col = Theme::pal().success;
    } else if (bmi < 30) {
      cat = "Overweight";
      col = Theme::pal().warning;
    } else {
      cat = "Obese";
      col = Theme::pal().error;
    }
    lv_label_set_text(bmiCat_, cat);
    lv_obj_set_style_text_color(bmiCat_, col, 0);
    lv_obj_set_style_bg_color(bmiBar_, col, LV_PART_INDICATOR);
    int x10 = (int)(bmi * 10 + 0.5);
    lv_bar_set_value(bmiBar_, x10 < 150 ? 150 : x10 > 400 ? 400 : x10, LV_ANIM_ON);
  }
};
} // namespace

AppBase *createWaterApp() { return new (std::nothrow) WaterApp(); }
