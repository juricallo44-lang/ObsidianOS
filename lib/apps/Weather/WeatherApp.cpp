#include "WeatherApp.h"

#include <math.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "NetService.h"
#include "Settings.h"
#include "Storage.h"
#include "TimeService.h"
#include "Toast.h"
#include "os_logic/misc.h"

namespace {
constexpr uint32_t kStaleSec = 30 * 60;
constexpr int kHours = 24;
constexpr int kDays = 7;
constexpr int kGeoMax = 5;
constexpr float kNoCoord = 999.0f;

struct GeoHit {
  char name[40];
  char region[48];
  float lat, lon;
};

// URL-encode a query value (RFC 3986 unreserved characters kept).
void urlEncode(const char *in, char *out, size_t cap) {
  static const char *hex = "0123456789ABCDEF";
  size_t n = 0;
  for (const unsigned char *p = (const unsigned char *)in; *p && n + 4 < cap; ++p) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' ||
        *p == '.' || *p == '~') {
      out[n++] = (char)*p;
    } else {
      out[n++] = '%';
      out[n++] = hex[*p >> 4];
      out[n++] = hex[*p & 15];
    }
  }
  out[n] = 0;
}

class WeatherApp : public AppBase {
public:
  AppId id() const override { return AppId::Weather; }
  const char *title() const override { return "Weather"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    Ui::header(root, "Weather", LV_SYMBOL_REFRESH, [](void *ud) { static_cast<WeatherApp *>(ud)->fetch(true); }, this);
    body_ = Ui::body(root);
    build();
    loadCity();
    showCache();
    refreshTimer_ = lv_timer_create([](lv_timer_t *t) { static_cast<WeatherApp *>(t->user_data)->fetch(false); },
                                    kStaleSec * 1000u, this);
  }

  void onResume() override {
    float oldLat = lat_, oldLon = lon_;
    loadCity(); // Maps can change the location while this app sits in the background
    if (lat_ != oldLat || lon_ != oldLon) {
      fetch(true);
      return;
    }
    time_t at = 0;
    char *c = NetService::cacheRead("weather", &at);
    bool stale = !c || TimeService::now() - at > (time_t)kStaleSec;
    free(c);
    if (stale) fetch(false);
  }

  void onDestroy() override {
    if (refreshTimer_) lv_timer_del(refreshTimer_);
    refreshTimer_ = nullptr;
  }

  void onEvent(const UiEvent &ev) override {
    if (ev.type != EventType::NetResult) return;
    const char *body = static_cast<const char *>(ev.payload);
    if (ev.requestId == reqGeo_) {
      reqGeo_ = 0;
      onGeo(ev.i0, body);
    } else if (ev.requestId == reqFc_) {
      reqFc_ = 0;
      lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
      if (ev.i0 != 200 || !body) {
        char m[64];
        snprintf(m, sizeof(m), "Could not update: %s", ev.i0 < 0 ? NetService::errorText(ev.i0) : "server error");
        lv_label_set_text(status_, m);
        return;
      }
      if (render(body)) NetService::cacheWrite("weather", body, strlen(body));
      else lv_label_set_text(status_, "The forecast could not be read");
    }
  }

private:
  lv_obj_t *body_ = nullptr;
  lv_obj_t *cityLbl_ = nullptr;
  lv_obj_t *status_ = nullptr;
  lv_obj_t *spinner_ = nullptr;
  lv_obj_t *icon_ = nullptr;
  lv_obj_t *temp_ = nullptr;
  lv_obj_t *cond_ = nullptr;
  lv_obj_t *details_ = nullptr;
  lv_obj_t *sun_ = nullptr;
  lv_obj_t *chart_ = nullptr;
  lv_chart_series_t *series_ = nullptr;
  lv_obj_t *chartLbl_ = nullptr;
  lv_obj_t *days_ = nullptr;
  lv_timer_t *refreshTimer_ = nullptr;
  uint32_t reqGeo_ = 0, reqFc_ = 0;
  char city_[40] = "Tirana";
  float lat_ = 41.33f, lon_ = 19.82f;
  GeoHit hits_[kGeoMax];
  int hitCount_ = 0;
  bool geoThenFetch_ = false;

