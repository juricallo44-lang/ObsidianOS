// Keyboard — the single global on-screen keyboard (lv_layer_top, 190 px).
// Slides up when a registered textarea gains focus; every scrollable
// ancestor of the field gets extra bottom padding and the field is scrolled
// into view, so it stays visible above the keys. Layers: abc / ABC (shift,
// double-tap = caps lock) / 123 / #+= and a numeric pad for number fields.
#pragma once
#include <lvgl.h>

namespace Keyboard {
enum class Mode : uint8_t { Text, Number, Decimal };
constexpr lv_coord_t kHeight = 190;
void begin();
void attach(lv_obj_t *ta, Mode mode); // show for ta
void hide();
bool visible();
lv_obj_t *target();
} // namespace Keyboard
