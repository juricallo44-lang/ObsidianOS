#include "TouchCalScreen.h"

#include <lvgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "Settings.h"
#include "Theme.h"
#include "Toast.h"
#include "TouchDriver.h"
#include "Widgets.h"
#include "os_logic/touchcal.h"

namespace TouchCalScreen {
namespace {

constexpr int kPoints = 5;
constexpr int kMargin = 32;
constexpr float kMaxTapDistance = 120.0f; // raw tap this far from the target = a miss
constexpr float kMaxFitError = 25.0f;     // px
constexpr int kConfirmSeconds = 20;
constexpr int kSettleSamples = 3;         // ignore the first samples of a press

enum class Stage : uint8_t { Collect, Review, Failed, Test };

lv_obj_t *s_ov = nullptr;
lv_obj_t *s_target = nullptr;
lv_obj_t *s_prompt = nullptr;
lv_obj_t *s_detail = nullptr;
lv_obj_t *s_dots[kPoints] = {};
lv_obj_t *s_marker = nullptr;
lv_obj_t *s_hLine = nullptr;
lv_obj_t *s_vLine = nullptr;
lv_obj_t *s_coords = nullptr;
lv_obj_t *s_btns = nullptr;
lv_timer_t *s_timer = nullptr;
Stage s_stage = Stage::Collect;
int s_idx = 0;
float s_rawX[kPoints], s_rawY[kPoints], s_tx[kPoints], s_ty[kPoints];
float s_sumX = 0, s_sumY = 0;
int s_samples = 0;
float s_prev[6];
bool s_hadPrev = false;
bool s_saved = false;
int s_countdown = 0;
oslogic::TouchCal s_fit{};
lv_coord_t s_w = 320, s_h = 480;
SavedCb s_onSaved = nullptr;
void *s_savedUd = nullptr;

lv_obj_t *box(lv_obj_t *parent, lv_coord_t w, lv_coord_t h, lv_color_t c, bool ring = false) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  if (ring) {
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, c, 0);
  } else {
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  }
  return o;
}

// crosshair: lines, ring and centre dot, centred on (x, y)
lv_obj_t *crosshair(lv_obj_t *parent, lv_coord_t x, lv_coord_t y, lv_color_t c, lv_coord_t size) {
  lv_obj_t *t = lv_obj_create(parent);
  lv_obj_remove_style_all(t);
  lv_obj_set_size(t, size, size);
  lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_pos(t, x - size / 2, y - size / 2);
  lv_obj_center(box(t, size, 2, c));
  lv_obj_center(box(t, 2, size, c));
  lv_obj_t *ring = box(t, size / 2, size / 2, c, true);
  lv_obj_center(ring);
  lv_obj_t *dot = box(t, 4, 4, c);
  lv_obj_set_style_radius(dot, 2, 0);
  lv_obj_center(dot);
  return t;
}

void restorePrevious() {
  TouchDriver::setCalibration(s_hadPrev ? s_prev : nullptr);
  TouchDriver::setCalibrationEnabled(true);
}

void clearButtons() {
  if (s_btns) lv_obj_del_async(s_btns); // one of its buttons may be running this
  s_btns = nullptr;
}

