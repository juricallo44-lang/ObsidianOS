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
#include "os_logic/geo.h"
#include "os_logic/misc.h"
#include "os_logic/weather.h"

namespace {
constexpr uint32_t kStaleSec = 30 * 60;
constexpr int kHours = 48;
constexpr int kDays = 16;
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

struct Hour {
  char label[12]; // clock text
  int8_t code;
  bool day;
  float t, pop, mm, wind;
  int16_t wdir;
};

struct Day {
  time_t t;
  int code;
  float tmax, tmin, fmax, fmin, mm, pop, phours, wind, gust, uv;
  int16_t wdir;
  uint32_t daylight; // seconds
  char rise[12], set[12];
};

struct Now {
  bool ok;
  int code;
  bool day;
  float t, feels, hum, wind, gust, pres, cloud, precip, uv, dew;
  int16_t wdir;
  float presTrend; // hPa over the next 3 h
  float vis;       // km, -1 = unknown
};

class WeatherApp : public AppBase {
public:
  AppId id() const override { return AppId::Weather; }
  const char *title() const override { return "Weather"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    Ui::header(root, "Weather", LV_SYMBOL_REFRESH, [](void *ud) { static_cast<WeatherApp *>(ud)->fetch(true); }, this);
    body_ = Ui::body(root);
    tab_ = (int)Settings::getInt("weather", "tab", 0);
    if (tab_ < 0 || tab_ > 2) tab_ = 0;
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
    lv_async_call_cancel(asyncShowTab, this);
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
  struct Ctx {
    WeatherApp *app;
    int idx;
  };

  lv_obj_t *body_ = nullptr;
  lv_obj_t *cityLbl_ = nullptr;
  lv_obj_t *status_ = nullptr;
  lv_obj_t *spinner_ = nullptr;
  lv_obj_t *icon_ = nullptr;
  lv_obj_t *temp_ = nullptr;
  lv_obj_t *cond_ = nullptr;
  lv_obj_t *hiLo_ = nullptr;
  lv_obj_t *headline_ = nullptr;
  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *page_ = nullptr;
  lv_timer_t *refreshTimer_ = nullptr;
  uint32_t reqGeo_ = 0, reqFc_ = 0;
  char city_[40] = "Tirana";
  float lat_ = 41.33f, lon_ = 19.82f;
  GeoHit hits_[kGeoMax];
  int hitCount_ = 0;
  bool geoThenFetch_ = false;
  int tab_ = 0;

  Now now_ = {};
  Hour hours_[kHours] = {};
  int nHours_ = 0;
  Day days_[kDays] = {};
  int nDays_ = 0;
  char unit_ = 'C';
  Ctx dctx_[kDays] = {};

  static void asyncShowTab(void *ud) { static_cast<WeatherApp *>(ud)->showTab(); }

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

    // current conditions: icon | temperature and condition; high / low; headline
    lv_obj_t *hero = Ui::card(body_);
    lv_obj_set_size(hero, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hero, 6, 0);
    lv_obj_t *hr = Ui::plain(hero);
    lv_obj_set_size(hr, lv_pct(100), 76);
    lv_obj_set_flex_flow(hr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hr, 12, 0);
    icon_ = VectorIcons::create(hr, IconId::WxCloudy, 64, Theme::iconAccent());
    lv_obj_t *col = Ui::plain(hr);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    temp_ = Ui::label(col, "--", Theme::huge());
    cond_ = Ui::label(col, "", Theme::text());
    lv_label_set_long_mode(cond_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(cond_, lv_pct(100));
    hiLo_ = Ui::label(hero, "", Theme::muted());
    headline_ = Ui::labelWrap(hero, "", Theme::accentText());
    lv_obj_add_flag(headline_, LV_OBJ_FLAG_HIDDEN);
    status_ = Ui::label(body_, "", Theme::small());

    static const char *const kTabNames[] = {"48 hours", "16 days", "Details"};
    tabs_ = Ui::tabs(body_, kTabNames, 3, tab_,
                     [](void *ud, int i) {
                       auto *self = static_cast<WeatherApp *>(ud);
                       self->tab_ = i;
                       Settings::setInt("weather", "tab", i);
                       lv_async_call(asyncShowTab, self); // not inside the tab bar's own event
                     },
                     this);
    lv_obj_set_width(tabs_, lv_pct(100));
    page_ = Ui::plain(body_);
    lv_obj_set_size(page_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(page_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(page_, 6, 0);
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
      bool ok = render(c);
      free(c);
      if (ok) {
        char ago[32];
        TimeService::formatAgo(ago, sizeof(ago), at);
        lv_label_set_text_fmt(status_, "Updated %s", ago);
        if (TimeService::now() - at <= (time_t)kStaleSec && lat_ != kNoCoord) return;
      }
    }
    if (!now_.ok) showTab();
    fetch(false);
  }

  void fetch(bool userAsked) {
    if (reqFc_ || reqGeo_) return; // one request at a time
    if (lat_ == kNoCoord || lon_ == kNoCoord) {
      geoThenFetch_ = true;
      geocode(city_);
      return;
    }
    char url[1024];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m,"
             "wind_direction_10m,wind_gusts_10m,is_day,pressure_msl,cloud_cover,precipitation,uv_index,dew_point_2m"
             "&hourly=temperature_2m,weather_code,precipitation_probability,precipitation,wind_speed_10m,"
             "wind_direction_10m,pressure_msl,visibility,is_day"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,apparent_temperature_max,"
             "apparent_temperature_min,precipitation_sum,precipitation_probability_max,precipitation_hours,"
             "wind_speed_10m_max,wind_gusts_10m_max,wind_direction_10m_dominant,uv_index_max,sunrise,sunset,"
             "daylight_duration"
             "&forecast_hours=%d&forecast_days=%d&timezone=auto&temperature_unit=%s&wind_speed_unit=kmh",
             (double)lat_, (double)lon_, kHours + 2, kDays, Settings::get().tempUnit ? "fahrenheit" : "celsius");
    reqFc_ = NetService::get(url, ParseKind::Json, 96 * 1024);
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

  static void hhmm(const char *iso, char *out, size_t cap) { // "2026-12-05T07:02" -> clock text
    const char *t = strchr(iso, 'T');
    struct tm tm = {};
    if (t) {
      tm.tm_hour = atoi(t + 1);
      tm.tm_min = atoi(t + 4);
    }
    TimeService::formatClock(out, cap, Settings::get().h24, tm);
  }

  // ------------------------------------------------------------ parsing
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
    unit_ = wantF ? 'F' : 'C';

    JsonObject cur = doc["current"];
    now_.ok = true;
    now_.code = cur["weather_code"] | 0;
    now_.day = (cur["is_day"] | 1) != 0;
    now_.t = conv(cur["temperature_2m"] | 0.0f);
    now_.feels = conv(cur["apparent_temperature"] | 0.0f);
    now_.dew = conv(cur["dew_point_2m"] | 0.0f);
    now_.hum = cur["relative_humidity_2m"] | 0.0f;
    now_.wind = cur["wind_speed_10m"] | 0.0f;
    now_.gust = cur["wind_gusts_10m"] | 0.0f;
    now_.wdir = (int16_t)(cur["wind_direction_10m"] | 0);
    now_.pres = cur["pressure_msl"] | 0.0f;
    now_.cloud = cur["cloud_cover"] | 0.0f;
    now_.precip = cur["precipitation"] | 0.0f;
    now_.uv = cur["uv_index"] | 0.0f;

    // hourly, from the current hour (the API may also start at midnight)
    JsonObject h = doc["hourly"];
    JsonArray ht = h["time"];
    const char *nowIso = cur["time"] | "";
    int start = 0;
    for (int i = 0; i < (int)ht.size(); ++i)
      if (!strncmp(ht[i] | "", nowIso, 13)) {
        start = i;
        break;
      }
    nHours_ = 0;
    for (int i = start; i < (int)ht.size() && nHours_ < kHours; ++i) {
      Hour &o = hours_[nHours_++];
      hhmm(ht[i] | "", o.label, sizeof(o.label));
      o.code = (int8_t)(h["weather_code"][i] | 0);
      o.day = (h["is_day"][i] | 1) != 0;
      o.t = conv(h["temperature_2m"][i] | 0.0f);
      o.pop = h["precipitation_probability"][i] | 0.0f;
      o.mm = h["precipitation"][i] | 0.0f;
      o.wind = h["wind_speed_10m"][i] | 0.0f;
      o.wdir = (int16_t)(h["wind_direction_10m"][i] | 0);
    }
    float p0 = h["pressure_msl"][start] | 0.0f, p3 = h["pressure_msl"][start + 3] | p0;
    now_.presTrend = p3 - p0;
    now_.vis = h["visibility"][start].isNull() ? -1.0f : (h["visibility"][start] | 0.0f) / 1000.0f;

    JsonObject d = doc["daily"];
    JsonArray dt = d["time"];
    nDays_ = 0;
    for (int i = 0; i < (int)dt.size() && nDays_ < kDays; ++i) {
      Day &o = days_[nDays_++];
      Kit::parseIsoDate(dt[i] | "", o.t);
      o.code = d["weather_code"][i] | 0;
      o.tmax = conv(d["temperature_2m_max"][i] | 0.0f);
      o.tmin = conv(d["temperature_2m_min"][i] | 0.0f);
      o.fmax = conv(d["apparent_temperature_max"][i] | 0.0f);
      o.fmin = conv(d["apparent_temperature_min"][i] | 0.0f);
      o.mm = d["precipitation_sum"][i] | 0.0f;
      o.pop = d["precipitation_probability_max"][i] | 0.0f;
      o.phours = d["precipitation_hours"][i] | 0.0f;
      o.wind = d["wind_speed_10m_max"][i] | 0.0f;
      o.gust = d["wind_gusts_10m_max"][i] | 0.0f;
      o.wdir = (int16_t)(d["wind_direction_10m_dominant"][i] | 0);
      o.uv = d["uv_index_max"][i] | 0.0f;
      o.daylight = (uint32_t)(d["daylight_duration"][i] | 0.0f);
      hhmm(d["sunrise"][i] | "", o.rise, sizeof(o.rise));
      hhmm(d["sunset"][i] | "", o.set, sizeof(o.set));
    }
    showNow();
    showTab();
    lv_label_set_text(status_, "Updated just now");
    return true;
  }

  // ------------------------------------------------------------ views
  static int ri(float v) { return (int)lroundf(v); }

  void showNow() {
    oslogic::WeatherGroup g = oslogic::weatherGroup(now_.code);
    VectorIcons::setIcon(icon_, VectorIcons::weather((uint8_t)g, now_.day), 64);
    lv_label_set_text_fmt(temp_, "%d\xC2\xB0%c", ri(now_.t), unit_);
    lv_label_set_text(cond_, oslogic::weatherGroupName(g));
    if (nDays_)
      lv_label_set_text_fmt(hiLo_, "H %d\xC2\xB0  L %d\xC2\xB0  \xE2\x80\xA2  Feels like %d\xC2\xB0", ri(days_[0].tmax),
                            ri(days_[0].tmin), ri(now_.feels));
    else lv_label_set_text_fmt(hiLo_, "Feels like %d\xC2\xB0", ri(now_.feels));
    float pop[kHours];
    int code[kHours];
    for (int i = 0; i < nHours_; ++i) {
      pop[i] = hours_[i].pop;
      code[i] = hours_[i].code;
    }
    oslogic::FcDay fd[kDays];
    for (int i = 0; i < nDays_; ++i) {
      struct tm tm;
      TimeService::localFrom(days_[i].t, tm);
      fd[i] = oslogic::FcDay{tm.tm_wday, days_[i].code, days_[i].tmax, days_[i].pop};
    }
    char hl[160];
    oslogic::weatherHeadline(pop, code, nHours_, fd, nDays_, hl, sizeof(hl));
    lv_label_set_text(headline_, hl);
    if (hl[0]) lv_obj_clear_flag(headline_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(headline_, LV_OBJ_FLAG_HIDDEN);
  }

  void showTab() {
    if (!page_) return;
    lv_obj_clean(page_);
    if (!now_.ok) {
      Ui::emptyState(page_, IconId::Weather, "No forecast yet. Connect to Wi-Fi and tap refresh.");
      return;
    }
    switch (tab_) {
    case 0: buildHourly(); break;
    case 1: buildDaily(); break;
    default: buildDetails(); break;
    }
  }

  lv_obj_t *chart(lv_obj_t *parent, lv_chart_type_t type, int points, lv_coord_t h) {
    lv_obj_t *c = lv_chart_create(parent);
    lv_obj_set_size(c, lv_pct(100), h);
    lv_chart_set_type(c, type);
    lv_chart_set_point_count(c, (uint16_t)points);
    lv_chart_set_div_line_count(c, 3, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_pad_all(c, 2, 0);
    lv_obj_set_style_line_color(c, Theme::pal().divider, 0);
    lv_obj_set_style_size(c, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(c, 3, LV_PART_ITEMS);
    lv_obj_set_style_pad_column(c, 1, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
    return c;
  }

  void axis(lv_obj_t *parent, const char *const *labels, int n) {
    lv_obj_t *r = Ui::plain(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < n; ++i) Ui::label(r, labels[i], Theme::small());
  }

  void buildHourly() {
    int n = nHours_;
    if (n < 2) {
      Ui::label(page_, "No hourly data.", Theme::small());
      return;
    }
    // temperature line + chance of precipitation bars on one time axis
    lv_obj_t *cc = Ui::card(page_);
    lv_obj_set_size(cc, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(cc, 4, 0);
    float lo = 1e9f, hi = -1e9f, popMax = 0, mmSum = 0;
    for (int i = 0; i < n; ++i) {
      lo = fminf(lo, hours_[i].t);
      hi = fmaxf(hi, hours_[i].t);
      popMax = fmaxf(popMax, hours_[i].pop);
      if (i < 24) mmSum += hours_[i].mm;
    }
    lv_obj_t *tl = Ui::label(cc, "", Theme::small());
    lv_label_set_text_fmt(tl, "Temperature  \xE2\x80\xA2  %d\xC2\xB0 to %d\xC2\xB0", ri(lo), ri(hi));
    lv_obj_t *tc = chart(cc, LV_CHART_TYPE_LINE, n, 90);
    lv_chart_series_t *ts = lv_chart_add_series(tc, Theme::pal().accent, LV_CHART_AXIS_PRIMARY_Y);
    for (int i = 0; i < n; ++i) lv_chart_set_value_by_id(tc, ts, (uint16_t)i, (lv_coord_t)lroundf(hours_[i].t * 10));
    lv_chart_set_range(tc, LV_CHART_AXIS_PRIMARY_Y, (lv_coord_t)floorf(lo * 10 - 10), (lv_coord_t)ceilf(hi * 10 + 10));
    lv_obj_t *pl = Ui::label(cc, "", Theme::small());
    char mm[16];
    snprintf(mm, sizeof(mm), "%.1f", (double)mmSum);
    lv_label_set_text_fmt(pl, "Chance of rain  \xE2\x80\xA2  up to %d%%  \xE2\x80\xA2  %s mm in 24 h", ri(popMax), mm);
    lv_obj_t *pc = chart(cc, LV_CHART_TYPE_BAR, n, 46);
    lv_chart_set_div_line_count(pc, 2, 0);
    lv_chart_series_t *ps = lv_chart_add_series(pc, Theme::pal().success, LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_range(pc, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    for (int i = 0; i < n; ++i) lv_chart_set_value_by_id(pc, ps, (uint16_t)i, (lv_coord_t)lroundf(hours_[i].pop));
    const char *ax[5];
    char axBuf[5][12];
    for (int k = 0; k < 5; ++k) {
      int i = (n - 1) * k / 4;
      strlcpy(axBuf[k], k == 0 ? "Now" : hours_[i].label, sizeof(axBuf[k]));
      ax[k] = axBuf[k];
    }
    axis(cc, ax, 5);
    lv_chart_refresh(tc);
    lv_chart_refresh(pc);

    // hour by hour for the first day, then every 3 hours
    Ui::sectionTitle(page_, "Hour by hour");
    Ui::label(page_, "Time  \xE2\x80\xA2  temperature  \xE2\x80\xA2  rain chance  \xE2\x80\xA2  wind km/h", Theme::small());
    lv_obj_t *list = Ui::card(page_);
    lv_obj_set_size(list, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    for (int i = 0; i < n; i += i < 24 ? 1 : 3) {
      const Hour &o = hours_[i];
      lv_obj_t *row = Ui::plain(list);
      lv_obj_set_size(row, lv_pct(100), 26);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(row, 6, 0);
      lv_obj_t *t = Ui::label(row, i == 0 ? "Now" : o.label, Theme::text());
      lv_obj_set_width(t, 70);
      VectorIcons::create(row, VectorIcons::weather((uint8_t)oslogic::weatherGroup(o.code), o.day), 22, Theme::iconText());
      char b[16];
      snprintf(b, sizeof(b), "%d\xC2\xB0", ri(o.t));
      lv_obj_t *tv = Ui::label(row, b, Theme::text());
      lv_obj_set_width(tv, 40);
      lv_obj_set_style_text_align(tv, LV_TEXT_ALIGN_RIGHT, 0);
      snprintf(b, sizeof(b), "%d%%", ri(o.pop));
      lv_obj_t *pv = Ui::label(row, b, o.pop >= 50 ? Theme::accentText() : Theme::muted());
      lv_obj_set_width(pv, 40);
      lv_obj_set_style_text_align(pv, LV_TEXT_ALIGN_RIGHT, 0);
      char w[24];
      snprintf(w, sizeof(w), "%d %s", ri(o.wind), oslogic::compassPoint16(o.wdir));
      lv_obj_t *wv = Ui::label(row, w, Theme::muted());
      lv_obj_set_flex_grow(wv, 1);
      lv_obj_set_style_text_align(wv, LV_TEXT_ALIGN_RIGHT, 0);
    }
  }

  void buildDaily() {
    if (!nDays_) return;
    float wlo = 1e9f, whi = -1e9f;
    for (int d = 0; d < nDays_; ++d) {
      wlo = fminf(wlo, days_[d].tmin);
      whi = fmaxf(whi, days_[d].tmax);
    }
    // highs and lows over the whole range
    lv_obj_t *cc = Ui::card(page_);
    lv_obj_set_size(cc, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(cc, 4, 0);
    lv_obj_t *tl = Ui::label(cc, "", Theme::small());
    lv_label_set_text_fmt(tl, "%d-day highs (accent) and lows", nDays_);
    lv_obj_t *c = chart(cc, LV_CHART_TYPE_LINE, nDays_, 90);
    lv_chart_series_t *sh = lv_chart_add_series(c, Theme::pal().accent, LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_series_t *sl = lv_chart_add_series(c, Theme::pal().muted, LV_CHART_AXIS_PRIMARY_Y);
    for (int d = 0; d < nDays_; ++d) {
      lv_chart_set_value_by_id(c, sh, (uint16_t)d, (lv_coord_t)lroundf(days_[d].tmax * 10));
      lv_chart_set_value_by_id(c, sl, (uint16_t)d, (lv_coord_t)lroundf(days_[d].tmin * 10));
    }
    lv_chart_set_range(c, LV_CHART_AXIS_PRIMARY_Y, (lv_coord_t)floorf(wlo * 10 - 10), (lv_coord_t)ceilf(whi * 10 + 10));
    lv_chart_refresh(c);
    const char *ax[4];
    char axBuf[4][12];
    for (int k = 0; k < 4; ++k) {
      int d = (nDays_ - 1) * k / 3;
      struct tm tm;
      TimeService::localFrom(days_[d].t, tm);
      if (k == 0) strlcpy(axBuf[k], "Today", sizeof(axBuf[k]));
      else snprintf(axBuf[k], sizeof(axBuf[k]), "%s %d", TimeService::weekdayShort(tm.tm_wday), tm.tm_mday);
      ax[k] = axBuf[k];
    }
    axis(cc, ax, 4);

    Ui::labelWrap(page_, "Tap a day for rain, wind, UV and sun times.", Theme::small());
    for (int d = 0; d < nDays_; ++d) {
      const Day &o = days_[d];
      struct tm tm;
      TimeService::localFrom(o.t, tm);
      lv_obj_t *row = Ui::card(page_);
      lv_obj_set_size(row, lv_pct(100), 48);
      lv_obj_set_style_pad_ver(row, 4, 0);
      lv_obj_set_style_pad_hor(row, 8, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(row, 6, 0);
      lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_style(row, Theme::tilePressed(), LV_STATE_PRESSED);
      dctx_[d] = Ctx{this, d};
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *e) {
            auto *cx = static_cast<Ctx *>(lv_event_get_user_data(e));
            cx->app->daySheet(cx->idx);
          },
          LV_EVENT_CLICKED, &dctx_[d]);
      lv_obj_t *col = Ui::plain(row);
      lv_obj_set_size(col, 50, LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
      Ui::label(col, d == 0 ? "Today" : TimeService::weekdayShort(tm.tm_wday), Theme::text());
      char dm[16];
      snprintf(dm, sizeof(dm), "%d/%d", tm.tm_mday, tm.tm_mon + 1);
      Ui::label(col, dm, Theme::small());
      VectorIcons::create(row, VectorIcons::weather((uint8_t)oslogic::weatherGroup(o.code), true), 24, Theme::iconText());
      char b[12];
      snprintf(b, sizeof(b), "%d%%", ri(o.pop));
      lv_obj_t *pv = Ui::label(row, b, o.pop >= 50 ? Theme::accentText() : Theme::small());
      lv_obj_set_width(pv, 34);
      lv_obj_set_style_text_align(pv, LV_TEXT_ALIGN_RIGHT, 0);
      snprintf(b, sizeof(b), "%d\xC2\xB0", ri(o.tmin));
      lv_obj_t *la = Ui::label(row, b, Theme::muted());
      lv_obj_set_width(la, 34);
      lv_obj_set_style_text_align(la, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_t *bar = lv_bar_create(row);
      lv_bar_set_mode(bar, LV_BAR_MODE_RANGE);
      lv_bar_set_range(bar, (int32_t)floorf(wlo), (int32_t)ceilf(whi) + 1);
      lv_bar_set_start_value(bar, ri(o.tmin), LV_ANIM_OFF);
      lv_bar_set_value(bar, ri(o.tmax), LV_ANIM_OFF);
      lv_obj_set_size(bar, 0, 6);
      lv_obj_set_flex_grow(bar, 1);
      lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_style_bg_color(bar, Theme::pal().bg, LV_PART_MAIN);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
      lv_obj_set_style_bg_color(bar, Theme::pal().accent, LV_PART_INDICATOR);
      snprintf(b, sizeof(b), "%d\xC2\xB0", ri(o.tmax));
      lv_obj_t *lb = Ui::label(row, b, Theme::text());
      lv_obj_set_width(lb, 34);
    }
  }

  void daySheet(int d) {
    if (d < 0 || d >= nDays_) return;
    const Day &o = days_[d];
    struct tm tm;
    TimeService::localFrom(o.t, tm);
    char title[40];
    snprintf(title, sizeof(title), "%s %d/%d", d == 0 ? "Today" : TimeService::weekdayName(tm.tm_wday), tm.tm_mday,
             tm.tm_mon + 1);
    lv_obj_t *box = Ui::sheet(title, 420);
    lv_obj_t *r = Ui::row(box, 10);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    oslogic::WeatherGroup g = oslogic::weatherGroup(o.code);
    VectorIcons::create(r, VectorIcons::weather((uint8_t)g, true), 40, Theme::iconAccent());
    lv_obj_t *t = Ui::label(r, "", Theme::title());
    lv_label_set_text_fmt(t, "%s  %d\xC2\xB0 / %d\xC2\xB0", oslogic::weatherGroupName(g), ri(o.tmax), ri(o.tmin));
    char v[64];
    snprintf(v, sizeof(v), "%d\xC2\xB0 / %d\xC2\xB0", ri(o.fmax), ri(o.fmin));
    Kit::kvRow(box, "Feels like", v);
    snprintf(v, sizeof(v), "%d%%", ri(o.pop));
    Kit::kvRow(box, "Chance of rain", v);
    snprintf(v, sizeof(v), "%.1f mm in %d h", (double)o.mm, ri(o.phours));
    Kit::kvRow(box, "Precipitation", v);
    snprintf(v, sizeof(v), "%d km/h %s", ri(o.wind), oslogic::compassPoint16(o.wdir));
    Kit::kvRow(box, "Wind", v);
    snprintf(v, sizeof(v), "%d km/h", ri(o.gust));
    Kit::kvRow(box, "Gusts", v);
    snprintf(v, sizeof(v), "%.1f  %s", (double)o.uv, oslogic::uvLevel(o.uv));
    Kit::kvRow(box, "UV index (max)", v);
    snprintf(v, sizeof(v), "%s / %s", o.rise, o.set);
    Kit::kvRow(box, "Sunrise / sunset", v);
    snprintf(v, sizeof(v), "%luh %02lum", (unsigned long)(o.daylight / 3600), (unsigned long)(o.daylight / 60 % 60));
    Kit::kvRow(box, "Daylight", v);
  }

  void tile(lv_obj_t *grid, const char *title, const char *value, const char *sub) {
    lv_obj_t *c = Ui::card(grid);
    lv_obj_set_size(c, lv_pct(48), 84);
    lv_obj_set_style_pad_all(c, 8, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 2, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    Ui::label(c, title, Theme::small());
    lv_obj_t *v = Ui::label(c, value, Theme::title());
    lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
    lv_obj_set_width(v, lv_pct(100));
    lv_obj_t *s = Ui::label(c, sub, Theme::small());
    lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s, lv_pct(100));
  }

  void buildDetails() {
    lv_obj_t *grid = Ui::plain(page_);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(grid, 8, 0);
    char v[32], s[40];
    snprintf(v, sizeof(v), "%d\xC2\xB0", ri(now_.feels));
    snprintf(s, sizeof(s), "Actual %d\xC2\xB0", ri(now_.t));
    tile(grid, "Feels like", v, s);
    snprintf(v, sizeof(v), "%d%%", ri(now_.hum));
    snprintf(s, sizeof(s), "Dew point %d\xC2\xB0", ri(now_.dew));
    tile(grid, "Humidity", v, s);
    snprintf(v, sizeof(v), "%d km/h", ri(now_.wind));
    snprintf(s, sizeof(s), "%s, gusts %d", oslogic::compassPoint16(now_.wdir), ri(now_.gust));
    tile(grid, "Wind", v, s);
    snprintf(v, sizeof(v), "%d hPa", ri(now_.pres));
    snprintf(s, sizeof(s), "%s", oslogic::pressureTrend(now_.presTrend));
    tile(grid, "Pressure", v, s);
    snprintf(v, sizeof(v), "%d", ri(now_.uv));
    snprintf(s, sizeof(s), "%s, max %d today", oslogic::uvLevel(now_.uv), ri(nDays_ ? days_[0].uv : now_.uv));
    tile(grid, "UV index", v, s);
    snprintf(v, sizeof(v), "%d%%", ri(now_.cloud));
    snprintf(s, sizeof(s), "%s", now_.cloud < 20 ? "Mostly clear" : now_.cloud < 70 ? "Partly cloudy" : "Overcast");
    tile(grid, "Cloud cover", v, s);
    if (now_.vis >= 0) snprintf(v, sizeof(v), "%d km", ri(now_.vis > 99 ? 99 : now_.vis));
    else strlcpy(v, "-", sizeof(v));
    snprintf(s, sizeof(s), "%s", now_.vis < 0 ? "" : now_.vis < 1 ? "Fog" : now_.vis < 5 ? "Hazy" : "Clear");
    tile(grid, "Visibility", v, s);
    snprintf(v, sizeof(v), "%.1f mm", (double)now_.precip);
    snprintf(s, sizeof(s), "%.1f mm today", (double)(nDays_ ? days_[0].mm : 0.0f));
    tile(grid, "Precipitation", v, s);
    if (nDays_) {
      snprintf(v, sizeof(v), "%s", days_[0].rise);
      snprintf(s, sizeof(s), "Sunset %s", days_[0].set);
      tile(grid, "Sunrise", v, s);
      snprintf(v, sizeof(v), "%luh %02lum", (unsigned long)(days_[0].daylight / 3600),
               (unsigned long)(days_[0].daylight / 60 % 60));
      long diff = nDays_ > 1 ? (long)days_[1].daylight - (long)days_[0].daylight : 0;
      snprintf(s, sizeof(s), "%s%ld min tomorrow", diff >= 0 ? "+" : "-", (labs(diff) + 30) / 60);
      tile(grid, "Daylight", v, s);
    }
  }
};
} // namespace

AppBase *createWeatherApp() { return new (std::nothrow) WeatherApp(); }
