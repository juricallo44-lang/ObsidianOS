#include "ShoppingApp.h"

#include <ctype.h>
#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "AppKit.h"
#include "Storage.h"
#include "Toast.h"

namespace {
constexpr int kMax = 150;
constexpr int kCats = 7;
constexpr const char *kPath = FS_ROOT "/shopping.json";
const char *const kCatName[kCats] = {"Produce", "Dairy", "Bakery", "Meat & Fish", "Pantry", "Household", "Other"};
const char *const kUnits[] = {"",    "pcs", "kg",   "g",      "l",   "ml",
                              "pack", "box", "bottle", "can", "dozen", "bag"};
constexpr int kUnitCount = 12;

struct Item {
  char name[40];
  uint8_t cat;
  uint8_t unit; // index into kUnits
  int16_t qty;
  bool checked;
};

class ShoppingApp : public AppBase {
public:
  AppId id() const override { return AppId::Shopping; }
  const char *title() const override { return "Shopping"; }

  ~ShoppingApp() override { heap_caps_free(items_); }

  void onCreate(lv_obj_t *root, const Intent &) override {
    root_ = root;
    items_ = static_cast<Item *>(heap_caps_calloc(kMax, sizeof(Item), MALLOC_CAP_SPIRAM));
    load();
    Ui::header(root, "Shopping", LV_SYMBOL_TRASH, [](void *ud) { static_cast<ShoppingApp *>(ud)->clearChecked(); },
               this);
    lv_obj_t *add = Ui::row(root, 6);
    lv_obj_set_width(add, 300);
    lv_obj_set_pos(add, 10, Ui::kHeaderH);
    quick_ = Ui::input(add, "Add, e.g. 2 kg apples", Ui::InputKind::Text, 40);
    lv_obj_set_flex_grow(quick_, 1);
    Ui::onInputDone(quick_, [](void *ud) { static_cast<ShoppingApp *>(ud)->quickAdd(); }, this);
    char opts[96] = "";
    for (int c = 0; c < kCats; ++c) {
      if (c) strlcat(opts, "\n", sizeof(opts));
      strlcat(opts, kCatName[c], sizeof(opts));
    }
    catDd_ = Ui::dropdown(add, opts, addCat_, [](void *ud, int i) { static_cast<ShoppingApp *>(ud)->addCat_ = i; },
                          this);
    lv_obj_set_width(catDd_, 96);
    Ui::iconButton(add, LV_SYMBOL_PLUS, [](void *ud) { static_cast<ShoppingApp *>(ud)->quickAdd(); }, this, 40);
    list_ = Ui::column(root, 4);
    lv_obj_set_size(list_, 320, 432 - Ui::kHeaderH - 50);
    lv_obj_set_pos(list_, 0, Ui::kHeaderH + 50);
    refresh();
  }

  void onPause() override { flush(); }
  void onDestroy() override {
    lv_async_call_cancel(asyncRefresh, this);
    flush();
    if (saveTimer_) lv_timer_del(saveTimer_);
    saveTimer_ = nullptr;
  }

private:
  struct Ctx {
    ShoppingApp *app;
    int idx;
  };
  lv_obj_t *root_ = nullptr;
  lv_obj_t *quick_ = nullptr;
  lv_obj_t *catDd_ = nullptr;
  lv_obj_t *list_ = nullptr;
  lv_timer_t *saveTimer_ = nullptr;
  Item *items_ = nullptr;
  int count_ = 0;
  int addCat_ = 0;
  uint8_t collapsed_ = 0; // bit per category
  bool dirty_ = false;
  Ctx itemCtx_[kMax];
  Ctx catCtx_[kCats];
  int menuFor_ = -1;

  // ------------------------------------------------------------ storage
  void load() {
    count_ = 0;
    if (!items_) return;
    JsonDocument doc(Json::psram());
    Storage::loadJson(kPath, doc);
    collapsed_ = (uint8_t)(doc["col"] | 0);
    addCat_ = (doc["last"] | 0) % kCats;
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (count_ >= kMax) break;
      Item &it = items_[count_++];
      strlcpy(it.name, o["n"] | "?", sizeof(it.name));
      it.cat = (uint8_t)((o["c"] | 6) % kCats);
      it.unit = (uint8_t)((o["u"] | 0) % kUnitCount);
      it.qty = (int16_t)(o["q"] | 1);
      it.checked = o["k"] | false;
    }
  }

  void flush() {
    if (!dirty_) return;
    JsonDocument doc(Json::psram());
    doc["col"] = collapsed_;
    doc["last"] = addCat_;
    JsonArray arr = doc["items"].to<JsonArray>();
    for (int i = 0; i < count_; ++i) {
      JsonObject o = arr.add<JsonObject>();
      o["n"] = items_[i].name;
      o["c"] = items_[i].cat;
      o["u"] = items_[i].unit;
      o["q"] = items_[i].qty;
      o["k"] = items_[i].checked;
    }
    if (Storage::saveJson(kPath, doc)) dirty_ = false;
  }

