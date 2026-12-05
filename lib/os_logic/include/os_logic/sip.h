// SIP (RFC 3261) message parsing and building, MD5 and HTTP digest
// authentication (RFC 2617 / RFC 8760 MD5 variant), and small helpers for the
// header grammar SipService needs: Via, CSeq, tags, URIs.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

// ---- MD5 (RFC 1321)
struct Md5 {
  uint32_t a, b, c, d;
  uint64_t total;
  uint8_t buf[64];
  size_t used;
  void init();
  void update(const void *data, size_t len);
  void final(uint8_t out[16]);
};
void md5Hex(const void *data, size_t len, char out[33]);

// ---- digest authentication
struct DigestChallenge {
  char realm[96];
  char nonce[160];
  char opaque[160];
  char algorithm[16]; // "" or "MD5"
  bool qopAuth;       // server offered qop=auth
  bool stale;
};
// Parses one WWW-Authenticate / Proxy-Authenticate value ("Digest realm=..").
// Returns false for non-Digest schemes or algorithms other than MD5.
bool parseDigestChallenge(const char *value, DigestChallenge &out);
// response = MD5(HA1:nonce[:nc:cnonce:qop]:HA2); qop is nullptr or "auth".
void digestResponse(const char *user, const char *realm, const char *password, const char *method, const char *uri,
                    const char *nonce, const char *nc, const char *cnonce, const char *qop, char out[33]);
// Builds the Authorization / Proxy-Authorization header value. nc counts the
// requests sent with this nonce (1, 2, ...). Returns the length, 0 on overflow.
size_t buildDigestAuthorization(const DigestChallenge &ch, const char *user, const char *password,
                                const char *method, const char *uri, uint32_t nc, const char *cnonce, char *out,
                                size_t cap);

// ---- message parsing (in place)
struct SipHeader {
  const char *name;
  const char *value;
};

class SipMessage {
public:
  static constexpr int kMaxHeaders = 48;

  // Parses buf[0..len) in place (header folding is unfolded, names and values
  // are NUL-terminated inside buf). buf must have room for one extra byte.
  bool parse(char *buf, size_t len);

  bool isRequest() const { return request_; }
  const char *method() const { return method_; } // requests
  const char *uri() const { return uri_; }       // requests
  int status() const { return status_; }         // responses
  const char *reason() const { return reason_; } // responses

  // n-th header with this name (case-insensitive, compact forms accepted)
  const char *header(const char *name, int n = 0) const;
  int headerCount(const char *name) const;
  int count() const { return count_; }
  const SipHeader &at(int i) const { return headers_[i]; }

  const char *body() const { return body_; }
  size_t bodyLen() const { return bodyLen_; }

  // convenience
  bool cseq(uint32_t &num, char *method, size_t cap) const;
  const char *callId() const { return header("Call-ID"); }

private:
  bool request_ = false;
  const char *method_ = "";
  const char *uri_ = "";
  int status_ = 0;
  const char *reason_ = "";
  SipHeader headers_[kMaxHeaders];
  int count_ = 0;
  const char *body_ = nullptr;
  size_t bodyLen_ = 0;
};

// Length of the first complete message in a stream buffer (TCP/TLS framing):
// > 0 complete message length, 0 incomplete, -1 malformed or too large.
int sipFrameLength(const char *buf, size_t len, size_t maxLen);

// ---- header value helpers
// ";name=value" parameter outside any <...>; a flag parameter yields "".
bool sipParam(const char *value, const char *name, char *out, size_t cap);
// The URI of a name-addr ("Bob" <sip:bob@x>;tag=1) or addr-spec value.
bool sipUriOf(const char *value, char *out, size_t cap);
// Display name of a name-addr, without quotes ("" if none).
bool sipDisplayName(const char *value, char *out, size_t cap);
// First element of a comma-separated header value (quotes respected).
bool sipFirstValue(const char *value, char *out, size_t cap);

struct SipUri {
  char user[64];
  char host[96];
  uint16_t port; // 0 = not given
  char transport[8];
};
// "sip:user@host:port;transport=tcp" (also "sips:"); user may be empty.
bool parseSipUri(const char *uri, SipUri &out);

struct SipVia {
  char transport[8]; // UDP / TCP / TLS
  char host[96];
  uint16_t port;
  char branch[96];
  bool rport;
  int32_t rportValue; // -1 if not set
  char received[48];
};
bool parseVia(const char *value, SipVia &out);

// Turns what a user typed ("alice", "alice@sip.example.org", "sip:alice@x")
// into a SIP URI, using defaultDomain when no host is given.
bool sipNormalizeTarget(const char *input, const char *defaultDomain, char *out, size_t cap);
// Same user and host after normalising both (scheme, port and parameters ignored,
// case-insensitive): matches a contact's "alice" against "sip:alice@sip.linphone.org".
bool sipSameAddress(const char *a, const char *b, const char *defaultDomain);
// "sip:alice@example.org;transport=tcp" -> "alice@example.org" (for display)
void sipShortAddress(const char *uri, char *out, size_t cap);

// ---- building
class SipWriter {
public:
  SipWriter(char *buf, size_t cap);
  void requestLine(const char *method, const char *uri);
  void statusLine(int code, const char *reason = nullptr);
  void header(const char *name, const char *value);
  void headerf(const char *name, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
  // Adds Content-Type (if a body is given) and Content-Length, the blank
  // line and the body. Returns the total length, 0 on overflow.
  size_t finish(const char *contentType = nullptr, const char *body = nullptr, size_t bodyLen = 0);
  bool ok() const { return ok_; }

private:
  void put(const char *s, size_t n);
  char *buf_;
  size_t cap_, len_ = 0;
  bool ok_ = true;
};

const char *sipReasonPhrase(int code);
// Short human-readable text for a final failure response ("Busy", ...).
const char *sipFailureText(int code);

// Random lowercase-hex token of n characters (n < cap) from a 32-bit RNG.
void sipRandomHex(uint32_t (*rng)(void *), void *ctx, char *out, size_t n);
// "z9hG4bK" + 16 random hex characters
void sipNewBranch(uint32_t (*rng)(void *), void *ctx, char out[24]);

} // namespace oslogic
