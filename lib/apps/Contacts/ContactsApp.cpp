#include "ContactsApp.h"

#include <ctype.h>
#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "ChatService.h"
#include "MessageStores.h"
#include "Settings.h"
#include "Toast.h"

namespace {
constexpr int kPage = 60;

bool macSet(const uint8_t m[6]) {
  for (int i = 0; i < 6; ++i)
    if (m[i]) return true;
  return false;
}

// MECARD (as used by QR contact codes); ';' ':' ',' '\' are escaped.
void mecardAppend(char *out, size_t cap, const char *key, const char *val) {
  if (!val || !val[0]) return;
  strlcat(out, key, cap);
  strlcat(out, ":", cap);
  size_t n = strlen(out);
  for (const char *p = val; *p && n + 2 < cap; ++p) {
    if (*p == ';' || *p == ':' || *p == ',' || *p == '\\') out[n++] = '\\';
    out[n++] = *p;
  }
  out[n] = 0;
  strlcat(out, ";", cap);
}

class ContactsApp : public AppBase {
public:
  AppId id() const override { return AppId::Contacts; }
  const char *title() const override { return "Contacts"; }

  ~ContactsApp() override { heap_caps_free(all_); }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    root_ = root;
    all_ = static_cast<Contact *>(heap_caps_calloc(ContactsStore::kMax, sizeof(Contact), MALLOC_CAP_SPIRAM));
    listView_ = Ui::plain(root);
    lv_obj_set_size(listView_, 320, 432);
    Ui::header(listView_, "Contacts", LV_SYMBOL_PLUS, [](void *ud) { static_cast<ContactsApp *>(ud)->edit(0, ""); },
               this);
    body_ = Ui::body(listView_);
    search_ = Ui::input(body_, "Search", Ui::InputKind::Text, 30);
    Ui::onInputChanged(search_,
                       [](void *ud) {
                         ContactsApp *self = static_cast<ContactsApp *>(ud);
                         self->shown_ = kPage;
                         self->refresh();
                       },
                       this);
    rows_ = Ui::plain(body_);
    lv_obj_set_size(rows_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(rows_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rows_, 4, 0);
    detail_ = Ui::plain(root);
    lv_obj_set_size(detail_, 320, 432);
    lv_obj_add_flag(detail_, LV_OBJ_FLAG_HIDDEN);
    refresh();
    if (in.action) onIntent(in);
  }

  void onIntent(const Intent &in) override {
    if (intentIs(in, "add")) edit(0, in.str);
  }

  void onResume() override {
    if (!lv_obj_has_flag(detail_, LV_OBJ_FLAG_HIDDEN)) showDetail(detailId_);
    else refresh();
  }

  bool onBack() override {
    if (lv_obj_has_flag(detail_, LV_OBJ_FLAG_HIDDEN)) return false;
    closeDetail();
    return true;
  }

  void onDestroy() override { lv_async_call_cancel(asyncRefresh, this); }

private:
  struct Ctx {
    ContactsApp *app;
    uint32_t id;
  };
  lv_obj_t *root_ = nullptr;
  lv_obj_t *listView_ = nullptr;
  lv_obj_t *body_ = nullptr;
  lv_obj_t *search_ = nullptr;
  lv_obj_t *rows_ = nullptr;
  lv_obj_t *detail_ = nullptr;
  Contact *all_ = nullptr;
  int count_ = 0;
  int shown_ = kPage;
  uint32_t detailId_ = 0;
  Ctx ctx_[ContactsStore::kMax * 2]; // favourites can appear twice
  int ctxN_ = 0;
  // editor
  Contact edit_;
  lv_obj_t *eName_ = nullptr;
  lv_obj_t *ePhone_ = nullptr;
  lv_obj_t *eEmail_ = nullptr;
  lv_obj_t *eMac_ = nullptr;
  lv_obj_t *eSip_ = nullptr;
  lv_obj_t *eNote_ = nullptr;

  static void asyncRefresh(void *ud) { static_cast<ContactsApp *>(ud)->refresh(); }

