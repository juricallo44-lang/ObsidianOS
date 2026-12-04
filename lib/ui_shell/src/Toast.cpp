#include "Toast.h"

#include <lvgl.h>
#include <string.h>

#include "Theme.h"

namespace {
struct Item {
  ToastKind kind;
  char text[100];
};
constexpr int kQueue = 6;
Item s_q[kQueue];
int s_head = 0, s_count = 0;
lv_obj_t *s_box = nullptr;
lv_obj_t *s_icon = nullptr;
lv_obj_t *s_label = nullptr;
lv_timer_t *s_timer = nullptr;
bool s_showing = false;

void showNext();

void slide(lv_coord_t from, lv_coord_t to, bool closing) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, s_box);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_time(&a, 160);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, [](void *o, int32_t v) { lv_obj_set_y(static_cast<lv_obj_t *>(o), (lv_coord_t)v); });
  if (closing)
    lv_anim_set_ready_cb(&a, [](lv_anim_t *) {
      lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
      s_showing = false;
      showNext();
    });
  lv_anim_start(&a);
}

void dismiss() {
  if (!s_showing) return;
  if (s_timer) {
    lv_timer_del(s_timer);
    s_timer = nullptr;
  }
  slide(lv_obj_get_y(s_box), -50, true);
}

void showNext() {
  if (s_showing || s_count == 0) return;
  Item it = s_q[s_head];
  s_head = (s_head + 1) % kQueue;
  --s_count;
  const Palette &p = Theme::pal();
  const char *sym = LV_SYMBOL_BELL;
  lv_color_t c = p.accent;
  switch (it.kind) {
  case ToastKind::Success: sym = LV_SYMBOL_OK; c = p.success; break;
  case ToastKind::Warning: sym = LV_SYMBOL_WARNING; c = p.warning; break;
  case ToastKind::Error: sym = LV_SYMBOL_CLOSE; c = p.error; break;
  case ToastKind::Info: break;
  }
  lv_label_set_text(s_icon, sym);
  lv_obj_set_style_text_color(s_icon, c, 0);
  lv_obj_set_style_border_color(s_box, c, 0);
  lv_label_set_text(s_label, it.text);
  lv_obj_clear_flag(s_box, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_box);
  s_showing = true;
  slide(-50, 32, false);
  s_timer = lv_timer_create([](lv_timer_t *) { s_timer = nullptr; dismiss(); }, 2500, nullptr);
  lv_timer_set_repeat_count(s_timer, 1);
}

void onGesture(lv_event_t *) {
  lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_get_act());
  if (d == LV_DIR_TOP) dismiss();
}
} // namespace

namespace Toast {

void begin() {
  s_box = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_box);
  lv_obj_add_style(s_box, Theme::sheet(), 0);
  lv_obj_set_style_radius(s_box, 14, 0);
  lv_obj_set_style_pad_hor(s_box, 12, 0);
  lv_obj_set_style_pad_ver(s_box, 0, 0);
  lv_obj_set_style_border_width(s_box, 1, 0);
  lv_obj_set_size(s_box, 300, 44);
  lv_obj_set_x(s_box, 10);
  lv_obj_set_y(s_box, -50);
  lv_obj_set_flex_flow(s_box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_box, 10, 0);
  lv_obj_clear_flag(s_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(s_box, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_flag(s_box, LV_OBJ_FLAG_CLICKABLE);
  s_icon = lv_label_create(s_box);
  s_label = lv_label_create(s_box);
  lv_label_set_long_mode(s_label, LV_LABEL_LONG_DOT);
  lv_obj_set_flex_grow(s_label, 1);
  lv_obj_add_event_cb(s_box, onGesture, LV_EVENT_GESTURE, nullptr);
  lv_obj_add_event_cb(s_box, [](lv_event_t *) { dismiss(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
}

void show(ToastKind kind, const char *text) {
  if (!s_box || !text) return;
  if (s_count == kQueue) { // drop the oldest queued one
    s_head = (s_head + 1) % kQueue;
    --s_count;
  }
  Item &it = s_q[(s_head + s_count) % kQueue];
  it.kind = kind;
  strlcpy(it.text, text, sizeof(it.text));
  ++s_count;
  showNext();
}

void info(const char *text) { show(ToastKind::Info, text); }
void success(const char *text) { show(ToastKind::Success, text); }
void warning(const char *text) { show(ToastKind::Warning, text); }
void error(const char *text) { show(ToastKind::Error, text); }

} // namespace Toast