lv_obj_t *buttonRow() {
  clearButtons();
  s_btns = Ui::row(s_ov, 8);
  lv_obj_set_width(s_btns, s_w - 24);
  lv_obj_set_flex_align(s_btns, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_align(s_btns, LV_ALIGN_BOTTOM_MID, 0, -24);
  return s_btns;
}

void addButton(lv_obj_t *row, const char *text, bool accent, Ui::Cb cb) {
  lv_obj_t *b = Ui::button(row, text, accent, cb, nullptr);
  lv_obj_set_flex_grow(b, 1);
  lv_obj_set_height(b, 52);
}

void setPrompt(const char *text, const char *detail) {
  lv_label_set_text(s_prompt, text);
  lv_label_set_text(s_detail, detail ? detail : "");
}

void showMarker(bool on) {
  lv_obj_t *objs[] = {s_marker, s_hLine, s_vLine, s_coords};
  for (lv_obj_t *o : objs) {
    if (!o) continue;
    if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
}

void moveMarker(const lv_point_t &p) {
  showMarker(true);
  lv_obj_set_pos(s_marker, p.x - 13, p.y - 13);
  lv_obj_set_y(s_hLine, p.y);
  lv_obj_set_x(s_vLine, p.x);
  char t[32];
  snprintf(t, sizeof(t), "x %d   y %d", (int)p.x, (int)p.y);
  lv_label_set_text(s_coords, t);
}

void paintDots() {
  for (int i = 0; i < kPoints; ++i) {
    if (!s_dots[i]) continue;
    lv_color_t c = i < s_idx ? Theme::pal().success : (i == s_idx ? Theme::pal().accent : Theme::pal().divider);
    lv_obj_set_style_bg_color(s_dots[i], c, 0);
  }
}

void showTarget() {
  if (s_target) lv_obj_del(s_target);
  s_target = crosshair(s_ov, (lv_coord_t)s_tx[s_idx], (lv_coord_t)s_ty[s_idx], Theme::pal().accent, 48);
  char t[48];
  snprintf(t, sizeof(t), "Tap the center of each target (%d/%d)", s_idx + 1, kPoints);
  setPrompt(t, "Use a fingertip and lift it straight off.");
  paintDots();
}

void beginCollect();
void finishCollect();

void onRetry(void *) { beginCollect(); }
void onCancel(void *) { close(); }

void onSave(void *) {
  Settings::setBlob("touch", "cal", &s_fit, sizeof(s_fit));
  s_saved = true;
  close();
  Toast::show(ToastKind::Success, "Touch calibration saved");
  if (s_onSaved) s_onSaved(s_savedUd);
}

void tick(lv_timer_t *) {
  if (s_stage != Stage::Review) return;
  if (--s_countdown <= 0) {
    close(); // not confirmed: the previous calibration comes back
    Toast::show(ToastKind::Info, "Calibration not saved; the previous one is back");
    return;
  }
  char t[96];
  snprintf(t, sizeof(t), "Tap anywhere to try it. Without Save, the old calibration returns in %d s.", s_countdown);
  lv_label_set_text(s_detail, t);
}

void beginCollect() {
  s_stage = Stage::Collect;
  s_idx = 0;
  s_samples = 0;
  clearButtons();
  showMarker(false);
  TouchDriver::setCalibrationEnabled(false); // collect what the panel itself reports
  showTarget();
  // narrow and off the bottom targets, so a corner tap can't hit it
  lv_obj_t *row = buttonRow();
  lv_obj_set_width(row, 140);
  lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -36);
  addButton(row, "Cancel", false, onCancel);
}

void finishCollect() {
  if (s_target) lv_obj_del(s_target);
  s_target = nullptr;
  paintDots();
  float maxErr = 0, meanErr = 0;
  bool ok = oslogic::touchCalFit(s_rawX, s_rawY, s_tx, s_ty, kPoints, s_fit);
  if (ok) oslogic::touchCalError(s_fit, s_rawX, s_rawY, s_tx, s_ty, kPoints, maxErr, meanErr);
  ok = ok && oslogic::touchCalPlausible(s_fit, s_w, s_h) && maxErr <= kMaxFitError;
  lv_obj_t *row = buttonRow();
  if (!ok) {
    s_stage = Stage::Failed;
    TouchDriver::setCalibrationEnabled(true);
    char d[120];
    snprintf(d, sizeof(d), "The taps did not line up (largest error %d px). Tap each target's center and try again.",
             (int)lrintf(maxErr));
    setPrompt("Calibration failed", d);
    addButton(row, "Cancel", false, onCancel);
    addButton(row, "Try again", true, onRetry);
    return;
  }
  s_stage = Stage::Review;
  const float m[6] = {s_fit.a, s_fit.b, s_fit.c, s_fit.d, s_fit.e, s_fit.f};
  TouchDriver::setCalibration(m);
  TouchDriver::setCalibrationEnabled(true);
  char p[64];
  snprintf(p, sizeof(p), "Average error %.1f px", (double)meanErr);
  setPrompt(p, "");
  s_countdown = kConfirmSeconds + 1;
  tick(nullptr);
  addButton(row, "Retry", false, onRetry);
  addButton(row, "Cancel", false, onCancel);
  addButton(row, "Save", true, onSave);
}

void onTouch(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  lv_indev_t *in = lv_indev_get_act();
  if (!in) return;
  lv_point_t p;
  lv_indev_get_point(in, &p);
  if (s_stage == Stage::Review || s_stage == Stage::Test) {
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) moveMarker(p);
    return;
  }
  if (s_stage != Stage::Collect) return;
  if (code == LV_EVENT_PRESSED) {
    s_sumX = s_sumY = 0;
    s_samples = 0;
  } else if (code == LV_EVENT_PRESSING) {
    // average the steady part of the press; the first samples wobble as the finger lands
    if (++s_samples > kSettleSamples) {
      s_sumX += p.x;
      s_sumY += p.y;
    }
  } else if (code == LV_EVENT_RELEASED) {
    int used = s_samples - kSettleSamples;
    float x = used > 0 ? s_sumX / used : p.x, y = used > 0 ? s_sumY / used : p.y;
    float dx = x - s_tx[s_idx], dy = y - s_ty[s_idx];
    if (sqrtf(dx * dx + dy * dy) > kMaxTapDistance) {
      lv_label_set_text(s_detail, "That tap was far from the target. Tap the center of the crosshair.");
      return;
    }
    s_rawX[s_idx] = x;
    s_rawY[s_idx] = y;
    if (++s_idx >= kPoints) finishCollect();
    else showTarget();
  }
}