  // changes are written 1.5 s after the last edit (and on pause)
  void touch() {
    dirty_ = true;
    if (saveTimer_) {
      lv_timer_reset(saveTimer_);
      return;
    }
    saveTimer_ = lv_timer_create(
        [](lv_timer_t *t) {
          ShoppingApp *self = static_cast<ShoppingApp *>(t->user_data);
          lv_timer_del(t);
          self->saveTimer_ = nullptr;
          self->flush();
        },
        1500, this);
  }

  // ------------------------------------------------------------ quick add
  static int unitIndex(const char *w) {
    for (int u = 1; u < kUnitCount; ++u)
      if (!strcasecmp(w, kUnits[u])) return u;
    if (!strcasecmp(w, "x") || !strcasecmp(w, "pc")) return 1;
    return -1;
  }

  void quickAdd() {
    char buf[64];
    Kit::firstLine(lv_textarea_get_text(quick_), buf, sizeof(buf));
    if (!buf[0]) return;
    if (!items_ || count_ >= kMax) {
      Toast::warning("The list is full (150 items)");
      return;
    }
    // "<qty> [unit] name" or "name"
    char *p = buf;
    int qty = 1, unit = 0;
    if (isdigit((unsigned char)*p)) {
      qty = atoi(p);
      while (isdigit((unsigned char)*p)) ++p;
      while (*p == ' ') ++p;
      // a unit glued to the number ("2kg") or as the next word
      char word[12];
      int n = 0;
      while (p[n] && p[n] != ' ' && n < 11) {
        word[n] = p[n];
        ++n;
      }
      word[n] = 0;
      int u = unitIndex(word);
      if (u > 0 && (p[n] == ' ' || !p[n])) {
        unit = u;
        p += n;
        while (*p == ' ') ++p;
      }
    }
    if (!*p) {
      Toast::warning("Type the item name");
      return;
    }
    if (qty < 1) qty = 1;
    if (qty > 999) qty = 999;
    Item &it = items_[count_++];
    memset(&it, 0, sizeof(it));
    strlcpy(it.name, p, sizeof(it.name));
    it.name[0] = (char)toupper((unsigned char)it.name[0]);
    it.cat = (uint8_t)addCat_;
    it.unit = (uint8_t)unit;
    it.qty = (int16_t)qty;
    collapsed_ &= (uint8_t)~(1u << addCat_);
    lv_textarea_set_text(quick_, "");
    touch();
    refresh();
  }

  // ------------------------------------------------------------ list
  static void asyncRefresh(void *ud) { static_cast<ShoppingApp *>(ud)->refresh(); }

