#include "NotesApp.h"

#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "Storage.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
constexpr int kMax = 200;
constexpr int kPage = 50;
constexpr size_t kMaxText = 8000;
constexpr const char *kDir = FS_ROOT "/notes";
constexpr const char *kIndex = FS_ROOT "/notes/index.json";

struct NoteMeta {
  char id[32]; // file name, e.g. "n1764850000.txt"
  char title[48];
  char snippet[64];
  uint32_t mtime;
  bool pinned;
};

class NotesApp : public AppBase {
public:
  AppId id() const override { return AppId::Notes; }
  const char *title() const override { return "Notes"; }

  ~NotesApp() override {
    heap_caps_free(notes_);
    heap_caps_free(order_);
  }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    root_ = root;
    notes_ = static_cast<NoteMeta *>(heap_caps_calloc(kMax, sizeof(NoteMeta), MALLOC_CAP_SPIRAM));
    order_ = static_cast<int16_t *>(heap_caps_calloc(kMax, sizeof(int16_t), MALLOC_CAP_SPIRAM));
    buildList();
    buildEditor();
    loadIndex();
    showEditor(false);
    refreshList();
    if (in.action) onIntent(in);
  }

  void onIntent(const Intent &in) override {
    if (intentIs(in, "create")) {
      saveEditor();
      createNote(in.str);
    } else if (intentIs(in, "open") || intentIs(in, "open_path")) {
      // "open" carries the note file name, "open_path" the absolute path (Files)
      int i = find(intentIs(in, "open_path") ? Storage::baseName(in.str) : in.str);
      if (i >= 0) openNote(i);
      else Toast::warning("Note not found");
    }
  }

  void onPause() override { saveEditor(); }
  void onDestroy() override {
    saveEditor();
    if (autosave_) lv_timer_del(autosave_);
    autosave_ = nullptr;
    if (searchTimer_) lv_timer_del(searchTimer_);
    searchTimer_ = nullptr;
  }

  bool onBack() override {
    if (cur_ < 0) return false;
    closeEditor();
    return true;
  }

