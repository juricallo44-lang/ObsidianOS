PocketlumeOS internal storage (LittleFS)

This image is written with `pio run -t uploadfs`. Uploading it replaces the
whole internal file system, including notes, messages, mail and photos saved
on the device.

The firmware creates its folders and the bundled content (three short books,
generated pictures, a demo WAV, sample notes) on first boot when they are
missing, so this image only needs this file.

Folders the apps use:
  /littlefs/notes      Notes (one .txt per note)
  /littlefs/books      Books (.txt)
  /littlefs/photos     Photos (BMP, PNG, JPG)
  /littlefs/music      Music (PCM WAV) and Recorder files
  /littlefs/cache      offline copies (Weather, News, Browser); safe to clear
  /littlefs/*.json     app data (calendar, contacts, tasks, maps_pins, ...)

A FAT32 microSD card adds /sd/music, /sd/photos and /sd/books.
