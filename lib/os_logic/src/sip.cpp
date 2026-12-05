#include "os_logic/sip.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace oslogic {

// ================================================================ MD5
namespace {
const uint32_t kMd5K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
const uint8_t kMd5S[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};

inline uint32_t rol(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }

void md5Block(Md5 &m, const uint8_t *p) {
  uint32_t w[16];
  for (int i = 0; i < 16; ++i)
    w[i] = (uint32_t)p[i * 4] | ((uint32_t)p[i * 4 + 1] << 8) | ((uint32_t)p[i * 4 + 2] << 16) |
           ((uint32_t)p[i * 4 + 3] << 24);
  uint32_t a = m.a, b = m.b, c = m.c, d = m.d;
  for (int i = 0; i < 64; ++i) {
    uint32_t f;
    int g;
    if (i < 16) {
      f = (b & c) | (~b & d);
      g = i;
    } else if (i < 32) {
      f = (d & b) | (~d & c);
      g = (5 * i + 1) % 16;
    } else if (i < 48) {
      f = b ^ c ^ d;
      g = (3 * i + 5) % 16;
    } else {
      f = c ^ (b | ~d);
      g = (7 * i) % 16;
    }
    f = f + a + kMd5K[i] + w[g];
    a = d;
    d = c;
    c = b;
    b = b + rol(f, kMd5S[(i / 16) * 4 + (i % 4)]);
  }
  m.a += a;
  m.b += b;
  m.c += c;
  m.d += d;
}

void toHex(const uint8_t *in, size_t n, char *out) {
  static const char kHex[] = "0123456789abcdef";
  for (size_t i = 0; i < n; ++i) {
    out[i * 2] = kHex[in[i] >> 4];
    out[i * 2 + 1] = kHex[in[i] & 15];
  }
  out[n * 2] = 0;
}
} // namespace

void Md5::init() {
  a = 0x67452301;
  b = 0xefcdab89;
  c = 0x98badcfe;
  d = 0x10325476;
  total = 0;
  used = 0;
}

void Md5::update(const void *data, size_t len) {
  const uint8_t *p = static_cast<const uint8_t *>(data);
  total += len;
  while (len) {
    size_t n = 64 - used;
    if (n > len) n = len;
    memcpy(buf + used, p, n);
    used += n;
    p += n;
    len -= n;
    if (used == 64) {
      md5Block(*this, buf);
      used = 0;
    }
  }
}

void Md5::final(uint8_t out[16]) {
  uint64_t bits = total * 8;
  uint8_t pad = 0x80;
  update(&pad, 1);
  uint8_t zero = 0;
  while (used != 56) update(&zero, 1);
  uint8_t len[8];
  for (int i = 0; i < 8; ++i) len[i] = (uint8_t)(bits >> (8 * i));
  update(len, 8);
  uint32_t v[4] = {a, b, c, d};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) out[i * 4 + j] = (uint8_t)(v[i] >> (8 * j));
}

void md5Hex(const void *data, size_t len, char out[33]) {
  Md5 m;
  m.init();
  m.update(data, len);
  uint8_t d[16];
  m.final(d);
  toHex(d, 16, out);
}

// ================================================================ small string helpers
namespace {
void copyN(char *out, size_t cap, const char *s, size_t n) {
  if (!cap) return;
  if (n >= cap) n = cap - 1;
  memcpy(out, s, n);
  out[n] = 0;
}

bool isWs(char c) { return c == ' ' || c == '\t'; }

const char *skipWs(const char *p) {
  while (*p && (isWs(*p) || *p == '\r' || *p == '\n')) ++p;
  return p;
}

void md5Join(Md5 &m, const char *s) { m.update(s, strlen(s)); }

void md5HexOf(Md5 &m, char out[33]) {
  uint8_t d[16];
  m.final(d);
  toHex(d, 16, out);
}

struct Compact {
  const char *name;
  char c;
};
const Compact kCompact[] = {{"Call-ID", 'i'}, {"Contact", 'm'},       {"Content-Encoding", 'e'},
                            {"Content-Length", 'l'}, {"Content-Type", 'c'}, {"From", 'f'},
                            {"Subject", 's'}, {"Supported", 'k'},     {"To", 't'},
                            {"Via", 'v'},     {"Event", 'o'},         {"Refer-To", 'r'},
                            {"Allow-Events", 'u'}};

char compactOf(const char *name) {
  for (const Compact &c : kCompact)
    if (!strcasecmp(c.name, name)) return c.c;
  return 0;
}

bool nameMatches(const char *have, const char *want) {
  if (!strcasecmp(have, want)) return true;
  if (have[0] && !have[1]) return tolower((unsigned char)have[0]) == compactOf(want);
  if (want[0] && !want[1]) return tolower((unsigned char)want[0]) == compactOf(have);
  return false;
}
} // namespace

