#include "EspNowHub.h"

#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include "CamCrypto.h"
#include "Log.h"

namespace {
constexpr int kMaxHandlers = 4;
constexpr int kMaxUnencrypted = ESP_NOW_MAX_TOTAL_PEER_NUM - 2; // room left for a new peer
const uint8_t kBcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// esp_now_send_cb_t changed its first parameter in IDF 5.5 (wifi_tx_info_t*);
// derive it from the typedef so either signature compiles.
template <typename T> struct SendCbTraits;
template <typename A> struct SendCbTraits<void (*)(A, esp_now_send_status_t)> {
  using Arg = A;
};
using SendCbArg = SendCbTraits<esp_now_send_cb_t>::Arg;
[[maybe_unused]] const uint8_t *destOf(const uint8_t *mac) { return mac; }
[[maybe_unused]] const uint8_t *destOf(const wifi_tx_info_t *info) { return info ? info->des_addr : nullptr; }

struct Handler {
  uint8_t m0, m1;
  EspNowHub::RecvFn recv;
  EspNowHub::SentFn sent;
};
Handler s_handlers[kMaxHandlers];
volatile int s_handlerCount = 0;
bool s_ready = false;
uint8_t s_mac[6] = {0};
SemaphoreHandle_t s_mutex = nullptr;

// unencrypted unicast peers, oldest first (for eviction)
uint8_t s_lru[ESP_NOW_MAX_TOTAL_PEER_NUM][6];
int s_lruCount = 0;

bool isBcast(const uint8_t *m) { return !memcmp(m, kBcast, 6); }

int lruFind(const uint8_t *mac) {
  for (int i = 0; i < s_lruCount; ++i)
    if (!memcmp(s_lru[i], mac, 6)) return i;
  return -1;
}

void lruRemove(int i) {
  if (i < 0) return;
  memmove(s_lru[i], s_lru[i + 1], (size_t)(s_lruCount - i - 1) * 6);
  --s_lruCount;
}

bool addPeer(const uint8_t *mac, const uint8_t *lmk) {
  esp_now_peer_info_t pi = {};
  memcpy(pi.peer_addr, mac, 6);
  pi.channel = 0; // follow the radio's current channel
  pi.ifidx = WIFI_IF_STA;
  pi.encrypt = lmk != nullptr;
  if (lmk) memcpy(pi.lmk, lmk, ESP_NOW_KEY_LEN);
  esp_err_t e = esp_now_is_peer_exist(mac) ? esp_now_mod_peer(&pi) : esp_now_add_peer(&pi);
  return e == ESP_OK;
}

void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!data || len < 2) return;
  int n = s_handlerCount;
  for (int i = 0; i < n; ++i)
    if (data[0] == s_handlers[i].m0 && data[1] == s_handlers[i].m1) {
      s_handlers[i].recv(info, data, len);
      return;
    }
}

void onSent(SendCbArg arg, esp_now_send_status_t status) {
  const uint8_t *mac = destOf(arg);
  int n = s_handlerCount;
  for (int i = 0; i < n; ++i)
    if (s_handlers[i].sent) s_handlers[i].sent(mac, status == ESP_NOW_SEND_SUCCESS);
}
} // namespace

namespace EspNowHub {

bool begin() {
  if (s_ready) return true;
  if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
  esp_wifi_get_mac(WIFI_IF_STA, s_mac);
  if (esp_now_init() != ESP_OK) {
    Log::printf("espnow: init failed\n");
    return false;
  }
  esp_now_set_pmk(CamCrypto::kPmk);
  esp_now_register_recv_cb(&onRecv);
  esp_now_register_send_cb(&onSent);
  addPeer(kBcast, nullptr);
  s_ready = true;
  return true;
}

bool ready() { return s_ready; }
void myMac(uint8_t out[6]) { memcpy(out, s_mac, 6); }

bool addHandler(uint8_t magic0, uint8_t magic1, RecvFn recv, SentFn sent) {
  if (!recv || s_handlerCount >= kMaxHandlers) return false;
  s_handlers[s_handlerCount] = Handler{magic0, magic1, recv, sent};
  ++s_handlerCount; // published after the entry is complete
  return true;
}

bool ensurePeer(const uint8_t mac[6]) {
  if (!s_ready) return false;
  if (isBcast(mac)) return true;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  bool ok = true;
  int i = lruFind(mac);
  if (i >= 0) { // most recently used goes last
    lruRemove(i);
    memcpy(s_lru[s_lruCount++], mac, 6);
  } else if (!esp_now_is_peer_exist(mac)) {
    if (s_lruCount >= kMaxUnencrypted) { // evict the oldest unencrypted peer
      esp_now_del_peer(s_lru[0]);
      lruRemove(0);
    }
    ok = addPeer(mac, nullptr);
    if (ok) memcpy(s_lru[s_lruCount++], mac, 6);
  }
  // else: an encrypted peer already exists for this address; leave it
  xSemaphoreGive(s_mutex);
  return ok;
}

bool setEncryptedPeer(const uint8_t mac[6], const uint8_t lmk[16]) {
  if (!s_ready || isBcast(mac)) return false;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  int i = lruFind(mac);
  if (i >= 0) {
    lruRemove(i);
  } else if (!esp_now_is_peer_exist(mac) && s_lruCount >= kMaxUnencrypted) {
    esp_now_del_peer(s_lru[0]);
    lruRemove(0);
  }
  bool ok = addPeer(mac, lmk);
  xSemaphoreGive(s_mutex);
  return ok;
}

void removePeer(const uint8_t mac[6]) {
  if (!s_ready || isBcast(mac)) return;
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  lruRemove(lruFind(mac));
  esp_now_del_peer(mac);
  xSemaphoreGive(s_mutex);
}

bool send(const uint8_t mac[6], const uint8_t *data, size_t len) {
  if (!s_ready || !len || len > ESP_NOW_MAX_DATA_LEN) return false;
  if (!ensurePeer(mac)) return false;
  return esp_now_send(mac, data, len) == ESP_OK;
}

uint8_t channel() {
  uint8_t ch = 1;
  wifi_second_chan_t second;
  if (esp_wifi_get_channel(&ch, &second) != ESP_OK) ch = 1;
  return ch;
}

} // namespace EspNowHub
