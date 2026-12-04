#include "FsJobs.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "EventBus.h"
#include "Storage.h"
#include "os_logic/misc.h"

namespace {
volatile uint32_t s_cancelId = 0;
volatile uint32_t s_activeId = 0;

struct ProgressCtx {
  uint32_t requestId;
  uint32_t lastMs;
  int lastPct;
};

bool onProgress(int pct, uint32_t kb, void *ctx) {
  ProgressCtx *p = static_cast<ProgressCtx *>(ctx);
  uint32_t now = millis();
  if (pct != p->lastPct && (now - p->lastMs > 150 || pct == 100)) {
    p->lastMs = now;
    p->lastPct = pct;
    EventBus::postUi(EventType::FsProgress, pct, (int32_t)kb, p->requestId);
  }
  return s_cancelId != p->requestId;
}

void done(uint32_t requestId, int32_t result, void *payload = nullptr, size_t len = 0) {
  UiEvent ev;
  ev.type = EventType::FsDone;
  ev.requestId = requestId;
  ev.i0 = result;
  ev.payload = payload;
  ev.len = len;
  EventBus::postUi(ev, 100);
}

void doPaginate(const FsJob &j) {
  size_t len = 0;
  char *buf = Storage::readAll(j.src, &len, 4 * 1024 * 1024);
  if (!buf) {
    done(j.requestId, 0);
    return;
  }
  uint32_t cap = 256;
  PageTable *pt = static_cast<PageTable *>(heap_caps_malloc(sizeof(PageTable) + cap * sizeof(uint32_t), MALLOC_CAP_SPIRAM));
  if (!pt) {
    heap_caps_free(buf);
    done(j.requestId, 0);
    return;
  }
  pt->fileSize = (uint32_t)len;
  pt->count = 0;
  size_t off = 0;
  int32_t lastPct = -1;
  while (off < len) {
    if (pt->count + 1 >= cap) {
      cap *= 2;
      PageTable *n = static_cast<PageTable *>(
          heap_caps_realloc(pt, sizeof(PageTable) + cap * sizeof(uint32_t), MALLOC_CAP_SPIRAM));
      if (!n) break;
      pt = n;
    }
    pt->offsets[pt->count++] = (uint32_t)off;
    size_t next = oslogic::nextPageBreak(buf + off, len - off, j.arg0, j.arg1);
    if (next == 0) next = len - off; // never stall
    off += next;
    int32_t pct = (int32_t)(off * 100 / len);
    if (pct / 10 != lastPct / 10) {
      lastPct = pct;
      EventBus::postUi(EventType::FsProgress, pct, 0, j.requestId);
    }
    if (s_cancelId == j.requestId) {
      heap_caps_free(buf);
      heap_caps_free(pt);
      done(j.requestId, -1);
      return;
    }
    if ((pt->count & 63) == 0) vTaskDelay(1);
  }
  if (pt->count == 0) pt->offsets[pt->count++] = 0;
  heap_caps_free(buf);
  done(j.requestId, 1, pt, sizeof(PageTable) + pt->count * sizeof(uint32_t));
}

void run(FsJob &j) {
  s_activeId = j.requestId;
  ProgressCtx ctx{j.requestId, 0, -1};
  switch (j.op) {
  case FsOp::Copy: done(j.requestId, Storage::copy(j.src, j.dst, onProgress, &ctx)); break;
  case FsOp::Move: {
    // same filesystem: rename; across LittleFS/SD: copy then delete
    bool sameFs = strncmp(j.src, SD_ROOT, strlen(SD_ROOT)) == 0 && strncmp(j.dst, SD_ROOT, strlen(SD_ROOT)) == 0;
    sameFs = sameFs || (strncmp(j.src, FS_ROOT, strlen(FS_ROOT)) == 0 && strncmp(j.dst, FS_ROOT, strlen(FS_ROOT)) == 0);
    if (sameFs && Storage::rename(j.src, j.dst)) {
      done(j.requestId, 1);
      break;
    }
    int rc = Storage::copy(j.src, j.dst, onProgress, &ctx);
    if (rc == 1 && !Storage::remove(j.src)) rc = 0;
    done(j.requestId, rc);
    break;
  }
  case FsOp::DeleteTree: done(j.requestId, Storage::remove(j.src) ? 1 : 0); break;
  case FsOp::Paginate: doPaginate(j); break;
  }
  s_activeId = 0;
  if (s_cancelId == j.requestId) s_cancelId = 0;
  if (j.src) heap_caps_free(j.src);
  if (j.dst) heap_caps_free(j.dst);
}

uint32_t submit(FsOp op, const char *src, const char *dst, int32_t a0 = 0, int32_t a1 = 0) {
  FsJob j = {};
  j.op = op;
  j.requestId = EventBus::newRequestId();
  j.src = EventBus::dupString(src);
  j.dst = dst ? EventBus::dupString(dst) : nullptr;
  j.arg0 = a0;
  j.arg1 = a1;
  if (!j.src || xQueueSend(EventBus::fsQueue(), &j, pdMS_TO_TICKS(20)) != pdTRUE) {
    if (j.src) heap_caps_free(j.src);
    if (j.dst) heap_caps_free(j.dst);
    return 0;
  }
  return j.requestId;
}
} // namespace

namespace FsJobs {

void task(void *) {
  for (;;) {
    FsJob j;
    if (xQueueReceive(EventBus::fsQueue(), &j, portMAX_DELAY) == pdTRUE) run(j);
  }
}

uint32_t copy(const char *src, const char *dst) { return submit(FsOp::Copy, src, dst); }
uint32_t move(const char *src, const char *dst) { return submit(FsOp::Move, src, dst); }
uint32_t removeTree(const char *path) { return submit(FsOp::DeleteTree, path, nullptr); }
uint32_t paginate(const char *path, int cols, int rows) { return submit(FsOp::Paginate, path, nullptr, cols, rows); }
void cancel(uint32_t requestId) { s_cancelId = requestId; }
bool busy() { return s_activeId != 0 || uxQueueMessagesWaiting(EventBus::fsQueue()) > 0; }

} // namespace FsJobs
