#include "os_logic/sdp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace oslogic {

namespace {
void copyN(char *out, size_t cap, const char *s, size_t n) {
  if (!cap) return;
  if (n >= cap) n = cap - 1;
  memcpy(out, s, n);
  out[n] = 0;
}

// "IN IP4 1.2.3.4" -> address
void parseConnection(const char *v, size_t n, char *out, size_t cap) {
  char tmp[96];
  copyN(tmp, sizeof(tmp), v, n);
  const char *p = tmp;
  for (int field = 0; field < 2; ++field) {
    p = strchr(p, ' ');
    if (!p) return;
    while (*p == ' ') ++p;
  }
  copyN(out, cap, p, strcspn(p, " /"));
}
} // namespace

bool parseSdp(const char *body, size_t len, SdpAudio &out) {
  memset(&out, 0, sizeof(out));
  out.telephoneEventPt = -1;
  char sessionAddr[48] = "";
  bool inAudio = false, mediaAddr = false;
  bool seenVersion = false;
  const char *p = body, *end = body + len;
  while (p < end) {
    const char *e = static_cast<const char *>(memchr(p, '\n', (size_t)(end - p)));
    const char *next = e ? e + 1 : end;
    if (!e) e = end;
    if (e > p && e[-1] == '\r') --e;
    size_t n = (size_t)(e - p);
    if (n >= 2 && p[1] == '=') {
      char type = p[0];
      const char *v = p + 2;
      size_t vn = n - 2;
      if (type == 'v') seenVersion = true;
      else if (type == 'm') {
        inAudio = false;
        if (!out.present && vn > 6 && !strncmp(v, "audio ", 6)) {
          char tmp[160];
          copyN(tmp, sizeof(tmp), v, vn);
          char *s = tmp + 6;
          long port = strtol(s, &s, 10);
          if (*s == '/') strtol(s + 1, &s, 10); // port count
          while (*s == ' ') ++s;
          char *proto = s;
          s += strcspn(s, " ");
          if (*s) *s++ = 0;
          if (port > 0 && port < 65536) {
            inAudio = true;
            out.present = true;
            out.port = (uint16_t)port;
            out.rtcpPort = (uint16_t)(port + 1);
            out.secureProfile = strstr(proto, "SAVP") != nullptr;
            while (*s && out.payloadCount < (int)sizeof(out.payloads)) {
              while (*s == ' ') ++s;
              if (!*s) break;
              char *ne;
              long pt = strtol(s, &ne, 10);
              if (ne == s) break;
              if (pt >= 0 && pt < 128) out.payloads[out.payloadCount++] = (uint8_t)pt;
              s = ne;
            }
          }
        }
      } else if (type == 'c') {
        if (inAudio) {
          parseConnection(v, vn, out.addr, sizeof(out.addr));
          mediaAddr = true;
        } else if (!out.present) {
          parseConnection(v, vn, sessionAddr, sizeof(sessionAddr));
        }
      } else if (type == 'a' && inAudio) {
        char a[160];
        copyN(a, sizeof(a), v, vn);
        if (!strncmp(a, "rtpmap:", 7)) {
          char *s;
          long pt = strtol(a + 7, &s, 10);
          while (*s == ' ') ++s;
          if (!strncasecmp(s, "telephone-event/8000", 20)) out.telephoneEventPt = (int)pt;
        } else if (!strncmp(a, "ptime:", 6)) {
          out.ptime = atoi(a + 6);
        } else if (!strncmp(a, "rtcp:", 5)) {
          long rp = strtol(a + 5, nullptr, 10);
          if (rp > 0 && rp < 65536) out.rtcpPort = (uint16_t)rp;
        } else if (!strncmp(a, "crypto:", 7)) {
          out.hasCrypto = true;
        } else if (!strncmp(a, "zrtp-hash:", 10)) {
          out.hasZrtp = true;
        } else if (!strcmp(a, "sendonly")) {
          out.direction = SdpDirection::SendOnly;
        } else if (!strcmp(a, "recvonly")) {
          out.direction = SdpDirection::RecvOnly;
        } else if (!strcmp(a, "inactive")) {
          out.direction = SdpDirection::Inactive;
        } else if (!strcmp(a, "sendrecv")) {
          out.direction = SdpDirection::SendRecv;
        }
      }
    }
    p = next;
  }
  if (!seenVersion || !out.present) return false;
  if (!mediaAddr) copyN(out.addr, sizeof(out.addr), sessionAddr, strlen(sessionAddr));
  return out.addr[0] != 0;
}

int sdpChooseG711(const SdpAudio &a) {
  for (int i = 0; i < a.payloadCount; ++i)
    if (a.payloads[i] == 0 || a.payloads[i] == 8) return a.payloads[i];
  return -1;
}

size_t buildSdp(char *out, size_t cap, const char *addr, uint16_t port, uint32_t sessionId, uint32_t version,
                const int *payloads, int payloadCount, int telEventPt, SdpDirection dir) {
  size_t len = 0;
  bool ok = true;
  auto put = [&](const char *fmt, auto... args) {
    if (!ok) return;
    int n = snprintf(out + len, cap - len, fmt, args...);
    if (n < 0 || len + (size_t)n >= cap) {
      ok = false;
      return;
    }
    len += (size_t)n;
  };
  put("v=0\r\no=- %u %u IN IP4 %s\r\ns=PocketlumeOS\r\nc=IN IP4 %s\r\nt=0 0\r\nm=audio %u RTP/AVP", (unsigned)sessionId,
      (unsigned)version, addr, addr, (unsigned)port);
  for (int i = 0; i < payloadCount; ++i) put(" %d", payloads[i]);
  if (telEventPt >= 0) put(" %d", telEventPt);
  put("\r\n");
  for (int i = 0; i < payloadCount; ++i) {
    if (payloads[i] == 0) put("a=rtpmap:0 PCMU/8000\r\n");
    else if (payloads[i] == 8) put("a=rtpmap:8 PCMA/8000\r\n");
  }
  if (telEventPt >= 0) put("a=rtpmap:%d telephone-event/8000\r\na=fmtp:%d 0-15\r\n", telEventPt, telEventPt);
  static const char *const kDir[] = {"sendrecv", "sendonly", "recvonly", "inactive"};
  put("a=ptime:20\r\na=%s\r\n", kDir[(int)dir & 3]);
  return ok ? len : 0;
}

} // namespace oslogic
