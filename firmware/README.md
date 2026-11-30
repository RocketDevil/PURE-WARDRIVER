# Firmware

![visitors](https://visitor-badge.laobi.icu/badge?page_id=RocketDevil.PURE-WARDRIVER.firmware)

Ready-to-flash images (e.g. with the
[WEB FLASHER](https://thelastoutpostworkshop.github.io/ESPConnect/)):

- `Pure-Wardrive-V8.bin` — Marauder V8, first install (offset `0x0`,
  erases everything incl. settings)
- `Pure-Wardrive-V8-app.bin` — Marauder V8, update (offset `0x10000`,
  **keeps settings + credentials**)
- `Pure-Wardrive-M5Shark-V8.bin` — M5 Shark V8 (touch on GPIO 9), first install (`0x0`)
- `Pure-Wardrive-M5Shark-V8-app.bin` — M5 Shark V8, update (`0x10000`)
- `Pure-Wardrive-CP-ADV.bin` — M5 Cardputer ADV, first install (`0x0`)
- `Pure-Wardrive-CP-ADV-app.bin` — Cardputer ADV, update (`0x10000`)
- `Pure-Wardrive-CP-ADV-launcher-app.bin` — Cardputer ADV for launcher
  environments (bmorcelli Launcher and compatible). Not flashed at an offset:
  copy it to the SD card root and install it from the launcher menu. Its
  embedded partition table tells the launcher to create the `spiffs` partition
  that holds `/settings.json`.
- `Pure-Wardrive-CYD-C5.bin` — CYD-C5-NM, first install (`0x0`, 16 MB flash)
- `Pure-Wardrive-CYD-C5-app.bin` — CYD-C5-NM, update (`0x10000`)
- `Pure-Wardrive-CYD-2432S028.bin` — classic CYD 2432S028 (ESP32, 4 MB),
  first install (`0x0`)
- `Pure-Wardrive-CYD-2432S028-app.bin` — classic CYD 2432S028, update
  (`0x10000`)
- `Pure-Wardrive-Freenove-4.0.bin` — Freenove ESP32-S3 Display 4.0"
  (FNK0104S, ST7796 + FT6336 touch), first install (`0x0`, ESP32-S3; replaces
  the factory LVGL demo on first boot)
- `Pure-Wardrive-Freenove-4.0-app.bin` — Freenove S3 4.0", update
  (`0x10000`)
- `Wardrive-test-package.zip` — M5 Cardputer Zero (Linux, AArch64). **Not
  flashed**: unzip it on the device and run `sudo bash install.sh`, or copy
  the three files into `/usr/share/APPLaunch/` by hand. The Zero runs it as
  an app inside the stock launcher; see the
  [Cardputer Zero section](../README.md#m5-cardputer-zero-linux-app).

Rule: first install → full `.bin` @`0x0`, every later update → `-app.bin`
@`0x10000`.