private:
  struct RowCtx {
    NotesApp *app;
    int idx;
  };
  lv_obj_t *root_ = nullptr;
  lv_obj_t *listView_ = nullptr;
  lv_obj_t *listBody_ = nullptr;
  lv_obj_t *search_ = nullptr;
  lv_obj_t *editView_ = nullptr;
  lv_obj_t *editTitle_ = nullptr;
  lv_obj_t *ta_ = nullptr;
  lv_obj_t *counts_ = nullptr;
  lv_timer_t *autosave_ = nullptr;
  lv_timer_t *searchTimer_ = nullptr;
  NoteMeta *notes_ = nullptr;
  int16_t *order_ = nullptr;
  int count_ = 0;
  int shown_ = kPage;
  int cur_ = -1;
  bool dirty_ = false;
  RowCtx ctx_[kMax];

  // ------------------------------------------------------------ index
  int find(const char *id) const {
    for (int i = 0; i < count_; ++i)
      if (!strcmp(notes_[i].id, id)) return i;
    return -1;
  }

  static void deriveMeta(const char *text, NoteMeta &m) {
    Kit::firstLine(text, m.title, sizeof(m.title));
    if (!m.title[0]) strlcpy(m.title, "Untitled", sizeof(m.title));
    // snippet: the first non-empty line after the title
    const char *p = strchr(text, '\n');
    m.snippet[0] = 0;
    while (p && !m.snippet[0]) {
      Kit::firstLine(p + 1, m.snippet, sizeof(m.snippet));
      p = strchr(p + 1, '\n');
    }
  }

  void loadIndex() {
    if (!notes_ || !order_) return;
    count_ = 0;
    JsonDocument idx(Json::psram());
    Storage::loadJson(kIndex, idx);
    DirEntry *ents = static_cast<DirEntry *>(heap_caps_malloc(sizeof(DirEntry) * kMax, MALLOC_CAP_SPIRAM));
    if (!ents) return;
    int n = Storage::listDir(kDir, ents, kMax);
    bool changed = false;
    for (int i = 0; i < n && count_ < kMax; ++i) {
      if (ents[i].isDir || !Storage::hasExt(ents[i].name, "txt")) continue;
      NoteMeta &m = notes_[count_];
      memset(&m, 0, sizeof(m));
      strlcpy(m.id, ents[i].name, sizeof(m.id));
      bool cached = false;
      for (JsonObject o : idx["items"].as<JsonArray>()) {
        if (strcmp(o["id"] | "", m.id)) continue;
        m.pinned = o["p"] | false;
        if ((uint32_t)(o["m"] | 0u) == ents[i].mtime) {
          strlcpy(m.title, o["t"] | "Untitled", sizeof(m.title));
          strlcpy(m.snippet, o["s"] | "", sizeof(m.snippet));
          cached = true;
        }
        break;
      }
      m.mtime = ents[i].mtime;
      if (!cached) {
        char head[400];
        char path[80];
        Storage::joinPath(path, sizeof(path), kDir, m.id);
        if (!Storage::readText(path, head, sizeof(head))) head[0] = 0;
        deriveMeta(head, m);
        changed = true;
      }
      ++count_;
    }
    heap_caps_free(ents);
    if (changed || (int)idx["items"].size() != count_) saveIndex();
  }

  void saveIndex() {
    JsonDocument doc(Json::psram());
    JsonArray arr = doc["items"].to<JsonArray>();
    for (int i = 0; i < count_; ++i) {
      JsonObject o = arr.add<JsonObject>();
      o["id"] = notes_[i].id;
      o["t"] = notes_[i].title;
      o["s"] = notes_[i].snippet;
      o["m"] = notes_[i].mtime;
      o["p"] = notes_[i].pinned;
    }
    Storage::saveJson(kIndex, doc);
  }

  // ------------------------------------------------------------ list view
  void buildList() {
    listView_ = Ui::plain(root_);
    lv_obj_set_size(listView_, 320, 432);
    Ui::header(listView_, "Notes", LV_SYMBOL_PLUS, [](void *ud) { static_cast<NotesApp *>(ud)->createNote(""); },
               this);
    listBody_ = Ui::body(listView_);
    search_ = Ui::input(listBody_, LV_SYMBOL_EYE_OPEN " Search notes", Ui::InputKind::Text, 40);
    Ui::onInputChanged(search_,
                       [](void *ud) {
                         NotesApp *self = static_cast<NotesApp *>(ud);
                         if (self->searchTimer_) lv_timer_reset(self->searchTimer_);
                         else {
                           self->searchTimer_ = lv_timer_create(
                               [](lv_timer_t *t) {
                                 NotesApp *s = static_cast<NotesApp *>(t->user_data);
                                 lv_timer_del(t);
                                 s->searchTimer_ = nullptr;
                                 s->shown_ = kPage;
                                 s->refreshList();
                               },
                               350, self);
                         }
                       },
                       this);
  }

  // order_: pinned first, then newest first; filtered by the search text
  int buildOrder(const char *q) {
    int n = 0;
    char path[80];
    for (int i = 0; i < count_; ++i) {
      bool hit = !q[0] || Kit::containsNoCase(notes_[i].title, q) || Kit::containsNoCase(notes_[i].snippet, q);
      if (!hit && q[0]) {
        Storage::joinPath(path, sizeof(path), kDir, notes_[i].id);
        size_t len = 0;
        char *body = Storage::readAll(path, &len, kMaxText);
        if (body) {
          hit = Kit::containsNoCase(body, q);
          free(body);
        }
      }
      if (hit) order_[n++] = (int16_t)i;
    }
    for (int a = 1; a < n; ++a) { // insertion sort, n <= 200
      int16_t v = order_[a];
      int b = a - 1;
      while (b >= 0 && before(v, order_[b])) {
        order_[b + 1] = order_[b];
        --b;
      }
      order_[b + 1] = v;
    }
    return n;
  }

  bool before(int x, int y) const {
    if (notes_[x].pinned != notes_[y].pinned) return notes_[x].pinned;
    return notes_[x].mtime > notes_[y].mtime;
  }

  void refreshList() {
    // keep the search field (child 0), rebuild the rows
    while (lv_obj_get_child_cnt(listBody_) > 1) lv_obj_del(lv_obj_get_child(listBody_, 1));
    if (!notes_ || !order_) {
      Ui::labelWrap(listBody_, "Not enough memory to open Notes.", Theme::error());
      return;
    }
    const char *q = lv_textarea_get_text(search_);
    int n = buildOrder(q);
    if (!n) {
      Ui::emptyState(listBody_, IconId::Notes, q[0] ? "No notes match your search." : "No notes yet. Tap + to write one.");
      return;
    }
    int lim = n < shown_ ? n : shown_;
    for (int k = 0; k < lim; ++k) {
      int i = order_[k];
      NoteMeta &m = notes_[i];
      char when[24], sub[96];
      struct tm t;
      TimeService::localFrom((time_t)m.mtime, t);
      TimeService::formatDate(when, sizeof(when), t);
      snprintf(sub, sizeof(sub), "%s%s%s", when, m.snippet[0] ? " \xE2\x80\xA2 " : "", m.snippet);
      Ui::RowOpts o;
      o.icon = IconId::Notes;
      o.subtitle = sub;
      o.right = m.pinned ? "Pinned" : nullptr;
      ctx_[i] = RowCtx{this, i};
      lv_obj_t *row = Ui::listRow(listBody_, m.title, o,
                                  [](void *ud) {
                                    RowCtx *c = static_cast<RowCtx *>(ud);
                                    c->app->openNote(c->idx);
                                  },
                                  &ctx_[i]);
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *e) {
            lv_indev_wait_release(lv_indev_get_act());
            RowCtx *c = static_cast<RowCtx *>(lv_event_get_user_data(e));
            c->app->noteMenu(c->idx);
          },
          LV_EVENT_LONG_PRESSED, &ctx_[i]);
    }
    if (n > lim) {
      char more[32];
      snprintf(more, sizeof(more), "Show more (%d)", n - lim);
      lv_obj_t *b = Ui::button(listBody_, more, false,
                               [](void *ud) {
                                 NotesApp *self = static_cast<NotesApp *>(ud);
                                 self->shown_ += kPage;
                                 self->refreshList();
                               },
                               this);
      lv_obj_set_width(b, lv_pct(100));
    }
    char foot[40];
    snprintf(foot, sizeof(foot), "%d note%s", count_, count_ == 1 ? "" : "s");
    lv_obj_t *f = Ui::label(listBody_, foot, Theme::small());
    lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(f, lv_pct(100));
  }

  // ------------------------------------------------------------ editor
  void buildEditor() {
    editView_ = Ui::plain(root_);
    lv_obj_set_size(editView_, 320, 432);
    Ui::Header h = Ui::header(editView_, "Note", LV_SYMBOL_LIST,
                              [](void *ud) {
                                NotesApp *self = static_cast<NotesApp *>(ud);
                                if (self->cur_ >= 0) self->noteMenu(self->cur_);
                              },
                              this);
    editTitle_ = h.title; // "<" goes through AppManager::back -> onBack -> closeEditor
    ta_ = Ui::input(editView_, "Title on the first line, then your note", Ui::InputKind::Multiline, kMaxText);
    lv_obj_set_size(ta_, 304, 432 - Ui::kHeaderH - 34);
    lv_obj_set_pos(ta_, 8, Ui::kHeaderH);
    Ui::onInputChanged(ta_,
                       [](void *ud) {
                         NotesApp *self = static_cast<NotesApp *>(ud);
                         self->dirty_ = true;
                         self->updateCounts();
                       },
                       this);
    counts_ = Ui::label(editView_, "", Theme::small());
    lv_obj_align(counts_, LV_ALIGN_BOTTOM_LEFT, 14, -8);
  }

  void showEditor(bool on) {
    if (on) {
      lv_obj_add_flag(listView_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(editView_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(listView_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(editView_, LV_OBJ_FLAG_HIDDEN);
    }
  }

  void updateCounts() {
    const char *t = lv_textarea_get_text(ta_);
    int words = 0, chars = 0;
    bool in = false;
    for (const char *p = t; *p; ++p) {
      if ((*p & 0xC0) != 0x80) ++chars;
      bool ws = *p == ' ' || *p == '\n' || *p == '\t' || *p == '\r';
      if (!ws && !in) ++words;
      in = !ws;
    }
    lv_label_set_text_fmt(counts_, "%d word%s \xE2\x80\xA2 %d char%s%s", words, words == 1 ? "" : "s", chars,
                          chars == 1 ? "" : "s", dirty_ ? "" : " \xE2\x80\xA2 saved");
  }

  void notePath(int i, char *out, size_t cap) const { Storage::joinPath(out, cap, kDir, notes_[i].id); }

  void openNote(int i) {
    if (i < 0 || i >= count_) return;
    saveEditor();
    cur_ = i;
    char path[80];
    notePath(i, path, sizeof(path));
    size_t len = 0;
    char *body = Storage::readAll(path, &len, kMaxText);
    lv_textarea_set_text(ta_, body ? body : "");
    free(body);
    lv_textarea_set_cursor_pos(ta_, 0);
    lv_label_set_text(editTitle_, notes_[i].title);
    dirty_ = false;
    updateCounts();
    showEditor(true);
    if (!autosave_)
      autosave_ = lv_timer_create([](lv_timer_t *t) { static_cast<NotesApp *>(t->user_data)->saveEditor(); }, 10000,
                                  this);
  }

  void createNote(const char *text) {
    if (!notes_ || count_ >= kMax) {
      Toast::warning("Notes is full (200 notes)");
      return;
    }
    NoteMeta &m = notes_[count_];
    memset(&m, 0, sizeof(m));
    uint32_t base = (uint32_t)TimeService::now();
    for (uint32_t k = 0;; ++k) { // unique file name
      snprintf(m.id, sizeof(m.id), "n%lu.txt", (unsigned long)(base + k));
      if (find(m.id) < 0) break;
    }
    m.mtime = base;
    deriveMeta(text, m);
    ++count_;
    char path[80];
    notePath(count_ - 1, path, sizeof(path));
    Storage::writeTextAtomic(path, text);
    saveIndex();
    openNote(count_ - 1);
    if (!text[0]) lv_event_send(ta_, LV_EVENT_FOCUSED, nullptr); // brings up the keyboard
  }

  void saveEditor() {
    if (cur_ < 0 || !dirty_) return;
    const char *text = lv_textarea_get_text(ta_);
    char path[80];
    notePath(cur_, path, sizeof(path));
    if (!Storage::writeTextAtomic(path, text)) {
      Toast::error("Could not save the note");
      return;
    }
    NoteMeta &m = notes_[cur_];
    deriveMeta(text, m);
    m.mtime = Storage::mtime(path);
    if (!m.mtime) m.mtime = (uint32_t)TimeService::now();
    lv_label_set_text(editTitle_, m.title);
    saveIndex();
    dirty_ = false;
    updateCounts();
  }

  void closeEditor() {
    saveEditor();
    if (cur_ >= 0) {
      // an empty note is not kept
      const char *t = lv_textarea_get_text(ta_);
      bool empty = true;
      for (const char *p = t; *p && empty; ++p) empty = *p == ' ' || *p == '\n' || *p == '\r' || *p == '\t';
      if (empty) removeNote(cur_, false);
    }
    cur_ = -1;
    if (autosave_) lv_timer_del(autosave_);
    autosave_ = nullptr;
    lv_obj_clear_state(ta_, LV_STATE_FOCUSED);
    showEditor(false);
    refreshList();
  }

  void removeNote(int i, bool toast) {
    char path[80];
    notePath(i, path, sizeof(path));
    Storage::remove(path);
    memmove(&notes_[i], &notes_[i + 1], sizeof(NoteMeta) * (size_t)(count_ - i - 1));
    --count_;
    if (cur_ == i) cur_ = -1;
    else if (cur_ > i) --cur_;
    saveIndex();
    if (toast) Toast::info("Note deleted");
  }

  // ------------------------------------------------------------ actions
  int menuFor_ = -1;

  void noteMenu(int i) {
    saveEditor();
    menuFor_ = i;
    static const char *items[5];
    items[0] = notes_[i].pinned ? "Unpin" : "Pin to top";
    items[1] = "Share to Messages";
    items[2] = "Share to Mail";
    items[3] = "Save copy to SD";
    items[4] = "Delete";
    Ui::actionSheet(notes_[i].title, items, 5,
                    [](void *ud, int k) { static_cast<NotesApp *>(ud)->menuAction(k); }, this);
  }

  void menuAction(int k) {
    int i = menuFor_;
    if (i < 0 || i >= count_) return;
    char path[80];
    notePath(i, path, sizeof(path));
    switch (k) {
    case 0:
      notes_[i].pinned = !notes_[i].pinned;
      saveIndex();
      if (cur_ < 0) refreshList();
      break;
    case 1: {
      size_t len = 0;
      char *body = Storage::readAll(path, &len, 255);
      AppManager::launch(AppId::Messages, makeIntent("share", body ? body : ""));
      free(body);
      break;
    }
    case 2:
      AppManager::launch(AppId::Mail, makeIntent("compose_file", path));
      break;
    case 3: {
      if (!Storage::sdMounted()) {
        Toast::warning("No SD card");
        break;
      }
      char dst[96];
      Storage::joinPath(dst, sizeof(dst), SD_ROOT "/notes", notes_[i].id);
      Storage::mkdirs(SD_ROOT "/notes");
      if (Storage::copy(path, dst, nullptr, nullptr) == 1) Toast::success("Copied to /sd/notes");
      else Toast::error("Copy failed");
      break;
    }
    case 4:
      Ui::confirm("Delete note", "This note will be deleted permanently.", "Delete",
                  [](void *ud) {
                    NotesApp *self = static_cast<NotesApp *>(ud);
                    bool editing = self->cur_ == self->menuFor_;
                    self->dirty_ = false;
                    self->removeNote(self->menuFor_, true);
                    if (editing) {
                      lv_textarea_set_text(self->ta_, "");
                      self->cur_ = -1;
                      self->dirty_ = false;
                      if (self->autosave_) lv_timer_del(self->autosave_);
                      self->autosave_ = nullptr;
                      self->showEditor(false);
                    }
                    self->refreshList();
                  },
                  this, true);
      break;
    default:
      break;
    }
  }
};
} // namespace

AppBase *createNotesApp() { return new (std::nothrow) NotesApp(); }
