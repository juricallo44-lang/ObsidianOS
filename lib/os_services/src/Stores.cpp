#include "Stores.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include "MessageStores.h"
#include "Settings.h"
#include "Storage.h"
#include "SystemState.h"
#include "TimeService.h"

// ------------------------------------------------------------------ alarms
namespace {
struct AlarmBlob {
  uint8_t version;
  uint8_t count;
  Alarm items[AlarmStore::kMax];
};
AlarmBlob s_alarms = {1, 0, {}};
time_t s_snooze[AlarmStore::kMax] = {0};
SemaphoreHandle_t s_alarmMutex = nullptr;

struct AL {
  AL() { xSemaphoreTake(s_alarmMutex, portMAX_DELAY); }
  ~AL() { xSemaphoreGive(s_alarmMutex); }
};

void publishAlarms() {
  bool any = false;
  for (int i = 0; i < s_alarms.count; ++i)
    if (s_alarms.items[i].enabled) any = true;
  SystemState::update([any](SystemStateData &d) { d.alarmEnabled = any; });
}

void persistAlarms() { Settings::setBlob("alarms", "list", &s_alarms, sizeof(s_alarms)); }
} // namespace

namespace AlarmStore {
void begin() {
  if (!s_alarmMutex) s_alarmMutex = xSemaphoreCreateMutex();
  AL l;
  AlarmBlob b;
  size_t n = Settings::getBlob("alarms", "list", &b, sizeof(b));
  if (n == sizeof(b) && b.version == 1 && b.count <= kMax) s_alarms = b;
  else {
    s_alarms.version = 1;
    s_alarms.count = 0;
  }
  publishAlarms();
}

int list(Alarm *out) {
  AL l;
  memcpy(out, s_alarms.items, sizeof(Alarm) * s_alarms.count);
  return s_alarms.count;
}

void save(const Alarm *items, int count) {
  {
    AL l;
    if (count > kMax) count = kMax;
    memcpy(s_alarms.items, items, sizeof(Alarm) * (size_t)count);
    s_alarms.count = (uint8_t)count;
    for (int i = 0; i < kMax; ++i) s_snooze[i] = 0;
    persistAlarms();
  }
  publishAlarms();
}

void setEnabled(int idx, bool en) {
  {
    AL l;
    if (idx < 0 || idx >= s_alarms.count) return;
    s_alarms.items[idx].enabled = en;
    if (!en) s_snooze[idx] = 0;
    persistAlarms();
  }
  publishAlarms();
}

void snooze(int idx) {
  AL l;
  if (idx < 0 || idx >= s_alarms.count) return;
  uint8_t m = s_alarms.items[idx].snooze ? s_alarms.items[idx].snooze : 5;
  s_snooze[idx] = time(nullptr) + m * 60;
}

void dismiss(int idx) {
  bool changed = false;
  {
    AL l;
    if (idx < 0 || idx >= s_alarms.count) return;
    s_snooze[idx] = 0;
    if (s_alarms.items[idx].days == 0 && s_alarms.items[idx].enabled) {
      s_alarms.items[idx].enabled = 0;
      persistAlarms();
      changed = true;
    }
  }
  if (changed) publishAlarms();
}

time_t snoozeUntil(int idx) {
  AL l;
  return (idx >= 0 && idx < kMax) ? s_snooze[idx] : 0;
}

bool anyEnabled() {
  AL l;
  for (int i = 0; i < s_alarms.count; ++i)
    if (s_alarms.items[i].enabled) return true;
  return false;
}

const char *toneName(uint8_t tone) {
  static const char *const k[] = {"Classic", "Soft rise", "Beeper", "Bell"};
  return k[tone & 3];
}
} // namespace AlarmStore

