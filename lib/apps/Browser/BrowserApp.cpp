#include "BrowserApp.h"

#include <ctype.h>
#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "AppKit.h"
#include "AppManager.h"
#include "NetService.h"
#include "Settings.h"
#include "Storage.h"
#include "SystemState.h"
#include "TimeService.h"
#include "Toast.h"
#include "WebImage.h"
#include "os_logic/html.h"
#include "os_logic/misc.h"

namespace {
constexpr uint32_t kPageCap = 256 * 1024;
constexpr int kHist = 20;
constexpr int kHistoryFile = 50;
constexpr int kMaxLinks = 512;
constexpr size_t kLinkBuf = 32 * 1024;
constexpr int kHomeMax = 40;
constexpr int kJsonRows = 150;
constexpr size_t kJsonPrettyCap = 16 * 1024;
constexpr size_t kParaMax = 1500;
constexpr size_t kRenderBudget = 16 * 1024;
constexpr int kRenderObjs = 40;
constexpr int kMaxImages = 48;
constexpr size_t kImgSrcBuf = 16 * 1024;
constexpr uint32_t kImgFileCap = 768 * 1024;          // largest picture file downloaded
constexpr size_t kImgPageBudget = 3 * 1024 * 1024;    // decoded picture bytes kept per page
constexpr lv_coord_t kImgMaxH = 420;
constexpr lv_coord_t kImgDefaultH = 140;
constexpr uint32_t kImgPollMs = 60;
constexpr const char *kHome = "about:home";
constexpr const char *kBookmarksPath = FS_ROOT "/bookmarks.json";
constexpr const char *kHistoryPath = FS_ROOT "/browser_history.json";

enum class Mode : uint8_t { Home, Loading, Html, Json, Text, Error };

struct JCtx {
  void *app;
  int idx;
  lv_obj_t *head;
  lv_obj_t *body;
  bool open;
};

enum class ImgState : uint8_t { Unused, Off, Queued, Fetching, Decoding, Shown, Failed };

// One picture of the page (index from the HTML image table).
struct WebImg {
  void *app;
  uint32_t srcOff; // 1 + offset into Store::imgSrc, 0 = no usable address
  char alt[100];
  int16_t link;    // [n] it opens, 0 = none
  int16_t aw, ah;  // width/height attributes, 0 = unknown
  ImgState st;
  lv_obj_t *box;   // placeholder, then the picture's frame
  lv_obj_t *lbl;   // placeholder text (nullptr once the picture shows)
  lv_color_t *px;  // decoded RGB565 pixels (PSRAM)
  lv_img_dsc_t dsc;
};

// PSRAM-resident bookkeeping (keeps the app object small)
struct Store {
  char back[kHist][256];
  char fwd[kHist][256];
  uint32_t linkOff[kMaxLinks];
  char homeUrl[kHomeMax][240];
  JCtx jctx[kJsonRows];
  struct HCtx {
    void *app;
    int idx;
  } hctx[kHomeMax];
  WebImg imgs[kMaxImages];
  char imgSrc[kImgSrcBuf];
};

void *psAlloc(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

const char *findNoCase(const char *hay, size_t len, const char *needle) {
  size_t nl = strlen(needle);
  if (nl == 0 || len < nl) return nullptr;
  for (size_t i = 0; i + nl <= len; ++i) {
    size_t k = 0;
    while (k < nl && tolower((unsigned char)hay[i + k]) == tolower((unsigned char)needle[k])) ++k;
    if (k == nl) return hay + i;
  }
  return nullptr;
}

bool looksHtml(const char *b, size_t len) {
  size_t n = len < 4096 ? len : 4096;
  static const char *const kTags[] = {"<html", "<!doctype html", "<head", "<body", "<p>", "<div", "<br", "<h1", "<a "};
  for (const char *t : kTags)
    if (findNoCase(b, n, t)) return true;
  return false;
}

bool looksBinary(const char *b, size_t len) {
  size_t n = len < 1024 ? len : 1024;
  int ctrl = 0;
  for (size_t i = 0; i < n; ++i) {
    unsigned char c = (unsigned char)b[i];
    if (c == 0) return true;
    if (c < 9 || (c > 13 && c < 32)) ++ctrl;
  }
  return n > 0 && ctrl * 10 > (int)n;
}

void hostOf(const char *url, char *out, size_t cap) {
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  size_t n = 0;
  while (p[n] && p[n] != '/' && p[n] != '?' && p[n] != '#' && n + 1 < cap) {
    out[n] = p[n];
    ++n;
  }
  out[n] = 0;
}

// Resolve href against base into out. false for links the browser cannot open.
bool resolveUrl(const char *base, const char *href, char *out, size_t cap) {
  while (*href == ' ') ++href;
  if (!strncasecmp(href, "http://", 7) || !strncasecmp(href, "https://", 8)) {
    strlcpy(out, href, cap);
    return true;
  }
  const char *q = href;
  while (isalpha((unsigned char)*q) || *q == '+' || *q == '-' || *q == '.') ++q;
  if (q > href && *q == ':') return false; // mailto:, tel:, ftp:, javascript:...
  const char *sch = strstr(base, "://");
  if (!sch) return false;
  size_t schemeLen = (size_t)(sch - base);
  if (href[0] == '/' && href[1] == '/') {
    snprintf(out, cap, "%.*s:%s", (int)schemeLen, base, href);
    return true;
  }
  const char *hostEnd = sch + 3;
  while (*hostEnd && *hostEnd != '/' && *hostEnd != '?' && *hostEnd != '#') ++hostEnd;
  size_t originLen = (size_t)(hostEnd - base);
  if (href[0] == '/') {
    snprintf(out, cap, "%.*s%s", (int)originLen, base, href);
    return true;
  }
  if (href[0] == '?' || href[0] == '#') {
    const char *q = base + originLen;
    while (*q && *q != (href[0] == '?' ? '?' : '#')) ++q;
    snprintf(out, cap, "%.*s%s", (int)(q - base), base, href);
    return true;
  }
  // relative path: directory of the base path
  const char *pathEnd = hostEnd;
  while (*pathEnd && *pathEnd != '?' && *pathEnd != '#') ++pathEnd;
  const char *slash = pathEnd;
  while (slash > hostEnd && *(slash - 1) != '/') --slash;
  if (slash == hostEnd) snprintf(out, cap, "%.*s/%s", (int)originLen, base, href);
  else snprintf(out, cap, "%.*s%s", (int)(slash - base), base, href);
  return true;
}

bool linkSinkAdd(void *ctx, int index, const char *href);
bool imageSinkAdd(void *ctx, int index, const oslogic::HtmlImage &img);

// Picture formats the decoder can't show, judged from the address ("SVG"...); nullptr = try it.
const char *kindFromUrl(const char *url) {
  const char *end = url;
  while (*end && *end != '?' && *end != '#') ++end;
  const char *dot = end;
  while (dot > url && *(dot - 1) != '.' && *(dot - 1) != '/') --dot;
  if (dot == url || *(dot - 1) != '.') return nullptr;
  size_t n = (size_t)(end - dot);
  static const struct {
    const char *ext;
    const char *kind;
  } kExt[] = {{"svg", "SVG"}, {"gif", "GIF"}, {"webp", "WebP"}, {"avif", "AVIF"}, {"ico", "ICO"}, {"bmp", "BMP"}};
  for (const auto &e : kExt)
    if (strlen(e.ext) == n && !strncasecmp(dot, e.ext, n)) return e.kind;
  return nullptr;
}

class BrowserApp : public AppBase {
public:
  ~BrowserApp() override { releaseAll(); }
  AppId id() const override { return AppId::Browser; }
  const char *title() const override { return "Browser"; }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    root_ = root;
    store_ = static_cast<Store *>(psAlloc(sizeof(Store)));
    linkBuf_ = static_cast<char *>(heap_caps_malloc(kLinkBuf, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    Ui::Header h = Ui::header(root, "Browser");
    titleLbl_ = h.title;
    lv_label_set_long_mode(titleLbl_, LV_LABEL_LONG_DOT);
    lv_coord_t w = lv_obj_get_width(root);
    lv_coord_t hgt = lv_obj_get_height(root);

    lv_obj_t *bar = Ui::row(root, 6);
    lv_obj_set_pos(bar, 0, Ui::kHeaderH);
    lv_obj_set_width(bar, w);
    lv_obj_set_style_pad_hor(bar, 8, 0);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    urlTa_ = Ui::input(bar, "Address", Ui::InputKind::Text, 250);
    lv_textarea_set_one_line(urlTa_, true);
    lv_obj_set_flex_grow(urlTa_, 1);
    lv_obj_set_width(urlTa_, 10);
    Ui::onInputDone(urlTa_, [](void *ud) { static_cast<BrowserApp *>(ud)->goTyped(); }, this);
    goBtn_ = Ui::button(bar, "Go", true, [](void *ud) { static_cast<BrowserApp *>(ud)->goOrStop(); }, this);
    lv_obj_set_width(goBtn_, 64);

    const lv_coord_t barH = 44, navH = 52;
    content_ = Ui::column(root, 8);
    lv_obj_add_style(content_, Theme::screen(), 0);
    lv_obj_set_pos(content_, 0, Ui::kHeaderH + barH + 4);
    lv_obj_set_size(content_, w, hgt - Ui::kHeaderH - barH - 4 - navH);
    lv_obj_set_style_pad_bottom(content_, 16, 0);
    contW_ = w - lv_obj_get_style_pad_left(content_, LV_PART_MAIN) - lv_obj_get_style_pad_right(content_, LV_PART_MAIN);
    showImages_ = Settings::getInt("browser", "images", 1) != 0;
    imgTimer_ = lv_timer_create([](lv_timer_t *t) { static_cast<BrowserApp *>(t->user_data)->onImgTimer(); },
                                kImgPollMs, this);
    lv_timer_pause(imgTimer_);

    lv_obj_t *nav = Ui::row(root, 4);
    lv_obj_set_pos(nav, 0, hgt - navH);
    lv_obj_set_size(nav, w, navH);
    lv_obj_add_style(nav, Theme::tile(), 0);
    lv_obj_set_flex_align(nav, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    backBtn_ = Ui::iconButton(nav, LV_SYMBOL_LEFT, [](void *ud) { static_cast<BrowserApp *>(ud)->goBack(); }, this, 44);
    fwdBtn_ = Ui::iconButton(nav, LV_SYMBOL_RIGHT, [](void *ud) { static_cast<BrowserApp *>(ud)->goForward(); }, this, 44);
    Ui::iconButton(nav, LV_SYMBOL_REFRESH, [](void *ud) { static_cast<BrowserApp *>(ud)->reload(); }, this, 44);
    Ui::iconButton(nav, LV_SYMBOL_HOME, [](void *ud) { static_cast<BrowserApp *>(ud)->navigate(kHome, true); }, this, 44);
    Ui::vecButton(nav, IconId::Star, [](void *ud) { static_cast<BrowserApp *>(ud)->bookmark(); }, this, 44);
    Ui::iconButton(nav, LV_SYMBOL_UPLOAD, [](void *ud) { static_cast<BrowserApp *>(ud)->share(); }, this, 44);

    if (!store_ || !linkBuf_) {
      Ui::emptyState(content_, IconId::Browser, "Not enough memory to start the browser.");
      return;
    }
    if (intentIs(in, "open_url") && in.str[0]) navigate(in.str, false);
    else navigate(kHome, false);
  }

  void onIntent(const Intent &in) override {
    if (intentIs(in, "open_url") && in.str[0] && store_) navigate(in.str, true);
  }

  void onDestroy() override {
    if (req_) NetService::cancel(req_);
    req_ = 0;
    releaseAll();
    if (imgTimer_) lv_timer_del(imgTimer_);
    imgTimer_ = nullptr;
  }

  bool onBack() override {
    if (!store_) return false;
    if (req_) {
      stop();
      return true;
    }
    if (nBack_ == 0) return false;
    goBack();
    return true;
  }

  void onEvent(const UiEvent &ev) override {
    if (ev.type != EventType::NetResult) return;
    if (imgReq_ && ev.requestId == imgReq_) {
      onImageData(ev);
      return;
    }
    if (ev.requestId != req_ || !req_) return;
    req_ = 0;
    setLoadingUi(false);
    const char *body = static_cast<const char *>(ev.payload);
    if (ev.i0 < 0) {
      errorPage("Can't reach this page", NetService::errorText(ev.i0));
      return;
    }
    if (ev.i0 >= 400) {
      char msg[64];
      snprintf(msg, sizeof(msg), "The server answered with HTTP %ld.", (long)ev.i0);
      errorPage(ev.i0 == 404 ? "Page not found" : "Server error", msg);
      return;
    }
    if (!body || ev.len == 0) {
      errorPage("Empty page", "The server sent no content.");
      return;
    }
    bool truncated = (ev.i1 & NetService::kTruncatedFlag) != 0;
    showBody(body, ev.len, truncated);
  }

  void onLinkAdd(int index, const char *href) {
    if (index < 1 || index > kMaxLinks) return;
    size_t l = strlen(href) + 1;
    if (linkUsed_ + l > kLinkBuf) return;
    memcpy(linkBuf_ + linkUsed_, href, l);
    store_->linkOff[index - 1] = (uint32_t)linkUsed_ + 1; // 0 = empty
    linkUsed_ += l;
    if (index > nLinks_) nLinks_ = index;
  }

  bool onImageAdd(int index, const oslogic::HtmlImage &im) {
    if (index < 1 || index > kMaxImages) return false;
    WebImg &m = store_->imgs[index - 1];
    m = WebImg{};
    m.app = this;
    size_t l = strlen(im.src) + 1;
    if (l > 1 && l <= 400 && imgSrcUsed_ + l <= kImgSrcBuf) {
      memcpy(store_->imgSrc + imgSrcUsed_, im.src, l);
      m.srcOff = (uint32_t)imgSrcUsed_ + 1;
      imgSrcUsed_ += l;
    }
    oslogic::sanitizeText(im.alt, m.alt, sizeof(m.alt));
    m.link = (int16_t)(im.link > 0 && im.link <= kMaxLinks ? im.link : 0);
    m.aw = (int16_t)(im.width > 0 && im.width < 10000 ? im.width : 0);
    m.ah = (int16_t)(im.height > 0 && im.height < 10000 ? im.height : 0);
    nImgs_ = index;
    return true;
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *titleLbl_ = nullptr;
  lv_obj_t *urlTa_ = nullptr;
  lv_obj_t *goBtn_ = nullptr;
  lv_obj_t *content_ = nullptr;
  lv_obj_t *backBtn_ = nullptr;
  lv_obj_t *fwdBtn_ = nullptr;
  lv_obj_t *moreBtn_ = nullptr;
  Store *store_ = nullptr;
  char *linkBuf_ = nullptr;
  size_t linkUsed_ = 0;
  int nLinks_ = 0;
  char *text_ = nullptr;
  size_t textLen_ = 0;
  size_t pos_ = 0;
  JsonDocument *json_ = nullptr;
  int jsonRows_ = 0;
  Mode mode_ = Mode::Home;
  uint32_t req_ = 0;
  int nBack_ = 0;
  int nFwd_ = 0;
  char cur_[256] = {0};
  char pageTitle_[96] = {0};
  char linkColor_[8] = {0};
  // pictures
  int nImgs_ = 0;
  size_t imgSrcUsed_ = 0;
  uint32_t imgReq_ = 0;
  int imgIdx_ = -1;                  // picture being downloaded or decoded
  WebImage::Job *job_ = nullptr;
  lv_timer_t *imgTimer_ = nullptr;
  size_t imgBytes_ = 0;
  bool showImages_ = true;
  lv_coord_t contW_ = 296;

  void releaseAll() {
    freePage();
    if (store_) heap_caps_free(store_);
    store_ = nullptr;
    if (linkBuf_) heap_caps_free(linkBuf_);
    linkBuf_ = nullptr;
  }

  void stopImages() {
    if (imgReq_) NetService::cancel(imgReq_);
    imgReq_ = 0;
    WebImage::release(job_);
    job_ = nullptr;
    imgIdx_ = -1;
    if (imgTimer_) lv_timer_pause(imgTimer_);
  }

  void freePage() {
    stopImages();
    if (store_) {
      for (int i = 0; i < nImgs_; ++i) {
        WebImg &m = store_->imgs[i];
        if (m.px) {
          lv_img_cache_invalidate_src(&m.dsc);
          heap_caps_free(m.px);
        }
        m = WebImg{};
      }
    }
    nImgs_ = 0;
    imgSrcUsed_ = 0;
    imgBytes_ = 0;
    if (text_) heap_caps_free(text_);
    text_ = nullptr;
    textLen_ = pos_ = 0;
    delete json_;
    json_ = nullptr;
    jsonRows_ = 0;
    linkUsed_ = 0;
    nLinks_ = 0;
    if (store_) memset(store_->linkOff, 0, sizeof(store_->linkOff));
  }

  void clearContent() {
    lv_obj_clean(content_);
    moreBtn_ = nullptr;
    lv_obj_scroll_to_y(content_, 0, LV_ANIM_OFF);
  }

  // ------------------------------------------------------------ navigation
  void pushBack(const char *url) {
    if (!url[0]) return;
    if (nBack_ == kHist) {
      memmove(store_->back[0], store_->back[1], sizeof(store_->back[0]) * (kHist - 1));
      --nBack_;
    }
    strlcpy(store_->back[nBack_++], url, sizeof(store_->back[0]));
  }

  void pushFwd(const char *url) {
    if (!url[0]) return;
    if (nFwd_ == kHist) {
      memmove(store_->fwd[0], store_->fwd[1], sizeof(store_->fwd[0]) * (kHist - 1));
      --nFwd_;
    }
    strlcpy(store_->fwd[nFwd_++], url, sizeof(store_->fwd[0]));
  }

  void updateNavButtons() {
    if (nBack_) lv_obj_clear_state(backBtn_, LV_STATE_DISABLED);
    else lv_obj_add_state(backBtn_, LV_STATE_DISABLED);
    if (nFwd_) lv_obj_clear_state(fwdBtn_, LV_STATE_DISABLED);
    else lv_obj_add_state(fwdBtn_, LV_STATE_DISABLED);
  }

  void goTyped() {
    const char *t = lv_textarea_get_text(urlTa_);
    lv_obj_clear_state(urlTa_, LV_STATE_FOCUSED);
    navigate(t, true);
  }

  void goOrStop() {
    if (req_) stop();
    else goTyped();
  }

  void stop() {
    if (!req_) return;
    NetService::cancel(req_);
    req_ = 0;
    setLoadingUi(false);
    errorPage("Loading stopped", "You stopped loading this page.");
  }

  void goBack() {
    if (!store_ || nBack_ == 0) return;
    pushFwd(cur_);
    char url[256];
    strlcpy(url, store_->back[--nBack_], sizeof(url));
    navigate(url, false);
  }

  void goForward() {
    if (!store_ || nFwd_ == 0) return;
    pushBack(cur_);
    char url[256];
    strlcpy(url, store_->fwd[--nFwd_], sizeof(url));
    navigate(url, false);
  }

  void reload() {
    if (!store_) return;
    char url[256];
    strlcpy(url, cur_, sizeof(url));
    navigate(url, false);
  }

  // Normalises the address, records history (push = new navigation) and loads.
  void navigate(const char *typed, bool push) {
    if (!store_) return;
    char url[256];
    while (*typed == ' ') ++typed;
    strlcpy(url, typed, sizeof(url));
    size_t l = strlen(url);
    while (l && url[l - 1] == ' ') url[--l] = 0;
    if (l == 0) strlcpy(url, kHome, sizeof(url));
    if (strcmp(url, kHome) != 0 && !strstr(url, "://")) {
      if (!strchr(url, '.') || strchr(url, ' ')) {
        Toast::show(ToastKind::Warning, "Type a web address like example.com");
        return;
      }
      char tmp[256];
      snprintf(tmp, sizeof(tmp), "https://%.240s", url);
      strlcpy(url, tmp, sizeof(url));
    }
    if (req_) {
      NetService::cancel(req_);
      req_ = 0;
    }
    if (push && strcmp(url, cur_) != 0) {
      pushBack(cur_);
      nFwd_ = 0;
    }
    strlcpy(cur_, url, sizeof(cur_));
    updateNavButtons();
    freePage();
    clearContent();
    if (!strcmp(url, kHome)) {
      lv_textarea_set_text(urlTa_, "");
      setTitle("Start");
      showHome();
      return;
    }
    lv_textarea_set_text(urlTa_, url);
    char host[64];
    hostOf(url, host, sizeof(host));
    setTitle(host);
    if (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8)) {
      errorPage("Unsupported address", "Only http:// and https:// pages can be opened.");
      return;
    }
    if (!SystemState::snapshot().wifiConnected) {
      errorPage("You're offline", "Connect to Wi-Fi in Settings, then retry.");
      return;
    }
    req_ = NetService::get(url, ParseKind::Raw, kPageCap);
    if (!req_) {
      errorPage("Network busy", "Too many requests are queued. Try again in a moment.");
      return;
    }
    AppManager::trackRequest(req_, this);
    mode_ = Mode::Loading;
    setLoadingUi(true);
    lv_obj_t *spRow = Ui::row(content_, 0);
    lv_obj_set_flex_align(spRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(spRow, 40, 0);
    lv_obj_t *sp = lv_spinner_create(spRow, 1000, 60);
    lv_obj_set_size(sp, 44, 44);
    lv_obj_set_style_arc_width(sp, 4, 0);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, Theme::pal().accent, LV_PART_INDICATOR);
    char msg[96];
    snprintf(msg, sizeof(msg), "Loading %s...", host);
    lv_obj_t *msgLbl = Ui::labelWrap(content_, msg, Theme::muted());
    lv_obj_set_style_text_align(msgLbl, LV_TEXT_ALIGN_CENTER, 0);
  }

  void setLoadingUi(bool loading) { Ui::setButtonText(goBtn_, loading ? "Stop" : "Go"); }

  void setTitle(const char *t) {
    strlcpy(pageTitle_, t, sizeof(pageTitle_));
    lv_label_set_text(titleLbl_, t[0] ? t : "Browser");
  }

  void bookmark() {
    if (!store_ || !strcmp(cur_, kHome) || mode_ == Mode::Error || mode_ == Mode::Loading) {
      Toast::show(ToastKind::Info, "Open a page to bookmark it");
      return;
    }
    char text[256];
    snprintf(text, sizeof(text), "%.60s\n%.180s", pageTitle_, cur_);
    AppManager::launch(AppId::Bookmarks, makeIntent("add", text));
  }

  void share() {
    if (!store_ || !strcmp(cur_, kHome)) {
      Toast::show(ToastKind::Info, "Open a page to share it");
      return;
    }
    AppManager::launch(AppId::Messages, makeIntent("share", cur_));
  }

  // ------------------------------------------------------------ pages
  void errorPage(const char *title, const char *detail) {
    mode_ = Mode::Error;
    clearContent();
    Ui::emptyState(content_, IconId::Browser, title);
    lv_obj_t *d = Ui::labelWrap(content_, detail, Theme::muted());
    lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *u = Ui::labelWrap(content_, cur_, Theme::small());
    lv_obj_set_style_text_align(u, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *r = Ui::row(content_, 8);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::button(r, "Retry", true, [](void *ud) { static_cast<BrowserApp *>(ud)->reload(); }, this);
    Ui::button(r, "Start page", false, [](void *ud) { static_cast<BrowserApp *>(ud)->navigate(kHome, true); }, this);
  }

  void showHome() {
    mode_ = Mode::Home;
    Ui::label(content_, "Start", Theme::title());
    Ui::labelWrap(content_,
                  "Type an address above. Pages are shown in a simple layout with their pictures; tap a [n] link or "
                  "a linked picture to follow it.",
                  Theme::muted());
    Ui::toggleRow(content_, "Show pictures", showImages_,
                  [](void *ud, int on) {
                    auto *self = static_cast<BrowserApp *>(ud);
                    self->showImages_ = on != 0;
                    Settings::setInt("browser", "images", on ? 1 : 0);
                  },
                  this);
    int n = 0;
    {
      JsonDocument doc(Json::psram());
      Storage::loadJson(kBookmarksPath, doc);
      JsonArray arr = doc["items"].as<JsonArray>();
      if (arr.size()) Ui::sectionTitle(content_, "Bookmarks");
      for (JsonObject o : arr) {
        if (n >= kHomeMax) break;
        n = homeRow(n, o["t"] | "", o["u"] | "", IconId::Star);
      }
    }
    JsonDocument doc(Json::psram());
    Storage::loadJson(kHistoryPath, doc);
    JsonArray arr = doc["items"].as<JsonArray>();
    if (arr.size()) Ui::sectionTitle(content_, "Recent");
    int recent = 0;
    for (JsonObject o : arr) {
      if (n >= kHomeMax || recent >= 8) break;
      n = homeRow(n, o["t"] | "", o["u"] | "", IconId::Search);
      ++recent;
    }
    if (n == 0) Ui::emptyState(content_, IconId::Bookmarks, "No bookmarks or history yet.");
  }

  int homeRow(int n, const char *title, const char *url, IconId icon) {
    if (!url[0]) return n;
    strlcpy(store_->homeUrl[n], url, sizeof(store_->homeUrl[0]));
    store_->hctx[n] = Store::HCtx{this, n};
    char t[64], host[64];
    oslogic::sanitizeText(title, t, sizeof(t));
    hostOf(url, host, sizeof(host));
    Ui::RowOpts o;
    o.icon = icon;
    o.subtitle = host;
    Ui::listRow(content_, t[0] ? t : host,
                o,
                [](void *ud) {
                  auto *c = static_cast<Store::HCtx *>(ud);
                  auto *self = static_cast<BrowserApp *>(c->app);
                  char url[256];
                  strlcpy(url, self->store_->homeUrl[c->idx], sizeof(url));
                  self->navigate(url, true);
                },
                &store_->hctx[n]);
    return n + 1;
  }

  void showBody(const char *body, size_t len, bool truncated) {
    freePage();
    clearContent();
    if (truncated) {
      lv_obj_t *c = Ui::card(content_);
      Ui::labelWrap(c, "This page is larger than 256 KB; only the first part is shown.", Theme::small());
    }
    const char *p = body;
    while (p < body + len && isspace((unsigned char)*p)) ++p;
    if ((*p == '{' || *p == '[') && showJson(body, len)) {
      recordHistory();
      return;
    }
    if (looksBinary(body, len)) {
      char msg[96];
      snprintf(msg, sizeof(msg), "This file (%u KB) is not text and can't be shown.", (unsigned)((len + 1023) / 1024));
      errorPage("Unsupported file", msg);
      return;
    }
    if (looksHtml(body, len)) {
      mode_ = Mode::Html;
      char title[96];
      extractTitle(body, len, title, sizeof(title));
      if (title[0]) setTitle(title);
      size_t cap = len + 1024;
      text_ = static_cast<char *>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (!text_) {
        errorPage("Out of memory", "The page is too large to convert.");
        return;
      }
      oslogic::HtmlLinkSink sink{linkSinkAdd, this};
      oslogic::HtmlImageSink imgSink{imageSinkAdd, this};
      textLen_ = oslogic::htmlToText(body, len, text_, cap, &sink, &imgSink);
      if (textLen_ >= cap) textLen_ = cap - 1;
      text_[textLen_] = 0;
    } else {
      mode_ = Mode::Text;
      size_t cap = len + 64;
      text_ = static_cast<char *>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (!text_) {
        errorPage("Out of memory", "The file is too large to show.");
        return;
      }
      textLen_ = oslogic::sanitizeText(body, text_, cap);
      if (textLen_ >= cap) textLen_ = cap - 1;
      text_[textLen_] = 0;
    }
    pos_ = 0;
    if (textLen_ == 0) Ui::emptyState(content_, IconId::Browser, "This page has no readable text.");
    renderMore();
    recordHistory();
  }

  static void extractTitle(const char *html, size_t len, char *out, size_t cap) {
    out[0] = 0;
    size_t n = len < 16384 ? len : 16384;
    const char *t = findNoCase(html, n, "<title");
    if (!t) return;
    const char *gt = static_cast<const char *>(memchr(t, '>', n - (size_t)(t - html)));
    if (!gt) return;
    ++gt;
    const char *end = findNoCase(gt, n - (size_t)(gt - html), "</title");
    if (!end || end - gt > 400) return;
    char tmp[420];
    oslogic::htmlToText(gt, (size_t)(end - gt), tmp, sizeof(tmp), nullptr);
    tmp[sizeof(tmp) - 1] = 0;
    // collapse whitespace
    size_t w = 0;
    bool sp = true;
    for (const char *s = tmp; *s && w + 1 < cap; ++s) {
      bool ws = isspace((unsigned char)*s) || oslogic::isHtmlMarker(*s);
      if (ws) {
        if (!sp) out[w++] = ' ';
        sp = true;
      } else {
        out[w++] = *s;
        sp = false;
      }
    }
    while (w && out[w - 1] == ' ') --w;
    out[w] = 0;
  }

  // ------------------------------------------------------------ text rendering (paged)
  static bool isHeading(char c) { return c == oslogic::kHeadingMarker1 || c == oslogic::kHeadingMarker2; }

  void renderMore() {
    if (moreBtn_) {
      lv_obj_del(moreBtn_);
      moreBtn_ = nullptr;
    }
    size_t budget = kRenderBudget;
    int objs = 0;
    while (pos_ < textLen_ && budget > 0 && objs < kRenderObjs) {
      char c = text_[pos_];
      if (c == '\n' || c == ' ') {
        ++pos_;
        continue;
      }
      if (isHeading(c) || c == oslogic::kImageMarker || c == oslogic::kRuleMarker) {
        size_t s = pos_ + 1, e = s;
        while (e < textLen_ && text_[e] != '\n') ++e;
        if (c == oslogic::kImageMarker) addImageBox(atoi(text_ + s));
        else if (c == oslogic::kRuleMarker) addRule();
        else addHeading(text_ + s, e - s, c == oslogic::kHeadingMarker1);
        pos_ = e;
        ++objs;
        continue;
      }
      size_t s = pos_, e = s;
      while (e < textLen_) {
        if (text_[e] == '\n' && (e + 1 >= textLen_ || text_[e + 1] == '\n' || oslogic::isHtmlMarker(text_[e + 1])))
          break;
        if (e - s >= kParaMax && (text_[e] == '\n' || text_[e] == ' ')) break;
        if (e - s >= kParaMax + 400) {
          while (e > s && ((unsigned char)text_[e] & 0xC0) == 0x80) --e; // keep UTF-8 sequences whole
          break;
        }
        ++e;
      }
      addPara(s, e);
      budget = budget > e - s ? budget - (e - s) : 0;
      pos_ = e;
      ++objs;
    }
    if (pos_ < textLen_) {
      char t[48];
      snprintf(t, sizeof(t), "Show more (%u%% shown)", (unsigned)(pos_ * 100 / textLen_));
      moreBtn_ = Ui::button(content_, t, false, [](void *ud) { static_cast<BrowserApp *>(ud)->renderMore(); }, this);
      lv_obj_set_width(moreBtn_, lv_pct(100));
    }
    kickImages();
  }

  void addHeading(const char *s, size_t n, bool big) {
    char buf[200];
    if (n >= sizeof(buf)) n = sizeof(buf) - 1;
    memcpy(buf, s, n);
    buf[n] = 0;
    lv_obj_t *l = Ui::labelWrap(content_, buf, big ? Theme::title() : Theme::text());
    if (!big) lv_obj_set_style_text_font(l, Theme::font16(), 0);
    lv_obj_set_style_text_color(l, Theme::pal().accent, 0);
    size_t re;
    for (size_t i = 0; i < n && nLinks_ > 0; ++i) {
      if (linkRefAt(buf, i, n, re)) { // a linked heading opens its link when tapped
        lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
        KIT_EVENT(l, BrowserApp, onParaClick, LV_EVENT_CLICKED);
        break;
      }
    }
  }

  void addRule() {
    lv_obj_t *r = lv_obj_create(content_);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, lv_pct(100), 1);
    lv_obj_set_style_bg_color(r, Theme::pal().divider, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
  }

  static bool linkRefAt(const char *t, size_t i, size_t end, size_t &refEnd) {
    if (t[i] != '[') return false;
    size_t k = i + 1;
    while (k < end && k - i <= 4 && t[k] >= '0' && t[k] <= '9') ++k;
    if (k == i + 1 || k >= end || t[k] != ']') return false;
    refEnd = k + 1;
    return true;
  }

  void addPara(size_t s, size_t e) {
    const char kind = mode_ == Mode::Html ? text_[s] : 0;
    const bool quote = kind == oslogic::kQuoteMarker, caption = kind == oslogic::kCaptionMarker;
    if (quote || caption) ++s;
    if (s >= e) return;
    bool links = mode_ == Mode::Html && nLinks_ > 0;
    size_t cap = (e - s) * 2 + 64;
    if (links) cap += (e - s) / 3 * 10;
    char *buf = static_cast<char *>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buf) return;
    if (links && !linkColor_[0]) {
      uint32_t c = lv_color_to32(Theme::pal().accent);
      snprintf(linkColor_, sizeof(linkColor_), "%06lX", (unsigned long)(c & 0xFFFFFF));
    }
    size_t w = 0;
    bool any = false;
    for (size_t i = s; i < e && w + 16 < cap; ++i) {
      char c = text_[i];
      size_t re;
      if (links && linkRefAt(text_, i, e, re)) {
        w += (size_t)snprintf(buf + w, cap - w, "#%s ", linkColor_);
        memcpy(buf + w, text_ + i, re - i);
        w += re - i;
        buf[w++] = '#';
        i = re - 1;
        any = true;
        continue;
      }
      if (links && c == '#') buf[w++] = '#';
      buf[w++] = c;
    }
    buf[w] = 0;
    lv_obj_t *l = Ui::labelWrap(content_, buf, mode_ == Mode::Text ? Theme::text() : nullptr);
    heap_caps_free(buf);
    if (links) lv_label_set_recolor(l, true);
    if (quote) {
      lv_obj_set_style_pad_left(l, 10, 0);
      lv_obj_set_style_border_side(l, LV_BORDER_SIDE_LEFT, 0);
      lv_obj_set_style_border_width(l, 3, 0);
      lv_obj_set_style_border_color(l, Theme::pal().accent, 0);
      lv_obj_set_style_text_color(l, Theme::pal().muted, 0);
    } else if (caption) {
      lv_obj_set_style_text_font(l, Theme::font12(), 0);
      lv_obj_set_style_text_color(l, Theme::pal().muted, 0);
      lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (any) {
      lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
      KIT_EVENT(l, BrowserApp, onParaClick, LV_EVENT_CLICKED);
    }
  }

  void onParaClick(lv_event_t *e) {
    lv_obj_t *lbl = lv_event_get_target(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t a;
    lv_obj_get_coords(lbl, &a);
    lv_point_t rel = {(lv_coord_t)(p.x - a.x1), (lv_coord_t)(p.y - a.y1)};
    uint32_t letter = lv_label_get_letter_on(lbl, &rel);
    const char *txt = lv_label_get_text(lbl);
    size_t len = strlen(txt);
    size_t b = _lv_txt_encoded_get_byte_id(txt, letter);
    if (b > len) b = len;
    // nearest [n] at or before the tap (anchor text follows its reference)
    size_t from = b + 3 < len ? b + 3 : len;
    size_t stop = from > 200 ? from - 200 : 0;
    for (size_t i = from; i-- > stop;) {
      if (txt[i] == '\n' && i < b) break;
      size_t re;
      if (txt[i] == '[' && linkRefAt(txt, i, len, re)) {
        openLink(atoi(txt + i + 1));
        return;
      }
    }
  }

  void openLink(int n) {
    if (n < 1 || n > kMaxLinks || !store_->linkOff[n - 1]) {
      Toast::show(ToastKind::Warning, "This link is not available");
      return;
    }
    const char *href = linkBuf_ + store_->linkOff[n - 1] - 1;
    char url[256];
    if (!resolveUrl(cur_, href, url, sizeof(url))) {
      Toast::show(ToastKind::Info, "This kind of link can't be opened here");
      return;
    }
    navigate(url, true);
  }

  // ------------------------------------------------------------ pictures
  // Placeholders are made as text is rendered; pictures then download one at a
  // time and decode on a background task (WebImage), polled by imgTimer_.
  void addImageBox(int index) {
    if (index < 1 || index > nImgs_) return;
    WebImg &m = store_->imgs[index - 1];
    if (m.box) return;
    lv_coord_t h = kImgDefaultH;
    if (m.aw > 0 && m.ah > 0) {
      lv_coord_t w = m.aw < contW_ ? m.aw : contW_;
      h = (lv_coord_t)((int32_t)m.ah * w / m.aw);
      if (h > kImgMaxH) h = kImgMaxH;
      if (h < 32) h = 32;
    }
    lv_obj_t *box = lv_obj_create(content_);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, lv_pct(100), h);
    lv_obj_set_style_bg_color(box, Theme::pal().tile, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 8, 0);
    lv_obj_set_style_pad_all(box, 8, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *lbl = lv_label_create(box);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lbl, lv_pct(100));
    lv_obj_set_style_text_font(lbl, Theme::font12(), 0);
    lv_obj_set_style_text_color(lbl, Theme::pal().muted, 0);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    m.box = box;
    m.lbl = lbl;
    lv_obj_add_event_cb(
        box, [](lv_event_t *e) {
          auto *im = static_cast<WebImg *>(lv_event_get_user_data(e));
          static_cast<BrowserApp *>(im->app)->onImageTap(*im);
        },
        LV_EVENT_CLICKED, &m);
    if (!m.srcOff) {
      failImage(m, "Its address is too long");
    } else if (showImages_) {
      m.st = ImgState::Queued;
      imageLabel(m, "Loading picture...");
    } else {
      m.st = ImgState::Off;
      imageLabel(m, "Tap to show");
    }
    updateImageTap(m);
  }

  void imageLabel(WebImg &m, const char *status) {
    if (!m.lbl) return;
    char t[180];
    if (m.alt[0]) snprintf(t, sizeof(t), "%s\n%s", m.alt, status);
    else snprintf(t, sizeof(t), "Picture\n%s", status);
    lv_label_set_text(m.lbl, t);
  }

  // tappable while off (to load it) or when it is a link
  void updateImageTap(WebImg &m) {
    if (m.st == ImgState::Off || m.link > 0) lv_obj_add_flag(m.box, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_clear_flag(m.box, LV_OBJ_FLAG_CLICKABLE);
  }

  void onImageTap(WebImg &m) {
    if (m.st == ImgState::Off) {
      m.st = ImgState::Queued;
      imageLabel(m, "Loading picture...");
      updateImageTap(m);
      kickImages();
      return;
    }
    if (m.link > 0) openLink(m.link);
  }

  void failImage(WebImg &m, const char *reason) {
    m.st = ImgState::Failed;
    if (!m.box) return;
    imageLabel(m, reason);
    lv_obj_set_height(m.box, LV_SIZE_CONTENT);
    updateImageTap(m);
  }

  void failFormat(WebImg &m, const char *kind) {
    char why[64];
    if (!strcmp(kind, "unknown")) strlcpy(why, "This file is not a picture", sizeof(why));
    else snprintf(why, sizeof(why), "%s pictures can't be shown", kind);
    failImage(m, why);
  }

  void showImage(WebImg &m, lv_color_t *px, int w, int h) {
    if (w < 16 && h < 16) { // spacer or tracking pixel
      heap_caps_free(px);
      m.st = ImgState::Failed;
      lv_obj_add_flag(m.box, LV_OBJ_FLAG_HIDDEN);
      return;
    }
    m.px = px;
    m.dsc = lv_img_dsc_t{};
    m.dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    m.dsc.header.w = (uint32_t)w;
    m.dsc.header.h = (uint32_t)h;
    m.dsc.data_size = (uint32_t)w * (uint32_t)h * sizeof(lv_color_t);
    m.dsc.data = reinterpret_cast<const uint8_t *>(px);
    imgBytes_ += m.dsc.data_size;
    lv_obj_clean(m.box);
    m.lbl = nullptr;
    lv_obj_set_height(m.box, h);
    lv_obj_set_style_pad_all(m.box, 0, 0);
    lv_obj_set_style_bg_opa(m.box, LV_OPA_TRANSP, 0);
    lv_obj_t *img = lv_img_create(m.box);
    lv_img_set_src(img, &m.dsc);
    m.st = ImgState::Shown;
    updateImageTap(m);
  }

  bool imagesWaiting() const {
    for (int i = 0; i < nImgs_; ++i)
      if (store_->imgs[i].st == ImgState::Queued) return true;
    return false;
  }

  void kickImages() {
    if (!imgTimer_ || mode_ != Mode::Html) return;
    pumpImages();
    if (job_ || imgReq_ || imagesWaiting()) lv_timer_resume(imgTimer_);
  }

  // Starts the next queued picture's download when nothing else is loading.
  void pumpImages() {
    if (!store_ || imgReq_ || job_ || req_ || mode_ != Mode::Html) return;
    for (int i = 0; i < nImgs_; ++i) {
      WebImg &m = store_->imgs[i];
      if (m.st != ImgState::Queued) continue;
      if (imgBytes_ >= kImgPageBudget) {
        failImage(m, "Not loaded: this page already shows many pictures");
        continue;
      }
      const char *src = store_->imgSrc + m.srcOff - 1;
      const char *kind = kindFromUrl(src);
      if (kind) {
        failFormat(m, kind);
        continue;
      }
      char url[400];
      if (!resolveUrl(cur_, src, url, sizeof(url))) {
        failImage(m, "This kind of address can't be loaded");
        continue;
      }
      uint32_t id = NetService::get(url, ParseKind::Raw, kImgFileCap);
      if (!id) return; // network queue full: the timer tries again
      imgReq_ = id;
      AppManager::trackRequest(imgReq_, this);
      imgIdx_ = i;
      m.st = ImgState::Fetching;
      return;
    }
  }

  void onImageData(const UiEvent &ev) {
    imgReq_ = 0;
    int idx = imgIdx_;
    imgIdx_ = -1;
    if (idx < 0 || idx >= nImgs_) return;
    WebImg &m = store_->imgs[idx];
    if (ev.i0 < 0 || ev.i0 >= 400 || !ev.payload || ev.len == 0) {
      failImage(m, ev.i0 < 0 ? NetService::errorText(ev.i0) : "The picture could not be downloaded");
    } else if (ev.i1 & NetService::kTruncatedFlag) {
      failImage(m, "The picture file is larger than 768 KB");
    } else {
      const uint8_t *d = static_cast<const uint8_t *>(ev.payload);
      const char *kind = WebImage::unsupportedKind(d, ev.len);
      if (kind) {
        failFormat(m, kind);
      } else {
        AppManager::claimPayload(); // the decoder owns (and frees) the file now
        const char *why = nullptr;
        job_ = WebImage::start(static_cast<uint8_t *>(ev.payload), ev.len, contW_, kImgMaxH, Theme::pal().bg, &why);
        if (job_) {
          imgIdx_ = idx;
          m.st = ImgState::Decoding;
          imageLabel(m, "Preparing picture...");
        } else {
          failImage(m, why ? why : "Not enough memory for this picture");
        }
      }
    }
    kickImages();
  }

  void onImgTimer() {
    if (job_) {
      WebImage::State st = WebImage::state(job_);
      if (st == WebImage::State::Running) return;
      if (imgIdx_ >= 0 && imgIdx_ < nImgs_) {
        WebImg &m = store_->imgs[imgIdx_];
        if (st == WebImage::State::Done) {
          int w = 0, h = 0;
          lv_color_t *px = WebImage::takePixels(job_, w, h);
          showImage(m, px, w, h);
        } else {
          failImage(m, WebImage::error(job_));
        }
      }
      WebImage::release(job_);
      job_ = nullptr;
      imgIdx_ = -1;
    }
    pumpImages();
    if (!job_ && !imgReq_ && !imagesWaiting()) lv_timer_pause(imgTimer_);
  }

  // ------------------------------------------------------------ JSON view
  bool showJson(const char *body, size_t len) {
    json_ = new (std::nothrow) JsonDocument(Json::psram());
    if (!json_) return false;
    if (deserializeJson(*json_, body, len) || json_->overflowed()) {
      delete json_;
      json_ = nullptr;
      return false;
    }
    mode_ = Mode::Json;
    JsonVariant root = json_->as<JsonVariant>();
    char info[64];
    if (root.is<JsonObject>()) snprintf(info, sizeof(info), "JSON object - %u keys", (unsigned)root.size());
    else if (root.is<JsonArray>()) snprintf(info, sizeof(info), "JSON array - %u items", (unsigned)root.size());
    else snprintf(info, sizeof(info), "JSON value");
    Ui::label(content_, info, Theme::small());
    bool expand = root.size() <= 3;
    jsonRows_ = 0;
    if (root.is<JsonObject>()) {
      for (JsonPair kv : root.as<JsonObject>()) {
        if (jsonRows_ >= kJsonRows) break;
        addJsonRow(jsonRows_++, kv.key().c_str(), kv.value(), expand);
      }
    } else if (root.is<JsonArray>()) {
      int i = 0;
      for (JsonVariant v : root.as<JsonArray>()) {
        if (jsonRows_ >= kJsonRows) break;
        char key[16];
        snprintf(key, sizeof(key), "[%d]", i++);
        addJsonRow(jsonRows_++, key, v, expand);
      }
    } else {
      addPretty(content_, root);
    }
    if ((int)root.size() > kJsonRows) {
      char more[64];
      snprintf(more, sizeof(more), "%u more entries not shown", (unsigned)(root.size() - kJsonRows));
      Ui::label(content_, more, Theme::muted());
    }
    return true;
  }

  JsonVariant jsonEntry(int idx) {
    JsonVariant root = json_->as<JsonVariant>();
    if (root.is<JsonArray>()) return root[idx];
    int i = 0;
    for (JsonPair kv : root.as<JsonObject>())
      if (i++ == idx) return kv.value();
    return JsonVariant();
  }

  void addJsonRow(int idx, const char *key, JsonVariant v, bool expand) {
    char k[48], head[200];
    oslogic::sanitizeText(key, k, sizeof(k));
    bool container = v.is<JsonObject>() || v.is<JsonArray>();
    if (container) {
      snprintf(head, sizeof(head), "%s %s  %c%u%c", LV_SYMBOL_RIGHT, k, v.is<JsonObject>() ? '{' : '[',
               (unsigned)v.size(), v.is<JsonObject>() ? '}' : ']');
    } else {
      char val[120], clean[120];
      serializeJson(v, val, sizeof(val));
      oslogic::sanitizeText(val, clean, sizeof(clean));
      snprintf(head, sizeof(head), "%s: %s", k, clean);
    }
    lv_obj_t *l = Ui::labelWrap(content_, head);
    lv_obj_set_style_text_font(l, Theme::font12(), 0);
    if (!container) return;
    JCtx &c = store_->jctx[idx];
    c = JCtx{this, idx, l, nullptr, false};
    lv_obj_set_style_text_color(l, Theme::pal().accent, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        l,
        [](lv_event_t *e) {
          auto *c = static_cast<JCtx *>(lv_event_get_user_data(e));
          static_cast<BrowserApp *>(c->app)->toggleJson(*c);
        },
        LV_EVENT_CLICKED, &c);
    if (expand) toggleJson(c);
  }

  void toggleJson(JCtx &c) {
    c.open = !c.open;
    const char *txt = lv_label_get_text(c.head);
    // swap the arrow glyph (both symbols are 3 UTF-8 bytes)
    char head[200];
    strlcpy(head, txt, sizeof(head));
    memcpy(head, c.open ? LV_SYMBOL_DOWN : LV_SYMBOL_RIGHT, 3);
    lv_label_set_text(c.head, head);
    if (c.body) {
      if (c.open) lv_obj_clear_flag(c.body, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(c.body, LV_OBJ_FLAG_HIDDEN);
      return;
    }
    if (!c.open) return;
    c.body = addPretty(content_, jsonEntry(c.idx));
    if (c.body) lv_obj_move_to_index(c.body, lv_obj_get_index(c.head) + 1);
  }

  lv_obj_t *addPretty(lv_obj_t *parent, JsonVariant v) {
    size_t need = measureJsonPretty(v) + 1;
    bool cut = need > kJsonPrettyCap;
    size_t cap = cut ? kJsonPrettyCap : need;
    char *raw = static_cast<char *>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    char *out = static_cast<char *>(heap_caps_malloc(cap + 32, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    lv_obj_t *l = nullptr;
    if (raw && out) {
      serializeJsonPretty(v, raw, cap);
      raw[cap - 1] = 0;
      oslogic::sanitizeText(raw, out, cap);
      if (cut) strcat(out, "\n... (shortened)");
      l = Ui::labelWrap(parent, out);
      lv_obj_set_style_text_font(l, Theme::font12(), 0);
      lv_obj_set_style_pad_left(l, 12, 0);
      lv_obj_set_style_border_side(l, LV_BORDER_SIDE_LEFT, 0);
      lv_obj_set_style_border_width(l, 2, 0);
      lv_obj_set_style_border_color(l, Theme::pal().divider, 0);
    }
    if (raw) heap_caps_free(raw);
    if (out) heap_caps_free(out);
    return l;
  }

  // ------------------------------------------------------------ history file (read by Bookmarks)
  void recordHistory() {
    JsonDocument doc(Json::psram());
    Storage::loadJson(kHistoryPath, doc);
    JsonDocument out(Json::psram());
    JsonArray arr = out["items"].to<JsonArray>();
    JsonObject first = arr.add<JsonObject>();
    first["t"] = pageTitle_;
    first["u"] = cur_;
    first["ts"] = (uint32_t)TimeService::now();
    int n = 1;
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (n >= kHistoryFile) break;
      const char *u = o["u"] | "";
      if (!u[0] || !strcmp(u, cur_)) continue;
      arr.add(o);
      ++n;
    }
    Storage::saveJson(kHistoryPath, out);
  }
};

bool linkSinkAdd(void *ctx, int index, const char *href) {
  static_cast<BrowserApp *>(ctx)->onLinkAdd(index, href);
  return index < kMaxLinks;
}

bool imageSinkAdd(void *ctx, int index, const oslogic::HtmlImage &img) {
  return static_cast<BrowserApp *>(ctx)->onImageAdd(index, img);
}
} // namespace

AppBase *createBrowserApp() { return new (std::nothrow) BrowserApp(); }
