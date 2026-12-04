// Toast — queued banners under the status bar (300x44, radius 14, 2.5 s,
// swipe up to dismiss). Variants: info, success, warning, error.
#pragma once
#include "EventBus.h"

namespace Toast {
void begin();
void show(ToastKind kind, const char *text);
void info(const char *text);
void success(const char *text);
void warning(const char *text);
void error(const char *text);
} // namespace Toast
