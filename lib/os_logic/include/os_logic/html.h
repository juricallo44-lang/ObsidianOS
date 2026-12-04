// HTML -> readable text. Strips script/style/nav/header/footer/head, decodes
// entities, keeps headings (prefixed with marker bytes) and list bullets, and
// numbers links as [n] with their URLs collected in a table.
#pragma once
#include <stddef.h>

namespace oslogic {

constexpr char kHeadingMarker1 = '\x01'; // h1/h2 line prefix
constexpr char kHeadingMarker2 = '\x02'; // h3..h6 line prefix

struct HtmlLinkSink {
  // called for each numbered link; return false to stop collecting
  bool (*add)(void *ctx, int index, const char *href);
  void *ctx;
};

// Writes NUL-terminated text into out (cap bytes). Returns bytes written.
// Output is already sanitised to the Montserrat glyph set.
size_t htmlToText(const char *html, size_t len, char *out, size_t cap, HtmlLinkSink *links);
// Decode a single entity body (without & and ;) into UTF-8; returns bytes or 0.
size_t decodeEntity(const char *name, size_t nameLen, char *out);

} // namespace oslogic
