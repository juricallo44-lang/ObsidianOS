// Settings - Wi-Fi (scan, connect, saved networks, IP details, ping), Display
// (brightness, auto-lock, theme, clock format), Sound, Security (4-digit PIN),
// Time (zone, NTP, manual), LED, Profile, Storage, Reset and a link to About.
// Intent: action "page" with str "wifi" opens the Wi-Fi page directly.
#pragma once
#include "AppBase.h"

AppBase *createSettingsApp();