  void refresh() {
    lv_obj_clean(list_);
    if (!items_) {
      Ui::labelWrap(list_, "Not enough memory to open Shopping.", Theme::error());
      return;
    }
    if (!count_) {
      Ui::emptyState(list_, IconId::Shopping, "Your list is empty. Type an item above and press Enter.");
      return;
    }
    int left = 0;
    for (int c = 0; c < kCats; ++c) {
      int total = 0, done = 0;
      for (int i = 0; i < count_; ++i)
        if (items_[i].cat == c) {
          ++total;
          done += items_[i].checked;
        }
      left += total - done;
      if (!total) continue;
      bool col = collapsed_ & (1u << c);
      char head[48];
      snprintf(head, sizeof(head), "%s  %d/%d", kCatName[c], done, total);
      Ui::RowOpts o;
      o.symbol = col ? LV_SYMBOL_RIGHT : LV_SYMBOL_DOWN;
      catCtx_[c] = Ctx{this, c};
      lv_obj_t *h = Ui::listRow(list_, head, o,
                                [](void *ud) {
                                  Ctx *x = static_cast<Ctx *>(ud);
                                  x->app->collapsed_ ^= (uint8_t)(1u << x->idx);
                                  x->app->touch();
                                  x->app->refresh();
                                },
                                &catCtx_[c]);
      lv_obj_add_style(Ui::rowTitle(h), Theme::accentText(), 0);
      if (col) continue;
      for (int pass = 0; pass < 2; ++pass) // unchecked first, checked sink to the bottom
        for (int i = 0; i < count_; ++i)
          if (items_[i].cat == c && items_[i].checked == (pass == 1)) addItemRow(i);
    }
    char foot[40];
    snprintf(foot, sizeof(foot), "%d item%s left \xE2\x80\xA2 hold an item to edit", left, left == 1 ? "" : "s");
    lv_obj_t *f = Ui::label(list_, foot, Theme::small());
    lv_obj_set_width(f, lv_pct(100));
    lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, 0);
  }

  void addItemRow(int i) {
    Item &it = items_[i];
    itemCtx_[i] = Ctx{this, i};
    lv_obj_t *row = lv_obj_create(list_);
    lv_obj_remove_style_all(row);
    lv_obj_add_style(row, Theme::tile(), 0);
    lv_obj_set_style_radius(row, 12, 0);
    lv_obj_set_size(row, lv_pct(100), 52);
    lv_obj_set_style_pad_hor(row, 10, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        row,
        [](lv_event_t *e) {
          lv_indev_wait_release(lv_indev_get_act());
          Ctx *x = static_cast<Ctx *>(lv_event_get_user_data(e));
          x->app->itemMenu(x->idx);
        },
        LV_EVENT_LONG_PRESSED, &itemCtx_[i]);

    lv_obj_t *cb = lv_checkbox_create(row);
    lv_checkbox_set_text(cb, "");
    lv_obj_set_style_radius(cb, 6, LV_PART_INDICATOR);
    lv_obj_set_style_border_color(cb, Theme::pal().muted, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(cb, Theme::pal().accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(cb, Theme::pal().accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_ext_click_area(cb, 10);
    if (it.checked) lv_obj_add_state(cb, LV_STATE_CHECKED);
    lv_obj_add_event_cb(
        cb,
        [](lv_event_t *e) {
          Ctx *x = static_cast<Ctx *>(lv_event_get_user_data(e));
          x->app->items_[x->idx].checked = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
          x->app->touch();
          lv_async_call(asyncRefresh, x->app); // the row is rebuilt: not inside its own event
        },
        LV_EVENT_VALUE_CHANGED, &itemCtx_[i]);

    lv_obj_t *name = lv_label_create(row);
    lv_label_set_text(name, it.name);
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(name, 1);
    lv_obj_add_style(name, it.checked ? Theme::muted() : Theme::text(), 0);
    if (it.checked) lv_obj_set_style_text_decor(name, LV_TEXT_DECOR_STRIKETHROUGH, 0);
    if (it.checked) {
      char q[24];
      snprintf(q, sizeof(q), "%d %s", it.qty, kUnits[it.unit]);
      Ui::label(row, q, Theme::small());
      return;
    }
    lv_obj_t *st = Ui::stepper(row, 1, 999, 1, it.qty,
                               [](void *ud, int v) {
                                 Ctx *x = static_cast<Ctx *>(ud);
                                 x->app->items_[x->idx].qty = (int16_t)v;
                                 x->app->touch();
                               },
                               &itemCtx_[i]);
    lv_obj_set_style_pad_column(st, 2, 0);
    lv_obj_t *u = Ui::label(row, kUnits[it.unit], Theme::small());
    lv_obj_set_width(u, 34);
  }

  // ------------------------------------------------------------ editing
  void itemMenu(int i) {
    menuFor_ = i;
    static const char *const kItems[] = {"Rename", "Change unit", "Move to category", "Delete"};
    Ui::actionSheet(items_[i].name, kItems, 4, [](void *ud, int k) { static_cast<ShoppingApp *>(ud)->menuPick(k); },
                    this);
  }

  void menuPick(int k) {
    if (menuFor_ < 0 || menuFor_ >= count_) return;
    switch (k) {
    case 0:
      Ui::prompt("Rename", items_[menuFor_].name, "Save",
                 [](void *ud, const char *text) {
                   ShoppingApp *self = static_cast<ShoppingApp *>(ud);
                   char n[40];
                   Kit::firstLine(text, n, sizeof(n));
                   if (!n[0]) return;
                   strlcpy(self->items_[self->menuFor_].name, n, sizeof(n));
                   self->touch();
                   self->refresh();
                 },
                 this);
      break;
    case 1: {
      static const char *const kUnitLabels[kUnitCount] = {"(none)", "pcs", "kg",  "g",     "l",   "ml",
                                                         "pack",   "box", "bottle", "can", "dozen", "bag"};
      Ui::actionSheet("Unit", kUnitLabels, kUnitCount,
                      [](void *ud, int u) {
                        ShoppingApp *self = static_cast<ShoppingApp *>(ud);
                        self->items_[self->menuFor_].unit = (uint8_t)u;
                        self->touch();
                        self->refresh();
                      },
                      this);
      break;
    }
    case 2:
      Ui::actionSheet("Category", kCatName, kCats,
                      [](void *ud, int c) {
                        ShoppingApp *self = static_cast<ShoppingApp *>(ud);
                        self->items_[self->menuFor_].cat = (uint8_t)c;
                        self->touch();
                        self->refresh();
                      },
                      this);
      break;
    case 3:
      memmove(&items_[menuFor_], &items_[menuFor_ + 1], sizeof(Item) * (size_t)(count_ - menuFor_ - 1));
      --count_;
      menuFor_ = -1;
      touch();
      refresh();
      break;
    default:
      break;
    }
  }

  void clearChecked() {
    int n = 0;
    for (int i = 0; i < count_; ++i) n += items_[i].checked;
    if (!n) {
      Toast::info("Nothing checked yet");
      return;
    }
    char msg[64];
    snprintf(msg, sizeof(msg), "Remove %d checked item%s from the list?", n, n == 1 ? "" : "s");
    Ui::confirm("Clear checked", msg, "Clear",
                [](void *ud) {
                  ShoppingApp *self = static_cast<ShoppingApp *>(ud);
                  int w = 0;
                  for (int r = 0; r < self->count_; ++r)
                    if (!self->items_[r].checked) self->items_[w++] = self->items_[r];
                  self->count_ = w;
                  self->touch();
                  self->refresh();
                },
                this, true);
  }
};
} // namespace

AppBase *createShoppingApp() { return new (std::nothrow) ShoppingApp(); }
