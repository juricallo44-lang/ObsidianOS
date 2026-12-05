#include "PasswordApp.h"

#include <bootloader_random.h>
#include <esp_random.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "Settings.h"
#include "SystemState.h"
#include "Toast.h"
#include "os_logic/misc.h"

namespace {
uint32_t hwRandom(void *) { return esp_random(); }

class PasswordApp : public AppBase {
public:
  AppId id() const override { return AppId::Password; }
  const char *title() const override { return "Password"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    length_ = (int)Settings::getInt("pw", "len", 16);
    flags_ = (uint8_t)Settings::getInt("pw", "flags", 0x0F);
    Ui::header(root, "Password");
    lv_obj_t *body = Ui::body(root);

    lv_obj_t *card = Ui::card(body);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 8, 0);
    out_ = Ui::labelWrap(card, "", Theme::text());
    lv_obj_set_style_text_font(out_, Theme::font20(), 0);
    lv_obj_t *meterRow = Ui::row(card, 8);
    lv_obj_set_width(meterRow, lv_pct(100));
    lv_obj_set_flex_align(meterRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    bar_ = lv_bar_create(meterRow);
    lv_obj_set_size(bar_, 60, 8);
    lv_obj_set_flex_grow(bar_, 1); // the bar takes what the strength text leaves
    lv_bar_set_range(bar_, 0, 128);
    lv_obj_set_style_bg_color(bar_, Theme::pal().divider, 0);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_INDICATOR);
    strength_ = Ui::label(meterRow, "", Theme::small());

    lv_obj_t *btns = Ui::row(body, 8);
    lv_obj_t *gen = Ui::button(btns, LV_SYMBOL_REFRESH " Generate", true,
                               [](void *ud) { static_cast<PasswordApp *>(ud)->generate(); }, this);
    lv_obj_set_flex_grow(gen, 1);
    lv_obj_t *save = Ui::button(btns, LV_SYMBOL_SAVE " Notes", false,
                                [](void *ud) { static_cast<PasswordApp *>(ud)->saveToNotes(); }, this);
    lv_obj_set_flex_grow(save, 1);

    Ui::sliderRow(body, "Length", 8, 64, length_,
                  [](void *ud, int v) {
                    PasswordApp *self = static_cast<PasswordApp *>(ud);
                    self->length_ = v;
                    self->generate();
                  },
                  this);
    static const char *const kNames[] = {"Uppercase A-Z", "Lowercase a-z", "Digits 0-9", "Symbols !@#",
                                         "Exclude look-alikes (0 O 1 l I)"};
    for (int i = 0; i < 5; ++i) {
      toggles_[i] = {this, i, nullptr};
      lv_obj_t *r = Ui::toggleRow(body, kNames[i], (flags_ >> i) & 1,
                                  [](void *ud, int on) {
                                    ToggleCtx *t = static_cast<ToggleCtx *>(ud);
                                    t->app->onToggle(t->bit, on != 0, t->sw);
                                  },
                                  &toggles_[i]);
      toggles_[i].sw = Ui::rowSwitch(r);
    }
    note_ = Ui::labelWrap(body, "", Theme::small());
    generate();
  }

  void onPause() override { persist(); }
  void onDestroy() override {
    persist();
    memset(pw_, 0, sizeof(pw_));
  }

  void onToggle(int bit, bool on, lv_obj_t *sw) {
    uint8_t nf = on ? (uint8_t)(flags_ | (1u << bit)) : (uint8_t)(flags_ & ~(1u << bit));
    if ((nf & 0x0F) == 0) { // keep at least one character class
      lv_obj_add_state(sw, LV_STATE_CHECKED);
      Toast::warning("Keep at least one character type");
      return;
    }
    flags_ = nf;
    generate();
  }

private:
  struct ToggleCtx {
    PasswordApp *app;
    int bit;
    lv_obj_t *sw;
  };
  ToggleCtx toggles_[5];
  lv_obj_t *out_ = nullptr;
  lv_obj_t *bar_ = nullptr;
  lv_obj_t *strength_ = nullptr;
  lv_obj_t *note_ = nullptr;
  int length_ = 16;
  uint8_t flags_ = 0x0F;
  char pw_[72] = "";

  void persist() {
    Settings::setInt("pw", "len", length_);
    Settings::setInt("pw", "flags", flags_);
  }

  void generate() {
    char pool[100];
    size_t n = oslogic::buildCharPool(flags_ & 1, flags_ & 2, flags_ & 4, flags_ & 8, flags_ & 16, pool, sizeof(pool));
    if (!n) return;
    bool radioOff = !SystemState::snapshot().wifiEnabled;
    if (radioOff) bootloader_random_enable(); // RF noise is off: use the SAR ADC entropy source
    for (int i = 0; i < length_ && i < (int)sizeof(pw_) - 1; ++i)
      pw_[i] = pool[oslogic::uniformBelow(hwRandom, nullptr, (uint32_t)n)];
    if (radioOff) bootloader_random_disable();
    pw_[length_] = 0;
    lv_label_set_text(out_, pw_);
    double bits = oslogic::passwordEntropyBits((size_t)length_, n);
    int lvl = oslogic::passwordStrengthLevel(bits);
    lv_color_t col = lvl == 0 ? Theme::pal().error
                     : lvl == 1 ? Theme::pal().warning
                     : lvl == 2 ? Theme::pal().success
                                : Theme::pal().accent;
    lv_bar_set_value(bar_, bits > 128 ? 128 : (int32_t)bits, LV_ANIM_ON);
    lv_obj_set_style_bg_color(bar_, col, LV_PART_INDICATOR);
    lv_label_set_text_fmt(strength_, "%s, %d bits", oslogic::passwordStrength(bits), (int)bits);
    lv_label_set_text_fmt(note_, "%u possible characters. Generated with the hardware random number generator.",
                          (unsigned)n);
  }

  void saveToNotes() {
    char body[96];
    snprintf(body, sizeof(body), "Password\n%s\n", pw_);
    AppManager::launch(AppId::Notes, makeIntent("create", body));
  }
};
} // namespace

AppBase *createPasswordApp() { return new (std::nothrow) PasswordApp(); }
