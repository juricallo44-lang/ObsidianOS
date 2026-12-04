#include "BreatheApp.h"

#include <new>
#include <stdio.h>

#include "AppKit.h"
#include "AppManager.h"
#include "AudioService.h"
#include "HomeBar.h"
#include "LedService.h"
#include "Power.h"
#include "Settings.h"

namespace {
// Phase order: inhale, hold (full), exhale, hold (empty). A 0 s phase is skipped.
enum Phase : int { Inhale = 0, HoldIn, Exhale, HoldOut, PhaseCount };
const char *const kPhaseName[PhaseCount] = {"Breathe in", "Hold", "Breathe out", "Hold"};

struct Pattern {
  const char *name;
  uint8_t sec[PhaseCount];
};
constexpr Pattern kPatterns[] = {
    {"4-7-8", {4, 7, 8, 0}},
    {"Box", {4, 4, 4, 4}},
    {"Calm", {4, 0, 6, 0}},
};
constexpr int kPresetCount = 3;
constexpr int kCustom = kPresetCount; // index of the custom pattern
constexpr lv_coord_t kMinD = 90;
constexpr lv_coord_t kMaxD = 230;

class BreatheApp : public AppBase {
public:
  AppId id() const override { return AppId::Breathe; }
  const char *title() const override { return "Breathe"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    root_ = root;
    pattern_ = (int)Settings::getInt("breathe", "pat", 0);
    if (pattern_ < 0 || pattern_ > kCustom) pattern_ = 0;
    minutes_ = (int)Settings::getInt("breathe", "min", 3);
    sound_ = Settings::getInt("breathe", "snd", 1) != 0;
    led_ = Settings::getInt("breathe", "led", 1) != 0;
    uint8_t cust[PhaseCount] = {4, 2, 6, 2};
    Settings::getBlob("breathe", "cust", cust, sizeof(cust));
    for (int i = 0; i < PhaseCount; ++i) custom_[i] = cust[i] > 12 ? 12 : cust[i];
    if (!custom_[Inhale]) custom_[Inhale] = 1;
    if (!custom_[Exhale]) custom_[Exhale] = 1;
    buildSetup();
    buildSession();
    showSession(false);
  }

  void onPause() override {
    if (running_) stop(false);
    saveSettings();
  }
  void onDestroy() override { onPause(); }

  bool onBack() override {
    if (!running_) return false;
    stop(true);
    return true;
  }

private:
  struct Ctx {
    BreatheApp *app;
    int idx;
  };
  Ctx ctx_[PhaseCount] = {};
  lv_obj_t *root_ = nullptr;
  lv_obj_t *setup_ = nullptr;
  lv_obj_t *session_ = nullptr;
  lv_obj_t *customBox_ = nullptr;
  lv_obj_t *circle_ = nullptr;
  lv_obj_t *arc_ = nullptr;
  lv_obj_t *phaseLbl_ = nullptr;
  lv_obj_t *countLbl_ = nullptr;
  lv_obj_t *infoLbl_ = nullptr;
  lv_obj_t *controls_ = nullptr;
  lv_obj_t *pauseBtnLbl_ = nullptr;
  lv_timer_t *tick_ = nullptr;
  int pattern_ = 0;
  int minutes_ = 3;
  bool sound_ = true;
  bool led_ = true;
  uint8_t custom_[PhaseCount] = {4, 2, 6, 2};
  bool running_ = false;
  bool paused_ = false;
  int phase_ = Inhale;
  uint32_t phaseStart_ = 0;
  uint32_t pausedAt_ = 0;
  uint32_t elapsedMs_ = 0; // session time excluding pauses
  uint32_t lastTick_ = 0;
  int cycles_ = 0;

  const uint8_t *secs() const { return pattern_ == kCustom ? custom_ : kPatterns[pattern_].sec; }

  void saveSettings() {
    Settings::setInt("breathe", "pat", pattern_);
    Settings::setInt("breathe", "min", minutes_);
    Settings::setInt("breathe", "snd", sound_ ? 1 : 0);
    Settings::setInt("breathe", "led", led_ ? 1 : 0);
    Settings::setBlob("breathe", "cust", custom_, sizeof(custom_));
  }

