// ChatService — device-to-device messaging between PocketlumeOS units:
// ESP-NOW (always, radio stays on even with Wi-Fi "off") and UDP broadcast
// on the LAN (port 4210 chat/intercom, 4211 mail) while associated.
// Packets carry magic 0x4F53; unicast text, call signalling and mail chunks
// are acknowledged and retried 3x. Beacons every 10 s announce the nickname.
// Intercom: half-duplex push-to-talk, 8 kHz mu-law, 160-byte frames.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ServiceTypes.h"

namespace ChatService {
enum class CallState : uint8_t { Idle = 0, RingingOut, RingingIn, Active };

void begin();          // after NetService::begin (STA mode up)
void task(void *);     // FreeRTOS entry (Core 0)
bool ready();          // ESP-NOW initialised
void myMac(uint8_t out[6]);

// UI API — non-blocking, results arrive as UiEvents
uint32_t sendText(const uint8_t mac[6], const char *text); // returns seq (also stored in ChatStore)
uint32_t sendMail(const uint8_t mac[6], uint32_t mailId);  // returns requestId (MailSendResult)
void ring(const uint8_t mac[6]);
void accept();
void decline();
void hangup();
void sendAudioFrame(uint8_t *mulaw160); // audio task; takes ownership of a PSRAM buffer
CallState callState();
bool callPeer(uint8_t out[6]);

int peers(PeerInfo *out, int max);      // online peers (seen in the last 35 s), strongest first
bool peerByMac(const uint8_t mac[6], PeerInfo &out);
uint32_t packetsSent();
uint32_t packetsReceived();
uint32_t packetsRetried();
} // namespace ChatService
