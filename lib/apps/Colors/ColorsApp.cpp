#include "ColorsApp.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "LedService.h"
#include "Settings.h"
#include "Toast.h"

namespace {
constexpr int kMaxSwatches = 12;

class ColorsApp : public AppBase {
public:
  AppId id() const override { return AppId::Colors; }
  const char *title() const override { return "Colors"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    uint32_t last = (uint32_t)Settings::getInt("colors", "last", 0xFF6B1A);
    r_ = (uint8_t)(last >> 16);
    g_ = (uint8_t)(last >> 8);
    b_ = (uint8_t)last;
    swatchCount_ = (int)(Settings::getBlob("colors", "sw", swatches_, sizeof(swatches_)) / 3);
    if (swatchCount_ > kMaxSwatches) swatchCount_ = kMaxSwatches;

    Ui::header(root, "Colors", LV_SYMBOL_SAVE, [](void *ud) { static_cast<ColorsApp *>(ud)->saveSwatch(); }, this);
    lv_obj_t *body = Ui::body(root);

    lv_obj_t *top = Ui::row(body, 12);
    wheel_ = lv_colorwheel_create(top, true);
    lv_obj_set_size(wheel_, 150, 150);
    lv_obj_set_style_arc_width(wheel_, 18, 0);
    // knob no larger than the ring, so it is never clipped at the wheel's edge
    lv_obj_set_style_pad_all(wheel_, 2, LV_PART_KNOB);
    lv_obj_set_style_border_width(wheel_, 2, LV_PART_KNOB);
    lv_obj_set_style_border_color(wheel_, lv_color_white(), LV_PART_KNOB);
    KIT_EVENT(wheel_, ColorsApp, onWheel, LV_EVENT_VALUE_CHANGED);
    lv_obj_t *side = Ui::plain(top);
    lv_obj_set_size(side, 122, 150);
    lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(side, 6, 0);
    swatch_ = lv_obj_create(side);
    lv_obj_remove_style_all(swatch_);
    lv_obj_set_size(swatch_, 122, 64);
    lv_obj_set_style_radius(swatch_, 14, 0);
    lv_obj_set_style_bg_opa(swatch_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(swatch_, 1, 0);
    lv_obj_set_style_border_color(swatch_, Theme::pal().divider, 0);
    hexLbl_ = Ui::label(side, "", Theme::text());
    lv_obj_set_style_text_font(hexLbl_, Theme::font20(), 0);
    codes_ = Ui::label(side, "", Theme::small());

    static const char *const kNames[3] = {"Red", "Green", "Blue"};
    for (int i = 0; i < 3; ++i) {
      chan_[i] = {this, i};
      sliders_[i] = Ui::sliderRow(body, kNames[i], 0, 255, 0,
                                  [](void *ud, int v) {
                                    Chan *c = static_cast<Chan *>(ud);
                                    c->app->onSlider(c->idx, v);
                                  },
                                  &chan_[i]);
    }
    Ui::sectionTitle(body, "Saved swatches (tap to load, hold to delete)");
    grid_ = Ui::plain(body);
    lv_obj_set_size(grid_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid_, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid_, 8, 0);
    lv_obj_set_style_pad_row(grid_, 8, 0);
    Ui::toggleRow(body, "Show on the RGB LED", ledOn_,
                  [](void *ud, int on) {
                    ColorsApp *self = static_cast<ColorsApp *>(ud);
                    self->ledOn_ = on != 0;
                    self->pushLed();
                  },
                  this);
    buildGrid();
    apply(true, true);
  }

  void onResume() override { pushLed(); }
  void onPause() override {
    LedService::clear(LedService::Layer::App);
    Settings::setInt("colors", "last", (int32_t)((r_ << 16) | (g_ << 8) | b_));
  }
  void onDestroy() override {
    lv_async_call_cancel(rebuildAsync, this);
    onPause();
  }
  static void rebuildAsync(void *ud) { static_cast<ColorsApp *>(ud)->buildGrid(); }

  void onWheel(lv_event_t *) {
    if (updating_) return;
    lv_color32_t c;
    c.full = lv_color_to32(lv_colorwheel_get_rgb(wheel_));
    r_ = c.ch.red;
    g_ = c.ch.green;
    b_ = c.ch.blue;
    apply(false, true);
  }

private:
  struct Chan {
    ColorsApp *app;
    int idx;
  };
  Chan chan_[3];
  lv_obj_t *wheel_ = nullptr;
  lv_obj_t *swatch_ = nullptr;
  lv_obj_t *hexLbl_ = nullptr;
  lv_obj_t *codes_ = nullptr;
  lv_obj_t *sliders_[3] = {nullptr};
  lv_obj_t *grid_ = nullptr;
  uint8_t r_ = 255, g_ = 107, b_ = 26;
  bool ledOn_ = true;
  bool updating_ = false;
  uint8_t swatches_[kMaxSwatches * 3] = {0};
  int swatchCount_ = 0;

  void onSlider(int idx, int v) {
    if (updating_) return;
    if (idx == 0) r_ = (uint8_t)v;
    else if (idx == 1) g_ = (uint8_t)v;
    else b_ = (uint8_t)v;
    apply(true, false);
  }

  void pushLed() {
    if (ledOn_) LedService::set(LedService::Layer::App, LedService::Effect::Solid, r_, g_, b_);
    else LedService::clear(LedService::Layer::App);
  }

  void apply(bool updateWheel, bool updateSliders) {
    updating_ = true;
    lv_color_t c = lv_color_make(r_, g_, b_);
    if (updateWheel) lv_colorwheel_set_rgb(wheel_, c);
    if (updateSliders) {
      uint8_t v[3] = {r_, g_, b_};
      for (int i = 0; i < 3; ++i) {
        lv_slider_set_value(Ui::rowSlider(sliders_[i]), v[i], LV_ANIM_OFF);
        lv_label_set_text_fmt(Ui::rowRight(sliders_[i]), "%u", v[i]);
      }
    }
    updating_ = false;
    lv_obj_set_style_bg_color(swatch_, c, 0);
    lv_label_set_text_fmt(hexLbl_, "#%02X%02X%02X", r_, g_, b_);
    uint16_t rgb565 = (uint16_t)(((r_ & 0xF8) << 8) | ((g_ & 0xFC) << 3) | (b_ >> 3));
    lv_color_hsv_t hsv = lv_color_rgb_to_hsv(r_, g_, b_);
    lv_label_set_text_fmt(codes_, "RGB565 0x%04X\nHSV %u\xC2\xB0 %u%% %u%%", rgb565, hsv.h, hsv.s, hsv.v);
    pushLed();
  }

  void buildGrid() {
    lv_obj_clean(grid_);
    if (!swatchCount_) {
      Ui::label(grid_, "Tap " LV_SYMBOL_SAVE " to keep a colour.", Theme::muted());
      return;
    }
    for (int i = 0; i < swatchCount_; ++i) {
      lv_obj_t *s = lv_obj_create(grid_);
      lv_obj_remove_style_all(s);
      lv_obj_set_size(s, 40, 40);
      lv_obj_set_style_radius(s, 10, 0);
      lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
      lv_obj_set_style_border_width(s, 1, 0);
      lv_obj_set_style_border_color(s, Theme::pal().divider, 0);
      lv_obj_set_style_bg_color(s, lv_color_make(swatches_[i * 3], swatches_[i * 3 + 1], swatches_[i * 3 + 2]), 0);
      lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_user_data(s, (void *)(intptr_t)i);
      KIT_EVENT(s, ColorsApp, onSwatch, LV_EVENT_SHORT_CLICKED);
      KIT_EVENT(s, ColorsApp, onSwatchHold, LV_EVENT_LONG_PRESSED);
    }
  }

public:
  void onSwatch(lv_event_t *e) {
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    if (i >= swatchCount_) return;
    r_ = swatches_[i * 3];
    g_ = swatches_[i * 3 + 1];
    b_ = swatches_[i * 3 + 2];
    apply(true, true);
  }

  void onSwatchHold(lv_event_t *e) {
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    if (i >= swatchCount_) return;
    lv_indev_t *in = lv_indev_get_act();
    if (in) lv_indev_wait_release(in);
    memmove(&swatches_[i * 3], &swatches_[(i + 1) * 3], (size_t)(swatchCount_ - i - 1) * 3);
    --swatchCount_;
    Settings::setBlob("colors", "sw", swatches_, (size_t)swatchCount_ * 3);
    lv_async_call(rebuildAsync, this); // the tapped swatch is deleted by the rebuild
    Toast::info("Swatch removed");
  }

private:
  void saveSwatch() {
    if (swatchCount_ >= kMaxSwatches) {
      Toast::warning("12 swatches max - hold one to delete it");
      return;
    }
    swatches_[swatchCount_ * 3] = r_;
    swatches_[swatchCount_ * 3 + 1] = g_;
    swatches_[swatchCount_ * 3 + 2] = b_;
    ++swatchCount_;
    Settings::setBlob("colors", "sw", swatches_, (size_t)swatchCount_ * 3);
    buildGrid();
    Toast::success("Swatch saved");
  }
};
} // namespace

AppBase *createColorsApp() { return new (std::nothrow) ColorsApp(); }