  // ------------------------------------------------------------ setup screen
  void buildSetup() {
    setup_ = Ui::plain(root_);
    lv_obj_set_size(setup_, 320, 432);
    Ui::header(setup_, "Breathe");
    lv_obj_t *body = Ui::body(setup_);
    static const char *const kNames[] = {"4-7-8", "Box", "Calm", "Custom"};
    Ui::tabs(body, kNames, kCustom + 1, pattern_,
             [](void *ud, int i) {
               BreatheApp *self = static_cast<BreatheApp *>(ud);
               self->pattern_ = i;
               self->refreshCustom();
             },
             this);
    customBox_ = Ui::card(body);
    lv_obj_set_flex_flow(customBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(customBox_, 6, 0);
    lv_obj_set_height(customBox_, LV_SIZE_CONTENT);
    static const char *const kRowNames[PhaseCount] = {"Inhale (s)", "Hold full (s)", "Exhale (s)", "Hold empty (s)"};
    for (int i = 0; i < PhaseCount; ++i) {
      Ctx *ctx = &ctx_[i];
      ctx->app = this;
      ctx->idx = i;
      lv_obj_t *r = Ui::row(customBox_, 8);
      lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      Ui::label(r, kRowNames[i], Theme::text());
      int lo = (i == Inhale || i == Exhale) ? 1 : 0;
      Ui::stepper(r, lo, 12, 1, custom_[i],
                                 [](void *ud, int v) {
                                   Ctx *c = static_cast<Ctx *>(ud);
                                   c->app->custom_[c->idx] = (uint8_t)v;
                                   c->app->refreshSummary();
                                 },
                                 ctx);
    }
    summary_ = Ui::labelWrap(body, "", Theme::muted());
    Ui::sliderRow(body, "Minutes", 1, 10, minutes_,
                  [](void *ud, int v) {
                    BreatheApp *self = static_cast<BreatheApp *>(ud);
                    self->minutes_ = v;
                    self->refreshSummary();
                  },
                  this);
    Ui::toggleRow(body, "Tone cues", sound_, [](void *ud, int on) { static_cast<BreatheApp *>(ud)->sound_ = on; }, this);
    Ui::toggleRow(body, "LED breathing", led_, [](void *ud, int on) { static_cast<BreatheApp *>(ud)->led_ = on; },
                  this);
    lv_obj_t *go = Ui::button(body, LV_SYMBOL_PLAY " Start", true,
                              [](void *ud) { static_cast<BreatheApp *>(ud)->start(); }, this);
    lv_obj_set_width(go, lv_pct(100));
    Ui::labelWrap(body,
                  "Breathe in as the shape grows, out as it shrinks. Tap the screen during a session for the "
                  "controls.",
                  Theme::small());
    refreshCustom();
  }

  lv_obj_t *summary_ = nullptr;

  void refreshCustom() {
    if (pattern_ == kCustom) lv_obj_clear_flag(customBox_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(customBox_, LV_OBJ_FLAG_HIDDEN);
    refreshSummary();
  }

  int cycleSec() const {
    const uint8_t *s = secs();
    return s[0] + s[1] + s[2] + s[3];
  }

  void refreshSummary() {
    const uint8_t *s = secs();
    int cyc = cycleSec();
    int n = cyc ? (minutes_ * 60 + cyc - 1) / cyc : 0;
    lv_label_set_text_fmt(summary_, "In %d s, hold %d s, out %d s, hold %d s. One cycle %d s, about %d cycles.", s[0],
                          s[1], s[2], s[3], cyc, n);
  }

  // ------------------------------------------------------------ session screen
  void buildSession() {
    session_ = Ui::plain(root_);
    lv_obj_set_size(session_, 320, 480);
    lv_obj_set_style_bg_opa(session_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(session_, Theme::pal().bg, 0);
    lv_obj_add_flag(session_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(session_, LV_OBJ_FLAG_SCROLLABLE);
    KIT_EVENT(session_, BreatheApp, onSessionTap, LV_EVENT_CLICKED);

    arc_ = lv_arc_create(session_);
    lv_obj_set_size(arc_, 270, 270);
    lv_obj_align(arc_, LV_ALIGN_CENTER, 0, -30);
    lv_arc_set_rotation(arc_, 270);
    lv_arc_set_bg_angles(arc_, 0, 360);
    lv_arc_set_range(arc_, 0, 1000);
    lv_arc_set_value(arc_, 0);
    lv_obj_remove_style(arc_, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(arc_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc_, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc_, Theme::pal().tile, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_, Theme::pal().accent, LV_PART_INDICATOR);

    circle_ = lv_obj_create(session_);
    lv_obj_remove_style_all(circle_);
    lv_obj_set_style_bg_opa(circle_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(circle_, Theme::pal().accent, 0);
    lv_obj_set_style_bg_grad_color(circle_, lv_color_mix(Theme::pal().accent, Theme::pal().bg, 140), 0);
    lv_obj_set_style_bg_grad_dir(circle_, LV_GRAD_DIR_VER, 0);
    lv_obj_clear_flag(circle_, LV_OBJ_FLAG_CLICKABLE);
    setShape(0);

    phaseLbl_ = lv_label_create(session_);
    lv_obj_set_style_text_font(phaseLbl_, Theme::font28(), 0);
    lv_obj_set_style_text_color(phaseLbl_, Theme::pal().text, 0);
    lv_obj_align(phaseLbl_, LV_ALIGN_TOP_MID, 0, 30);
    countLbl_ = lv_label_create(session_);
    lv_obj_set_style_text_font(countLbl_, Theme::font48(), 0);
    lv_obj_set_style_text_color(countLbl_, Theme::pal().ink, 0);
    lv_obj_align(countLbl_, LV_ALIGN_CENTER, 0, -30);
    infoLbl_ = lv_label_create(session_);
    lv_obj_set_style_text_font(infoLbl_, Theme::font14(), 0);
    lv_obj_set_style_text_color(infoLbl_, Theme::pal().muted, 0);
    lv_obj_align(infoLbl_, LV_ALIGN_BOTTOM_MID, 0, -120);

    controls_ = Ui::row(session_, 10);
    lv_obj_set_width(controls_, 296);
    lv_obj_align(controls_, LV_ALIGN_BOTTOM_MID, 0, -36);
    lv_obj_t *pb = Ui::button(controls_, LV_SYMBOL_PAUSE " Pause", false,
                              [](void *ud) { static_cast<BreatheApp *>(ud)->togglePause(); }, this);
    lv_obj_set_flex_grow(pb, 1);
    pauseBtnLbl_ = lv_obj_get_child(pb, 0);
    lv_obj_t *sb = Ui::button(controls_, LV_SYMBOL_STOP " End", true,
                              [](void *ud) { static_cast<BreatheApp *>(ud)->stop(true); }, this);
    lv_obj_set_flex_grow(sb, 1);
  }

  // progress 0..1000: 0 = empty lungs (small circle), 1000 = full (big, rounder square)
  void setShape(int32_t p) {
    lv_coord_t d = (lv_coord_t)(kMinD + (kMaxD - kMinD) * p / 1000);
    lv_obj_set_size(circle_, d, d);
    // radius morphs: a soft square when empty, a full circle when full
    lv_obj_set_style_radius(circle_, (lv_coord_t)(d / 4 + (d / 4) * p / 1000), 0);
    lv_obj_align(circle_, LV_ALIGN_CENTER, 0, -30);
    lv_obj_set_style_bg_opa(circle_, (lv_opa_t)(150 + 105 * p / 1000), 0);
  }

  void showSession(bool on) {
    if (on) {
      lv_obj_add_flag(setup_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(session_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(session_);
    } else {
      lv_obj_clear_flag(setup_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(session_, LV_OBJ_FLAG_HIDDEN);
    }
  }

  void onSessionTap(lv_event_t *e) {
    if (lv_event_get_target(e) != session_) return;
    if (lv_obj_has_flag(controls_, LV_OBJ_FLAG_HIDDEN)) lv_obj_clear_flag(controls_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(controls_, LV_OBJ_FLAG_HIDDEN);
  }

  void start() {
    saveSettings();
    running_ = true;
    paused_ = false;
    cycles_ = 0;
    elapsedMs_ = 0;
    phase_ = HoldOut; // enterNext() moves to the first non-empty phase from here
    AppManager::setFullscreen(true);
    HomeBar::setVisible(false, true);
    Power::keepAwake(true);
    showSession(true);
    lv_obj_add_flag(controls_, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(pauseBtnLbl_, LV_SYMBOL_PAUSE " Pause");
    lastTick_ = lv_tick_get();
    enterNext();
    tick_ = lv_timer_create([](lv_timer_t *t) { static_cast<BreatheApp *>(t->user_data)->onTick(); }, 33, this);
  }

  void stop(bool showSummary) {
    if (!running_) return;
    running_ = false;
    if (tick_) lv_timer_del(tick_);
    tick_ = nullptr;
    LedService::clear(LedService::Layer::App);
    Power::keepAwake(false);
    AppManager::setFullscreen(false);
    HomeBar::setVisible(true, true);
    showSession(false);
    if (showSummary && elapsedMs_ > 5000) {
      char msg[96];
      snprintf(msg, sizeof(msg), "%d cycles in %lu:%02lu. Nice work.", cycles_, (unsigned long)(elapsedMs_ / 60000),
               (unsigned long)(elapsedMs_ / 1000 % 60));
      Ui::info("Session complete", msg);
      Settings::setInt("stats", "breathe_min",
                       Settings::getInt("stats", "breathe_min", 0) + (int32_t)((elapsedMs_ + 30000) / 60000));
    }
  }

  void togglePause() {
    if (!running_) return;
    paused_ = !paused_;
    if (paused_) {
      pausedAt_ = lv_tick_get();
      LedService::clear(LedService::Layer::App);
      lv_label_set_text(pauseBtnLbl_, LV_SYMBOL_PLAY " Resume");
      lv_label_set_text(phaseLbl_, "Paused");
    } else {
      phaseStart_ += lv_tick_elaps(pausedAt_); // shift the phase so it resumes where it was
      lastTick_ = lv_tick_get();
      lv_label_set_text(pauseBtnLbl_, LV_SYMBOL_PAUSE " Pause");
      lv_label_set_text(phaseLbl_, kPhaseName[phase_]);
      applyLed();
    }
  }

  void enterNext() {
    const uint8_t *s = secs();
    for (int k = 0; k < PhaseCount; ++k) {
      phase_ = (phase_ + 1) % PhaseCount;
      if (phase_ == Inhale && elapsedMs_ > 0) ++cycles_;
      if (s[phase_]) break;
    }
    phaseStart_ = lv_tick_get();
    lv_label_set_text(phaseLbl_, kPhaseName[phase_]);
    lv_obj_fade_in(phaseLbl_, 300, 0);
    if (sound_) {
      if (phase_ == Inhale) AudioService::playSequence(SoundId::CueIn);
      else if (phase_ == Exhale) AudioService::playSequence(SoundId::CueOut);
      else AudioService::playTone(523, 60, 35);
    }
    applyLed();
    lv_label_set_text_fmt(infoLbl_, "Cycle %d", cycles_ + 1);
  }

  void applyLed() {
    if (!led_) return;
    const uint8_t *s = secs();
    lv_color32_t c;
    c.full = lv_color_to32(Theme::pal().accent);
    if (phase_ == Inhale || phase_ == Exhale)
      LedService::set(LedService::Layer::App, LedService::Effect::Breathe, c.ch.red, c.ch.green, c.ch.blue,
                      (uint16_t)(s[phase_] * 2000)); // one breathe period = in + out at this pace
    else
      LedService::set(LedService::Layer::App, LedService::Effect::Solid, c.ch.red / 4, c.ch.green / 4, c.ch.blue / 4);
  }

  void onTick() {
    if (!running_ || paused_) return;
    uint32_t now = lv_tick_get();
    elapsedMs_ += now - lastTick_;
    lastTick_ = now;
    const uint8_t *s = secs();
    uint32_t len = (uint32_t)s[phase_] * 1000u;
    uint32_t t = lv_tick_elaps(phaseStart_);
    if (t >= len) {
      if (elapsedMs_ >= (uint32_t)minutes_ * 60000u && nextIsInhale()) { // end on a whole cycle
        ++cycles_;
        AudioService::playSequence(SoundId::Success);
        stop(true);
        return;
      }
      enterNext();
      t = 0;
      len = (uint32_t)s[phase_] * 1000u;
    }
    // eased progress through the phase
    int32_t q = len ? (int32_t)(t * 1000u / len) : 1000;
    int32_t eased = smoothstep(q);
    int32_t p = phase_ == Inhale ? eased : phase_ == Exhale ? 1000 - eased : phase_ == HoldIn ? 1000 : 0;
    setShape(p);
    lv_arc_set_value(arc_, (int16_t)q);
    uint32_t left = (len - t + 999) / 1000;
    lv_label_set_text_fmt(countLbl_, "%lu", (unsigned long)(left ? left : 1));
  }

  // true when the phase after the current one is the start of a new cycle
  bool nextIsInhale() const {
    const uint8_t *s = secs();
    for (int k = 1; k <= PhaseCount; ++k) {
      int ph = (phase_ + k) % PhaseCount;
      if (s[ph]) return ph == Inhale;
    }
    return true;
  }

  static int32_t smoothstep(int32_t q) {
    // cubic smoothstep on 0..1000
    int64_t x = q < 0 ? 0 : q > 1000 ? 1000 : q;
    return (int32_t)(x * x * (3000 - 2 * x) / 1000000);
  }
};
} // namespace

AppBase *createBreatheApp() { return new (std::nothrow) BreatheApp(); }
