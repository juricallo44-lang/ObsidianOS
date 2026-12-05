#include "BooksApp.h"

#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "AppKit.h"
#include "AppManager.h"
#include "FsJobs.h"
#include "Settings.h"
#include "Storage.h"
#include "Toast.h"
#include "os_logic/misc.h"

namespace {
constexpr int kMaxBooks = 64;
constexpr uint32_t kMaxFile = 2 * 1024 * 1024;
constexpr size_t kPageMax = 8 * 1024;
constexpr lv_coord_t kTextW = 296;
constexpr lv_coord_t kTextH = 356;
const char *const kDirs[2] = {FS_ROOT "/books", SD_ROOT "/books"};
const char *const kFontNames[3] = {"S", "M", "L"};

const lv_font_t *fontFor(int i) { return i == 0 ? Theme::font14() : i == 2 ? Theme::font20() : Theme::font16(); }

struct Book {
  char path[160];
  char title[64];
  uint32_t size;
  bool sd;
};

void titleFromFile(const char *name, char *out, size_t cap) {
  size_t n = 0;
  for (const char *p = name; *p && n + 1 < cap; ++p) {
    if (*p == '.' && !strcasecmp(p, ".txt")) break;
    out[n++] = (*p == '_' || *p == '-') ? ' ' : *p;
  }
  out[n] = 0;
  if (n && out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 32);
}

void bookKey(const char *path, char out[12]) {
  char h[9];
  oslogic::fnvHex8(path, h);
  snprintf(out, 12, "b%s", h);
}

class BooksApp : public AppBase {
public:
  ~BooksApp() override {
    if (books_) heap_caps_free(books_);
    freePages();
  }
  AppId id() const override { return AppId::Books; }
  const char *title() const override { return "Books"; }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    root_ = root;
    books_ = static_cast<Book *>(heap_caps_calloc(kMaxBooks, sizeof(Book), MALLOC_CAP_SPIRAM));
    font_ = Settings::getInt("books", "font", 1);
    if (font_ < 0 || font_ > 2) font_ = 1;
    hdr_ = Ui::header(root, "Books");
    lv_label_set_long_mode(hdr_.title, LV_LABEL_LONG_DOT);
    list_ = Ui::body(root);
    showLibrary();
    handleIntent(in);
  }

  void onIntent(const Intent &in) override { handleIntent(in); }

  void onPause() override { saveBookmark(); }

  void onResume() override {
    if (!reader_) showLibrary();
  }

  void onDestroy() override {
    saveBookmark();
    if (job_) FsJobs::cancel(job_);
    job_ = 0;
    lv_async_call_cancel(asyncLibrary, this);
  }

  bool onBack() override {
    if (!reader_) return false;
    closeReader();
    return true;
  }

  void onEvent(const UiEvent &ev) override {
    if (!job_ || ev.requestId != job_) return;
    if (ev.type == EventType::FsProgress) {
      if (pageLbl_) {
        char t[48];
        snprintf(t, sizeof(t), "Preparing pages... %ld%%", (long)ev.i0);
        lv_label_set_text(pageLbl_, t);
      }
      return;
    }
    if (ev.type != EventType::FsDone) return;
    job_ = 0;
    const PageTable *pt = static_cast<const PageTable *>(ev.payload);
    if (ev.i0 != 1 || !pt || pt->count == 0) {
      if (pageLbl_) lv_label_set_text(pageLbl_, "This book could not be opened.");
      return;
    }
    adoptPages(pt->offsets, pt->count, pt->fileSize);
    writeCache();
    showPage(pageForOffset(resumeOffset_));
  }

private:
  struct Ctx {
    BooksApp *app;
    int idx;
  };

  lv_obj_t *root_ = nullptr;
  Ui::Header hdr_{};
  lv_obj_t *list_ = nullptr;
  Book *books_ = nullptr;
  int nBooks_ = 0;
  Ctx ctx_[kMaxBooks] = {};
  int menuIdx_ = -1;
  int font_ = 1;