// ================================================================ digest
bool parseDigestChallenge(const char *value, DigestChallenge &out) {
  memset(&out, 0, sizeof(out));
  const char *p = skipWs(value);
  if (strncasecmp(p, "Digest", 6) || !isWs(p[6])) return false;
  p += 6;
  while (*p) {
    while (*p && (isWs(*p) || *p == ',' || *p == '\r' || *p == '\n')) ++p;
    if (!*p) break;
    const char *ns = p;
    while (*p && (isalnum((unsigned char)*p) || *p == '-' || *p == '_')) ++p;
    size_t nlen = (size_t)(p - ns);
    while (isWs(*p)) ++p;
    if (*p != '=' || !nlen) {
      while (*p && *p != ',') ++p;
      continue;
    }
    ++p;
    while (isWs(*p)) ++p;
    char val[192];
    size_t vl = 0;
    if (*p == '"') {
      ++p;
      while (*p && *p != '"') {
        if (*p == '\\' && p[1]) ++p;
        if (vl + 1 < sizeof(val)) val[vl++] = *p;
        ++p;
      }
      if (*p == '"') ++p;
    } else {
      while (*p && *p != ',' && !isWs(*p)) {
        if (vl + 1 < sizeof(val)) val[vl++] = *p;
        ++p;
      }
    }
    val[vl] = 0;
    auto is = [&](const char *n) { return strlen(n) == nlen && !strncasecmp(ns, n, nlen); };
    if (is("realm")) copyN(out.realm, sizeof(out.realm), val, vl);
    else if (is("nonce")) copyN(out.nonce, sizeof(out.nonce), val, vl);
    else if (is("opaque")) copyN(out.opaque, sizeof(out.opaque), val, vl);
    else if (is("algorithm")) copyN(out.algorithm, sizeof(out.algorithm), val, vl);
    else if (is("stale")) out.stale = !strcasecmp(val, "true");
    else if (is("qop")) {
      // comma-separated list inside the quotes: look for the token "auth"
      const char *q = val;
      while (*q) {
        while (*q == ',' || isWs(*q)) ++q;
        const char *ts = q;
        while (*q && *q != ',' && !isWs(*q)) ++q;
        if (q - ts == 4 && !strncasecmp(ts, "auth", 4)) out.qopAuth = true;
      }
    }
  }
  if (out.algorithm[0] && strcasecmp(out.algorithm, "MD5")) return false;
  return out.nonce[0] != 0;
}

void digestResponse(const char *user, const char *realm, const char *password, const char *method, const char *uri,
                    const char *nonce, const char *nc, const char *cnonce, const char *qop, char out[33]) {
  char ha1[33], ha2[33];
  Md5 m;
  m.init();
  md5Join(m, user);
  md5Join(m, ":");
  md5Join(m, realm);
  md5Join(m, ":");
  md5Join(m, password);
  md5HexOf(m, ha1);
  m.init();
  md5Join(m, method);
  md5Join(m, ":");
  md5Join(m, uri);
  md5HexOf(m, ha2);
  m.init();
  md5Join(m, ha1);
  md5Join(m, ":");
  md5Join(m, nonce);
  md5Join(m, ":");
  if (qop && qop[0]) {
    md5Join(m, nc);
    md5Join(m, ":");
    md5Join(m, cnonce);
    md5Join(m, ":");
    md5Join(m, qop);
    md5Join(m, ":");
  }
  md5Join(m, ha2);
  md5HexOf(m, out);
}

