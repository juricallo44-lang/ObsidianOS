#include "ConvertApp.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "Settings.h"
#include "os_logic/units.h"

namespace {
using oslogic::UnitCategory;

class ConvertApp : public AppBase {
public:
  AppId id() const override { return AppId::Convert; }
  const char *title() const override { return "Convert"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    cat_ = (int)Settings::getInt("conv", "cat", 0);
    if (cat_ < 0 || cat_ >= (int)UnitCategory::Count) cat_ = 0;
    precision_ = (int)Settings::getInt("conv", "prec", 4);
    Ui::header(root, "Convert");
    lv_obj_t *body = Ui::body(root);

    char cats[96] = "";
    for (int c = 0; c < (int)UnitCategory::Count; ++c) {
      if (c) strlcat(cats, "\n", sizeof(cats));
      strlcat(cats, oslogic::categoryName((UnitCategory)c), sizeof(cats));
    }
    Ui::sectionTitle(body, "Category");
    catDd_ = Ui::dropdown(body, cats, cat_, [](void *ud, int idx) { static_cast<ConvertApp *>(ud)->setCategory(idx); },
                          this);
    lv_obj_set_width(catDd_, lv_pct(100));

    lv_obj_t *c1 = Ui::card(body);
    lv_obj_set_flex_flow(c1, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c1, 6, 0);
    Ui::label(c1, "From", Theme::small());
    inA_ = Ui::input(c1, "Value", Ui::InputKind::Decimal, 20);
    ddA_ = Ui::dropdown(c1, "", 0, [](void *ud, int) { static_cast<ConvertApp *>(ud)->unitsChanged(true); }, this);
    lv_obj_set_width(ddA_, lv_pct(100));

    lv_obj_t *mid = Ui::row(body, 8);
    lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::iconButton(mid, LV_SYMBOL_LOOP, [](void *ud) { static_cast<ConvertApp *>(ud)->swap(); }, this, 44);
    lv_obj_t *hint = Ui::label(mid, "Swap", Theme::muted());
    (void)hint;

    lv_obj_t *c2 = Ui::card(body);
    lv_obj_set_flex_flow(c2, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c2, 6, 0);
    Ui::label(c2, "To", Theme::small());
    inB_ = Ui::input(c2, "Value", Ui::InputKind::Decimal, 20);
    ddB_ = Ui::dropdown(c2, "", 0, [](void *ud, int) { static_cast<ConvertApp *>(ud)->unitsChanged(false); }, this);
    lv_obj_set_width(ddB_, lv_pct(100));

    Ui::onInputChanged(inA_, [](void *ud) { static_cast<ConvertApp *>(ud)->recompute(true); }, this);
    Ui::onInputChanged(inB_, [](void *ud) { static_cast<ConvertApp *>(ud)->recompute(false); }, this);

    formula_ = Ui::labelWrap(body, "", Theme::small());

    lv_obj_t *pr = Ui::row(body, 8);
    lv_obj_set_flex_align(pr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::label(pr, "Decimal places", Theme::text());
    Ui::stepper(pr, 0, 10, 1, precision_,
                [](void *ud, int v) {
                  ConvertApp *self = static_cast<ConvertApp *>(ud);
                  self->precision_ = v;
                  Settings::setInt("conv", "prec", v);
                  self->recompute(self->lastFromA_);
                },
                this);

    setCategory(cat_);
    lv_textarea_set_text(inA_, "1");
    recompute(true);
  }

private:
  lv_obj_t *catDd_ = nullptr;
  lv_obj_t *inA_ = nullptr;
  lv_obj_t *inB_ = nullptr;
  lv_obj_t *ddA_ = nullptr;
  lv_obj_t *ddB_ = nullptr;
  lv_obj_t *formula_ = nullptr;
  int cat_ = 0;
  int precision_ = 4;
  bool updating_ = false;
  bool lastFromA_ = true;

  UnitCategory cat() const { return (UnitCategory)cat_; }

  void setCategory(int idx) {
    cat_ = idx;
    Settings::setInt("conv", "cat", idx);
    char opts[512] = "";
    int n = oslogic::unitCount(cat());
    for (int i = 0; i < n; ++i) {
      const oslogic::UnitDef &u = oslogic::unitAt(cat(), i);
      char line[48];
      snprintf(line, sizeof(line), "%s%s (%s)", i ? "\n" : "", u.name, u.symbol);
      strlcat(opts, line, sizeof(opts));
    }
    lv_dropdown_set_options(ddA_, opts);
    lv_dropdown_set_options(ddB_, opts);
    char keyA[8], keyB[8];
    snprintf(keyA, sizeof(keyA), "a%d", idx);
    snprintf(keyB, sizeof(keyB), "b%d", idx);
    int a = (int)Settings::getInt("conv", keyA, 0);
    int b = (int)Settings::getInt("conv", keyB, n > 1 ? 1 : 0);
    lv_dropdown_set_selected(ddA_, (uint16_t)(a < n ? a : 0));
    lv_dropdown_set_selected(ddB_, (uint16_t)(b < n ? b : 0));
    recompute(true);
  }

  void unitsChanged(bool) {
    char keyA[8], keyB[8];
    snprintf(keyA, sizeof(keyA), "a%d", cat_);
    snprintf(keyB, sizeof(keyB), "b%d", cat_);
    Settings::setInt("conv", keyA, lv_dropdown_get_selected(ddA_));
    Settings::setInt("conv", keyB, lv_dropdown_get_selected(ddB_));
    recompute(lastFromA_);
  }

  void swap() {
    uint16_t a = lv_dropdown_get_selected(ddA_);
    lv_dropdown_set_selected(ddA_, lv_dropdown_get_selected(ddB_));
    lv_dropdown_set_selected(ddB_, a);
    updating_ = true;
    char tmp[32];
    strlcpy(tmp, lv_textarea_get_text(inA_), sizeof(tmp));
    lv_textarea_set_text(inA_, lv_textarea_get_text(inB_));
    lv_textarea_set_text(inB_, tmp);
    updating_ = false;
    unitsChanged(true);
  }

  void recompute(bool fromA) {
    if (updating_) return;
    lastFromA_ = fromA;
    lv_obj_t *src = fromA ? inA_ : inB_;
    lv_obj_t *dst = fromA ? inB_ : inA_;
    int from = lv_dropdown_get_selected(fromA ? ddA_ : ddB_);
    int to = lv_dropdown_get_selected(fromA ? ddB_ : ddA_);
    double v = 0;
    updating_ = true;
    if (Kit::parseDouble(lv_textarea_get_text(src), v)) {
      double r = oslogic::convertUnit(cat(), from, to, v);
      char out[40];
      Kit::fmtFixed(r, precision_, true, out, sizeof(out));
      lv_textarea_set_text(dst, out);
      // one-unit reference line
      double one = oslogic::convertUnit(cat(), lv_dropdown_get_selected(ddA_), lv_dropdown_get_selected(ddB_), 1.0);
      char oneTxt[40];
      Kit::fmtFixed(one, precision_ < 6 ? 6 : precision_, true, oneTxt, sizeof(oneTxt));
      const oslogic::UnitDef &ua = oslogic::unitAt(cat(), lv_dropdown_get_selected(ddA_));
      const oslogic::UnitDef &ub = oslogic::unitAt(cat(), lv_dropdown_get_selected(ddB_));
      lv_label_set_text_fmt(formula_, "1 %s = %s %s", ua.symbol, oneTxt, ub.symbol);
    } else {
      lv_textarea_set_text(dst, "");
    }
    updating_ = false;
  }
};
} // namespace

AppBase *createConvertApp() { return new (std::nothrow) ConvertApp(); }
