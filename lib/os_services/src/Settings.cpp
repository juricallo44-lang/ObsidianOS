#include "Settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mbedtls/sha256.h>
#include <nvs_flash.h>
#include <string.h>

#include "board_pins.h"

namespace {
// Preferences::begin() logs an error for every read-only open of a namespace
// that has never been written. Polled getters (saved Wi-Fi count) would print
// it several times a second, so check quietly with the IDF API first.
bool nsExists(const char *ns) {
  nvs_handle_t h;
  if (nvs_open(ns, NVS_READONLY, &h) != ESP_OK) return false;
  nvs_close(h);
  return true;
}
} // namespace

namespace {
SysSettings s_cache;
SemaphoreHandle_t s_mutex = nullptr;

struct Lock {
  Lock() { SettingsDetail::lock(); }
  ~Lock() { SettingsDetail::unlock(); }
};

void hashPin(const uint8_t *salt, const char *pin, uint8_t *out) {
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts(&ctx, 0);
  mbedtls_sha256_update(&ctx, salt, 16);
  mbedtls_sha256_update(&ctx, reinterpret_cast<const unsigned char *>(pin), strlen(pin));
  mbedtls_sha256_finish(&ctx, out);
  mbedtls_sha256_free(&ctx);
}
} // namespace

namespace SettingsDetail {
SysSettings &cache() { return s_cache; }
void lock() {
  if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
}
void unlock() {
  if (s_mutex) xSemaphoreGiveRecursive(s_mutex);
}
} // namespace SettingsDetail

