#include "ReactionApp.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include <esp_timer.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Display.h"
#include "Settings.h"

namespace {
constexpr int kRounds = 5;
enum class St : uint8_t { Idle, Waiting, Go, Shown, Done };

class ReactionApp : public AppBase {
public:
  AppId id() const override { return AppId::Reaction; }
  const char *title() const override { return "Reaction"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    bestUs_ = (uint32_t)Settings::getInt("react", "best", 0);
    Ui::header(root, "Reaction");
    pad_ = lv_obj_create(root);
    lv_obj_remove_style_all(pad_);
    lv_obj_set_size(pad_, 296, 250);
    lv_obj_set_pos(pad_, 12, Ui::kHeaderH + 4);
    lv_obj_set_style_radius(pad_, 22, 0);
    lv_obj_set_style_bg_opa(pad_, LV_OPA_COVER, 0);
    lv_obj_add_flag(pad_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(pad_, LV_OBJ_FLAG_SCROLLABLE);
    KIT_EVENT(pad_, ReactionApp, onPress, LV_EVENT_PRESSED);
    big_ = lv_label_create(pad_);
    lv_obj_set_style_text_font(big_, Theme::font28(), 0);
    lv_obj_set_style_text_align(big_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(big_, LV_ALIGN_CENTER, 0, -14);
    small_ = lv_label_create(pad_);
    lv_obj_set_style_text_font(small_, Theme::font14(), 0);
    lv_obj_set_style_text_align(small_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(small_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(small_, 260);
    lv_obj_align(small_, LV_ALIGN_CENTER, 0, 30);

    lv_obj_t *info = Ui::column(root, 4);
    lv_obj_set_size(info, 320, 432 - Ui::kHeaderH - 258);
    lv_obj_set_pos(info, 0, Ui::kHeaderH + 258);
    rounds_ = Ui::labelWrap(info, "", Theme::text());
    summary_ = Ui::labelWrap(info, "", Theme::accentText());
    Ui::labelWrap(info,
                  "Timed from the moment the green frame finishes drawing to the touch press. Touch polling "
                  "adds about 10 ms.",
                  Theme::small());
    poll_ = lv_timer_create([](lv_timer_t *t) { static_cast<ReactionApp *>(t->user_data)->pollTick(); }, 5, this);
    setIdle();
  }

  void onPause() override {
    if (st_ == St::Waiting || st_ == St::Go) setIdle();
  }
  void onDestroy() override {
    if (poll_) lv_timer_del(poll_);
    poll_ = nullptr;
  }

  void onPress(lv_event_t *) {
    switch (st_) {
    case St::Idle:
    case St::Done:
      round_ = 0;
      fouls_ = 0;
      memset(times_, 0, sizeof(times_));
      startWait();
      break;
    case St::Waiting:
      ++fouls_;
      AudioService::playSequence(SoundId::Error);
      paint(Theme::pal().warning, "Too soon!", "Foul - wait for green. Tap to retry this round.");
      st_ = St::Shown;
      foulPending_ = true;
      break;
    case St::Go: {
      int64_t press = Display::lastPressUs();
      int64_t green = greenUs_ ? greenUs_ : goSetUs_;
      int64_t d = press - green;
      if (d < 0) d = 0;
      times_[round_] = (uint32_t)d;
      ++round_;
      char t[24];
      fmtMs(times_[round_ - 1], t, sizeof(t));
      if (round_ >= kRounds) {
        finish();
      } else {
        paint(Theme::pal().tile, t, "Tap for the next round");
        st_ = St::Shown;
      }
      updateRounds();
      break;
    }
    case St::Shown:
      if (foulPending_) foulPending_ = false;
      startWait();
      break;
    }
  }

private:
  lv_obj_t *pad_ = nullptr;
  lv_obj_t *big_ = nullptr;
  lv_obj_t *small_ = nullptr;
  lv_obj_t *rounds_ = nullptr;
  lv_obj_t *summary_ = nullptr;
  lv_timer_t *poll_ = nullptr;
  St st_ = St::Idle;
  uint32_t goAt_ = 0;
  int64_t goSetUs_ = 0;
  int64_t greenUs_ = 0;
  uint32_t greenFrame_ = 0;
  uint32_t times_[kRounds] = {0};
  int round_ = 0;
  int fouls_ = 0;
  bool foulPending_ = false;
  uint32_t bestUs_ = 0;

  static void fmtMs(uint32_t us, char *out, size_t cap) {
    snprintf(out, cap, "%lu.%03lu ms", (unsigned long)(us / 1000), (unsigned long)(us % 1000));
  }

  void paint(lv_color_t bg, const char *big, const char *small) {
    lv_obj_set_style_bg_color(pad_, bg, 0);
    bool light = lv_color_brightness(bg) > 140;
    lv_color_t fg = light ? lv_color_hex(0x12141A) : lv_color_white();
    lv_obj_set_style_text_color(big_, fg, 0);
    lv_obj_set_style_text_color(small_, fg, 0);
    lv_label_set_text(big_, big);
    lv_label_set_text(small_, small);
  }

  void setIdle() {
    st_ = St::Idle;
    paint(Theme::pal().accent, "Tap to start", "5 rounds. Wait for green, then tap as fast as you can.");
    updateRounds();
  }

  void startWait() {
    st_ = St::Waiting;
    goAt_ = lv_tick_get() + (uint32_t)Kit::randRange(1500, 5000);
    paint(lv_color_hex(0xC62828), "Wait...", "");
    lv_label_set_text_fmt(small_, "Round %d of %d", round_ + 1, kRounds);
  }

  void pollTick() {
    if (st_ == St::Waiting && (int32_t)(lv_tick_get() - goAt_) >= 0) {
      st_ = St::Go;
      greenUs_ = 0;
      greenFrame_ = Display::frameCount();
      goSetUs_ = esp_timer_get_time();
      paint(lv_color_hex(0x2E7D32), "TAP!", "");
    } else if (st_ == St::Go && !greenUs_ && Display::frameCount() != greenFrame_) {
      greenUs_ = Display::lastFrameDoneUs(); // the green frame has reached the panel
    }
  }

  void updateRounds() {
    char buf[200] = "";
    for (int i = 0; i < kRounds; ++i) {
      char line[40], t[24];
      if (i < round_) fmtMs(times_[i], t, sizeof(t));
      else strlcpy(t, "-", sizeof(t));
      snprintf(line, sizeof(line), "%sRound %d: %s", i ? "\n" : "", i + 1, t);
      strlcat(buf, line, sizeof(buf));
    }
    lv_label_set_text(rounds_, buf);
    char best[24];
    if (bestUs_) fmtMs(bestUs_, best, sizeof(best));
    else strlcpy(best, "-", sizeof(best));
    if (st_ == St::Done) {
      uint64_t sum = 0;
      for (int i = 0; i < kRounds; ++i) sum += times_[i];
      char avg[24];
      fmtMs((uint32_t)(sum / kRounds), avg, sizeof(avg));
      lv_label_set_text_fmt(summary_, "Average %s   Best ever %s   Fouls %d", avg, best, fouls_);
    } else {
      lv_label_set_text_fmt(summary_, "Best ever %s", best);
    }
  }

  void finish() {
    st_ = St::Done;
    uint64_t sum = 0;
    uint32_t bestRound = times_[0];
    for (int i = 0; i < kRounds; ++i) {
      sum += times_[i];
      if (times_[i] < bestRound) bestRound = times_[i];
    }
    if (!bestUs_ || bestRound < bestUs_) {
      bestUs_ = bestRound;
      Settings::setInt("react", "best", (int32_t)bestUs_);
    }
    char avg[24];
    fmtMs((uint32_t)(sum / kRounds), avg, sizeof(avg));
    paint(Theme::pal().accent, avg, "Average of 5 rounds. Tap to play again.");
    AudioService::playSequence(SoundId::Success);
  }
};
} // namespace

AppBase *createReactionApp() { return new (std::nothrow) ReactionApp(); }
