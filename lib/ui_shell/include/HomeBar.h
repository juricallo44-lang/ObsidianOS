// HomeBar — 320x20 home indicator on lv_layer_top plus the left-edge back
// strip. Tap = Home; swipe left along the bar or swipe right from x < 12 =
// Back; swipe up from the bar or long-press = Recents.
#pragma once
#include <lvgl.h>

namespace HomeBar {
void begin();
void setVisible(bool bar, bool edge);
} // namespace HomeBar

namespace Recents {
void open();
void close();
bool isOpen();
} // namespace Recents