  // reader
  lv_obj_t *reader_ = nullptr;
  lv_obj_t *textLbl_ = nullptr;
  lv_obj_t *pageLbl_ = nullptr;
  lv_obj_t *bar_ = nullptr;
  lv_obj_t *controls_ = nullptr;
  char path_[160] = {0};
  uint32_t fileSize_ = 0;
  uint32_t *pages_ = nullptr;
  uint32_t nPages_ = 0;
  int page_ = 0;
  uint32_t resumeOffset_ = 0;
  uint32_t job_ = 0;

  static void asyncLibrary(void *ud) {
    auto *self = static_cast<BooksApp *>(ud);
    if (!self->reader_) self->showLibrary();
  }

  void handleIntent(const Intent &in) {
    if (intentIs(in, "open_path") && in.str[0]) openBook(in.str);
  }

  void freePages() {
    if (pages_) heap_caps_free(pages_);
    pages_ = nullptr;
    nPages_ = 0;
  }

  // ------------------------------------------------------------ library
  void scan() {
    nBooks_ = 0;
    if (!books_) return;
    DirEntry *e = static_cast<DirEntry *>(heap_caps_malloc(sizeof(DirEntry) * kMaxBooks, MALLOC_CAP_SPIRAM));
    if (!e) return;
    for (int d = 0; d < 2; ++d) {
      if (d == 1 && !Storage::sdMounted()) continue;
      int n = Storage::listDir(kDirs[d], e, kMaxBooks);
      for (int i = 0; i < n && nBooks_ < kMaxBooks; ++i) {
        if (e[i].isDir || !Storage::hasExt(e[i].name, "txt")) continue;
        Book &b = books_[nBooks_++];
        Storage::joinPath(b.path, sizeof(b.path), kDirs[d], e[i].name);
        titleFromFile(e[i].name, b.title, sizeof(b.title));
        b.size = e[i].size;
        b.sd = d == 1;
      }
    }
    heap_caps_free(e);
  }