  Ctx *ctxFor(uint32_t id) {
    if (ctxN_ >= (int)(sizeof(ctx_) / sizeof(ctx_[0]))) return nullptr;
    ctx_[ctxN_] = Ctx{this, id};
    return &ctx_[ctxN_++];
  }

  // ------------------------------------------------------------ list
  void refresh() {
    lv_obj_clean(rows_);
    ctxN_ = 0;
    if (!all_) {
      Ui::labelWrap(rows_, "Not enough memory to open Contacts.", Theme::error());
      return;
    }
    count_ = ContactsStore::count();
    for (int i = 0; i < count_; ++i) ContactsStore::get(i, all_[i]);
    const char *q = lv_textarea_get_text(search_);
    // "My card"
    if (!q[0]) {
      Ui::RowOpts o;
      o.icon = IconId::Person;
      o.subtitle = "This device: nickname, MAC and QR code";
      o.chevron = true;
      o.accentIcon = true;
      Ui::listRow(rows_, "My card", o, [](void *ud) { static_cast<ContactsApp *>(ud)->myCard(); }, this);
    }
    int matched = 0, shown = 0;
    // favourites first (only without a search), then A-Z with letter headings
    if (!q[0]) {
      bool any = false;
      for (int i = 0; i < count_; ++i) {
        if (!all_[i].fav) continue;
        if (!any) Ui::sectionTitle(rows_, LV_SYMBOL_OK " Favourites");
        any = true;
        addRow(all_[i]);
      }
    }
    char letter = 0;
    for (int i = 0; i < count_; ++i) {
      Contact &c = all_[i];
      if (q[0] && !Kit::containsNoCase(c.name, q) && !Kit::containsNoCase(c.phone, q) && !Kit::containsNoCase(c.email, q))
        continue;
      ++matched;
      if (shown >= shown_) continue;
      char first = (char)toupper((unsigned char)c.name[0]);
      if (!isalpha((unsigned char)first)) first = '#';
      if (first != letter) {
        letter = first;
        char h[2] = {first, 0};
        Ui::sectionTitle(rows_, h);
      }
      addRow(c);
      ++shown;
    }
    if (!matched) {
      Ui::emptyState(rows_, IconId::Contacts, q[0] ? "No contacts match." : "No contacts yet. Tap + to add one.");
    } else if (matched > shown) {
      char more[32];
      snprintf(more, sizeof(more), "Show more (%d)", matched - shown);
      lv_obj_t *b = Ui::button(rows_, more, false,
                               [](void *ud) {
                                 ContactsApp *self = static_cast<ContactsApp *>(ud);
                                 self->shown_ += kPage;
                                 self->refresh();
                               },
                               this);
      lv_obj_set_width(b, lv_pct(100));
    }
  }

  void addRow(const Contact &c) {
    Ctx *x = ctxFor(c.id);
    if (!x) return;
    Ui::RowOpts o;
    o.subtitle = c.phone[0] ? c.phone : (c.email[0] ? c.email : (macSet(c.mac) ? "Pocketlume device" : ""));
    lv_obj_t *row = Ui::listRow(rows_, c.name, o,
                                [](void *ud) {
                                  Ctx *x = static_cast<Ctx *>(ud);
                                  x->app->showDetail(x->id);
                                },
                                x);
    lv_obj_t *av = Ui::avatar(row, c.name, c.color, 36);
    lv_obj_move_to_index(av, 0);
  }

