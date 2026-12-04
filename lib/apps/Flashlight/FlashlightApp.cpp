#include "FlashlightApp.h"

#include <new>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "Display.h"
#include "HomeBar.h"
#include "LedService.h"
#include "Power.h"
#include "Settings.h"
#include "os_logic/morse.h"

namespace {
enum Mode : int { White = 0, Warm, Red, Sos, Strobe, ModeCount };
constexpr uint32_t kColors[3] = {0xFFFFFF, 0xFFD8A8, 0xFF0000};
constexpr int kSosWpm = 12;
class FlashlightApp;
FlashlightApp *s_pending = nullptr; // target of the strobe warning dialog

class FlashlightApp : public AppBase {
public:
  AppId id() const override { return AppId::Flashlight; }
  const char *title() const override { return "Flashlight"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    root_ = root;
    mode_ = (int)Settings::getInt("flash", "mode", White);
    hz_ = (int)Settings::getInt("flash", "hz", 4);
    if (mode_ < 0 || mode_ >= ModeCount) mode_ = White;
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    KIT_EVENT(root, FlashlightApp, onTap, LV_EVENT_CLICKED);

    panel_ = Ui::card(root);
    lv_obj_set_size(panel_, 300, LV_SIZE_CONTENT);
    lv_obj_align(panel_, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_set_flex_flow(panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel_, 8, 0);
    static const char *const kNames[ModeCount] = {"White", "Warm", "Red", "SOS", "Strobe"};
    tabs_ = Ui::tabs(panel_, kNames, ModeCount, mode_,
             [](void *ud, int i) { static_cast<FlashlightApp *>(ud)->setMode(i); }, this);
    strobeRow_ = Ui::sliderRow(panel_, "Strobe (Hz)", 1, 10, hz_,
                               [](void *ud, int v) {
                                 FlashlightApp *self = static_cast<FlashlightApp *>(ud);
                                 self->hz_ = v;
                                 if (self->mode_ == Strobe) self->startPattern();
                               },
                               this);
    lv_obj_t *r = Ui::row(panel_, 8);
    lv_obj_t *hide = Ui::button(r, "Hide controls", false,
                                [](void *ud) { static_cast<FlashlightApp *>(ud)->showControls(false); }, this);
    lv_obj_set_flex_grow(hide, 1);
    lv_obj_t *exit = Ui::button(r, LV_SYMBOL_CLOSE " Close", true, [](void *) { AppManager::back(); }, nullptr);
    lv_obj_set_flex_grow(exit, 1);
    hint_ = Ui::label(root, "Tap anywhere for controls", nullptr);
    lv_obj_set_style_text_color(hint_, lv_color_hex(0x606060), 0);
    lv_obj_align(hint_, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_add_flag(hint_, LV_OBJ_FLAG_HIDDEN);
    AppManager::setFullscreen(true);
    applyMode(false);
  }

  void onResume() override {
    AppManager::setFullscreen(true);
    HomeBar::setVisible(true, false); // the home bar still exits
    Power::keepAwake(true);
    awake_ = true;
    Display::setBacklight(100);
    startPattern();
  }

  void onPause() override {
    stopPattern();
    LedService::clear(LedService::Layer::Flashlight);
    if (awake_) Power::keepAwake(false);
    awake_ = false;
    Display::fadeBacklight(Settings::get().bright, 200);
    Settings::setInt("flash", "mode", mode_);
    Settings::setInt("flash", "hz", hz_);
  }

  void onDestroy() override {
    if (s_pending == this) s_pending = nullptr;
    onPause();
  }
  void onTap(lv_event_t *e) {
    if (lv_event_get_target(e) != root_) return;
    showControls(lv_obj_has_flag(panel_, LV_OBJ_FLAG_HIDDEN));
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *panel_ = nullptr;
  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *strobeRow_ = nullptr;
  lv_obj_t *hint_ = nullptr;
  lv_timer_t *timer_ = nullptr;
  int mode_ = White;
  int hz_ = 4;
  bool awake_ = false;
  bool lit_ = true;
  // SOS sequence
  uint16_t sosSteps_[40];
  int sosCount_ = 0;
  int sosIdx_ = 0;

  void showControls(bool on) {
    if (on) {
      lv_obj_clear_flag(panel_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(hint_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(panel_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(hint_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_style_opa(hint_, LV_OPA_COVER, 0);
      lv_obj_fade_out(hint_, 600, 1500);
    }
  }

  void setMode(int m) {
    if (m == Strobe && !Settings::getInt("flash", "warned", 0)) {
      s_pending = this;
      Ui::confirm("Photosensitivity warning",
                  "Strobe light can trigger seizures in people with photosensitive epilepsy. Continue?", "Continue",
                  [](void *) {
                    Settings::setInt("flash", "warned", 1);
                    if (s_pending) s_pending->setMode(Strobe);
                  },
                  nullptr);
      Ui::tabsSelect(tabs_, mode_); // stays on the current mode until confirmed
      return;
    }
    mode_ = m;
    Ui::tabsSelect(tabs_, mode_);
    applyMode(true);
  }

  void applyMode(bool restart) {
    if (mode_ == Strobe) lv_obj_clear_flag(strobeRow_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(strobeRow_, LV_OBJ_FLAG_HIDDEN);
    setLit(true);
    if (restart) startPattern();
  }

  uint32_t baseColor() const { return mode_ <= Red ? kColors[mode_] : 0xFFFFFF; }

  void setLit(bool on) {
    lit_ = on;
    uint32_t c = baseColor();
    lv_obj_set_style_bg_color(root_, on ? lv_color_hex(c) : lv_color_black(), 0);
    if (on) LedService::set(LedService::Layer::Flashlight, LedService::Effect::Solid, (uint8_t)(c >> 16),
                            (uint8_t)(c >> 8), (uint8_t)c);
    else LedService::clear(LedService::Layer::Flashlight);
  }

  void stopPattern() {
    if (timer_) lv_timer_del(timer_);
    timer_ = nullptr;
  }

  void buildSos() {
    oslogic::MorseTiming t = oslogic::morseTiming(kSosWpm, kSosWpm);
    sosCount_ = 0;
    const char *letters = "SOS";
    for (int li = 0; li < 3; ++li) {
      const char *code = oslogic::morseFor(letters[li]);
      for (const char *c = code; *c; ++c) {
        sosSteps_[sosCount_++] = (uint16_t)(*c == '-' ? t.dashMs : t.dotMs); // on
        bool lastInLetter = c[1] == 0;
        int gap = !lastInLetter ? t.intraMs : (li < 2 ? t.charGapMs : t.wordGapMs);
        sosSteps_[sosCount_++] = (uint16_t)gap; // off
      }
    }
  }

  void startPattern() {
    stopPattern();
    if (mode_ <= Red) {
      setLit(true);
      return;
    }
    if (mode_ == Sos) {
      buildSos();
      sosIdx_ = 0;
      setLit(true);
      timer_ = lv_timer_create([](lv_timer_t *t) { static_cast<FlashlightApp *>(t->user_data)->sosTick(); },
                               sosSteps_[0], this);
    } else {
      setLit(true);
      timer_ = lv_timer_create(
          [](lv_timer_t *t) {
            FlashlightApp *self = static_cast<FlashlightApp *>(t->user_data);
            self->setLit(!self->lit_);
          },
          (uint32_t)(500 / hz_), this);
    }
  }

  void sosTick() {
    sosIdx_ = (sosIdx_ + 1) % sosCount_;
    setLit((sosIdx_ & 1) == 0); // even steps are "on"
    lv_timer_set_period(timer_, sosSteps_[sosIdx_]);
  }
};
} // namespace

AppBase *createFlashlightApp() { return new (std::nothrow) FlashlightApp(); }
