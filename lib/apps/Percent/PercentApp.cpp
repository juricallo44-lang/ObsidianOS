#include "PercentApp.h"

#include <math.h>
#include <new>
#include <stdio.h>

#include "AppKit.h"
#include "Settings.h"
#include "os_logic/expr.h"

namespace {
struct ModeText {
  const char *x;
  const char *y;
  const char *caption;
};
const ModeText kModes[3] = {
    {"X (percent)", "Y (value)", "X% of Y"},
    {"X (part)", "Y (whole)", "X is this % of Y"},
    {"From", "To", "Change from X to Y"},
};

class PercentApp : public AppBase {
public:
  AppId id() const override { return AppId::Percent; }
  const char *title() const override { return "Percent"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    mode_ = (int)Settings::getInt("pct", "mode", 0);
    if (mode_ < 0 || mode_ > 2) mode_ = 0;
    Ui::header(root, "Percent");
    lv_obj_t *body = Ui::body(root);
    static const char *const kNames[] = {"X% of Y", "X is ?% of Y", "Change"};
    lv_obj_t *tabs = Ui::tabs(body, kNames, 3, mode_,
             [](void *ud, int idx) {
               PercentApp *self = static_cast<PercentApp *>(ud);
               self->mode_ = idx;
               Settings::setInt("pct", "mode", idx);
               self->relabel();
               self->update();
             },
             this);
    lv_obj_set_style_text_font(tabs, Theme::font12(), LV_PART_ITEMS); // "X is ?% of Y" needs the room
    capX_ = Ui::sectionTitle(body, "");
    inX_ = Ui::input(body, "0", Ui::InputKind::Decimal, 18);
    capY_ = Ui::sectionTitle(body, "");
    inY_ = Ui::input(body, "0", Ui::InputKind::Decimal, 18);
    Ui::onInputChanged(inX_, [](void *ud) { static_cast<PercentApp *>(ud)->update(); }, this);
    Ui::onInputChanged(inY_, [](void *ud) { static_cast<PercentApp *>(ud)->update(); }, this);
    result_ = Kit::valueCard(body, "Result", "-");
    explain_ = Ui::labelWrap(body, "", Theme::muted());
    relabel();
    update();
  }

private:
  lv_obj_t *capX_ = nullptr;
  lv_obj_t *capY_ = nullptr;
  lv_obj_t *inX_ = nullptr;
  lv_obj_t *inY_ = nullptr;
  lv_obj_t *result_ = nullptr;
  lv_obj_t *explain_ = nullptr;
  int mode_ = 0;

  void relabel() {
    lv_label_set_text(capX_, kModes[mode_].x);
    lv_label_set_text(capY_, kModes[mode_].y);
  }

  static void fmt(double v, char *out, size_t cap) { oslogic::formatNumber(round(v * 1e6) / 1e6, out, cap); }

  void update() {
    lv_obj_remove_style(result_, Theme::success(), 0);
    lv_obj_remove_style(result_, Theme::error(), 0);
    double x = 0, y = 0;
    bool okX = Kit::parseDouble(lv_textarea_get_text(inX_), x);
    bool okY = Kit::parseDouble(lv_textarea_get_text(inY_), y);
    if (!okX || !okY) {
      lv_label_set_text(result_, "-");
      lv_label_set_text(explain_, "Enter both values.");
      return;
    }
    char r[32], a[32], b[32];
    fmt(x, a, sizeof(a));
    fmt(y, b, sizeof(b));
    if (mode_ == 0) {
      fmt(x / 100.0 * y, r, sizeof(r));
      lv_label_set_text(result_, r);
      lv_label_set_text_fmt(explain_, "%s%% of %s is %s", a, b, r);
      return;
    }
    if (y == 0 && mode_ == 1) {
      lv_label_set_text(result_, "-");
      lv_label_set_text(explain_, "The whole (Y) can't be zero.");
      return;
    }
    if (x == 0 && mode_ == 2) {
      lv_label_set_text(result_, "-");
      lv_label_set_text(explain_, "A change from zero has no percentage.");
      return;
    }
    if (mode_ == 1) {
      fmt(x / y * 100.0, r, sizeof(r));
      lv_label_set_text_fmt(result_, "%s%%", r);
      lv_label_set_text_fmt(explain_, "%s is %s%% of %s", a, r, b);
      return;
    }
    double ch = (y - x) / fabs(x) * 100.0;
    fmt(fabs(ch), r, sizeof(r));
    const char *sign = ch > 0 ? "+" : (ch < 0 ? "-" : "");
    lv_label_set_text_fmt(result_, "%s%s%%", sign, r);
    if (ch > 0) lv_obj_add_style(result_, Theme::success(), 0);
    else if (ch < 0) lv_obj_add_style(result_, Theme::error(), 0);
    char d[32];
    fmt(y - x, d, sizeof(d));
    lv_label_set_text_fmt(explain_, "From %s to %s: %s by %s (%s%s%%)", a, b,
                          ch > 0 ? "up" : (ch < 0 ? "down" : "unchanged"), d, sign, r);
  }
};
} // namespace

AppBase *createPercentApp() { return new (std::nothrow) PercentApp(); }