namespace Settings {

void begin() {
  if (!s_mutex) s_mutex = xSemaphoreCreateRecursiveMutex();
  Lock l;
  Preferences p;
  SysSettings &c = s_cache;
  c.inv = LCD_INVERT != 0;
  c.bgr = LCD_BGR != 0;
  c.lcdVar = LCD_INIT_VARIANT;
  c.tmap = TOUCH_MAP_DEFAULT;
  c.tswap = TOUCH_SWAP_XY != 0;
  c.tinvx = TOUCH_INVERT_X != 0;
  c.tinvy = TOUCH_INVERT_Y != 0;
  if (!nsExists("sys") || !p.begin("sys", true)) return; // namespace not created yet: defaults
  c.theme = p.getUChar("theme", c.theme);
  c.bright = p.getUChar("bright", c.bright);
  c.autolock = p.getUShort("autolock", c.autolock);
  p.getString("tz", c.tz, sizeof(c.tz));
  if (!c.tz[0]) strcpy(c.tz, "CET-1CEST,M3.5.0,M10.5.0/3");
  p.getString("tzname", c.tzName, sizeof(c.tzName));
  if (!c.tzName[0]) strcpy(c.tzName, "Europe/Tirane");
  c.h24 = p.getBool("h24", c.h24);
  c.vol = p.getUChar("vol", c.vol);
  c.alarmvol = p.getUChar("alarmvol", c.alarmvol);
  c.clicks = p.getBool("clicks", c.clicks);
  c.ledOn = p.getBool("led_on", c.ledOn);
  c.ledBr = p.getUChar("led_br", c.ledBr);
  c.tempUnit = p.getUChar("tempunit", c.tempUnit);
  p.getString("ntp", c.ntp, sizeof(c.ntp));
  if (!c.ntp[0]) strcpy(c.ntp, "pool.ntp.org");
  p.getString("nick", c.nick, sizeof(c.nick));
  if (!c.nick[0]) strcpy(c.nick, "Pocketlume");
  c.pinOn = p.getBool("pin_on", false);
  p.getBytes("pin_salt", c.pinSalt, sizeof(c.pinSalt));
  p.getBytes("pin_hash", c.pinHash, sizeof(c.pinHash));
  c.onboarded = p.getBool("onboarded", false);
  c.dnd = p.getBool("dnd", false);
  c.wifiOn = p.getBool("wifi_on", true);
  c.waterRemind = p.getBool("water_rem", false);
  c.lcdVar = p.getUChar("lcdvar", c.lcdVar);
  c.inv = p.getBool("inv", c.inv);
  c.bgr = p.getBool("bgr", c.bgr);
  c.swap = p.getBool("swap", c.swap);
  c.tmap = p.getUChar("tmap", c.tmap);
  c.tswap = p.getBool("tswap", c.tswap);
  c.tinvx = p.getBool("tinvx", c.tinvx);
  c.tinvy = p.getBool("tinvy", c.tinvy);
  c.ledOrder = p.getUChar("ledorder", c.ledOrder);
  c.currency = p.getUChar("currency", c.currency);
  p.end();
}

SysSettings get() {
  Lock l;
  return s_cache;
}

void saveSys(const SysSettings &c) {
  Lock l;
  Preferences p;
  if (!p.begin("sys", false)) return;
  p.putUChar("theme", c.theme);
  p.putUChar("bright", c.bright);
  p.putUShort("autolock", c.autolock);
  p.putString("tz", c.tz);
  p.putString("tzname", c.tzName);
  p.putBool("h24", c.h24);
  p.putUChar("vol", c.vol);
  p.putUChar("alarmvol", c.alarmvol);
  p.putBool("clicks", c.clicks);
  p.putBool("led_on", c.ledOn);
  p.putUChar("led_br", c.ledBr);
  p.putUChar("tempunit", c.tempUnit);
  p.putString("ntp", c.ntp);
  p.putString("nick", c.nick);
  p.putBool("pin_on", c.pinOn);
  p.putBytes("pin_salt", c.pinSalt, sizeof(c.pinSalt));
  p.putBytes("pin_hash", c.pinHash, sizeof(c.pinHash));
  p.putBool("onboarded", c.onboarded);
  p.putBool("dnd", c.dnd);
  p.putBool("wifi_on", c.wifiOn);
  p.putBool("water_rem", c.waterRemind);
  p.putUChar("lcdvar", c.lcdVar);
  p.putBool("inv", c.inv);
  p.putBool("bgr", c.bgr);
  p.putBool("swap", c.swap);
  p.putUChar("tmap", c.tmap);
  p.putBool("tswap", c.tswap);
  p.putBool("tinvx", c.tinvx);
  p.putBool("tinvy", c.tinvy);
  p.putUChar("ledorder", c.ledOrder);
  p.putUChar("currency", c.currency);
  p.end();
}

int32_t getInt(const char *ns, const char *key, int32_t def) {
  Lock l;
  Preferences p;
  if (!nsExists(ns) || !p.begin(ns, true)) return def;
  int32_t v = p.isKey(key) ? p.getInt(key, def) : def;
  p.end();
  return v;
}

void setInt(const char *ns, const char *key, int32_t v) {
  Lock l;
  Preferences p;
  if (!p.begin(ns, false)) return;
  p.putInt(key, v);
  p.end();
}

bool getStr(const char *ns, const char *key, char *out, size_t cap, const char *def) {
  Lock l;
  Preferences p;
  bool found = false;
  if (nsExists(ns) && p.begin(ns, true)) {
    if (p.isKey(key)) {
      p.getString(key, out, cap);
      found = true;
    }
    p.end();
  }
  if (!found) {
    strncpy(out, def ? def : "", cap - 1);
    out[cap - 1] = 0;
  }
  return found;
}

void setStr(const char *ns, const char *key, const char *v) {
  Lock l;
  Preferences p;
  if (!p.begin(ns, false)) return;
  p.putString(key, v);
  p.end();
}

size_t getBlob(const char *ns, const char *key, void *out, size_t cap) {
  Lock l;
  Preferences p;
  if (!nsExists(ns) || !p.begin(ns, true)) return 0;
  size_t n = p.isKey(key) ? p.getBytes(key, out, cap) : 0;
  p.end();
  return n;
}

void setBlob(const char *ns, const char *key, const void *data, size_t len) {
  Lock l;
  Preferences p;
  if (!p.begin(ns, false)) return;
  p.putBytes(key, data, len);
  p.end();
}

float getFloat(const char *ns, const char *key, float def) {
  Lock l;
  Preferences p;
  if (!nsExists(ns) || !p.begin(ns, true)) return def;
  float v = p.isKey(key) ? p.getFloat(key, def) : def;
  p.end();
  return v;
}

void setFloat(const char *ns, const char *key, float v) {
  Lock l;
  Preferences p;
  if (!p.begin(ns, false)) return;
  p.putFloat(key, v);
  p.end();
}

void remove(const char *ns, const char *key) {
  Lock l;
  Preferences p;
  if (!p.begin(ns, false)) return;
  p.remove(key);
  p.end();
}

void eraseAll() {
  Lock l;
  nvs_flash_erase();
  nvs_flash_init();
}

void setPin(const char *pin4) {
  update([&](SysSettings &c) {
    esp_fill_random(c.pinSalt, sizeof(c.pinSalt));
    hashPin(c.pinSalt, pin4, c.pinHash);
    c.pinOn = true;
  });
}

void clearPin() {
  update([](SysSettings &c) {
    c.pinOn = false;
    memset(c.pinHash, 0, sizeof(c.pinHash));
  });
}

bool checkPin(const char *pin4) {
  SysSettings c = get();
  uint8_t h[32];
  hashPin(c.pinSalt, pin4, h);
  uint8_t diff = 0;
  for (int i = 0; i < 32; ++i) diff |= (uint8_t)(h[i] ^ c.pinHash[i]);
  return diff == 0;
}

} // namespace Settings
