#include "os_logic/html.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "os_logic/misc.h"

namespace oslogic {
namespace {
size_t utf8Encode(unsigned cp, char *o) {
  if (cp < 0x80) {
    o[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    o[0] = (char)(0xC0 | (cp >> 6));
    o[1] = (char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    o[0] = (char)(0xE0 | (cp >> 12));
    o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    o[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
  }
  o[0] = (char)(0xF0 | (cp >> 18));
  o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  o[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
  o[3] = (char)(0x80 | (cp & 0x3F));
  return 4;
}

struct Writer {
  char *buf;
  size_t cap;
  size_t n = 0;
  bool lastSpace = true;
  int newlines = 2;
  void raw(char c) {
    if (n + 1 < cap) buf[n++] = c;
  }
  void text(const char *s, size_t len) {
    for (size_t i = 0; i < len; ++i) {
      char c = s[i];
      if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
        if (!lastSpace) {
          raw(' ');
          lastSpace = true;
        }
        continue;
      }
      raw(c);
      lastSpace = false;
      newlines = 0;
    }
  }
  void newline(int want) {
    // trim trailing space
    while (n > 0 && buf[n - 1] == ' ') --n;
    while (newlines < want) {
      raw('\n');
      ++newlines;
    }
    lastSpace = true;
  }
};

bool tagIs(const char *tag, size_t tl, const char *name) { return strlen(name) == tl && !strncasecmp(tag, name, tl); }

bool findAttr(const char *s, const char *end, const char *attr, const char *&val, size_t &vlen) {
  size_t al = strlen(attr);
  for (const char *p = s; p + al < end; ++p) {
    if (!strncasecmp(p, attr, al) && (p == s || isspace((unsigned char)p[-1]))) {
      const char *q = p + al;
      while (q < end && isspace((unsigned char)*q)) ++q;
      if (q >= end || *q != '=') continue;
      ++q;
      while (q < end && isspace((unsigned char)*q)) ++q;
      char quote = 0;
      if (q < end && (*q == '"' || *q == '\'')) quote = *q++;
      const char *v = q;
      while (q < end && (quote ? *q != quote : !isspace((unsigned char)*q) && *q != '>')) ++q;
      val = v;
      vlen = (size_t)(q - v);
      return true;
    }
  }
  return false;
}
} // namespace

size_t decodeEntity(const char *name, size_t nl, char *out) {
  if (nl >= 2 && name[0] == '#') {
    unsigned cp = (name[1] == 'x' || name[1] == 'X') ? (unsigned)strtoul(name + 2, nullptr, 16)
                                                     : (unsigned)strtoul(name + 1, nullptr, 10);
    if (cp == 0 || cp > 0x10FFFF) return 0;
    return utf8Encode(cp, out);
  }
  static const struct {
    const char *n;
    unsigned cp;
  } kEnt[] = {{"amp", '&'},      {"lt", '<'},       {"gt", '>'},       {"quot", '"'},     {"apos", '\''},
              {"nbsp", 0xA0},    {"deg", 0xB0},     {"bull", 0x2022},  {"middot", 0xB7},  {"hellip", 0x2026},
              {"mdash", 0x2014}, {"ndash", 0x2013}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201C},
              {"rdquo", 0x201D}, {"copy", 0xA9},    {"reg", 0xAE},     {"trade", 0x2122}, {"euro", 0x20AC},
              {"pound", 0xA3},   {"times", 0xD7},   {"divide", 0xF7},  {"laquo", 0xAB},   {"raquo", 0xBB},
              {"rarr", 0x2192},  {"larr", 0x2190},  {"eacute", 0xE9},  {"egrave", 0xE8},  {"agrave", 0xE0},
              {"ccedil", 0xE7},  {"uuml", 0xFC},    {"ouml", 0xF6},    {"auml", 0xE4},    {"szlig", 0xDF}};
  for (const auto &e : kEnt)
    if (strlen(e.n) == nl && !strncmp(e.n, name, nl)) return utf8Encode(e.cp, out);
  return 0;
}

size_t htmlToText(const char *html, size_t len, char *out, size_t cap, HtmlLinkSink *links) {
  if (!cap) return 0;
  // first pass writes raw UTF-8 into out; sanitised in place at the end
  Writer w{out, cap};
  const char *p = html;
  const char *end = html + len;
  int skipDepth = 0;
  const char *skipTag = nullptr;
  size_t skipTagLen = 0;
  int linkCount = 0;
  bool inPre = false;
  int listDepth = 0;
  bool pendingHeading = false;
  char headingMarker = 0;
  while (p < end && *p) {
    if (*p == '<') {
      if (p + 3 < end && !strncmp(p, "<!--", 4)) {
        const char *c = strstr(p + 4, "-->");
        p = c ? c + 3 : end;
        continue;
      }
      const char *gt = (const char *)memchr(p, '>', (size_t)(end - p));
      if (!gt) break;
      const char *t = p + 1;
      bool closing = false;
      if (*t == '/') {
        closing = true;
        ++t;
      }
      const char *te = t;
      while (te < gt && (isalnum((unsigned char)*te))) ++te;
      size_t tl = (size_t)(te - t);
      if (skipDepth > 0) {
        if (closing && tl == skipTagLen && !strncasecmp(t, skipTag, tl)) {
          --skipDepth;
        } else if (!closing && tl == skipTagLen && !strncasecmp(t, skipTag, tl)) {
          ++skipDepth;
        }
        p = gt + 1;
        continue;
      }
      static const char *const kSkip[] = {"script", "style", "nav", "header", "footer", "head", "noscript", "svg", "form", "iframe", "aside"};
      bool skipped = false;
      if (!closing) {
        for (const char *s : kSkip) {
          if (tagIs(t, tl, s)) {
            if (gt[-1] != '/') {
              skipDepth = 1;
              skipTag = s;
              skipTagLen = tl;
            }
            skipped = true;
            break;
          }
        }
      }
      if (!skipped) {
        if (tagIs(t, tl, "br")) {
          w.newline(1);
          w.newlines = 0;
          w.raw('\n');
          w.newlines = 1;
        } else if (tagIs(t, tl, "p") || tagIs(t, tl, "div") || tagIs(t, tl, "section") || tagIs(t, tl, "article") ||
                   tagIs(t, tl, "blockquote") || tagIs(t, tl, "table") || tagIs(t, tl, "tr") || tagIs(t, tl, "hr")) {
          w.newline(tagIs(t, tl, "tr") ? 1 : 2);
        } else if (tl == 2 && (t[0] == 'h' || t[0] == 'H') && t[1] >= '1' && t[1] <= '6') {
          w.newline(2);
          if (!closing) {
            pendingHeading = true;
            headingMarker = (t[1] <= '2') ? kHeadingMarker1 : kHeadingMarker2;
          }
        } else if (tagIs(t, tl, "ul") || tagIs(t, tl, "ol")) {
          listDepth += closing ? -1 : 1;
          if (listDepth < 0) listDepth = 0;
          w.newline(1);
        } else if (tagIs(t, tl, "li") && !closing) {
          w.newline(1);
          for (int i = 1; i < listDepth; ++i) w.text("  ", 2), w.lastSpace = false;
          const char bullet[] = "\xE2\x80\xA2 ";
          for (size_t i = 0; i < sizeof(bullet) - 1; ++i) w.raw(bullet[i]);
          w.lastSpace = true;
        } else if (tagIs(t, tl, "td") || tagIs(t, tl, "th")) {
          if (!closing) w.text(" ", 1);
        } else if (tagIs(t, tl, "pre")) {
          inPre = !closing;
          w.newline(2);
        } else if (tagIs(t, tl, "a")) {
          if (!closing) {
            const char *href;
            size_t hl;
            if (findAttr(te, gt, "href", href, hl) && hl > 0 && href[0] != '#' && strncasecmp(href, "javascript:", 11)) {
              ++linkCount;
              if (links && links->add) {
                char tmp[300];
                size_t k = 0;
                for (size_t i = 0; i < hl && k < sizeof(tmp) - 1; ++i) {
                  if (href[i] == '&' && i + 4 < hl && !strncmp(href + i, "&amp;", 5)) {
                    tmp[k++] = '&';
                    i += 4;
                  } else {
                    tmp[k++] = href[i];
                  }
                }
                tmp[k] = 0;
                if (!links->add(links->ctx, linkCount, tmp)) links = nullptr;
              }
              w.lastSpace = false;
              char ref[12];
              int rl = snprintf(ref, sizeof(ref), "[%d]", linkCount);
              // reference goes before the anchor text
              for (int i = 0; i < rl; ++i) w.raw(ref[i]);
              w.raw(' ');
              w.lastSpace = true;
              w.newlines = 0;
            }
          }
        }
      }
      p = gt + 1;
      continue;
    }
    if (skipDepth > 0) {
      ++p;
      continue;
    }
    // text run
    const char *runEnd = p;
    while (runEnd < end && *runEnd && *runEnd != '<') ++runEnd;
    while (p < runEnd) {
      if (pendingHeading && !isspace((unsigned char)*p)) {
        w.raw(headingMarker);
        pendingHeading = false;
      }
      if (*p == '&') {
        const char *semi = p + 1;
        while (semi < runEnd && semi - p < 12 && *semi != ';' && !isspace((unsigned char)*semi)) ++semi;
        if (semi < runEnd && *semi == ';') {
          char dec[5];
          size_t dl = decodeEntity(p + 1, (size_t)(semi - p - 1), dec);
          if (dl) {
            if (dl == 2 && (unsigned char)dec[0] == 0xC2 && (unsigned char)dec[1] == 0xA0) w.text(" ", 1);
            else
              for (size_t i = 0; i < dl; ++i) w.raw(dec[i]), w.lastSpace = false, w.newlines = 0;
            p = semi + 1;
            continue;
          }
        }
      }
      if (inPre) {
        w.raw(*p == '\t' ? ' ' : *p);
        w.newlines = (*p == '\n') ? w.newlines + 1 : 0;
        w.lastSpace = (*p == ' ' || *p == '\n');
      } else {
        w.text(p, 1);
      }
      ++p;
    }
  }
  w.newline(1);
  out[w.n < cap ? w.n : cap - 1] = 0;
  // collapse 3+ blank lines and sanitise glyphs (in place: output never grows
  // except for '...' which is bounded by the temporary copy)
  char *tmp = static_cast<char *>(malloc(w.n + 1));
  if (!tmp) return w.n;
  memcpy(tmp, out, w.n + 1);
  // keep heading markers through sanitize: they are < 0x20 control chars, so
  // protect them by mapping them to temporary marker bytes
  for (size_t i = 0; i < w.n; ++i) {
    if (tmp[i] == kHeadingMarker1) tmp[i] = '\x7F';
  }
  size_t n = 0;
  // sanitize drops 0x7F and control chars, so do it segment-wise
  const char *s = tmp;
  while (*s && n + 1 < cap) {
    const char *seg = s;
    while (*s && *s != '\x7F' && *s != kHeadingMarker2) ++s;
    size_t segLen = (size_t)(s - seg);
    char save = tmp[seg - tmp + segLen];
    tmp[seg - tmp + segLen] = 0;
    n += sanitizeText(seg, out + n, cap - n);
    tmp[seg - tmp + segLen] = save;
    if (*s) {
      if (n + 1 < cap) out[n++] = (*s == '\x7F') ? kHeadingMarker1 : kHeadingMarker2;
      out[n] = 0;
      ++s;
    }
  }
  free(tmp);
  // collapse excessive blank lines
  size_t k = 0;
  int nl = 0;
  for (size_t i = 0; i < n; ++i) {
    if (out[i] == '\n') {
      if (++nl > 2) continue;
    } else {
      nl = 0;
    }
    out[k++] = out[i];
  }
  while (k > 0 && (out[k - 1] == '\n' || out[k - 1] == ' ')) --k;
  out[k] = 0;
  return k;
}

} // namespace oslogic
