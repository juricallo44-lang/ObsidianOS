// AppManager — app registry, lifecycle, navigation and request routing.
//  - back stack (depth 8), Recents (last 8), at most 3 paused apps alive
//    (least recently used ones are destroyed after onPause saved their state)
//  - 180 ms slide/fade when an app opens
//  - UiEvents carrying a requestId go to the app that issued it; payloads of
//    requests whose app is gone are freed and dropped
#pragma once
#include <lvgl.h>

#include "AppBase.h"

namespace AppManager {
struct Hooks {
  void (*showHome)(bool visible);     // launcher visibility
  void (*setChrome)(bool visible);    // status bar + home bar (full-screen apps hide them)
};
void begin(const AppInfo *table, int count, lv_obj_t *content, const Hooks &hooks);
int count();
const AppInfo *at(int idx);
const AppInfo *info(AppId id);

void launch(AppId id, const Intent &in = Intent());
void back();                  // modal -> keyboard -> app.onBack() -> previous app -> home
void goHome();
bool atHome();
AppBase *current();
AppId currentId();            // AppId::Count when home

int recents(AppId *out, int max);
void closeRecent(AppId id);
void closeAllRecents();
const lv_img_dsc_t *snapshot(AppId id); // last screenshot of a paused app (or nullptr)

void themeChanged();           // after Theme::apply: restyle or recreate every alive app
void setFullscreen(bool on);  // current app asks for the whole 320x480 screen
bool fullscreen();

void trackRequest(uint32_t requestId, AppBase *app);
void dispatch(UiEvent &ev);   // routes and then releases the payload
void claimPayload();          // inside onEvent: the app keeps ev.payload (must free it with heap_caps_free)
void pauseCurrent();          // lock screen covers the app
void resumeCurrent();
} // namespace AppManager
