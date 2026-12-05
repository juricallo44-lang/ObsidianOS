// AppKit — small helpers shared by the apps: themed keypads, result cards,
// number formatting and LVGL callback plumbing.
#pragma once
#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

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
// Free a heap object (malloc'd) when its widget is deleted.
void deleteWith(lv_obj_t *obj, void *heapPtr);

// ---- pickers (bottom sheets). cb runs after the sheet closes.
using TimeCb = void (*)(void *ud, time_t t);
// Month calendar; the result keeps the time of day of `initial`.
void pickDate(const char *title, time_t initial, TimeCb cb, void *ud);
// Hour + minute rollers; the result keeps the date of `initial`.
void pickTime(const char *title, time_t initial, bool h24, TimeCb cb, void *ud);
// Snackbar floating at the bottom of `parent` with an Undo button.
void undoBar(lv_obj_t *parent, const char *text, Ui::Cb onUndo, void *ud, uint32_t ms = 4000);

// ---- images
// Write w x h pixels (LVGL colour format, row-major) as a 24-bit bottom-up BMP.
bool saveBmp(const char *path, const lv_color_t *px, int w, int h);
// Folder for user pictures: /sd/photos when the card is mounted, else /littlefs/photos.
const char *photosDir();

// ---- map pins (shared by Maps and Compass), stored in /littlefs/maps_pins.json
struct MapPin {
  char name[32];
  float lat;
  float lon;
};
constexpr int kMaxMapPins = 50;
int loadMapPins(MapPin *out, int max);           // returns the count (0 when missing)
bool saveMapPins(const MapPin *pins, int count);

// ---- small text / date helpers
// Local midnight of the day containing t.
time_t dayStart(time_t t);
// "2026-12-04" for t (local).
void isoDate(time_t t, char out[11]);
// Parse "YYYY-MM-DD" into local midnight. false if invalid.
bool parseIsoDate(const char *s, time_t &out);
// Case-insensitive substring search.
bool containsNoCase(const char *hay, const char *needle);
// Copy the first line of text (max cap-1 bytes), trimmed.
void firstLine(const char *text, char *out, size_t cap);
} // namespace Kit

// Bind an LVGL event to a member function: KIT_EVENT(obj, Class, method, code)
#define KIT_EVENT(OBJ, CLS, METHOD, CODE)                                                                  \
  lv_obj_add_event_cb(                                                                                     \
      OBJ, [](lv_event_t *e) { static_cast<CLS *>(lv_event_get_user_data(e))->METHOD(e); }, CODE, this)
