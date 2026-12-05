// News - Hacker News Firebase API: six category tabs, 20 stories per page
// fetched in parallel batches of 5, pull-to-refresh, offline cache of the
// first page per tab, and a reader with the story text and top comments.
#pragma once
#include "AppBase.h"

AppBase *createNewsApp();
