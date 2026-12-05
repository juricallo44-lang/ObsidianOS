// Widgets — the shared building blocks every app uses so the whole system
// looks and behaves the same: app header, buttons, list rows, cards, inputs
// (wired to the global keyboard), segmented tabs, steppers, dialogs, sheets.
// UI task only.
#pragma once
#include <lvgl.h>
#include <stdint.h>

#include "VectorIcons.h"

namespace Ui {
constexpr lv_coord_t kW = 320;
constexpr lv_coord_t kContentH = 432;
constexpr lv_coord_t kHeaderH = 48;
constexpr lv_coord_t kPad = 12;

using Cb = void (*)(void *ud);
using IndexCb = void (*)(void *ud, int idx);
using TextCb = void (*)(void *ud, const char *text);

struct Header {
  lv_obj_t *bar;
  lv_obj_t *back;
  lv_obj_t *title;
  lv_obj_t *action;    // right button or nullptr
};

// containers
lv_obj_t *plain(lv_obj_t *parent);                       // transparent, no padding, not scrollable
lv_obj_t *column(lv_obj_t *parent, lv_coord_t gap = 8);  // flex column, scrollable, padded
lv_obj_t *row(lv_obj_t *parent, lv_coord_t gap = 8);     // flex row, content height
lv_obj_t *body(lv_obj_t *root, bool withHeader = true);  // scrollable column under the header
lv_obj_t *card(lv_obj_t *parent);
lv_obj_t *divider(lv_obj_t *parent);

// header with "<" back (AppManager::back), centred title, optional right action (symbol text)
Header header(lv_obj_t *root, const char *title, const char *actionSymbol = nullptr, Cb onAction = nullptr,
              void *ud = nullptr);

// text
lv_obj_t *label(lv_obj_t *parent, const char *text, lv_style_t *style = nullptr);
lv_obj_t *labelWrap(lv_obj_t *parent, const char *text, lv_style_t *style = nullptr); // full width, wraps
lv_obj_t *sectionTitle(lv_obj_t *parent, const char *text);

// buttons
lv_obj_t *button(lv_obj_t *parent, const char *text, bool accent, Cb cb, void *ud);
lv_obj_t *iconButton(lv_obj_t *parent, const char *symbol, Cb cb, void *ud, lv_coord_t size = 40);
lv_obj_t *vecButton(lv_obj_t *parent, IconId icon, Cb cb, void *ud, lv_coord_t size = 44, bool accent = false);
void setButtonText(lv_obj_t *btn, const char *text);
void styleAsAccent(lv_obj_t *btn, bool accent);

// list rows: icon (vector or symbol), title, optional subtitle and right text
struct RowOpts {
  IconId icon = IconId::Count;      // Count = none
  const char *symbol = nullptr;     // LV_SYMBOL_* when no vector icon
  const char *subtitle = nullptr;
  const char *right = nullptr;
  bool chevron = false;
  bool accentIcon = false;
};
lv_obj_t *listRow(lv_obj_t *parent, const char *title, const RowOpts &o, Cb cb, void *ud);
lv_obj_t *rowTitle(lv_obj_t *row);     // label handles for live updates
lv_obj_t *rowSubtitle(lv_obj_t *row);
lv_obj_t *rowRight(lv_obj_t *row);

// controls
lv_obj_t *toggleRow(lv_obj_t *parent, const char *title, bool on, IndexCb cb, void *ud); // cb idx = 0/1
lv_obj_t *rowSwitch(lv_obj_t *row);
lv_obj_t *sliderRow(lv_obj_t *parent, const char *title, int min, int max, int value, IndexCb cb, void *ud);
lv_obj_t *rowSlider(lv_obj_t *row);
lv_obj_t *tabs(lv_obj_t *parent, const char *const *names, int count, int selected, IndexCb cb, void *ud);
void tabsSelect(lv_obj_t *tabs, int idx);
lv_obj_t *stepper(lv_obj_t *parent, int min, int max, int step, int value, IndexCb cb, void *ud);
int stepperValue(lv_obj_t *stepper);
void stepperSet(lv_obj_t *stepper, int value);
lv_obj_t *dropdown(lv_obj_t *parent, const char *options, int selected, IndexCb cb, void *ud);

// text input wired to the global keyboard
enum class InputKind : uint8_t { Text, Number, Decimal, Password, Multiline };
lv_obj_t *input(lv_obj_t *parent, const char *hint, InputKind kind = InputKind::Text, size_t maxLen = 0);
void setHint(lv_obj_t *ta, const char *hint); // muted text shown while the field is empty
void onInputDone(lv_obj_t *ta, Cb cb, void *ud);          // Enter on the keyboard (single-line)
void onInputChanged(lv_obj_t *ta, Cb cb, void *ud);

// misc
lv_obj_t *avatar(lv_obj_t *parent, const char *name, uint8_t color, lv_coord_t size);
lv_obj_t *emptyState(lv_obj_t *parent, IconId icon, const char *text);
lv_obj_t *badge(lv_obj_t *parent, int count);
void setBadge(lv_obj_t *badge, int count);
lv_obj_t *progressBar(lv_obj_t *parent, lv_coord_t w, lv_coord_t h);
void initials(const char *name, char out[3]);

// modal UI on lv_layer_top (blocks touches underneath, closes on outside tap where noted)
void confirm(const char *title, const char *text, const char *okText, Cb onOk, void *ud, bool destructive = false);
void prompt(const char *title, const char *initial, const char *okText, TextCb onOk, void *ud,
            InputKind kind = InputKind::Text);
void actionSheet(const char *title, const char *const *items, int count, IndexCb cb, void *ud);
void info(const char *title, const char *text);           // OK-only message box
// Two answers, no outside tap. cb idx: 1 yes, 0 no, -1 closed unanswered (home, lock, app teardown)
void choice(const char *title, const char *text, const char *yesText, const char *noText, IndexCb cb, void *ud);
void closeModal();                                         // close the top modal (if any)
void closeAllModals();                                     // close every modal (home, lock, app teardown)
bool modalOpen();
lv_obj_t *sheet(const char *title, lv_coord_t height);     // generic bottom sheet; returns content column
} // namespace Ui
