// EspNowHub — the one owner of ESP-NOW. Services register a receive handler
// for the first two bytes of their packets (ChatService 0x53 0x4F, CameraLink
// 'C' 'M') and share the peer table. Handlers run on the Wi-Fi task: copy the
// packet into a queue and return.
//
// Peers: unencrypted peers are added on demand and evicted oldest-first when
// the table fills; encrypted peers (camera nodes) and the broadcast peer are
// never evicted. All peers follow the radio's current channel.
#pragma once
#include <esp_now.h>
#include <stddef.h>
#include <stdint.h>

namespace EspNowHub {
using RecvFn = void (*)(const esp_now_recv_info_t *info, const uint8_t *data, int len);
using SentFn = void (*)(const uint8_t *mac, bool ok); // mac may be null

bool begin(); // after Wi-Fi is in STA mode; safe to call more than once
bool ready();
void myMac(uint8_t out[6]);

// Up to 4 handlers. sent may be null; every handler with one sees every result.
bool addHandler(uint8_t magic0, uint8_t magic1, RecvFn recv, SentFn sent);

bool ensurePeer(const uint8_t mac[6]);                         // unencrypted
bool setEncryptedPeer(const uint8_t mac[6], const uint8_t lmk[16]); // add or update
void removePeer(const uint8_t mac[6]);
bool send(const uint8_t mac[6], const uint8_t *data, size_t len);  // adds an unencrypted peer if needed

uint8_t channel(); // the radio's current primary channel
} // namespace EspNowHub
