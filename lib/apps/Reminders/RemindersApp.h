// Reminders - title, date/time, repeat (none/daily/weekly/monthly), enable
// switch; upcoming and past lists. Fired by the Daemon via ReminderStore.
// Intent "create": str = title, i0 = suggested time (time_t).
#pragma once
#include "AppBase.h"

AppBase *createRemindersApp();
