#include "BinaryApp.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "Settings.h"
#include "Toast.h"
#include "os_logic/bits.h"

namespace {
enum Field : int { Dec = 0, Hex, Bin, Oct, FieldCount };

// 4 rows x 8 bits, most significant first; the label is the bit index
const char *const kBitMap[] = {"31", "30", "29", "28", "27", "26", "25", "24", "\n", //
                               "23", "22", "21", "20", "19", "18", "17", "16", "\n", //
                               "15", "14", "13", "12", "11", "10", "9",  "8",  "\n", //
                               "7",  "6",  "5",  "4",  "3",  "2",  "1",  "0",  ""};
const char *const kOpsMap[] = {"AND", "OR", "XOR", "NOT", "\n", "SHL", "SHR", "ROL", "ROR", ""};

class BinaryApp : public AppBase {
public:
  AppId id() const override { return AppId::Binary; }
  const char *title() const override { return "Binary"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    value_ = (uint32_t)Settings::getInt("bin", "val", 42);
    signed_ = Settings::getInt("bin", "signed", 0) != 0;
    Ui::header(root, "Binary");
    lv_obj_t *body = Ui::body(root);

    static const char *const kCaps[FieldCount] = {"DEC", "HEX", "BIN", "OCT"};
    static const size_t kLens[FieldCount] = {11, 8, 32, 11};
    for (int f = 0; f < FieldCount; ++f) {
      lv_obj_t *r = Ui::row(body, 8);
      lv_obj_t *cap = Ui::label(r, kCaps[f], Theme::accentText());
      lv_obj_set_width(cap, 40);
      fields_[f] = Ui::input(r, "0", f == Dec ? Ui::InputKind::Number : Ui::InputKind::Text, kLens[f]);
      lv_obj_set_flex_grow(fields_[f], 1);
      if (f == Hex) lv_textarea_set_accepted_chars(fields_[f], "0123456789abcdefABCDEF");
      if (f == Bin) lv_textarea_set_accepted_chars(fields_[f], "01");
      if (f == Oct) lv_textarea_set_accepted_chars(fields_[f], "01234567");
      if (f == Bin) lv_obj_set_style_text_font(fields_[f], Theme::font12(), 0);
      ctx_[f] = {this, f};
      Ui::onInputChanged(fields_[f], [](void *ud) {
        FieldCtx *c = static_cast<FieldCtx *>(ud);
        c->app->fieldEdited(c->field);
      }, &ctx_[f]);
    }
    Ui::toggleRow(body, "Signed decimal", signed_,
                  [](void *ud, int on) {
                    BinaryApp *self = static_cast<BinaryApp *>(ud);
                    self->signed_ = on != 0;
                    self->sync(-1);
                  },
                  this);

    Ui::sectionTitle(body, "Bits (tap to flip)");
    bits_ = Kit::keypad(body, kBitMap, 296, 4 * 30 + 3 * 4, 4);
    lv_obj_set_style_text_font(bits_, Theme::font12(), LV_PART_ITEMS);
    lv_btnmatrix_set_btn_ctrl_all(bits_, LV_BTNMATRIX_CTRL_CHECKABLE);
    KIT_EVENT(bits_, BinaryApp, onBit, LV_EVENT_VALUE_CHANGED);
    info_ = Ui::label(body, "", Theme::muted());

    Ui::sectionTitle(body, "Bitwise operation with operand B");
    operand_ = Ui::input(body, "B (decimal or 0x hex)", Ui::InputKind::Text, 12);
    lv_obj_t *ops = Kit::keypad(body, kOpsMap, 296, 2 * 40 + 6, 6);
    KIT_EVENT(ops, BinaryApp, onOp, LV_EVENT_VALUE_CHANGED);
    sync(-1);
  }

  void onPause() override { persist(); }
  void onDestroy() override { persist(); }

  void onBit(lv_event_t *e) {
    uint16_t id = lv_btnmatrix_get_selected_btn(lv_event_get_target(e));
    if (id >= 32) return;
    value_ ^= 1u << (31 - id);
    sync(-1);
  }

