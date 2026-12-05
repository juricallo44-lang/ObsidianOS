# Inter-app intents

`AppManager::launch(AppId, makeIntent(action, str, i0))`. `str` holds at most 255 bytes.

| Target | Action | `str` | `i0` | Sent by |
|---|---|---|---|---|
| Notes | `create` | initial text (first line = title) | - | Password, Camera (QR text, contact without a number) |
| Notes | `open` | note file name (`n123.txt`) | - | - |
| Notes | `open_path` | absolute path of a note (`/littlefs/notes/n123.txt`) | - | Files |
| Messages | `share` | text to prefill (<= 200 B used) | - | Notes |
| Messages | `thread` | peer MAC, 12 hex digits | - | Contacts, notifications |
| Mail | `compose` | recipient MAC, 12 hex digits (may be empty) | - | Contacts |
| Mail | `compose_file` | path of a text file (subject = first line) | - | Notes |
| Phone | `dial` | phone number | - | Contacts |
| Phone | `call` | peer MAC, 12 hex digits (intercom) | - | Contacts |
| Phone | `sip_call` | SIP address (`alice`, `alice@sip.linphone.org`, `sip:...`) to call; empty = show the active internet call | - | Contacts, Shell (incoming-call overlay) |
| Camera | `mecard` | `MECARD:...;;` string to render as QR | - | Contacts |
| Contacts | `add` | phone number to prefill, or a SIP address (contains `@` or starts with `sip:`) | - | Phone, Camera (contact QR code) |
| Bookmarks | `add` | `title\nurl` | - | Browser |
| Browser | `open_url` | URL | - | Bookmarks, News, Camera (link QR code) |
| Reminders | `create` | title | time (time_t) | Calendar (event sheet, bell button) |
| Clock | `timer`, `alarms` | - | - | Control Center |
| Books, Photos | `open_path` | absolute file path | - | Files, Camera (Photos: the last photo taken) |
| Music | `open_path` | absolute path of an .mp3 or .wav file (plays it and opens Now Playing) | - | Files |
| any app | `notification` | - | notification argument | Control Center (tap on a notification) |
| Settings | `page` | `wifi` (opens the Wi-Fi page) or `camera` (paired camera nodes) | - | News (offline hint), Camera (after joining a Wi-Fi QR code) |

Shared files: Browser keeps `/littlefs/browser_history.json`
(`{"items":[{"t","u","ts"}]}`, newest first, at most 50), which Bookmarks imports.

Maps pins: `/littlefs/maps_pins.json` (`{"pins":[{"n","la","lo"}]}`, at most 50), read by Compass.

Camera QR scanning (Viewfinder tab, QR on) asks before it acts: a link opens
in Browser, a Wi-Fi code joins the network through `NetService::connect` and
then opens Settings `page` `wifi`, a contact (MECARD or vCard) goes to
Contacts `add` with its number, and plain text goes to Notes `create`.