size_t buildDigestAuthorization(const DigestChallenge &ch, const char *user, const char *password,
                                const char *method, const char *uri, uint32_t nc, const char *cnonce, char *out,
                                size_t cap) {
  char ncs[9];
  snprintf(ncs, sizeof(ncs), "%08x", (unsigned)nc);
  const char *qop = ch.qopAuth ? "auth" : nullptr;
  char resp[33];
  digestResponse(user, ch.realm, password, method, uri, ch.nonce, ncs, cnonce, qop, resp);
  int n = snprintf(out, cap, "Digest username=\"%s\", realm=\"%s\", nonce=\"%s\", uri=\"%s\", response=\"%s\", "
                             "algorithm=MD5",
                   user, ch.realm, ch.nonce, uri, resp);
  if (n < 0 || (size_t)n >= cap) return 0;
  size_t len = (size_t)n;
  if (ch.opaque[0]) {
    n = snprintf(out + len, cap - len, ", opaque=\"%s\"", ch.opaque);
    if (n < 0 || (size_t)n >= cap - len) return 0;
    len += (size_t)n;
  }
  if (qop) {
    n = snprintf(out + len, cap - len, ", qop=auth, nc=%s, cnonce=\"%s\"", ncs, cnonce);
    if (n < 0 || (size_t)n >= cap - len) return 0;
    len += (size_t)n;
  }
  return len;
}

// ================================================================ message parsing
bool SipMessage::parse(char *buf, size_t len) {
  count_ = 0;
  request_ = false;
  method_ = uri_ = reason_ = "";
  status_ = 0;
  body_ = nullptr;
  bodyLen_ = 0;
  buf[len] = 0;
  // leading CRLFs (keep-alives) are not part of the message
  char *p = buf;
  while (*p == '\r' || *p == '\n') ++p;
  char *he = strstr(p, "\r\n\r\n");
  size_t sep = 4;
  if (!he) {
    he = strstr(p, "\n\n");
    sep = 2;
  }
  if (!he) return false;
  body_ = he + sep;
  bodyLen_ = len - (size_t)(body_ - buf);
  *he = 0;

  // start line
  char *nl = strchr(p, '\n');
  char *le = nl ? nl : he;
  char *next = nl ? nl + 1 : he;
  if (le > p && le[-1] == '\r') --le;
  *le = 0;
  if (!strncmp(p, "SIP/2.0 ", 8)) {
    char *s = p + 8;
    if (!isdigit((unsigned char)s[0]) || !isdigit((unsigned char)s[1]) || !isdigit((unsigned char)s[2])) return false;
    status_ = (s[0] - '0') * 100 + (s[1] - '0') * 10 + (s[2] - '0');
    if (status_ < 100 || status_ > 699) return false;
    s += 3;
    while (isWs(*s)) ++s;
    reason_ = s;
  } else {
    char *sp1 = strchr(p, ' ');
    if (!sp1 || sp1 == p) return false;
    *sp1 = 0;
    char *u = sp1 + 1;
    char *sp2 = strchr(u, ' ');
    if (!sp2 || sp2 == u) return false;
    *sp2 = 0;
    if (strcmp(sp2 + 1, "SIP/2.0")) return false;
    for (char *c = p; *c; ++c)
      if (!isupper((unsigned char)*c) && *c != '-') return false;
    request_ = true;
    method_ = p;
    uri_ = u;
  }

  // headers, unfolding continuation lines in place
  char *w = next, *r = next, *val = nullptr;
  auto closeValue = [&]() {
    while (w > val && isWs(w[-1])) --w;
    *w++ = 0;
  };
  while (r < he) {
    char *n = static_cast<char *>(memchr(r, '\n', (size_t)(he - r)));
    char *e = n ? n : he;
    char *nextR = n ? n + 1 : he;
    if (e > r && e[-1] == '\r') --e;
    if (e == r) {
      r = nextR;
      continue;
    }
    if (isWs(*r)) {
      if (!val) return false; // continuation without a header
      char *s = r;
      while (s < e && isWs(*s)) ++s;
      while (e > s && isWs(e[-1])) --e;
      if (e > s) {
        if (w > val) *w++ = ' ';
        memmove(w, s, (size_t)(e - s));
        w += e - s;
      }
    } else {
      if (val) closeValue();
      char *colon = static_cast<char *>(memchr(r, ':', (size_t)(e - r)));
      if (!colon) return false;
      char *ne = colon;
      while (ne > r && isWs(ne[-1])) --ne;
      if (ne == r || count_ >= kMaxHeaders) return false;
      size_t nlen = (size_t)(ne - r);
      memmove(w, r, nlen);
      headers_[count_].name = w;
      w += nlen;
      *w++ = 0;
      char *vs = colon + 1;
      while (vs < e && isWs(*vs)) ++vs;
      val = w;
      headers_[count_].value = w;
      ++count_;
      memmove(w, vs, (size_t)(e - vs));
      w += e - vs;
    }
    r = nextR;
  }
  if (val) {
    while (w > val && isWs(w[-1])) --w;
    *w = 0;
  }

  const char *cl = header("Content-Length");
  if (cl) {
    char *end;
    long v = strtol(cl, &end, 10);
    if (end == cl || v < 0) return false;
    if ((size_t)v > bodyLen_) return false; // truncated datagram
    bodyLen_ = (size_t)v;
    const_cast<char *>(body_)[bodyLen_] = 0;
  }
  return true;
}

