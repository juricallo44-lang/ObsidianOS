#include "MapsApp.h"

#include <math.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "NetService.h"
#include "Settings.h"
#include "Toast.h"
#include "os_logic/geo.h"

namespace {
// ---------------------------------------------------------------- outlines
// Original, deliberately low-detail coastline sketches drawn for this
// firmware: (longitude, latitude) pairs in degrees. Good enough to orient a
// city dot, not for navigation.
const float kNorthAmerica[] = {
    -168, 66,  -165, 62,  -158, 58,  -153, 57,   -150, 61,  -140, 60,  -135, 57,  -130, 54,  -125, 49, -124, 43,
    -122, 37,  -117, 33,  -114, 30,  -110, 23,   -105, 20,  -97,  16,  -92,  15,  -87,  13,  -83,  9,  -79,  9,
    -77,  8,   -79,  9.5, -83,  15,  -88,  16,   -87,  21,  -90,  21,  -97,  22,  -97,  26,  -94,  29.5, -89, 30,
    -85,  30,  -82,  27,  -81,  25,  -80,  27,   -81,  31,  -76,  35,  -76,  38,  -74,  40.5, -70, 41.5, -70, 43.5,
    -67,  45,  -64,  45,  -61,  46,  -65,  48,   -60,  50,  -56,  52,  -60,  55,  -62,  58,  -65,  60,  -70, 59,
    -77,  62,  -78,  58,  -77,  55,  -80,  51,   -85,  55,  -93,  58,  -95,  62,  -90,  64,  -86,  67,  -95, 68,
    -100, 68,  -110, 68,  -120, 69,  -130, 70,   -140, 70,  -150, 71,  -157, 71,  -163, 69,  -166, 68,
};
const float kSouthAmerica[] = {
    -77, 8,   -80, 1,   -81, -5,  -76, -14, -71, -18, -70, -24, -71, -30, -73, -37, -74, -44, -75, -50,
    -71, -54, -66, -55, -68, -51, -66, -47, -65, -42, -62, -39, -57, -37, -58, -34, -53, -34, -48, -26,
    -45, -23, -41, -22, -39, -15, -35, -9,  -35, -5,  -40, -3,  -45, -1,  -50, 0,   -52, 4,   -57, 6,
    -61, 9,   -64, 10.5, -72, 12, -76, 10,
};
const float kAfrica[] = {
    -17, 21, -16, 15, -17, 14.5, -15, 11, -13, 8,  -10, 5.5, -7, 4.5, -2, 5,   2,   6,   5,  5.5,
    9,   4,  9.5, 1,  9,   -2,   12,  -6, 13,  -12, 12,  -17, 15, -27, 18, -33, 20,  -35, 26, -34,
    31,  -30, 33, -26, 35, -24,  35,  -18, 40, -15, 40,  -10, 39, -5,  42, 0,   46,  3,   51, 11,
    49,  11.5, 44, 12, 42, 15,   39,  19, 37,  22,  35,  27,  33, 31,  30, 31.5, 25, 32,  20, 31,
    15,  32, 11,  33,  10, 37,   3,   37, -2,  35,  -6,  36,  -9, 32,  -10, 29, -13, 27,
};
const float kEurasia[] = {
    -9,  37,  -9,  43,   -2,  43.5, -1,  46,  -4,  48,   2,   51,  4,   52,   8,   54,  10,  54,  11,  57.5,
    13,  55,  18,  55,   21,  57,   24,  59.5, 28, 60,   23,  60.5, 22, 63,   25,  65.8, 21, 65,  17,  62,
    18,  59,  16,  56,   12,  56,   10,  59,  5,   58,   5,   62,  12,  65,   15,  68,  20,  70,  26,  71,
    31,  70,  40,  68,   44,  68,   50,  68,  60,  69,   68,  71,  73,  73,   80,  73,  90,  75,  100, 77,
    105, 78,  113, 74,   130, 72,   140, 72,  150, 71,   160, 70,  170, 70,   179, 65,  173, 61,  163, 59,
    162, 56,  157, 51,   156, 57,   150, 59,  143, 59,   137, 54,  141, 52,   140, 48,  135, 43,  130, 42,
    129, 35,  126, 35,   126, 38,   125, 40,  121, 39,   122, 37,  119, 35,   121, 32,  122, 30,  120, 26,
    117, 23,  113, 22,   110, 21,   108, 21,  106, 18,   109, 15,  109, 11,   105, 9,   105, 10.5, 101, 13,
    100, 8,   103, 2,    101, 3,    98,  8,   98,  16,   94,  17,  92,  22,   90,  22,  86,  20,  80,  15,
    80,  10,  77,  8,    73,  16,   72,  21,  69,  22,   67,  25,  62,  25,   57,  25.5, 56.5, 27, 52,  28,
    50,  30,  48,  30,   50,  26,   52,  24,  56,  24.5, 56,  26,  59,  22.5, 55,  17,  52,  16,  45,  13,
    43,  13,  39,  21,   35,  28,   34,  31.5, 35, 33,   36,  36,  32,  36.5, 28,  36.5, 26, 39,  26,  40.5,
    23,  40,  22,  37,   21,  38,   19,  40,  19.5, 42,  15,  45,  13.5, 45.5, 12, 44,  16,  41,  18,  40,
    16,  38,  12,  41.5, 10,  44,   7,   43.5, 3,  43,   3,   41.5, 0,  39,   -2,  37,  -5,  36,
};
const float kBritain[] = {-5, 50, 1, 51, 2, 53, 0, 54, -2, 56, -2, 58, -5, 58.5, -6, 56, -5, 55, -3, 54, -4, 53, -5, 51.7};
const float kIreland[] = {-10, 51.5, -6, 52, -6, 54, -8, 55.2, -10, 54};
const float kIceland[] = {-24, 65.5, -18, 66.5, -14, 65, -18, 63.4, -22, 64};
const float kGreenland[] = {-73, 78, -60, 82, -30, 83, -20, 80, -18, 75, -22, 70, -30, 68,
                            -40, 65, -43, 60, -50, 62, -54, 67, -58, 75};
const float kJapan[] = {130, 31,  131, 34,   135, 34,   139, 34.8, 140.8, 36, 141, 40, 141.5, 41.5,
                        145, 43.5, 142, 45.5, 140, 42,  139, 39,   136.5, 37, 133, 35.5, 130, 33.5};
const float kAustralia[] = {113, -22, 114, -26, 115, -34,  118, -35, 124, -34,   129, -32,   135, -34.5, 138, -35,
                            140, -38, 146, -39, 150, -37.5, 153, -32, 153.5, -28, 153, -25,   146, -19,   145, -15,
                            142.5, -10.7, 141.5, -13, 141, -17, 136, -15, 137, -12, 132, -11.3, 130, -13, 127, -14,
                            122, -17, 121, -19.5, 117, -20.5};
const float kNzNorth[] = {172.7, -34.5, 174.8, -36.8, 178.5, -37.6, 177, -39.5, 175, -41.5, 174, -39.5};
const float kNzSouth[] = {172.7, -40.5, 174, -41.7, 172.5, -43.7, 171, -45.9, 168, -46.6, 166.5, -45.5, 168.5, -44,
                          170.5, -42.5};
const float kMadagascar[] = {49.3, -12, 50.5, -15.5, 49, -20, 47, -25, 45, -25.5, 43.5, -22, 44.5, -16, 47, -14};
const float kSumatra[] = {95.3, 5.6, 98, 4, 104, -2, 106, -6, 101, -3, 97, 2};
const float kBorneo[] = {109, 1.5, 113, 4, 117, 7, 119, 5, 117.5, 1, 116, -3.5, 111, -3, 109, -1};
const float kJava[] = {105.5, -6.8, 111, -6.5, 114.5, -7.8, 108, -7.8};
const float kNewGuinea[] = {131, -1.3, 135, -3.3, 138, -1.5, 141, -2.6, 145, -4,   148, -6,  150.5, -10.5,
                            146, -8,   143, -9,   141, -9.1, 138, -8,   137.5, -5, 133, -4};
const float kLuzon[] = {120, 18.5, 122, 18.5, 122, 14, 124, 12.5, 121, 13.5, 120, 16};
const float kMindanao[] = {122, 8, 126, 9.5, 126, 6.5, 125, 6, 122, 7};
const float kCuba[] = {-85, 22, -82, 23, -77, 22, -74, 20.2, -77.5, 19.9, -80, 21.6, -84, 21.8};
const float kHispaniola[] = {-74.5, 18.5, -71, 19.9, -68.4, 18.6, -71.5, 17.6};
const float kSriLanka[] = {79.8, 9.8, 81.9, 7.5, 81, 6, 80, 6.2};
const float kCaspian[] = {47, 45, 50, 47, 53, 46, 54, 41, 53, 37, 50, 37, 49, 40, 47, 43};
const float kBlackSea[] = {28, 41, 28, 45, 31, 46.5, 34, 45, 37, 47, 40, 44, 41.5, 41.5, 36, 41.5, 32, 41.8, 29, 41};
const float kAntarctica[] = {-180, -78, -150, -77, -120, -74, -100, -73, -75, -72, -60, -64, -57, -63, -62, -70,
                             -60,  -75, -40,  -78, -20,  -71, 0,    -70, 20,  -70, 40,  -69, 60,  -67, 80,  -67,
                             100,  -66, 120,  -66.5, 140, -66.5, 160, -70, 170, -72, 180, -78};

struct Shape {
  const float *pts;
  uint16_t n; // points
  bool closed;
};
#define MAP_SHAPE(A, C) {A, (uint16_t)(sizeof(A) / sizeof(A[0]) / 2), C}
const Shape kShapes[] = {
    MAP_SHAPE(kNorthAmerica, true), MAP_SHAPE(kSouthAmerica, true), MAP_SHAPE(kAfrica, true),
    MAP_SHAPE(kEurasia, true),      MAP_SHAPE(kBritain, true),      MAP_SHAPE(kIreland, true),
    MAP_SHAPE(kIceland, true),      MAP_SHAPE(kGreenland, true),    MAP_SHAPE(kJapan, true),
    MAP_SHAPE(kAustralia, true),    MAP_SHAPE(kNzNorth, true),      MAP_SHAPE(kNzSouth, true),
    MAP_SHAPE(kMadagascar, true),   MAP_SHAPE(kSumatra, true),      MAP_SHAPE(kBorneo, true),
    MAP_SHAPE(kJava, true),         MAP_SHAPE(kNewGuinea, true),    MAP_SHAPE(kLuzon, true),
    MAP_SHAPE(kMindanao, true),     MAP_SHAPE(kCuba, true),         MAP_SHAPE(kHispaniola, true),
    MAP_SHAPE(kSriLanka, true),     MAP_SHAPE(kCaspian, true),      MAP_SHAPE(kBlackSea, true),
    MAP_SHAPE(kAntarctica, false),
};
#undef MAP_SHAPE
constexpr int kShapeCount = sizeof(kShapes) / sizeof(kShapes[0]);
constexpr int kCoastMax = 520;

// ---------------------------------------------------------------- view
constexpr int kZoomMax = 7;                     // 8 levels: 0..7
constexpr lv_coord_t kMapW = Ui::kW;            // 320
constexpr lv_coord_t kMapH = Ui::kContentH - Ui::kHeaderH; // 384
constexpr double kBaseWorld = 320.0;            // world width in px at zoom 0
constexpr int kHitR = 18;
constexpr int kPathPts = 41;
constexpr int kCityMax = 200;
constexpr int kLabelMax = 96;
constexpr uint32_t kDoubleTapMs = 350;
const int kGridStep[kZoomMax + 1] = {30, 30, 20, 10, 10, 5, 2, 1};
const char *const kDeg = "\xC2\xB0";

double worldPxAt(int z) { return kBaseWorld * (double)(1u << z); }

void fmtLatLon(double lat, double lon, char *out, size_t cap) {
  snprintf(out, cap, "%.2f%s %c, %.2f%s %c", fabs(lat), kDeg, lat >= 0 ? 'N' : 'S', fabs(lon), kDeg,
           lon >= 0 ? 'E' : 'W');
}

void fmtShortLatLon(double lat, double lon, char *out, size_t cap) {
  snprintf(out, cap, "%.1f%c %.1f%c", fabs(lat), lat >= 0 ? 'N' : 'S', fabs(lon), lon >= 0 ? 'E' : 'W');
}

void fmtDistance(double km, char *out, size_t cap) {
  double mi = km * 0.621371;
  if (km < 100.0)
    snprintf(out, cap, "%.1f km  \xE2\x80\xA2  %.1f mi", km, mi);
  else
    snprintf(out, cap, "%.0f km  \xE2\x80\xA2  %.0f mi", km, mi);
}

enum class Kind : uint8_t { None, City, Pin, Point };

struct Place {
  Kind kind = Kind::None;
  int idx = -1; // city or pin index
  double lat = 0, lon = 0;
  char name[40] = {0};
};

struct Label {
  int16_t x, y, w, h; // relative to the map object
  int16_t ref;        // >= 0 city index, < 0 -> pin -(ref + 1)
};

class MapsApp : public AppBase {
public:
  AppId id() const override { return AppId::Maps; }
  const char *title() const override { return "Maps"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    prepareStatic();
    pinCount_ = Kit::loadMapPins(pins_, Kit::kMaxMapPins);
    z_ = Settings::getInt("maps", "z", 0);
    if (z_ < 0 || z_ > kZoomMax) z_ = 0;
    cx_ = Settings::getFloat("maps", "cx", 0.5f);
    cy_ = Settings::getFloat("maps", "cy", 0.5f);

    Ui::header(root, "Maps", LV_SYMBOL_LIST, [](void *ud) { static_cast<MapsApp *>(ud)->openPinList(); }, this);

    const Palette &p = Theme::pal();
    map_ = lv_obj_create(root);
    lv_obj_remove_style_all(map_);
    lv_obj_set_pos(map_, 0, Ui::kHeaderH);
    lv_obj_set_size(map_, kMapW, kMapH);
    lv_obj_set_style_bg_color(map_, p.dark ? lv_color_mix(p.accent, p.bg, 18) : lv_color_mix(p.accent, p.bg, 24), 0);
    lv_obj_set_style_bg_opa(map_, LV_OPA_COVER, 0);
    lv_obj_clear_flag(map_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(map_, LV_OBJ_FLAG_CLICKABLE);
    KIT_EVENT(map_, MapsApp, onDraw, LV_EVENT_DRAW_MAIN);
    KIT_EVENT(map_, MapsApp, onPressed, LV_EVENT_PRESSED);
    KIT_EVENT(map_, MapsApp, onPressing, LV_EVENT_PRESSING);
    KIT_EVENT(map_, MapsApp, onTap, LV_EVENT_SHORT_CLICKED);
    KIT_EVENT(map_, MapsApp, onLongPress, LV_EVENT_LONG_PRESSED);

    // zoom controls
    lv_obj_t *zc = lv_obj_create(map_);
    lv_obj_remove_style_all(zc);
    lv_obj_add_style(zc, Theme::tile(), 0);
    lv_obj_set_style_radius(zc, 12, 0);
    lv_obj_set_style_pad_all(zc, 4, 0);
    lv_obj_set_style_pad_row(zc, 2, 0);
    lv_obj_set_flex_flow(zc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(zc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_size(zc, 48, LV_SIZE_CONTENT);
    lv_obj_align(zc, LV_ALIGN_TOP_RIGHT, -8, 8);
    lv_obj_clear_flag(zc, LV_OBJ_FLAG_SCROLLABLE);
    Ui::iconButton(zc, LV_SYMBOL_PLUS, [](void *ud) { static_cast<MapsApp *>(ud)->zoomBy(1, nullptr); }, this, 40);
    zoomLbl_ = Ui::label(zc, "", Theme::small());
    Ui::iconButton(zc, LV_SYMBOL_MINUS, [](void *ud) { static_cast<MapsApp *>(ud)->zoomBy(-1, nullptr); }, this,
                   40);
    Ui::iconButton(zc, LV_SYMBOL_HOME, [](void *ud) { static_cast<MapsApp *>(ud)->resetView(); }, this, 40);

    // selection / measure card
    card_ = lv_obj_create(map_);
    lv_obj_remove_style_all(card_);
    lv_obj_add_style(card_, Theme::card(), 0);
    lv_obj_set_width(card_, kMapW - 16);
    lv_obj_set_height(card_, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card_, 6, 0);
    lv_obj_align(card_, LV_ALIGN_BOTTOM_MID, 0, -8);
    lv_obj_clear_flag(card_, LV_OBJ_FLAG_SCROLLABLE);
    cardTitle_ = Ui::label(card_, "");
    lv_obj_set_style_text_font(cardTitle_, Theme::font16(), 0);
    lv_label_set_long_mode(cardTitle_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(cardTitle_, lv_pct(100));
    cardSub_ = Ui::labelWrap(card_, "", Theme::small());
    cardBtns_ = Ui::row(card_, 6);
    lv_obj_set_width(cardBtns_, lv_pct(100));
    lv_obj_add_flag(card_, LV_OBJ_FLAG_HIDDEN);

    clampView();
    viewChanged();
  }

  void onPause() override { saveView(); }

  void onDestroy() override {
    lv_async_call_cancel(asyncCard, this);
    saveView();
  }

  bool onBack() override {
    if (measuring_ || hasMeasure_ || sel_.kind != Kind::None) {
      clearAll();
      return true;
    }
    return false;
  }

private:
  // ------------------------------------------------------------ static data
  void prepareStatic() {
    coastN_ = 0;
    for (int s = 0; s < kShapeCount; ++s) {
      shapeStart_[s] = (int16_t)coastN_;
      for (int i = 0; i < kShapes[s].n && coastN_ < kCoastMax; ++i) {
        double x, y;
        oslogic::mercatorProject(kShapes[s].pts[i * 2 + 1], kShapes[s].pts[i * 2], x, y);
        coastX_[coastN_] = (float)x;
        coastY_[coastN_] = (float)y;
        ++coastN_;
      }
      shapeLen_[s] = (int16_t)(coastN_ - shapeStart_[s]);
    }
    cityN_ = oslogic::mapCityCount();
    if (cityN_ > kCityMax) cityN_ = kCityMax;
    for (int i = 0; i < cityN_; ++i) {
      const oslogic::MapCity &c = oslogic::mapCity(i);
      double x, y;
      oslogic::mercatorProject(c.lat, c.lon, x, y);
      cityX_[i] = (float)x;
      cityY_[i] = (float)y;
      lv_point_t sz;
      lv_txt_get_size(&sz, c.name, Theme::font12(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
      cityW_[i] = (int16_t)sz.x;
    }
  }

  // ------------------------------------------------------------ view math
  double worldPx() const { return worldPxAt(z_); }
  double toSx(double nx) const { return ox_ + nx * W_; }
  double toSy(double ny) const { return oy_ + ny * W_; }

  void updateTransform() {
    lv_obj_get_coords(map_, &area_);
    W_ = worldPx();
    ox_ = area_.x1 + kMapW / 2.0 - cx_ * W_;
    oy_ = area_.y1 + kMapH / 2.0 - cy_ * W_;
  }

  void clampView() {
    double W = worldPx();
    double hw = kMapW / 2.0 / W, hh = kMapH / 2.0 / W;
    if (hw >= 0.5)
      cx_ = 0.5;
    else
      cx_ = cx_ < hw ? hw : (cx_ > 1.0 - hw ? 1.0 - hw : cx_);
    if (hh >= 0.5)
      cy_ = 0.5;
    else
      cy_ = cy_ < hh ? hh : (cy_ > 1.0 - hh ? 1.0 - hh : cy_);
  }

  void screenToNorm(const lv_point_t &pt, double &nx, double &ny) {
    updateTransform();
    nx = (pt.x - ox_) / W_;
    ny = (pt.y - oy_) / W_;
    nx = nx < 0 ? 0 : (nx > 1 ? 1 : nx);
    ny = ny < 0 ? 0 : (ny > 1 ? 1 : ny);
  }

  void saveView() {
    Settings::setInt("maps", "z", z_);
    Settings::setFloat("maps", "cx", (float)cx_);
    Settings::setFloat("maps", "cy", (float)cy_);
  }

  void viewChanged() {
    updateTransform();
    relayout();
    lv_label_set_text_fmt(zoomLbl_, "%d/%d", z_ + 1, kZoomMax + 1);
    lv_obj_invalidate(map_);
  }

  void zoomBy(int d, const lv_point_t *at) {
    int nz = z_ + d;
    if (nz < 0 || nz > kZoomMax) return;
    double px = cx_, py = cy_;
    if (at) screenToNorm(*at, px, py);
    double f = worldPxAt(z_) / worldPxAt(nz);
    cx_ = px + (cx_ - px) * f;
    cy_ = py + (cy_ - py) * f;
    z_ = nz;
    clampView();
    viewChanged();
  }

  void resetView() {
    z_ = 0;
    cx_ = cy_ = 0.5;
    viewChanged();
  }

  void centerOn(double lat, double lon, int minZoom) {
    double x, y;
    oslogic::mercatorProject(lat, lon, x, y);
    cx_ = x;
    cy_ = y;
    if (z_ < minZoom) z_ = minZoom;
    clampView();
    viewChanged();
  }

  bool cityVisible(int i) const { return oslogic::mapCity(i).tier <= z_ + 1; }
  bool cityLabelled(int i) const { return oslogic::mapCity(i).tier < z_ || (z_ == 0 && oslogic::mapCity(i).tier == 0); }

  // Label placement is computed once per view change so that every partial
  // redraw chunk sees the same layout.
  void relayout() {
    labelN_ = 0;
    for (int i = 0; i < pinCount_; ++i) {
      double x, y;
      oslogic::mercatorProject(pins_[i].lat, pins_[i].lon, x, y);
      lv_point_t sz;
      lv_txt_get_size(&sz, pins_[i].name, Theme::font12(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
      placeLabel(toSx(x) - area_.x1, toSy(y) - area_.y1, (int16_t)sz.x, -(i + 1), true);
    }
    for (int tier = 0; tier <= 3; ++tier)
      for (int i = 0; i < cityN_; ++i) {
        if (oslogic::mapCity(i).tier != tier || !cityVisible(i) || !cityLabelled(i)) continue;
        placeLabel(toSx(cityX_[i]) - area_.x1, toSy(cityY_[i]) - area_.y1, cityW_[i], (int16_t)i, false);
      }
  }

  void placeLabel(double px, double py, int16_t w, int16_t ref, bool force) {
    if (labelN_ >= kLabelMax) return;
    if (px < -20 || px > kMapW + 20 || py < -20 || py > kMapH + 20) return;
    const int16_t h = 14;
    // right, left, above, below the dot; a city label must stay fully on the
    // map and clear of the longitude labels along the bottom edge
    int16_t tries[4][2] = {{(int16_t)(px + 6), (int16_t)(py - 7)},
                           {(int16_t)(px - 6 - w), (int16_t)(py - 7)},
                           {(int16_t)(px - w / 2), (int16_t)(py - 6 - h)},
                           {(int16_t)(px - w / 2), (int16_t)(py + 6)}};
    for (auto &t : tries) {
      Label L{t[0], t[1], w, h, ref};
      if (!force && (L.x < 2 || L.x + L.w > kMapW - 2 || L.y < 2 || L.y + L.h > kMapH - 20)) continue;
      bool clash = false;
      for (int k = 0; k < labelN_ && !clash; ++k) {
        const Label &o = labels_[k];
        clash = !(L.x + L.w + 2 < o.x || o.x + o.w + 2 < L.x || L.y + L.h < o.y || o.y + o.h < L.y);
      }
      if (!clash || force) {
        labels_[labelN_++] = L;
        return;
      }
    }
  }

  // ------------------------------------------------------------ drawing
  // Liang-Barsky clip in double precision, so far-off-screen points at high
  // zoom never overflow lv_coord_t.
  static bool clipSeg(double &x1, double &y1, double &x2, double &y2, const lv_area_t &c) {
    double t0 = 0, t1 = 1, dx = x2 - x1, dy = y2 - y1;
    double p[4] = {-dx, dx, -dy, dy};
    double q[4] = {x1 - (c.x1 - 2), (c.x2 + 2) - x1, y1 - (c.y1 - 2), (c.y2 + 2) - y1};
    for (int i = 0; i < 4; ++i) {
      if (p[i] == 0) {
        if (q[i] < 0) return false;
        continue;
      }
      double r = q[i] / p[i];
      if (p[i] < 0) {
        if (r > t1) return false;
        if (r > t0) t0 = r;
      } else {
        if (r < t0) return false;
        if (r < t1) t1 = r;
      }
    }
    double ax = x1 + t0 * dx, ay = y1 + t0 * dy;
    x2 = x1 + t1 * dx;
    y2 = y1 + t1 * dy;
    x1 = ax;
    y1 = ay;
    return true;
  }

  static void seg(lv_draw_ctx_t *dc, const lv_draw_line_dsc_t *d, double x1, double y1, double x2, double y2,
                  const lv_area_t &clip) {
    if (!clipSeg(x1, y1, x2, y2, clip)) return;
    lv_point_t a{(lv_coord_t)lround(x1), (lv_coord_t)lround(y1)};
    lv_point_t b{(lv_coord_t)lround(x2), (lv_coord_t)lround(y2)};
    if (a.x == b.x && a.y == b.y) return;
    lv_draw_line(dc, d, &a, &b);
  }

  static void dot(lv_draw_ctx_t *dc, double x, double y, int r, lv_color_t fill, lv_color_t ring, int ringW,
                  const lv_area_t &clip) {
    if (x < clip.x1 - r - 2 || x > clip.x2 + r + 2 || y < clip.y1 - r - 2 || y > clip.y2 + r + 2) return;
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = fill;
    rd.bg_opa = LV_OPA_COVER;
    rd.border_color = ring;
    rd.border_width = (lv_coord_t)ringW;
    rd.border_opa = ringW ? LV_OPA_COVER : LV_OPA_TRANSP;
    lv_coord_t cx = (lv_coord_t)lround(x), cy = (lv_coord_t)lround(y);
    lv_area_t a{(lv_coord_t)(cx - r), (lv_coord_t)(cy - r), (lv_coord_t)(cx + r), (lv_coord_t)(cy + r)};
    lv_draw_rect(dc, &rd, &a);
  }

  static void text(lv_draw_ctx_t *dc, lv_coord_t x, lv_coord_t y, const char *s, lv_color_t col, const lv_area_t &clip) {
    lv_point_t sz;
    lv_txt_get_size(&sz, s, Theme::font12(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_area_t a{x, y, (lv_coord_t)(x + sz.x), (lv_coord_t)(y + sz.y)};
    if (a.x2 < clip.x1 || a.x1 > clip.x2 || a.y2 < clip.y1 || a.y1 > clip.y2) return;
    lv_draw_label_dsc_t ld;
    lv_draw_label_dsc_init(&ld);
    ld.font = Theme::font12();
    ld.color = col;
    lv_draw_label(dc, &ld, &a, s, nullptr);
  }

  void onDraw(lv_event_t *e) {
    lv_draw_ctx_t *dc = lv_event_get_draw_ctx(e);
    const lv_area_t clip = *dc->clip_area;
    const Palette &p = Theme::pal();
    updateTransform();

    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);

    // graticule
    ld.color = p.divider;
    ld.width = 1;
    ld.opa = LV_OPA_COVER;
    const int step = kGridStep[z_];
    char buf[48];
    double top = toSy(0), bottom = toSy(1), left = toSx(0), right = toSx(1);
    // Grid lines every step; labels only on every n-th line so neighbouring
    // labels never touch (a "150Â°W" label is ~40 px wide).
    double colPx = toSx(step / 360.0) - toSx(0);
    int lonEvery = colPx >= 44 ? 1 : (int)ceil(44.0 / (colPx > 1 ? colPx : 1));
    double lastLatLabel = 1e9;
    for (int lat = -80 / step * step; lat <= 80; lat += step) {
      double x, y;
      oslogic::mercatorProject(lat, 0, x, y);
      double sy = toSy(y);
      if (sy < area_.y1 - 1 || sy > area_.y2 + 1) continue;
      seg(dc, &ld, left, sy, right, sy, clip);
      if (sy > area_.y2 - 32 || fabs(lastLatLabel - sy) < 18) continue; // keep clear of the bottom labels
      lastLatLabel = sy;
      snprintf(buf, sizeof(buf), "%d%s%s", abs(lat), kDeg, lat > 0 ? "N" : (lat < 0 ? "S" : ""));
      text(dc, (lv_coord_t)(area_.x1 + 4), (lv_coord_t)(sy - 14), buf, p.muted, clip);
    }
    for (int lon = -180; lon <= 180; lon += step) {
      double sx = toSx((lon + 180.0) / 360.0);
      if (sx < area_.x1 - 1 || sx > area_.x2 + 1) continue;
      seg(dc, &ld, sx, top, sx, bottom, clip);
      if (((lon + 180) / step) % lonEvery) continue;
      if (sx + 3 > area_.x2 - 36) continue; // the last label would run off the edge
      snprintf(buf, sizeof(buf), "%d%s%s", abs(lon), kDeg, lon > 0 ? "E" : (lon < 0 ? "W" : ""));
      text(dc, (lv_coord_t)(sx + 3), (lv_coord_t)(area_.y2 - 16), buf, p.muted, clip);
    }

    // coastlines
    ld.color = p.text;
    ld.opa = 190;
    ld.width = z_ >= 3 ? 2 : 1;
    for (int s = 0; s < kShapeCount; ++s) {
      int a = shapeStart_[s], n = shapeLen_[s];
      for (int i = 0; i + 1 < n; ++i)
        seg(dc, &ld, toSx(coastX_[a + i]), toSy(coastY_[a + i]), toSx(coastX_[a + i + 1]), toSy(coastY_[a + i + 1]),
            clip);
      if (kShapes[s].closed && n > 2)
        seg(dc, &ld, toSx(coastX_[a + n - 1]), toSy(coastY_[a + n - 1]), toSx(coastX_[a]), toSy(coastY_[a]), clip);
    }

    // measure path (great circle)
    if (hasMeasure_ || measuring_) {
      lv_draw_line_dsc_t md;
      lv_draw_line_dsc_init(&md);
      md.color = p.warning;
      md.width = 3;
      md.round_end = 1;
      md.round_start = 1;
      if (hasMeasure_)
        for (int i = 0; i + 1 < kPathPts; ++i) {
          if (fabs(pathX_[i + 1] - pathX_[i]) > 0.5f) continue; // dateline crossing
          seg(dc, &md, toSx(pathX_[i]), toSy(pathY_[i]), toSx(pathX_[i + 1]), toSy(pathY_[i + 1]), clip);
        }
      double ax, ay;
      oslogic::mercatorProject(mA_.lat, mA_.lon, ax, ay);
      dot(dc, toSx(ax), toSy(ay), 6, p.warning, p.ink, 2, clip);
      if (hasMeasure_) {
        double bx, by;
        oslogic::mercatorProject(mB_.lat, mB_.lon, bx, by);
        dot(dc, toSx(bx), toSy(by), 6, p.warning, p.ink, 2, clip);
      }
    }

    // cities
    for (int i = 0; i < cityN_; ++i) {
      if (!cityVisible(i)) continue;
      int tier = oslogic::mapCity(i).tier;
      int r = tier == 0 ? 4 : (tier == 1 ? 3 : 2);
      dot(dc, toSx(cityX_[i]), toSy(cityY_[i]), r, tier == 0 ? p.accent : p.text, p.bg, 0, clip);
    }

    // pins
    for (int i = 0; i < pinCount_; ++i) {
      double x, y;
      oslogic::mercatorProject(pins_[i].lat, pins_[i].lon, x, y);
      dot(dc, toSx(x), toSy(y), 6, p.accent, p.text, 2, clip);
    }

    // selection ring
    if (sel_.kind == Kind::City || sel_.kind == Kind::Pin) {
      double x, y;
      oslogic::mercatorProject(sel_.lat, sel_.lon, x, y);
      lv_draw_rect_dsc_t rd;
      lv_draw_rect_dsc_init(&rd);
      rd.radius = LV_RADIUS_CIRCLE;
      rd.bg_opa = LV_OPA_TRANSP;
      rd.border_color = p.accent;
      rd.border_width = 2;
      double sx = toSx(x), sy = toSy(y);
      if (sx > clip.x1 - 14 && sx < clip.x2 + 14 && sy > clip.y1 - 14 && sy < clip.y2 + 14) {
        lv_coord_t cx = (lv_coord_t)lround(sx), cy = (lv_coord_t)lround(sy);
        lv_area_t a{(lv_coord_t)(cx - 11), (lv_coord_t)(cy - 11), (lv_coord_t)(cx + 11), (lv_coord_t)(cy + 11)};
        lv_draw_rect(dc, &rd, &a);
      }
    }

    // labels
    for (int k = 0; k < labelN_; ++k) {
      const Label &L = labels_[k];
      const char *s = L.ref >= 0 ? oslogic::mapCity(L.ref).name : pins_[-(L.ref + 1)].name;
      text(dc, (lv_coord_t)(area_.x1 + L.x), (lv_coord_t)(area_.y1 + L.y), s, L.ref >= 0 ? p.text : p.accent, clip);
    }

    drawScale(dc, clip);
  }

  void drawScale(lv_draw_ctx_t *dc, const lv_area_t &clip) {
    double lat, lon;
    oslogic::mercatorUnproject(cx_, cy_, lat, lon);
    double kmPerPx = 40075.016 * cos(lat * M_PI / 180.0) / W_;
    if (kmPerPx <= 0) return;
    static const double kNice[] = {1, 2, 5};
    double best = 0;
    for (double mag = 0.1; mag <= 100000; mag *= 10)
      for (double n : kNice)
        if (n * mag / kmPerPx <= 90) best = n * mag;
    if (best <= 0) return;
    double len = best / kmPerPx;
    const Palette &p = Theme::pal();
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = p.text;
    ld.width = 2;
    double x0 = area_.x1 + 10, y0 = area_.y1 + 26;
    seg(dc, &ld, x0, y0, x0 + len, y0, clip);
    seg(dc, &ld, x0, y0 - 4, x0, y0 + 1, clip);
    seg(dc, &ld, x0 + len, y0 - 4, x0 + len, y0 + 1, clip);
    char buf[24];
    if (best < 1)
      snprintf(buf, sizeof(buf), "%.0f m", best * 1000);
    else
      snprintf(buf, sizeof(buf), "%.0f km", best);
    text(dc, (lv_coord_t)x0, (lv_coord_t)(y0 - 20), buf, p.text, clip);
  }

  // ------------------------------------------------------------ input
  void onPressed(lv_event_t *) {
    dragged_ = false;
    dragDist_ = 0;
    pendX_ = pendY_ = 0;
  }

  void onPressing(lv_event_t *) {
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_point_t v;
    lv_indev_get_vect(in, &v);
    if (!v.x && !v.y) return;
    pendX_ += v.x;
    pendY_ += v.y;
    dragDist_ += abs(v.x) + abs(v.y);
    if (!dragged_ && dragDist_ <= 10) return;
    dragged_ = true;
    cx_ -= pendX_ / W_;
    cy_ -= pendY_ / W_;
    pendX_ = pendY_ = 0;
    clampView();
    viewChanged();
  }

  void onTap(lv_event_t *) {
    if (dragged_) return;
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_point_t pt;
    lv_indev_get_point(in, &pt);
    uint32_t now = lv_tick_get();
    if (lastTap_ && now - lastTap_ < kDoubleTapMs && abs(pt.x - lastPt_.x) < 30 && abs(pt.y - lastPt_.y) < 30) {
      lastTap_ = 0;
      zoomBy(1, &pt);
      return;
    }
    lastTap_ = now;
    lastPt_ = pt;

    Place hit;
    bool found = hitTest(pt, hit);
    if (measuring_) {
      if (!found) pointPlace(pt, hit);
      finishMeasure(hit);
      return;
    }
    if (found) {
      sel_ = hit;
    } else {
      sel_ = Place();
    }
    scheduleCard();
    lv_obj_invalidate(map_);
  }

  void onLongPress(lv_event_t *) {
    if (dragged_) return;
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_point_t pt;
    lv_indev_get_point(in, &pt);
    lv_indev_wait_release(in);
    if (pinCount_ >= Kit::kMaxMapPins) {
      Toast::warning("Pin limit reached (50)");
      return;
    }
    double nx, ny;
    screenToNorm(pt, nx, ny);
    oslogic::mercatorUnproject(nx, ny, pendLat_, pendLon_);
    char def[32];
    snprintf(def, sizeof(def), "Pin %d", pinCount_ + 1);
    Ui::prompt("Drop a pin", def, "Add", [](void *ud, const char *t) { static_cast<MapsApp *>(ud)->addPin(t); }, this);
  }

  bool hitTest(const lv_point_t &pt, Place &out) {
    updateTransform();
    double best = kHitR * kHitR + 1;
    for (int i = 0; i < pinCount_; ++i) {
      double x, y;
      oslogic::mercatorProject(pins_[i].lat, pins_[i].lon, x, y);
      double dx = toSx(x) - pt.x, dy = toSy(y) - pt.y, d = dx * dx + dy * dy;
      if (d < best) {
        best = d;
        out.kind = Kind::Pin;
        out.idx = i;
        out.lat = pins_[i].lat;
        out.lon = pins_[i].lon;
        strlcpy(out.name, pins_[i].name, sizeof(out.name));
      }
    }
    if (out.kind == Kind::Pin) return true; // pins win over cities underneath
    for (int i = 0; i < cityN_; ++i) {
      if (!cityVisible(i)) continue;
      double dx = toSx(cityX_[i]) - pt.x, dy = toSy(cityY_[i]) - pt.y, d = dx * dx + dy * dy;
      if (d < best) {
        best = d;
        const oslogic::MapCity &c = oslogic::mapCity(i);
        out.kind = Kind::City;
        out.idx = i;
        out.lat = c.lat;
        out.lon = c.lon;
        strlcpy(out.name, c.name, sizeof(out.name));
      }
    }
    return out.kind != Kind::None;
  }

  void pointPlace(const lv_point_t &pt, Place &out) {
    double nx, ny;
    screenToNorm(pt, nx, ny);
    out.kind = Kind::Point;
    out.idx = -1;
    oslogic::mercatorUnproject(nx, ny, out.lat, out.lon);
    fmtShortLatLon(out.lat, out.lon, out.name, sizeof(out.name));
  }

  // ------------------------------------------------------------ pins
  void addPin(const char *name) {
    if (pinCount_ >= Kit::kMaxMapPins) return;
    Kit::MapPin &p = pins_[pinCount_];
    strlcpy(p.name, (name && *name) ? name : "Pin", sizeof(p.name));
    p.lat = (float)pendLat_;
    p.lon = (float)pendLon_;
    ++pinCount_;
    persistPins();
    sel_.kind = Kind::Pin;
    sel_.idx = pinCount_ - 1;
    sel_.lat = p.lat;
    sel_.lon = p.lon;
    strlcpy(sel_.name, p.name, sizeof(sel_.name));
    viewChanged();
    scheduleCard();
  }

  void persistPins() {
    if (!Kit::saveMapPins(pins_, pinCount_)) Toast::error("Could not save pins");
  }

  void pinSelectedCity() {
    if (sel_.kind != Kind::City) return;
    if (pinCount_ >= Kit::kMaxMapPins) {
      Toast::warning("Pin limit reached (50)");
      return;
    }
    pendLat_ = sel_.lat;
    pendLon_ = sel_.lon;
    char name[40];
    strlcpy(name, sel_.name, sizeof(name));
    addPin(name);
    Toast::success("Pinned");
  }

  void renamePin(const char *name) {
    if (sel_.kind != Kind::Pin || sel_.idx < 0 || sel_.idx >= pinCount_ || !name || !*name) return;
    strlcpy(pins_[sel_.idx].name, name, sizeof(pins_[sel_.idx].name));
    strlcpy(sel_.name, pins_[sel_.idx].name, sizeof(sel_.name));
    persistPins();
    viewChanged();
    scheduleCard();
  }

  void deletePin() {
    if (sel_.kind != Kind::Pin || sel_.idx < 0 || sel_.idx >= pinCount_) return;
    for (int i = sel_.idx; i < pinCount_ - 1; ++i) pins_[i] = pins_[i + 1];
    --pinCount_;
    persistPins();
    sel_ = Place();
    viewChanged();
    scheduleCard();
  }

  void pinMenu() {
    static const char *const kItems[] = {"Rename", "Delete"};
    Ui::actionSheet(sel_.name, kItems, 2,
                    [](void *ud, int i) {
                      MapsApp *self = static_cast<MapsApp *>(ud);
                      if (i == 0)
                        Ui::prompt("Rename pin", self->sel_.name, "Save",
                                   [](void *u, const char *t) { static_cast<MapsApp *>(u)->renamePin(t); }, self);
                      else
                        Ui::confirm("Delete pin?", self->sel_.name, "Delete",
                                    [](void *u) { static_cast<MapsApp *>(u)->deletePin(); }, self, true);
                    },
                    this);
  }

  void openPinList() {
    lv_obj_t *col = Ui::sheet("Pins", 380);
    if (!pinCount_) {
      Ui::emptyState(col, IconId::Pin, "Long-press the map to drop a pin");
      return;
    }
    for (int i = 0; i < pinCount_; ++i) {
      char sub[48];
      fmtLatLon(pins_[i].lat, pins_[i].lon, sub, sizeof(sub));
      Ui::RowOpts o;
      o.symbol = LV_SYMBOL_GPS;
      o.subtitle = sub;
      o.chevron = true;
      o.accentIcon = true;
      rowCtx_[i] = {this, i};
      Ui::listRow(col, pins_[i].name, o,
                  [](void *ud) {
                    RowCtx *c = static_cast<RowCtx *>(ud);
                    Ui::closeModal();
                    c->self->showPin(c->idx);
                  },
                  &rowCtx_[i]);
    }
  }

  void showPin(int i) {
    if (i < 0 || i >= pinCount_) return;
    sel_.kind = Kind::Pin;
    sel_.idx = i;
    sel_.lat = pins_[i].lat;
    sel_.lon = pins_[i].lon;
    strlcpy(sel_.name, pins_[i].name, sizeof(sel_.name));
    centerOn(sel_.lat, sel_.lon, 4);
    scheduleCard();
  }

  void setWeatherHere() {
    if (sel_.kind == Kind::None) return;
    Settings::setStr("weather", "city", sel_.name);
    Settings::setFloat("weather", "lat", (float)sel_.lat);
    Settings::setFloat("weather", "lon", (float)sel_.lon);
    NetService::cacheRemove("weather"); // the old forecast belongs to another place
    Toast::success("Weather location set");
  }

  // ------------------------------------------------------------ measure
  void startMeasure() {
    if (sel_.kind == Kind::None) return;
    mA_ = sel_;
    measuring_ = true;
    hasMeasure_ = false;
    sel_ = Place();
    scheduleCard();
    lv_obj_invalidate(map_);
  }

  void finishMeasure(const Place &b) {
    mB_ = b;
    measuring_ = false;
    hasMeasure_ = true;
    buildPath();
    scheduleCard();
    lv_obj_invalidate(map_);
  }

  void swapMeasure() {
    Place t = mA_;
    mA_ = mB_;
    mB_ = t;
    buildPath();
    scheduleCard();
    lv_obj_invalidate(map_);
  }

  void clearAll() {
    measuring_ = hasMeasure_ = false;
    sel_ = Place();
    scheduleCard();
    lv_obj_invalidate(map_);
  }

  // Sample the great circle A -> B (spherical linear interpolation).
  void buildPath() {
    const double k = M_PI / 180.0;
    double la1 = mA_.lat * k, lo1 = mA_.lon * k, la2 = mB_.lat * k, lo2 = mB_.lon * k;
    double ax = cos(la1) * cos(lo1), ay = cos(la1) * sin(lo1), az = sin(la1);
    double bx = cos(la2) * cos(lo2), by = cos(la2) * sin(lo2), bz = sin(la2);
    double dotp = ax * bx + ay * by + az * bz;
    dotp = dotp > 1 ? 1 : (dotp < -1 ? -1 : dotp);
    double om = acos(dotp), so = sin(om);
    for (int i = 0; i < kPathPts; ++i) {
      double t = (double)i / (kPathPts - 1), x, y, z;
      if (so < 1e-9) {
        x = ax + (bx - ax) * t;
        y = ay + (by - ay) * t;
        z = az + (bz - az) * t;
      } else {
        double f1 = sin((1 - t) * om) / so, f2 = sin(t * om) / so;
        x = f1 * ax + f2 * bx;
        y = f1 * ay + f2 * by;
        z = f1 * az + f2 * bz;
      }
      double lat = atan2(z, sqrt(x * x + y * y)) / k, lon = atan2(y, x) / k, mx, my;
      oslogic::mercatorProject(lat, lon, mx, my);
      pathX_[i] = (float)mx;
      pathY_[i] = (float)my;
    }
  }

  // ------------------------------------------------------------ card
  void scheduleCard() {
    lv_async_call_cancel(asyncCard, this);
    lv_async_call(asyncCard, this);
  }
  static void asyncCard(void *ud) { static_cast<MapsApp *>(ud)->buildCard(); }

  void cardButton(const char *text, bool accent, Ui::Cb cb) {
    lv_obj_t *b = Ui::button(cardBtns_, text, accent, cb, this);
    lv_obj_set_flex_grow(b, 1);
  }

  void buildCard() {
    lv_obj_clean(cardBtns_);
    char sub[160];
    if (measuring_) {
      lv_label_set_text_fmt(cardTitle_, "Measure from %s", mA_.name);
      lv_label_set_text(cardSub_, "Tap a city, a pin or any point on the map.");
      cardButton("Cancel", false, [](void *ud) { static_cast<MapsApp *>(ud)->clearAll(); });
    } else if (hasMeasure_) {
      lv_label_set_text_fmt(cardTitle_, "%s to %s", mA_.name, mB_.name);
      double km = oslogic::haversineKm(mA_.lat, mA_.lon, mB_.lat, mB_.lon);
      double brg = oslogic::initialBearingDeg(mA_.lat, mA_.lon, mB_.lat, mB_.lon);
      char dist[48];
      fmtDistance(km, dist, sizeof(dist));
      snprintf(sub, sizeof(sub), "%s\nInitial bearing %.0f%s (%s), great-circle route", dist, brg, kDeg,
               oslogic::compassPoint16(brg));
      lv_label_set_text(cardSub_, sub);
      cardButton("Swap", false, [](void *ud) { static_cast<MapsApp *>(ud)->swapMeasure(); });
      cardButton("Clear", true, [](void *ud) { static_cast<MapsApp *>(ud)->clearAll(); });
    } else if (sel_.kind == Kind::City || sel_.kind == Kind::Pin) {
      char ll[48];
      fmtLatLon(sel_.lat, sel_.lon, ll, sizeof(ll));
      lv_label_set_text(cardTitle_, sel_.name);
      if (sel_.kind == Kind::City)
        snprintf(sub, sizeof(sub), "%s  \xE2\x80\xA2  %s", oslogic::mapCity(sel_.idx).country, ll);
      else
        snprintf(sub, sizeof(sub), "Pin  \xE2\x80\xA2  %s", ll);
      lv_label_set_text(cardSub_, sub);
      cardButton("Measure", false, [](void *ud) { static_cast<MapsApp *>(ud)->startMeasure(); });
      cardButton("Weather", false, [](void *ud) { static_cast<MapsApp *>(ud)->setWeatherHere(); });
      if (sel_.kind == Kind::City)
        cardButton("Pin it", true, [](void *ud) { static_cast<MapsApp *>(ud)->pinSelectedCity(); });
      else
        cardButton("Edit", true, [](void *ud) { static_cast<MapsApp *>(ud)->pinMenu(); });
    } else {
      lv_obj_add_flag(card_, LV_OBJ_FLAG_HIDDEN);
      return;
    }
    lv_obj_clear_flag(card_, LV_OBJ_FLAG_HIDDEN);
  }

  struct RowCtx {
    MapsApp *self;
    int idx;
  };

  // view
  int z_ = 0;
  double cx_ = 0.5, cy_ = 0.5;
  double W_ = kBaseWorld, ox_ = 0, oy_ = 0;
  lv_area_t area_{};

  // widgets
  lv_obj_t *map_ = nullptr;
  lv_obj_t *zoomLbl_ = nullptr;
  lv_obj_t *card_ = nullptr;
  lv_obj_t *cardTitle_ = nullptr;
  lv_obj_t *cardSub_ = nullptr;
  lv_obj_t *cardBtns_ = nullptr;

  // static geometry (normalised Mercator)
  float coastX_[kCoastMax], coastY_[kCoastMax];
  int16_t shapeStart_[kShapeCount], shapeLen_[kShapeCount];
  int coastN_ = 0;
  float cityX_[kCityMax], cityY_[kCityMax];
  int16_t cityW_[kCityMax];
  int cityN_ = 0;
  Label labels_[kLabelMax];
  int labelN_ = 0;

  // pins
  Kit::MapPin pins_[Kit::kMaxMapPins];
  int pinCount_ = 0;
  RowCtx rowCtx_[Kit::kMaxMapPins];
  double pendLat_ = 0, pendLon_ = 0;

  // interaction
  bool dragged_ = false;
  int dragDist_ = 0;
  int pendX_ = 0, pendY_ = 0;
  uint32_t lastTap_ = 0;
  lv_point_t lastPt_{0, 0};
  Place sel_;

  // measuring
  bool measuring_ = false, hasMeasure_ = false;
  Place mA_, mB_;
  float pathX_[kPathPts], pathY_[kPathPts];
};
} // namespace

AppBase *createMapsApp() { return new (std::nothrow) MapsApp(); }
