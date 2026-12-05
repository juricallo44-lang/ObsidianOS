// QR reader tests (os_logic/qr.h): codes from LVGL's generator are drawn into a
// 320x240 "camera frame" (scaled, rotated, in perspective, unevenly lit and
// noisy) and must decode back to their text.
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include "os_logic/qr.h"
#include "qr_codes.h"

using namespace oslogic;

namespace {
constexpr int kW = 320, kH = 240;

struct Code {
  const char *const *rows;
  int size;
  const char *text;
};

const Code kCodes[] = {
    {kQrV1, 21, "OBSIDIAN"},
    {kQrWifi, 29, "WIFI:T:WPA;S:Home Net;P:pa\\;ss word;;"},
    {kQrUrl, 25, "https://example.com/obsidian"},
    {kQrNum, 25, "31415926535897932384"},
    {kQrAlnum, 25, "HELLO OBSIDIAN 2026"},
    {kQrV7, 45, "Camera node test, version seven"},
    {kQrCard, 49, "MECARD:N:Doe,Jane;TEL:+355691234567;EMAIL:jane@example.com;NOTE:Met at the camera node workshop;;"},
    {kQrBig, 57,
     "The quick brown fox jumps over the lazy dog. 0123456789 The quick brown fox jumps over the lazy dog again, and "
     "again!"},
};

struct View {
  double modulePx; // size of one module
  double angleDeg;
  double kx, ky;   // perspective
  double cx, cy;   // where the code's center lands
  int noise;       // +/- gray levels
};

uint32_t s_seed = 99;
int noise(int amp) {
  if (!amp) return 0;
  s_seed = s_seed * 1664525u + 1013904223u;
  return (int)((s_seed >> 16) % (uint32_t)(2 * amp + 1)) - amp;
}

bool moduleAt(const Code &c, const uint8_t *flips, double mx, double my) {
  int x = (int)floor(mx), y = (int)floor(my);
  if (x < 0 || y < 0 || x >= c.size || y >= c.size) return false; // quiet zone
  bool d = c.rows[y][x] == '#';
  if (flips && flips[y * c.size + x]) d = !d;
  return d;
}

// Draws the code with 2x2 supersampling (a soft edge, as a camera sees it).
void render(const Code &c, const View &v, uint8_t *img, const uint8_t *flips = nullptr) {
  double a = v.angleDeg * M_PI / 180.0, ca = cos(a), sa = sin(a);
  for (int py = 0; py < kH; ++py)
    for (int px = 0; px < kW; ++px) {
      int darkHits = 0;
      for (int sy = 0; sy < 2; ++sy)
        for (int sx = 0; sx < 2; ++sx) {
          double u = px + 0.25 + 0.5 * sx - v.cx, w = py + 0.25 + 0.5 * sy - v.cy;
          double den = 1 - v.kx * u - v.ky * w; // undo the perspective divide
          double X = u / den, Y = w / den;
          double rx = (ca * X + sa * Y) / v.modulePx, ry = (-sa * X + ca * Y) / v.modulePx;
          if (moduleAt(c, flips, rx + c.size / 2.0, ry + c.size / 2.0)) ++darkHits;
        }
      int light = 200 + (px * 50) / kW - 25; // uneven lighting across the frame
      int g = light - darkHits * (light - 45) / 4 + noise(v.noise);
      img[py * kW + px] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
    }
}

uint8_t *s_img = nullptr;
void *s_work = nullptr;

void prepare() {
  if (!s_img) s_img = static_cast<uint8_t *>(malloc(kW * kH));
  if (!s_work) s_work = malloc(qrWorkSize(kW, kH));
}

bool decodeView(const Code &c, const View &v, QrResult &r, const uint8_t *flips = nullptr) {
  prepare();
  render(c, v, s_img, flips);
  return qrDecode(s_img, kW, kH, s_work, qrWorkSize(kW, kH), r);
}
} // namespace

static void test_qr_straight() {
  for (const Code &c : kCodes) {
    View v{200.0 / c.size < 3.4 ? 3.4 : 200.0 / c.size, 0, 0, 0, kW / 2.0, kH / 2.0, 12};
    QrResult r;
    TEST_ASSERT_TRUE_MESSAGE(decodeView(c, v, r), c.text);
    TEST_ASSERT_EQUAL_STRING(c.text, r.text);
    TEST_ASSERT_EQUAL(strlen(c.text), r.len);
    TEST_ASSERT_EQUAL((c.size - 17) / 4, r.version);
  }
  QrResult r;
  View v{6, 0, 0, 0, 160, 120, 0};
  decodeView(kCodes[1], v, r);
  TEST_ASSERT_EQUAL('M', r.ecLevel);
  decodeView(kCodes[3], v, r);
  TEST_ASSERT_EQUAL('H', r.ecLevel);
  decodeView(kCodes[4], v, r);
  TEST_ASSERT_EQUAL('Q', r.ecLevel);
  decodeView(kCodes[2], v, r);
  TEST_ASSERT_EQUAL('L', r.ecLevel);
}