  void showLibrary() {
    lv_obj_clean(list_);
    scan();
    if (nBooks_ == 0) {
      Ui::emptyState(list_, IconId::Books, "No books. Put .txt files in /books on the SD card or internal storage.");
      return;
    }
    for (int i = 0; i < nBooks_; ++i) {
      const Book &b = books_[i];
      char key[12], sub[64];
      bookKey(b.path, key);
      int32_t off = Settings::getInt("books", key, -1);
      int pct = off >= 0 && b.size ? (int)((uint64_t)off * 100 / b.size) : -1;
      if (pct >= 0) snprintf(sub, sizeof(sub), "%s  \xE2\x80\xA2  %u KB  \xE2\x80\xA2  %d%% read", b.sd ? "SD" : "Internal",
                             (unsigned)((b.size + 1023) / 1024), pct);
      else snprintf(sub, sizeof(sub), "%s  \xE2\x80\xA2  %u KB  \xE2\x80\xA2  New", b.sd ? "SD" : "Internal",
                    (unsigned)((b.size + 1023) / 1024));
      Ui::RowOpts o;
      o.icon = IconId::Books;
      o.subtitle = sub;
      o.chevron = true;
      ctx_[i] = Ctx{this, i};
      lv_obj_t *row = Ui::listRow(list_, b.title, o,
                                  [](void *ud) {
                                    auto *c = static_cast<Ctx *>(ud);
                                    char p[160];
                                    strlcpy(p, c->app->books_[c->idx].path, sizeof(p));
                                    c->app->openBook(p);
                                  },
                                  &ctx_[i]);
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *e) {
            lv_indev_wait_release(lv_indev_get_act());
            auto *c = static_cast<Ctx *>(lv_event_get_user_data(e));
            c->app->bookMenu(c->idx);
          },
          LV_EVENT_LONG_PRESSED, &ctx_[i]);
    }
    Ui::labelWrap(list_, "Hold a book to reset progress or delete it.", Theme::small());
  }

  void bookMenu(int idx) {
    menuIdx_ = idx;
    static const char *const items[] = {"Read", "Start from the beginning", "Delete book"};
    Ui::actionSheet(books_[idx].title, items, 3,
                    [](void *ud, int k) {
                      auto *self = static_cast<BooksApp *>(ud);
                      const Book &b = self->books_[self->menuIdx_];
                      char key[12];
                      bookKey(b.path, key);
                      if (k == 0) {
                        char p[160];
                        strlcpy(p, b.path, sizeof(p));
                        self->openBook(p);
                      } else if (k == 1) {
                        Settings::remove("books", key);
                        lv_async_call(asyncLibrary, self);
                      } else {
                        Ui::confirm("Delete book", "Delete this book file? This can't be undone.", "Delete",
                                    [](void *u) {
                                      auto *s = static_cast<BooksApp *>(u);
                                      const Book &bk = s->books_[s->menuIdx_];
                                      char k2[12];
                                      bookKey(bk.path, k2);
                                      Settings::remove("books", k2);
                                      if (!Storage::remove(bk.path)) Toast::show(ToastKind::Error, "Delete failed");
                                      lv_async_call(asyncLibrary, s);
                                    },
                                    self, true);
                      }
                    },
                    this);
  }

  // ------------------------------------------------------------ reader
  void openBook(const char *path) {
    int64_t sz = Storage::fileSize(path);
    if (sz <= 0) {
      Toast::show(ToastKind::Error, "This file is empty or missing");
      return;
    }
    if (sz > (int64_t)kMaxFile) {
      Toast::show(ToastKind::Error, "Books up to 2 MB are supported");
      return;
    }
    if (reader_) closeReader();
    strlcpy(path_, path, sizeof(path_));
    fileSize_ = (uint32_t)sz;
    char key[12];
    bookKey(path_, key);
    int32_t off = Settings::getInt("books", key, 0);
    resumeOffset_ = off > 0 && (uint32_t)off < fileSize_ ? (uint32_t)off : 0;
    char t[64];
    titleFromFile(Storage::baseName(path_), t, sizeof(t));
    lv_label_set_text(hdr_.title, t);
    buildReader();
    if (loadCache()) showPage(pageForOffset(resumeOffset_));
    else paginate();
  }

  void buildReader() {
    reader_ = Ui::plain(root_);
    lv_obj_add_style(reader_, Theme::screen(), 0);
    lv_obj_set_pos(reader_, 0, Ui::kHeaderH);
    lv_obj_set_size(reader_, lv_obj_get_width(root_), lv_obj_get_height(root_) - Ui::kHeaderH);
    lv_obj_add_flag(reader_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reader_, LV_OBJ_FLAG_GESTURE_BUBBLE);
    KIT_EVENT(reader_, BooksApp, onReaderEvent, LV_EVENT_ALL);
    textLbl_ = lv_label_create(reader_);
    lv_obj_add_style(textLbl_, Theme::text(), 0);
    lv_label_set_long_mode(textLbl_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(textLbl_, kTextW, kTextH);
    lv_obj_set_pos(textLbl_, 12, 0);
    lv_obj_set_style_text_font(textLbl_, fontFor(font_), 0);
    lv_label_set_text(textLbl_, "");
    bar_ = Ui::progressBar(reader_, kTextW, 4);
    lv_bar_set_range(bar_, 0, 1000);
    lv_obj_set_pos(bar_, 12, kTextH + 4);
    pageLbl_ = Ui::label(reader_, "", Theme::small());
    lv_obj_set_pos(pageLbl_, 12, kTextH + 12);
    lv_obj_set_width(pageLbl_, kTextW);
    lv_obj_set_style_text_align(pageLbl_, LV_TEXT_ALIGN_CENTER, 0);

    controls_ = Ui::card(reader_);
    lv_obj_set_width(controls_, 280);
    lv_obj_align(controls_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_flex_flow(controls_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(controls_, 8, 0);
    Ui::label(controls_, "Text size", Theme::small());
    lv_obj_t *tabs = Ui::tabs(
        controls_, kFontNames, 3, font_,
        [](void *ud, int i) { static_cast<BooksApp *>(ud)->setFont(i); }, this);
    lv_obj_set_width(tabs, lv_pct(100));
    lv_obj_t *r = Ui::row(controls_, 8);
    lv_obj_t *s = Ui::button(r, "Start", false, [](void *ud) { static_cast<BooksApp *>(ud)->showPage(0); }, this);
    lv_obj_set_flex_grow(s, 1);
    lv_obj_t *d = Ui::button(r, "Done", true, [](void *ud) { static_cast<BooksApp *>(ud)->toggleControls(); }, this);
    lv_obj_set_flex_grow(d, 1);
    Ui::labelWrap(controls_, "Tap the left or right edge, or swipe, to turn pages.", Theme::small());
    lv_obj_add_flag(controls_, LV_OBJ_FLAG_HIDDEN);
  }

  void closeReader() {
    saveBookmark();
    if (job_) FsJobs::cancel(job_);
    job_ = 0;
    freePages();
    if (reader_) lv_obj_del(reader_);
    reader_ = textLbl_ = pageLbl_ = bar_ = controls_ = nullptr;
    path_[0] = 0;
    lv_label_set_text(hdr_.title, "Books");
    showLibrary();
  }

  void onReaderEvent(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_GESTURE) {
      lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
      if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return;
      lv_indev_wait_release(lv_indev_get_act());
      turn(dir == LV_DIR_LEFT ? 1 : -1);
    } else if (code == LV_EVENT_CLICKED) {
      if (!lv_obj_has_flag(controls_, LV_OBJ_FLAG_HIDDEN)) return;
      lv_point_t p;
      lv_indev_get_point(lv_indev_get_act(), &p);
      lv_area_t a;
      lv_obj_get_coords(reader_, &a);
      lv_coord_t x = p.x - a.x1, w = lv_area_get_width(&a);
      if (x < w / 3) turn(-1);
      else if (x > w * 2 / 3) turn(1);
      else toggleControls();
    }
  }

  void toggleControls() {
    if (lv_obj_has_flag(controls_, LV_OBJ_FLAG_HIDDEN)) {
      lv_obj_clear_flag(controls_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(controls_);
    } else {
      lv_obj_add_flag(controls_, LV_OBJ_FLAG_HIDDEN);
    }
  }

  void setFont(int i) {
    if (i == font_) return;
    font_ = i;
    Settings::setInt("books", "font", i);
    uint32_t off = nPages_ ? pages_[page_] : resumeOffset_;
    resumeOffset_ = off;
    lv_obj_set_style_text_font(textLbl_, fontFor(font_), 0);
    freePages();
    lv_obj_add_flag(controls_, LV_OBJ_FLAG_HIDDEN);
    if (loadCache()) showPage(pageForOffset(resumeOffset_));
    else paginate();
  }

  void turn(int d) {
    if (!nPages_) return;
    int p = page_ + d;
    if (p < 0) {
      Toast::show(ToastKind::Info, "First page");
      return;
    }
    if (p >= (int)nPages_) {
      Toast::show(ToastKind::Info, "The end");
      return;
    }
    showPage(p);
    saveBookmark();
  }

  // cols / rows for the reader box measured with the current font
  void metrics(int &cols, int &rows) const {
    const lv_font_t *f = fontFor(font_);
    static const char kSample[] = "the quick brown fox jumps over a lazy dog, THEN Rests.";
    lv_coord_t w = lv_txt_get_width(kSample, sizeof(kSample) - 1, f, 0, LV_TEXT_FLAG_NONE);
    int n = (int)sizeof(kSample) - 1;
    cols = w > 0 ? (int)((int32_t)kTextW * n / w) : 30;
    cols = cols * 88 / 100; // word-wrap margin: a page must never overflow the clip box
    lv_coord_t lh = lv_font_get_line_height(f) + lv_obj_get_style_text_line_space(textLbl_, 0);
    rows = lh > 0 ? kTextH / lh - 1 : 15;
    if (cols < 10) cols = 10;
    if (rows < 4) rows = 4;
  }

  void paginate() {
    int cols, rows;
    metrics(cols, rows);
    lv_label_set_text(textLbl_, "");
    lv_label_set_text(pageLbl_, "Preparing pages...");
    job_ = FsJobs::paginate(path_, cols, rows);
    if (!job_) {
      lv_label_set_text(pageLbl_, "File task is busy - go back and try again.");
      return;
    }
    track(job_);
  }

  void adoptPages(const uint32_t *offs, uint32_t n, uint32_t fileSize) {
    freePages();
    pages_ = static_cast<uint32_t *>(heap_caps_malloc(sizeof(uint32_t) * (n + 1), MALLOC_CAP_SPIRAM));
    if (!pages_) return;
    memcpy(pages_, offs, sizeof(uint32_t) * n);
    pages_[n] = fileSize;
    nPages_ = n;
    fileSize_ = fileSize;
  }

  void cachePath(char *out, size_t cap) const {
    char h[9];
    oslogic::fnvHex8(path_, h);
    snprintf(out, cap, FS_ROOT "/cache/book_%s_%d.pt", h, font_);
  }

  // cache layout: u32 fileSize, u32 count, u32 offsets[count]
  void writeCache() {
    if (!pages_) return;
    size_t len = sizeof(uint32_t) * (nPages_ + 2);
    uint32_t *buf = static_cast<uint32_t *>(heap_caps_malloc(len, MALLOC_CAP_SPIRAM));
    if (!buf) return;
    buf[0] = fileSize_;
    buf[1] = nPages_;
    memcpy(buf + 2, pages_, sizeof(uint32_t) * nPages_);
    char p[96];
    cachePath(p, sizeof(p));
    Storage::writeAtomic(p, buf, len);
    heap_caps_free(buf);
  }

  bool loadCache() {
    char p[96];
    cachePath(p, sizeof(p));
    size_t len = 0;
    char *raw = Storage::readAll(p, &len, 1024 * 1024);
    if (!raw) return false;
    const uint32_t *u = reinterpret_cast<const uint32_t *>(raw);
    bool ok = len >= 8 && u[0] == fileSize_ && u[1] > 0 && len >= sizeof(uint32_t) * (u[1] + 2);
    if (ok) adoptPages(u + 2, u[1], u[0]);
    free(raw);
    return ok && pages_;
  }

  int pageForOffset(uint32_t off) const {
    if (!nPages_) return 0;
    int lo = 0, hi = (int)nPages_ - 1;
    while (lo < hi) {
      int mid = (lo + hi + 1) / 2;
      if (pages_[mid] <= off) lo = mid;
      else hi = mid - 1;
    }
    return lo;
  }

  void showPage(int p) {
    if (!nPages_ || !textLbl_) return;
    if (p < 0) p = 0;
    if (p >= (int)nPages_) p = (int)nPages_ - 1;
    page_ = p;
    uint32_t start = pages_[p], end = pages_[p + 1];
    size_t n = end > start ? end - start : 0;
    if (n > kPageMax) n = kPageMax;
    char *raw = static_cast<char *>(heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM));
    char *txt = static_cast<char *>(heap_caps_malloc(n + 16, MALLOC_CAP_SPIRAM));
    if (raw && txt) {
      size_t got = 0;
      Storage::lock();
      FILE *f = fopen(path_, "rb");
      if (f) {
        if (fseek(f, (long)start, SEEK_SET) == 0) got = fread(raw, 1, n, f);
        fclose(f);
      }
      Storage::unlock();
      raw[got] = 0;
      // skip the line break that ended the previous page
      const char *s = raw;
      while (*s == '\n' || *s == '\r') ++s;
      oslogic::sanitizeText(s, txt, n + 16);
      lv_label_set_text(textLbl_, txt);
    } else {
      lv_label_set_text(textLbl_, "Not enough memory to show this page.");
    }
    if (raw) heap_caps_free(raw);
    if (txt) heap_caps_free(txt);
    char t[48];
    unsigned pct = (unsigned)((uint64_t)end * 100 / (fileSize_ ? fileSize_ : 1));
    snprintf(t, sizeof(t), "Page %d of %lu  \xE2\x80\xA2  %u%%", p + 1, (unsigned long)nPages_, pct);
    lv_label_set_text(pageLbl_, t);
    lv_bar_set_value(bar_, (int32_t)((uint64_t)end * 1000 / (fileSize_ ? fileSize_ : 1)), LV_ANIM_OFF);
  }

  void saveBookmark() {
    if (!path_[0] || !nPages_) return;
    char key[12];
    bookKey(path_, key);
    Settings::setInt("books", key, (int32_t)pages_[page_]);
  }
};
} // namespace

AppBase *createBooksApp() { return new (std::nothrow) BooksApp(); }
