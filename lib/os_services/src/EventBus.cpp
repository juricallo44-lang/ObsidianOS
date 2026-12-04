#include "EventBus.h"

#include <esp_heap_caps.h>
#include <string.h>

#include "ServiceTypes.h"

namespace {
QueueHandle_t s_ui = nullptr, s_net = nullptr, s_audio = nullptr, s_chat = nullptr, s_fs = nullptr;
volatile uint32_t s_nextReq = 1;
portMUX_TYPE s_reqMux = portMUX_INITIALIZER_UNLOCKED;
} // namespace

namespace EventBus {

void begin() {
  if (s_ui) return;
  s_ui = xQueueCreate(32, sizeof(UiEvent));
  s_net = xQueueCreate(16, sizeof(NetRequest));
  s_audio = xQueueCreate(16, sizeof(AudioCmd));
  s_chat = xQueueCreate(16, sizeof(ChatTx));
  s_fs = xQueueCreate(8, sizeof(FsJob));
}

QueueHandle_t uiQueue() { return s_ui; }
QueueHandle_t netQueue() { return s_net; }
QueueHandle_t audioQueue() { return s_audio; }
QueueHandle_t chatTxQueue() { return s_chat; }
QueueHandle_t fsQueue() { return s_fs; }

bool postUi(const UiEvent &ev, uint32_t waitMs) {
  if (s_ui && xQueueSend(s_ui, &ev, pdMS_TO_TICKS(waitMs)) == pdTRUE) return true;
  if (ev.payload) heap_caps_free(ev.payload);
  return false;
}

bool postUi(EventType t, int32_t i0, int32_t i1, uint32_t requestId) {
  UiEvent ev;
  ev.type = t;
  ev.i0 = i0;
  ev.i1 = i1;
  ev.requestId = requestId;
  return postUi(ev, 0);
}

bool toast(ToastKind kind, const char *text) {
  UiEvent ev;
  ev.type = EventType::Toast;
  ev.i0 = (int32_t)kind;
  ev.payload = dupString(text);
  return postUi(ev, 10);
}

uint32_t newRequestId() {
  portENTER_CRITICAL(&s_reqMux);
  uint32_t id = s_nextReq++;
  if (s_nextReq == 0) s_nextReq = 1;
  portEXIT_CRITICAL(&s_reqMux);
  return id;
}

void *alloc(size_t n) {
  void *p = heap_caps_calloc(1, n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_calloc(1, n ? n : 1, MALLOC_CAP_8BIT);
  return p;
}

char *dupString(const char *s) {
  if (!s) s = "";
  size_t n = strlen(s);
  char *p = static_cast<char *>(alloc(n + 1));
  if (p) memcpy(p, s, n + 1);
  return p;
}

void release(UiEvent &ev) {
  if (ev.payload) heap_caps_free(ev.payload);
  ev.payload = nullptr;
  ev.len = 0;
}

} // namespace EventBus