static void test_qr_rotated_and_tilted() {
  const double angles[] = {90, 180, 270, 25, -40};
  for (double ang : angles) {
    View v{5.5, ang, 0, 0, 160, 120, 10};
    QrResult r;
    TEST_ASSERT_TRUE_MESSAGE(decodeView(kCodes[1], v, r), "rotated Wi-Fi code");
    TEST_ASSERT_EQUAL_STRING(kCodes[1].text, r.text);
  }
  // perspective: the code held at an angle to the camera, off center
  View p{5.0, 10, 0.0012, -0.0008, 170, 115, 10};
  QrResult r;
  TEST_ASSERT_TRUE(decodeView(kCodes[2], p, r));
  TEST_ASSERT_EQUAL_STRING(kCodes[2].text, r.text);
  View p7{3.8, -8, -0.0010, 0.0009, 160, 120, 8};
  TEST_ASSERT_TRUE(decodeView(kCodes[5], p7, r));
  TEST_ASSERT_EQUAL_STRING(kCodes[5].text, r.text);
  TEST_ASSERT_EQUAL(7, r.version);
  View p7b{3.6, -30, -0.0012, -0.0006, 160, 120, 8}; // the far corner about a third smaller
  TEST_ASSERT_TRUE(decodeView(kCodes[5], p7b, r));
  TEST_ASSERT_EQUAL_STRING(kCodes[5].text, r.text);
  View pc{3.6, 5, 0.0008, 0.0006, 160, 120, 8};
  TEST_ASSERT_TRUE(decodeView(kCodes[6], pc, r));
  TEST_ASSERT_EQUAL_STRING(kCodes[6].text, r.text);
}

static void test_qr_error_correction() {
  // flip data modules (away from the finder patterns): Reed-Solomon repairs them
  const Code &c = kCodes[3]; // version 2-H: 28 EC codewords, up to 14 byte errors
  uint8_t flips[25 * 25] = {0};
  const int pos[][2] = {{10, 10}, {12, 14}, {15, 9}, {9, 20}, {20, 12}, {13, 22}, {22, 22}, {11, 17}};
  for (auto &p : pos) flips[p[1] * c.size + p[0]] = 1;
  View v{6, 0, 0, 0, 160, 120, 6};
  QrResult r;
  TEST_ASSERT_TRUE(decodeView(c, v, r, flips));
  TEST_ASSERT_EQUAL_STRING(c.text, r.text);
  TEST_ASSERT_TRUE(r.corrected > 0);
  // a version-10 code (8 blocks) with damage spread over several blocks
  const Code &b = kCodes[7];
  static uint8_t f2[57 * 57];
  memset(f2, 0, sizeof(f2));
  for (int i = 0; i < 40; ++i) {
    int x = 10 + (i * 7) % 37, y = 10 + (i * 11) % 37;
    if (x == 28 || y == 28 || x == 6 || y == 6) continue; // keep the alignment and timing lines
    f2[y * 57 + x] = 1;
  }
  View vb{4.0, 0, 0, 0, 160, 120, 4};
  TEST_ASSERT_TRUE(decodeView(b, vb, r, f2));
  TEST_ASSERT_EQUAL_STRING(b.text, r.text);
  TEST_ASSERT_TRUE(r.corrected > 0);
}

static void test_qr_nothing_to_read() {
  prepare();
  for (int i = 0; i < kW * kH; ++i) s_img[i] = (uint8_t)(128 + noise(60));
  QrResult r;
  TEST_ASSERT_FALSE(qrDecode(s_img, kW, kH, s_work, qrWorkSize(kW, kH), r));
  TEST_ASSERT_EQUAL(0, r.len);
  TEST_ASSERT_EQUAL(0, r.text[0]);
  // too little scratch memory, too small a frame, no frame
  View v{6, 0, 0, 0, 160, 120, 0};
  render(kCodes[1], v, s_img);
  TEST_ASSERT_FALSE(qrDecode(s_img, kW, kH, s_work, qrWorkSize(kW, kH) - 1, r));
  TEST_ASSERT_FALSE(qrDecode(s_img, 20, 20, s_work, qrWorkSize(kW, kH), r));
  TEST_ASSERT_FALSE(qrDecode(nullptr, kW, kH, s_work, qrWorkSize(kW, kH), r));
  TEST_ASSERT_EQUAL(0u, qrWorkSize(0, 5));
  // too small to resolve: about 1.5 pixels per module
  View tiny{1.5, 0, 0, 0, 160, 120, 0};
  TEST_ASSERT_FALSE(decodeView(kCodes[7], tiny, r));
}