// ------------------------------------------------------------------ reminders
namespace {
Reminder *s_rem = nullptr;
int s_remCount = 0;
uint32_t s_remNextId = 1;
SemaphoreHandle_t s_remMutex = nullptr;
struct RL {
  RL() { xSemaphoreTakeRecursive(s_remMutex, portMAX_DELAY); }
  ~RL() { xSemaphoreGiveRecursive(s_remMutex); }
};

void saveReminders() {
  JsonDocument doc(Json::psram());
  JsonArray arr = doc["items"].to<JsonArray>();
  for (int i = 0; i < s_remCount; ++i) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = s_rem[i].id;
    o["title"] = s_rem[i].title;
    o["when"] = (int64_t)s_rem[i].when;
    o["repeat"] = s_rem[i].repeat;
    o["on"] = s_rem[i].enabled;
    o["fired"] = s_rem[i].fired;
  }
  doc["next"] = s_remNextId;
  Storage::saveJson(FS_ROOT "/reminders.json", doc);
}

int cmpRem(const void *a, const void *b) {
  const Reminder *x = static_cast<const Reminder *>(a), *y = static_cast<const Reminder *>(b);
  return x->when < y->when ? -1 : (x->when > y->when ? 1 : 0);
}

time_t advance(time_t when, uint8_t repeat) {
  struct tm t;
  localtime_r(&when, &t);
  switch (repeat) {
  case 1: t.tm_mday += 1; break;
  case 2: t.tm_mday += 7; break;
  case 3: t.tm_mon += 1; break;
  default: return when;
  }
  t.tm_isdst = -1;
  return mktime(&t);
}
} // namespace

namespace ReminderStore {
void begin() {
  if (!s_remMutex) s_remMutex = xSemaphoreCreateRecursiveMutex();
  RL l;
  if (!s_rem) s_rem = static_cast<Reminder *>(heap_caps_calloc(kMax, sizeof(Reminder), MALLOC_CAP_SPIRAM));
  s_remCount = 0;
  JsonDocument doc(Json::psram());
  if (Storage::loadJson(FS_ROOT "/reminders.json", doc)) {
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (s_remCount >= kMax) break;
      Reminder &r = s_rem[s_remCount++];
      r.id = o["id"] | 0u;
      strlcpy(r.title, o["title"] | "", sizeof(r.title));
      r.when = (time_t)(o["when"] | (int64_t)0);
      r.repeat = o["repeat"] | 0;
      r.enabled = o["on"] | true;
      r.fired = o["fired"] | false;
    }
    s_remNextId = doc["next"] | 1u;
  }
  qsort(s_rem, (size_t)s_remCount, sizeof(Reminder), cmpRem);
}

int list(Reminder *out, int max) {
  RL l;
  int n = s_remCount < max ? s_remCount : max;
  memcpy(out, s_rem, sizeof(Reminder) * (size_t)n);
  return n;
}

uint32_t add(const char *title, time_t when, uint8_t repeat) {
  RL l;
  if (s_remCount >= kMax) return 0;
  Reminder &r = s_rem[s_remCount++];
  memset(&r, 0, sizeof(r));
  r.id = s_remNextId++;
  strlcpy(r.title, title, sizeof(r.title));
  r.when = when;
  r.repeat = repeat;
  r.enabled = true;
  r.fired = false;
  qsort(s_rem, (size_t)s_remCount, sizeof(Reminder), cmpRem);
  saveReminders();
  return r.id ? s_remNextId - 1 : 0;
}

bool update(const Reminder &r) {
  RL l;
  for (int i = 0; i < s_remCount; ++i) {
    if (s_rem[i].id == r.id) {
      s_rem[i] = r;
      qsort(s_rem, (size_t)s_remCount, sizeof(Reminder), cmpRem);
      saveReminders();
      return true;
    }
  }
  return false;
}

bool remove(uint32_t id) {
  RL l;
  for (int i = 0; i < s_remCount; ++i) {
    if (s_rem[i].id == id) {
      memmove(&s_rem[i], &s_rem[i + 1], sizeof(Reminder) * (size_t)(s_remCount - i - 1));
      --s_remCount;
      saveReminders();
      return true;
    }
  }
  return false;
}

