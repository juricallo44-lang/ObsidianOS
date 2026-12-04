// NotificationCenter — persisted notification list (/littlefs/notifs.json,
// newest first, max 40). Thread-safe; the shell polls version() to refresh
// the lock screen and Control Center lists.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <time.h>

struct Notification {
  uint32_t id;
  char app[16];     // AppManager id of the source app (opens it on tap)
  char title[40];
  char body[96];
  time_t ts;
  int32_t arg;      // app-specific (thread index, mail id, reminder id ...)
};

namespace NotificationCenter {
constexpr int kMax = 40;
void begin();
uint32_t post(const char *app, const char *title, const char *body, int32_t arg = 0);
int count();
bool get(int idx, Notification &out);
bool remove(uint32_t id);
void clearApp(const char *app);
void clearAll();
uint32_t version();   // increments on every change
} // namespace NotificationCenter
