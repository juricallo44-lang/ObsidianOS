// Journal - one entry per day with a mood (five drawn faces) and text, a list
// by date with mood colours, a 30-day mood trend chart and search.
// /littlefs/journal/YYYY-MM-DD.json
#pragma once
#include "AppBase.h"

AppBase *createJournalApp();
