// qr — reads QR codes from a grayscale camera frame, and sorts the text of a
// code into the kinds the OS can act on (Wi-Fi, web address, contact, text).
//
// The decoder handles versions 1-10 (up to 57x57 modules, which is what a
// 320x240 frame can resolve), every error-correction level and mask, and the
// numeric, alphanumeric and byte modes (ECI headers are skipped; Kanji shows
// as '?'). It finds the three finder patterns, fits a perspective transform
// (with the bottom-right alignment pattern from version 2 on), samples the
// grid, and corrects errors with Reed-Solomon. Mirrored codes are not read.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

constexpr size_t kQrMaxText = 300; // version 10-L holds 271 bytes

struct QrResult {
  char text[kQrMaxText + 1];
  size_t len;
  int version;
  char ecLevel; // 'L', 'M', 'Q' or 'H'
  int corrected; // codewords Reed-Solomon had to repair
};

// Scratch memory qrDecode needs for a w x h frame.
size_t qrWorkSize(int w, int h);
// gray: w*h bytes, row by row (0 = black). work: qrWorkSize(w, h) bytes.
bool qrDecode(const uint8_t *gray, int w, int h, void *work, size_t workLen, QrResult &out);

// ------------------------------------------------------------ content
enum class QrKind : uint8_t { Text = 0, Url, Wifi, Contact };

struct QrWifi {
  char ssid[33];
  char pass[65];
  char security[8]; // "WPA", "WEP", "nopass" or "" (= WPA when a password is given)
  bool hidden;
};

struct QrContact {
  char name[64];
  char phone[32];
  char email[64];
  char note[128];
};

QrKind qrClassify(const char *text);
// "WIFI:T:WPA;S:name;P:pass;H:true;;" with \ escapes; false if not a Wi-Fi code or the SSID is empty.
bool qrParseWifi(const char *text, QrWifi &out);
// "MECARD:N:..;TEL:..;EMAIL:..;NOTE:..;;" or a vCard (BEGIN:VCARD, FN/N, TEL, EMAIL, NOTE); false if it has no name, phone or email.
bool qrParseContact(const char *text, QrContact &out);

} // namespace oslogic