const char *SipMessage::header(const char *name, int n) const {
  for (int i = 0; i < count_; ++i)
    if (nameMatches(headers_[i].name, name) && n-- == 0) return headers_[i].value;
  return nullptr;
}

int SipMessage::headerCount(const char *name) const {
  int c = 0;
  for (int i = 0; i < count_; ++i)
    if (nameMatches(headers_[i].name, name)) ++c;
  return c;
}

bool SipMessage::cseq(uint32_t &num, char *method, size_t cap) const {
  const char *v = header("CSeq");
  if (!v) return false;
  char *end;
  unsigned long n = strtoul(v, &end, 10);
  if (end == v) return false;
  while (isWs(*end)) ++end;
  if (!*end) return false;
  num = (uint32_t)n;
  copyN(method, cap, end, strcspn(end, " \t"));
  return true;
}

int sipFrameLength(const char *buf, size_t len, size_t maxLen) {
  const char *he = nullptr;
  for (size_t i = 0; i + 3 < len; ++i)
    if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
      he = buf + i;
      break;
    }
  if (!he) return len > maxLen ? -1 : 0;
  size_t hlen = (size_t)(he - buf) + 4;
  long cl = 0;
  const char *p = buf;
  while (p < he) {
    const char *e = static_cast<const char *>(memchr(p, '\n', (size_t)(he - p)));
    if (!e) e = he;
    const char *colon = static_cast<const char *>(memchr(p, ':', (size_t)(e - p)));
    if (colon) {
      const char *ne = colon;
      while (ne > p && isWs(ne[-1])) --ne;
      size_t nl = (size_t)(ne - p);
      if ((nl == 14 && !strncasecmp(p, "Content-Length", 14)) || (nl == 1 && (*p == 'l' || *p == 'L'))) {
        cl = strtol(colon + 1, nullptr, 10);
        if (cl < 0) return -1;
      }
    }
    p = e + 1;
  }
  size_t total = hlen + (size_t)cl;
  if (total > maxLen) return -1;
  return total <= len ? (int)total : 0;
}

// ================================================================ header helpers
bool sipParam(const char *value, const char *name, char *out, size_t cap) {
  if (cap) out[0] = 0;
  size_t want = strlen(name);
  bool inAngle = false, inQuote = false;
  for (const char *p = value; *p; ++p) {
    char c = *p;
    if (inQuote) {
      if (c == '\\' && p[1]) ++p;
      else if (c == '"') inQuote = false;
      continue;
    }
    if (c == '"') inQuote = true;
    else if (c == '<') inAngle = true;
    else if (c == '>') inAngle = false;
    else if (!inAngle && c == ',') return false;
    else if (!inAngle && c == ';') {
      const char *ns = p + 1;
      while (isWs(*ns)) ++ns;
      const char *ne = ns;
      while (*ne && *ne != '=' && *ne != ';' && *ne != ',' && !isWs(*ne)) ++ne;
      if ((size_t)(ne - ns) == want && !strncasecmp(ns, name, want)) {
        const char *v = ne;
        while (isWs(*v)) ++v;
        if (*v != '=') return true;
        ++v;
        while (isWs(*v)) ++v;
        if (*v == '"') {
          const char *q = strchr(v + 1, '"');
          copyN(out, cap, v + 1, q ? (size_t)(q - v - 1) : strlen(v + 1));
        } else {
          copyN(out, cap, v, strcspn(v, ";, \t"));
        }
        return true;
      }
    }
  }
  return false;
}

