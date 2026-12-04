#include "MultiplyApp.h"

#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Settings.h"
#include "Toast.h"

namespace {
constexpr uint32_t kRoundMs = 60000;
const char *const kTableMap[] = {"2", "3", "4", "5", "6", "7", "\n", "8", "9", "10", "11", "12", ""};
const char *const kPadMap[] = {"7", "8", "9", "\n", "4", "5", "6", "\n", "1", "2", "3", "\n",
                               LV_SYMBOL_BACKSPACE, "0", LV_SYMBOL_OK, ""};

class MultiplyApp : public AppBase {
public:
  AppId id() const override { return AppId::Multiply; }
  const char *title() const override { return "Multiply"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    root_ = root;
    tables_ = (uint16_t)Settings::getInt("mult", "tables", 0x7FF); // bit0 = table 2
    mode_ = (int)Settings::getInt("mult", "mode", 0);
    Ui::header(root, "Multiply");
    buildSetup();
    buildGame();
    showSetup();
  }

  void onPause() override {
    if (timer_) lv_timer_pause(timer_);
    pausedAt_ = lv_tick_get();
  }
  void onResume() override {
    if (timer_ && running_) {
      start_ += lv_tick_elaps(pausedAt_); // the clock stops while away
      lv_timer_resume(timer_);
    }
  }
  void onDestroy() override {
    if (timer_) lv_timer_del(timer_);
    timer_ = nullptr;
    Settings::setInt("mult", "tables", tables_);
    Settings::setInt("mult", "mode", mode_);
  }
  bool onBack() override {
    if (running_ || !lv_obj_has_flag(game_, LV_OBJ_FLAG_HIDDEN)) {
      endRound(false);
      showSetup();
      return true;
    }
    return false;
  }

  void onTable(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    uint16_t id = lv_btnmatrix_get_selected_btn(bm);
    if (id > 10) return;
    uint16_t nt = (uint16_t)(tables_ ^ (1u << id));
    if (!nt) {
      lv_btnmatrix_set_btn_ctrl(bm, id, LV_BTNMATRIX_CTRL_CHECKED);
      Toast::warning("Pick at least one table");
      return;
    }
    tables_ = nt;
  }