int collectDue(time_t now, Reminder *out, int max) {
  RL l;
  int n = 0;
  bool changed = false;
  for (int i = 0; i < s_remCount; ++i) {
    Reminder &r = s_rem[i];
    if (!r.enabled || r.fired || r.when > now) continue;
    if (n < max) out[n++] = r;
    if (r.repeat) {
      while (r.when <= now) r.when = advance(r.when, r.repeat);
    } else {
      r.fired = true;
    }
    changed = true;
  }
  if (changed) {
    qsort(s_rem, (size_t)s_remCount, sizeof(Reminder), cmpRem);
    saveReminders();
  }
  return n;
}
} // namespace ReminderStore

// ------------------------------------------------------------------ water
namespace {
constexpr int kWaterDays = 14;
constexpr int kWaterEntries = 48;
struct WaterData {
  uint32_t goal = 2000;
  int64_t day = 0;
  int count = 0;
  time_t times[kWaterEntries];
  uint32_t amounts[kWaterEntries];
  int histCount = 0;
  WaterLog::Day hist[kWaterDays];
} s_water;

void saveWater() {
  JsonDocument doc(Json::psram());
  doc["goal"] = s_water.goal;
  doc["day"] = s_water.day;
  JsonArray e = doc["log"].to<JsonArray>();
  for (int i = 0; i < s_water.count; ++i) {
    JsonArray p = e.add<JsonArray>();
    p.add((int64_t)s_water.times[i]);
    p.add(s_water.amounts[i]);
  }
  JsonArray h = doc["hist"].to<JsonArray>();
  for (int i = 0; i < s_water.histCount; ++i) {
    JsonArray p = h.add<JsonArray>();
    p.add(s_water.hist[i].day);
    p.add(s_water.hist[i].ml);
  }
  Storage::saveJson(FS_ROOT "/water.json", doc);
}
} // namespace

namespace WaterLog {
void begin() {
  JsonDocument doc(Json::psram());
  if (Storage::loadJson(FS_ROOT "/water.json", doc)) {
    s_water.goal = doc["goal"] | 2000u;
    s_water.day = doc["day"] | (int64_t)0;
    s_water.count = 0;
    for (JsonArray p : doc["log"].as<JsonArray>()) {
      if (s_water.count >= kWaterEntries) break;
      s_water.times[s_water.count] = (time_t)(p[0] | (int64_t)0);
      s_water.amounts[s_water.count++] = p[1] | 0u;
    }
    s_water.histCount = 0;
    for (JsonArray p : doc["hist"].as<JsonArray>()) {
      if (s_water.histCount >= kWaterDays) break;
      s_water.hist[s_water.histCount].day = p[0] | (int64_t)0;
      s_water.hist[s_water.histCount++].ml = p[1] | 0u;
    }
  }
  rollover();
}

uint32_t goal() { return s_water.goal; }
void setGoal(uint32_t ml) {
  s_water.goal = ml;
  saveWater();
}

uint32_t today() {
  uint32_t t = 0;
  for (int i = 0; i < s_water.count; ++i) t += s_water.amounts[i];
  return t;
}

void add(uint32_t ml, time_t when) {
  rollover();
  if (s_water.count >= kWaterEntries) {
    memmove(s_water.times, s_water.times + 1, sizeof(time_t) * (kWaterEntries - 1));
    memmove(s_water.amounts, s_water.amounts + 1, sizeof(uint32_t) * (kWaterEntries - 1));
    --s_water.count;
  }
  s_water.times[s_water.count] = when;
  s_water.amounts[s_water.count++] = ml;
  saveWater();
}

bool undoLast() {
  if (!s_water.count) return false;
  --s_water.count;
  saveWater();
  return true;
}

int entries(time_t *times, uint32_t *amounts, int max) {
  int n = s_water.count < max ? s_water.count : max;
  for (int i = 0; i < n; ++i) {
    times[i] = s_water.times[s_water.count - n + i];
    amounts[i] = s_water.amounts[s_water.count - n + i];
  }
  return n;
}

int history(Day *out, int max) {
  int n = 0;
  int start = s_water.histCount - (max - 1);
  if (start < 0) start = 0;
  for (int i = start; i < s_water.histCount && n < max - 1; ++i) out[n++] = s_water.hist[i];
  if (n < max) {
    out[n].day = s_water.day;
    out[n].ml = today();
    ++n;
  }
  return n;
}

void rollover() {
  if (!TimeService::valid()) return;
  int64_t d = TimeService::daysSinceEpochLocal(TimeService::now());
  if (s_water.day == 0) {
    s_water.day = d;
    return;
  }
  if (d == s_water.day) return;
  // archive the finished day
  if (s_water.histCount >= kWaterDays) {
    memmove(s_water.hist, s_water.hist + 1, sizeof(Day) * (kWaterDays - 1));
    --s_water.histCount;
  }
  s_water.hist[s_water.histCount].day = s_water.day;
  s_water.hist[s_water.histCount++].ml = today();
  s_water.day = d;
  s_water.count = 0;
  saveWater();
}
} // namespace WaterLog

