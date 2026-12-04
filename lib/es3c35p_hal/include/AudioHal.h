// AudioHal — I2S (ESP_I2S I2SClass) + SC8002B amplifier enable. Owned by the
// AudioService task; never touch from the UI task.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace AudioHal {
void ampMuteEarly();            // first line of setup(): IO1 HIGH = amp off
bool begin(uint32_t rate);      // stereo 16-bit Philips, MCLK 256 x fs
bool setRate(uint32_t rate);
uint32_t rate();
size_t writeFrames(const int16_t *stereo, size_t frames, uint32_t timeoutMs);
size_t readFrames(int16_t *stereo, size_t frames);
void ampEnable(bool on);
bool ampOn();
} // namespace AudioHal
