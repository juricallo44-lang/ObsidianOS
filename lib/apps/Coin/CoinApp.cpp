#include "CoinApp.h"

#include <new>
#include <stdio.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Settings.h"

namespace {
constexpr lv_coord_t kCoin = 170;
constexpr uint32_t kFlipMs = 800;
constexpr int kHalfTurns = 6; // face swaps during the flip

class CoinApp : public AppBase {
public:
  AppId id() const override { return AppId::Coin; }
  const char *title() const override { return "Coin"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    lifeH_ = (uint32_t)Settings::getInt("stats", "coin_h", 0);
    lifeT_ = (uint32_t)Settings::getInt("stats", "coin_t", 0);
    Ui::header(root, "Coin");
    lv_obj_t *stage = Ui::plain(root);
    lv_obj_set_size(stage, 320, 210);
    lv_obj_set_pos(stage, 0, Ui::kHeaderH + 6);
    lv_obj_add_flag(stage, LV_OBJ_FLAG_CLICKABLE);
    KIT_EVENT(stage, CoinApp, onTap, LV_EVENT_CLICKED);
    coin_ = lv_obj_create(stage);
    lv_obj_remove_style_all(coin_);
    lv_obj_add_style(coin_, Theme::accent(), 0);
    lv_obj_set_style_radius(coin_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(coin_, 6, 0);
    lv_obj_set_style_border_color(coin_, Theme::pal().accentPressed, 0);
    lv_obj_set_size(coin_, kCoin, kCoin);
    lv_obj_align(coin_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(coin_, LV_OBJ_FLAG_CLICKABLE);
    face_ = lv_label_create(coin_);
    lv_obj_set_style_text_font(face_, Theme::font48(), 0);
    lv_label_set_text(face_, "H");
    lv_obj_center(face_);

    lv_obj_t *body = Ui::column(root, 8);
    lv_obj_set_size(body, 320, 432 - Ui::kHeaderH - 216);
    lv_obj_set_pos(body, 0, Ui::kHeaderH + 216);
    result_ = Ui::label(body, "Tap the coin to flip", Theme::title());
    lv_obj_set_width(result_, lv_pct(100));
    lv_obj_set_style_text_align(result_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *flip = Ui::button(body, "Flip", true, [](void *ud) { static_cast<CoinApp *>(ud)->flip(); }, this);
    lv_obj_set_width(flip, lv_pct(100));
    lv_obj_t *card = Ui::card(body);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 4, 0);
    session_ = Kit::kvRow(card, "This session", "");
    life_ = Kit::kvRow(card, "All time", "");
    streak_ = Kit::kvRow(card, "Streak", "-");
    lv_obj_t *reset = Ui::button(body, "Reset all-time stats", false,
                                 [](void *ud) {
                                   CoinApp *self = static_cast<CoinApp *>(ud);
                                   self->lifeH_ = self->lifeT_ = 0;
                                   self->saveStats();
                                   self->refreshStats();
                                 },
                                 this);
    lv_obj_set_width(reset, lv_pct(100));
    refreshStats();
  }

  void onPause() override { finish(); }
  void onDestroy() override { finish(); }
  void onTap(lv_event_t *) { flip(); }

private:
  lv_obj_t *coin_ = nullptr;
  lv_obj_t *face_ = nullptr;
  lv_obj_t *result_ = nullptr;
  lv_obj_t *session_ = nullptr;
  lv_obj_t *life_ = nullptr;
  lv_obj_t *streak_ = nullptr;
  bool flipping_ = false;
  bool heads_ = true;
  bool lastHeads_ = true;
  uint32_t sesH_ = 0, sesT_ = 0, lifeH_ = 0, lifeT_ = 0;
  int streak_n_ = 0;

  void saveStats() {
    Settings::setInt("stats", "coin_h", (int32_t)lifeH_);
    Settings::setInt("stats", "coin_t", (int32_t)lifeT_);
  }

  static void fmtPair(char *out, size_t cap, uint32_t h, uint32_t t) {
    uint32_t n = h + t;
    if (!n) snprintf(out, cap, "no flips");
    else snprintf(out, cap, "H %lu (%lu%%)  T %lu (%lu%%)", (unsigned long)h, (unsigned long)(h * 100 / n),
                  (unsigned long)t, (unsigned long)(t * 100 / n));
  }

  void refreshStats() {
    char b[64];
    fmtPair(b, sizeof(b), sesH_, sesT_);
    lv_label_set_text(session_, b);
    fmtPair(b, sizeof(b), lifeH_, lifeT_);
    lv_label_set_text(life_, b);
    if (streak_n_) lv_label_set_text_fmt(streak_, "%d x %s", streak_n_, lastHeads_ ? "Heads" : "Tails");
    else lv_label_set_text(streak_, "-");
  }

  void flip() {
    if (flipping_) return;
    flipping_ = true;
    heads_ = Kit::randBelow(2) == 0;
    lv_label_set_text(result_, "...");
    AudioService::playSequence(SoundId::Tick);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, this);
    lv_anim_set_values(&a, 0, kHalfTurns * 1000);
    lv_anim_set_time(&a, kFlipMs);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, [](void *v, int32_t x) { static_cast<CoinApp *>(v)->animStep(x); });
    lv_anim_set_ready_cb(&a, [](lv_anim_t *an) { static_cast<CoinApp *>(an->var)->finish(); });
    lv_anim_start(&a);
  }

  // x in [0, halfTurns*1000]: each 1000 units is a squash to zero and back
  void animStep(int32_t x) {
    int32_t phase = x % 1000;
    int32_t half = x / 1000;
    int32_t scale = phase < 500 ? 500 - phase : phase - 500; // 500 -> 0 -> 500
    lv_coord_t h = (lv_coord_t)(kCoin * scale / 500);
    if (h < 4) h = 4;
    lv_obj_set_height(coin_, h);
    lv_obj_align(coin_, LV_ALIGN_CENTER, 0, 0);
    // the face swaps at every edge-on moment; after kHalfTurns swaps it shows the result
    int32_t swaps = half + (phase >= 500 ? 1 : 0);
    bool showHeads = heads_ ^ ((swaps & 1) != 0) ^ ((kHalfTurns & 1) != 0);
    lv_label_set_text(face_, showHeads ? "H" : "T");
    lv_obj_set_style_text_opa(face_, h < 30 ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
  }

  void finish() {
    if (!flipping_) return;
    lv_anim_del(this, nullptr);
    flipping_ = false;
    lv_obj_set_height(coin_, kCoin);
    lv_obj_align(coin_, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(face_, heads_ ? "H" : "T");
    lv_obj_set_style_text_opa(face_, LV_OPA_COVER, 0);
    lv_label_set_text(result_, heads_ ? "Heads" : "Tails");
    if (heads_) {
      ++sesH_;
      ++lifeH_;
    } else {
      ++sesT_;
      ++lifeT_;
    }
    if (streak_n_ && lastHeads_ == heads_) ++streak_n_;
    else streak_n_ = 1;
    lastHeads_ = heads_;
    saveStats();
    refreshStats();
  }
};
} // namespace

AppBase *createCoinApp() { return new (std::nothrow) CoinApp(); }
