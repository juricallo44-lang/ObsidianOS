#include "PhoneApp.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "AudioService.h"
#include "ChatService.h"
#include "MessageStores.h"
#include "Notifications.h"
#include "Settings.h"
#include "SipService.h"
#include "Stores.h"
#include "SystemState.h"
#include "TimeService.h"
#include "Toast.h"
#include "os_logic/sip.h"
#include "os_logic/t9.h"

namespace {
constexpr int kTabs = 5;
constexpr int kTabInternet = 4;
constexpr int kSpeed = 9;
constexpr int kNumMax = 23;
constexpr uint32_t kSimConnectMs = 2000;
constexpr uint32_t kCloseDelayMs = 1500;
const char *const kTabNames[kTabs] = {"Keypad", "Recents", "Contacts", "Speed", "Internet"};
const char *const kKeyMap[] = {"1",     "2\nABC", "3\nDEF", "\n", "4\nGHI", "5\nJKL", "6\nMNO", "\n",
                               "7\nPQRS", "8\nTUV", "9\nWXYZ", "\n", "*",      "0\n+",   "#",      ""};
const char *const kDtmfMap[] = {"1", "2", "3", "\n", "4", "5", "6", "\n", "7", "8", "9", "\n", "*", "0", "#", ""};

bool macSet(const uint8_t m[6]) {
  for (int i = 0; i < 6; ++i)
    if (m[i]) return true;
  return false;
}

void fmtDuration(uint32_t s, char *out, size_t cap) {
  if (s >= 3600) snprintf(out, cap, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60),
                          (unsigned long)(s % 60));
  else snprintf(out, cap, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

enum class CallMode : uint8_t { None, Sim, IntercomOut, IntercomIn, Sip };

// contact name > given name > caller's display name > user@host
void sipLabel(const char *uri, const char *given, const char *peerName, char *out, size_t cap) {
  Contact c;
  if (ContactsStore::findBySip(uri, c)) strlcpy(out, c.name, cap);
  else if (given && given[0]) strlcpy(out, given, cap);
  else if (peerName && peerName[0]) strlcpy(out, peerName, cap);
  else oslogic::sipShortAddress(uri, out, cap);
}

class PhoneApp : public AppBase {
public:
  ~PhoneApp() override {
    if (recents_) heap_caps_free(recents_);
  }
  AppId id() const override { return AppId::Phone; }
  const char *title() const override { return "Phone"; }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    root_ = root;
    recents_ = static_cast<CallEntry *>(heap_caps_calloc(CallLog::kMax, sizeof(CallEntry), MALLOC_CAP_SPIRAM));
    Settings::getBlob("phone", "speed", speed_, sizeof(speed_));
    Ui::header(root, "Phone");
    lv_obj_t *body = Ui::body(root);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_bottom(body, 4, 0);
    tab_ = Settings::getInt("phone", "tab", 0);
    if (tab_ < 0 || tab_ >= kTabs) tab_ = 0;
    tabs_ = Ui::tabs(
        body, kTabNames, kTabs, tab_,
        [](void *ud, int i) {
          auto *self = static_cast<PhoneApp *>(ud);
          self->tab_ = i;
          Settings::setInt("phone", "tab", i);
          self->showTab();
        },
        this);
    lv_obj_set_width(tabs_, lv_pct(100));
    lv_obj_set_style_text_font(tabs_, Theme::font12(), LV_PART_ITEMS); // five tabs on 320 px
    page_ = Ui::plain(body);
    lv_obj_set_width(page_, lv_pct(100));
    lv_obj_set_flex_grow(page_, 1);
    lv_obj_set_flex_flow(page_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(page_, 6, 0);
    showTab();
    handleIntent(in);
  }

  void onIntent(const Intent &in) override { handleIntent(in); }

  void onResume() override {
    SystemState::update([](SystemStateData &d) { d.missedCalls = 0; });
    NotificationCenter::clearApp("Phone");
    if ((tab_ == 1 || tab_ == kTabInternet) && mode_ == CallMode::None) showTab();
  }

  void onDestroy() override {
    destroying_ = true;
    if (mode_ != CallMode::None) endCall(false);
    if (closeTimer_) lv_timer_del(closeTimer_);
    closeTimer_ = nullptr;
    if (tick_) lv_timer_del(tick_);
    tick_ = nullptr;
    lv_async_call_cancel(asyncRefresh, this);
  }

  bool onBack() override {
    if (mode_ != CallMode::None) {
      Toast::show(ToastKind::Info, "Tap End to finish the call");
      return true;
    }
    return false;
  }

  void onEvent(const UiEvent &ev) override {
    switch (ev.type) {
    case EventType::SipRegState:
      refreshReg();
      return;
    case EventType::SipCallState:
      if (mode_ == CallMode::Sip) sipState();
      return;
    case EventType::SipCallEnded: {
      const auto *e = static_cast<const SipService::CallEnd *>(ev.payload);
      if (mode_ == CallMode::Sip) finishCall(e && e->reason[0] ? e->reason : "Call ended");
      else if (mode_ == CallMode::None && (tab_ == 1 || tab_ == kTabInternet)) lv_async_call(asyncRefresh, this);
      return;
    }
    default: break;
    }
    if (mode_ != CallMode::IntercomOut && mode_ != CallMode::IntercomIn) return;
    const uint8_t *mac = static_cast<const uint8_t *>(ev.payload);
    bool ours = mac && !memcmp(mac, peer_, 6);
    switch (ev.type) {
    case EventType::CallAccepted:
      if (ours && !connected_) {
        connected_ = true;
        startMs_ = millis();
        setStatus("Intercom - hold to talk");
        if (pttBtn_) lv_obj_clear_state(pttBtn_, LV_STATE_DISABLED);
      }
      break;
    case EventType::CallDeclined:
      if (ours) finishCall("Call declined");
      break;
    case EventType::CallEnded:
      if (ours) finishCall(connected_ ? "Call ended" : "No answer");
      break;
    default: break;
    }
  }

private:
  struct Ctx {
    PhoneApp *app;
    int idx;
  };

  lv_obj_t *root_ = nullptr;
  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *page_ = nullptr;
  int tab_ = 0;
  bool destroying_ = false;
  uint32_t speed_[kSpeed] = {};

  // keypad
  char number_[kNumMax + 1] = {0};
  lv_obj_t *numLbl_ = nullptr;
  lv_obj_t *matchBox_ = nullptr;
  uint32_t matchId_ = 0;

  // lists
  CallEntry *recents_ = nullptr;
  int nRecents_ = 0;
  Ctx rctx_[CallLog::kMax] = {};
  lv_obj_t *search_ = nullptr;
  lv_obj_t *listBox_ = nullptr;
  uint32_t cids_[ContactsStore::kMax] = {};
  Ctx cctx_[ContactsStore::kMax] = {};
  Ctx sctx_[kSpeed] = {};
  int assignSlot_ = -1;
  uint32_t pickIds_[ContactsStore::kMax] = {};
  Ctx pctx_[ContactsStore::kMax] = {};

  // internet tab + account sheet
  lv_obj_t *regLbl_ = nullptr;
  lv_obj_t *regDot_ = nullptr;
  lv_obj_t *sipInput_ = nullptr;
  int sipIdx_[CallLog::kMax] = {};
  Ctx ictx_[CallLog::kMax] = {};
  lv_obj_t *aServer_ = nullptr;
  lv_obj_t *aUser_ = nullptr;
  lv_obj_t *aPass_ = nullptr;
  bool acctOn_ = false;
  int acctTr_ = 0;

  // call
  CallMode mode_ = CallMode::None;
  char sipAddr_[64] = {0};
  uint32_t hangupMs_ = 0;
  uint8_t peer_[6] = {0};
  char callName_[40] = {0};
  char callNumber_[24] = {0};
  bool connected_ = false;
  bool muted_ = false;
  bool speaker_ = false;
  bool ended_ = false;
  uint8_t volBefore_ = 0;
  uint32_t dialMs_ = 0;
  uint32_t startMs_ = 0;
  lv_obj_t *callView_ = nullptr;
  lv_obj_t *statusLbl_ = nullptr;
  lv_obj_t *timeLbl_ = nullptr;
  lv_obj_t *pttBtn_ = nullptr;
  lv_obj_t *muteBtn_ = nullptr;
  lv_obj_t *spkBtn_ = nullptr;
  lv_obj_t *dtmf_ = nullptr;
  lv_obj_t *avatarBox_ = nullptr;
  lv_timer_t *tick_ = nullptr;
  lv_timer_t *closeTimer_ = nullptr;

  static void asyncRefresh(void *ud) {
    auto *self = static_cast<PhoneApp *>(ud);
    if (self->mode_ == CallMode::None) self->showTab();
  }

  void handleIntent(const Intent &in) {
    if (intentIs(in, "dial")) {
      strlcpy(number_, in.str, sizeof(number_));
      tab_ = 0;
      Ui::tabsSelect(tabs_, 0);
      showTab();
    } else if (intentIs(in, "call")) {
      if (in.str[0]) {
        uint8_t mac[6];
        if (!parseMacStr(in.str, mac)) {
          Toast::show(ToastKind::Error, "Invalid device address");
          return;
        }
        Contact c;
        char name[40];
        if (ContactsStore::findByMac(mac, c)) strlcpy(name, c.name, sizeof(name));
        else macToStr(mac, name);
        startIntercom(mac, name, c.phone);
      } else {
        uint8_t mac[6];
        if (ChatService::callState() != ChatService::CallState::Active || !ChatService::callPeer(mac)) return;
        Contact c;
        PeerInfo p;
        char name[40];
        if (ContactsStore::findByMac(mac, c)) strlcpy(name, c.name, sizeof(name));
        else if (ChatService::peerByMac(mac, p) && p.nick[0]) strlcpy(name, p.nick, sizeof(name));
        else macToStr(mac, name);
        beginCallUi(CallMode::IntercomIn, mac, name, "");
        connected_ = true;
        startMs_ = millis();
        setStatus("Intercom - hold to talk");
        lv_obj_clear_state(pttBtn_, LV_STATE_DISABLED);
      }
    } else if (intentIs(in, "sip_call")) {
      if (in.str[0]) startSip(in.str, "");
      else attachSip();
    }
  }

  // ------------------------------------------------------------ tabs
  void showTab() {
    lv_obj_clean(page_);
    numLbl_ = matchBox_ = search_ = listBox_ = regLbl_ = regDot_ = sipInput_ = nullptr;
    lv_obj_clear_flag(page_, LV_OBJ_FLAG_SCROLLABLE);
    switch (tab_) {
    case 0: buildKeypad(); break;
    case 1: buildRecents(); break;
    case 2: buildContacts(); break;
    case 3: buildSpeed(); break;
    default: buildInternet(); break;
    }
  }

  void buildKeypad() {
    lv_obj_t *r = Ui::row(page_, 4);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    numLbl_ = Ui::label(r, "", Theme::big());
    lv_label_set_long_mode(numLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(numLbl_, 1);
    lv_obj_set_style_text_align(numLbl_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *bs = Ui::iconButton(r, LV_SYMBOL_BACKSPACE, [](void *ud) { static_cast<PhoneApp *>(ud)->backspace(); }, this, 40);
    KIT_EVENT(bs, PhoneApp, onBackspaceLong, LV_EVENT_LONG_PRESSED);
    matchBox_ = Ui::row(page_, 6);
    lv_obj_set_height(matchBox_, 34);
    lv_obj_set_flex_align(matchBox_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *kp = Kit::keypad(page_, kKeyMap, 296, 196);
    lv_obj_set_style_text_font(kp, Theme::font14(), LV_PART_ITEMS);
    KIT_EVENT(kp, PhoneApp, onKey, LV_EVENT_VALUE_CHANGED);
    KIT_EVENT(kp, PhoneApp, onKeyLong, LV_EVENT_LONG_PRESSED);
    lv_obj_set_style_align(kp, LV_ALIGN_CENTER, 0);
    lv_obj_t *call = Ui::button(page_, LV_SYMBOL_CALL "  Call", true, [](void *ud) { static_cast<PhoneApp *>(ud)->callTyped(); }, this);
    lv_obj_set_width(call, lv_pct(100));
    lv_obj_set_style_bg_color(call, Theme::pal().success, 0);
    refreshNumber();
  }

  void onKey(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    uint16_t id = lv_btnmatrix_get_selected_btn(bm);
    const char *t = lv_btnmatrix_get_btn_text(bm, id);
    if (!t) return;
    char k = t[0];
    AudioService::playDtmf(k, 120);
    size_t l = strlen(number_);
    if (l < kNumMax) {
      number_[l] = k;
      number_[l + 1] = 0;
    }
    refreshNumber();
  }

  void onKeyLong(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    uint16_t id = lv_btnmatrix_get_selected_btn(bm);
    const char *t = lv_btnmatrix_get_btn_text(bm, id);
    if (!t) return;
    lv_indev_wait_release(lv_indev_get_act());
    if (t[0] == '0') { // long 0 = '+'
      size_t l = strlen(number_);
      if (l < kNumMax) {
        number_[l] = '+';
        number_[l + 1] = 0;
      }
      refreshNumber();
      return;
    }
    if (t[0] < '1' || t[0] > '9' || number_[0]) return;
    int slot = t[0] - '1';
    Contact c;
    if (!speed_[slot] || !ContactsStore::byId(speed_[slot], c)) {
      char m[64];
      snprintf(m, sizeof(m), "Speed dial %d is not set - assign it in the Speed tab", slot + 1);
      Toast::show(ToastKind::Info, m);
      return;
    }
    callContact(c);
  }

  void backspace() {
    size_t l = strlen(number_);
    if (l) number_[l - 1] = 0;
    refreshNumber();
  }

  void onBackspaceLong(lv_event_t *) {
    lv_indev_wait_release(lv_indev_get_act());
    number_[0] = 0;
    refreshNumber();
  }

  void refreshNumber() {
    if (!numLbl_) return;
    lv_label_set_text(numLbl_, number_);
    lv_obj_clean(matchBox_);
    matchId_ = 0;
    if (!number_[0]) {
      Ui::label(matchBox_, "Hold 1-9 for speed dial", Theme::small());
      return;
    }
    // live T9 match: first contact whose name or number matches
    int n = ContactsStore::count();
    int matches = 0;
    Contact first{};
    for (int i = 0; i < n; ++i) {
      Contact c;
      if (!ContactsStore::get(i, c)) continue;
      if (!oslogic::t9Matches(c.name, c.phone, number_)) continue;
      if (matches++ == 0) first = c;
    }
    if (matches) {
      matchId_ = first.id;
      char t[80];
      if (matches > 1) snprintf(t, sizeof(t), "%s  (+%d)", first.name, matches - 1);
      else snprintf(t, sizeof(t), "%s  %s", first.name, first.phone);
      lv_obj_t *b = Ui::button(matchBox_, t, false, [](void *ud) { static_cast<PhoneApp *>(ud)->useMatch(); }, this);
      lv_obj_set_height(b, 32);
    } else if (strlen(number_) >= 3) {
      lv_obj_t *b = Ui::button(
          matchBox_, LV_SYMBOL_PLUS " Add to contacts", false,
          [](void *ud) { AppManager::launch(AppId::Contacts, makeIntent("add", static_cast<PhoneApp *>(ud)->number_)); },
          this);
      lv_obj_set_height(b, 32);
    }
  }

  void useMatch() {
    Contact c;
    if (!matchId_ || !ContactsStore::byId(matchId_, c)) return;
    if (c.phone[0]) strlcpy(number_, c.phone, sizeof(number_));
    refreshNumber();
    if (!c.phone[0]) callContact(c);
  }

  void callTyped() {
    if (!number_[0]) {
      // empty: recall the last dialled number
      CallEntry e;
      if (CallLog::list(&e, 1) == 1 && e.number[0]) {
        strlcpy(number_, e.number, sizeof(number_));
        refreshNumber();
      } else {
        Toast::show(ToastKind::Info, "Enter a number");
      }
      return;
    }
    dialNumber(number_);
  }

  // ------------------------------------------------------------ recents
  void buildRecents() {
    nRecents_ = recents_ ? CallLog::list(recents_, CallLog::kMax) : 0;
    lv_obj_t *list = Ui::column(page_, 6);
    lv_obj_set_width(list, lv_pct(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_style_pad_all(list, 0, 0);
    if (nRecents_ == 0) {
      Ui::emptyState(list, IconId::Phone, "No calls yet.");
      return;
    }
    lv_obj_t *clr = Ui::button(
        list, "Clear call log", false,
        [](void *ud) {
          Ui::confirm("Clear call log", "Remove every entry from the call log?", "Clear",
                      [](void *u) {
                        CallLog::clear();
                        lv_async_call(asyncRefresh, u);
                      },
                      ud, true);
        },
        this);
    lv_obj_set_width(clr, lv_pct(100));
    for (int i = 0; i < nRecents_; ++i) {
      const CallEntry &e = recents_[i];
      Ui::RowOpts o;
      o.symbol = e.type == CallType::Missed ? LV_SYMBOL_WARNING : e.type == CallType::Outgoing ? LV_SYMBOL_UPLOAD : LV_SYMBOL_DOWNLOAD;
      char sub[96], when[24], dur[16];
      struct tm tm;
      localtime_r(&e.ts, &tm);
      strftime(when, sizeof(when), Settings::get().h24 ? "%d/%m %H:%M" : "%d/%m %I:%M %p", &tm);
      fmtDuration(e.durationSec, dur, sizeof(dur));
      const char *kind = e.type == CallType::Missed ? "Missed" : e.type == CallType::Outgoing ? "Outgoing" : "Incoming";
      snprintf(sub, sizeof(sub), "%s  \xE2\x80\xA2  %s%s%s%s", kind, when, e.type == CallType::Missed ? "" : "  \xE2\x80\xA2  ",
               e.type == CallType::Missed ? "" : dur,
               macSet(e.mac) ? "  \xE2\x80\xA2  Intercom"
                             : (e.sip[0] ? "  \xE2\x80\xA2  Internet" : (e.simulated ? "  \xE2\x80\xA2  Simulated" : "")));
      o.subtitle = sub;
      rctx_[i] = Ctx{this, i};
      lv_obj_t *row = Ui::listRow(list, e.name[0] ? e.name : (e.number[0] ? e.number : "Unknown"), o,
                                  [](void *ud) {
                                    auto *c = static_cast<Ctx *>(ud);
                                    c->app->callBack(c->idx);
                                  },
                                  &rctx_[i]);
      if (e.type == CallType::Missed) lv_obj_set_style_text_color(Ui::rowTitle(row), Theme::pal().error, 0);
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *ev) {
            lv_indev_wait_release(lv_indev_get_act());
            auto *c = static_cast<Ctx *>(lv_event_get_user_data(ev));
            c->app->recentMenu(c->idx);
          },
          LV_EVENT_LONG_PRESSED, &rctx_[i]);
    }
  }

  void callBack(int idx) {
    if (idx < 0 || idx >= nRecents_) return;
    const CallEntry &e = recents_[idx];
    if (macSet(e.mac)) startIntercom(e.mac, e.name, e.number);
    else if (e.sip[0]) startSip(e.sip, e.name);
    else if (e.number[0]) dialNumber(e.number);
    else Toast::show(ToastKind::Info, "No number to call back");
  }

  int menuIdx_ = -1;
  void recentMenu(int idx) {
    menuIdx_ = idx;
    static const char *const items[] = {"Call back", "Send message", "Add to contacts", "Delete entry"};
    Ui::actionSheet("Call log", items, 4,
                    [](void *ud, int k) {
                      auto *self = static_cast<PhoneApp *>(ud);
                      int i = self->menuIdx_;
                      if (i < 0 || i >= self->nRecents_) return;
                      const CallEntry &e = self->recents_[i];
                      if (k == 0) {
                        self->callBack(i);
                      } else if (k == 1) {
                        if (!macSet(e.mac)) {
                          Toast::show(ToastKind::Info, "Messages need an ObsidianOS device (intercom contact)");
                          return;
                        }
                        char hex[13];
                        macToHex(e.mac, hex);
                        AppManager::launch(AppId::Messages, makeIntent("thread", hex));
                      } else if (k == 2) {
                        if (!e.number[0] && !e.sip[0]) {
                          Toast::show(ToastKind::Info, "This call has no phone number or SIP address");
                          return;
                        }
                        AppManager::launch(AppId::Contacts, makeIntent("add", e.number[0] ? e.number : e.sip));
                      } else {
                        CallLog::removeAt(i);
                        lv_async_call(asyncRefresh, self);
                      }
                    },
                    this);
  }

  // ------------------------------------------------------------ contacts
  void buildContacts() {
    search_ = Ui::input(page_, "Search contacts", Ui::InputKind::Text, 32);
    lv_textarea_set_one_line(search_, true);
    Ui::onInputChanged(search_, [](void *ud) { static_cast<PhoneApp *>(ud)->fillContacts(); }, this);
    listBox_ = Ui::column(page_, 6);
    lv_obj_set_width(listBox_, lv_pct(100));
    lv_obj_set_flex_grow(listBox_, 1);
    lv_obj_set_style_pad_all(listBox_, 0, 0);
    fillContacts();
  }

  void fillContacts() {
    if (!listBox_) return;
    lv_obj_clean(listBox_);
    const char *q = search_ ? lv_textarea_get_text(search_) : "";
    int n = ContactsStore::count(), shown = 0;
    for (int i = 0; i < n && shown < ContactsStore::kMax; ++i) {
      Contact c;
      if (!ContactsStore::get(i, c)) continue;
      bool hasMac = macSet(c.mac);
      if (!c.phone[0] && !hasMac && !c.sip[0]) continue;
      if (q[0] && !Kit::containsNoCase(c.name, q) && !strstr(c.phone, q) && !Kit::containsNoCase(c.sip, q)) continue;
      cids_[shown] = c.id;
      cctx_[shown] = Ctx{this, shown};
      Ui::RowOpts o;
      o.icon = IconId::Person;
      char sub[96] = "";
      const char *parts[3] = {c.phone, hasMac ? "Intercom" : "", c.sip[0] ? "Internet" : ""};
      for (const char *p : parts) {
        if (!p[0]) continue;
        if (sub[0]) strlcat(sub, "  \xE2\x80\xA2  ", sizeof(sub));
        strlcat(sub, p, sizeof(sub));
      }
      o.subtitle = sub;
      o.right = c.fav ? LV_SYMBOL_OK : nullptr;
      Ui::listRow(listBox_, c.name, o,
                  [](void *ud) {
                    auto *cx = static_cast<Ctx *>(ud);
                    Contact ct;
                    if (ContactsStore::byId(cx->app->cids_[cx->idx], ct)) cx->app->callContact(ct);
                  },
                  &cctx_[shown]);
      ++shown;
    }
    if (shown == 0)
      Ui::emptyState(listBox_, IconId::Contacts,
                     q[0] ? "No matching contacts." : "No contacts with a number, intercom or SIP address.");
  }

  // ------------------------------------------------------------ speed dial
  void buildSpeed() {
    lv_obj_t *list = Ui::column(page_, 6);
    lv_obj_set_width(list, lv_pct(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_style_pad_all(list, 0, 0);
    Ui::labelWrap(list, "Hold a digit on the keypad to call. Tap a slot to assign or call; hold to change.", Theme::small());
    for (int i = 0; i < kSpeed; ++i) {
      Contact c;
      bool set = speed_[i] && ContactsStore::byId(speed_[i], c);
      char title[8];
      snprintf(title, sizeof(title), "%d", i + 1);
      Ui::RowOpts o;
      o.subtitle = set ? c.name : "Not set - tap to assign";
      o.right = set ? (c.phone[0] ? c.phone : (macSet(c.mac) ? "Intercom" : "Internet")) : nullptr;
      o.chevron = !set;
      sctx_[i] = Ctx{this, i};
      lv_obj_t *row = Ui::listRow(list, title, o,
                                  [](void *ud) {
                                    auto *cx = static_cast<Ctx *>(ud);
                                    cx->app->speedTap(cx->idx);
                                  },
                                  &sctx_[i]);
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *ev) {
            lv_indev_wait_release(lv_indev_get_act());
            auto *cx = static_cast<Ctx *>(lv_event_get_user_data(ev));
            cx->app->speedMenu(cx->idx);
          },
          LV_EVENT_LONG_PRESSED, &sctx_[i]);
    }
  }

  void speedTap(int slot) {
    Contact c;
    if (speed_[slot] && ContactsStore::byId(speed_[slot], c)) callContact(c);
    else pickContact(slot);
  }

  void speedMenu(int slot) {
    assignSlot_ = slot;
    static const char *const items[] = {"Assign contact", "Clear slot"};
    Ui::actionSheet("Speed dial", items, 2,
                    [](void *ud, int k) {
                      auto *self = static_cast<PhoneApp *>(ud);
                      if (k == 0) {
                        self->pickContact(self->assignSlot_);
                      } else {
                        self->speed_[self->assignSlot_] = 0;
                        Settings::setBlob("phone", "speed", self->speed_, sizeof(self->speed_));
                        lv_async_call(asyncRefresh, self);
                      }
                    },
                    this);
  }

  void pickContact(int slot) {
    assignSlot_ = slot;
    char t[32];
    snprintf(t, sizeof(t), "Speed dial %d", slot + 1);
    lv_obj_t *col = Ui::sheet(t, 380);
    int n = ContactsStore::count(), shown = 0;
    for (int i = 0; i < n; ++i) {
      Contact c;
      if (!ContactsStore::get(i, c) || (!c.phone[0] && !macSet(c.mac) && !c.sip[0])) continue;
      pickIds_[shown] = c.id;
      pctx_[shown] = Ctx{this, shown};
      Ui::RowOpts o;
      o.icon = IconId::Person;
      o.subtitle = c.phone[0] ? c.phone : (macSet(c.mac) ? "Intercom" : c.sip);
      Ui::listRow(col, c.name, o,
                  [](void *ud) {
                    auto *cx = static_cast<Ctx *>(ud);
                    PhoneApp *self = cx->app;
                    self->speed_[self->assignSlot_] = self->pickIds_[cx->idx];
                    Settings::setBlob("phone", "speed", self->speed_, sizeof(self->speed_));
                    Ui::closeModal();
                    lv_async_call(asyncRefresh, self);
                  },
                  &pctx_[shown]);
      ++shown;
    }
    if (shown == 0)
      Ui::emptyState(col, IconId::Contacts, "Add contacts with a phone number, intercom or SIP address first.");
  }

  // ------------------------------------------------------------ internet (SIP)
  void buildInternet() {
    lv_obj_t *col = Ui::column(page_, 6);
    lv_obj_set_width(col, lv_pct(100));
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_style_pad_all(col, 0, 0);

    lv_obj_t *st = Ui::card(col);
    lv_obj_set_size(st, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(st, 8, 0);
    lv_obj_set_flex_flow(st, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(st, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(st, 8, 0);
    regDot_ = lv_obj_create(st);
    lv_obj_remove_style_all(regDot_);
    lv_obj_set_size(regDot_, 10, 10);
    lv_obj_set_style_radius(regDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(regDot_, LV_OPA_COVER, 0);
    regLbl_ = Ui::label(st, "", Theme::text());
    lv_label_set_long_mode(regLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_flex_grow(regLbl_, 1);
    lv_obj_t *acc = Ui::button(st, LV_SYMBOL_SETTINGS, false, [](void *ud) { static_cast<PhoneApp *>(ud)->accountSheet(); }, this);
    lv_obj_set_size(acc, 40, 36);
    refreshReg();

    SipService::Account a = SipService::account();
    if (!a.user[0] || !SipService::hasPassword()) {
      Ui::labelWrap(col,
                    "Call Linphone users over Wi-Fi. Create a free SIP account at linphone.org (or in the Linphone "
                    "app), then enter it here. In Linphone, set Media encryption to None.",
                    Theme::small());
      lv_obj_t *b = Ui::button(col, "Set up account", true, [](void *ud) { static_cast<PhoneApp *>(ud)->accountSheet(); }, this);
      lv_obj_set_width(b, lv_pct(100));
      return;
    }

    lv_obj_t *r = Ui::row(col, 6);
    lv_obj_set_width(r, lv_pct(100));
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    sipInput_ = Ui::input(r, "username or user@domain", Ui::InputKind::Text, 63);
    lv_textarea_set_one_line(sipInput_, true);
    lv_obj_set_flex_grow(sipInput_, 1);
    Ui::onInputDone(sipInput_, [](void *ud) { static_cast<PhoneApp *>(ud)->dialSipTyped(); }, this);
    lv_obj_t *cb = Ui::button(r, LV_SYMBOL_CALL, true, [](void *ud) { static_cast<PhoneApp *>(ud)->dialSipTyped(); }, this);
    lv_obj_set_size(cb, 48, 40);
    lv_obj_set_style_bg_color(cb, Theme::pal().success, 0);

    Ui::sectionTitle(col, "Recent internet calls");
    nRecents_ = recents_ ? CallLog::list(recents_, CallLog::kMax) : 0;
    int shown = 0;
    for (int i = 0; i < nRecents_; ++i) {
      const CallEntry &e = recents_[i];
      if (!e.sip[0]) continue;
      Ui::RowOpts o;
      o.symbol = e.type == CallType::Missed ? LV_SYMBOL_WARNING : e.type == CallType::Outgoing ? LV_SYMBOL_UPLOAD : LV_SYMBOL_DOWNLOAD;
      char sub[96], when[24];
      struct tm tm;
      localtime_r(&e.ts, &tm);
      strftime(when, sizeof(when), Settings::get().h24 ? "%d/%m %H:%M" : "%d/%m %I:%M %p", &tm);
      snprintf(sub, sizeof(sub), "%s  \xE2\x80\xA2  %s", when, e.sip);
      o.subtitle = sub;
      sipIdx_[shown] = i;
      ictx_[shown] = Ctx{this, i};
      lv_obj_t *row = Ui::listRow(col, e.name[0] ? e.name : e.sip, o,
                                  [](void *ud) {
                                    auto *c = static_cast<Ctx *>(ud);
                                    c->app->callBack(c->idx);
                                  },
                                  &ictx_[shown]);
      if (e.type == CallType::Missed) lv_obj_set_style_text_color(Ui::rowTitle(row), Theme::pal().error, 0);
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *ev) {
            lv_indev_wait_release(lv_indev_get_act());
            auto *c = static_cast<Ctx *>(lv_event_get_user_data(ev));
            c->app->recentMenu(c->idx);
          },
          LV_EVENT_LONG_PRESSED, &ictx_[shown]);
      ++shown;
    }
    if (!shown) Ui::label(col, "No internet calls yet.", Theme::small());
  }

  void refreshReg() {
    if (!regLbl_ || !regDot_) return;
    char t[96];
    SipService::regStatusText(t, sizeof(t));
    lv_label_set_text(regLbl_, t);
    const Palette &p = Theme::pal();
    lv_color_t c = p.muted;
    switch (SipService::regState()) {
    case SipService::RegState::Registered: c = p.success; break;
    case SipService::RegState::Connecting: c = p.accent; break;
    case SipService::RegState::Failed: c = p.error; break;
    default: break;
    }
    lv_obj_set_style_bg_color(regDot_, c, 0);
  }

  void dialSipTyped() {
    if (!sipInput_) return;
    char t[64];
    Kit::firstLine(lv_textarea_get_text(sipInput_), t, sizeof(t));
    if (!t[0]) {
      Toast::show(ToastKind::Info, "Enter a SIP username or address");
      return;
    }
    startSip(t, "");
  }

  void accountSheet() {
    SipService::Account a = SipService::account();
    acctOn_ = a.enabled || !a.user[0]; // first setup: on by default
    acctTr_ = (int)a.transport;
    lv_obj_t *box = Ui::sheet("Internet calling", 450);
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) {
          auto *self = static_cast<PhoneApp *>(lv_event_get_user_data(e));
          self->aServer_ = self->aUser_ = self->aPass_ = nullptr;
        },
        LV_EVENT_DELETE, this);
    Ui::toggleRow(box, "Enabled", acctOn_, [](void *ud, int on) { static_cast<PhoneApp *>(ud)->acctOn_ = on != 0; }, this);
    Ui::label(box, "SIP server", Theme::small());
    aServer_ = Ui::input(box, "sip.linphone.org", Ui::InputKind::Text, sizeof(a.server) - 1);
    lv_textarea_set_text(aServer_, a.server);
    Ui::label(box, "Username", Theme::small());
    aUser_ = Ui::input(box, "Username", Ui::InputKind::Text, sizeof(a.user) - 1);
    lv_textarea_set_text(aUser_, a.user);
    Ui::label(box, "Password", Theme::small());
    aPass_ = Ui::input(box, SipService::hasPassword() ? "Saved - leave empty to keep it" : "Password", Ui::InputKind::Password, 63);
    Ui::label(box, "Transport", Theme::small());
    lv_obj_t *dd = Ui::dropdown(box, "UDP (TCP fallback)\nTCP\nTLS (encrypted signalling)", acctTr_,
                                [](void *ud, int i) { static_cast<PhoneApp *>(ud)->acctTr_ = i; }, this);
    lv_obj_set_width(dd, lv_pct(100));
    lv_obj_t *save = Ui::button(box, "Save", true, [](void *ud) { static_cast<PhoneApp *>(ud)->saveAccount(); }, this);
    lv_obj_set_width(save, lv_pct(100));
    Ui::labelWrap(box,
                  "Free accounts: subscribe.linphone.org. The password stays on this device and is never shown. "
                  "Calls use G.711 audio without media encryption.",
                  Theme::small());
  }

  void saveAccount() {
    if (!aServer_ || !aUser_ || !aPass_) return;
    SipService::Account a;
    a.enabled = acctOn_;
    a.transport = (SipService::Transport)(acctTr_ < 0 || acctTr_ > 2 ? 0 : acctTr_);
    Kit::firstLine(lv_textarea_get_text(aServer_), a.server, sizeof(a.server));
    Kit::firstLine(lv_textarea_get_text(aUser_), a.user, sizeof(a.user));
    if (strncasecmp(a.user, "sip:", 4) == 0) memmove(a.user, a.user + 4, strlen(a.user + 4) + 1);
    char *at = strchr(a.user, '@'); // "alice@sip.example.org" typed as the username
    if (at && at[1]) {
      strlcpy(a.server, at + 1, sizeof(a.server));
      *at = 0;
    }
    if (!a.server[0]) strlcpy(a.server, "sip.linphone.org", sizeof(a.server));
    for (const char *p = a.server; *p; ++p)
      if (*p == ' ' || *p == '@' || *p == '/' || *p == ';') {
        Toast::show(ToastKind::Warning, "Server must be a host name like sip.linphone.org");
        return;
      }
    for (const char *p = a.user; *p; ++p)
      if (*p == ' ' || *p == ':' || *p == ';') {
        Toast::show(ToastKind::Warning, "The username cannot contain spaces, ':' or ';'");
        return;
      }
    char pw[64];
    Kit::firstLine(lv_textarea_get_text(aPass_), pw, sizeof(pw));
    lv_textarea_set_text(aPass_, "");
    if (a.enabled && !a.user[0]) {
      memset(pw, 0, sizeof(pw));
      Toast::show(ToastKind::Warning, "Enter your username");
      return;
    }
    if (a.enabled && !pw[0] && !SipService::hasPassword()) {
      Toast::show(ToastKind::Warning, "Enter your password");
      return;
    }
    SipService::saveAccount(a, pw);
    memset(pw, 0, sizeof(pw));
    Ui::closeModal();
    Toast::show(ToastKind::Success, a.enabled ? "Account saved - registering" : "Internet calling is off");
    if (tab_ == kTabInternet) lv_async_call(asyncRefresh, this);
  }

  void startSip(const char *target, const char *name) {
    if (mode_ != CallMode::None) return;
    char why[96];
    if (!SipService::call(target, why, sizeof(why))) {
      Toast::show(ToastKind::Warning, why);
      return;
    }
    SipService::CallInfo ci;
    SipService::callInfo(ci);
    char label[40];
    sipLabel(ci.peerUri, name, ci.peerName, label, sizeof(label));
    oslogic::sipShortAddress(ci.peerUri, sipAddr_, sizeof(sipAddr_));
    uint8_t none[6] = {0};
    beginCallUi(CallMode::Sip, none, label, "");
    sipState();
  }

  // the call was answered from the incoming-call overlay
  void attachSip() {
    SipService::CallInfo ci;
    if (!SipService::callInfo(ci)) return;
    if (mode_ == CallMode::Sip) {
      sipState();
      return;
    }
    if (mode_ != CallMode::None) return;
    char label[40];
    sipLabel(ci.peerUri, "", ci.peerName, label, sizeof(label));
    oslogic::sipShortAddress(ci.peerUri, sipAddr_, sizeof(sipAddr_));
    uint8_t none[6] = {0};
    beginCallUi(CallMode::Sip, none, label, "");
    sipState();
  }

  void sipState() {
    if (mode_ != CallMode::Sip || ended_) return;
    SipService::CallInfo ci;
    if (!SipService::callInfo(ci)) return; // SipCallEnded follows with the reason
    switch (ci.state) {
    case SipService::CallState::Calling: setStatus("Calling..."); break;
    case SipService::CallState::Ringing: setStatus("Ringing..."); break;
    case SipService::CallState::Incoming: setStatus("Connecting..."); break;
    case SipService::CallState::Active: {
      if (!connected_) {
        connected_ = true;
        startMs_ = ci.connectedMs ? ci.connectedMs : millis();
      }
      char t[48];
      snprintf(t, sizeof(t), "Connected  \xE2\x80\xA2  %s", ci.codec[0] ? ci.codec : "G.711");
      setStatus(t);
      break;
    }
    default: break;
    }
  }

  // ------------------------------------------------------------ placing calls
  void callContact(const Contact &c) {
    if (macSet(c.mac)) startIntercom(c.mac, c.name, c.phone);
    else if (c.sip[0]) startSip(c.sip, c.name);
    else if (c.phone[0]) startSim(c.phone, c.name);
    else Toast::show(ToastKind::Info, "This contact has no number");
  }

  void dialNumber(const char *number) {
    Contact c;
    if (ContactsStore::findByPhone(number, c)) {
      callContact(c);
      return;
    }
    startSim(number, "");
  }

  void startSim(const char *number, const char *name) {
    if (mode_ != CallMode::None) return;
    if (SipService::busy()) {
      Toast::show(ToastKind::Warning, "Another call is in progress");
      return;
    }
    uint8_t none[6] = {0};
    beginCallUi(CallMode::Sim, none, name[0] ? name : number, number);
    setStatus("Calling...");
  }

  void startIntercom(const uint8_t mac[6], const char *name, const char *number) {
    if (mode_ != CallMode::None) return;
    if (!ChatService::ready()) {
      Toast::show(ToastKind::Error, "Intercom radio is not ready");
      return;
    }
    if (ChatService::callState() != ChatService::CallState::Idle || SipService::busy()) {
      Toast::show(ToastKind::Warning, "Another call is in progress");
      return;
    }
    beginCallUi(CallMode::IntercomOut, mac, name, number ? number : "");
    PeerInfo p;
    setStatus(ChatService::peerByMac(mac, p) ? "Ringing..." : "Ringing (device not seen recently)...");
    ChatService::ring(mac);
  }

  void beginCallUi(CallMode mode, const uint8_t mac[6], const char *name, const char *number) {
    if (closeTimer_) {
      lv_timer_del(closeTimer_);
      closeTimer_ = nullptr;
    }
    if (callView_) lv_obj_del(callView_);
    mode_ = mode;
    memcpy(peer_, mac, 6);
    strlcpy(callName_, name, sizeof(callName_));
    strlcpy(callNumber_, number, sizeof(callNumber_));
    connected_ = muted_ = speaker_ = ended_ = false;
    hangupMs_ = 0;
    if (mode != CallMode::Sip) sipAddr_[0] = 0;
    dialMs_ = millis();
    startMs_ = 0;
    volBefore_ = AudioService::volume();
    Ui::closeAllModals();

    callView_ = lv_obj_create(root_);
    lv_obj_remove_style_all(callView_);
    lv_obj_add_style(callView_, Theme::screen(), 0);
    lv_obj_set_size(callView_, lv_obj_get_width(root_), lv_obj_get_height(root_));
    lv_obj_add_flag(callView_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(callView_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(callView_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(callView_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    bool sip = mode == CallMode::Sip;
    lv_obj_set_style_pad_all(callView_, sip ? 12 : 16, 0);
    lv_obj_set_style_pad_row(callView_, sip ? 6 : 8, 0);

    avatarBox_ = Ui::plain(callView_);
    lv_obj_set_size(avatarBox_, lv_pct(100), sip ? 120 : 150);
    lv_obj_set_flex_flow(avatarBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(avatarBox_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Contact c;
    uint8_t color = 1;
    if ((macSet(mac) && ContactsStore::findByMac(mac, c)) || (number[0] && ContactsStore::findByPhone(number, c)) ||
        (sip && ContactsStore::findBySip(sipAddr_, c)))
      color = c.color;
    Ui::avatar(avatarBox_, callName_, color, sip ? 76 : 88);
    dtmf_ = Kit::keypad(callView_, kDtmfMap, 240, sip ? 120 : 150);
    KIT_EVENT(dtmf_, PhoneApp, onDtmf, LV_EVENT_VALUE_CHANGED);
    lv_obj_add_flag(dtmf_, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *nm = Ui::label(callView_, callName_, Theme::title());
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    lv_obj_set_style_max_width(nm, 288, 0);
    if (sip && sipAddr_[0] && strcmp(sipAddr_, callName_)) {
      lv_obj_t *ad = Ui::label(callView_, sipAddr_, Theme::small());
      lv_label_set_long_mode(ad, LV_LABEL_LONG_DOT);
      lv_obj_set_style_max_width(ad, 288, 0);
    }
    statusLbl_ = Ui::label(callView_, "", Theme::muted());
    timeLbl_ = Ui::label(callView_, "", Theme::big());
    if (mode == CallMode::Sim) Ui::label(callView_, "Simulated call - no cellular modem", Theme::small());

    lv_obj_t *ctl = Ui::row(callView_, 10);
    lv_obj_set_flex_align(ctl, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    muteBtn_ = Ui::button(ctl, LV_SYMBOL_MUTE " Mute", false, [](void *ud) { static_cast<PhoneApp *>(ud)->toggleMute(); }, this);
    spkBtn_ = nullptr;
    if (!sip)
      spkBtn_ = Ui::button(ctl, LV_SYMBOL_VOLUME_MAX " Spk", false, [](void *ud) { static_cast<PhoneApp *>(ud)->toggleSpeaker(); }, this);
    Ui::button(ctl, LV_SYMBOL_KEYBOARD, false, [](void *ud) { static_cast<PhoneApp *>(ud)->toggleDtmf(); }, this);
    if (sip) { // volume: a compact slider row
      lv_obj_t *vr = Ui::row(callView_, 8);
      lv_obj_set_width(vr, lv_pct(100));
      lv_obj_set_style_pad_hor(vr, 8, 0); // room for the knob
      lv_obj_set_flex_align(vr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      Ui::label(vr, LV_SYMBOL_VOLUME_MID, Theme::muted());
      lv_obj_t *sl = lv_slider_create(vr);
      lv_obj_add_style(sl, Theme::btn(), LV_PART_MAIN);
      lv_obj_set_style_pad_all(sl, 0, LV_PART_MAIN);
      lv_obj_add_style(sl, Theme::indicator(), LV_PART_INDICATOR);
      lv_obj_add_style(sl, Theme::knob(), LV_PART_KNOB);
      lv_obj_set_style_pad_all(sl, 6, LV_PART_KNOB);
      lv_obj_set_height(sl, 8);
      lv_obj_set_flex_grow(sl, 1);
      lv_slider_set_range(sl, 0, 100);
      lv_slider_set_value(sl, AudioService::volume(), LV_ANIM_OFF);
      lv_obj_add_event_cb(
          sl, [](lv_event_t *e) { AudioService::setVolume((uint8_t)lv_slider_get_value(lv_event_get_target(e))); },
          LV_EVENT_VALUE_CHANGED, nullptr);
    }

    pttBtn_ = nullptr;
    if (mode != CallMode::Sim && !sip) {
      pttBtn_ = Ui::button(callView_, LV_SYMBOL_AUDIO "  Hold to talk", true, nullptr, nullptr);
      lv_obj_set_size(pttBtn_, lv_pct(100), 52);
      lv_obj_add_state(pttBtn_, LV_STATE_DISABLED);
      KIT_EVENT(pttBtn_, PhoneApp, onPtt, LV_EVENT_ALL);
    }
    lv_obj_t *end = Ui::button(callView_, sip ? LV_SYMBOL_CLOSE "  Hang up" : LV_SYMBOL_CLOSE "  End", false, [](void *ud) { static_cast<PhoneApp *>(ud)->endCall(true); }, this);
    lv_obj_set_size(end, lv_pct(100), 52);
    lv_obj_set_style_bg_color(end, Theme::pal().error, 0);
    lv_obj_set_style_text_color(end, lv_color_white(), 0);

    if (!tick_) tick_ = lv_timer_create([](lv_timer_t *t) { static_cast<PhoneApp *>(t->user_data)->onTick(); }, 250, this);
  }

  void setStatus(const char *s) {
    if (statusLbl_) lv_label_set_text(statusLbl_, s);
  }

  void onTick() {
    if (mode_ == CallMode::None || ended_) return;
    uint32_t now = millis();
    if (mode_ == CallMode::Sip && now - dialMs_ > 2000 && SipService::callState() == SipService::CallState::Idle) {
      finishCall("Call ended"); // the end event was lost (queue full): close anyway
      return;
    }
    if (mode_ == CallMode::Sim && !connected_ && now - dialMs_ >= kSimConnectMs) {
      connected_ = true;
      startMs_ = now;
      setStatus("Connected (simulated)");
    }
    if (connected_ && timeLbl_) {
      char d[16];
      fmtDuration((now - startMs_) / 1000, d, sizeof(d));
      lv_label_set_text(timeLbl_, d);
    }
  }

  void onPtt(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
      if (muted_) {
        Toast::show(ToastKind::Info, "Microphone is muted");
        return;
      }
      AudioService::callTalk(true);
      setStatus("Talking...");
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
      AudioService::callTalk(false);
      if (connected_ && !ended_) setStatus("Intercom - hold to talk");
    }
  }

  void onDtmf(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    const char *t = lv_btnmatrix_get_btn_text(bm, lv_btnmatrix_get_selected_btn(bm));
    if (!t) return;
    if (mode_ == CallMode::Sip) SipService::sendDtmf(t[0]); // RFC 4733 events to the peer
    else AudioService::playDtmf(t[0], 150);
  }

  void toggleDtmf() {
    if (!dtmf_) return;
    bool show = lv_obj_has_flag(dtmf_, LV_OBJ_FLAG_HIDDEN);
    if (show) {
      lv_obj_clear_flag(dtmf_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(avatarBox_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(dtmf_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(avatarBox_, LV_OBJ_FLAG_HIDDEN);
    }
  }

  void toggleMute() {
    muted_ = !muted_;
    if (mode_ == CallMode::Sip) SipService::setMute(muted_);
    else if (muted_) AudioService::callTalk(false);
    Ui::styleAsAccent(muteBtn_, muted_);
  }

  void toggleSpeaker() {
    speaker_ = !speaker_;
    AudioService::setVolume(speaker_ ? 100 : volBefore_);
    Ui::styleAsAccent(spkBtn_, speaker_);
  }

  // user pressed End (or the app is being destroyed)
  void endCall(bool showResult) {
    if (mode_ == CallMode::None || ended_) {
      if (!showResult) closeCallView();
      return;
    }
    if (mode_ == CallMode::Sip) { // SipService logs the call; SipCallEnded closes the view
      SipService::hangup();
      if (showResult) {
        if (!hangupMs_) setStatus("Ending...");
        hangupMs_ = millis();
      } else {
        closeCallView();
      }
      return;
    }
    if (mode_ != CallMode::Sim && ChatService::callState() != ChatService::CallState::Idle) ChatService::hangup();
    if (showResult) finishCall("Call ended");
    else {
      logCall();
      closeCallView();
    }
  }

  void finishCall(const char *why) {
    if (ended_) return;
    ended_ = true;
    if (mode_ != CallMode::Sip) { // the Shell logs SIP calls
      logCall();
      AudioService::callTalk(false);
    }
    if (speaker_) AudioService::setVolume(volBefore_);
    speaker_ = false;
    setStatus(why);
    if (pttBtn_) lv_obj_add_state(pttBtn_, LV_STATE_DISABLED);
    closeTimer_ = lv_timer_create(
        [](lv_timer_t *t) {
          auto *self = static_cast<PhoneApp *>(t->user_data);
          self->closeTimer_ = nullptr;
          self->closeCallView();
        },
        kCloseDelayMs, this);
    lv_timer_set_repeat_count(closeTimer_, 1);
  }

  void logCall() {
    CallEntry e{};
    strlcpy(e.number, callNumber_, sizeof(e.number));
    strlcpy(e.name, callName_, sizeof(e.name));
    memcpy(e.mac, peer_, 6);
    e.type = mode_ == CallMode::IntercomIn ? CallType::Incoming : CallType::Outgoing;
    e.simulated = mode_ == CallMode::Sim;
    e.ts = TimeService::now();
    e.durationSec = connected_ ? (millis() - startMs_) / 1000 : 0;
    CallLog::add(e);
  }

  void closeCallView() {
    if (speaker_) AudioService::setVolume(volBefore_);
    speaker_ = false;
    if (callView_) lv_obj_del(callView_);
    callView_ = statusLbl_ = timeLbl_ = pttBtn_ = muteBtn_ = spkBtn_ = dtmf_ = avatarBox_ = nullptr;
    if (tick_) lv_timer_del(tick_);
    tick_ = nullptr;
    mode_ = CallMode::None;
    connected_ = ended_ = false;
    if ((tab_ == 1 || tab_ == kTabInternet) && !destroying_) showTab();
  }
};
} // namespace

AppBase *createPhoneApp() { return new (std::nothrow) PhoneApp(); }