bool sipUriOf(const char *value, char *out, size_t cap) {
  if (cap) out[0] = 0;
  bool inQuote = false;
  for (const char *p = value; *p; ++p) {
    if (inQuote) {
      if (*p == '\\' && p[1]) ++p;
      else if (*p == '"') inQuote = false;
      continue;
    }
    if (*p == '"') inQuote = true;
    else if (*p == '<') {
      const char *e = strchr(p + 1, '>');
      if (!e) return false;
      copyN(out, cap, p + 1, (size_t)(e - p - 1));
      return out[0] != 0;
    }
  }
  const char *s = skipWs(value);
  size_t n = strcspn(s, ";, \t");
  copyN(out, cap, s, n);
  return n > 0;
}

bool sipDisplayName(const char *value, char *out, size_t cap) {
  if (cap) out[0] = 0;
  const char *s = skipWs(value);
  if (*s == '"') {
    size_t n = 0;
    for (const char *p = s + 1; *p && *p != '"'; ++p) {
      if (*p == '\\' && p[1]) ++p;
      if (n + 1 < cap) out[n++] = *p;
    }
    if (cap) out[n < cap ? n : cap - 1] = 0;
    return n > 0;
  }
  const char *lt = strchr(s, '<');
  if (!lt) return false;
  const char *e = lt;
  while (e > s && isWs(e[-1])) --e;
  copyN(out, cap, s, (size_t)(e - s));
  return e > s;
}

bool sipFirstValue(const char *value, char *out, size_t cap) {
  bool inQuote = false, inAngle = false;
  const char *s = skipWs(value);
  const char *p = s;
  for (; *p; ++p) {
    if (inQuote) {
      if (*p == '\\' && p[1]) ++p;
      else if (*p == '"') inQuote = false;
      continue;
    }
    if (*p == '"') inQuote = true;
    else if (*p == '<') inAngle = true;
    else if (*p == '>') inAngle = false;
    else if (*p == ',' && !inAngle) break;
  }
  const char *e = p;
  while (e > s && isWs(e[-1])) --e;
  copyN(out, cap, s, (size_t)(e - s));
  return e > s;
}

bool parseSipUri(const char *uri, SipUri &out) {
  memset(&out, 0, sizeof(out));
  const char *p = skipWs(uri);
  if (!strncasecmp(p, "sip:", 4)) p += 4;
  else if (!strncasecmp(p, "sips:", 5)) p += 5;
  else return false;
  size_t restLen = strcspn(p, "?>");
  const char *end = p + restLen;
  const char *params = static_cast<const char *>(memchr(p, ';', restLen));
  const char *hpEnd = params ? params : end;
  const char *at = nullptr;
  for (const char *q = p; q < hpEnd; ++q)
    if (*q == '@') at = q;
  const char *host = p;
  if (at) {
    const char *ue = static_cast<const char *>(memchr(p, ':', (size_t)(at - p)));
    copyN(out.user, sizeof(out.user), p, (size_t)((ue ? ue : at) - p));
    host = at + 1;
  }
  const char *he;
  if (*host == '[') {
    const char *rb = static_cast<const char *>(memchr(host, ']', (size_t)(hpEnd - host)));
    if (!rb) return false;
    copyN(out.host, sizeof(out.host), host + 1, (size_t)(rb - host - 1));
    he = rb + 1;
  } else {
    he = host;
    while (he < hpEnd && *he != ':') ++he;
    copyN(out.host, sizeof(out.host), host, (size_t)(he - host));
  }
  if (he < hpEnd && *he == ':') {
    long port = strtol(he + 1, nullptr, 10);
    if (port <= 0 || port > 65535) return false;
    out.port = (uint16_t)port;
  }
  if (params) {
    char tmp[160];
    copyN(tmp, sizeof(tmp), params, (size_t)(end - params));
    sipParam(tmp, "transport", out.transport, sizeof(out.transport));
  }
  return out.host[0] != 0;
}

