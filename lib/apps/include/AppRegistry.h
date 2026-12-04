// AppRegistry — the table of all 44 apps in launcher order (§6): id, tile
// name, vector icon, long-press description and factory.
#pragma once
#include "AppBase.h"

namespace AppRegistry {
const AppInfo *table();
int count();
} // namespace AppRegistry