  void onOp(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    const char *op = lv_btnmatrix_get_btn_text(bm, lv_btnmatrix_get_selected_btn(bm));
    if (!op) return;
    if (!strcmp(op, "NOT")) {
      value_ = ~value_;
      sync(-1);
      return;
    }
    uint32_t b = 0;
    if (!parseOperand(lv_textarea_get_text(operand_), b)) {
      Toast::warning("Enter operand B first");
      return;
    }
    unsigned sh = b & 31u;
    if (!strcmp(op, "AND")) value_ &= b;
    else if (!strcmp(op, "OR")) value_ |= b;
    else if (!strcmp(op, "XOR")) value_ ^= b;
    else if (!strcmp(op, "SHL")) value_ = b >= 32 ? 0 : value_ << sh;
    else if (!strcmp(op, "SHR")) value_ = b >= 32 ? 0 : value_ >> sh;
    else if (!strcmp(op, "ROL")) value_ = oslogic::rol32(value_, sh);
    else if (!strcmp(op, "ROR")) value_ = oslogic::ror32(value_, sh);
    sync(-1);
  }

private:
  struct FieldCtx {
    BinaryApp *app;
    int field;
  };
  FieldCtx ctx_[FieldCount];
  lv_obj_t *fields_[FieldCount] = {nullptr};
  lv_obj_t *bits_ = nullptr;
  lv_obj_t *info_ = nullptr;
  lv_obj_t *operand_ = nullptr;
  uint32_t value_ = 0;
  bool signed_ = false;
  bool syncing_ = false;

  void persist() {
    Settings::setInt("bin", "val", (int32_t)value_);
    Settings::setInt("bin", "signed", signed_ ? 1 : 0);
  }

  static bool parseOperand(const char *s, uint32_t &out) {
    if (!s || !s[0]) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return oslogic::parseBase(s + 2, 16, out);
    int32_t sv = 0;
    if (s[0] == '-' && oslogic::parseSigned(s, sv)) {
      out = (uint32_t)sv;
      return true;
    }
    return oslogic::parseBase(s, 10, out);
  }

  void fieldEdited(int f) {
    if (syncing_) return;
    const char *t = lv_textarea_get_text(fields_[f]);
    if (!t[0]) return;
    uint32_t v = 0;
    bool ok = false;
    if (f == Dec) {
      int32_t sv = 0;
      if (t[0] == '-') {
        ok = oslogic::parseSigned(t, sv);
        v = (uint32_t)sv;
      } else {
        ok = oslogic::parseBase(t, 10, v);
      }
    } else {
      ok = oslogic::parseBase(t, f == Hex ? 16 : f == Bin ? 2 : 8, v);
    }
    if (!ok) {
      lv_obj_add_style(fields_[f], Theme::error(), 0);
      return;
    }
    lv_obj_remove_style(fields_[f], Theme::error(), 0);
    value_ = v;
    sync(f);
  }

  void sync(int except) {
    syncing_ = true;
    char buf[40];
    for (int f = 0; f < FieldCount; ++f) {
      if (f == except) continue;
      if (f == Dec) {
        if (signed_) snprintf(buf, sizeof(buf), "%ld", (long)(int32_t)value_);
        else snprintf(buf, sizeof(buf), "%lu", (unsigned long)value_);
      } else {
        oslogic::toBase(value_, f == Hex ? 16 : f == Bin ? 2 : 8, buf, sizeof(buf));
      }
      lv_textarea_set_text(fields_[f], buf);
      lv_obj_remove_style(fields_[f], Theme::error(), 0);
    }
    for (int i = 0; i < 32; ++i) {
      bool on = (value_ >> (31 - i)) & 1u;
      if (on) lv_btnmatrix_set_btn_ctrl(bits_, (uint16_t)i, LV_BTNMATRIX_CTRL_CHECKED);
      else lv_btnmatrix_clear_btn_ctrl(bits_, (uint16_t)i, LV_BTNMATRIX_CTRL_CHECKED);
    }
    int hb = oslogic::highestSetBit(value_);
    if (hb < 0) lv_label_set_text_fmt(info_, "Bits set: %d   Highest bit: none", oslogic::popcount32(value_));
    else lv_label_set_text_fmt(info_, "Bits set: %d   Highest bit: %d", oslogic::popcount32(value_), hb);
    syncing_ = false;
  }
};
} // namespace

AppBase *createBinaryApp() { return new (std::nothrow) BinaryApp(); }
