# PROGRESS

| Phase | Status | Build |
|---|---|---|
| 0 — Environment, pins, decisions | done | — |
| 1 — Board bring-up skeleton | done | `pio run` 0 errors / 0 own warnings |
| 2 — Services and UI shell | done | `pio run` 0 errors / 0 own warnings, RAM 22.8 %, flash 29.7 % (1.95 MB of 6.25 MB) |
| 3 — Logic tests (`pio test -e native`) | done | 25 test cases, 25 passed, 0 warnings (GCC 16.2.0 host) |
| 4 — The 44 apps | done | `pio run` 0 errors / 0 own warnings, flash 35.6 % (2.33 MB of 6.25 MB), all 44 factories required |
| 5 — Hardening and stress test | next | |
| 6 — Final checks | pending | |

## Phase 2 notes
- Services: EventBus, SystemState, Settings/NVS, Storage (LittleFS + SD), Net (Wi-Fi, HTTPS, NTP, cache), Audio (synth, WAV, chiptunes, recorder, intercom), LED layers, Chat (ESP-NOW + UDP, calls, mail transfer), message/mail/contact stores, notifications, file jobs, daemon (alarms, reminders, timer, water, autolock, battery, heap log), first-boot content.
- Shell: theme engine (Obsidian / Ember / Light, live switch), vector icon set, widget kit, global keyboard, toasts, status bar, home bar gestures, Recents, Control Center, lock screen with PIN, launcher in the reference style, alarm / timer / incoming-call overlays, onboarding wizard, splash, UI task with watchdog.
- Phases 0–2 were committed together: the repository had no commits before this point.

## Phase 4 notes
- 44 apps in `lib/apps/<Name>/`, one factory each (`OS_REQUIRE_ALL_FACTORIES 1`), committed in batches 1–13.
- Shared app kit (`lib/apps/kit`): keypads, value cards, pickers, undo bar, BMP writer, map pins, date helpers, `KIT_EVENT`.
- New services along the way: `NetService::cancel`, `NetService::cacheRemove`, `CallLog` store.
