#include "MailApp.h"

#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "ChatService.h"
#include "MessageStores.h"
#include "Notifications.h"
#include "Settings.h"
#include "Storage.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
constexpr int kFolders = (int)MailFolder::Count;
constexpr int kPeers = 8;
constexpr int kPick = ContactsStore::kMax + kPeers;
constexpr uint32_t kAutosaveMs = 5000;
const char *const kFolderNames[kFolders] = {"Inbox", "Sent", "Drafts", "Trash"};

bool macSet(const uint8_t m[6]) {
  for (int i = 0; i < 6; ++i)
    if (m[i]) return true;
  return false;
}

void fmtWhen(time_t t, char *out, size_t cap) {
  struct tm tm;
  localtime_r(&t, &tm);
  time_t now = TimeService::now();
  if (Kit::dayStart(t) == Kit::dayStart(now)) strftime(out, cap, Settings::get().h24 ? "%H:%M" : "%I:%M %p", &tm);
  else strftime(out, cap, "%d %b", &tm);
}

void peerName(const uint8_t mac[6], char *out, size_t cap) {
  Contact c;
  PeerInfo p;
  if (ContactsStore::findByMac(mac, c)) strlcpy(out, c.name, cap);
  else if (ChatService::peerByMac(mac, p) && p.nick[0]) strlcpy(out, p.nick, cap);
  else {
    char s[18];
    macToStr(mac, s);
    strlcpy(out, s, cap);
  }
}

class MailApp : public AppBase {
public:
  AppId id() const override { return AppId::Mail; }
  const char *title() const override { return "Mail"; }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    root_ = root;
    hdr_ = Ui::header(root, "LAN Mail", LV_SYMBOL_EDIT, [](void *ud) { static_cast<MailApp *>(ud)->compose(nullptr, "", "", 0); }, this);
    lv_obj_t *body = Ui::body(root);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_bottom(body, 4, 0);
    Ui::label(body, "Device to device, not internet email", Theme::small());
    folder_ = Settings::getInt("mail", "folder", 0);
    if (folder_ < 0 || folder_ >= kFolders) folder_ = 0;
    updateTabNames();
    const char *names[kFolders] = {tabNames_[0], tabNames_[1], tabNames_[2], tabNames_[3]};
    tabs_ = Ui::tabs(
        body, names, kFolders, folder_,
        [](void *ud, int i) {
          auto *self = static_cast<MailApp *>(ud);
          self->folder_ = i;
          Settings::setInt("mail", "folder", i);
          lv_textarea_set_text(self->search_, "");
          self->refresh();
        },
        this);
    lv_obj_set_width(tabs_, lv_pct(100));
    search_ = Ui::input(body, "Search all mail", Ui::InputKind::Text, 40);
    lv_textarea_set_one_line(search_, true);
    Ui::onInputChanged(search_, [](void *ud) { static_cast<MailApp *>(ud)->refresh(); }, this);
    list_ = Ui::column(body, 6);
    lv_obj_set_width(list_, lv_pct(100));
    lv_obj_set_flex_grow(list_, 1);
    lv_obj_set_style_pad_all(list_, 0, 0);
    refresh();
    handleIntent(in);
  }

  void onIntent(const Intent &in) override { handleIntent(in); }

  void onResume() override {
    NotificationCenter::clearApp("Mail");
    if (!reader_ && !composer_) refresh();
  }

  void onPause() override {
    if (composer_) saveDraft(false);
  }

  void onDestroy() override {
    if (composer_) saveDraft(false);
    if (autosave_) lv_timer_del(autosave_);
    autosave_ = nullptr;
    lv_async_call_cancel(asyncRefresh, this);
  }

  bool onBack() override {
    if (composer_) {
      closeComposer(true);
      return true;
    }
    if (reader_) {
      closeReader();
      return true;
    }
    return false;
  }

  void onEvent(const UiEvent &ev) override {
    if (ev.type == EventType::MailSendResult) {
      Toast::show(ev.i0 ? ToastKind::Success : ToastKind::Error,
                  ev.i0 ? "Mail delivered" : "Mail not delivered - open it in Sent to retry");
      if (!reader_ && !composer_) lv_async_call(asyncRefresh, this);
    } else if (ev.type == EventType::MailReceived) {
      if (!reader_ && !composer_) lv_async_call(asyncRefresh, this);
      else updateTabNames();
    }
  }

