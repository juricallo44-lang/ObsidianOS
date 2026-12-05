// Books - library of .txt files from /littlefs/books and /sd/books, and a
// paginated reader: pages computed on the fsjob task from the measured font
// metrics (cached per file + font size), page text streamed from the file,
// tap thirds / swipe to turn, S/M/L font, progress, auto-bookmark in NVS.
#pragma once
#include "AppBase.h"

AppBase *createBooksApp();
