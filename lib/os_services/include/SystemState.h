// SystemState — shared status snapshot (Wi-Fi, time, battery, unread counts,
// SD). Writers on any task, readers snapshot it under a mutex.
#pragma once
#include <stdint.h>

struct SystemStateData {
  bool wifiEnabled = true;
  bool wifiConnected = false;
  bool wifiConnecting = false;
  int8_t rssi = -127;
  uint8_t channel = 1;
  char ssid[33] = {0};
  char ip[16] = {0};
  char gateway[16] = {0};
  char dns[16] = {0};
  bool timeSynced = false;
  bool netBusy = false;
  uint8_t batteryPct = 0;
  uint16_t batteryMv = 0;
  bool usbPower = false;
  bool sdMounted = false;
  uint16_t unreadMsgs = 0;
  uint16_t unreadMail = 0;
  uint16_t firedReminders = 0;
  uint16_t missedCalls = 0;
  bool alarmEnabled = false;
  bool musicPlaying = false;
  bool recording = false;
  bool timerRunning = false;
  bool dnd = false;
  uint32_t peersOnline = 0;
  bool camConnected = false; // a paired camera node is linked
};

namespace SystemState {
void begin();
SystemStateData snapshot();
template <typename F> void update(F fn);
void lock();
void unlock();
SystemStateData &raw(); // only between lock()/unlock()
} // namespace SystemState

template <typename F> void SystemState::update(F fn) {
  lock();
  fn(raw());
  unlock();
}
