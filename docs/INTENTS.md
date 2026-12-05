# Inter-app intents

`AppManager::launch(AppId, makeIntent(action, str, i0))`. `str` holds at most 255 bytes.

| Target | Action | `str` | `i0` | Sent by |
|---|---|---|---|---|
| Notes | `create` | initial text (first line = title) | - | Password |
| Notes | `open` | note file name (`n123.txt`) | - | - |
| Notes | `open_path` | absolute path of a note (`/littlefs/notes/n123.txt`) | - | Files |
| Messages | `share` | text to prefill (<= 200 B used) | - | Notes |
| Messages | `thread` | peer MAC, 12 hex digits | - | Contacts, notifications |
| Mail | `compose` | recipient MAC, 12 hex digits (may be empty) | - | Contacts |
| Mail | `compose_file` | path of a text file (subject = first line) | - | Notes |
| Phone | `dial` | phone number | - | Contacts |
| Phone | `call` | peer MAC, 12 hex digits (intercom) | - | Contacts |
| Camera | `mecard` | `MECARD:...;;` string to render as QR | - | Contacts |
| Contacts | `add` | phone number to prefill | - | Phone |
| Bookmarks | `add` | `title\nurl` | - | Browser |
| Browser | `open_url` | URL | - | Bookmarks, News |
| Reminders | `create` | title | time (time_t) | Calendar (event sheet, bell button) |
| Clock | `timer`, `alarms` | - | - | Control Center |
| Books, Photos, Music | `open_path` | absolute file path | - | Files |
| any app | `notification` | - | notification argument | Control Center (tap on a notification) |
| Settings | `page` | `wifi` (opens the Wi-Fi page) | - | News (offline hint) |

Shared files: Browser keeps `/littlefs/browser_history.json`
(`{"items":[{"t","u","ts"}]}`, newest first, at most 50), which Bookmarks imports.

Maps pins: `/littlefs/maps_pins.json` (`{"pins":[{"n","la","lo"}]}`, at most 50), read by Compass.
