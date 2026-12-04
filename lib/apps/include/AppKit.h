// AppKit — small helpers shared by the apps: themed keypads, result cards,
// number formatting and LVGL callback plumbing.
#pragma once
#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>

#include "Theme.h"
#include "Widgets.h"

namespace Kit {
// Button matrix styled as rounded tiles. map must outlive the widget (static).
lv_obj_t *keypad(lv_obj_t *parent, const char *const *map, lv_coord_t w, lv_coord_t h, lv_coord_t gap = 6);
// Card with a small caption and a big value label; returns the value label.
lv_obj_t *valueCard(lv_obj_t *parent, const char *caption, const char *value, bool accent = false);
// Caption + value pair in a row ("Tip" .......... "12.00"); returns the value label.
lv_obj_t *kvRow(lv_obj_t *parent, const char *key, const char *value);
// Number formatting with a fixed number of decimals, trailing zeros trimmed when trim.
void fmtFixed(double v, int decimals, bool trim, char *out, size_t cap);
// Parse a decimal typed on the keyboard ("1,5" accepted). false on empty/invalid.
bool parseDouble(const char *s, double &out);
// Unbiased hardware random numbers (esp_random + rejection sampling).
uint32_t randBelow(uint32_t n);            // [0, n)
int32_t randRange(int32_t lo, int32_t hi); // inclusive
// Free a heap object when its widget is deleted.
void deleteWith(lv_obj_t *obj, void *heapPtr);
} // namespace Kit

// Bind an LVGL event to a member function: KIT_EVENT(obj, Class, method, code)
#define KIT_EVENT(OBJ, CLS, METHOD, CODE)                                                                  \
  lv_obj_add_event_cb(                                                                                     \
      OBJ, [](lv_event_t *e) { static_cast<CLS *>(lv_event_get_user_data(e))->METHOD(e); }, CODE, this)
