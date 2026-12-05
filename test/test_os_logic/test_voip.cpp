// Unity tests for the SIP/VoIP logic in lib/os_logic: MD5 and digest auth,
// SIP parse/build, SDP, RTP/RTCP/STUN, G.711 A-law, jitter buffer, PLC and
// the 8 <-> 16 kHz resamplers. Run from test_main.cpp's runAll().
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "os_logic/os_logic.h"

using namespace oslogic;

// ---------------------------------------------------------------- MD5 / digest
static void test_md5_vectors() {
  char h[33];
  md5Hex("", 0, h);
  TEST_ASSERT_EQUAL_STRING("d41d8cd98f00b204e9800998ecf8427e", h);
  md5Hex("abc", 3, h);
  TEST_ASSERT_EQUAL_STRING("900150983cd24fb0d6963f7d28e17f72", h);
  const char *fox = "The quick brown fox jumps over the lazy dog";
  md5Hex(fox, strlen(fox), h);
  TEST_ASSERT_EQUAL_STRING("9e107d9d372bb6826bd81d3542a419d6", h);
  // 80 bytes: crosses a block boundary, incremental update in odd pieces
  const char *digits = "12345678901234567890123456789012345678901234567890123456789012345678901234567890";
  Md5 m;
  m.init();
  m.update(digits, 7);
  m.update(digits + 7, 60);
  m.update(digits + 67, 13);
  uint8_t d[16];
  m.final(d);
  char hx[33];
  for (int i = 0; i < 16; ++i) snprintf(hx + i * 2, 3, "%02x", d[i]);
  TEST_ASSERT_EQUAL_STRING("57edf4a22be3c955ac49da2e2107b67a", hx);
}

static void test_digest_rfc2617() {
  // RFC 2617 section 3.5 example
  char resp[33];
  digestResponse("Mufasa", "testrealm@host.com", "Circle Of Life", "GET", "/dir/index.html",
                 "dcd98b7102dd2f0e8b11d0f600bfb0c093", "00000001", "0a4f113b", "auth", resp);
  TEST_ASSERT_EQUAL_STRING("6629fae49393a05397450978507c4ef1", resp);

  DigestChallenge ch;
  TEST_ASSERT_TRUE(parseDigestChallenge("Digest realm=\"testrealm@host.com\",\r\n qop=\"auth,auth-int\", "
                                        "nonce=\"dcd98b7102dd2f0e8b11d0f600bfb0c093\", "
                                        "opaque=\"5ccc069c403ebaf9f0171e9517f40e41\"",
                                        ch));
  TEST_ASSERT_EQUAL_STRING("testrealm@host.com", ch.realm);
  TEST_ASSERT_TRUE(ch.qopAuth);
  TEST_ASSERT_EQUAL_STRING("5ccc069c403ebaf9f0171e9517f40e41", ch.opaque);
  char auth[512];
  size_t n = buildDigestAuthorization(ch, "Mufasa", "Circle Of Life", "GET", "/dir/index.html", 1, "0a4f113b", auth,
                                      sizeof(auth));
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_NOT_NULL(strstr(auth, "response=\"6629fae49393a05397450978507c4ef1\""));
  TEST_ASSERT_NOT_NULL(strstr(auth, "qop=auth, nc=00000001, cnonce=\"0a4f113b\""));
  TEST_ASSERT_NOT_NULL(strstr(auth, "opaque=\"5ccc069c403ebaf9f0171e9517f40e41\""));
  TEST_ASSERT_NULL(strstr(auth, "Circle Of Life")); // the password never appears
  TEST_ASSERT_EQUAL(0u, buildDigestAuthorization(ch, "Mufasa", "x", "GET", "/", 1, "c", auth, 40));

  // no qop (RFC 2069 style) and unsupported schemes / algorithms
  TEST_ASSERT_TRUE(parseDigestChallenge("Digest realm=\"r\", nonce=\"n\", algorithm=MD5", ch));
  TEST_ASSERT_FALSE(ch.qopAuth);
  digestResponse("u", "r", "p", "REGISTER", "sip:r", "n", "", "", nullptr, resp);
  char ha1[33], ha2[33], expect[33], tmp[128];
  md5Hex("u:r:p", 5, ha1);
  md5Hex("REGISTER:sip:r", 14, ha2);
  int l = snprintf(tmp, sizeof(tmp), "%s:n:%s", ha1, ha2);
  md5Hex(tmp, (size_t)l, expect);
  TEST_ASSERT_EQUAL_STRING(expect, resp);
  TEST_ASSERT_FALSE(parseDigestChallenge("Digest realm=\"r\", nonce=\"n\", algorithm=SHA-256", ch));
  TEST_ASSERT_FALSE(parseDigestChallenge("Basic realm=\"r\"", ch));
  TEST_ASSERT_FALSE(parseDigestChallenge("Digest realm=\"r\"", ch)); // no nonce
}

