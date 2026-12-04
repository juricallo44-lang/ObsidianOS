// Onboarding — first-boot wizard: welcome, look (theme), nickname, Wi-Fi,
// weather city, optional PIN, done. Sets sys/onboarded when finished.
#pragma once
#include "EventBus.h"

namespace Onboarding {
void start(void (*onDone)());
bool active();
bool onEvent(const UiEvent &ev); // true = consumed (Wi-Fi scan / status while active)
} // namespace Onboarding
