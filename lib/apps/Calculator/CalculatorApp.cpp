#include "CalculatorApp.h"

#include <ArduinoJson.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Settings.h"
#include "Storage.h"
#include "Toast.h"
#include "os_logic/expr.h"

namespace {
constexpr const char *kTapePath = "/littlefs/calc_tape.json";
constexpr int kTapeMax = 50;
constexpr size_t kExprMax = 120;

struct TapeEntry {
  char expr[kExprMax];
  char result[32];
};

// Standard: 6 rows x 4
const char *const kStdMap[] = {"MC", "MR", "M+", "M-", "\n",                      //
                               "C", "(", ")", LV_SYMBOL_BACKSPACE, "\n",          //
                               "7", "8", "9", "/", "\n",                          //
                               "4", "5", "6", "*", "\n",                          //
                               "1", "2", "3", "-", "\n",                          //
                               "0", ".", "=", "+", ""};
// Scientific: 8 rows x 5 (first two rows change with 2nd)
const char *const kSciMap[] = {"2nd", "sin", "cos", "tan", "DEG", "\n",           //
                               "ln", "log", "sqrt", "cbrt", "abs", "\n",          //
                               "x^2", "x^y", "1/x", "n!", "pi", "\n",             //
                               "C", "(", ")", "%", LV_SYMBOL_BACKSPACE, "\n",     //
                               "7", "8", "9", "/", "e", "\n",                     //
                               "4", "5", "6", "*", "ANS", "\n",                   //
                               "1", "2", "3", "-", "MR", "\n",                    //
                               "0", ".", "=", "+", "M+", ""};
const char *const kSciMap2[] = {"2nd", "asin", "acos", "atan", "DEG", "\n",       //
                                "sinh", "cosh", "tanh", "10^x", "e^x", "\n",      //
                                "x^2", "x^y", "1/x", "n!", "pi", "\n",            //
                                "C", "(", ")", "%", LV_SYMBOL_BACKSPACE, "\n",    //
                                "7", "8", "9", "/", "e", "\n",                    //
                                "4", "5", "6", "*", "ANS", "\n",                  //
                                "1", "2", "3", "-", "MR", "\n",                   //
                                "0", ".", "=", "+", "M+", ""};
const char *const kSciMapRad[] = {"2nd", "sin", "cos", "tan", "RAD", "\n",        //
                                  "ln", "log", "sqrt", "cbrt", "abs", "\n",       //
                                  "x^2", "x^y", "1/x", "n!", "pi", "\n",          //
                                  "C", "(", ")", "%", LV_SYMBOL_BACKSPACE, "\n",  //
                                  "7", "8", "9", "/", "e", "\n",                  //
                                  "4", "5", "6", "*", "ANS", "\n",                //
                                  "1", "2", "3", "-", "MR", "\n",                 //
                                  "0", ".", "=", "+", "M+", ""};
const char *const kSciMap2Rad[] = {"2nd", "asin", "acos", "atan", "RAD", "\n",    //
                                   "sinh", "cosh", "tanh", "10^x", "e^x", "\n",   //
                                   "x^2", "x^y", "1/x", "n!", "pi", "\n",         //
                                   "C", "(", ")", "%", LV_SYMBOL_BACKSPACE, "\n", //
                                   "7", "8", "9", "/", "e", "\n",                 //
                                   "4", "5", "6", "*", "ANS", "\n",               //
                                   "1", "2", "3", "-", "MR", "\n",                //
                                   "0", ".", "=", "+", "M+", ""};

bool isOperatorChar(char c) { return c == '+' || c == '-' || c == '*' || c == '/' || c == '^'; }

class CalculatorApp : public AppBase {
public:
  AppId id() const override { return AppId::Calculator; }
  const char *title() const override { return "Calculator"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    root_ = root;
    ctx_.degrees = Settings::getInt("calc", "deg", 1) != 0;
    scientific_ = Settings::getInt("calc", "sci", 0) != 0;
    loadTape();
    Ui::header(root, "Calculator", LV_SYMBOL_LIST, [](void *ud) { static_cast<CalculatorApp *>(ud)->showTape(); },
               this);

    lv_obj_t *disp = Ui::plain(root);
    lv_obj_set_size(disp, 320, 76);
    lv_obj_set_pos(disp, 0, Ui::kHeaderH);
    memLbl_ = Ui::label(disp, "", Theme::accentText());
    lv_obj_set_style_text_font(memLbl_, Theme::font12(), 0);
    lv_obj_set_pos(memLbl_, 14, 2);
    exprLbl_ = Ui::label(disp, "", Theme::muted());
    lv_obj_set_style_text_font(exprLbl_, Theme::font16(), 0);
    lv_label_set_long_mode(exprLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(exprLbl_, 260);
    lv_obj_set_style_text_align(exprLbl_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(exprLbl_, LV_ALIGN_TOP_RIGHT, -14, 2);
    resLbl_ = Ui::label(disp, "0", Theme::big());
    lv_label_set_long_mode(resLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(resLbl_, 292);
    lv_obj_set_style_text_align(resLbl_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(resLbl_, LV_ALIGN_BOTTOM_RIGHT, -14, -4);

    static const char *const kModes[] = {"Standard", "Scientific"};
    lv_obj_t *tabs = Ui::tabs(root, kModes, 2, scientific_ ? 1 : 0,
                              [](void *ud, int idx) { static_cast<CalculatorApp *>(ud)->setScientific(idx == 1); },
                              this);
    lv_obj_set_width(tabs, 296);
    lv_obj_set_pos(tabs, 12, Ui::kHeaderH + 78);

    pad_ = Kit::keypad(root, kStdMap, 296, 432 - (Ui::kHeaderH + 124) - 8, 5);
    lv_obj_set_pos(pad_, 12, Ui::kHeaderH + 124);
    KIT_EVENT(pad_, CalculatorApp, onKey, LV_EVENT_VALUE_CHANGED);
    setScientific(scientific_);
    refresh();
  }

  void onPause() override { saveTape(); }
  void onDestroy() override { saveTape(); }

  void onKey(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    uint16_t id = lv_btnmatrix_get_selected_btn(bm);
    const char *k = lv_btnmatrix_get_btn_text(bm, id);
    if (!k) return;
    AudioService::keyClick();
    press(k);
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *exprLbl_ = nullptr;
  lv_obj_t *resLbl_ = nullptr;
  lv_obj_t *memLbl_ = nullptr;
  lv_obj_t *pad_ = nullptr;
  oslogic::ExprContext ctx_;
  bool scientific_ = false;
  bool second_ = false;
  bool justEvaluated_ = false;
  bool error_ = false;
  double memory_ = 0;
  bool hasMemory_ = false;
  char expr_[kExprMax] = "";
  char lastExpr_[kExprMax] = "";
  TapeEntry *tape_ = nullptr; // PSRAM, kTapeMax entries, newest first
  int tapeCount_ = 0;
  bool tapeDirty_ = false;

  void setScientific(bool on) {
    scientific_ = on;
    Settings::setInt("calc", "sci", on ? 1 : 0);
    applyMap();
  }

  void applyMap() {
    const char *const *map = kStdMap;
    if (scientific_) {
      if (ctx_.degrees) map = second_ ? kSciMap2 : kSciMap;
      else map = second_ ? kSciMap2Rad : kSciMapRad;
    }
    lv_btnmatrix_set_map(pad_, const_cast<const char **>(map));
    lv_obj_set_style_text_font(pad_, scientific_ ? Theme::font14() : Theme::font20(), LV_PART_ITEMS);
    // accent the "=" key and highlight 2nd while active
    int eq = -1, nd = -1;
    for (int i = 0, b = 0; map[i][0]; ++i) {
      if (!strcmp(map[i], "\n")) continue;
      if (!strcmp(map[i], "=")) eq = b;
      if (!strcmp(map[i], "2nd")) nd = b;
      ++b;
    }
    lv_btnmatrix_clear_btn_ctrl_all(pad_, LV_BTNMATRIX_CTRL_CHECKED);
    if (eq >= 0) lv_btnmatrix_set_btn_ctrl(pad_, (uint16_t)eq, LV_BTNMATRIX_CTRL_CHECKED);
    if (nd >= 0 && second_) lv_btnmatrix_set_btn_ctrl(pad_, (uint16_t)nd, LV_BTNMATRIX_CTRL_CHECKED);
    lv_btnmatrix_set_btn_ctrl_all(pad_, LV_BTNMATRIX_CTRL_NO_REPEAT);
    lv_btnmatrix_clear_btn_ctrl_all(pad_, LV_BTNMATRIX_CTRL_CHECKABLE);
  }

  void append(const char *s) {
    if (error_) {
      expr_[0] = 0;
      error_ = false;
    }
    if (justEvaluated_) {
      // operators continue from the previous answer, anything else starts over
      if (isOperatorChar(s[0]) || s[0] == '%' || s[0] == '!' || !strcmp(s, "^2") || !strcmp(s, "^"))
        strlcpy(expr_, "ANS", sizeof(expr_));
      else expr_[0] = 0;
      justEvaluated_ = false;
    }
    if (strlen(expr_) + strlen(s) >= sizeof(expr_) - 1) {
      Toast::warning("Expression too long");
      return;
    }
    strlcat(expr_, s, sizeof(expr_));
  }

  void backspace() {
    if (justEvaluated_ || error_) {
      clearAll();
      return;
    }
    size_t n = strlen(expr_);
    if (!n) return;
    // delete whole function names / constants at once
    static const char *const kTokens[] = {"asin(", "acos(", "atan(", "sinh(", "cosh(", "tanh(", "sqrt(", "cbrt(",
                                          "sin(",  "cos(",  "tan(",  "abs(",  "log(",  "ln(",   "ANS",   "pi"};
    for (const char *t : kTokens) {
      size_t tl = strlen(t);
      if (n >= tl && !strcmp(expr_ + n - tl, t)) {
        expr_[n - tl] = 0;
        return;
      }
    }
    expr_[n - 1] = 0;
  }

  void clearAll() {
    expr_[0] = 0;
    lastExpr_[0] = 0;
    justEvaluated_ = false;
    error_ = false;
  }

  bool evalCurrent(double &v) {
    const char *src = expr_[0] ? expr_ : "0";
    oslogic::ExprResult r = oslogic::evaluate(src, ctx_);
    if (!r.ok()) return false;
    v = r.value;
    return true;
  }

  void equals() {
    if (!expr_[0] || justEvaluated_) return;
    oslogic::ExprResult r = oslogic::evaluate(expr_, ctx_);
    strlcpy(lastExpr_, expr_, sizeof(lastExpr_));
    if (!r.ok()) {
      error_ = true;
      lv_label_set_text(resLbl_, r.message());
      lv_obj_add_style(resLbl_, Theme::error(), 0);
      lv_label_set_text_fmt(exprLbl_, "%s =", lastExpr_);
      AudioService::playSequence(SoundId::Error);
      return;
    }
    ctx_.ans = r.value;
    char res[32];
    oslogic::formatNumber(r.value, res, sizeof(res));
    pushTape(expr_, res);
    strlcpy(expr_, res, sizeof(expr_));
    justEvaluated_ = true;
  }

  void memoryOp(const char *k) {
    double v = 0;
    if (!strcmp(k, "MC")) {
      memory_ = 0;
      hasMemory_ = false;
    } else if (!strcmp(k, "MR")) {
      if (!hasMemory_) return;
      char buf[32];
      oslogic::formatNumber(memory_, buf, sizeof(buf));
      if (memory_ < 0) {
        char wrapped[36];
        snprintf(wrapped, sizeof(wrapped), "(%s)", buf);
        append(wrapped);
      } else {
        append(buf);
      }
    } else if (evalCurrent(v)) {
      memory_ += !strcmp(k, "M+") ? v : -v;
      hasMemory_ = true;
      Toast::info(!strcmp(k, "M+") ? "Added to memory" : "Subtracted from memory");
    } else {
      Toast::error("Fix the expression first");
    }
  }

  void press(const char *k) {
    if (!strcmp(k, "=")) equals();
    else if (!strcmp(k, "C")) clearAll();
    else if (!strcmp(k, LV_SYMBOL_BACKSPACE)) backspace();
    else if (!strcmp(k, "MC") || !strcmp(k, "MR") || !strcmp(k, "M+") || !strcmp(k, "M-")) memoryOp(k);
    else if (!strcmp(k, "2nd")) {
      second_ = !second_;
      applyMap();
    } else if (!strcmp(k, "DEG") || !strcmp(k, "RAD")) {
      ctx_.degrees = !ctx_.degrees;
      Settings::setInt("calc", "deg", ctx_.degrees ? 1 : 0);
      applyMap();
    } else if (!strcmp(k, "x^2")) append("^2");
    else if (!strcmp(k, "x^y")) append("^");
    else if (!strcmp(k, "1/x")) {
      if (justEvaluated_) {
        strlcpy(expr_, "1/ANS", sizeof(expr_));
        justEvaluated_ = false;
      } else {
        append("1/(");
      }
    } else if (!strcmp(k, "n!")) append("!");
    else if (!strcmp(k, "10^x")) append("10^(");
    else if (!strcmp(k, "e^x")) append("e^(");
    else if (!strcmp(k, "pi") || !strcmp(k, "e") || !strcmp(k, "ANS") || !strcmp(k, "%") || strlen(k) == 1) append(k);
    else {
      char fn[12];
      snprintf(fn, sizeof(fn), "%s(", k); // sin, cos, ..., sqrt, abs
      append(fn);
      if (second_) {
        second_ = false;
        applyMap();
      }
    }
    refresh();
  }

  void refresh() {
    lv_label_set_text(memLbl_, hasMemory_ ? "M" : "");
    if (error_) return;
    lv_obj_remove_style(resLbl_, Theme::error(), 0);
    if (justEvaluated_) {
      lv_label_set_text_fmt(exprLbl_, "%s =", lastExpr_);
      lv_label_set_text(resLbl_, expr_);
      return;
    }
    lv_label_set_text(exprLbl_, expr_[0] ? expr_ : "");
    double v = 0;
    if (!expr_[0]) {
      lv_label_set_text(resLbl_, "0");
    } else if (evalCurrent(v)) {
      char res[32];
      oslogic::formatNumber(v, res, sizeof(res));
      lv_label_set_text(resLbl_, res); // live preview
    } else {
      lv_label_set_text(resLbl_, " ");
    }
  }

  // ------------------------------------------------------------ tape
  void loadTape() {
    tape_ = static_cast<TapeEntry *>(heap_caps_calloc(kTapeMax, sizeof(TapeEntry), MALLOC_CAP_SPIRAM));
    if (!tape_) return;
    JsonDocument doc(Json::psram());
    if (!Storage::loadJson(kTapePath, doc)) return;
    JsonArrayConst items = doc["items"].as<JsonArrayConst>();
    for (JsonObjectConst it : items) {
      if (tapeCount_ >= kTapeMax) break;
      strlcpy(tape_[tapeCount_].expr, it["e"] | "", kExprMax);
      strlcpy(tape_[tapeCount_].result, it["r"] | "", sizeof(tape_[0].result));
      ++tapeCount_;
    }
  }

  void saveTape() {
    if (!tape_ || !tapeDirty_) return;
    JsonDocument doc(Json::psram());
    JsonArray items = doc["items"].to<JsonArray>();
    for (int i = 0; i < tapeCount_; ++i) {
      JsonObject o = items.add<JsonObject>();
      o["e"] = tape_[i].expr;
      o["r"] = tape_[i].result;
    }
    if (Storage::saveJson(kTapePath, doc)) tapeDirty_ = false;
  }

  void pushTape(const char *e, const char *r) {
    if (!tape_) return;
    int n = tapeCount_ < kTapeMax ? tapeCount_ : kTapeMax - 1;
    memmove(&tape_[1], &tape_[0], (size_t)n * sizeof(TapeEntry));
    strlcpy(tape_[0].expr, e, kExprMax);
    strlcpy(tape_[0].result, r, sizeof(tape_[0].result));
    tapeCount_ = n + 1;
    tapeDirty_ = true;
  }

  void showTape() {
    s_self = this;
    lv_obj_t *box = Ui::sheet("Tape", 380);
    if (!tape_ || tapeCount_ == 0) {
      Ui::labelWrap(box, "No results yet. Finished calculations appear here.", Theme::muted());
      return;
    }
    for (int i = 0; i < tapeCount_; ++i) {
      Ui::RowOpts o;
      o.subtitle = tape_[i].expr;
      Ui::listRow(box, tape_[i].result, o, [](void *ud) {
        // user data packs the index; the app pointer is the current app
        CalculatorApp *self = s_self;
        if (!self) return;
        self->reuse((int)(intptr_t)ud);
      }, (void *)(intptr_t)i);
    }
    lv_obj_t *clr = Ui::button(
        box, LV_SYMBOL_TRASH " Clear tape", false,
        [](void *) {
          if (!s_self) return;
          s_self->tapeCount_ = 0;
          s_self->tapeDirty_ = true;
          s_self->saveTape();
          Ui::closeModal();
          Toast::info("Tape cleared");
        },
        nullptr);
    lv_obj_set_width(clr, lv_pct(100));
  }

  void reuse(int idx) {
    if (idx < 0 || idx >= tapeCount_) return;
    Ui::closeModal();
    if (justEvaluated_ || error_) {
      expr_[0] = 0;
      justEvaluated_ = false;
      error_ = false;
    }
    append(tape_[idx].result);
    refresh();
  }

public:
  static CalculatorApp *s_self;
  ~CalculatorApp() override {
    if (s_self == this) s_self = nullptr;
    if (tape_) heap_caps_free(tape_);
  }
};

CalculatorApp *CalculatorApp::s_self = nullptr;
} // namespace

AppBase *createCalculatorApp() { return new (std::nothrow) CalculatorApp(); }
