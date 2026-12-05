#include "BookmarksApp.h"

#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "Storage.h"
#include "Toast.h"

namespace {
constexpr int kMax = 100;
constexpr int kFolders = 12;
constexpr int kHistory = 50;
constexpr const char *kPath = FS_ROOT "/bookmarks.json";
constexpr const char *kHistoryPath = FS_ROOT "/browser_history.json"; // written by Browser

struct Bookmark {
  char title[48];
  char url[160];
  char folder[20];
};

class BookmarksApp : public AppBase {
public:
  AppId id() const override { return AppId::Bookmarks; }
  const char *title() const override { return "Bookmarks"; }

  ~BookmarksApp() override {
    heap_caps_free(items_);
    heap_caps_free(hist_);
  }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    items_ = static_cast<Bookmark *>(heap_caps_calloc(kMax, sizeof(Bookmark), MALLOC_CAP_SPIRAM));
    hist_ = static_cast<Bookmark *>(heap_caps_calloc(kHistory, sizeof(Bookmark), MALLOC_CAP_SPIRAM));
    load();
    Ui::header(root, "Bookmarks", LV_SYMBOL_PLUS, [](void *ud) { static_cast<BookmarksApp *>(ud)->edit(-1, "", ""); },
               this);
    lv_obj_t *bar = Ui::row(root, 8);
    lv_obj_set_width(bar, 296);
    lv_obj_set_pos(bar, 12, Ui::kHeaderH);
    folderDd_ = Ui::dropdown(bar, "All folders", 0,
                             [](void *ud, int i) {
                               BookmarksApp *self = static_cast<BookmarksApp *>(ud);
                               self->filter_ = i - 1;
                               self->refresh();
                             },
                             this);
    lv_obj_set_flex_grow(folderDd_, 1);
    Ui::button(bar, LV_SYMBOL_DOWNLOAD " History", false, [](void *ud) { static_cast<BookmarksApp *>(ud)->importHistory(); },
               this);
    list_ = Ui::column(root, 6);
    lv_obj_set_size(list_, 320, 432 - Ui::kHeaderH - 50);
    lv_obj_set_pos(list_, 0, Ui::kHeaderH + 50);
    refresh();
    if (in.action) onIntent(in);
  }

  void onIntent(const Intent &in) override {
    if (!intentIs(in, "add")) return;
    char title[48] = "", url[160] = "";
    const char *nl = strchr(in.str, '\n');
    if (nl) {
      size_t n = (size_t)(nl - in.str);
      strlcpy(title, in.str, n + 1 < sizeof(title) ? n + 1 : sizeof(title));
      strlcpy(url, nl + 1, sizeof(url));
    } else {
      strlcpy(url, in.str, sizeof(url));
    }
    edit(-1, title, url);
  }

  void onDestroy() override { lv_async_call_cancel(asyncRefresh, this); }

private:
  struct Ctx {
    BookmarksApp *app;
    int idx;
  };
  lv_obj_t *list_ = nullptr;
  lv_obj_t *folderDd_ = nullptr;
  Bookmark *items_ = nullptr;
  Bookmark *hist_ = nullptr;
  int count_ = 0;
  int filter_ = -1; // folder index, -1 = all
  char folders_[kFolders][20];
  int folderCount_ = 0;
  Ctx ctx_[kMax];
  Ctx histCtx_[kHistory];
  int menuFor_ = -1;
  // editor
  int editIdx_ = -1;
  int editFolder_ = 0;
  lv_obj_t *eTitle_ = nullptr;
  lv_obj_t *eUrl_ = nullptr;
  lv_obj_t *eFolder_ = nullptr;

  static void asyncRefresh(void *ud) { static_cast<BookmarksApp *>(ud)->refresh(); }