// ---------------------------------------------------------------- SIP parse / build
static void test_sip_parse_request() {
  char buf[1024];
  const char *msg = "INVITE sip:bob@example.com SIP/2.0\r\n"
                    "Via: SIP/2.0/UDP 10.0.0.5:5062;branch=z9hG4bK776asdhds;rport\r\n"
                    "v: SIP/2.0/UDP proxy.example.com;branch=z9hG4bKnashds8;received=1.2.3.4, SIP/2.0/TCP p2\r\n"
                    "Max-Forwards: 70\r\n"
                    "To: Bob <sip:bob@example.com>\r\n"
                    "f: \"Alice A\" <sip:alice@example.com>;tag=1928301774\r\n"
                    "i: a84b4c76e66710\r\n"
                    "CSeq: 314159 INVITE\r\n"
                    "Subject: long\r\n"
                    "  folded   \r\n"
                    "\tline\r\n"
                    "Contact: <sip:alice@10.0.0.5:5062;transport=udp>\r\n"
                    "Content-Type: application/sdp\r\n"
                    "l: 4\r\n"
                    "\r\n"
                    "abcdXYZ";
  size_t len = strlen(msg);
  memcpy(buf, msg, len);
  SipMessage m;
  TEST_ASSERT_TRUE(m.parse(buf, len));
  TEST_ASSERT_TRUE(m.isRequest());
  TEST_ASSERT_EQUAL_STRING("INVITE", m.method());
  TEST_ASSERT_EQUAL_STRING("sip:bob@example.com", m.uri());
  TEST_ASSERT_EQUAL(2, m.headerCount("Via"));
  TEST_ASSERT_EQUAL(0, strncmp(m.header("via", 1), "SIP/2.0/UDP proxy.example.com", 29));
  TEST_ASSERT_EQUAL_STRING("long folded line", m.header("Subject"));
  TEST_ASSERT_EQUAL_STRING("a84b4c76e66710", m.callId());
  uint32_t cs = 0;
  char meth[16];
  TEST_ASSERT_TRUE(m.cseq(cs, meth, sizeof(meth)));
  TEST_ASSERT_EQUAL_UINT32(314159, cs);
  TEST_ASSERT_EQUAL_STRING("INVITE", meth);
  TEST_ASSERT_EQUAL(4u, m.bodyLen());
  TEST_ASSERT_EQUAL_STRING("abcd", m.body());

  char v[96];
  TEST_ASSERT_TRUE(sipParam(m.header("From"), "tag", v, sizeof(v)));
  TEST_ASSERT_EQUAL_STRING("1928301774", v);
  TEST_ASSERT_FALSE(sipParam(m.header("To"), "tag", v, sizeof(v)));
  TEST_ASSERT_TRUE(sipDisplayName(m.header("From"), v, sizeof(v)));
  TEST_ASSERT_EQUAL_STRING("Alice A", v);
  TEST_ASSERT_TRUE(sipUriOf(m.header("Contact"), v, sizeof(v)));
  TEST_ASSERT_EQUAL_STRING("sip:alice@10.0.0.5:5062;transport=udp", v);
  // a URI parameter inside <> is not a header parameter
  TEST_ASSERT_FALSE(sipParam(m.header("Contact"), "transport", v, sizeof(v)));

  SipVia via;
  TEST_ASSERT_TRUE(parseVia(m.header("Via"), via));
  TEST_ASSERT_EQUAL_STRING("UDP", via.transport);
  TEST_ASSERT_EQUAL_STRING("10.0.0.5", via.host);
  TEST_ASSERT_EQUAL(5062, via.port);
  TEST_ASSERT_EQUAL_STRING("z9hG4bK776asdhds", via.branch);
  TEST_ASSERT_TRUE(via.rport);
  TEST_ASSERT_EQUAL(-1, via.rportValue);
  TEST_ASSERT_TRUE(parseVia(m.header("Via", 1), via)); // first value of a comma list
  TEST_ASSERT_EQUAL_STRING("proxy.example.com", via.host);
  TEST_ASSERT_EQUAL(0, via.port);
  TEST_ASSERT_EQUAL_STRING("1.2.3.4", via.received);
  TEST_ASSERT_FALSE(via.rport);

  // malformed
  char bad[64];
  strcpy(bad, "INVITE sip:x SIP/3.0\r\n\r\n");
  TEST_ASSERT_FALSE(m.parse(bad, strlen(bad)));
  strcpy(bad, "SIP/2.0 99 Nope\r\n\r\n");
  TEST_ASSERT_FALSE(m.parse(bad, strlen(bad)));
  strcpy(bad, "SIP/2.0 200 OK\r\nl: 10\r\n\r\nshort");
  TEST_ASSERT_FALSE(m.parse(bad, strlen(bad))); // truncated body
}