bool parseVia(const char *value, SipVia &out) {
  memset(&out, 0, sizeof(out));
  out.rportValue = -1;
  char first[256];
  if (!sipFirstValue(value, first, sizeof(first))) return false;
  const char *p = first;
  if (strncasecmp(p, "SIP", 3)) return false;
  p += 3;
  while (isWs(*p)) ++p;
  if (*p++ != '/') return false;
  while (isWs(*p)) ++p;
  if (strncmp(p, "2.0", 3)) return false;
  p += 3;
  while (isWs(*p)) ++p;
  if (*p++ != '/') return false;
  while (isWs(*p)) ++p;
  size_t tl = strcspn(p, " \t");
  copyN(out.transport, sizeof(out.transport), p, tl);
  for (char *t = out.transport; *t; ++t) *t = (char)toupper((unsigned char)*t);
  p += tl;
  while (isWs(*p)) ++p;
  const char *hs = p;
  const char *he;
  if (*hs == '[') {
    he = strchr(hs, ']');
    if (!he) return false;
    copyN(out.host, sizeof(out.host), hs + 1, (size_t)(he - hs - 1));
    ++he;
  } else {
    he = hs + strcspn(hs, ":; \t");
    copyN(out.host, sizeof(out.host), hs, (size_t)(he - hs));
  }
  if (*he == ':') out.port = (uint16_t)strtol(he + 1, nullptr, 10);
  sipParam(first, "branch", out.branch, sizeof(out.branch));
  char rp[12];
  if (sipParam(first, "rport", rp, sizeof(rp))) {
    out.rport = true;
    if (rp[0]) out.rportValue = (int32_t)strtol(rp, nullptr, 10);
  }
  sipParam(first, "received", out.received, sizeof(out.received));
  return out.host[0] && out.transport[0];
}

bool sipNormalizeTarget(const char *input, const char *defaultDomain, char *out, size_t cap) {
  char clean[128];
  size_t n = 0;
  for (const char *p = input; *p; ++p) {
    unsigned char c = (unsigned char)*p;
    if (isspace(c)) continue;
    if (c < 0x21 || c > 0x7e || c == '<' || c == '>' || c == '"') return false;
    if (n + 1 >= sizeof(clean)) return false;
    clean[n++] = (char)c;
  }
  clean[n] = 0;
  if (!n) return false;
  int w;
  if (!strncasecmp(clean, "sip:", 4) || !strncasecmp(clean, "sips:", 5)) {
    SipUri u;
    if (!parseSipUri(clean, u)) return false;
    w = snprintf(out, cap, "%s", clean);
  } else if (strchr(clean, '@')) {
    const char *at = strchr(clean, '@');
    if (at == clean || !at[1]) return false;
    w = snprintf(out, cap, "sip:%s", clean);
  } else {
    if (!defaultDomain || !defaultDomain[0]) return false;
    w = snprintf(out, cap, "sip:%s@%s", clean, defaultDomain);
  }
  return w > 0 && (size_t)w < cap;
}

bool sipSameAddress(const char *a, const char *b, const char *defaultDomain) {
  char na[160], nb[160];
  if (!a || !b || !sipNormalizeTarget(a, defaultDomain, na, sizeof(na)) ||
      !sipNormalizeTarget(b, defaultDomain, nb, sizeof(nb)))
    return false;
  SipUri ua, ub;
  if (!parseSipUri(na, ua) || !parseSipUri(nb, ub)) return false;
  return ua.user[0] && !strcasecmp(ua.user, ub.user) && !strcasecmp(ua.host, ub.host);
}

void sipShortAddress(const char *uri, char *out, size_t cap) {
  if (!cap) return;
  SipUri u;
  if (uri && parseSipUri(uri, u)) {
    if (u.user[0]) snprintf(out, cap, "%s@%s", u.user, u.host);
    else snprintf(out, cap, "%s", u.host);
    return;
  }
  snprintf(out, cap, "%s", uri ? uri : "");
}

// ================================================================ building
SipWriter::SipWriter(char *buf, size_t cap) : buf_(buf), cap_(cap) {
  if (cap_) buf_[0] = 0;
}