  void onPad(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    const char *k = lv_btnmatrix_get_btn_text(bm, lv_btnmatrix_get_selected_btn(bm));
    if (!k || !running_) return;
    size_t n = strlen(input_);
    if (!strcmp(k, LV_SYMBOL_BACKSPACE)) {
      if (n) input_[n - 1] = 0;
    } else if (!strcmp(k, LV_SYMBOL_OK)) {
      if (n) check();
      return;
    } else if (n < 4) {
      input_[n] = k[0];
      input_[n + 1] = 0;
    }
    lv_label_set_text(answer_, input_[0] ? input_ : "?");
    // answers are checked as soon as they have the right number of digits
    char exp[8];
    snprintf(exp, sizeof(exp), "%d", expected_);
    if (strlen(input_) >= strlen(exp)) check();
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *setup_ = nullptr;
  lv_obj_t *game_ = nullptr;
  lv_obj_t *bestLbl_ = nullptr;
  lv_obj_t *lastLbl_ = nullptr;
  lv_obj_t *bar_ = nullptr;
  lv_obj_t *timeLbl_ = nullptr;
  lv_obj_t *qCard_ = nullptr;
  lv_obj_t *question_ = nullptr;
  lv_obj_t *answer_ = nullptr;
  lv_obj_t *scoreLbl_ = nullptr;
  lv_timer_t *timer_ = nullptr;
  uint16_t tables_ = 0x7FF;
  int mode_ = 0; // 0 multiply, 1 mixed with division
  bool running_ = false;
  uint32_t start_ = 0;
  uint32_t pausedAt_ = 0;
  int expected_ = 0;
  char input_[6] = "";
  int correct_ = 0, wrong_ = 0, streak_ = 0, bestStreak_ = 0;

  // ------------------------------------------------------------ setup
  void buildSetup() {
    setup_ = Ui::body(root_);
    Ui::sectionTitle(setup_, "Tables");
    lv_obj_t *tb = Kit::keypad(setup_, kTableMap, 296, 2 * 44 + 6, 6);
    lv_btnmatrix_set_btn_ctrl_all(tb, LV_BTNMATRIX_CTRL_CHECKABLE);
    for (int i = 0; i < 11; ++i)
      if (tables_ & (1u << i)) lv_btnmatrix_set_btn_ctrl(tb, (uint16_t)i, LV_BTNMATRIX_CTRL_CHECKED);
    KIT_EVENT(tb, MultiplyApp, onTable, LV_EVENT_VALUE_CHANGED);
    Ui::sectionTitle(setup_, "Mode");
    static const char *const kModes[] = {"Multiply", "Mixed with division"};
    Ui::tabs(setup_, kModes, 2, mode_,
             [](void *ud, int i) {
               MultiplyApp *self = static_cast<MultiplyApp *>(ud);
               self->mode_ = i;
               self->showBest();
             },
             this);
    bestLbl_ = Ui::label(setup_, "", Theme::muted());
    lastLbl_ = Ui::labelWrap(setup_, "", Theme::text());
    lv_obj_t *go = Ui::button(setup_, LV_SYMBOL_PLAY " Start 60 s drill", true,
                              [](void *ud) { static_cast<MultiplyApp *>(ud)->startRound(); }, this);
    lv_obj_set_width(go, lv_pct(100));
    showBest();
  }

  void showBest() {
    char key[8];
    snprintf(key, sizeof(key), "best%d", mode_);
    lv_label_set_text_fmt(bestLbl_, LV_SYMBOL_BULLET " Best score in this mode: %ld",
                          (long)Settings::getInt("mult", key, 0));
  }

  void showSetup() {
    lv_obj_clear_flag(setup_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(game_, LV_OBJ_FLAG_HIDDEN);
    showBest();
  }

  // ------------------------------------------------------------ game
  void buildGame() {
    game_ = Ui::plain(root_);
    lv_obj_set_size(game_, 320, 432 - Ui::kHeaderH);
    lv_obj_set_pos(game_, 0, Ui::kHeaderH);
    bar_ = lv_bar_create(game_);
    lv_obj_set_size(bar_, 230, 8);
    lv_obj_set_pos(bar_, 14, 8);
    lv_bar_set_range(bar_, 0, (int32_t)kRoundMs);
    lv_obj_add_style(bar_, Theme::indicator(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar_, Theme::pal().divider, 0);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, 0);
    timeLbl_ = Ui::label(game_, "60 s", Theme::muted());
    lv_obj_set_pos(timeLbl_, 256, 2);
    qCard_ = Ui::card(game_);
    lv_obj_set_size(qCard_, 292, 110);
    lv_obj_set_pos(qCard_, 14, 24);
    question_ = Ui::label(qCard_, "", Theme::huge());
    lv_obj_align(question_, LV_ALIGN_TOP_MID, 0, -4);
    answer_ = Ui::label(qCard_, "?", Theme::big());
    lv_obj_align(answer_, LV_ALIGN_BOTTOM_MID, 0, 4);
    scoreLbl_ = Ui::label(game_, "", Theme::muted());
    lv_obj_set_pos(scoreLbl_, 14, 140);
    lv_obj_t *pad = Kit::keypad(game_, kPadMap, 292, 432 - Ui::kHeaderH - 168, 6);
    lv_obj_set_pos(pad, 14, 162);
    lv_obj_set_style_text_font(pad, Theme::font20(), LV_PART_ITEMS);
    lv_btnmatrix_set_btn_ctrl(pad, 11, LV_BTNMATRIX_CTRL_CHECKED); // OK key in accent
    KIT_EVENT(pad, MultiplyApp, onPad, LV_EVENT_VALUE_CHANGED);
  }

  void startRound() {
    correct_ = wrong_ = streak_ = bestStreak_ = 0;
    running_ = true;
    start_ = lv_tick_get();
    lv_obj_add_flag(setup_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(game_, LV_OBJ_FLAG_HIDDEN);
    if (!timer_) timer_ = lv_timer_create([](lv_timer_t *t) { static_cast<MultiplyApp *>(t->user_data)->tick(); },
                                          100, this);
    else lv_timer_resume(timer_);
    nextQuestion();
    tick();
  }

  int pickTable() {
    int avail[11], n = 0;
    for (int i = 0; i < 11; ++i)
      if (tables_ & (1u << i)) avail[n++] = i + 2;
    return avail[Kit::randBelow((uint32_t)n)];
  }

  void nextQuestion() {
    int a = pickTable();
    int b = (int)Kit::randRange(1, 12);
    bool divide = mode_ == 1 && Kit::randBelow(2) == 1;
    if (divide) {
      lv_label_set_text_fmt(question_, "%d / %d", a * b, a);
      expected_ = b;
    } else {
      if (Kit::randBelow(2)) lv_label_set_text_fmt(question_, "%d x %d", a, b);
      else lv_label_set_text_fmt(question_, "%d x %d", b, a);
      expected_ = a * b;
    }
    input_[0] = 0;
    lv_label_set_text(answer_, "?");
  }

  void flash(bool ok) {
    lv_obj_set_style_bg_color(qCard_, ok ? Theme::pal().accent : Theme::pal().error, 0);
    lv_obj_set_style_bg_opa(qCard_, LV_OPA_COVER, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, qCard_);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_time(&a, 250);
    lv_anim_set_exec_cb(&a, [](void *o, int32_t v) {
      lv_obj_t *c = static_cast<lv_obj_t *>(o);
      if (v == 0) lv_obj_set_style_bg_color(c, Theme::pal().tile, 0); // back to the card colour
      else lv_obj_set_style_bg_opa(c, (lv_opa_t)(v / 2 + 127), 0);
    });
    lv_anim_set_ready_cb(&a, [](lv_anim_t *an) {
      lv_obj_t *c = static_cast<lv_obj_t *>(an->var);
      lv_obj_remove_local_style_prop(c, LV_STYLE_BG_COLOR, 0);
      lv_obj_remove_local_style_prop(c, LV_STYLE_BG_OPA, 0);
    });
    lv_anim_start(&a);
  }

  void check() {
    int v = atoi(input_);
    bool ok = v == expected_;
    if (ok) {
      ++correct_;
      ++streak_;
      if (streak_ > bestStreak_) bestStreak_ = streak_;
      AudioService::playSequence(SoundId::Tick);
    } else {
      ++wrong_;
      streak_ = 0;
      AudioService::playSequence(SoundId::Error);
    }
    flash(ok);
    lv_label_set_text_fmt(scoreLbl_, "Score %d   Streak %d   Missed %d", correct_, streak_, wrong_);
    nextQuestion();
  }

  void tick() {
    if (!running_) return;
    uint32_t el = lv_tick_elaps(start_);
    if (el >= kRoundMs) {
      endRound(true);
      return;
    }
    lv_bar_set_value(bar_, (int32_t)(kRoundMs - el), LV_ANIM_OFF);
    lv_label_set_text_fmt(timeLbl_, "%lu s", (unsigned long)((kRoundMs - el + 999) / 1000));
  }

  void endRound(bool finished) {
    if (!running_) return;
    running_ = false;
    if (timer_) lv_timer_pause(timer_);
    if (!finished) return;
    int total = correct_ + wrong_;
    int acc = total ? correct_ * 100 / total : 0;
    char key[8];
    snprintf(key, sizeof(key), "best%d", mode_);
    int best = (int)Settings::getInt("mult", key, 0);
    bool record = correct_ > best;
    if (record) Settings::setInt("mult", key, correct_);
    lv_label_set_text_fmt(lastLbl_, "%sLast round: %d correct, %d missed, %d%% accuracy, best streak %d",
                          record ? LV_SYMBOL_OK " New best! " : "", correct_, wrong_, acc, bestStreak_);
    AudioService::playSequence(record ? SoundId::Success : SoundId::Chime);
    showSetup();
  }
};
} // namespace

AppBase *createMultiplyApp() { return new (std::nothrow) MultiplyApp(); }
