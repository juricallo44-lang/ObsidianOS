#include "CameraApp.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "MessageStores.h"
#include "NetService.h"
#include "Settings.h"
#include "SystemState.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
constexpr lv_coord_t kQrSize = 220;
constexpr lv_coord_t kQuiet = 16;
constexpr size_t kPayloadMax = 600;
const char *const kTabNames[2] = {"Generate", "Viewfinder"};
const char *const kTypeNames[4] = {"Wi-Fi", "URL", "Text", "Contact"};

// Escape \ ; , : " for WIFI: and MECARD: payloads.
void appendEscaped(char *out, size_t cap, const char *val) {
  size_t n = strlen(out);
  for (const char *p = val; *p && n + 2 < cap; ++p) {
    if (*p == ';' || *p == ':' || *p == ',' || *p == '\\' || *p == '"') out[n++] = '\\';
    out[n++] = *p;
  }
  out[n] = 0;
}

void mecardField(char *out, size_t cap, const char *key, const char *val) {
  if (!val || !val[0]) return;
  strlcat(out, key, cap);
  strlcat(out, ":", cap);
  appendEscaped(out, cap, val);
  strlcat(out, ";", cap);
}

class CameraApp : public AppBase {
public:
  AppId id() const override { return AppId::Camera; }
  const char *title() const override { return "Camera / QR"; }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    Ui::header(root, "Camera / QR");
    lv_obj_t *body = Ui::body(root);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_bottom(body, 4, 0);
    tab_ = Settings::getInt("camera", "tab", 0) == 1 ? 1 : 0;
    tabs_ = Ui::tabs(
        body, kTabNames, 2, tab_,
        [](void *ud, int i) {
          auto *self = static_cast<CameraApp *>(ud);
          if (i == self->tab_) return;
          self->tab_ = i;
          Settings::setInt("camera", "tab", i);
          self->showTab();
        },
        this);
    lv_obj_set_width(tabs_, lv_pct(100));
    page_ = Ui::column(body, 8);
    lv_obj_set_width(page_, lv_pct(100));
    lv_obj_set_flex_grow(page_, 1);
    lv_obj_set_style_pad_all(page_, 0, 0);
    lv_obj_set_style_pad_bottom(page_, 16, 0);
    type_ = Settings::getInt("camera", "type", 0);
    if (type_ < 0 || type_ > 3) type_ = 0;
    showTab();
    handleIntent(in);
  }

  void onIntent(const Intent &in) override { handleIntent(in); }

  void onDestroy() override { lv_anim_del(this, nullptr); }

