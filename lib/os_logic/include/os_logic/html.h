// HTML -> readable text. Strips script/style/nav/header/footer/head, decodes
// entities, keeps headings (prefixed with marker bytes) and list bullets, and
// numbers links as [n] with their URLs collected in a table.
//
// Rich mode (an image sink is given, used by the Browser) also keeps the page's
// pictures and block styling as marker lines:
//   kImageMarker  "<n>"   picture n of the image table, on a line of its own
//   kQuoteMarker  text    a paragraph inside <blockquote>
//   kRuleMarker           a horizontal rule (<hr>), on a line of its own
//   kCaptionMarker text   a <figcaption> / <caption> line
// A link whose anchor holds only a picture gets no [n]: the picture carries it.
#pragma once
#include <stddef.h>

namespace oslogic {

constexpr char kHeadingMarker1 = '\x01'; // h1/h2 line prefix
constexpr char kHeadingMarker2 = '\x02'; // h3..h6 line prefix
constexpr char kImageMarker = '\x03';
constexpr char kQuoteMarker = '\x04';
constexpr char kRuleMarker = '\x05';
constexpr char kCaptionMarker = '\x06';

inline bool isHtmlMarker(char c) { return c >= kHeadingMarker1 && c <= kCaptionMarker; }

struct HtmlLinkSink {
  // called for each numbered link; return false to stop collecting
  bool (*add)(void *ctx, int index, const char *href);
  void *ctx;
};

struct HtmlImage {
  const char *src;  // entity-decoded URL (src, else data-src / data-lazy-src / data-original / first srcset entry)
  const char *alt;  // entity-decoded alt text, may be empty
  int link;         // [n] of the enclosing link, 0 when the picture is not a link
  int width;        // width/height attributes in pixels, 0 when absent
  int height;
};

struct HtmlImageSink {
  // called for each picture (index from 1); return false to stop collecting
  bool (*add)(void *ctx, int index, const HtmlImage &img);
  void *ctx;
};

// Writes NUL-terminated text into out (cap bytes). Returns bytes written.
// Output is already sanitised to the Montserrat glyph set.
size_t htmlToText(const char *html, size_t len, char *out, size_t cap, HtmlLinkSink *links,
                  HtmlImageSink *images = nullptr);
// Decode a single entity body (without & and ;) into UTF-8; returns bytes or 0.
size_t decodeEntity(const char *name, size_t nameLen, char *out);

} // namespace oslogic
