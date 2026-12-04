#include "TipSplitApp.h"

#include <new>
#include <stdio.h>

#include "AppKit.h"
#include "Settings.h"
#include "os_logic/misc.h"

namespace {
constexpr int kPresets[] = {10, 15, 18, 20};

class TipSplitApp : public AppBase {
public:
  AppId id() const override { return AppId::TipSplit; }
  const char *title() const override { return "Tip Split"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    tipPct_ = (int)Settings::getInt("tip", "pct", 15);
    people_ = (int)Settings::getInt("tip", "people", 2);
    roundUp_ = Settings::getInt("tip", "round", 0) != 0;
    Ui::header(root, "Tip Split");
    lv_obj_t *body = Ui::body(root);

    perPerson_ = Kit::valueCard(body, "Each person pays", "0.00", true);

    Ui::sectionTitle(body, "Bill");
    bill_ = Ui::input(body, "Bill amount", Ui::InputKind::Decimal, 12);
    Ui::onInputChanged(bill_, [](void *ud) { static_cast<TipSplitApp *>(ud)->update(); }, this);

    Ui::sectionTitle(body, "Tip");
    static const char *const kNames[] = {"10%", "15%", "18%", "20%", "Custom"};
    int sel = 4;
    for (int i = 0; i < 4; ++i)
      if (kPresets[i] == tipPct_) sel = i;
    tabs_ = Ui::tabs(body, kNames, 5, sel,
                     [](void *ud, int idx) {
                       TipSplitApp *self = static_cast<TipSplitApp *>(ud);
                       if (idx < 4) {
                         self->tipPct_ = kPresets[idx];
                         lv_slider_set_value(Ui::rowSlider(self->slider_), self->tipPct_, LV_ANIM_ON);
                         lv_label_set_text_fmt(Ui::rowRight(self->slider_), "%d", self->tipPct_);
                       }
                       self->update();
                     },
                     this);
    slider_ = Ui::sliderRow(body, "Custom tip %", 0, 40, tipPct_,
                            [](void *ud, int v) {
                              TipSplitApp *self = static_cast<TipSplitApp *>(ud);
                              self->tipPct_ = v;
                              int idx = 4;
                              for (int i = 0; i < 4; ++i)
                                if (kPresets[i] == v) idx = i;
                              Ui::tabsSelect(self->tabs_, idx);
                              self->update();
                            },
                            this);

    lv_obj_t *pr = Ui::row(body, 8);
    lv_obj_set_flex_align(pr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::label(pr, "People", Theme::text());
    Ui::stepper(pr, 1, 20, 1, people_,
                [](void *ud, int v) {
                  TipSplitApp *self = static_cast<TipSplitApp *>(ud);
                  self->people_ = v;
                  self->update();
                },
                this);
    Ui::toggleRow(body, "Round up per person", roundUp_,
                  [](void *ud, int on) {
                    TipSplitApp *self = static_cast<TipSplitApp *>(ud);
                    self->roundUp_ = on != 0;
                    self->update();
                  },
                  this);

    lv_obj_t *card = Ui::card(body);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 6, 0);
    tipTotal_ = Kit::kvRow(card, "Tip", "0.00");
    grand_ = Kit::kvRow(card, "Total", "0.00");
    extra_ = Kit::kvRow(card, "Rounding extra", "0.00");
    update();
  }

  void onPause() override { persist(); }
  void onDestroy() override { persist(); }

private:
  lv_obj_t *bill_ = nullptr;
  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *slider_ = nullptr;
  lv_obj_t *perPerson_ = nullptr;
  lv_obj_t *tipTotal_ = nullptr;
  lv_obj_t *grand_ = nullptr;
  lv_obj_t *extra_ = nullptr;
  int tipPct_ = 15;
  int people_ = 2;
  bool roundUp_ = false;

  void persist() {
    Settings::setInt("tip", "pct", tipPct_);
    Settings::setInt("tip", "people", people_);
    Settings::setInt("tip", "round", roundUp_ ? 1 : 0);
  }

  void update() {
    int64_t bill = 0;
    const char *t = lv_textarea_get_text(bill_);
    if (!t[0] || !oslogic::parseCents(t, bill) || bill < 0) bill = 0;
    int64_t tip = oslogic::percentOfCents(bill, tipPct_ * 100);
    int64_t total = bill + tip;
    int64_t each = (total + people_ - 1) / people_; // never short-change the bill
    int64_t extra = each * people_ - total;
    if (roundUp_) {
      int64_t rounded = ((each + 99) / 100) * 100;
      extra += (rounded - each) * people_;
      each = rounded;
    }
    char b[32];
    oslogic::formatCents(each, b, sizeof(b));
    lv_label_set_text(perPerson_, b);
    char tl[48], cents[32];
    oslogic::formatCents(tip, cents, sizeof(cents));
    snprintf(tl, sizeof(tl), "%s  (%d%%)", cents, tipPct_);
    lv_label_set_text(tipTotal_, tl);
    oslogic::formatCents(total, b, sizeof(b));
    lv_label_set_text(grand_, b);
    oslogic::formatCents(extra, b, sizeof(b));
    lv_label_set_text(extra_, b);
  }
};
} // namespace

AppBase *createTipSplitApp() { return new (std::nothrow) TipSplitApp(); }
