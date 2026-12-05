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
//   kTableRowMarker / kTableHeadMarker  a table row on one line (head = its
//                         first cell is a <th>), cells separated by kCellMarker
//   kFieldMarker  "<n>"   text field n of the form table (forms sink only)
// A link whose anchor holds only a picture gets no [n]: the picture carries it.
// Inside a table row, paragraphs and line breaks become spaces so the row stays
// on one line; a nested table ends the row.
#pragma once
#include <stddef.h>

namespace oslogic {

constexpr char kHeadingMarker1 = '\x01'; // h1/h2 line prefix
constexpr char kHeadingMarker2 = '\x02'; // h3..h6 line prefix
constexpr char kImageMarker = '\x03';
constexpr char kQuoteMarker = '\x04';
constexpr char kRuleMarker = '\x05';
constexpr char kCaptionMarker = '\x06';
constexpr char kTableRowMarker = '\x07';
constexpr char kTableHeadMarker = '\x08';
constexpr char kFieldMarker = '\x1E';
constexpr char kCellMarker = '\x1F';

inline bool isHtmlMarker(char c) {
  return (c >= kHeadingMarker1 && c <= kTableHeadMarker) || c == kFieldMarker || c == kCellMarker;
}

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

enum class HtmlFieldKind : unsigned char { Text, Hidden, Submit };

struct HtmlField {
  int form;          // index of its form (from 1)
  HtmlFieldKind kind;
  const char *name;  // entity-decoded, may be empty
  const char *value; // initial value (checked boxes, selected option, hidden values, button value)
  const char *hint;  // placeholder / aria-label / title for text fields
};

// Forms (rich mode). form() is called at each <form>, field() for each text
// field, hidden value, checked box, selected option and named submit button.
// Only GET forms get kFieldMarker lines (their text fields can be shown and
// submitted as a URL); password and file inputs are never reported.
struct HtmlFormSink {
  bool (*form)(void *ctx, int index, const char *action, bool post);
  bool (*field)(void *ctx, int index, const HtmlField &f);
  void *ctx;
};

// Writes NUL-terminated text into out (cap bytes). Returns bytes written.
// Output is already sanitised to the Montserrat glyph set.
size_t htmlToText(const char *html, size_t len, char *out, size_t cap, HtmlLinkSink *links,
                  HtmlImageSink *images = nullptr, HtmlFormSink *forms = nullptr);

// GET form submission: action without its query and fragment, then
// ?name=value&... encoded as application/x-www-form-urlencoded (space = '+').
// Pairs with an empty name are left out. False when the result doesn't fit.
bool formGetUrl(const char *action, const char *const *names, const char *const *values, int n, char *out,
                size_t cap);
// Decode a single entity body (without & and ;) into UTF-8; returns bytes or 0.
size_t decodeEntity(const char *name, size_t nameLen, char *out);

} // namespace oslogic
