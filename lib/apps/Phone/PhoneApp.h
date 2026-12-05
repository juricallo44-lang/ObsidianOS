// Phone - T9 keypad with DTMF and live contact matching, call log, contacts,
// speed dial 1-9. Calls to contacts with an ESP-NOW MAC are real push-to-talk
// intercom calls; anything else is a clearly labelled simulated call (the
// board has no cellular modem).
#pragma once
#include "AppBase.h"

AppBase *createPhoneApp();