  // ------------------------------------------------------------ detail
  void showDetail(uint32_t id) {
    Contact c;
    if (!ContactsStore::byId(id, c)) {
      closeDetail();
      return;
    }
    detailId_ = id;
    lv_obj_clean(detail_);
    Ui::header(detail_, "", LV_SYMBOL_EDIT,
               [](void *ud) {
                 ContactsApp *self = static_cast<ContactsApp *>(ud);
                 self->edit(self->detailId_, "");
               },
               this);
    lv_obj_t *b = Ui::body(detail_);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::avatar(b, c.name, c.color, 84);
    lv_obj_t *nm = Ui::label(b, c.name, Theme::title());
    lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
    bool hasMac = macSet(c.mac);
    // quick actions
    lv_obj_t *acts = Ui::row(b, 8);
    lv_obj_set_width(acts, lv_pct(100));
    struct Act {
      const char *text;
      bool enabled;
      Ui::Cb cb;
    };
    const Act acts4[] = {
        {LV_SYMBOL_CALL " Call", c.phone[0] || hasMac, [](void *ud) { static_cast<ContactsApp *>(ud)->call(); }},
        {LV_SYMBOL_ENVELOPE " Text", hasMac, [](void *ud) { static_cast<ContactsApp *>(ud)->message(); }},
        {LV_SYMBOL_EDIT " Mail", hasMac, [](void *ud) { static_cast<ContactsApp *>(ud)->mail(); }},
    };
    for (const Act &a : acts4) {
      lv_obj_t *btn = Ui::button(acts, a.text, false, a.cb, this);
      lv_obj_set_flex_grow(btn, 1);
      if (!a.enabled) lv_obj_add_state(btn, LV_STATE_DISABLED);
    }
    if (!hasMac) Ui::labelWrap(b, "Text and Mail need the contact's Pocketlume device MAC.", Theme::small());
    if (c.sip[0]) {
      lv_obj_t *ic = Ui::button(b, LV_SYMBOL_CALL " Internet call", false, [](void *ud) { static_cast<ContactsApp *>(ud)->sipCall(); }, this);
      lv_obj_set_width(ic, lv_pct(100));
    }
    lv_obj_t *card = Ui::card(b);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 6, 0);
    if (c.phone[0]) Kit::kvRow(card, "Phone", c.phone);
    if (c.email[0]) Kit::kvRow(card, "Email", c.email);
    if (c.sip[0]) Kit::kvRow(card, "SIP", c.sip);
    if (hasMac) {
      char m[18];
      macToStr(c.mac, m);
      Kit::kvRow(card, "Device", m);
      PeerInfo pi;
      Kit::kvRow(card, "Status", ChatService::peerByMac(c.mac, pi) ? "Online now" : "Not seen recently");
    }
    if (c.note[0]) {
      Ui::label(card, "Note", Theme::small());
      Ui::labelWrap(card, c.note, Theme::text());
    }
    if (!c.phone[0] && !c.email[0] && !hasMac && !c.sip[0] && !c.note[0]) Ui::label(card, "No details yet.", Theme::muted());
    Ui::toggleRow(b, "Favourite", c.fav,
                  [](void *ud, int on) {
                    ContactsApp *self = static_cast<ContactsApp *>(ud);
                    Contact x;
                    if (!ContactsStore::byId(self->detailId_, x)) return;
                    x.fav = on != 0;
                    ContactsStore::update(x);
                  },
                  this);
    lv_obj_t *qr = Ui::button(b, "Share as QR code", false, [](void *ud) { static_cast<ContactsApp *>(ud)->shareQr(); },
                              this);
    lv_obj_set_width(qr, lv_pct(100));
    lv_obj_t *del = Ui::button(b, LV_SYMBOL_TRASH " Delete contact", false,
                               [](void *ud) {
                                 Ui::confirm("Delete contact", "This contact will be deleted permanently.", "Delete",
                                             [](void *u) {
                                               ContactsApp *self = static_cast<ContactsApp *>(u);
                                               ContactsStore::remove(self->detailId_);
                                               self->closeDetail();
                                               Toast::info("Contact deleted");
                                             },
                                             ud, true);
                               },
                               this);
    lv_obj_set_width(del, lv_pct(100));
    lv_obj_set_style_text_color(del, Theme::pal().error, 0);
    lv_obj_add_flag(listView_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(detail_, LV_OBJ_FLAG_HIDDEN);
  }

