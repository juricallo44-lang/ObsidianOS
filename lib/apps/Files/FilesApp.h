// Files - LittleFS / SD browser: breadcrumb navigation, sort, type icons,
// long-press actions (open, rename, delete, copy/move to the other root,
// info), new folder, usage bars; copy/move/delete-tree run on the fsjob task
// with a cancellable progress dialog. Opening dispatches to Books / Notes /
// Photos / Music.
#pragma once
#include "AppBase.h"

AppBase *createFilesApp();
