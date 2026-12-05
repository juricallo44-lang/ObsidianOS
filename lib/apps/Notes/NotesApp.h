// Notes — list sorted by modified date with pinning and search over title and
// body, full-height editor with autosave, word/char count, share, SD copy.
// Files: /littlefs/notes/<id>.txt (first line = title) + index.json cache.
// Intents: "create" (str = initial text), "open" (str = file name).
#pragma once
#include "AppBase.h"

AppBase *createNotesApp();