  void closeDetail() {
    lv_obj_add_flag(detail_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(listView_, LV_OBJ_FLAG_HIDDEN);
    detailId_ = 0;
    lv_async_call(asyncRefresh, this);
  }

  void call() {
    Contact c;
    if (!ContactsStore::byId(detailId_, c)) return;
    // intercom when linked to a device, otherwise dial the number
    if (macSet(c.mac)) {
      char hex[13];
      macToHex(c.mac, hex);
      AppManager::launch(AppId::Phone, makeIntent("call", hex));
    } else {
      AppManager::launch(AppId::Phone, makeIntent("dial", c.phone));
    }
  }

  void sipCall() {
    Contact c;
    if (!ContactsStore::byId(detailId_, c) || !c.sip[0]) return;
    AppManager::launch(AppId::Phone, makeIntent("sip_call", c.sip));
  }

  void message() {
    Contact c;
    if (!ContactsStore::byId(detailId_, c) || !macSet(c.mac)) return;
    char hex[13];
    macToHex(c.mac, hex);
    AppManager::launch(AppId::Messages, makeIntent("thread", hex));
  }

  void mail() {
    Contact c;
    if (!ContactsStore::byId(detailId_, c) || !macSet(c.mac)) return;
    char hex[13];
    macToHex(c.mac, hex);
    AppManager::launch(AppId::Mail, makeIntent("compose", hex));
  }

  void shareQr() {
    Contact c;
    if (!ContactsStore::byId(detailId_, c)) return;
    char card[256] = "MECARD:";
    mecardAppend(card, sizeof(card), "N", c.name);
    mecardAppend(card, sizeof(card), "TEL", c.phone);
    mecardAppend(card, sizeof(card), "EMAIL", c.email);
    if (macSet(c.mac)) {
      char m[32] = "POCKETLUME ";
      char hex[13];
      macToHex(c.mac, hex);
      strlcat(m, hex, sizeof(m));
      mecardAppend(card, sizeof(card), "NOTE", m);
    }
    strlcat(card, ";", sizeof(card));
    AppManager::launch(AppId::Camera, makeIntent("mecard", card));
  }

  void myCard() {
    uint8_t mac[6];
    ChatService::myMac(mac);
    char m[18], hex[13];
    macToStr(mac, m);
    macToHex(mac, hex);
    SysSettings s = Settings::get();
    lv_obj_t *box = Ui::sheet("My card", 330);
    lv_obj_t *r = Ui::row(box, 12);
    Ui::avatar(r, s.nick, 0, 56);
    lv_obj_t *col = Ui::plain(r);
    lv_obj_set_size(col, 200, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    Ui::label(col, s.nick, Theme::title());
    Ui::label(col, m, Theme::muted());
    Ui::labelWrap(box,
                  "Other PocketlumeOS devices can add this MAC to a contact to call, text and mail you. Change the "
                  "nickname in Settings > Profile.",
                  Theme::small());
    lv_obj_t *qr = Ui::button(box, "Show QR", true,
                              [](void *) {
                                uint8_t mac[6];
                                ChatService::myMac(mac);
                                char hex[13], note[32] = "POCKETLUME ";
                                macToHex(mac, hex);
                                strlcat(note, hex, sizeof(note));
                                char card[128] = "MECARD:";
                                mecardAppend(card, sizeof(card), "N", Settings::get().nick);
                                mecardAppend(card, sizeof(card), "NOTE", note);
                                strlcat(card, ";", sizeof(card));
                                Ui::closeModal();
                                AppManager::launch(AppId::Camera, makeIntent("mecard", card));
                              },
                              nullptr);
    lv_obj_set_width(qr, lv_pct(100));
  }

  // ------------------------------------------------------------ editor
  void edit(uint32_t id, const char *phone) {
    if (!id && ContactsStore::count() >= ContactsStore::kMax) {
      Toast::warning("Contacts is full (200)");
      return;
    }
    memset(&edit_, 0, sizeof(edit_));
    if (id && !ContactsStore::byId(id, edit_)) return;
    if (!id) {
      // "add" from Phone: a SIP address (internet call) or a phone number
      if (phone && (strchr(phone, '@') || !strncmp(phone, "sip:", 4)))
        strlcpy(edit_.sip, !strncmp(phone, "sip:", 4) ? phone + 4 : phone, sizeof(edit_.sip));
      else strlcpy(edit_.phone, phone ? phone : "", sizeof(edit_.phone));
      edit_.color = (uint8_t)Kit::randBelow(8);
    }
    lv_obj_t *box = Ui::sheet(id ? "Edit contact" : "New contact", 450);
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) {
          ContactsApp *self = static_cast<ContactsApp *>(lv_event_get_user_data(e));
          self->eName_ = self->ePhone_ = self->eEmail_ = self->eMac_ = self->eSip_ = self->eNote_ = nullptr;
        },
        LV_EVENT_DELETE, this);
    eName_ = Ui::input(box, "Name", Ui::InputKind::Text, sizeof(Contact::name) - 1);
    lv_textarea_set_text(eName_, edit_.name);
    ePhone_ = Ui::input(box, "Phone", Ui::InputKind::Text, sizeof(Contact::phone) - 1);
    lv_textarea_set_accepted_chars(ePhone_, "+0123456789 -()*#");
    lv_textarea_set_text(ePhone_, edit_.phone);
    eEmail_ = Ui::input(box, "Email", Ui::InputKind::Text, sizeof(Contact::email) - 1);
    lv_textarea_set_text(eEmail_, edit_.email);
    eMac_ = Ui::input(box, "Device MAC (optional) AA:BB:CC:DD:EE:FF", Ui::InputKind::Text, 17);
    if (macSet(edit_.mac)) {
      char m[18];
      macToStr(edit_.mac, m);
      lv_textarea_set_text(eMac_, m);
    }
    eSip_ = Ui::input(box, "SIP address (optional) alice@sip.linphone.org", Ui::InputKind::Text, sizeof(Contact::sip) - 1);
    lv_textarea_set_text(eSip_, edit_.sip);
    eNote_ = Ui::input(box, "Note", Ui::InputKind::Text, sizeof(Contact::note) - 1);
    lv_textarea_set_text(eNote_, edit_.note);
    lv_obj_t *save = Ui::button(box, "Save", true, [](void *ud) { static_cast<ContactsApp *>(ud)->commit(); }, this);
    lv_obj_set_width(save, lv_pct(100));
    if (!id) lv_event_send(eName_, LV_EVENT_FOCUSED, nullptr);
  }

