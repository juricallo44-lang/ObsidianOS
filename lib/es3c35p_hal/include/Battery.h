// Battery — IO8 through a 100K/100K divider (Vbat = 2 x Vpin). There is no
// charge-status or VBUS pin, so the board's state comes from the voltage:
// a gauge (os_logic/battery.h) corrects it for the load (backlight, radio)
// and the charge current, smooths it and keeps the percentage from
// jittering. External power = a USB host is connected, the voltage is above
// any cell voltage, or the voltage rose the way it does on a charger.
#pragma once
#include <stdint.h>

namespace Battery {
void begin();
// Call every 5 s (daemon task). hold = the speaker is driving a load the
// gauge does not model (music, a call): the voltage is still measured but
// the percentage is left alone.
void sample(bool hold = false);
uint16_t millivolts();  // last measured terminal voltage
uint16_t restMillivolts(); // estimated resting (open-circuit) voltage
uint8_t percent();
bool usbPowered();      // on USB or a charger
bool usbHost();         // a USB host is connected (data, not only power)
uint8_t percentFromMv(uint16_t restMv); // resting-voltage LiPo curve
} // namespace Battery