private:
  struct Ctx {
    MailApp *app;
    int idx;
  };

  lv_obj_t *root_ = nullptr;
  Ui::Header hdr_{};
  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *search_ = nullptr;
  lv_obj_t *list_ = nullptr;
  int folder_ = 0;
  char tabNames_[kFolders][20] = {};
  uint32_t ids_[MailStore::kMax] = {};
  Ctx ctx_[MailStore::kMax] = {};

  // reader
  lv_obj_t *reader_ = nullptr;
  uint32_t readId_ = 0;

  // composer
  lv_obj_t *composer_ = nullptr;
  lv_obj_t *toBtn_ = nullptr;
  lv_obj_t *subj_ = nullptr;
  lv_obj_t *bodyTa_ = nullptr;
  lv_timer_t *autosave_ = nullptr;
  uint32_t draftId_ = 0;
  uint8_t toMac_[6] = {0};
  char toName_[40] = {0};
  bool dirty_ = false;
  uint8_t pickMac_[kPick][6] = {};
  Ctx pickCtx_[kPick] = {};

  static void asyncRefresh(void *ud) {
    auto *self = static_cast<MailApp *>(ud);
    if (!self->reader_ && !self->composer_) self->refresh();
  }

  void handleIntent(const Intent &in) {
    if (intentIs(in, "compose")) {
      uint8_t mac[6];
      if (!parseMacStr(in.str, mac)) {
        Toast::show(ToastKind::Error, "Invalid device address");
        return;
      }
      compose(mac, "", "", 0);
    } else if (intentIs(in, "compose_file")) {
      size_t len = 0;
      char *txt = Storage::readAll(in.str, &len, MailStore::kBodyMax);
      if (!txt) {
        Toast::show(ToastKind::Error, "Could not read the file");
        return;
      }
      char subj[64];
      strlcpy(subj, Storage::baseName(in.str), sizeof(subj));
      compose(nullptr, subj, txt, 0);
      free(txt);
    }
  }

  // ------------------------------------------------------------ list
  void updateTabNames() {
    for (int f = 0; f < kFolders; ++f) {
      int n = MailStore::count((MailFolder)f);
      if (f == 0) {
        uint16_t u = MailStore::unreadInbox();
        if (u) snprintf(tabNames_[f], sizeof(tabNames_[f]), "Inbox %u", (unsigned)u);
        else strlcpy(tabNames_[f], "Inbox", sizeof(tabNames_[f]));
      } else if (f == (int)MailFolder::Drafts && n) {
        snprintf(tabNames_[f], sizeof(tabNames_[f]), "Drafts %d", n);
      } else {
        strlcpy(tabNames_[f], kFolderNames[f], sizeof(tabNames_[f]));
      }
    }
    if (tabs_) lv_obj_invalidate(tabs_);
  }

  void refresh() {
    updateTabNames();
    lv_obj_clean(list_);
    const char *q = lv_textarea_get_text(search_);
    int n = 0;
    if (q[0]) {
      n = MailStore::search(q, ids_, MailStore::kMax);
    } else {
      int c = MailStore::count((MailFolder)folder_);
      for (int i = 0; i < c && n < MailStore::kMax; ++i) {
        MailHeader h;
        if (MailStore::header((MailFolder)folder_, i, h)) ids_[n++] = h.id;
      }
    }
    if (!q[0] && folder_ == (int)MailFolder::Trash && n) {
      lv_obj_t *b = Ui::button(list_, LV_SYMBOL_TRASH " Empty Trash", false, [](void *ud) { static_cast<MailApp *>(ud)->emptyTrash(); }, this);
      lv_obj_set_width(b, lv_pct(100));
    }
    for (int i = 0; i < n; ++i) {
      MailHeader h;
      if (!MailStore::find(ids_[i], h)) continue;
      addRow(i, h, q[0] != 0);
    }
    if (n == 0) {
      static const char *const kEmpty[kFolders] = {"No mail yet. Other PocketlumeOS devices on your LAN can mail you.",
                                                   "Nothing sent yet.", "No drafts.", "Trash is empty."};
      Ui::emptyState(list_, IconId::Mail, q[0] ? "No mail matches your search." : kEmpty[folder_]);
    }
  }

  void addRow(int i, const MailHeader &h, bool showFolder) {
    ctx_[i] = Ctx{this, i};
    char when[16], sub[200], title[64];
    fmtWhen(h.ts, when, sizeof(when));
    bool outgoing = h.folder == MailFolder::Sent || h.folder == MailFolder::Drafts;
    snprintf(title, sizeof(title), "%s%s", outgoing ? "To: " : "", outgoing ? (h.to[0] ? h.to : "(no recipient)") : (h.from[0] ? h.from : "Unknown"));
    const char *state = h.state == MailState::Failed ? "Not delivered  \xE2\x80\xA2  " : h.state == MailState::Sending ? "Sending...  \xE2\x80\xA2  " : "";
    snprintf(sub, sizeof(sub), "%s%s%s%s\n%s", showFolder ? kFolderNames[(int)h.folder] : "", showFolder ? "  \xE2\x80\xA2  " : "", state,
             h.subject[0] ? h.subject : "(no subject)", h.snippet);
    Ui::RowOpts o;
    o.icon = IconId::Mail;
    o.accentIcon = !h.read && h.folder == MailFolder::Inbox;
    o.subtitle = sub;
    o.right = when;
    lv_obj_t *row = Ui::listRow(list_, title, o,
                                [](void *ud) {
                                  auto *c = static_cast<Ctx *>(ud);
                                  c->app->openMail(c->app->ids_[c->idx]);
                                },
                                &ctx_[i]);
    if (!h.read && h.folder == MailFolder::Inbox) lv_obj_set_style_text_color(Ui::rowTitle(row), Theme::pal().accent, 0);
    if (h.state == MailState::Failed) lv_obj_set_style_text_color(Ui::rowSubtitle(row), Theme::pal().error, 0);
  }

  void emptyTrash() {
    Ui::confirm("Empty Trash", "Permanently delete every mail in Trash? This can't be undone.", "Delete",
                [](void *ud) {
                  auto *self = static_cast<MailApp *>(ud);
                  uint32_t ids[MailStore::kMax];
                  int n = 0;
                  int c = MailStore::count(MailFolder::Trash);
                  for (int i = 0; i < c && n < MailStore::kMax; ++i) {
                    MailHeader h;
                    if (MailStore::header(MailFolder::Trash, i, h)) ids[n++] = h.id;
                  }
                  for (int i = 0; i < n; ++i) MailStore::remove(ids[i]);
                  Toast::show(ToastKind::Success, "Trash emptied");
                  lv_async_call(asyncRefresh, self);
                },
                this, true);
  }

  // ------------------------------------------------------------ reader
  lv_obj_t *overlay() {
    lv_obj_t *o = Ui::column(root_, 8);
    lv_obj_add_style(o, Theme::screen(), 0);
    lv_obj_set_pos(o, 0, Ui::kHeaderH);
    lv_obj_set_size(o, lv_obj_get_width(root_), lv_obj_get_height(root_) - Ui::kHeaderH);
    lv_obj_set_style_pad_bottom(o, 24, 0);
    if (hdr_.action) lv_obj_add_flag(hdr_.action, LV_OBJ_FLAG_HIDDEN);
    return o;
  }

  void openMail(uint32_t id) {
    MailHeader h;
    if (!MailStore::find(id, h)) return;
    if (h.folder == MailFolder::Drafts) {
      char *b = MailStore::loadBody(id);
      compose(macSet(h.peerMac) ? h.peerMac : nullptr, h.subject, b ? b : "", id);
      free(b);
      return;
    }
    if (!h.read) MailStore::markRead(id, true);
    readId_ = id;
    reader_ = overlay();
    lv_label_set_text(hdr_.title, kFolderNames[(int)h.folder]);
    Ui::labelWrap(reader_, h.subject[0] ? h.subject : "(no subject)", Theme::title());
    char line[96], when[40];
    struct tm tm;
    localtime_r(&h.ts, &tm);
    strftime(when, sizeof(when), Settings::get().h24 ? "%a %d %b %Y, %H:%M" : "%a %d %b %Y, %I:%M %p", &tm);
    snprintf(line, sizeof(line), "From: %s", h.from[0] ? h.from : "Unknown");
    Ui::label(reader_, line, Theme::small());
    snprintf(line, sizeof(line), "To: %s", h.to[0] ? h.to : "-");
    Ui::label(reader_, line, Theme::small());
    Ui::label(reader_, when, Theme::small());
    if (h.state == MailState::Failed || h.state == MailState::Sending) {
      lv_obj_t *c = Ui::card(reader_);
      lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
      Ui::labelWrap(c, h.state == MailState::Failed ? "This mail was not delivered." : "Sending...", Theme::muted());
      if (h.state == MailState::Failed)
        Ui::button(c, LV_SYMBOL_REFRESH " Retry send", true, [](void *ud) { static_cast<MailApp *>(ud)->retrySend(); }, this);
    }
    lv_obj_t *r = Ui::row(reader_, 6);
    if (h.folder == MailFolder::Inbox)
      Ui::button(r, "Reply", true, [](void *ud) { static_cast<MailApp *>(ud)->reply(); }, this);
    Ui::button(r, "Forward", false, [](void *ud) { static_cast<MailApp *>(ud)->forward(); }, this);
    if (h.folder == MailFolder::Trash) {
      Ui::button(r, "Restore", false, [](void *ud) { static_cast<MailApp *>(ud)->restore(); }, this);
      Ui::iconButton(r, LV_SYMBOL_TRASH, [](void *ud) { static_cast<MailApp *>(ud)->deletePermanently(); }, this);
    } else {
      Ui::iconButton(r, LV_SYMBOL_TRASH, [](void *ud) { static_cast<MailApp *>(ud)->trash(); }, this);
    }
    Ui::divider(reader_);
    char *b = MailStore::loadBody(id);
    Ui::labelWrap(reader_, b && b[0] ? b : "(empty message)");
    free(b);
  }

  void closeReader() {
    if (reader_) lv_obj_del(reader_);
    reader_ = nullptr;
    readId_ = 0;
    lv_label_set_text(hdr_.title, "LAN Mail");
    if (hdr_.action) lv_obj_clear_flag(hdr_.action, LV_OBJ_FLAG_HIDDEN);
    refresh();
  }

  void retrySend() {
    MailHeader h;
    if (!MailStore::find(readId_, h) || !macSet(h.peerMac)) return;
    uint32_t req = ChatService::sendMail(h.peerMac, h.id);
    if (req) track(req);
    Toast::show(ToastKind::Info, "Sending...");
    closeReader();
  }

  void trash() {
    MailStore::move(readId_, MailFolder::Trash);
    Kit::undoBar(root_, "Moved to Trash", [](void *ud) {
      auto *self = static_cast<MailApp *>(ud);
      if (self->lastTrashed_) {
        MailStore::move(self->lastTrashed_, self->lastFolder_);
        lv_async_call(asyncRefresh, self);
      }
    }, this);
    MailHeader h;
    lastTrashed_ = readId_;
    lastFolder_ = MailStore::find(readId_, h) && h.state == MailState::Received ? MailFolder::Inbox : MailFolder::Sent;
    closeReader();
  }
  uint32_t lastTrashed_ = 0;
  MailFolder lastFolder_ = MailFolder::Inbox;

  void restore() {
    MailHeader h;
    if (!MailStore::find(readId_, h)) return;
    MailStore::move(readId_, h.state == MailState::Received ? MailFolder::Inbox : h.state == MailState::Draft ? MailFolder::Drafts : MailFolder::Sent);
    Toast::show(ToastKind::Success, "Restored");
    closeReader();
  }

  void deletePermanently() {
    Ui::confirm("Delete mail", "Delete this mail permanently? This can't be undone.", "Delete",
                [](void *ud) {
                  auto *self = static_cast<MailApp *>(ud);
                  MailStore::remove(self->readId_);
                  self->closeReader();
                },
                this, true);
  }

  void quoted(const MailHeader &h, const char *prefix, char *subj, size_t scap, char *out, size_t cap) {
    if (!strncmp(h.subject, prefix, strlen(prefix))) strlcpy(subj, h.subject, scap);
    else snprintf(subj, scap, "%s%s", prefix, h.subject);
    char *b = MailStore::loadBody(h.id);
    char when[32];
    struct tm tm;
    localtime_r(&h.ts, &tm);
    strftime(when, sizeof(when), "%d %b %Y %H:%M", &tm);
    size_t n = (size_t)snprintf(out, cap, "\n\n--- On %s, %s wrote:\n", when, h.from[0] ? h.from : "someone");
    if (n >= cap) n = cap - 1;
    const char *src = b ? b : "";
    bool bol = true;
    for (const char *p = src; *p && n + 4 < cap; ++p) {
      if (bol) {
        out[n++] = '>';
        out[n++] = ' ';
      }
      out[n++] = *p;
      bol = *p == '\n';
    }
    out[n < cap ? n : cap - 1] = 0;
    free(b);
  }

  void reply() {
    MailHeader h;
    if (!MailStore::find(readId_, h)) return;
    char subj[64];
    char *body = static_cast<char *>(heap_caps_malloc(MailStore::kBodyMax, MALLOC_CAP_SPIRAM));
    if (!body) return;
    quoted(h, "Re: ", subj, sizeof(subj), body, MailStore::kBodyMax);
    closeReader();
    compose(h.peerMac, subj, body, 0);
    heap_caps_free(body);
  }

  void forward() {
    MailHeader h;
    if (!MailStore::find(readId_, h)) return;
    char subj[64];
    char *body = static_cast<char *>(heap_caps_malloc(MailStore::kBodyMax, MALLOC_CAP_SPIRAM));
    if (!body) return;
    quoted(h, "Fwd: ", subj, sizeof(subj), body, MailStore::kBodyMax);
    closeReader();
    compose(nullptr, subj, body, 0);
    heap_caps_free(body);
  }

  // ------------------------------------------------------------ composer
  void compose(const uint8_t *mac, const char *subject, const char *body, uint32_t draftId) {
    if (composer_) closeComposer(true);
    if (reader_) {
      lv_obj_del(reader_);
      reader_ = nullptr;
    }
    draftId_ = draftId;
    memset(toMac_, 0, sizeof(toMac_));
    toName_[0] = 0;
    if (mac && macSet(mac)) {
      memcpy(toMac_, mac, 6);
      peerName(mac, toName_, sizeof(toName_));
    }
    composer_ = overlay();
    lv_label_set_text(hdr_.title, draftId ? "Edit draft" : "New mail");
    toBtn_ = Ui::button(composer_, "", false, [](void *ud) { static_cast<MailApp *>(ud)->pickRecipient(); }, this);
    lv_obj_set_width(toBtn_, lv_pct(100));
    updateTo();
    subj_ = Ui::input(composer_, "Subject", Ui::InputKind::Text, 60);
    lv_textarea_set_one_line(subj_, true);
    lv_textarea_set_text(subj_, subject);
    bodyTa_ = Ui::input(composer_, "Message", Ui::InputKind::Multiline, MailStore::kBodyMax - 1);
    lv_obj_set_height(bodyTa_, 170);
    lv_textarea_set_text(bodyTa_, body);
    lv_textarea_set_cursor_pos(bodyTa_, 0);
    Ui::onInputChanged(subj_, [](void *ud) { static_cast<MailApp *>(ud)->dirty_ = true; }, this);
    Ui::onInputChanged(bodyTa_, [](void *ud) { static_cast<MailApp *>(ud)->dirty_ = true; }, this);
    lv_obj_t *r = Ui::row(composer_, 8);
    lv_obj_t *send = Ui::button(r, LV_SYMBOL_RIGHT " Send", true, [](void *ud) { static_cast<MailApp *>(ud)->send(); }, this);
    lv_obj_set_flex_grow(send, 1);
    Ui::iconButton(r, LV_SYMBOL_TRASH, [](void *ud) { static_cast<MailApp *>(ud)->discard(); }, this);
    dirty_ = false;
    autosave_ = lv_timer_create(
        [](lv_timer_t *t) {
          auto *self = static_cast<MailApp *>(t->user_data);
          if (self->dirty_) self->saveDraft(false);
        },
        kAutosaveMs, this);
  }

  void updateTo() {
    char t[64];
    snprintf(t, sizeof(t), "To: %s", toName_[0] ? toName_ : "choose a device...");
    Ui::setButtonText(toBtn_, t);
  }

  bool composerEmpty() const {
    return !macSet(toMac_) && !lv_textarea_get_text(subj_)[0] && !lv_textarea_get_text(bodyTa_)[0];
  }

  void fillHeader(MailHeader &h, MailFolder f, MailState st) {
    h = MailHeader{};
    h.id = draftId_;
    h.folder = f;
    h.state = st;
    h.read = true;
    h.ts = TimeService::now();
    memcpy(h.peerMac, toMac_, 6);
    strlcpy(h.from, Settings::get().nick, sizeof(h.from));
    strlcpy(h.to, toName_, sizeof(h.to));
    strlcpy(h.subject, lv_textarea_get_text(subj_), sizeof(h.subject));
  }

  void saveDraft(bool announce) {
    if (!composer_) return;
    dirty_ = false;
    if (composerEmpty()) return;
    MailHeader h;
    fillHeader(h, MailFolder::Drafts, MailState::Draft);
    draftId_ = MailStore::save(h, lv_textarea_get_text(bodyTa_));
    if (announce) Toast::show(ToastKind::Info, "Saved to Drafts");
  }

  void closeComposer(bool keepDraft) {
    if (!composer_) return;
    if (keepDraft) {
      if (composerEmpty()) {
        if (draftId_) MailStore::remove(draftId_);
      } else {
        saveDraft(true);
      }
    }
    if (autosave_) lv_timer_del(autosave_);
    autosave_ = nullptr;
    lv_obj_del(composer_);
    composer_ = toBtn_ = subj_ = bodyTa_ = nullptr;
    draftId_ = 0;
    lv_label_set_text(hdr_.title, "LAN Mail");
    if (hdr_.action) lv_obj_clear_flag(hdr_.action, LV_OBJ_FLAG_HIDDEN);
    refresh();
  }

  void discard() {
    Ui::confirm("Discard mail", "Discard this mail? The draft is deleted.", "Discard",
                [](void *ud) {
                  auto *self = static_cast<MailApp *>(ud);
                  if (self->draftId_) MailStore::remove(self->draftId_);
                  self->draftId_ = 0;
                  self->closeComposer(false);
                },
                this, true);
  }

  void send() {
    if (!macSet(toMac_)) {
      Toast::show(ToastKind::Warning, "Choose a recipient device");
      return;
    }
    if (!lv_textarea_get_text(subj_)[0] && !lv_textarea_get_text(bodyTa_)[0]) {
      Toast::show(ToastKind::Warning, "Write a subject or a message");
      return;
    }
    if (!ChatService::ready()) {
      Toast::show(ToastKind::Error, "Radio is not ready yet");
      return;
    }
    MailHeader h;
    fillHeader(h, MailFolder::Sent, MailState::Sending);
    uint32_t id = MailStore::save(h, lv_textarea_get_text(bodyTa_));
    if (!id) {
      Toast::show(ToastKind::Error, "Could not save the mail");
      return;
    }
    uint32_t req = ChatService::sendMail(toMac_, id);
    if (req) track(req);
    Toast::show(ToastKind::Info, "Sending...");
    draftId_ = 0;
    closeComposer(false);
  }

  void pickRecipient() {
    lv_obj_t *col = Ui::sheet("Send to", 400);
    int k = 0;
    auto add = [&](const uint8_t mac[6], const char *name, const char *sub) {
      if (k >= kPick) return;
      for (int j = 0; j < k; ++j)
        if (!memcmp(pickMac_[j], mac, 6)) return;
      memcpy(pickMac_[k], mac, 6);
      pickCtx_[k] = Ctx{this, k};
      Ui::RowOpts o;
      o.icon = IconId::Person;
      o.subtitle = sub;
      Ui::listRow(col, name, o,
                  [](void *ud) {
                    auto *c = static_cast<Ctx *>(ud);
                    MailApp *self = c->app;
                    memcpy(self->toMac_, self->pickMac_[c->idx], 6);
                    peerName(self->toMac_, self->toName_, sizeof(self->toName_));
                    self->dirty_ = true;
                    Ui::closeModal();
                    self->updateTo();
                  },
                  &pickCtx_[k]);
      ++k;
    };
    PeerInfo peers[kPeers];
    int n = ChatService::peers(peers, kPeers);
    for (int i = 0; i < n; ++i) {
      char name[40];
      peerName(peers[i].mac, name, sizeof(name));
      add(peers[i].mac, name, "Online now");
    }
    int nc = ContactsStore::count();
    for (int i = 0; i < nc; ++i) {
      Contact c;
      if (!ContactsStore::get(i, c) || !macSet(c.mac)) continue;
      char s[18];
      macToStr(c.mac, s);
      add(c.mac, c.name, s);
    }
    if (k == 0) Ui::labelWrap(col, "No devices yet. Add a contact with an PocketlumeOS address, or enter one.", Theme::muted());
    Ui::button(col, "Enter device address", false,
               [](void *ud) {
                 Ui::closeModal();
                 Ui::prompt("Device address", "", "Use",
                            [](void *u, const char *text) {
                              auto *self = static_cast<MailApp *>(u);
                              uint8_t mac[6];
                              if (!parseMacStr(text, mac) || macIsBroadcast(mac) || !macSet(mac)) {
                                Toast::show(ToastKind::Error, "Use the form A1:B2:C3:D4:E5:F6");
                                return;
                              }
                              if (!self->composer_) return;
                              memcpy(self->toMac_, mac, 6);
                              peerName(mac, self->toName_, sizeof(self->toName_));
                              self->dirty_ = true;
                              self->updateTo();
                            },
                            ud);
               },
               this);
  }
};
} // namespace

AppBase *createMailApp() { return new (std::nothrow) MailApp(); }