private:
  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *page_ = nullptr;
  int tab_ = 0;
  int type_ = 0;
  lv_obj_t *form_ = nullptr;
  lv_obj_t *in1_ = nullptr;   // ssid / url / text
  lv_obj_t *in2_ = nullptr;   // wifi password
  lv_obj_t *sec_ = nullptr;   // wifi security dropdown
  lv_obj_t *frame_ = nullptr; // white quiet-zone box
  lv_obj_t *qr_ = nullptr;
  lv_obj_t *caption_ = nullptr;
  uint32_t contactId_ = 0;
  uint32_t pickIds_[ContactsStore::kMax] = {};
  struct Ctx {
    CameraApp *app;
    int idx;
  } pctx_[ContactsStore::kMax] = {};
  char payload_[kPayloadMax] = {0};
  char pendingCard_[256] = {0};
  lv_obj_t *scanLine_ = nullptr;

  void handleIntent(const Intent &in) {
    if (!intentIs(in, "mecard") || !in.str[0]) return;
    strlcpy(pendingCard_, in.str, sizeof(pendingCard_));
    type_ = 3;
    if (tab_ != 0) {
      tab_ = 0;
      Ui::tabsSelect(tabs_, 0);
    }
    showTab();
  }

  void showTab() {
    lv_anim_del(this, nullptr);
    lv_obj_clean(page_);
    form_ = in1_ = in2_ = sec_ = frame_ = qr_ = caption_ = scanLine_ = nullptr;
    if (tab_ == 0) buildGenerator();
    else buildViewfinder();
  }

  // ------------------------------------------------------------ generator
  void buildGenerator() {
    lv_obj_t *t = Ui::tabs(
        page_, kTypeNames, 4, type_,
        [](void *ud, int i) {
          auto *self = static_cast<CameraApp *>(ud);
          self->type_ = i;
          Settings::setInt("camera", "type", i);
          self->pendingCard_[0] = 0;
          self->buildForm();
          self->clearCode();
        },
        this);
    lv_obj_set_width(t, lv_pct(100));
    form_ = Ui::plain(page_);
    lv_obj_set_size(form_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(form_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(form_, 6, 0);
    lv_obj_t *r = Ui::row(page_, 8);
    lv_obj_t *g = Ui::button(r, "Generate", true, [](void *ud) { static_cast<CameraApp *>(ud)->generate(); }, this);
    lv_obj_set_flex_grow(g, 1);
    Ui::button(r, LV_SYMBOL_SAVE " Save", false, [](void *ud) { static_cast<CameraApp *>(ud)->save(); }, this);

    lv_obj_t *holder = Ui::row(page_, 0);
    lv_obj_set_flex_align(holder, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    frame_ = Ui::plain(holder);
    lv_obj_set_size(frame_, kQrSize + 2 * kQuiet, kQrSize + 2 * kQuiet);
    lv_obj_set_style_bg_color(frame_, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(frame_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(frame_, 8, 0);
    qr_ = lv_qrcode_create(frame_, kQrSize, lv_color_black(), lv_color_white());
    lv_obj_center(qr_);
    caption_ = Ui::labelWrap(page_, "", Theme::small());
    lv_obj_set_style_text_align(caption_, LV_TEXT_ALIGN_CENTER, 0);
    buildForm();
    if (pendingCard_[0]) {
      strlcpy(payload_, pendingCard_, sizeof(payload_));
      showCode("Contact card");
    } else {
      clearCode();
    }
  }

  void clearCode() {
    payload_[0] = 0;
    if (frame_) lv_obj_add_flag(frame_, LV_OBJ_FLAG_HIDDEN);
    if (caption_) lv_label_set_text(caption_, "Fill in the fields and tap Generate.");
  }

  void buildForm() {
    lv_obj_clean(form_);
    in1_ = in2_ = sec_ = nullptr;
    switch (type_) {
    case 0: {
      SystemStateData st = SystemState::snapshot();
      in1_ = Ui::input(form_, "Network name (SSID)", Ui::InputKind::Text, 32);
      lv_textarea_set_one_line(in1_, true);
      in2_ = Ui::input(form_, "Password", Ui::InputKind::Text, 63);
      lv_textarea_set_one_line(in2_, true);
      sec_ = Ui::dropdown(
          form_, "WPA/WPA2\nWEP\nOpen (no password)", 0,
          [](void *ud, int i) {
            auto *self = static_cast<CameraApp *>(ud);
            if (!self->in2_) return;
            if (i == 2) lv_obj_add_state(self->in2_, LV_STATE_DISABLED);
            else lv_obj_clear_state(self->in2_, LV_STATE_DISABLED);
          },
          this);
      lv_obj_set_width(sec_, lv_pct(100));
      if (st.wifiConnected && st.ssid[0]) {
        lv_textarea_set_text(in1_, st.ssid);
        // prefill the password of the matching saved network
        for (int i = 0; i < WifiStore::count(); ++i) {
          char s[33], p[65];
          if (WifiStore::get(i, s, sizeof(s), p, sizeof(p)) && !strcmp(s, st.ssid)) {
            lv_textarea_set_text(in2_, p);
            if (!p[0]) {
              lv_dropdown_set_selected(sec_, 2);
              lv_obj_add_state(in2_, LV_STATE_DISABLED);
            }
            break;
          }
        }
      }
      break;
    }
    case 1:
      in1_ = Ui::input(form_, "https://example.com", Ui::InputKind::Text, 250);
      lv_textarea_set_one_line(in1_, true);
      break;
    case 2:
      in1_ = Ui::input(form_, "Text to encode", Ui::InputKind::Multiline, 500);
      lv_obj_set_height(in1_, 90);
      break;
    default: {
      Contact c;
      bool have = contactId_ && ContactsStore::byId(contactId_, c);
      char t[64];
      snprintf(t, sizeof(t), "Contact: %s", have ? c.name : (pendingCard_[0] ? "from Contacts" : "choose..."));
      Ui::button(form_, t, false, [](void *ud) { static_cast<CameraApp *>(ud)->pickContact(); }, this);
      Ui::labelWrap(form_, "Encodes a MECARD (name, phone, email) that phone cameras can add to their contacts.", Theme::small());
      break;
    }
    }
  }

  void pickContact() {
    lv_obj_t *col = Ui::sheet("Choose contact", 400);
    int n = ContactsStore::count(), shown = 0;
    for (int i = 0; i < n && shown < ContactsStore::kMax; ++i) {
      Contact c;
      if (!ContactsStore::get(i, c)) continue;
      pickIds_[shown] = c.id;
      pctx_[shown] = Ctx{this, shown};
      Ui::RowOpts o;
      o.icon = IconId::Person;
      o.subtitle = c.phone[0] ? c.phone : c.email;
      Ui::listRow(col, c.name, o,
                  [](void *ud) {
                    auto *cx = static_cast<Ctx *>(ud);
                    CameraApp *self = cx->app;
                    self->contactId_ = self->pickIds_[cx->idx];
                    self->pendingCard_[0] = 0;
                    Ui::closeModal();
                    self->buildForm();
                    self->generate();
                  },
                  &pctx_[shown]);
      ++shown;
    }
    if (!shown) Ui::emptyState(col, IconId::Contacts, "No contacts yet.");
  }

  void generate() {
    char p[kPayloadMax] = {0};
    const char *what = "";
    switch (type_) {
    case 0: {
      const char *ssid = lv_textarea_get_text(in1_);
      const char *pass = lv_textarea_get_text(in2_);
      if (!ssid[0]) {
        Toast::show(ToastKind::Warning, "Enter the network name");
        return;
      }
      uint16_t sel = lv_dropdown_get_selected(sec_);
      strlcpy(p, "WIFI:T:", sizeof(p));
      strlcat(p, sel == 0 ? "WPA" : sel == 1 ? "WEP" : "nopass", sizeof(p));
      strlcat(p, ";S:", sizeof(p));
      appendEscaped(p, sizeof(p), ssid);
      if (sel != 2) {
        strlcat(p, ";P:", sizeof(p));
        appendEscaped(p, sizeof(p), pass);
      }
      strlcat(p, ";;", sizeof(p));
      what = "Wi-Fi network - scan to join";
      break;
    }
    case 1: {
      const char *u = lv_textarea_get_text(in1_);
      if (!u[0]) {
        Toast::show(ToastKind::Warning, "Enter a web address");
        return;
      }
      if (!strstr(u, "://")) snprintf(p, sizeof(p), "https://%s", u);
      else strlcpy(p, u, sizeof(p));
      what = "Web address";
      break;
    }
    case 2: {
      const char *t = lv_textarea_get_text(in1_);
      if (!t[0]) {
        Toast::show(ToastKind::Warning, "Enter some text");
        return;
      }
      strlcpy(p, t, sizeof(p));
      what = "Text";
      break;
    }
    default: {
      if (pendingCard_[0]) {
        strlcpy(p, pendingCard_, sizeof(p));
      } else {
        Contact c;
        if (!contactId_ || !ContactsStore::byId(contactId_, c)) {
          Toast::show(ToastKind::Warning, "Choose a contact first");
          return;
        }
        strlcpy(p, "MECARD:", sizeof(p));
        mecardField(p, sizeof(p), "N", c.name);
        mecardField(p, sizeof(p), "TEL", c.phone);
        mecardField(p, sizeof(p), "EMAIL", c.email);
        mecardField(p, sizeof(p), "NOTE", c.note);
        strlcat(p, ";", sizeof(p));
      }
      what = "Contact card";
      break;
    }
    }
    strlcpy(payload_, p, sizeof(payload_));
    showCode(what);
  }

  void showCode(const char *what) {
    if (!qr_) return;
    if (lv_qrcode_update(qr_, payload_, (uint32_t)strlen(payload_)) != LV_RES_OK) {
      Toast::show(ToastKind::Error, "Too much data for one QR code");
      clearCode();
      return;
    }
    lv_obj_clear_flag(frame_, LV_OBJ_FLAG_HIDDEN);
    char cap[96];
    snprintf(cap, sizeof(cap), "%s  \xE2\x80\xA2  %u bytes", what, (unsigned)strlen(payload_));
    lv_label_set_text(caption_, cap);
    lv_obj_update_layout(page_);
    lv_obj_scroll_to_view(frame_, LV_ANIM_ON);
  }

  void save() {
    if (!payload_[0] || !frame_) {
      Toast::show(ToastKind::Info, "Generate a code first");
      return;
    }
    lv_img_dsc_t *snap = lv_snapshot_take(frame_, LV_IMG_CF_TRUE_COLOR);
    if (!snap) {
      Toast::show(ToastKind::Error, "Not enough memory to save");
      return;
    }
    time_t now = TimeService::now();
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[24], path[96];
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    snprintf(path, sizeof(path), "%s/qr_%s.bmp", Kit::photosDir(), stamp);
    bool ok = Kit::saveBmp(path, reinterpret_cast<const lv_color_t *>(snap->data), (int)snap->header.w, (int)snap->header.h);
    lv_snapshot_free(snap);
    if (ok) {
      char t[120];
      snprintf(t, sizeof(t), "Saved to %s", path);
      Toast::show(ToastKind::Success, t);
    } else {
      Toast::show(ToastKind::Error, "Could not save the picture");
    }
  }

  // ------------------------------------------------------------ viewfinder
  void buildViewfinder() {
    lv_obj_t *box = Ui::plain(page_);
    lv_obj_set_size(box, 260, 260);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x050507), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_set_style_align(box, LV_ALIGN_CENTER, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    // corner brackets
    const lv_coord_t L = 44, T = 4, M = 22;
    struct Seg {
      lv_coord_t x, y, w, h;
    } segs[8] = {{M, M, L, T}, {M, M, T, L}, {260 - M - L, M, L, T}, {260 - M - T, M, T, L},
                 {M, 260 - M - T, L, T}, {M, 260 - M - L, T, L}, {260 - M - L, 260 - M - T, L, T}, {260 - M - T, 260 - M - L, T, L}};
    for (const Seg &s : segs) {
      lv_obj_t *o = Ui::plain(box);
      lv_obj_set_pos(o, s.x, s.y);
      lv_obj_set_size(o, s.w, s.h);
      lv_obj_set_style_bg_color(o, Theme::pal().accent, 0);
      lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
      lv_obj_set_style_radius(o, 2, 0);
    }
    scanLine_ = Ui::plain(box);
    lv_obj_set_size(scanLine_, 260 - 2 * M - 8, 2);
    lv_obj_set_x(scanLine_, M + 4);
    lv_obj_set_style_bg_color(scanLine_, Theme::pal().accent, 0);
    lv_obj_set_style_bg_opa(scanLine_, LV_OPA_70, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, this);
    lv_anim_set_exec_cb(&a, [](void *var, int32_t v) {
      auto *self = static_cast<CameraApp *>(var);
      if (self->scanLine_) lv_obj_set_y(self->scanLine_, (lv_coord_t)v);
    });
    lv_anim_set_values(&a, M + 6, 260 - M - 8);
    lv_anim_set_time(&a, 1600);
    lv_anim_set_playback_time(&a, 1600);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
    lv_obj_t *n = Ui::label(box, "No camera", Theme::muted());
    lv_obj_center(n);
    lv_obj_t *c = Ui::card(page_);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 8, 0);
    Ui::labelWrap(c, "No camera on this board - use generator mode. Codes made here can be scanned by any phone camera.");
    Ui::button(c, "Open generator", true,
               [](void *ud) {
                 auto *self = static_cast<CameraApp *>(ud);
                 self->tab_ = 0;
                 Settings::setInt("camera", "tab", 0);
                 Ui::tabsSelect(self->tabs_, 0);
                 self->showTab();
               },
               this);
  }
};
} // namespace

AppBase *createCameraApp() { return new (std::nothrow) CameraApp(); }
