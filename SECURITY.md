# Security policy

## Supported versions

Security fixes go into the latest release and the `master` branch.

## Reporting a vulnerability

Please **do not** open a public issue for security problems. Use GitHub's
private reporting instead: go to the repository's **Security** tab, then
**Report a vulnerability**. Include:

- what an attacker can do, and what they need (nearby radio, same Wi-Fi, a
  malicious web page, physical access);
- steps or a proof of concept;
- the firmware version or commit.

You should get a reply within a week. Once a fix is released, you'll be
credited unless you'd rather not be.

## What is in scope

- HTTPS handling: Weather, News and Browser verify certificates against the
  built-in Mozilla CA bundle.
- ESP-NOW and LAN messaging, mail and calls between devices.
- Parsing of web pages, JSON, images, WAV files and files on the SD card.
- The lock-screen PIN.

## Known limits

These are by design, so please don't report them as vulnerabilities:

- ESP-NOW and LAN messages are not end-to-end encrypted. Anyone nearby with
  the right tools can read them. Don't use them for secrets.
- The lock-screen PIN protects against casual access, not against someone
  with physical access and a USB cable. Flash and NVS are not encrypted by
  default.
- Saved Wi-Fi passwords are stored in NVS on the device.