// ------------------------------------------------------------------ call log

namespace {
constexpr const char *kCallLogPath = FS_ROOT "/calllog.json";

void entryToJson(const CallEntry &e, JsonObject o) {
  o["n"] = e.number;
  o["nm"] = e.name;
  char hex[13];
  macToHex(e.mac, hex);
  o["m"] = hex;
  if (e.sip[0]) o["sip"] = e.sip;
  o["ty"] = (uint8_t)e.type;
  o["s"] = e.simulated;
  o["ts"] = (int64_t)e.ts;
  o["d"] = e.durationSec;
}

void entryFromJson(JsonObject o, CallEntry &e) {
  e = CallEntry{};
  strlcpy(e.number, o["n"] | "", sizeof(e.number));
  strlcpy(e.name, o["nm"] | "", sizeof(e.name));
  const char *hex = o["m"] | "";
  if (!parseMacStr(hex, e.mac)) memset(e.mac, 0, sizeof(e.mac));
  strlcpy(e.sip, o["sip"] | "", sizeof(e.sip));
  uint8_t ty = o["ty"] | 0;
  e.type = ty > 2 ? CallType::Incoming : (CallType)ty;
  e.simulated = o["s"] | false;
  e.ts = (time_t)(o["ts"] | (int64_t)0);
  e.durationSec = o["d"] | 0u;
}
} // namespace

namespace CallLog {
void add(const CallEntry &e) {
  JsonDocument old(Json::psram());
  Storage::loadJson(kCallLogPath, old);
  JsonDocument doc(Json::psram());
  JsonArray arr = doc["items"].to<JsonArray>();
  entryToJson(e, arr.add<JsonObject>());
  int n = 1;
  for (JsonObject o : old["items"].as<JsonArray>()) {
    if (n++ >= kMax) break;
    arr.add(o);
  }
  Storage::saveJson(kCallLogPath, doc);
}

int list(CallEntry *out, int max) {
  JsonDocument doc(Json::psram());
  Storage::loadJson(kCallLogPath, doc);
  int n = 0;
  for (JsonObject o : doc["items"].as<JsonArray>()) {
    if (n >= max) break;
    entryFromJson(o, out[n++]);
  }
  return n;
}

bool removeAt(int idx) {
  JsonDocument doc(Json::psram());
  if (!Storage::loadJson(kCallLogPath, doc)) return false;
  JsonArray arr = doc["items"].as<JsonArray>();
  if (idx < 0 || idx >= (int)arr.size()) return false;
  arr.remove((size_t)idx);
  return Storage::saveJson(kCallLogPath, doc);
}

bool clear() {
  JsonDocument doc(Json::psram());
  doc["items"].to<JsonArray>();
  return Storage::saveJson(kCallLogPath, doc);
}
} // namespace CallLog
