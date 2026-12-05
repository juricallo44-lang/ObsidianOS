// SDP (RFC 4566) for a single G.711 audio stream: parse a peer's offer or
// answer, pick the codec, and build our own offer / answer.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

enum class SdpDirection : uint8_t { SendRecv = 0, SendOnly, RecvOnly, Inactive };

struct SdpAudio {
  bool present;          // an m=audio line with a non-zero port
  char addr[48];         // connection address (media level wins over session level)
  uint16_t port;         // RTP port
  uint16_t rtcpPort;     // a=rtcp, else port + 1
  bool secureProfile;    // RTP/SAVP or RTP/SAVPF: SRTP is mandatory
  bool hasCrypto;        // a=crypto offered (SDES)
  bool hasZrtp;          // a=zrtp-hash offered
  uint8_t payloads[16];  // m= line payload types, in preference order
  int payloadCount;
  int telephoneEventPt;  // -1 if not offered
  int ptime;             // 0 if not given
  SdpDirection direction;
};

bool parseSdp(const char *body, size_t len, SdpAudio &out);

// G.711 payload type to use (0 = PCMU, 8 = PCMA) in the peer's preference
// order, or -1 if the peer offers neither.
int sdpChooseG711(const SdpAudio &a);

// Our SDP: one audio stream with the given payloads (0 and/or 8) plus
// telephone-event (telEventPt >= 0), ptime 20. Returns length, 0 on overflow.
size_t buildSdp(char *out, size_t cap, const char *addr, uint16_t port, uint32_t sessionId, uint32_t version,
                const int *payloads, int payloadCount, int telEventPt, SdpDirection dir = SdpDirection::SendRecv);

} // namespace oslogic
