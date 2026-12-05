// Habits - up to 8 habits, a 7-day tap matrix, current and best streaks.
// History bitsets (bit 0 = today) in /littlefs/habits.json.
#pragma once
#include "AppBase.h"

AppBase *createHabitsApp();
