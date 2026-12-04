#include "Notifications.h"

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "Storage.h"
#include "os_logic/misc.h"

namespace {
Notification *s_items = nullptr;
int s_count = 0;
uint32_t s_nextId = 1;
volatile uint32_t s_version = 1;
constexpr const char *kPath = FS_ROOT "/notifs.json";

void persist() {
  JsonDocument doc(Json::psram());
  doc["next"] = s_nextId;
  JsonArray arr = doc["items"].to<JsonArray>();
  for (int i = 0; i < s_count; ++i) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = s_items[i].id;
    o["app"] = s_items[i].app;
    o["t"] = s_items[i].title;
    o["b"] = s_items[i].body;
    o["ts"] = (int64_t)s_items[i].ts;
    o["arg"] = s_items[i].arg;
  }
  Storage::saveJson(kPath, doc);
  ++s_version;
}
} // namespace

namespace NotificationCenter {

void begin() {
  FsLock l;
  if (!s_items)
    s_items = static_cast<Notification *>(heap_caps_calloc(kMax, sizeof(Notification), MALLOC_CAP_SPIRAM));
  if (!s_items) return;
  s_count = 0;
  JsonDocument doc(Json::psram());
  if (!Storage::loadJson(kPath, doc)) return;
  s_nextId = doc["next"] | 1u;
  for (JsonObjectConst o : doc["items"].as<JsonArrayConst>()) {
    if (s_count >= kMax) break;
    Notification &n = s_items[s_count++];
    memset(&n, 0, sizeof(n));
    n.id = o["id"] | 0u;
    strlcpy(n.app, o["app"] | "", sizeof(n.app));
    strlcpy(n.title, o["t"] | "", sizeof(n.title));
    strlcpy(n.body, o["b"] | "", sizeof(n.body));
    n.ts = (time_t)(o["ts"] | (int64_t)0);
    n.arg = o["arg"] | 0;
  }
  ++s_version;
}

uint32_t post(const char *app, const char *title, const char *body, int32_t arg) {
  FsLock l;
  if (!s_items) return 0;
  if (s_count == kMax) --s_count; // drop the oldest
  memmove(&s_items[1], &s_items[0], sizeof(Notification) * (size_t)s_count);
  Notification &n = s_items[0];
  memset(&n, 0, sizeof(n));
  n.id = s_nextId++;
  strlcpy(n.app, app ? app : "", sizeof(n.app));
  oslogic::sanitizeText(title ? title : "", n.title, sizeof(n.title));
  oslogic::sanitizeText(body ? body : "", n.body, sizeof(n.body));
  n.ts = time(nullptr);
  n.arg = arg;
  ++s_count;
  persist();
  return n.id;
}

int count() {
  FsLock l;
  return s_count;
}

bool get(int idx, Notification &out) {
  FsLock l;
  if (idx < 0 || idx >= s_count) return false;
  out = s_items[idx];
  return true;
}

bool remove(uint32_t id) {
  FsLock l;
  for (int i = 0; i < s_count; ++i) {
    if (s_items[i].id != id) continue;
    memmove(&s_items[i], &s_items[i + 1], sizeof(Notification) * (size_t)(s_count - i - 1));
    --s_count;
    persist();
    return true;
  }
  return false;
}

void clearApp(const char *app) {
  FsLock l;
  int o = 0;
  for (int i = 0; i < s_count; ++i)
    if (strcmp(s_items[i].app, app)) s_items[o++] = s_items[i];
  if (o == s_count) return;
  s_count = o;
  persist();
}

void clearAll() {
  FsLock l;
  if (!s_count) return;
  s_count = 0;
  persist();
}

uint32_t version() { return s_version; }

} // namespace NotificationCenter
