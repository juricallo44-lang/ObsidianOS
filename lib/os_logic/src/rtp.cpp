#include "os_logic/rtp.h"

#include <string.h>

namespace oslogic {

namespace {
inline void be16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}
inline void be32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}
inline uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
inline uint32_t rd32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
constexpr uint32_t kStunCookie = 0x2112A442;
} // namespace

// ================================================================ RTP
size_t rtpPack(const RtpHeader &h, uint8_t *out) {
  out[0] = 0x80;
  out[1] = (uint8_t)((h.marker ? 0x80 : 0) | (h.payloadType & 0x7f));
  be16(out + 2, h.seq);
  be32(out + 4, h.timestamp);
  be32(out + 8, h.ssrc);
  return kRtpHeaderLen;
}

bool rtpParse(const uint8_t *pkt, size_t len, RtpHeader &h, size_t &payloadOff, size_t &payloadLen) {
  if (len < kRtpHeaderLen || (pkt[0] >> 6) != 2) return false;
  if (pkt[1] >= 192 && pkt[1] <= 223) return false; // RTCP sharing the port (RFC 5761)
  size_t off = kRtpHeaderLen + 4u * (pkt[0] & 0x0f);
  if (off > len) return false;
  if (pkt[0] & 0x10) {
    if (off + 4 > len) return false;
    off += 4 + 4u * rd16(pkt + off + 2);
    if (off > len) return false;
  }
  size_t pad = 0;
  if (pkt[0] & 0x20) {
    pad = pkt[len - 1];
    if (pad == 0 || pad > len - off) return false;
  }
  h.marker = (pkt[1] & 0x80) != 0;
  h.payloadType = pkt[1] & 0x7f;
  h.seq = rd16(pkt + 2);
  h.timestamp = rd32(pkt + 4);
  h.ssrc = rd32(pkt + 8);
  payloadOff = off;
  payloadLen = len - off - pad;
  return true;
}

int dtmfEventCode(char key) {
  if (key >= '0' && key <= '9') return key - '0';
  if (key == '*') return 10;
  if (key == '#') return 11;
  if (key >= 'A' && key <= 'D') return 12 + (key - 'A');
  if (key >= 'a' && key <= 'd') return 12 + (key - 'a');
  return -1;
}

size_t dtmfEventPayload(uint8_t event, bool end, uint8_t volume, uint16_t duration, uint8_t out[4]) {
  out[0] = event;
  out[1] = (uint8_t)((end ? 0x80 : 0) | (volume & 0x3f));
  be16(out + 2, duration);
  return 4;
}

// ================================================================ A-law (ITU-T G.711)
uint8_t alawEncode(int16_t pcm16) {
  static const int16_t kSegEnd[8] = {0x1F, 0x3F, 0x7F, 0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF};
  int pcm = pcm16 >> 3;
  int mask;
  if (pcm >= 0) {
    mask = 0xD5;
  } else {
    mask = 0x55;
    pcm = -pcm - 1;
  }
  int seg = 0;
  while (seg < 8 && pcm > kSegEnd[seg]) ++seg;
  if (seg >= 8) return (uint8_t)(0x7F ^ mask);
  int aval = seg << 4;
  aval |= seg < 2 ? (pcm >> 1) & 0x0f : (pcm >> seg) & 0x0f;
  return (uint8_t)(aval ^ mask);
}

int16_t alawDecode(uint8_t a) {
  a ^= 0x55;
  int t = (a & 0x0f) << 4;
  int seg = (a & 0x70) >> 4;
  switch (seg) {
  case 0: t += 8; break;
  case 1: t += 0x108; break;
  default:
    t += 0x108;
    t <<= seg - 1;
  }
  return (int16_t)((a & 0x80) ? t : -t);
}

