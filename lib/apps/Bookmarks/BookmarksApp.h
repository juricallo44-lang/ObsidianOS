// Bookmarks - folders, add/edit/delete, import from Browser history, tap to
// open in Browser. /littlefs/bookmarks.json (seeded on first boot).
// Intent "add": str = "title\nurl".
#pragma once
#include "AppBase.h"

AppBase *createBookmarksApp();