void build(Stage stage) {
  if (s_ov) close();
  s_w = lv_disp_get_hor_res(nullptr);
  s_h = lv_disp_get_ver_res(nullptr);
  const lv_coord_t xs[kPoints] = {kMargin, (lv_coord_t)(s_w - kMargin), (lv_coord_t)(s_w - kMargin), kMargin,
                                  (lv_coord_t)(s_w / 2)};
  const lv_coord_t ys[kPoints] = {kMargin, kMargin, (lv_coord_t)(s_h - kMargin), (lv_coord_t)(s_h - kMargin),
                                  (lv_coord_t)(s_h / 2)};
  for (int i = 0; i < kPoints; ++i) {
    s_tx[i] = xs[i];
    s_ty[i] = ys[i];
  }
  s_hadPrev = TouchDriver::getCalibration(s_prev);
  s_saved = false;
  s_stage = stage;

  s_ov = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_ov);
  lv_obj_set_size(s_ov, s_w, s_h);
  lv_obj_set_style_bg_color(s_ov, Theme::pal().bg, 0);
  lv_obj_set_style_bg_opa(s_ov, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(s_ov, Theme::pal().text, 0);
  lv_obj_clear_flag(s_ov, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_ov, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_ov, onTouch, LV_EVENT_ALL, nullptr);

  lv_obj_t *title = Ui::label(s_ov, stage == Stage::Test ? "Touch Test" : "Touch Calibration", Theme::title());
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 72);
  lv_obj_t *txt = Ui::plain(s_ov); // prompt + detail stay centred as their text changes
  lv_obj_set_size(txt, s_w - 56, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(txt, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(txt, 8, 0);
  lv_obj_align(txt, LV_ALIGN_CENTER, 0, 64);
  s_prompt = Ui::label(txt, "", Theme::text());
  s_detail = Ui::label(txt, "", Theme::small());
  lv_obj_t *labels[] = {s_prompt, s_detail};
  for (lv_obj_t *l : labels) {
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  }

  if (stage != Stage::Test) {
    lv_obj_t *dots = Ui::row(s_ov, 10);
    lv_obj_align(dots, LV_ALIGN_CENTER, 0, 140);
    for (int i = 0; i < kPoints; ++i) {
      s_dots[i] = box(dots, 10, 10, Theme::pal().divider);
      lv_obj_set_style_radius(s_dots[i], 5, 0);
    }
  } else {
    for (int i = 0; i < kPoints; ++i) {
      lv_obj_t *r = box(s_ov, 30, 30, Theme::pal().muted, true);
      lv_obj_set_pos(r, (lv_coord_t)s_tx[i] - 15, (lv_coord_t)s_ty[i] - 15);
    }
  }
  // finger marker (review and test)
  s_hLine = box(s_ov, s_w, 1, Theme::pal().accent);
  lv_obj_set_style_bg_opa(s_hLine, LV_OPA_50, 0);
  s_vLine = box(s_ov, 1, s_h, Theme::pal().accent);
  lv_obj_set_style_bg_opa(s_vLine, LV_OPA_50, 0);
  s_marker = box(s_ov, 26, 26, Theme::pal().accent, true);
  lv_obj_set_style_border_width(s_marker, 3, 0);
  s_coords = Ui::label(s_ov, "", Theme::small());
  lv_obj_align(s_coords, LV_ALIGN_TOP_MID, 0, 104);
  showMarker(false);

  s_timer = lv_timer_create(tick, 1000, nullptr);
  if (stage == Stage::Test) {
    TouchDriver::setCalibrationEnabled(true);
    setPrompt("Touch anywhere", "The ring and lines should sit right under your finger. The circles mark the "
                                "calibration points.");
    lv_obj_t *row = buttonRow();
    addButton(row, "Done", true, onCancel);
  } else {
    beginCollect();
  }
}

} // namespace

void startCalibration(SavedCb onSaved, void *ud) {
  build(Stage::Collect);
  s_onSaved = onSaved;
  s_savedUd = ud;
}
void startTest() {
  build(Stage::Test);
  s_onSaved = nullptr;
}
bool isOpen() { return s_ov != nullptr; }

void close() {
  if (!s_ov) return;
  if (s_timer) lv_timer_del(s_timer);
  s_timer = nullptr;
  if (!s_saved && s_stage != Stage::Test) restorePrevious();
  TouchDriver::setCalibrationEnabled(true);
  lv_obj_del_async(s_ov); // a button on the overlay may be the caller
  s_ov = s_target = s_prompt = s_detail = s_marker = s_hLine = s_vLine = s_coords = s_btns = nullptr;
  memset(s_dots, 0, sizeof(s_dots));
}

bool calibrated() {
  float m[6];
  if (!TouchDriver::getCalibration(m)) return false;
  oslogic::TouchCal c{m[0], m[1], m[2], m[3], m[4], m[5]};
  return !oslogic::touchCalIsIdentity(c);
}

void reset() {
  TouchDriver::setCalibration(nullptr);
  Settings::remove("touch", "cal");
}

} // namespace TouchCalScreen
