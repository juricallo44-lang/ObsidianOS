// Mail - LAN Mail between PocketlumeOS devices (UDP 4211 chunks or ESP-NOW):
// Inbox / Sent / Drafts / Trash with unread counts, search, reader with
// reply / forward / retry, composer with contact picker and draft autosave.
#pragma once
#include "AppBase.h"

AppBase *createMailApp();
