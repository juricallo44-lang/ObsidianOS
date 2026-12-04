// StatusBar — 320x28 on lv_layer_top: clock, alarm glyph, unread badge,
// sync spinner, SD glyph, 4-bar Wi-Fi meter, battery. Refreshed every
// 500 ms from the SystemState snapshot (only changed labels are redrawn).
// Dragging down from it opens Control Center.
#pragma once
#include <lvgl.h>

namespace StatusBar {
void begin();
void setVisible(bool on);
void refresh(); // force an update (theme / 12-24 h change)
lv_obj_t *obj();
} // namespace StatusBar