  void commit() {
    if (!eName_) return;
    Kit::firstLine(lv_textarea_get_text(eName_), edit_.name, sizeof(edit_.name));
    if (!edit_.name[0]) {
      Toast::warning("Enter a name");
      return;
    }
    Kit::firstLine(lv_textarea_get_text(ePhone_), edit_.phone, sizeof(edit_.phone));
    Kit::firstLine(lv_textarea_get_text(eEmail_), edit_.email, sizeof(edit_.email));
    if (edit_.email[0] && (!strchr(edit_.email, '@') || strchr(edit_.email, ' '))) {
      Toast::warning("That email address does not look right");
      return;
    }
    char mac[24];
    Kit::firstLine(lv_textarea_get_text(eMac_), mac, sizeof(mac));
    if (mac[0]) {
      uint8_t m[6];
      if (!parseMacStr(mac, m) || macIsBroadcast(m) || !macSet(m)) {
        Toast::warning("MAC must look like AA:BB:CC:DD:EE:FF");
        return;
      }
      memcpy(edit_.mac, m, 6);
    } else {
      memset(edit_.mac, 0, 6);
    }
    char sip[sizeof(edit_.sip)];
    Kit::firstLine(lv_textarea_get_text(eSip_), sip, sizeof(sip));
    const char *sp = !strncmp(sip, "sip:", 4) ? sip + 4 : sip;
    for (const char *p = sp; *p; ++p)
      if (*p == ' ' || *p == '<' || *p == '>' || *p == '"') {
        Toast::warning("SIP address looks like alice or alice@sip.linphone.org");
        return;
      }
    strlcpy(edit_.sip, sp, sizeof(edit_.sip));
    Kit::firstLine(lv_textarea_get_text(eNote_), edit_.note, sizeof(edit_.note));
    uint32_t id = edit_.id;
    if (id) ContactsStore::update(edit_);
    else id = ContactsStore::add(edit_);
    if (!id) {
      Toast::error("Could not save the contact");
      return;
    }
    Ui::closeModal();
    showDetail(id);
  }
};
} // namespace

AppBase *createContactsApp() { return new (std::nothrow) ContactsApp(); }