static void test_sip_parse_response() {
  char buf[1024];
  const char *msg = "SIP/2.0 401 Unauthorized\r\n"
                    "Via: SIP/2.0/UDP 192.168.1.9:5060;branch=z9hG4bKabc;rport=40123;received=203.0.113.7\r\n"
                    "From: <sip:me@sip.linphone.org>;tag=aa\r\n"
                    "To: <sip:me@sip.linphone.org>;tag=bb\r\n"
                    "Call-ID: c1\r\n"
                    "CSeq: 1 REGISTER\r\n"
                    "WWW-Authenticate: Digest realm=\"sip.linphone.org\", nonce=\"n1\", opaque=\"+GNywA==\", "
                    "algorithm=SHA-256, qop=\"auth\"\r\n"
                    "WWW-Authenticate: Digest realm=\"sip.linphone.org\", nonce=\"n2\", opaque=\"+GNywA==\", "
                    "algorithm=MD5, qop=\"auth\"\r\n"
                    "Content-Length: 0\r\n\r\n";
  size_t len = strlen(msg);
  memcpy(buf, msg, len);
  SipMessage m;
  TEST_ASSERT_TRUE(m.parse(buf, len));
  TEST_ASSERT_FALSE(m.isRequest());
  TEST_ASSERT_EQUAL(401, m.status());
  TEST_ASSERT_EQUAL_STRING("Unauthorized", m.reason());
  TEST_ASSERT_EQUAL(2, m.headerCount("WWW-Authenticate"));
  DigestChallenge ch;
  TEST_ASSERT_FALSE(parseDigestChallenge(m.header("WWW-Authenticate", 0), ch));
  TEST_ASSERT_TRUE(parseDigestChallenge(m.header("WWW-Authenticate", 1), ch));
  TEST_ASSERT_EQUAL_STRING("n2", ch.nonce);
  SipVia via;
  TEST_ASSERT_TRUE(parseVia(m.header("Via"), via));
  TEST_ASSERT_EQUAL(40123, via.rportValue);
  TEST_ASSERT_EQUAL_STRING("203.0.113.7", via.received);
  TEST_ASSERT_EQUAL(0u, m.bodyLen());
}

static void test_sip_build_and_frame() {
  char out[600];
  SipWriter w(out, sizeof(out));
  w.requestLine("REGISTER", "sip:sip.linphone.org");
  w.headerf("Via", "SIP/2.0/UDP %s:%u;branch=%s;rport", "10.0.0.2", 5060u, "z9hG4bK1");
  w.header("Max-Forwards", "70");
  w.headerf("CSeq", "%u REGISTER", 7u);
  size_t n = w.finish();
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL(0, strncmp(out, "REGISTER sip:sip.linphone.org SIP/2.0\r\nVia: SIP/2.0/UDP 10.0.0.2:5060;", 70));
  TEST_ASSERT_EQUAL_STRING("Content-Length: 0\r\n\r\n", out + n - 21);

  SipWriter r(out, sizeof(out));
  r.statusLine(200);
  r.header("Call-ID", "x");
  const char *body = "v=0\r\n";
  n = r.finish("application/sdp", body, strlen(body));
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL(0, strncmp(out, "SIP/2.0 200 OK\r\n", 16));
  // two messages back to back in a stream: framing finds the first one
  char stream[1300];
  memcpy(stream, out, n);
  memcpy(stream + n, out, n);
  TEST_ASSERT_EQUAL((int)n, sipFrameLength(stream, 2 * n, 4096));
  TEST_ASSERT_EQUAL(0, sipFrameLength(stream, n - 1, 4096)); // body incomplete
  TEST_ASSERT_EQUAL(0, sipFrameLength(stream, 10, 4096));    // headers incomplete
  TEST_ASSERT_EQUAL(-1, sipFrameLength(stream, 2 * n, 20));  // larger than allowed
  SipMessage m;
  stream[n] = 0;
  TEST_ASSERT_TRUE(m.parse(stream, n));
  TEST_ASSERT_EQUAL_STRING("v=0\r\n", m.body());
  TEST_ASSERT_EQUAL_STRING("application/sdp", m.header("c"));

  char small[20];
  SipWriter o(small, sizeof(small));
  o.requestLine("REGISTER", "sip:sip.linphone.org");
  TEST_ASSERT_FALSE(o.ok());
  TEST_ASSERT_EQUAL(0u, o.finish());

  // branch / tag generators
  uint32_t seed = 1;
  auto rng = [](void *c) -> uint32_t {
    uint32_t &s = *static_cast<uint32_t *>(c);
    s = s * 1664525u + 1013904223u;
    return s;
  };
  char b1[24], b2[24];
  sipNewBranch(rng, &seed, b1);
  sipNewBranch(rng, &seed, b2);
  TEST_ASSERT_EQUAL(0, strncmp(b1, "z9hG4bK", 7));
  TEST_ASSERT_EQUAL(23u, strlen(b1));
  TEST_ASSERT_NOT_EQUAL(0, strcmp(b1, b2));

  TEST_ASSERT_EQUAL_STRING("Busy", sipFailureText(486));
  TEST_ASSERT_EQUAL_STRING("Declined", sipFailureText(603));
  TEST_ASSERT_EQUAL_STRING("No answer", sipFailureText(408));
  TEST_ASSERT_EQUAL_STRING("Busy Here", sipReasonPhrase(486));
}

