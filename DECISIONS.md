# DECISIONS

One line per autonomous decision: decision — reason.

## Phase 0 — environment
- Platform pinned to pioarduino `55.03.39` (arduino-esp32 3.3.9, ESP-IDF 5.5.4) — already installed locally and is the current pioarduino stable; pinning makes builds reproducible.
- Pin map cross-checked against the LCDWIKI "3.5inch IPS ESP32-S3 Specification V1.0" PDF (CR2025-MI6872): identical to §1.2 (LCD 10/12/11/13/14/9, BL 41, touch 38/39/48/47 @0x55, LED 40, SD 5/4/6/7/2/3, BAT 8, AMP 1, I2S 17/18/15/21/16).
- No `vendor/lcdwiki/` folder present — panel init uses source #2 (Espressif `esp_lcd_st77922` `vendor_specific_init_default`, sparse-cloned from esp-iot-solution master).
- The Espressif default table targets a 532x300 panel (CASET 0..0x213, RASET 0..0x12B); its CASET/RASET are replaced by 0..319 / 0..479 — this board is 320x480 and the window must match the framebuffer.
- Two panel init variants are compiled in (`LCD_INIT_VARIANT` 0 = Espressif vendor table, 1 = minimal OTP-default sequence); the active one can be overridden from About & Help or by pressing BOOT 3x during the splash, stored in NVS `sys/lcdvar` — the vendor table is tuned for a different glass, so a no-flash fallback is needed.
- Display knobs `LCD_INVERT`, `LCD_BGR` and byte swap are compile-time defaults that About & Help can toggle live and persist (NVS `sys/inv`, `sys/bgr`, `sys/swap`) — lets the user fix colours without rebuilding; the macros stay the source of the defaults.
- Touch protocol: register-map table with FocalTech (prompt default) and Sitronix ST16xx (address 0x55 is the Sitronix ST1633/ST1615 family's address and the panel driver is Sitronix) candidates; a map is rejected after 20 consecutive invalid reads, where "INT asserted but zero valid points" also counts as invalid — otherwise a wrong map that always reports 0 touches would never be rejected.
- The validated touch map index is persisted in NVS `sys/tmap` so later boots start on the working map.
- HTTPS uses ESP-IDF `esp_http_client` with `esp_crt_bundle_attach` (sdkconfig has `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_FULL=1`) — verified TLS with the built-in Mozilla CA bundle, native redirect handling and timeouts.
- ESP-NOW send callback signature is derived from `esp_now_send_cb_t` via a template trait — works on IDF 5.x before and after the `wifi_tx_info_t` change without version-specific code paths.
- ES8311 coefficients: all supported rates run MCLK = 256 x fs, for which the esp-bsp coefficient table row is identical (pre_div 1, mult x1, adc/dac div 1, lrck 0x00FF, bclk div 4, osr 0x10) — so rate changes only reconfigure I2S.
- No host C/C++ compiler was installed on this machine; at the user's request WinLibs GCC 16.2.0 (POSIX threads, UCRT) was installed with winget (`BrechtSanders.WinLibs.POSIX.UCRT`), which puts `mingw64\bin` on the user PATH — see Phase 3.

## Phase 2 — services and shell
- `__int128` is unavailable on Xtensa: `percentOfCents` splits cents into a multiple of 10000 plus remainder so every product fits in int64 — same rounding, no overflow for realistic amounts.
- `-Wall -Wextra` added to every own library's `library.json` — `build_src_flags` only covers `src/`, and the 0-warning rule applies to all own code.
- Wi-Fi "off" disconnects from the AP and stops auto-join but keeps the radio in STA mode — ESP-NOW (Messages, Phone intercom, Mail between devices) must keep working without an access point.
- ESP-NOW peers are added with channel 0 (follow the home channel); while unassociated the radio sits on channel 1 so unassociated devices meet.
- Mail between devices is stop-and-wait chunked transfer (200 B over ESP-NOW, 1000 B over UDP 4211), each chunk acked and retried 3x, 64-chunk cap — simple, bounded memory, survives packet loss.
- Intercom is half-duplex push-to-talk — the speaker and mic sit centimetres apart with no echo canceller; full duplex would howl.
- Chiptune tracks are generated at runtime from original chord progressions and a seeded motif generator — 4 original songs in a few hundred bytes, no third-party music.
- Bundled books are fresh retellings of Aesop (public domain) plus an original story; pictures are procedurally generated BMPs; the WAV is a generated arpeggio — no third-party assets.
- Launcher visual design follows the user's reference photo instead of §5.1's tile geometry: charcoal background, a 50 px header (big clock, status subtitle, round lock button), a 3x4 grid of 56 px rounded-square tiles with the label under the tile (73 px rows), 12 px page dots and a 78 px dock — 50+292+12+78 = 432 px; per the user's request, no wordmark or logo.
- Accent tiles follow the reference's orange/slate rhythm (slots 0, 3, 5, 8, 11 of every page) — slot 0 keeps §5.2's featured apps (Phone, Maps, Convert, Metro Run) accented.
- Theme 1 is named "Ember" (orange-on-charcoal, the reference look) instead of the name in the prompt, which carried third-party branding the user asked to remove.
- Settings (NVS) are loaded before the panel and touch init, ahead of §3's step 8 — the stored panel variant, inversion, byte swap and touch map must be known when the hardware is configured; NVS needs no file system.
- The UI task owns the splash, the backlight fade-in and the boot chime — they need LVGL, so they run on the UI task after it starts rather than in `setup()`.
- The task watchdog is (re)configured from the UI task with an 8 s timeout and no idle-task watch — a TLS handshake on Core 0 may legitimately hog the CPU for seconds; the UI task itself is watched.
- An incoming intercom call shows on `lv_layer_sys()` above the lock screen; accepting while locked opens the call view with home/back gestures disabled and relocks when the call ends — answering must not require unlocking, but it must not unlock the phone either.
- Control Center does not open while locked — its notification list and quick actions would otherwise bypass the PIN.
- Long-press on a launcher tile shows the §5.5 info toast (name + description).
- Onboarding stores only the weather city name and clears any saved coordinates; the Weather app geocodes the name on its first open — the wizard may run offline.
- The app table (`AppRegistry`) is checked at compile time: 44 entries, AppId order, and (from the end of Phase 4) a factory for every app via `OS_REQUIRE_ALL_FACTORIES`.

## Phase 3 — logic tests
- Host compiler: WinLibs GCC 16.2.0 via winget — a self-contained MinGW-w64 toolchain that PlatformIO's `native` platform finds as `gcc`/`g++` on PATH; no MSYS2 or Visual Studio needed.
- `[env:native]` adds `-DUNITY_INCLUDE_DOUBLE -DUNITY_DOUBLE_PRECISION=1e-12` and `-Wall -Wextra` — Unity's double assertions are compiled out by default, and the tests obey the same warning rule as the firmware.
- The expression engine closes missing right parentheses at the end of input (`sqrt(16` = 4), as phone calculators do; the tests pin this behaviour, while unbalanced `)` , empty `()`, dangling operators and empty input remain syntax errors.
- The test file provides `setup()`/`loop()` under `ARDUINO`, so the same suite can also run on the board.

## Phase 4 — the 44 apps
- Modals are a stack (`Ui::sheet/confirm/prompt/actionSheet`), deleted with `lv_obj_del_async` — a callback may open the next modal (prompt -> confirm chains) while the previous one is still unwinding its event.
- Lists that can grow without bound (notes, mail, call log, files, history) page in fixed chunks with "Show more" instead of virtual scrolling — bounded object count, no LVGL recycling machinery to get wrong.
- Rebuilding a view from inside a widget callback always goes through `lv_async_call` (cancelled in `onDestroy`) — never delete the object whose event is running.
- Inter-app intents are a documented contract (`docs/INTENTS.md`); receivers ignore unknown actions.
- Calendar events with a reminder create a Reminders entry and keep its id (`remId`), so editing or deleting the event updates the reminder too.
- Weather falls back to Tirana (matching the default time zone) until the user picks a city; picking "Weather" on a place in Maps sets city + coordinates and drops the old forecast cache (`NetService::cacheRemove`); the Weather app re-reads its location on resume.
- `NetService::cancel()` was added — a superseded News/Browser request is aborted on the net task instead of being parsed and thrown away.
- Browser links are resolved by letter hit-testing on the recoloured text labels (`lv_label_get_letter_on`) rather than one object per link — long pages stay at a handful of objects.
- Book pagination uses a conservative character grid (cols x 0.88, rows - 1): proportional text can never overflow a page, at the cost of a little unused space; page tables are computed by an FsJob and cached per book.
- The Music player state is file-static with a permanent `lv_timer`, so a playlist keeps advancing after the app is paused; the status bar shows a media glyph while it plays.
- Photo thumbnails are downsampled once into PSRAM buffers (nearest neighbour) instead of letting LVGL zoom full images on every redraw.
- The call log is a new store (`CallLog`, 100 entries, JSON) shared by Phone and the shell's missed-call notification.
- The Camera app's Viewfinder tab states that the board has no camera; QR codes are generated with `lv_qrcode` and can be saved as BMP.
- Maps draws an original, deliberately coarse coastline sketch (hand-placed points, not third-party map data) under the graticule and the os_logic city table; label placement is computed once per view change so every partial-refresh chunk draws the same labels; lines are clipped in double precision before conversion to `lv_coord_t` (zoom 7 spans 40,960 px).
- Map pins live in `/littlefs/maps_pins.json` behind `Kit::loadMapPins/saveMapPins`, shared by Maps and Compass.
- Compass Target mode measures from the saved weather location — the board has no GPS. The optional magnetometer is configured on detection; mounting is set with `COMPASS_MAG_ROTATION_DEG` / `COMPASS_MAG_MIRROR`, and the Live tab shows raw X/Y/Z to find them.
- Metro Run keeps the HomeBar hidden while running (swipes near the bottom belong to the game) and shows it on the pause / game-over cards, which also have an Exit button.
- Apps never call `AppManager::setFullscreen(false)` from `onDestroy`: an app closed from Recents is destroyed while another app is current, and the shell restores the chrome itself.
- Settings: slider values (brightness, volumes, LED) apply instantly and are written to NVS 700 ms after the last change — dragging would otherwise write NVS dozens of times a second.
- Settings' reset actions ask twice (confirm, then type `RESET`) and restart 1.2 s later from an `lv_timer`, so the toast is visible and no blocking delay is needed.
- About reads task stack high-water marks with `xTaskGetHandle` on the task names from `main.cpp` (stack units are bytes on ESP-IDF); with `LV_MEM_CUSTOM` LVGL allocates from PSRAM, so About reports PSRAM rather than an LVGL pool.
- Panel and touch knobs set in About apply immediately where the hardware allows (invert, BGR, byte swap, touch transform) and are saved to NVS; the init variant and touch register map are saved and used after a restart.

## Phase 5 — integration hardening
- Theme switching: shared styles update through `lv_obj_report_style_change`; colours an app baked in at build time are refreshed by the new `AppBase::onThemeChanged()` hook — an app returns true if it rebuilt itself (Settings), otherwise the shell recreates the visible app outside the triggering event (onPause/onDestroy save its data first) and marks paused apps stale so they are rebuilt on their next open.
- Status bar additions: the spinner also shows while Wi-Fi is connecting, and a running countdown timer shows its remaining time (muted while paused). ESP-NOW peer presence stays in Messages/Phone rather than the 28 px bar.
- `-DSTRESS_TEST` (`pio run -e stress`) skips onboarding and the lock screen and runs `StressTest`: per app one warm-up open/close (lazy shared allocations: icon cache, seeded files, statics), then 20 open/close cycles, ~0.9 s settle, and internal + PSRAM free compared against the value before the 20 cycles (tolerance 2 KB). Results: serial log, `/littlefs/stress_report.txt`, on-screen summary. It needs the board — it could only be compiled here.
- §4.6 conformance: Files opens notes with `open_path` (absolute path; Notes still accepts `open` with a file name) and Calendar's event sheet has a bell button that hands the event to Reminders with `create` — in addition to the automatic linked reminder.
- Input hints are a muted label inside the text field (shown while it is empty) rather than LVGL's textarea hint API, and the forbidden-words grep of Phase 6 runs clean over `src lib include`.
- Clock now cancels its pending world-clock rebuild in `onDestroy` (found by auditing every `lv_async_call` against its cancel).

## Internet calls (SIP)
- SIP runs in its own `SipService` task on Core 0 (8 KB stack, priority 4) so signalling never waits on the UI or audio task; the UI talks to it with non-blocking calls and four `UiEvent`s (`SipRegState`, `SipCallState`, `SipIncoming`, `SipCallEnded`). Parsing, digest auth, SDP, RTP/RTCP, STUN, the jitter buffer, packet-loss concealment and the 8 <-> 16 kHz resamplers are pure code in `lib/os_logic` with native tests.
- Transport: UDP by default with automatic fallback to TCP when UDP gets no answer; TLS on 5061 verified against the ESP-IDF CA bundle. NAT: `rport`, the public address from `received`/`rport` is used on re-registration, STUN (`stun.linphone.org:3478`) for the RTP address, and a CRLF keep-alive every 25 s.
- Audio is G.711 only (PCMU, PCMA) with RFC 4733 DTMF. A peer that requires SRTP or ZRTP, or offers no G.711, gets a clean refusal and the call ends with "Media refused: set Media encryption to None in Linphone" — there is no SRTP here.
- Echo cancellation: esp-sr's AEC (`AEC_MODE_VOIP_LOW_COST`, 16 kHz) builds with this framework and is used; the reference signal is the exact frame sent to the speaker. If it cannot be created (memory), calls run without it and the log says so.
- Calls run at 16 kHz full duplex in a new AudioService mode; the network side is 8 kHz (G.711), resampled by 2x half-band filters. The jitter buffer adapts between 40 and 200 ms. Buffers live in PSRAM.
- The password is stored in NVS (namespace `sip`) and read only by the SIP task. It is never logged, put in an event or returned to the UI; the account sheet's password field is masked and always starts empty ("Saved - leave empty to keep it").
- Every SIP call is logged by the Shell on `SipCallEnded` (the Phone app may be closed). Calls hold `Power::keepAwake` and auto-lock skips while a call is up. Intercom (ESP-NOW) and SIP calls are mutually exclusive: each side refuses or declines with "busy" while the other is in a call.
- Phone keeps one app with five tabs (Internet is the fifth, tab labels at 12 px) instead of a separate app, and the SIP account sheet lives in Phone rather than Settings, next to the place it is used.

## Music player, equalizer and touch calibration
- MP3 decoding uses libhelix (`chmorgan/esp-libhelix-mp3`), which ships with the Arduino ESP32-S3 libraries, so no new dependency was added. Its 8 KB input window and PCM frame buffer prefer internal RAM; the decoder state is allocated by libhelix.
- The music equalizer is seven RBJ peaking biquads (60 Hz to 12 kHz, Q 1, +/-12 dB) plus optional bass-boost and loudness shelves, in floating point on the audio task. A pre-gain from the chain's peak response keeps boosted bands from clipping. It applies to music (MP3 and WAV) only, never to calls, tones or the recorder.
- The library is scanned once per boot (or on request) on a priority-1 task on core 0 into a second table that the UI task swaps in; the UI never reads a table that is still being written. Up to 600 tracks, sub-folders up to 4 levels deep. Favourites, recently played and playlists are stored by path (`/littlefs/music_lists.json`) so they survive rescans and a missing SD card; they are written 1.5 s after the last change.
- Track ids are table indices sorted by title. After a rescan the play queue is remapped by path; a playing track that has vanished stops playback.
- Cover art: the embedded ID3 picture is decoded with the Browser's background picture decoder (JPEG with TJpgDec scaling, PNG with lodepng) to 132 x 132.
- Bluetooth audio from the reference screens is not possible: the ESP32-S3 has Bluetooth LE only, no Classic Bluetooth (A2DP). The reference's purple accents were replaced by the ObsidianOS theme colours.
- Touch calibration is an affine least-squares fit over five targets, applied in `TouchDriver` after the orientation transform. A new fit is applied live and reverts after 20 s unless saved, and a stored fit that fails the plausibility check is ignored at boot, so a bad calibration cannot leave the screen unusable. Changing the orientation toggles resets it.

## Browser as a phone browser
- Tested against a real site (pizzabulevard.al): every photo on it was a progressive JPEG, which TJpgDec rejects. Progressive JPEGs now go through `oslogic::pjpegDecode`, which decodes straight to 1/1..1/8 size and keeps only the coefficients that size needs plus a 64-bit nonzero mask per 8x8 block (refinement scans need to know which coefficients are already nonzero). A 1200x1600 photo shown at 300 px wide needs 0.9 MB instead of about 9 MB. Working memory is capped at 3 MB; above that a smaller size is decoded.
- No JavaScript: pages are read from their HTML. Content that a site builds with scripts (on the test site, the dish menu) does not appear.
- The user agent says `Mobile` to get phone layouts but does not claim to be Chrome, because pages served to full browsers tend to be script-only. `Accept` leaves out WebP and AVIF, so image CDNs send JPEG or PNG.
- Only GET forms are sent (search boxes). POST forms are never sent: logins and payments must not go through a reader that can't show the page as the site intends, and the device has nowhere safe to keep cookies.
- Text the fonts can't draw: decoration (arrows, shapes, dingbats, icon-font and emoji code points) is dropped; letters of other scripts still show as '?', so it is clear that text is missing.
- Side-by-side boxes (`</span><span>` with nothing between) get a space, since a page shows them apart; words split by inline tags (`<b>bold</b>ly`) still join.
- The picture viewer fetches the picture again for up to 640x960 rather than keeping large copies of every picture, which would not fit next to the page.