void SipWriter::put(const char *s, size_t n) {
  if (!ok_) return;
  if (len_ + n >= cap_) {
    ok_ = false;
    return;
  }
  memcpy(buf_ + len_, s, n);
  len_ += n;
  buf_[len_] = 0;
}

void SipWriter::requestLine(const char *method, const char *uri) {
  headerf(nullptr, "%s %s SIP/2.0", method, uri);
}

void SipWriter::statusLine(int code, const char *reason) {
  headerf(nullptr, "SIP/2.0 %d %s", code, reason ? reason : sipReasonPhrase(code));
}

void SipWriter::header(const char *name, const char *value) {
  put(name, strlen(name));
  put(": ", 2);
  put(value, strlen(value));
  put("\r\n", 2);
}

void SipWriter::headerf(const char *name, const char *fmt, ...) {
  if (!ok_) return;
  if (name) {
    put(name, strlen(name));
    put(": ", 2);
    if (!ok_) return;
  }
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf_ + len_, cap_ - len_, fmt, ap);
  va_end(ap);
  if (n < 0 || len_ + (size_t)n >= cap_) {
    ok_ = false;
    return;
  }
  len_ += (size_t)n;
  put("\r\n", 2);
}

size_t SipWriter::finish(const char *contentType, const char *body, size_t bodyLen) {
  if (body && bodyLen && contentType) header("Content-Type", contentType);
  headerf("Content-Length", "%u", (unsigned)(body ? bodyLen : 0));
  put("\r\n", 2);
  if (body && bodyLen) put(body, bodyLen);
  return ok_ ? len_ : 0;
}

const char *sipReasonPhrase(int code) {
  switch (code) {
  case 100: return "Trying";
  case 180: return "Ringing";
  case 181: return "Call Is Being Forwarded";
  case 182: return "Queued";
  case 183: return "Session Progress";
  case 200: return "OK";
  case 202: return "Accepted";
  case 400: return "Bad Request";
  case 401: return "Unauthorized";
  case 403: return "Forbidden";
  case 404: return "Not Found";
  case 405: return "Method Not Allowed";
  case 407: return "Proxy Authentication Required";
  case 408: return "Request Timeout";
  case 415: return "Unsupported Media Type";
  case 480: return "Temporarily Unavailable";
  case 481: return "Call/Transaction Does Not Exist";
  case 486: return "Busy Here";
  case 487: return "Request Terminated";
  case 488: return "Not Acceptable Here";
  case 491: return "Request Pending";
  case 500: return "Server Internal Error";
  case 501: return "Not Implemented";
  case 503: return "Service Unavailable";
  case 504: return "Server Time-out";
  case 600: return "Busy Everywhere";
  case 603: return "Decline";
  case 604: return "Does Not Exist Anywhere";
  case 606: return "Not Acceptable";
  default: return code < 200 ? "Progress" : code < 300 ? "OK" : "Error";
  }
}

const char *sipFailureText(int code) {
  switch (code) {
  case 401:
  case 407: return "Wrong username or password";
  case 403: return "Forbidden: check the account";
  case 404:
  case 604: return "User not found";
  case 408: return "No answer";
  case 480: return "Unavailable";
  case 486:
  case 600: return "Busy";
  case 487: return "Call cancelled";
  case 488:
  case 606: return "Media refused: set Media encryption to None in Linphone";
  case 503: return "Service unavailable";
  case 603: return "Declined";
  default:
    if (code >= 500 && code < 600) return "Server error";
    return "Call failed";
  }
}

void sipRandomHex(uint32_t (*rng)(void *), void *ctx, char *out, size_t n) {
  static const char kHex[] = "0123456789abcdef";
  uint32_t r = 0;
  for (size_t i = 0; i < n; ++i) {
    if (i % 8 == 0) r = rng(ctx);
    out[i] = kHex[r & 15];
    r >>= 4;
  }
  out[n] = 0;
}

void sipNewBranch(uint32_t (*rng)(void *), void *ctx, char out[24]) {
  memcpy(out, "z9hG4bK", 7);
  sipRandomHex(rng, ctx, out + 7, 16);
}

} // namespace oslogic
