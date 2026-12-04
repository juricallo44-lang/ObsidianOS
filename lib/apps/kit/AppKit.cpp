#include "AppKit.h"

#include <esp_random.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "os_logic/misc.h"

namespace Kit {

lv_obj_t *keypad(lv_obj_t *parent, const char *const *map, lv_coord_t w, lv_coord_t h, lv_coord_t gap) {
  lv_obj_t *bm = lv_btnmatrix_create(parent);
  lv_btnmatrix_set_map(bm, const_cast<const char **>(map));
  lv_obj_remove_style_all(bm);
  lv_obj_set_size(bm, w, h);
  lv_obj_set_style_pad_all(bm, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_row(bm, gap, LV_PART_MAIN);
  lv_obj_set_style_pad_column(bm, gap, LV_PART_MAIN);
  lv_obj_add_style(bm, Theme::tile(), LV_PART_ITEMS);
  lv_obj_set_style_radius(bm, 12, LV_PART_ITEMS);
  lv_obj_add_style(bm, Theme::tilePressed(), LV_PART_ITEMS | LV_STATE_PRESSED);
  lv_obj_add_style(bm, Theme::accent(), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_text_font(bm, Theme::font16(), LV_PART_ITEMS);
  lv_obj_add_style(bm, Theme::text(), LV_PART_ITEMS);
  return bm;
}

lv_obj_t *valueCard(lv_obj_t *parent, const char *caption, const char *value, bool accent) {
  lv_obj_t *c = Ui::card(parent);
  if (accent) lv_obj_add_style(c, Theme::accent(), 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(c, 2, 0);
  lv_obj_t *cap = Ui::label(c, caption, accent ? nullptr : Theme::small());
  if (accent) lv_obj_set_style_text_font(cap, Theme::font12(), 0);
  lv_obj_t *v = Ui::label(c, value, Theme::big());
  if (accent) lv_obj_set_style_text_color(v, Theme::pal().ink, 0);
  lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
  lv_obj_set_width(v, lv_pct(100));
  return v;
}

lv_obj_t *kvRow(lv_obj_t *parent, const char *key, const char *value) {
  lv_obj_t *r = Ui::row(parent, 8);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  Ui::label(r, key, Theme::muted());
  lv_obj_t *v = Ui::label(r, value, Theme::text());
  lv_obj_set_style_text_font(v, Theme::font16(), 0);
  return v;
}

void fmtFixed(double v, int decimals, bool trim, char *out, size_t cap) {
  if (isnan(v) || isinf(v)) {
    snprintf(out, cap, "-");
    return;
  }
  snprintf(out, cap, "%.*f", decimals, v);
  if (trim && strchr(out, '.')) {
    char *z = out + strlen(out) - 1;
    while (*z == '0') *z-- = 0;
    if (*z == '.') *z = 0;
  }
  if (!strcmp(out, "-0")) snprintf(out, cap, "0");
}

bool parseDouble(const char *s, double &out) {
  if (!s) return false;
  char buf[48];
  size_t n = 0;
  for (const char *p = s; *p && n < sizeof(buf) - 1; ++p) {
    if (*p == ' ') continue;
    buf[n++] = *p == ',' ? '.' : *p;
  }
  buf[n] = 0;
  if (!n) return false;
  char *end = nullptr;
  double v = strtod(buf, &end);
  if (!end || *end) return false;
  out = v;
  return true;
}

namespace {
uint32_t hw(void *) { return esp_random(); }
} // namespace

uint32_t randBelow(uint32_t n) { return n ? oslogic::uniformBelow(hw, nullptr, n) : 0; }
int32_t randRange(int32_t lo, int32_t hi) { return oslogic::uniformRange(hw, nullptr, lo, hi); }

void deleteWith(lv_obj_t *obj, void *heapPtr) {
  lv_obj_add_event_cb(
      obj, [](lv_event_t *e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, heapPtr);
}

} // namespace Kit