static void test_qr_content() {
  TEST_ASSERT_EQUAL(QrKind::Wifi, qrClassify("WIFI:S:x;;"));
  TEST_ASSERT_EQUAL(QrKind::Wifi, qrClassify("wifi:S:x;;"));
  TEST_ASSERT_EQUAL(QrKind::Url, qrClassify("https://example.com/a?b=c"));
  TEST_ASSERT_EQUAL(QrKind::Url, qrClassify("HTTP://EXAMPLE.COM"));
  TEST_ASSERT_EQUAL(QrKind::Text, qrClassify("https://example.com and more words"));
  TEST_ASSERT_EQUAL(QrKind::Contact, qrClassify("MECARD:N:A;;"));
  TEST_ASSERT_EQUAL(QrKind::Contact, qrClassify("BEGIN:VCARD\nFN:A\nEND:VCARD"));
  TEST_ASSERT_EQUAL(QrKind::Text, qrClassify("hello"));
  TEST_ASSERT_EQUAL(QrKind::Text, qrClassify(nullptr));

  QrWifi w;
  TEST_ASSERT_TRUE(qrParseWifi("WIFI:T:WPA;S:Home Net;P:pa\\;ss word;;", w));
  TEST_ASSERT_EQUAL_STRING("Home Net", w.ssid);
  TEST_ASSERT_EQUAL_STRING("pa;ss word", w.pass);
  TEST_ASSERT_EQUAL_STRING("WPA", w.security);
  TEST_ASSERT_FALSE(w.hidden);
  TEST_ASSERT_TRUE(qrParseWifi("WIFI:S:Cafe\\:5G;T:nopass;P:ignored;H:true;;", w));
  TEST_ASSERT_EQUAL_STRING("Cafe:5G", w.ssid);
  TEST_ASSERT_EQUAL_STRING("", w.pass);
  TEST_ASSERT_TRUE(w.hidden);
  TEST_ASSERT_FALSE(qrParseWifi("WIFI:T:WPA;P:x;;", w)); // no network name
  TEST_ASSERT_FALSE(qrParseWifi("https://x", w));

  QrContact c;
  TEST_ASSERT_TRUE(qrParseContact(kCodes[6].text, c));
  TEST_ASSERT_EQUAL_STRING("Jane Doe", c.name);
  TEST_ASSERT_EQUAL_STRING("+355691234567", c.phone);
  TEST_ASSERT_EQUAL_STRING("jane@example.com", c.email);
  TEST_ASSERT_EQUAL_STRING("Met at the camera node workshop", c.note);
  TEST_ASSERT_TRUE(qrParseContact("BEGIN:VCARD\r\nVERSION:3.0\r\nN:Smith;Ana;;;\r\nTEL;TYPE=CELL:+1 555 0100\r\n"
                                  "EMAIL:ana@example.org\r\nEND:VCARD",
                                  c));
  TEST_ASSERT_EQUAL_STRING("Ana Smith", c.name);
  TEST_ASSERT_EQUAL_STRING("+1 555 0100", c.phone);
  TEST_ASSERT_EQUAL_STRING("ana@example.org", c.email);
  TEST_ASSERT_TRUE(qrParseContact("BEGIN:VCARD\nFN:Bob Builder\nN:Builder;Bob\nEND:VCARD", c));
  TEST_ASSERT_EQUAL_STRING("Bob Builder", c.name); // FN wins over N
  TEST_ASSERT_FALSE(qrParseContact("MECARD:NOTE:only a note;;", c));
  TEST_ASSERT_FALSE(qrParseContact("hello", c));
}

void runQrTests() {
  RUN_TEST(test_qr_straight);
  RUN_TEST(test_qr_rotated_and_tilted);
  RUN_TEST(test_qr_error_correction);
  RUN_TEST(test_qr_nothing_to_read);
  RUN_TEST(test_qr_content);
}