static void test_sip_uri_and_targets() {
  SipUri u;
  TEST_ASSERT_TRUE(parseSipUri("sip:alice@sip.linphone.org:5070;transport=tcp", u));
  TEST_ASSERT_EQUAL_STRING("alice", u.user);
  TEST_ASSERT_EQUAL_STRING("sip.linphone.org", u.host);
  TEST_ASSERT_EQUAL(5070, u.port);
  TEST_ASSERT_EQUAL_STRING("tcp", u.transport);
  TEST_ASSERT_TRUE(parseSipUri("sips:sip.example.org", u));
  TEST_ASSERT_EQUAL_STRING("", u.user);
  TEST_ASSERT_EQUAL(0, u.port);
  TEST_ASSERT_TRUE(parseSipUri("sip:bob:secret@[2001:db8::1]:5060", u));
  TEST_ASSERT_EQUAL_STRING("bob", u.user);
  TEST_ASSERT_EQUAL_STRING("2001:db8::1", u.host);
  TEST_ASSERT_FALSE(parseSipUri("tel:+15551234", u));

  char out[128];
  TEST_ASSERT_TRUE(sipNormalizeTarget(" alice ", "sip.linphone.org", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("sip:alice@sip.linphone.org", out);
  TEST_ASSERT_TRUE(sipNormalizeTarget("bob@example.com", "sip.linphone.org", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("sip:bob@example.com", out);
  TEST_ASSERT_TRUE(sipNormalizeTarget("sip:carol@x.org", "sip.linphone.org", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("sip:carol@x.org", out);
  TEST_ASSERT_FALSE(sipNormalizeTarget("", "sip.linphone.org", out, sizeof(out)));
  TEST_ASSERT_FALSE(sipNormalizeTarget("a<b", "sip.linphone.org", out, sizeof(out)));
  TEST_ASSERT_FALSE(sipNormalizeTarget("@x", "d", out, sizeof(out)));
  TEST_ASSERT_FALSE(sipNormalizeTarget("alice", "", out, sizeof(out)));
}

// ---------------------------------------------------------------- SDP
static void test_sdp_parse_offer() {
  const char *sdp = "v=0\r\n"
                    "o=alice 1234 678 IN IP4 192.168.1.20\r\n"
                    "s=Talk\r\n"
                    "c=IN IP4 192.168.1.20\r\n"
                    "t=0 0\r\n"
                    "a=rtcp-xr:rcvr-rtt=all:10000\r\n"
                    "m=audio 7078 RTP/AVP 96 97 98 0 8 101 99\r\n"
                    "a=rtpmap:96 opus/48000/2\r\n"
                    "a=rtpmap:97 speex/16000\r\n"
                    "a=rtpmap:98 speex/8000\r\n"
                    "a=rtpmap:101 telephone-event/8000\r\n"
                    "a=rtpmap:99 telephone-event/48000\r\n"
                    "a=rtcp:7079\r\n"
                    "a=zrtp-hash:1.10 abcdef\r\n"
                    "m=video 9078 RTP/AVP 96\r\n"
                    "c=IN IP4 10.9.9.9\r\n"
                    "a=sendonly\r\n";
  SdpAudio a;
  TEST_ASSERT_TRUE(parseSdp(sdp, strlen(sdp), a));
  TEST_ASSERT_EQUAL_STRING("192.168.1.20", a.addr);
  TEST_ASSERT_EQUAL(7078, a.port);
  TEST_ASSERT_EQUAL(7079, a.rtcpPort);
  TEST_ASSERT_EQUAL(7, a.payloadCount);
  TEST_ASSERT_EQUAL(101, a.telephoneEventPt);
  TEST_ASSERT_TRUE(a.hasZrtp);
  TEST_ASSERT_FALSE(a.secureProfile);
  TEST_ASSERT_EQUAL(SdpDirection::SendRecv, a.direction); // video's attribute does not leak
  TEST_ASSERT_EQUAL(0, sdpChooseG711(a));

  const char *ans = "v=0\no=- 1 1 IN IP4 0.0.0.0\ns=-\nc=IN IP4 1.1.1.1\nt=0 0\n"
                    "m=audio 4000 RTP/AVP 8 0\nc=IN IP4 203.0.113.5\na=ptime:20\na=recvonly\n";
  TEST_ASSERT_TRUE(parseSdp(ans, strlen(ans), a));
  TEST_ASSERT_EQUAL_STRING("203.0.113.5", a.addr); // media-level c= wins
  TEST_ASSERT_EQUAL(8, sdpChooseG711(a));
  TEST_ASSERT_EQUAL(20, a.ptime);
  TEST_ASSERT_EQUAL(-1, a.telephoneEventPt);
  TEST_ASSERT_EQUAL(SdpDirection::RecvOnly, a.direction);

  const char *srtp = "v=0\r\nc=IN IP4 1.2.3.4\r\nm=audio 5004 RTP/SAVP 0\r\n"
                     "a=crypto:1 AES_CM_128_HMAC_SHA1_80 inline:abc\r\n";
  TEST_ASSERT_TRUE(parseSdp(srtp, strlen(srtp), a));
  TEST_ASSERT_TRUE(a.secureProfile);
  TEST_ASSERT_TRUE(a.hasCrypto);

  const char *opusOnly = "v=0\r\nc=IN IP4 1.2.3.4\r\nm=audio 5004 RTP/AVP 96\r\n";
  TEST_ASSERT_TRUE(parseSdp(opusOnly, strlen(opusOnly), a));
  TEST_ASSERT_EQUAL(-1, sdpChooseG711(a));

  const char *noAudio = "v=0\r\nc=IN IP4 1.2.3.4\r\nm=audio 0 RTP/AVP 0\r\n";
  TEST_ASSERT_FALSE(parseSdp(noAudio, strlen(noAudio), a)); // port 0 = stream refused
}

static void test_sdp_build_roundtrip() {
  char out[512];
  const int pts[] = {0, 8};
  size_t n = buildSdp(out, sizeof(out), "198.51.100.4", 40000, 42, 2, pts, 2, 101);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_NOT_NULL(strstr(out, "m=audio 40000 RTP/AVP 0 8 101\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(out, "a=rtpmap:8 PCMA/8000\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(out, "a=fmtp:101 0-15\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(out, "a=ptime:20\r\n"));
  SdpAudio a;
  TEST_ASSERT_TRUE(parseSdp(out, n, a));
  TEST_ASSERT_EQUAL_STRING("198.51.100.4", a.addr);
  TEST_ASSERT_EQUAL(40000, a.port);
  TEST_ASSERT_EQUAL(3, a.payloadCount);
  TEST_ASSERT_EQUAL(101, a.telephoneEventPt);
  TEST_ASSERT_EQUAL(0, sdpChooseG711(a));
  const int one[] = {8};
  n = buildSdp(out, sizeof(out), "1.2.3.4", 4000, 1, 1, one, 1, -1, SdpDirection::Inactive);
  TEST_ASSERT_NOT_NULL(strstr(out, "m=audio 4000 RTP/AVP 8\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(out, "a=inactive\r\n"));
  TEST_ASSERT_EQUAL(0u, buildSdp(out, 40, "1.2.3.4", 4000, 1, 1, one, 1, -1));
}

// ---------------------------------------------------------------- RTP / RTCP / STUN / A-law
static void test_rtp_header() {
  RtpHeader h = {true, 0, 0xABCD, 0x01020304u, 0xDEADBEEFu};
  uint8_t p[32];
  TEST_ASSERT_EQUAL(12u, rtpPack(h, p));
  const uint8_t expect[12] = {0x80, 0x80, 0xAB, 0xCD, 0x01, 0x02, 0x03, 0x04, 0xDE, 0xAD, 0xBE, 0xEF};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, p, 12);
  for (int i = 0; i < 4; ++i) p[12 + i] = (uint8_t)(0x10 + i);
  RtpHeader r;
  size_t off, len;
  TEST_ASSERT_TRUE(rtpParse(p, 16, r, off, len));
  TEST_ASSERT_TRUE(r.marker);
  TEST_ASSERT_EQUAL(0, r.payloadType);
  TEST_ASSERT_EQUAL_HEX16(0xABCD, r.seq);
  TEST_ASSERT_EQUAL_HEX32(0x01020304u, r.timestamp);
  TEST_ASSERT_EQUAL_HEX32(0xDEADBEEFu, r.ssrc);
  TEST_ASSERT_EQUAL(12u, off);
  TEST_ASSERT_EQUAL(4u, len);

  // one CSRC, a one-word extension and 2 bytes of padding
  uint8_t q[40] = {0xB1, 8, 0, 1, 0, 0, 0, 160, 0, 0, 0, 9, 0, 0, 0, 7, 0xBE, 0xDE, 0, 1, 1, 2, 3, 4,
                   0xAA, 0xBB, 0xCC, 0, 2};
  TEST_ASSERT_TRUE(rtpParse(q, 29, r, off, len));
  TEST_ASSERT_EQUAL(8, r.payloadType);
  TEST_ASSERT_EQUAL(24u, off);
  TEST_ASSERT_EQUAL(3u, len);
  TEST_ASSERT_EQUAL_HEX8(0xAA, q[off]);

  TEST_ASSERT_FALSE(rtpParse(p, 11, r, off, len)); // short
  uint8_t rtcp[8] = {0x80, 200, 0, 1, 0, 0, 0, 1};
  TEST_ASSERT_FALSE(rtpParse(rtcp, 8, r, off, len)); // RTCP is not RTP
  uint8_t stun[20] = {0x00, 0x01, 0, 0, 0x21, 0x12, 0xA4, 0x42};
  TEST_ASSERT_FALSE(rtpParse(stun, 20, r, off, len));
  TEST_ASSERT_TRUE(stunIsMessage(stun, 20));

  uint8_t ev[4];
  TEST_ASSERT_EQUAL(4u, dtmfEventPayload((uint8_t)dtmfEventCode('#'), true, 10, 800, ev));
  const uint8_t evx[4] = {11, 0x8A, 0x03, 0x20};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(evx, ev, 4);
  TEST_ASSERT_EQUAL(10, dtmfEventCode('*'));
  TEST_ASSERT_EQUAL(15, dtmfEventCode('D'));
  TEST_ASSERT_EQUAL(-1, dtmfEventCode('x'));
}

static void test_alaw() {
  TEST_ASSERT_EQUAL_HEX8(0xD5, alawEncode(0));
  TEST_ASSERT_EQUAL_INT16(8, alawDecode(0xD5));
  TEST_ASSERT_EQUAL_INT16(-8, alawDecode(0x55));
  TEST_ASSERT_EQUAL_INT16(32256, alawDecode(alawEncode(32767)));
  TEST_ASSERT_EQUAL_INT16(-32256, alawDecode(alawEncode(-32768)));
  for (int x = -32768; x <= 32767; x += 89) {
    int d = alawDecode(alawEncode((int16_t)x)) - x;
    if (d < 0) d = -d;
    int ax = x < 0 ? -x : x;
    TEST_ASSERT_TRUE_MESSAGE(d <= ax / 16 + 16, "A-law error too large");
  }
  for (int a = 0; a < 256; ++a) TEST_ASSERT_EQUAL_HEX8(a, alawEncode(alawDecode((uint8_t)a)));
}

static void test_rtcp() {
  uint8_t out[128];
  RtcpReportBlock b = {0x11223344u, 25, 3, 70000, 12, 0xAABBCCDDu, 65536};
  size_t n = rtcpBuildReport(out, sizeof(out), 0xCAFEF00Du, true, 0x0102030405060708ull, 160000, 50, 8000, &b,
                             "esp@obsidian");
  TEST_ASSERT_EQUAL(0u, n % 4);
  TEST_ASSERT_EQUAL(0x81, out[0]); // V=2, RC=1
  TEST_ASSERT_EQUAL(200, out[1]);
  TEST_ASSERT_EQUAL(12, out[3]); // (52 / 4) - 1
  TEST_ASSERT_TRUE(rtcpIsPacket(out, n));
  uint32_t ssrc = 0, mid = 0;
  TEST_ASSERT_TRUE(rtcpParseSr(out, n, ssrc, mid));
  TEST_ASSERT_EQUAL_HEX32(0xCAFEF00Du, ssrc);
  TEST_ASSERT_EQUAL_HEX32(0x03040506u, mid);
  TEST_ASSERT_EQUAL(202, out[53]);  // SDES follows the SR
  TEST_ASSERT_EQUAL(1, out[60]);    // CNAME item
  TEST_ASSERT_EQUAL(12, out[61]);
  TEST_ASSERT_EQUAL(0, memcmp(out + 62, "esp@obsidian", 12));
  size_t rr = rtcpBuildReport(out, sizeof(out), 1, false, 0, 0, 0, 0, nullptr, "x");
  TEST_ASSERT_EQUAL(201, out[1]);
  TEST_ASSERT_EQUAL(0u, rr % 4);
  TEST_ASSERT_FALSE(rtcpParseSr(out, rr, ssrc, mid));
  TEST_ASSERT_EQUAL(0u, rtcpBuildReport(out, 20, 1, true, 0, 0, 0, 0, &b, "x"));
}

static void test_stun_rfc5769() {
  // RFC 5769 section 2.2: IPv4 response, XOR-MAPPED-ADDRESS 192.0.2.1:32853
  const uint8_t resp[] = {0x01, 0x01, 0x00, 0x3c, 0x21, 0x12, 0xa4, 0x42, 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34,
                          0xd6, 0x86, 0xfa, 0x87, 0xdf, 0xae, 0x80, 0x22, 0x00, 0x0b, 0x74, 0x65, 0x73, 0x74,
                          0x20, 0x76, 0x65, 0x63, 0x74, 0x6f, 0x72, 0x20, 0x00, 0x20, 0x00, 0x08, 0x00, 0x01,
                          0xa1, 0x47, 0xe1, 0x12, 0xa6, 0x43, 0x00, 0x08, 0x00, 0x14, 0x2b, 0x91, 0xf5, 0x99,
                          0xfd, 0x9e, 0x90, 0xc3, 0x8c, 0x74, 0x89, 0xf9, 0x2a, 0xf9, 0xba, 0x53, 0xf0, 0x6b,
                          0xe7, 0xd7, 0x80, 0x28, 0x00, 0x04, 0xc0, 0x7d, 0x4c, 0x96};
  const uint8_t tx[12] = {0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86, 0xfa, 0x87, 0xdf, 0xae};
  uint32_t ip = 0;
  uint16_t port = 0;
  TEST_ASSERT_TRUE(stunParseBindingResponse(resp, sizeof(resp), tx, ip, port));
  TEST_ASSERT_EQUAL_HEX32(0xC0000201u, ip);
  TEST_ASSERT_EQUAL(32853, port);
  uint8_t other[12];
  memcpy(other, tx, 12);
  other[0] ^= 1;
  TEST_ASSERT_FALSE(stunParseBindingResponse(resp, sizeof(resp), other, ip, port)); // not our transaction
  TEST_ASSERT_FALSE(stunParseBindingResponse(resp, 40, tx, ip, port));               // truncated
  uint8_t req[20];
  TEST_ASSERT_EQUAL(20u, stunBindingRequest(tx, req));
  const uint8_t head[8] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xa4, 0x42};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(head, req, 8);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(tx, req + 8, 12);
}

// ---------------------------------------------------------------- jitter buffer
static void fillFrame(uint8_t *f, uint8_t v) { memset(f, v, JitterBuffer::kFrame); }

static void test_jitter_ordering() {
  JitterBuffer jb;
  uint8_t f[160], out[160];
  const int order[] = {0, 2, 1, 4, 3};
  for (int i = 0; i < 5; ++i) {
    fillFrame(f, (uint8_t)(10 + order[i]));
    TEST_ASSERT_EQUAL(JitterBuffer::Push::Ok, jb.push((uint32_t)(1000 + order[i] * 160), f, 160, 100));
  }
  int next = 0;
  for (int k = 0; k < 10 && next < 5; ++k) {
    JitterBuffer::Pop r = jb.pop(out);
    if (r == JitterBuffer::Pop::Buffering) continue;
    TEST_ASSERT_EQUAL(JitterBuffer::Pop::Frame, r);
    TEST_ASSERT_EQUAL_UINT8(10 + next, out[0]);
    TEST_ASSERT_EQUAL_UINT8(10 + next, out[159]);
    ++next;
  }
  TEST_ASSERT_EQUAL(5, next);
  TEST_ASSERT_EQUAL_UINT32(0, jb.stats().lost);

  // 10 ms packets (80 samples) fill one 20 ms frame together
  jb.reset();
  uint8_t half[80];
  memset(half, 7, 80);
  for (int i = 0; i < 6; ++i) jb.push((uint32_t)(i * 80), half, 80, (uint32_t)(i * 10));
  JitterBuffer::Pop r;
  while ((r = jb.pop(out)) == JitterBuffer::Pop::Buffering) {
  }
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Frame, r);
  TEST_ASSERT_EQUAL_UINT8(7, out[100]);
}

static void test_jitter_loss_late_duplicate() {
  JitterBuffer jb;
  uint8_t f[160], out[160];
  auto send = [&](int seq) {
    fillFrame(f, (uint8_t)seq);
    return jb.push((uint32_t)(seq * 160), f, 160, (uint32_t)(seq * 20));
  };
  send(0);
  send(1);
  TEST_ASSERT_EQUAL(JitterBuffer::Push::Duplicate, send(1));
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Frame, jb.pop(out)); // depth 2 >= target 2
  TEST_ASSERT_EQUAL_UINT8(0, out[0]);
  send(2);
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Frame, jb.pop(out));
  TEST_ASSERT_EQUAL_UINT8(1, out[0]);
  // frame 3 is lost, 4 arrives
  send(4);
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Frame, jb.pop(out));
  TEST_ASSERT_EQUAL_UINT8(2, out[0]);
  send(5);
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Lost, jb.pop(out));
  TEST_ASSERT_EQUAL(JitterBuffer::Push::Late, send(3)); // after its playout time
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Frame, jb.pop(out));
  TEST_ASSERT_EQUAL_UINT8(4, out[0]);
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Frame, jb.pop(out));
  TEST_ASSERT_EQUAL_UINT8(5, out[0]);
  TEST_ASSERT_EQUAL_UINT32(1, jb.stats().lost);
  TEST_ASSERT_EQUAL_UINT32(1, jb.stats().late);
  TEST_ASSERT_EQUAL_UINT32(1, jb.stats().duplicate);
  // underrun: nothing queued -> Lost, then it rebuffers
  TEST_ASSERT_EQUAL(JitterBuffer::Pop::Lost, jb.pop(out));
  TEST_ASSERT_EQUAL_UINT32(1, jb.stats().underruns);
  TEST_ASSERT_FALSE(jb.playing());
  // a timestamp jump far ahead restarts the stream
  TEST_ASSERT_EQUAL(JitterBuffer::Push::Reset, send(500));
}

static void test_jitter_adaptive() {
  JitterBuffer jb;
  uint8_t f[160], out[160];
  fillFrame(f, 1);
  for (int i = 0; i < 200; ++i) {
    jb.push((uint32_t)(i * 160), f, 160, (uint32_t)(i * 20));
    jb.pop(out);
  }
  TEST_ASSERT_EQUAL(JitterBuffer::kMinTarget, jb.targetFrames()); // steady network: 40 ms
  TEST_ASSERT_EQUAL_UINT32(0, jb.jitterSamples());

  JitterBuffer j2;
  for (int i = 0; i < 300; ++i) {
    // arrivals wobble by up to +/- 40 ms
    int wob = ((i * 37) % 9 - 4) * 10;
    j2.push((uint32_t)(i * 160), f, 160, (uint32_t)(1000 + i * 20 + wob));
  }
  TEST_ASSERT_TRUE(j2.jitterSamples() > 100);
  TEST_ASSERT_TRUE(j2.targetFrames() > JitterBuffer::kMinTarget);
  TEST_ASSERT_TRUE(j2.targetFrames() <= JitterBuffer::kMaxTarget);
}

// ---------------------------------------------------------------- PLC
static void test_plc() {
  Plc plc;
  int16_t fr[160];
  const double w = 2 * 3.14159265358979 * 160.0 / 8000.0; // 160 Hz: 50-sample period
  int t = 0;
  for (int k = 0; k < 4; ++k) {
    for (int i = 0; i < 160; ++i, ++t) fr[i] = (int16_t)(8000 * sin(w * t));
    plc.good(fr);
  }
  int16_t c[160];
  plc.conceal(c);
  // the first 10 ms continue the waveform closely
  double err = 0, ref = 0;
  for (int i = 0; i < 80; ++i) {
    double e = 8000 * sin(w * (t + i));
    err += (c[i] - e) * (c[i] - e);
    ref += e * e;
  }
  TEST_ASSERT_TRUE(err < ref * 0.01);
  TEST_ASSERT_EQUAL(1, plc.lostRun());
  for (int k = 0; k < 3; ++k) plc.conceal(c);
  for (int i = 0; i < 160; ++i) TEST_ASSERT_EQUAL_INT16(0, c[i]); // silent after 60 ms
  for (int i = 0; i < 160; ++i) fr[i] = 1000;
  plc.good(fr);
  TEST_ASSERT_EQUAL(0, plc.lostRun());
  TEST_ASSERT_TRUE(fr[0] < 100);       // faded in from the (silent) concealment
  TEST_ASSERT_EQUAL_INT16(1000, fr[40]); // untouched after the cross-fade
}

// ---------------------------------------------------------------- resampling
static double toneAmplitude(const int16_t *x, int n, double freq, double rate) {
  double re = 0, im = 0;
  for (int i = 0; i < n; ++i) {
    re += x[i] * cos(2 * 3.14159265358979 * freq * i / rate);
    im += x[i] * sin(2 * 3.14159265358979 * freq * i / rate);
  }
  return 2 * sqrt(re * re + im * im) / n;
}

static void test_resample_up() {
  Upsampler2x up;
  int16_t in[160], out[320];
  for (int i = 0; i < 160; ++i) in[i] = 1000;
  up.process(in, 160, out);
  TEST_ASSERT_INT16_WITHIN(2, 1000, out[300]); // DC gain 1 after the 8-sample delay
  TEST_ASSERT_INT16_WITHIN(2, 1000, out[301]);
  up.reset();
  int16_t big[800];
  int16_t o2[1600];
  for (int i = 0; i < 800; ++i) big[i] = (int16_t)(10000 * sin(2 * 3.14159265358979 * 1000.0 * i / 8000.0));
  up.process(big, 800, o2);
  double sig = toneAmplitude(o2 + 160, 1280, 1000, 16000);
  double image = toneAmplitude(o2 + 160, 1280, 7000, 16000);
  TEST_ASSERT_DOUBLE_WITHIN(500, 10000, sig);
  TEST_ASSERT_TRUE(image < sig * 0.05); // spectral image at 8k - 1k suppressed
}

static void test_resample_down() {
  Downsampler2x dn;
  int16_t in[320], out[160];
  for (int i = 0; i < 320; ++i) in[i] = -2000;
  dn.process(in, 320, out);
  TEST_ASSERT_INT16_WITHIN(2, -2000, out[150]);
  dn.reset();
  int16_t a[1600], o[800];
  for (int i = 0; i < 1600; ++i) a[i] = (int16_t)(10000 * sin(2 * 3.14159265358979 * 1000.0 * i / 16000.0));
  dn.process(a, 1600, o);
  TEST_ASSERT_DOUBLE_WITHIN(500, 10000, toneAmplitude(o + 80, 640, 1000, 8000));
  for (int i = 0; i < 1600; ++i) a[i] = (int16_t)(10000 * sin(2 * 3.14159265358979 * 7000.0 * i / 16000.0));
  dn.reset();
  dn.process(a, 1600, o);
  // 7 kHz would alias to 1 kHz at 8 kHz: it must be filtered out first
  TEST_ASSERT_TRUE(toneAmplitude(o + 80, 640, 1000, 8000) < 300);
}

static void test_sip_same_address() {
  const char *dom = "sip.linphone.org";
  TEST_ASSERT_TRUE(sipSameAddress("alice", "sip:alice@sip.linphone.org", dom));
  TEST_ASSERT_TRUE(sipSameAddress("Alice@SIP.linphone.org", "sip:alice@sip.linphone.org:5060;transport=tcp", dom));
  TEST_ASSERT_TRUE(sipSameAddress("sips:bob@example.org", "bob@example.org", dom));
  TEST_ASSERT_FALSE(sipSameAddress("alice", "sip:alice@example.org", dom));
  TEST_ASSERT_FALSE(sipSameAddress("alice", "sip:alicia@sip.linphone.org", dom));
  TEST_ASSERT_FALSE(sipSameAddress("", "sip:alice@sip.linphone.org", dom));
  TEST_ASSERT_FALSE(sipSameAddress("alice", "sip:alice@sip.linphone.org", ""));
  char out[64];
  sipShortAddress("sip:alice@sip.linphone.org;transport=tls", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("alice@sip.linphone.org", out);
  sipShortAddress("not a uri", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("not a uri", out);
  sipShortAddress("sip:alice@sip.linphone.org", out, 8);
  TEST_ASSERT_EQUAL_STRING("alice@s", out);
}

void runVoipTests() {
  RUN_TEST(test_md5_vectors);
  RUN_TEST(test_digest_rfc2617);
  RUN_TEST(test_sip_parse_request);
  RUN_TEST(test_sip_parse_response);
  RUN_TEST(test_sip_build_and_frame);
  RUN_TEST(test_sip_uri_and_targets);
  RUN_TEST(test_sip_same_address);
  RUN_TEST(test_sdp_parse_offer);
  RUN_TEST(test_sdp_build_roundtrip);
  RUN_TEST(test_rtp_header);
  RUN_TEST(test_alaw);
  RUN_TEST(test_rtcp);
  RUN_TEST(test_stun_rfc5769);
  RUN_TEST(test_jitter_ordering);
  RUN_TEST(test_jitter_loss_late_duplicate);
  RUN_TEST(test_jitter_adaptive);
  RUN_TEST(test_plc);
  RUN_TEST(test_resample_up);
  RUN_TEST(test_resample_down);
}