// ================================================================ RTCP
size_t rtcpBuildReport(uint8_t *out, size_t cap, uint32_t ssrc, bool sender, uint64_t ntp, uint32_t rtpTs,
                       uint32_t packets, uint32_t octets, const RtcpReportBlock *block, const char *cname) {
  size_t cn = cname ? strlen(cname) : 0;
  if (cn > 255) cn = 255;
  size_t first = 8 + (sender ? 20 : 0) + (block ? 24 : 0);
  size_t sdesChunk = 4 + 2 + cn;
  sdesChunk += 4 - (sdesChunk % 4); // at least one terminating zero, 32-bit aligned
  size_t total = first + 4 + sdesChunk;
  if (total > cap) return 0;
  memset(out, 0, total);
  uint8_t *p = out;
  p[0] = (uint8_t)(0x80 | (block ? 1 : 0));
  p[1] = sender ? 200 : 201;
  be16(p + 2, (uint16_t)(first / 4 - 1));
  be32(p + 4, ssrc);
  p += 8;
  if (sender) {
    be32(p, (uint32_t)(ntp >> 32));
    be32(p + 4, (uint32_t)ntp);
    be32(p + 8, rtpTs);
    be32(p + 12, packets);
    be32(p + 16, octets);
    p += 20;
  }
  if (block) {
    be32(p, block->ssrc);
    be32(p + 4, ((uint32_t)block->fractionLost << 24) | (block->cumulativeLost & 0xffffff));
    be32(p + 8, block->highestSeq);
    be32(p + 12, block->jitter);
    be32(p + 16, block->lsr);
    be32(p + 20, block->dlsr);
    p += 24;
  }
  p[0] = 0x81;
  p[1] = 202;
  be16(p + 2, (uint16_t)((4 + sdesChunk) / 4 - 1));
  be32(p + 4, ssrc);
  p[8] = 1; // CNAME
  p[9] = (uint8_t)cn;
  if (cn) memcpy(p + 10, cname, cn);
  return total;
}

bool rtcpIsPacket(const uint8_t *pkt, size_t len) {
  return len >= 8 && (pkt[0] >> 6) == 2 && pkt[1] >= 200 && pkt[1] <= 204;
}

bool rtcpParseSr(const uint8_t *pkt, size_t len, uint32_t &ssrc, uint32_t &ntpMiddle) {
  size_t off = 0;
  while (off + 4 <= len) {
    const uint8_t *p = pkt + off;
    if ((p[0] >> 6) != 2) return false;
    size_t size = 4u * (rd16(p + 2) + 1u);
    if (off + size > len) return false;
    if (p[1] == 200 && size >= 28) {
      ssrc = rd32(p + 4);
      ntpMiddle = (rd32(p + 8) << 16) | (rd32(p + 12) >> 16);
      return true;
    }
    off += size;
  }
  return false;
}

// ================================================================ STUN
size_t stunBindingRequest(const uint8_t txid[12], uint8_t out[20]) {
  be16(out, 0x0001);
  be16(out + 2, 0);
  be32(out + 4, kStunCookie);
  memcpy(out + 8, txid, 12);
  return kStunRequestLen;
}

bool stunIsMessage(const uint8_t *pkt, size_t len) {
  return len >= 20 && (pkt[0] & 0xc0) == 0 && rd32(pkt + 4) == kStunCookie;
}

bool stunParseBindingResponse(const uint8_t *pkt, size_t len, const uint8_t txid[12], uint32_t &ip, uint16_t &port) {
  if (!stunIsMessage(pkt, len) || rd16(pkt) != 0x0101 || memcmp(pkt + 8, txid, 12)) return false;
  size_t mlen = rd16(pkt + 2);
  if (20 + mlen > len) return false;
  bool found = false;
  size_t off = 20;
  while (off + 4 <= 20 + mlen) {
    uint16_t type = rd16(pkt + off);
    uint16_t alen = rd16(pkt + off + 2);
    const uint8_t *v = pkt + off + 4;
    if (off + 4 + alen > 20 + mlen) return false;
    if ((type == 0x0020 || type == 0x0001) && alen >= 8 && v[1] == 0x01) {
      uint16_t pt = rd16(v + 2);
      uint32_t a = rd32(v + 4);
      if (type == 0x0020) {
        pt ^= (uint16_t)(kStunCookie >> 16);
        a ^= kStunCookie;
      }
      if (type == 0x0020 || !found) {
        port = pt;
        ip = a;
        found = true;
      }
      if (type == 0x0020) return true;
    }
    off += 4 + ((alen + 3u) & ~3u);
  }
  return found;
}

} // namespace oslogic
