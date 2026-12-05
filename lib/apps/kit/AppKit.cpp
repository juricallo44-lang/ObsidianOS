#include "AppKit.h"

#include <ctype.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Storage.h"
#include "TimeService.h"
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

// ------------------------------------------------------------------ pickers

namespace Kit {
namespace {
struct PickCtx {
  TimeCb cb;
  void *ud;
  time_t initial;
  lv_obj_t *a;
  lv_obj_t *b;
};

PickCtx *newPick(TimeCb cb, void *ud, time_t initial) {
  PickCtx *c = static_cast<PickCtx *>(malloc(sizeof(PickCtx)));
  if (!c) return nullptr;
  c->cb = cb;
  c->ud = ud;
  c->initial = initial;
  c->a = c->b = nullptr;
  return c;
}

const char *hourOptions(bool h24) {
  static char s24[24 * 3];
  static char s12[24 * 6];
  char *buf = h24 ? s24 : s12;
  if (!buf[0]) {
    size_t cap = h24 ? sizeof(s24) : sizeof(s12);
    for (int h = 0; h < 24; ++h) {
      char item[8];
      if (h24) snprintf(item, sizeof(item), "%s%02d", h ? "\n" : "", h);
      else snprintf(item, sizeof(item), "%s%d %s", h ? "\n" : "", h % 12 ? h % 12 : 12, h < 12 ? "AM" : "PM");
      strlcat(buf, item, cap);
    }
  }
  return buf;
}

const char *minuteOptions() {
  static char s[60 * 3];
  if (!s[0])
    for (int m = 0; m < 60; ++m) {
      char item[5];
      snprintf(item, sizeof(item), "%s%02d", m ? "\n" : "", m);
      strlcat(s, item, sizeof(s));
    }
  return s;
}

// starting point of a picker: the given time, else now, else (clock unset)
// the firmware build date rather than 1970. Times before 2024 come from an
// unset clock and count as "no time given".
time_t pickBase(time_t initial) {
  if (initial >= 1704067200) return initial;
  if (TimeService::valid()) return TimeService::now();
  struct tm d;
  TimeService::displayDate(d);
  return mktime(&d);
}
} // namespace

void pickDate(const char *title, time_t initial, TimeCb cb, void *ud) {
  PickCtx *c = newPick(cb, ud, pickBase(initial));
  if (!c) return;
  lv_obj_t *box = Ui::sheet(title, 400);
  deleteWith(box, c);
  struct tm t;
  TimeService::localFrom(c->initial, t);
  lv_obj_t *cal = lv_calendar_create(box);
  lv_obj_set_size(cal, 296, 300);
  lv_calendar_header_arrow_create(cal);
  lv_calendar_set_showed_date(cal, (uint32_t)(t.tm_year + 1900), (uint32_t)(t.tm_mon + 1));
  static lv_calendar_date_t s_sel;
  s_sel.year = (uint16_t)(t.tm_year + 1900);
  s_sel.month = (int8_t)(t.tm_mon + 1);
  s_sel.day = (int8_t)t.tm_mday;
  lv_calendar_set_highlighted_dates(cal, &s_sel, 1);
  if (TimeService::valid()) {
    struct tm now;
    TimeService::localNow(now);
    lv_calendar_set_today_date(cal, (uint32_t)(now.tm_year + 1900), (uint32_t)(now.tm_mon + 1), (uint32_t)now.tm_mday);
  } else {
    lv_calendar_set_today_date(cal, 0, 1, 1); // clock unset: no "today" ring
  }
  lv_obj_add_style(cal, Theme::card(), 0);
  lv_obj_set_style_text_color(cal, Theme::pal().text, LV_PART_ITEMS);
  lv_obj_set_style_bg_opa(cal, LV_OPA_TRANSP, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(cal, Theme::pal().accent, LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_bg_opa(cal, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_text_color(cal, Theme::pal().ink, LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_add_event_cb(
      cal,
      [](lv_event_t *e) {
        PickCtx *c = static_cast<PickCtx *>(lv_event_get_user_data(e));
        lv_calendar_date_t d;
        if (lv_calendar_get_pressed_date(lv_event_get_current_target(e), &d) != LV_RES_OK) return;
        struct tm t;
        TimeService::localFrom(c->initial, t);
        t.tm_year = d.year - 1900;
        t.tm_mon = d.month - 1;
        t.tm_mday = d.day;
        t.tm_isdst = -1;
        time_t r = mktime(&t);
        TimeCb cb = c->cb;
        void *ud = c->ud;
        Ui::closeModal();
        if (cb) cb(ud, r);
      },
      LV_EVENT_VALUE_CHANGED, c);
}

void pickTime(const char *title, time_t initial, bool h24, TimeCb cb, void *ud) {
  PickCtx *c = newPick(cb, ud, pickBase(initial));
  if (!c) return;
  lv_obj_t *box = Ui::sheet(title, 330);
  deleteWith(box, c);
  struct tm t;
  TimeService::localFrom(c->initial, t);
  lv_obj_t *r = Ui::row(box, 12);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  c->a = lv_roller_create(r);
  lv_roller_set_options(c->a, hourOptions(h24), LV_ROLLER_MODE_INFINITE);
  lv_roller_set_selected(c->a, (uint16_t)t.tm_hour, LV_ANIM_OFF);
  c->b = lv_roller_create(r);
  lv_roller_set_options(c->b, minuteOptions(), LV_ROLLER_MODE_INFINITE);
  lv_roller_set_selected(c->b, (uint16_t)t.tm_min, LV_ANIM_OFF);
  for (lv_obj_t *ro : {c->a, c->b}) {
    lv_roller_set_visible_row_count(ro, 4);
    lv_obj_set_width(ro, 110);
    lv_obj_add_style(ro, Theme::card(), 0);
    lv_obj_set_style_text_font(ro, Theme::font20(), 0);
    lv_obj_set_style_text_color(ro, Theme::pal().text, 0);
    lv_obj_set_style_bg_color(ro, Theme::pal().accent, LV_PART_SELECTED);
    lv_obj_set_style_text_color(ro, Theme::pal().ink, LV_PART_SELECTED);
  }
  lv_obj_t *ok = Ui::button(box, "Set", true,
                            [](void *ud) {
                              PickCtx *c = static_cast<PickCtx *>(ud);
                              struct tm t;
                              TimeService::localFrom(c->initial, t);
                              t.tm_hour = lv_roller_get_selected(c->a);
                              t.tm_min = lv_roller_get_selected(c->b);
                              t.tm_sec = 0;
                              t.tm_isdst = -1;
                              time_t r = mktime(&t);
                              TimeCb cb = c->cb;
                              void *cud = c->ud;
                              Ui::closeModal();
                              if (cb) cb(cud, r);
                            },
                            c);
  lv_obj_set_width(ok, lv_pct(100));
}

void undoBar(lv_obj_t *parent, const char *text, Ui::Cb onUndo, void *ud, uint32_t ms) {
  struct UndoCtx {
    Ui::Cb cb;
    void *ud;
    lv_timer_t *timer;
    lv_obj_t *bar;
  };
  UndoCtx *c = static_cast<UndoCtx *>(malloc(sizeof(UndoCtx)));
  if (!c) return;
  lv_obj_t *bar = lv_obj_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_add_style(bar, Theme::card(), 0);
  lv_obj_set_style_bg_color(bar, lv_color_mix(Theme::pal().text, Theme::pal().tile, 40), 0);
  lv_obj_set_style_shadow_width(bar, 16, 0);
  lv_obj_set_style_shadow_opa(bar, LV_OPA_40, 0);
  lv_obj_set_size(bar, 296, 52);
  lv_obj_add_flag(bar, LV_OBJ_FLAG_FLOATING);
  lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -10);
  lv_obj_t *l = Ui::label(bar, text, Theme::text());
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_set_width(l, 190);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  c->cb = onUndo;
  c->ud = ud;
  c->bar = bar;
  lv_obj_t *b = Ui::button(bar, "Undo", true,
                           [](void *p) {
                             UndoCtx *c = static_cast<UndoCtx *>(p);
                             Ui::Cb cb = c->cb;
                             void *cud = c->ud;
                             lv_obj_del_async(c->bar);
                             if (cb) cb(cud);
                           },
                           c);
  lv_obj_set_height(b, 36);
  lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
  c->timer = lv_timer_create([](lv_timer_t *t) { lv_obj_del(static_cast<UndoCtx *>(t->user_data)->bar); }, ms, c);
  lv_obj_add_event_cb(
      bar,
      [](lv_event_t *e) {
        UndoCtx *c = static_cast<UndoCtx *>(lv_event_get_user_data(e));
        lv_timer_del(c->timer);
        free(c);
      },
      LV_EVENT_DELETE, c);
  lv_obj_fade_in(bar, 150, 0);
}

time_t dayStart(time_t t) {
  struct tm tm;
  TimeService::localFrom(t, tm);
  tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
  tm.tm_isdst = -1;
  return mktime(&tm);
}

void isoDate(time_t t, char out[11]) {
  struct tm tm;
  TimeService::localFrom(t, tm);
  char buf[40]; // room for any int values
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
  strlcpy(out, buf, 11);
}

bool parseIsoDate(const char *s, time_t &out) {
  int y, m, d;
  if (!s || sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3 || y < 1970 || m < 1 || m > 12 || d < 1 || d > 31) return false;
  struct tm tm = {};
  tm.tm_year = y - 1900;
  tm.tm_mon = m - 1;
  tm.tm_mday = d;
  tm.tm_isdst = -1;
  out = mktime(&tm);
  return out != (time_t)-1;
}

bool containsNoCase(const char *hay, const char *needle) {
  if (!needle || !*needle) return true;
  if (!hay) return false;
  size_t n = strlen(needle);
  for (const char *p = hay; *p; ++p) {
    size_t i = 0;
    while (i < n && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) ++i;
    if (i == n) return true;
  }
  return false;
}

void firstLine(const char *text, char *out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!text) return;
  while (*text == ' ' || *text == '\n' || *text == '\r' || *text == '\t') ++text;
  size_t i = 0;
  while (text[i] && text[i] != '\n' && text[i] != '\r' && i + 1 < cap) {
    out[i] = text[i];
    ++i;
  }
  out[i] = 0;
  while (i > 0 && out[i - 1] == ' ') out[--i] = 0;
}
// ---------------------------------------------------------------- images
bool saveBmp(const char *path, const lv_color_t *px, int w, int h) {
  if (!px || w <= 0 || h <= 0) return false;
  const uint32_t rowBytes = ((uint32_t)w * 3 + 3) & ~3u;
  const uint32_t dataBytes = rowBytes * (uint32_t)h;
  const uint32_t total = 54 + dataBytes;
  uint8_t *buf = static_cast<uint8_t *>(heap_caps_calloc(1, total, MALLOC_CAP_SPIRAM));
  if (!buf) return false;
  auto u32 = [&](uint32_t o, uint32_t v) {
    buf[o] = (uint8_t)v;
    buf[o + 1] = (uint8_t)(v >> 8);
    buf[o + 2] = (uint8_t)(v >> 16);
    buf[o + 3] = (uint8_t)(v >> 24);
  };
  buf[0] = 'B';
  buf[1] = 'M';
  u32(2, total);
  u32(10, 54);
  u32(14, 40);
  u32(18, (uint32_t)w);
  u32(22, (uint32_t)h);
  buf[26] = 1;
  buf[28] = 24;
  u32(34, dataBytes);
  u32(38, 2835);
  u32(42, 2835);
  for (int y = 0; y < h; ++y) {
    uint8_t *row = buf + 54 + (uint32_t)(h - 1 - y) * rowBytes;
    for (int x = 0; x < w; ++x) {
      uint32_t c = lv_color_to32(px[(size_t)y * (size_t)w + (size_t)x]);
      row[x * 3 + 0] = (uint8_t)c;         // B
      row[x * 3 + 1] = (uint8_t)(c >> 8);  // G
      row[x * 3 + 2] = (uint8_t)(c >> 16); // R
    }
  }
  char dir[128];
  strlcpy(dir, path, sizeof(dir));
  char *slash = strrchr(dir, '/');
  if (slash && slash != dir) {
    *slash = 0;
    Storage::mkdirs(dir);
  }
  bool ok = Storage::writeAtomic(path, buf, total);
  heap_caps_free(buf);
  return ok;
}

const char *photosDir() { return Storage::sdMounted() ? SD_ROOT "/photos" : FS_ROOT "/photos"; }

static const char *kMapPinsPath = FS_ROOT "/maps_pins.json";

int loadMapPins(MapPin *out, int max) {
  JsonDocument doc(Json::psram());
  if (!Storage::loadJson(kMapPinsPath, doc)) return 0;
  int n = 0;
  for (JsonObject o : doc["pins"].as<JsonArray>()) {
    if (n >= max) break;
    float lat = o["la"] | 999.0f, lon = o["lo"] | 999.0f;
    if (lat < -90.0f || lat > 90.0f || lon < -180.0f || lon > 180.0f) continue; // skip corrupt entries
    strlcpy(out[n].name, o["n"] | "Pin", sizeof(out[n].name));
    out[n].lat = lat;
    out[n].lon = lon;
    ++n;
  }
  return n;
}

bool saveMapPins(const MapPin *pins, int count) {
  JsonDocument doc(Json::psram());
  JsonArray arr = doc["pins"].to<JsonArray>();
  for (int i = 0; i < count; ++i) {
    JsonObject o = arr.add<JsonObject>();
    o["n"] = pins[i].name;
    o["la"] = pins[i].lat;
    o["lo"] = pins[i].lon;
  }
  return Storage::saveJson(kMapPinsPath, doc);
}
} // namespace Kit
