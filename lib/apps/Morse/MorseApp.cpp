#include "MorseApp.h"

#include <initializer_list>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AudioService.h"
#include "LedService.h"
#include "Settings.h"
#include "Toast.h"
#include "os_logic/morse.h"

namespace {
constexpr int kMaxSteps = 1024;
constexpr uint16_t kToneHz = 600;

struct Step {
  bool on;
  uint16_t ms;
};

class MorseApp : public AppBase {
public:
  AppId id() const override { return AppId::Morse; }
  const char *title() const override { return "Morse"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    root_ = root;
    wpm_ = (int)Settings::getInt("morse", "wpm", 15);
    eff_ = (int)Settings::getInt("morse", "eff", wpm_);
    outFlags_ = (uint8_t)Settings::getInt("morse", "out", 0x01);
    Ui::header(root, "Morse");
    static const char *const kTabs[] = {"Encode", "Decode", "Chart"};
    lv_obj_t *tabs = Ui::tabs(root, kTabs, 3, 0, [](void *ud, int i) { static_cast<MorseApp *>(ud)->showTab(i); },
                              this);
    lv_obj_set_width(tabs, 296);
    lv_obj_set_pos(tabs, 12, Ui::kHeaderH);
    for (int i = 0; i < 3; ++i) {
      panels_[i] = Ui::column(root, 8);
      lv_obj_set_size(panels_[i], 320, 432 - Ui::kHeaderH - 42);
      lv_obj_set_pos(panels_[i], 0, Ui::kHeaderH + 42);
    }
    buildEncode(panels_[0]);
    buildDecode(panels_[1]);
    buildChart(panels_[2]);
    flash_ = lv_obj_create(root);
    lv_obj_remove_style_all(flash_);
    lv_obj_set_size(flash_, 320, 432);
    lv_obj_set_style_bg_color(flash_, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(flash_, LV_OPA_COVER, 0);
    lv_obj_add_flag(flash_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(flash_, LV_OBJ_FLAG_CLICKABLE);
    steps_ = static_cast<Step *>(heap_caps_malloc(sizeof(Step) * kMaxSteps, MALLOC_CAP_SPIRAM));
    gapTimer_ = lv_timer_create([](lv_timer_t *t) { static_cast<MorseApp *>(t->user_data)->gapTick(); }, 50, this);
    showTab(0);
  }

  void onPause() override {
    stopPlayback();
    persist();
  }
  void onDestroy() override {
    stopPlayback();
    persist();
    if (gapTimer_) lv_timer_del(gapTimer_);
    gapTimer_ = nullptr;
    if (steps_) heap_caps_free(steps_);
    steps_ = nullptr;
  }

  void onKeyEvent(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    uint32_t now = lv_tick_get();
    if (c == LV_EVENT_PRESSED) {
      pressAt_ = now;
      lastRelease_ = 0;
      if (outFlags_ & 1) AudioService::playTone(kToneHz, 3000, 70, false);
      LedService::set(LedService::Layer::App, LedService::Effect::Solid, 255, 140, 40);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
      AudioService::stop();
      LedService::clear(LedService::Layer::App);
      uint32_t d = now - pressAt_;
      // adaptive dot length: dashes are ~3 dots, the threshold sits at 2 dots
      bool dash = d > dotEst_ * 2;
      if (dash) dotEst_ = (dotEst_ * 3 + d / 3) / 4;
      else dotEst_ = (dotEst_ * 3 + d) / 4;
      if (dotEst_ < 40) dotEst_ = 40;
      if (dotEst_ > 400) dotEst_ = 400;
      size_t n = strlen(sym_);
      if (n < sizeof(sym_) - 1) {
        sym_[n] = dash ? '-' : '.';
        sym_[n + 1] = 0;
      }
      lastRelease_ = now;
      wordPending_ = true;
      refreshDecode();
    }
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *panels_[3] = {nullptr};
  lv_obj_t *flash_ = nullptr;
  // encode
  lv_obj_t *encIn_ = nullptr;
  lv_obj_t *encOut_ = nullptr;
  lv_obj_t *playBtn_ = nullptr;
  lv_obj_t *wpmLbl_ = nullptr;
  int wpm_ = 15;
  int eff_ = 15;
  uint8_t outFlags_ = 1; // bit0 sound, bit1 LED, bit2 screen
  Step *steps_ = nullptr;
  int stepCount_ = 0;
  int stepIdx_ = 0;
  lv_timer_t *playTimer_ = nullptr;
  // decode
  lv_obj_t *decText_ = nullptr;
  lv_obj_t *decSym_ = nullptr;
  lv_obj_t *typedIn_ = nullptr;
  lv_obj_t *typedOut_ = nullptr;
  lv_timer_t *gapTimer_ = nullptr;
  char sym_[12] = "";
  char decoded_[160] = "";
  uint32_t pressAt_ = 0;
  uint32_t lastRelease_ = 0;
  uint32_t dotEst_ = 120;
  bool wordPending_ = false;

  void persist() {
    Settings::setInt("morse", "wpm", wpm_);
    Settings::setInt("morse", "eff", eff_);
    Settings::setInt("morse", "out", outFlags_);
  }

  void showTab(int i) {
    stopPlayback();
    for (int k = 0; k < 3; ++k) {
      if (k == i) lv_obj_clear_flag(panels_[k], LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(panels_[k], LV_OBJ_FLAG_HIDDEN);
    }
  }

  // ------------------------------------------------------------ encode
  void buildEncode(lv_obj_t *p) {
    encIn_ = Ui::input(p, "Type text to translate", Ui::InputKind::Text, 120);
    lv_textarea_set_text(encIn_, "SOS");
    Ui::onInputChanged(encIn_, [](void *ud) { static_cast<MorseApp *>(ud)->updateEncode(); }, this);
    lv_obj_t *card = Ui::card(p);
    encOut_ = Ui::labelWrap(card, "", Theme::text());
    lv_obj_set_style_text_font(encOut_, Theme::font20(), 0);
    playBtn_ = Ui::button(p, LV_SYMBOL_PLAY " Play", true, [](void *ud) { static_cast<MorseApp *>(ud)->togglePlay(); },
                          this);
    lv_obj_set_width(playBtn_, lv_pct(100));
    wpmLbl_ = Ui::label(p, "", Theme::muted());
    Ui::sliderRow(p, "Speed (WPM)", 5, 30, wpm_,
                  [](void *ud, int v) {
                    MorseApp *self = static_cast<MorseApp *>(ud);
                    self->wpm_ = v;
                    if (self->eff_ > v) self->eff_ = v;
                    self->updateWpm();
                  },
                  this);
    Ui::sliderRow(p, "Farnsworth spacing (WPM)", 5, 30, eff_,
                  [](void *ud, int v) {
                    MorseApp *self = static_cast<MorseApp *>(ud);
                    self->eff_ = v > self->wpm_ ? self->wpm_ : v;
                    self->updateWpm();
                  },
                  this);
    static const char *const kOut[] = {"Sound (600 Hz)", "RGB LED", "Screen flash"};
    for (int i = 0; i < 3; ++i) {
      outCtx_[i] = {this, i};
      Ui::toggleRow(p, kOut[i], (outFlags_ >> i) & 1,
                    [](void *ud, int on) {
                      OutCtx *c = static_cast<OutCtx *>(ud);
                      if (on) c->app->outFlags_ |= (uint8_t)(1u << c->bit);
                      else c->app->outFlags_ &= (uint8_t)~(1u << c->bit);
                    },
                    &outCtx_[i]);
    }
    updateEncode();
    updateWpm();
  }

  struct OutCtx {
    MorseApp *app;
    int bit;
  };
  OutCtx outCtx_[3];

  void updateWpm() {
    lv_label_set_text_fmt(wpmLbl_, "%d WPM characters, %d WPM spacing", wpm_, eff_);
  }

  void updateEncode() {
    static char out[600];
    oslogic::morseEncode(lv_textarea_get_text(encIn_), out, sizeof(out));
    lv_label_set_text(encOut_, out[0] ? out : "-");
  }

  void addStep(bool on, int ms) {
    if (!steps_ || stepCount_ >= kMaxSteps || ms <= 0) return;
    if (stepCount_ && steps_[stepCount_ - 1].on == on) { // merge consecutive gaps
      steps_[stepCount_ - 1].ms = (uint16_t)(steps_[stepCount_ - 1].ms + ms);
      return;
    }
    steps_[stepCount_++] = {on, (uint16_t)ms};
  }

  void buildSteps() {
    stepCount_ = 0;
    oslogic::MorseTiming t = oslogic::morseTiming(wpm_, eff_);
    const char *text = lv_textarea_get_text(encIn_);
    bool firstChar = true, pendingWord = false;
    for (const char *p = text; *p; ++p) {
      if (*p == ' ') {
        pendingWord = !firstChar;
        continue;
      }
      const char *code = oslogic::morseFor(*p);
      if (!code) continue;
      if (!firstChar) addStep(false, pendingWord ? t.wordGapMs : t.charGapMs);
      pendingWord = false;
      firstChar = false;
      for (const char *c = code; *c; ++c) {
        if (c != code) addStep(false, t.intraMs);
        addStep(true, *c == '-' ? t.dashMs : t.dotMs);
      }
    }
  }

  void output(bool on, uint16_t ms) {
    if (on) {
      if (outFlags_ & 1) AudioService::playTone(kToneHz, ms, 70, false);
      if (outFlags_ & 2) LedService::set(LedService::Layer::App, LedService::Effect::Solid, 255, 255, 255);
      if (outFlags_ & 4) {
        lv_obj_clear_flag(flash_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(flash_);
      }
    } else {
      LedService::clear(LedService::Layer::App);
      lv_obj_add_flag(flash_, LV_OBJ_FLAG_HIDDEN);
    }
  }

  void togglePlay() {
    if (playTimer_) {
      stopPlayback();
      return;
    }
    buildSteps();
    if (!stepCount_) {
      Toast::info("Nothing to play");
      return;
    }
    stepIdx_ = 0;
    Ui::setButtonText(playBtn_, LV_SYMBOL_STOP " Stop");
    output(steps_[0].on, steps_[0].ms);
    playTimer_ = lv_timer_create([](lv_timer_t *t) { static_cast<MorseApp *>(t->user_data)->playTick(); },
                                 steps_[0].ms, this);
  }

  void playTick() {
    ++stepIdx_;
    if (stepIdx_ >= stepCount_) {
      stopPlayback();
      return;
    }
    output(steps_[stepIdx_].on, steps_[stepIdx_].ms);
    lv_timer_set_period(playTimer_, steps_[stepIdx_].ms);
  }

  void stopPlayback() {
    if (playTimer_) {
      lv_timer_del(playTimer_);
      playTimer_ = nullptr;
    }
    if (flash_) output(false, 0);
    if (playBtn_) Ui::setButtonText(playBtn_, LV_SYMBOL_PLAY " Play");
  }

  // ------------------------------------------------------------ decode
  void buildDecode(lv_obj_t *p) {
    Ui::labelWrap(p, "Tap key: short press = dot, long press = dash", Theme::small());
    lv_obj_t *card = Ui::card(p);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    decText_ = Ui::labelWrap(card, "", Theme::text());
    lv_obj_set_style_text_font(decText_, Theme::font20(), 0);
    decSym_ = Ui::label(card, "", Theme::accentText());
    lv_obj_t *keyRow = Ui::row(p, 0);
    lv_obj_set_flex_align(keyRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *key = lv_btn_create(keyRow);
    lv_obj_remove_style_all(key);
    lv_obj_add_style(key, Theme::accent(), 0);
    lv_obj_add_style(key, Theme::accentPressed(), LV_STATE_PRESSED);
    lv_obj_set_style_radius(key, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(key, 120, 120);
    lv_obj_t *kl = lv_label_create(key);
    lv_label_set_text(kl, "KEY");
    lv_obj_set_style_text_font(kl, Theme::font20(), 0);
    lv_obj_center(kl);
    for (lv_event_code_t c : {LV_EVENT_PRESSED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
      lv_obj_add_event_cb(key, [](lv_event_t *e) { static_cast<MorseApp *>(lv_event_get_user_data(e))->onKeyEvent(e); },
                          c, this);
    lv_obj_t *clr = Ui::button(p, LV_SYMBOL_TRASH " Clear", false,
                               [](void *ud) {
                                 MorseApp *self = static_cast<MorseApp *>(ud);
                                 self->decoded_[0] = 0;
                                 self->sym_[0] = 0;
                                 self->refreshDecode();
                               },
                               this);
    lv_obj_set_width(clr, lv_pct(100));
    Ui::sectionTitle(p, "Or type dots and dashes");
    typedIn_ = Ui::input(p, ".- -... / -.-.", Ui::InputKind::Text, 200);
    lv_textarea_set_accepted_chars(typedIn_, ".-/ ");
    Ui::onInputChanged(typedIn_, [](void *ud) { static_cast<MorseApp *>(ud)->updateTyped(); }, this);
    typedOut_ = Ui::labelWrap(p, "", Theme::text());
    lv_obj_set_style_text_font(typedOut_, Theme::font20(), 0);
    refreshDecode();
  }

  void commitSymbol() {
    if (!sym_[0]) return;
    char c = oslogic::charForMorse(sym_);
    size_t n = strlen(decoded_);
    if (n < sizeof(decoded_) - 2) {
      decoded_[n] = c ? c : '?';
      decoded_[n + 1] = 0;
    }
    sym_[0] = 0;
  }

  void gapTick() {
    if (!lastRelease_ || lv_obj_has_flag(panels_[1], LV_OBJ_FLAG_HIDDEN)) return;
    uint32_t idle = lv_tick_get() - lastRelease_;
    if (sym_[0] && idle > dotEst_ * 3) {
      commitSymbol();
      refreshDecode();
    }
    if (wordPending_ && idle > dotEst_ * 7) {
      size_t n = strlen(decoded_);
      if (n && decoded_[n - 1] != ' ' && n < sizeof(decoded_) - 2) {
        decoded_[n] = ' ';
        decoded_[n + 1] = 0;
      }
      wordPending_ = false;
      refreshDecode();
    }
  }

  void refreshDecode() {
    lv_label_set_text(decText_, decoded_[0] ? decoded_ : "Start tapping...");
    lv_label_set_text_fmt(decSym_, "%s   (dot ~%lu ms)", sym_, (unsigned long)dotEst_);
  }

  void updateTyped() {
    static char out[120];
    oslogic::morseDecode(lv_textarea_get_text(typedIn_), out, sizeof(out));
    lv_label_set_text(typedOut_, out);
  }

  // ------------------------------------------------------------ chart
  void buildChart(lv_obj_t *p) {
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(p, 6, 0);
    int n = oslogic::morseTableSize();
    for (int i = 0; i < n; ++i) {
      char c = oslogic::morseTableChar(i);
      lv_obj_t *cell = Ui::card(p);
      lv_obj_set_size(cell, 94, 40);
      lv_obj_set_style_pad_all(cell, 6, 0);
      char t[16];
      snprintf(t, sizeof(t), "%c  %s", c, oslogic::morseFor(c));
      lv_obj_t *l = Ui::label(cell, t, Theme::text());
      lv_obj_center(l);
    }
  }
};
} // namespace

AppBase *createMorseApp() { return new (std::nothrow) MorseApp(); }
