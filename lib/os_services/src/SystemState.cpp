#include "SystemState.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {
SystemStateData s_data;
SemaphoreHandle_t s_mutex = nullptr;
} // namespace

namespace SystemState {
void begin() {
  if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
}
void lock() {
  if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY);
}
void unlock() {
  if (s_mutex) xSemaphoreGive(s_mutex);
}
SystemStateData &raw() { return s_data; }
SystemStateData snapshot() {
  lock();
  SystemStateData d = s_data;
  unlock();
  return d;
}
} // namespace SystemState
