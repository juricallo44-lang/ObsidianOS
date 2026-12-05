// RTP / RTCP (RFC 3550) packing, RFC 4733 telephone-events, G.711 A-law
// (mu-law lives in misc.h) and STUN binding (RFC 5389) for the public address.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

// ---- RTP
struct RtpHeader {
  bool marker;
  uint8_t payloadType;
  uint16_t seq;
  uint32_t timestamp;
  uint32_t ssrc;
};
constexpr size_t kRtpHeaderLen = 12;
// Writes the 12-byte fixed header (V=2, no padding/extension/CSRC).
size_t rtpPack(const RtpHeader &h, uint8_t *out);
// Parses a packet; skips CSRCs and a header extension, strips padding.
// Returns false for non-RTP data (STUN, RTCP, short or bad packets).
bool rtpParse(const uint8_t *pkt, size_t len, RtpHeader &h, size_t &payloadOff, size_t &payloadLen);

// ---- RFC 4733 telephone-event
int dtmfEventCode(char key);                 // '0'..'9' -> 0..9, '*' 10, '#' 11, 'A'..'D' 12..15, else -1
size_t dtmfEventPayload(uint8_t event, bool end, uint8_t volume, uint16_t duration, uint8_t out[4]);

// ---- G.711 A-law
uint8_t alawEncode(int16_t pcm);
int16_t alawDecode(uint8_t a);

// ---- RTCP
struct RtcpReportBlock {
  uint32_t ssrc;          // source being reported on
  uint8_t fractionLost;   // 8-bit fixed point
  uint32_t cumulativeLost; // 24 bit
  uint32_t highestSeq;    // extended highest sequence number
  uint32_t jitter;        // in timestamp units
  uint32_t lsr;           // middle 32 bits of the last SR NTP time
  uint32_t dlsr;          // delay since last SR, 1/65536 s
};
// Compound packet: SR (sender) or RR, optional report block, SDES CNAME.
size_t rtcpBuildReport(uint8_t *out, size_t cap, uint32_t ssrc, bool sender, uint64_t ntp, uint32_t rtpTs,
                       uint32_t packets, uint32_t octets, const RtcpReportBlock *block, const char *cname);
// Finds an SR in a compound packet: sender SSRC and the middle 32 bits of its NTP time.
bool rtcpParseSr(const uint8_t *pkt, size_t len, uint32_t &ssrc, uint32_t &ntpMiddle);
bool rtcpIsPacket(const uint8_t *pkt, size_t len); // PT 200..204, version 2

// ---- STUN binding
constexpr size_t kStunRequestLen = 20;
size_t stunBindingRequest(const uint8_t txid[12], uint8_t out[20]);
// Reads XOR-MAPPED-ADDRESS (or MAPPED-ADDRESS) from a success response with the
// given transaction id. ip is in host order (a.b.c.d = a<<24 | ...).
bool stunParseBindingResponse(const uint8_t *pkt, size_t len, const uint8_t txid[12], uint32_t &ip, uint16_t &port);
bool stunIsMessage(const uint8_t *pkt, size_t len);

} // namespace oslogic