  void build() {
    lv_obj_t *r = Ui::row(body_, 8);
    lv_obj_set_width(r, lv_pct(100));
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    cityLbl_ = Ui::label(r, "", Theme::title());
    lv_label_set_long_mode(cityLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(cityLbl_, 1);
    spinner_ = lv_spinner_create(r, 1000, 60);
    lv_obj_set_size(spinner_, 22, 22);
    lv_obj_set_style_arc_width(spinner_, 3, 0);
    lv_obj_set_style_arc_width(spinner_, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spinner_, Theme::pal().accent, LV_PART_INDICATOR);
    lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
    Ui::iconButton(r, LV_SYMBOL_EDIT, [](void *ud) { static_cast<WeatherApp *>(ud)->search(); }, this, 36);
    static const char *const kUnits[] = {"\xC2\xB0" "C", "\xC2\xB0" "F"};
    lv_obj_t *u = Ui::tabs(r, kUnits, 2, Settings::get().tempUnit ? 1 : 0,
                           [](void *ud, int i) {
                             Settings::update([i](SysSettings &s) { s.tempUnit = (uint8_t)i; });
                             static_cast<WeatherApp *>(ud)->fetch(true);
                           },
                           this);
    lv_obj_set_width(u, 92);

    lv_obj_t *hero = Ui::card(body_);
    lv_obj_set_height(hero, LV_SIZE_CONTENT);
    lv_obj_t *hr = Ui::row(hero, 12);
    lv_obj_set_width(hr, lv_pct(100));
    icon_ = VectorIcons::create(hr, IconId::WxCloudy, 72, Theme::iconAccent());
    lv_obj_t *col = Ui::plain(hr);
    lv_obj_set_size(col, 170, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    temp_ = Ui::label(col, "--", Theme::huge());
    cond_ = Ui::label(col, "", Theme::text());
    details_ = Ui::labelWrap(hero, "", Theme::muted());
    sun_ = Ui::labelWrap(hero, "", Theme::small());
    status_ = Ui::label(body_, "", Theme::small());

    Ui::sectionTitle(body_, "Next 24 hours");
    lv_obj_t *cc = Ui::card(body_);
    lv_obj_set_height(cc, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cc, LV_FLEX_FLOW_COLUMN);
    chart_ = lv_chart_create(cc);
    lv_obj_set_size(chart_, lv_pct(100), 110);
    lv_chart_set_type(chart_, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart_, kHours);
    lv_chart_set_div_line_count(chart_, 4, 0);
    lv_obj_set_style_bg_opa(chart_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chart_, 0, 0);
    lv_obj_set_style_line_color(chart_, Theme::pal().divider, 0);
    lv_obj_set_style_size(chart_, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(chart_, 3, LV_PART_ITEMS);
    series_ = lv_chart_add_series(chart_, Theme::pal().accent, LV_CHART_AXIS_PRIMARY_Y);
    chartLbl_ = Ui::label(cc, "", Theme::small());

    Ui::sectionTitle(body_, "7 days");
    days_ = Ui::plain(body_);
    lv_obj_set_size(days_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(days_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(days_, 4, 0);
    Ui::label(body_, "Data: Open-Meteo.com (CC BY 4.0)", Theme::small());
  }

  void loadCity() {
    Settings::getStr("weather", "city", city_, sizeof(city_), "Tirana");
    lat_ = Settings::getFloat("weather", "lat", kNoCoord);
    lon_ = Settings::getFloat("weather", "lon", kNoCoord);
    lv_label_set_text_fmt(cityLbl_, LV_SYMBOL_GPS " %s", city_);
  }

  void showCache() {
    time_t at = 0;
    char *c = NetService::cacheRead("weather", &at);
    if (c) {
      render(c);
      free(c);
      char ago[32];
      TimeService::formatAgo(ago, sizeof(ago), at);
      lv_label_set_text_fmt(status_, "Updated %s", ago);
      if (TimeService::now() - at <= (time_t)kStaleSec && lat_ != kNoCoord) return;
    }
    fetch(false);
  }

  void fetch(bool userAsked) {
    if (reqFc_ || reqGeo_) return; // one request at a time
    if (lat_ == kNoCoord || lon_ == kNoCoord) {
      geoThenFetch_ = true;
      geocode(city_);
      return;
    }
    char url[512];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m,is_day"
             "&hourly=temperature_2m,weather_code&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,"
             "sunset&timezone=auto&forecast_days=7&temperature_unit=%s&wind_speed_unit=kmh",
             (double)lat_, (double)lon_, Settings::get().tempUnit ? "fahrenheit" : "celsius");
    reqFc_ = NetService::get(url, ParseKind::Json, 48 * 1024);
    AppManager::trackRequest(reqFc_, this);
    lv_obj_clear_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
    if (userAsked) lv_label_set_text(status_, "Updating...");
  }

  void geocode(const char *q) {
    char enc[96], url[200];
    urlEncode(q, enc, sizeof(enc));
    snprintf(url, sizeof(url), "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=%d&format=json", enc, kGeoMax);
    reqGeo_ = NetService::get(url, ParseKind::Json, 16 * 1024);
    AppManager::trackRequest(reqGeo_, this);
    lv_obj_clear_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
  }

  void search() {
    Ui::prompt("Search city", "", "Search",
               [](void *ud, const char *text) {
                 WeatherApp *self = static_cast<WeatherApp *>(ud);
                 char q[40];
                 Kit::firstLine(text, q, sizeof(q));
                 if (!q[0] || self->reqGeo_) return;
                 self->geoThenFetch_ = false;
                 self->geocode(q);
               },
               this);
  }

  void onGeo(int32_t status, const char *body) {
    lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
    hitCount_ = 0;
    if (status == 200 && body) {
      JsonDocument doc(Json::psram());
      if (!deserializeJson(doc, body)) {
        for (JsonObject o : doc["results"].as<JsonArray>()) {
          if (hitCount_ >= kGeoMax) break;
          GeoHit &h = hits_[hitCount_++];
          char raw[64];
          oslogic::sanitizeText(o["name"] | "?", raw, sizeof(raw));
          strlcpy(h.name, raw, sizeof(h.name));
          char region[96];
          snprintf(region, sizeof(region), "%s%s%s", (const char *)(o["admin1"] | ""), o["admin1"].isNull() ? "" : ", ",
                   (const char *)(o["country"] | ""));
          oslogic::sanitizeText(region, h.region, sizeof(h.region));
          h.lat = o["latitude"] | 0.0f;
          h.lon = o["longitude"] | 0.0f;
        }
      }
    }
    if (!hitCount_ && geoThenFetch_ && status != 200) {
      // offline or server trouble: keep the stored city and look it up again
      // on the next refresh instead of replacing it
      geoThenFetch_ = false;
      char m[64];
      snprintf(m, sizeof(m), "Could not update: %s", status < 0 ? NetService::errorText(status) : "server error");
      lv_label_set_text(status_, m);
      return;
    }
    if (!hitCount_) {
      if (geoThenFetch_) { // the stored city is unknown to the geocoder: use the default
        Toast::warning("City not found, showing Tirana");
        choose("Tirana", 41.33f, 19.82f);
      } else {
        Toast::warning(status == 200 ? "No city found with that name" : NetService::errorText(status));
      }
      return;
    }
    if (geoThenFetch_) { // silent: take the best match for the stored name
      choose(hits_[0].name, hits_[0].lat, hits_[0].lon);
      return;
    }
    static const char *items[kGeoMax];
    static char labels[kGeoMax][96];
    for (int i = 0; i < hitCount_; ++i) {
      snprintf(labels[i], sizeof(labels[i]), "%s (%s)", hits_[i].name, hits_[i].region);
      items[i] = labels[i];
    }
    Ui::actionSheet("Choose a place", items, hitCount_,
                    [](void *ud, int i) {
                      WeatherApp *self = static_cast<WeatherApp *>(ud);
                      self->choose(self->hits_[i].name, self->hits_[i].lat, self->hits_[i].lon);
                    },
                    this);
  }

  void choose(const char *name, float lat, float lon) {
    strlcpy(city_, name, sizeof(city_));
    lat_ = lat;
    lon_ = lon;
    Settings::setStr("weather", "city", city_);
    Settings::setFloat("weather", "lat", lat);
    Settings::setFloat("weather", "lon", lon);
    lv_label_set_text_fmt(cityLbl_, LV_SYMBOL_GPS " %s", city_);
    geoThenFetch_ = false;
    fetch(true);
  }

  // ------------------------------------------------------------ rendering
  static void hhmm(const char *iso, char *out, size_t cap) { // "2026-12-05T07:02" -> clock text
    const char *t = strchr(iso, 'T');
    struct tm tm = {};
    if (t) {
      tm.tm_hour = atoi(t + 1);
      tm.tm_min = atoi(t + 4);
    }
    TimeService::formatClock(out, cap, Settings::get().h24, tm);
  }

  bool render(const char *json) {
    JsonDocument filter;
    filter["current"] = true;
    filter["current_units"]["temperature_2m"] = true;
    filter["hourly"] = true;
    filter["daily"] = true;
    JsonDocument doc(Json::psram());
    if (deserializeJson(doc, json, DeserializationOption::Filter(filter)) || doc["current"].isNull()) return false;
    bool wantF = Settings::get().tempUnit != 0;
    const char *unitStr = doc["current_units"]["temperature_2m"] | "";
    bool haveF = strchr(unitStr, 'F') != nullptr;
    auto conv = [&](float v) { return haveF == wantF ? v : (wantF ? v * 9.0f / 5.0f + 32.0f : (v - 32.0f) * 5.0f / 9.0f); };
    char u = wantF ? 'F' : 'C';

    JsonObject cur = doc["current"];
    int code = cur["weather_code"] | 0;
    bool day = (cur["is_day"] | 1) != 0;
    oslogic::WeatherGroup g = oslogic::weatherGroup(code);
    VectorIcons::setIcon(icon_, VectorIcons::weather((uint8_t)g, day), 72);
    lv_label_set_text_fmt(temp_, "%d\xC2\xB0%c", (int)lroundf(conv(cur["temperature_2m"] | 0.0f)), u);
    lv_label_set_text(cond_, oslogic::weatherGroupName(g));
    lv_label_set_text_fmt(details_, "Feels like %d\xC2\xB0 \xE2\x80\xA2 Humidity %d%% \xE2\x80\xA2 Wind %d km/h",
                          (int)lroundf(conv(cur["apparent_temperature"] | 0.0f)), (int)(cur["relative_humidity_2m"] | 0),
                          (int)lroundf(cur["wind_speed_10m"] | 0.0f));
    JsonObject daily = doc["daily"];
    char rise[16] = "-", set[16] = "-";
    hhmm(daily["sunrise"][0] | "", rise, sizeof(rise));
    hhmm(daily["sunset"][0] | "", set, sizeof(set));
    lv_label_set_text_fmt(sun_, "Sunrise %s \xE2\x80\xA2 Sunset %s", rise, set);

    // 24 h from the current hour
    const char *now = cur["time"] | "";
    JsonArray ht = doc["hourly"]["time"];
    JsonArray hv = doc["hourly"]["temperature_2m"];
    int start = 0;
    for (int i = 0; i < (int)ht.size(); ++i)
      if (!strncmp(ht[i] | "", now, 13)) {
        start = i;
        break;
      }
    float lo = 1e9f, hi = -1e9f;
    for (int k = 0; k < kHours; ++k) {
      float v = conv(hv[start + k] | 0.0f);
      if (v < lo) lo = v;
      if (v > hi) hi = v;
      lv_chart_set_value_by_id(chart_, series_, (uint16_t)k, (lv_coord_t)lroundf(v * 10));
    }
    lv_chart_set_range(chart_, LV_CHART_AXIS_PRIMARY_Y, (lv_coord_t)floorf(lo * 10 - 10), (lv_coord_t)ceilf(hi * 10 + 10));
    lv_chart_refresh(chart_);
    char h0[16];
    hhmm(ht[start] | "", h0, sizeof(h0));
    lv_label_set_text_fmt(chartLbl_, "From %s \xE2\x80\xA2 low %d\xC2\xB0 \xE2\x80\xA2 high %d\xC2\xB0", h0,
                          (int)lroundf(lo), (int)lroundf(hi));

    // 7 days with a min/max range bar on a shared scale
    lv_obj_clean(days_);
    JsonArray dt = daily["time"], dmax = daily["temperature_2m_max"], dmin = daily["temperature_2m_min"],
              dcode = daily["weather_code"];
    float wlo = 1e9f, whi = -1e9f;
    for (int d = 0; d < kDays && d < (int)dt.size(); ++d) {
      wlo = fminf(wlo, conv(dmin[d] | 0.0f));
      whi = fmaxf(whi, conv(dmax[d] | 0.0f));
    }
    for (int d = 0; d < kDays && d < (int)dt.size(); ++d) {
      time_t t;
      Kit::parseIsoDate(dt[d] | "", t);
      struct tm tm;
      TimeService::localFrom(t, tm);
      lv_obj_t *row = Ui::row(days_, 8);
      lv_obj_set_width(row, lv_pct(100));
      lv_obj_t *dn = Ui::label(row, d == 0 ? "Today" : TimeService::weekdayShort(tm.tm_wday), Theme::text());
      lv_obj_set_width(dn, 54);
      VectorIcons::create(row, VectorIcons::weather((uint8_t)oslogic::weatherGroup(dcode[d] | 0), true), 24,
                          Theme::iconText());
      float mn = conv(dmin[d] | 0.0f), mx = conv(dmax[d] | 0.0f);
      char a[8], b[8];
      snprintf(a, sizeof(a), "%d\xC2\xB0", (int)lroundf(mn));
      snprintf(b, sizeof(b), "%d\xC2\xB0", (int)lroundf(mx));
      lv_obj_t *la = Ui::label(row, a, Theme::muted());
      lv_obj_set_width(la, 36);
      lv_obj_set_style_text_align(la, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_t *bar = lv_bar_create(row);
      lv_bar_set_mode(bar, LV_BAR_MODE_RANGE);
      lv_bar_set_range(bar, (int32_t)floorf(wlo), (int32_t)ceilf(whi) + 1);
      lv_bar_set_start_value(bar, (int32_t)lroundf(mn), LV_ANIM_OFF);
      lv_bar_set_value(bar, (int32_t)lroundf(mx), LV_ANIM_OFF);
      lv_obj_set_size(bar, 0, 6);
      lv_obj_set_flex_grow(bar, 1);
      lv_obj_set_style_bg_color(bar, Theme::pal().bg, LV_PART_MAIN);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
      lv_obj_set_style_bg_color(bar, Theme::pal().accent, LV_PART_INDICATOR);
      lv_obj_t *lb = Ui::label(row, b, Theme::text());
      lv_obj_set_width(lb, 36);
    }
    lv_label_set_text(status_, "Updated just now");
    return true;
  }
};
} // namespace

AppBase *createWeatherApp() { return new (std::nothrow) WeatherApp(); }