  void load() {
    count_ = 0;
    if (!items_) return;
    JsonDocument doc(Json::psram());
    Storage::loadJson(kPath, doc);
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (count_ >= kMax) break;
      Bookmark &b = items_[count_++];
      strlcpy(b.title, o["t"] | "", sizeof(b.title));
      strlcpy(b.url, o["u"] | "", sizeof(b.url));
      strlcpy(b.folder, o["f"] | "General", sizeof(b.folder));
    }
    rebuildFolders();
  }

  void save() {
    JsonDocument doc(Json::psram());
    JsonArray arr = doc["items"].to<JsonArray>();
    for (int i = 0; i < count_; ++i) {
      JsonObject o = arr.add<JsonObject>();
      o["t"] = items_[i].title;
      o["u"] = items_[i].url;
      o["f"] = items_[i].folder;
    }
    if (!Storage::saveJson(kPath, doc)) Toast::error("Could not save bookmarks");
    rebuildFolders();
  }

  int folderIndex(const char *f) const {
    for (int k = 0; k < folderCount_; ++k)
      if (!strcasecmp(folders_[k], f)) return k;
    return -1;
  }

  void rebuildFolders() {
    char keep[20] = "";
    if (filter_ >= 0 && filter_ < folderCount_) strlcpy(keep, folders_[filter_], sizeof(keep));
    folderCount_ = 0;
    for (int i = 0; i < count_ && folderCount_ < kFolders; ++i)
      if (folderIndex(items_[i].folder) < 0) strlcpy(folders_[folderCount_++], items_[i].folder, sizeof(folders_[0]));
    if (!folderDd_) return;
    char opts[kFolders * 21 + 16] = "All folders";
    for (int k = 0; k < folderCount_; ++k) {
      strlcat(opts, "\n", sizeof(opts));
      strlcat(opts, folders_[k], sizeof(opts));
    }
    lv_dropdown_set_options(folderDd_, opts);
    filter_ = keep[0] ? folderIndex(keep) : -1;
    lv_dropdown_set_selected(folderDd_, (uint16_t)(filter_ + 1));
  }

  static void hostOf(const char *url, char *out, size_t cap) {
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t n = 0;
    while (p[n] && p[n] != '/' && p[n] != '?' && n + 1 < cap) {
      out[n] = p[n];
      ++n;
    }
    out[n] = 0;
  }

  void refresh() {
    if (!folderDd_) return;
    lv_obj_clean(list_);
    if (!items_) {
      Ui::labelWrap(list_, "Not enough memory to open Bookmarks.", Theme::error());
      return;
    }
    int shown = 0;
    for (int k = 0; k < folderCount_; ++k) {
      if (filter_ >= 0 && filter_ != k) continue;
      bool header = false;
      for (int i = 0; i < count_; ++i) {
        if (strcasecmp(items_[i].folder, folders_[k])) continue;
        if (!header && filter_ < 0) Ui::sectionTitle(list_, folders_[k]);
        header = true;
        char host[64];
        hostOf(items_[i].url, host, sizeof(host));
        Ui::RowOpts o;
        o.icon = IconId::Bookmarks;
        o.subtitle = host;
        ctx_[i] = Ctx{this, i};
        lv_obj_t *row = Ui::listRow(list_, items_[i].title[0] ? items_[i].title : host, o,
                                    [](void *ud) {
                                      Ctx *c = static_cast<Ctx *>(ud);
                                      AppManager::launch(AppId::Browser, makeIntent("open_url", c->app->items_[c->idx].url));
                                    },
                                    &ctx_[i]);
        lv_obj_add_event_cb(
            row,
            [](lv_event_t *e) {
              lv_indev_wait_release(lv_indev_get_act());
              Ctx *c = static_cast<Ctx *>(lv_event_get_user_data(e));
              c->app->menu(c->idx);
            },
            LV_EVENT_LONG_PRESSED, &ctx_[i]);
        ++shown;
      }
    }
    if (!shown) {
      Ui::emptyState(list_, IconId::Bookmarks, "No bookmarks. Tap + or star a page in Browser.");
      return;
    }
    Ui::labelWrap(list_, "Hold a bookmark to edit, move or delete it.", Theme::small());
  }

  void menu(int i) {
    menuFor_ = i;
    static const char *const kItems[] = {"Open", "Edit", "Delete"};
    Ui::actionSheet(items_[i].title, kItems, 3,
                    [](void *ud, int k) {
                      BookmarksApp *self = static_cast<BookmarksApp *>(ud);
                      int i = self->menuFor_;
                      if (i < 0 || i >= self->count_) return;
                      if (k == 0) AppManager::launch(AppId::Browser, makeIntent("open_url", self->items_[i].url));
                      else if (k == 1) self->edit(i, self->items_[i].title, self->items_[i].url);
                      else {
                        memmove(&self->items_[i], &self->items_[i + 1], sizeof(Bookmark) * (size_t)(self->count_ - i - 1));
                        --self->count_;
                        self->save();
                        self->refresh();
                        Toast::info("Bookmark deleted");
                      }
                    },
                    this);
  }

  // ------------------------------------------------------------ editor
  void edit(int i, const char *title, const char *url) {
    if (i < 0 && count_ >= kMax) {
      Toast::warning("Bookmarks is full (100)");
      return;
    }
    editIdx_ = i;
    lv_obj_t *box = Ui::sheet(i >= 0 ? "Edit bookmark" : "Add bookmark", 380);
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) {
          BookmarksApp *self = static_cast<BookmarksApp *>(lv_event_get_user_data(e));
          self->eTitle_ = self->eUrl_ = self->eFolder_ = nullptr;
        },
        LV_EVENT_DELETE, this);
    eTitle_ = Ui::input(box, "Title", Ui::InputKind::Text, sizeof(Bookmark::title) - 1);
    lv_textarea_set_text(eTitle_, title);
    eUrl_ = Ui::input(box, "https://", Ui::InputKind::Text, sizeof(Bookmark::url) - 1);
    lv_textarea_set_text(eUrl_, url);
    lv_obj_t *r = Ui::row(box, 8);
    lv_obj_set_width(r, lv_pct(100));
    char opts[kFolders * 21 + 8] = "";
    for (int k = 0; k < folderCount_; ++k) {
      if (k) strlcat(opts, "\n", sizeof(opts));
      strlcat(opts, folders_[k], sizeof(opts));
    }
    if (!folderCount_) strlcpy(opts, "General", sizeof(opts));
    editFolder_ = i >= 0 ? folderIndex(items_[i].folder) : (filter_ >= 0 ? filter_ : 0);
    if (editFolder_ < 0) editFolder_ = 0;
    eFolder_ = Ui::dropdown(r, opts, editFolder_, [](void *ud, int k) { static_cast<BookmarksApp *>(ud)->editFolder_ = k; },
                            this);
    lv_obj_set_flex_grow(eFolder_, 1);
    Ui::button(r, "New folder", false,
               [](void *ud) {
                 Ui::prompt("New folder", "", "Create",
                            [](void *u, const char *text) {
                              BookmarksApp *self = static_cast<BookmarksApp *>(u);
                              char f[20];
                              Kit::firstLine(text, f, sizeof(f));
                              if (!f[0] || !self->eFolder_) return;
                              lv_dropdown_add_option(self->eFolder_, f, LV_DROPDOWN_POS_LAST);
                              self->editFolder_ = lv_dropdown_get_option_cnt(self->eFolder_) - 1;
                              lv_dropdown_set_selected(self->eFolder_, (uint16_t)self->editFolder_);
                            },
                            ud);
               },
               this);
    lv_obj_t *save = Ui::button(box, "Save", true, [](void *ud) { static_cast<BookmarksApp *>(ud)->commit(); }, this);
    lv_obj_set_width(save, lv_pct(100));
  }

  void commit() {
    if (!eUrl_) return;
    char url[152]; // leaves room for "https://"
    Kit::firstLine(lv_textarea_get_text(eUrl_), url, sizeof(url));
    if (!url[0] || strchr(url, ' ')) {
      Toast::warning("Enter a web address");
      return;
    }
    Bookmark b;
    memset(&b, 0, sizeof(b));
    if (!strstr(url, "://")) snprintf(b.url, sizeof(b.url), "https://%s", url);
    else strlcpy(b.url, url, sizeof(b.url));
    Kit::firstLine(lv_textarea_get_text(eTitle_), b.title, sizeof(b.title));
    if (!b.title[0]) hostOf(b.url, b.title, sizeof(b.title));
    lv_dropdown_get_selected_str(eFolder_, b.folder, sizeof(b.folder));
    if (editIdx_ >= 0) items_[editIdx_] = b;
    else items_[count_++] = b;
    save();
    Ui::closeModal();
    refresh();
    Toast::success("Bookmark saved");
  }

  // ------------------------------------------------------------ history import
  void importHistory() {
    if (!hist_) return;
    JsonDocument doc(Json::psram());
    Storage::loadJson(kHistoryPath, doc);
    int n = 0;
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (n >= kHistory) break;
      const char *u = o["u"] | "";
      if (!u[0]) continue;
      bool known = false;
      for (int i = 0; i < count_ && !known; ++i) known = !strcmp(items_[i].url, u);
      for (int i = 0; i < n && !known; ++i) known = !strcmp(hist_[i].url, u);
      if (known) continue;
      strlcpy(hist_[n].title, o["t"] | "", sizeof(hist_[n].title));
      strlcpy(hist_[n].url, u, sizeof(hist_[n].url));
      strlcpy(hist_[n].folder, "History", sizeof(hist_[n].folder));
      ++n;
    }
    lv_obj_t *box = Ui::sheet("Import from history", 420);
    if (!n) {
      Ui::labelWrap(box, "No pages in Browser history that are not bookmarked yet.", Theme::muted());
      return;
    }
    Ui::labelWrap(box, "Tap a page to bookmark it in the History folder.", Theme::small());
    for (int i = 0; i < n; ++i) {
      char host[64];
      hostOf(hist_[i].url, host, sizeof(host));
      Ui::RowOpts o;
      o.subtitle = host;
      o.symbol = LV_SYMBOL_PLUS;
      histCtx_[i] = Ctx{this, i};
      Ui::listRow(box, hist_[i].title[0] ? hist_[i].title : host, o,
                                  [](void *ud) {
                                    Ctx *c = static_cast<Ctx *>(ud);
                                    BookmarksApp *self = c->app;
                                    if (!self->hist_[c->idx].url[0]) {
                                      Toast::info("Already bookmarked");
                                      return;
                                    }
                                    if (self->count_ >= kMax) {
                                      Toast::warning("Bookmarks is full (100)");
                                      return;
                                    }
                                    self->items_[self->count_++] = self->hist_[c->idx];
                                    self->hist_[c->idx].url[0] = 0;
                                    self->save();
                                    lv_async_call(asyncRefresh, self);
                                    Toast::success("Bookmarked");
                                  },
                                  &histCtx_[i]);
    }
  }
};
} // namespace

AppBase *createBookmarksApp() { return new (std::nothrow) BookmarksApp(); }
