// Shared data stores used by several apps and the daemon.
//  - Alarms: NVS blob `alarms/list` (versioned, max 10), mutex-guarded copy
//  - Reminders: /littlefs/reminders.json mirrored in RAM (daemon fires them)
//  - WaterLog: /littlefs/water.json (goal, today's entries, 7-day history)
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <time.h>

struct Alarm {
  uint8_t hour;
  uint8_t minute;
  uint8_t days;   // bit0 = Monday .. bit6 = Sunday; 0 = one-shot
  uint8_t enabled;
  uint8_t tone;   // 0..3
  uint8_t snooze; // minutes 5/10/15
  char label[24];
};

namespace AlarmStore {
constexpr int kMax = 10;
void begin();
int list(Alarm *out);               // returns count
void save(const Alarm *items, int count);
void setEnabled(int idx, bool en);
void snooze(int idx);               // reschedule in RAM (+snooze minutes)
void dismiss(int idx);              // clears snooze; disables one-shot alarms
time_t snoozeUntil(int idx);
bool anyEnabled();
const char *toneName(uint8_t tone);
} // namespace AlarmStore

struct Reminder {
  uint32_t id;
  char title[64];
  time_t when;
  uint8_t repeat; // 0 none, 1 daily, 2 weekly, 3 monthly
  bool enabled;
  bool fired;     // past one-shot reminders stay listed as fired
};

namespace ReminderStore {
constexpr int kMax = 64;
void begin();                        // load from LittleFS
int list(Reminder *out, int max);    // sorted by time
uint32_t add(const char *title, time_t when, uint8_t repeat);
bool update(const Reminder &r);
bool remove(uint32_t id);
// daemon: returns number of due reminders written to out (and advances them)
int collectDue(time_t now, Reminder *out, int max);
} // namespace ReminderStore

namespace WaterLog {
struct Day {
  int64_t day;   // days since epoch (local)
  uint32_t ml;
};
void begin();
uint32_t goal();
void setGoal(uint32_t ml);
uint32_t today();
void add(uint32_t ml, time_t when);
bool undoLast();
int entries(time_t *times, uint32_t *amounts, int max); // today's log
int history(Day *out, int max);      // last days, oldest first, includes today
void rollover();                     // called at midnight / on load
} // namespace WaterLog

// Phone call log: /littlefs/calllog.json, newest first, max 100 entries.
// UI task only (Phone app and the shell's missed-call handler).
enum class CallType : uint8_t { Incoming = 0, Outgoing = 1, Missed = 2 };
struct CallEntry {
  char number[24];  // dialled number ("" for intercom peers)
  char name[40];    // contact / peer name at the time of the call
  uint8_t mac[6];   // intercom peer (all zero = none)
  char sip[64];     // internet (SIP) call: peer address user@host ("" = not a SIP call)
  CallType type;
  bool simulated;   // no real audio path (no cellular modem)
  time_t ts;
  uint32_t durationSec;
};

namespace CallLog {
constexpr int kMax = 100;
void add(const CallEntry &e);
int list(CallEntry *out, int max);   // newest first
bool removeAt(int idx);
bool clear();
} // namespace CallLog
