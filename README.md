# PURE WARDRIVER

<p align="center"><img alt="PURE WARDRIVER logo" src="pictures/pure-wardriver-logo.png" width="300"></p>
<p align="center"><b>Pure wardriving firmware for ESP32 boards - no pentest tools, just wardriving.</b></p>

> **Scope:** security research and education, on networks you own or
> have explicit permission to test. Only wardriving, GPS and upload modes
> are enabled: every pentest or attack mode from upstream ESP32 Marauder
> is rejected at a single choke point (`StartScan`) that the menu and the
> CLI share, so none of them can run. Leftover upstream code and an
> unreachable Bluetooth attack submenu remain in the tree. See `SECURITY.md`.

<details>
<summary><b>What it is</b></summary>

PURE WARDRIVER turns a compatible ESP32 board into a dedicated wardriving
device. Main target is the Marauder V8, more boards are added over time.

- **SCAN** - WiFi + BLE wardriving with GPS logging (Wigle-compatible CSV)
- **SYNC** - upload log files to [WDGWars](https://wdgwars.pl),
  [WiGLE](https://wigle.net) or Wardrift (one file, one target or all three)
- **MENU** - file browser, Saved WiFi, geofences, GPS tools, settings
- Boot portal at **http://wardrive.ui**: upload keys, sweep/LoRa options and
  up to five WiFi networks for the upload - the node joins the saved one
  that is visible (best signal first)
- Boot self-test, blue touch UI, two-tap SCAN/STOP guards against pocket presses
- Expert home screen while scanning: time, distance, coordinates, channel, AP
  rate, GPS accuracy (GPS row green on fix, red without)
- Optional last-known-position logging (`LogNoFix`, max 10 min old) for GPS
  dead zones like garages and malls - off by default
- Phone link: [Wardrive Go](https://play.google.com/store/apps/details?id=com.rocketgod.wardrive),
  [Biscuit Manager](https://play.google.com/store/apps/details?id=com.hancockventuresllc.biscuitmanager)
  and the [Swarm app](https://github.com/TheOneNightshade) drive the board
  over one Bluetooth LE connection - see [Phone link](#phone-link)

</details>
<details>
<summary><b>First run</b></summary>

1. Copy `sd-card/` from this repo to the microSD root and fill in your values.

   `wifi-upload-credentials.txt`:
   ```
   ssid=YourWiFiName
   pass=YourWiFiPassword
   ```

   API keys, as `API.txt` or as single-value files (`wdg_key.txt`,
   `wigle_api_name.txt`, `wigle_api_token.txt`, `wrd_key.txt`):
   ```
   wdg_key=YOUR_WDGWARS_KEY
   wu=YOUR_WIGLE_USERNAME
   wt=YOUR_WIGLE_TOKEN
   wrd_key=YOUR_WARDRIFT_KEY
   ```

   Values still reading `YOUR_...` are ignored. On first boot the firmware
   imports both files into device-bound storage and **deletes the SD copies** -
   the card carries them once. Without an upload within 5 minutes WiFi switches
   off again to save battery; SYNC reconnects.

2. Wait for a GPS fix, press **SCAN** to log (`/wardrive_N.csv`, WigleWifi-1.6)
   and press **STOP** twice to end (first tap shows `SURE?` as pocket guard).
3. **SYNC** picks a log and the target(s). Files over 10 MiB go up in parts
   automatically (row aligned, header repeated per part).
4. Optional, `MENU > Device > Settings`: **Region** (EU/US channel plan),
   **Cluster** (phone link), **LogNoFix**, **Reboot Resume Scan**.

<details>
<summary><b>Board notes</b> (GPS wiring, panel layouts)</summary>

### GPS wiring (M5 Cardputer ADV)

The ADV takes the GPS module from the EXT header UART pair (G15/G13, default)
or from the Grove port (G1/G2), picked under
`MENU > Device > Settings > GPS: EXT (G15/G13)` / `GPS: Grove (G1/G2)`.

Grove pinout: black = GND, red = 5V, yellow = G2, white = G1. Module TX goes
to G1, module RX to G2 - same assignment as on the original Cardputer,
confirmed in the field (fix with 9 satellites). The UART is initialised at
boot, so the change applies after a reboot; the boot log prints the wiring in
use (`GPS wiring: ...`).

### GPS wiring (LilyGO T-Display S3)

The T-Display carries no GPS on board - wire a module to the placeholder
pads, which are the firmware defaults since the echo_name feedback round:
**module TX to GPIO16, module RX to GPIO21** (`GPS_TX 16 / GPS_RX 21`,
UART2 at9600 baud - a reboot picks the wiring up). The naming follows the
module side: `GPS_TX` is the pin the ESP listens on. Both revisions
(1.14" SPI and1.9" parallel) keep GPIO16 and GPIO21 free, so the same
two pads work on either panel.

### Screen layout

The home dashboard and the boot checklist are drawn for the tall V8 panel
(240x320). Shorter panels (Cardputer ADV: 240x135 landscape) switch to a
compact layout: smaller AP counter, two-column info box, tighter rows - nothing
is cut off below the fold.

`MENU > Settings > Screen rotation` cycles three states (persisted,
applied immediately): normal, flipped and side90. Flipped turns the panel by
180 degrees so the device can be used exactly upside down - one click turns
it around, one click turns it back - with the same layout, since width and
height stay the same. **side90 is the wardrive view**: only the home
dashboard turns a quarter turn and draws in landscape (the compact layout
family, three button columns along the bottom - only where they fit below
the info box; the 1.14" panel drops them instead of overprinting the SD
and portal rows), while menus and every other
screen stay portrait. On the resistive-touch boards the touch controller is
flipped with the panel (recalibrate under Settings if a flip ever feels off).

</details>

<details>
<summary><b>Input lock</b></summary>

`MENU > Settings > Input lock` locks the panel for the pocket: every touch
and key is swallowed - no menu actions, no scan stop, no channel hops. The
status row shows a red padlock (home: next to the battery), the combo tap
wakes the screen.

Unlock: activate the select control **three times within 1.5 s** - on touch
panels three taps into the lock zone (top-right corner), on button/keyboard
boards three presses of the select key. The lock lives in RAM only, so a
reboot always opens it again; the serial console stays active as an escape
hatch.

</details>
<details>
<summary><b>Touch input</b></summary>

On the touch boards with keys, `MENU > Settings > Touch input: on/off`
blanks the panel for the pocket: the status row shows the off icon in
red while the keys keep working, so the same entry turns it straight
back on. The legacy long-press on SELECT drives the same flag wherever
buttons exist. Touch-only boards (the V8) get neither switch - with no
key to fall back on, switching touch off there would only be undoable
by a reboot.

</details>
<details>
<summary><b>Screensaver</b></summary>

After60 s without input the backlight dims - capture and logging keep
running, only the screen goes dark; any touch or key wakes it again
(button boards count their keys too). `MENU > Settings > Screensaver`
picks the timeout: OFF /30 /60 /120 /300 seconds, one click per step,
OFF means the screen never dims. Default is60 s.

</details>
<details>
<summary><b>Boot hotspot</b></summary>

Unless switched off under `MENU > Settings > Boot hotspot`, the board opens
the `wardrive-setup` AP (pass `wardrive`) together with the startup check at
boot, reachable as **http://wardrive.ui**. That name does not have to exist:
the portal runs a captive DNS on the AP that answers *every* name with its own
IP, so any typo still lands there - and because the probe the phone runs on
connect no longer reaches the internet, **Android/iOS offer the sign-in sheet
on their own and open the page without typing anything**. `http://pw.local`
keeps working alongside it (mDNS). The window closes on **Save** or after
**120 s** without a connected phone; a phone that stays associated keeps it
open. Portal and scan exclude each other: a scan started while the portal is
up closes it, and opening the portal from the settings stops a running search
first.

The portal's **WiFi for uploads** section manages the saved networks: it
lists them with a **remove** button each and a counter (`N/5`), and **Add
WiFi** stores a new network - saving an SSID that is already there updates
it and moves it to the front, the fifth slot is the limit. Passwords never
leave the device (stored obfuscated, only the SSID is shown). For an upload
the node joins the saved network that is actually **visible - best signal
first** - so one portal visit with several home/hotspot networks makes the
drive roam between them; a single-credential file from older builds stays
as the fallback. The same list lives on the device under
`MENU > Saved WiFi`.

The startup check itself replaces the old boot logo: display, touch, battery,
SD, upload WiFi, the four API.txt keys, config, WiFi/BLE, GPS, hotspot and
profile - shown until the user acts, up to 10 s (short panels get the dynamic
rows only).

Opening the config UI while a search is running stops that search first; when
the portal closes (Save or the 120 s window), the search **starts again
automatically as a new run** - same mode, fresh session. Note that a run is
never aborted by MENU, BACK or a tap: only the STOP button (5 s guard) ends a
session, pocket presses just switch between stats and home.

</details>
<details>
<summary><b>Node link (WiFi)</b></summary>

Every board broadcasts its counters (`PW1|id|wifi|ble|flock|session`) to the
LAN over UDP broadcast (port `4242`) every10 s and keeps what the neighbours
send - no discovery, no pairing: everyone on the **same upload WiFi** hears
everyone. The portal's NODE SHARE block renders the table: this board first
with its share of the total, then each live neighbour (`W/B/F` counts plus
percentage), and rows that have been quiet for60 s stay visible but greyed out
as `offline`.

Two limits are by design: the boot portal's own AP is per board and does not
carry the link (all boards must join the same WiFi through the portal's
saved WiFi list), and some access points drop broadcast datagrams - this is
a status display, never a control path. The same list lives on the device
under `MENU > Nodes`. The Cardputer Zero app speaks the same datagrams (its
stats line shows `ND:n` for live neighbours), so one LAN carries both device
families in the same table.

</details>
<details>
<summary><b>LoRa capture (CP-ADV)</b></summary>

With the Cap LoRa-1262 (SX1262) on the Cardputer ADV the board listens to
MeshCore and Meshtastic traffic - **receive only, nothing is ever
transmitted**. The config uses the same `lora.txt` keys as the Cardputer
Zero (`proto`, `region`, `freq/bw/sf/cr/sync` overrides) with the same
preset table, so both halves of the project hear the same networks:

| proto | region | preset |
| --- | --- | --- |
| meshcore | eu | 869.618 MHz / SF8 / BW62.5 / CR8 / sync 0x12 |
| meshcore | us | 910.525 MHz / SF7 / BW62.5 / CR5 / sync 0x12 |
| meshtastic | eu | 869.525 MHz / SF11 / BW250 / CR5 / sync 0x2B |
| meshtastic | us | 906.875 MHz / SF11 / BW250 / CR5 / sync 0x2B |

`region=auto` (default) measures both candidate frequencies for 60 ms each
and keeps the band with traffic - a radio cannot hear a band it is not
tuned to, so even the companion apps make the user pick; auto just listens
first (quiet falls back to eu).

Where to change it: the **portal** (LORA section: proto, region, the five
override fields) or **Settings > LoRa capture** (mode cycle). The startup
checklist shows the state, `MENU > LoRa` shows the live status
(packets/other/rssi), and every decoded frame lands in `/lora.csv` on the
SD card (`uptime_ms,proto,node_id,rssi`). The cap shares the SD card's
SPI bus with its own chip select; Meshtastic frames are counted from their
header only - full message decoding (positions, names) is what the Zero's
decoder does.

</details>
</details>
<details>
<summary><b>Phone link</b></summary>

`MENU > Device > Settings > Cluster` turns on the node interface: one switch,
one Bluetooth LE connection, the protocols behind it. While an app is linked
the board stops advertising and refuses a second phone. The status row shows
`CLUSTER ON` (green, linked) or `CLUSTER --` (yellow, waiting) and nothing at
all while the setting is off.

<details>
<summary><b><a href="https://play.google.com/store/apps/details?id=com.rocketgod.wardrive">Wardrive Go (WardriveESP)</a></b></summary>

<details>
<summary><b>wdstream link</b> (WD:CAPS / WD:BEGIN / WD:PLAN, streams WD:AP, WD:STATUS and WD:GPS)</summary>

The app finds the board by service UUID and drives the run: it sends
`wdstream start -wifi`, the board answers `WD:CAPS` / `WD:BEGIN` / `WD:PLAN`
and streams `WD:AP`, `WD:STATUS` and `WD:GPS` lines. The phone only has to
supply the GPS for its own map.

- a board with a GPS module streams `WD:GPS` (at most one line a second)
- `WD:STATUS` appends `gps=none|fix|lost sats=<n>` - the linked node's own
  position state, which the app shows while its local receiver has no fix
  (older firmware omits both fields)
- `ota=0`: firmware is updated over USB for now, no over-the-air updates

</details>

</details>
<details>
<summary><b><a href="https://play.google.com/store/apps/details?id=com.hancockventuresllc.biscuitmanager">Biscuit Manager</a></b></summary>

<details>
<summary><b>Biscuit GATT link</b> (CMD:wardriveall: -> DATA:AP / DATA:BT until CMD:stopscan:)</summary>

The official app; the same switch exposes the Biscuit GATT surface, so it
finds the board as `Biscuit` and drives it like a Biscuit DIY. It sends
`CMD:wardriveall:`, the board answers `RSP:wardriveall:OK` plus
`STATUS:2:Scan started: wardriveall` and streams
`DATA:AP:SSID,BSSID,Channel,RSSI,[WPA2_PSK]` and `DATA:BT:Name,MAC,RSSI,BLE`
records until `CMD:stopscan:` ends the run with `STATUS:1:Ready`.

- **Wardriving only** - the board is a pure wardriver, everything else
  (attacks, Evil Portal, OTA, BT-only scans) answers
  `RSP:<cmd>:ERROR:unsupported` instead of pretending
- the Device Information Service reports `v1.17.0` / `Biscuit DIY` /
  `Biscuit Shop`; without it the app shows `Unknown` and retries the link
- AP records are rate limited to one per BSSID per minute

</details>

</details>
<details>
<summary><b><a href="https://github.com/TheOneNightshade">Swarm</a></b></summary>

<details>
<summary><b>Swarm dialect</b> on the same service (hello / ping / ack / slot / plan / run / own / disown)</summary>

The Biscuit service UUID is also the Swarm service UUID - both dialects share
one service, one set of characteristics and the same `TYPE:SUB:PAYLOAD`
grammar, so the same switch serves the Swarm app too (not on the Play Store
yet). The connection speaks whichever dialect its first commands belong to
(`hello`, `ping`, `ack`, `slot`, `plan`, `run`, `own`, `disown` mark a Swarm
link, everything else stays with Biscuit), so a client never receives the
other side's replies.

* **Owner lock**: the first phone that says `hello` owns the board and proves
  it with an HMAC challenge; others get `RSP:hello:ERROR:owned` until the
  owner releases it (`CMD:disown:`) or `clusterforget` is typed on the serial
  console. The key survives reboots.
* Records are queued (400 entries) with sequence numbers and resent until the
  phone acknowledges them, so a reconnect catches up - Wi-Fi and BLE both.
* `clusterstatus` shows link, name, holder and owner; the scan is started
  with `CMD:run:` / `CMD:wardriveall:` and ended with `CMD:run:m=0`.

</details>

</details>
<details>
<summary><b>Sharing the advertisement</b></summary>

<details>
<summary><b>Advertisement rotation</b> (31 byte PDU, one service UUID at a time, every 1.28 s)</summary>

A 31 byte advertising PDU holds Flags plus exactly one 128-bit service UUID,
never two, so the advertisement alternates every 1.28 s between
`WardriveESP-XXXX` (WardriveESP UUID) and `Biscuit` (Biscuit UUID). Android
and iOS merge advertisement and scan response, so each app sees its service
UUID and the name it expects. The rotation stops while a phone is linked.

</details>

</details>
</details>
<details>
<summary><b>Hardware - The FW runs on</b></summary>

| Board | Chip / panel | Status | Firmware |
| --- | --- | --- | --- |
| **Marauder V8** (main target) | ESP32-C5, touch, GPS, SD | field-tested | [Pure-Wardrive-V8.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-V8.bin) - [all files](firmware/) |
| **M5 Cardputer ADV** | ESP32-S3, keyboard | field-tested | [Pure-Wardrive-CP-ADV.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-CP-ADV.bin) |
| **M5 Shark V8** | ESP32-C5, touch on GPIO 9 | field-tested | [Pure-Wardrive-M5Shark-V8.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-M5Shark-V8.bin) |
| **CYD-C5-NM** | ESP32-C5, 2.8" touch | field-tested (needs external NM-ATGM336H GPS) | [Pure-Wardrive-CYD-C5.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-CYD-C5.bin) |
| **CYD 2432S028** | classic ESP32, 4 MB, 2.8" touch | builds, not field-tested | [Pure-Wardrive-CYD-2432S028.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-CYD-2432S028.bin) |
| **Freenove ESP32-S3 Display 4.0"** | ESP32-S3, 4.0" touch | builds, not field-tested | [Pure-Wardrive-Freenove-4.0.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-Freenove-4.0.bin) |
| **Generic ESP32 - headless node** | ESP32, no display | builds, not field-tested | [Pure-Wardrive-Node-ESP32.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-Node-ESP32.bin) |
| **ESP32-C3 - headless node** | ESP32-C3, no display | builds, not field-tested | [Pure-Wardrive-Node-C3.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-Node-C3.bin) |
| **M5Stack Nano C6 - headless node** | ESP32-C6,4 MB, no display | builds, not field-tested | [Pure-Wardrive-Node-C6.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-Node-C6.bin) |
| **Seeed XIAO ESP32-S3 - headless node** | ESP32-S3, U.FL antenna | builds, not field-tested | [Pure-Wardrive-Node-XIAO-S3.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-Node-XIAO-S3.bin) |
| **ESP32-C5 headless node (XIAO C5 class)** | ESP32-C5,8 MB, dual-band | builds, not field-tested | [Pure-Wardrive-Node-C5.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-Node-C5.bin) |
| **LilyGO T-Display S31.14"** | ESP32-S3, ST7789135x240,2 keys | builds, not field-tested | [Pure-Wardrive-T-Display-S3-114.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-T-Display-S3-114.bin) |
| **LilyGO T-Display S31.9"** | ESP32-S3, ST7789170x320,2 keys | builds, not field-tested | [Pure-Wardrive-T-Display-S3.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-T-Display-S3.bin) |
| **LilyGO T-Display S3-Touch** | ESP32-S3, ST7789170x320,2 keys + capacitive touch (CST816S) | builds, not field-tested | [Pure-Wardrive-T-Display-S3-Touch.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-T-Display-S3-Touch.bin) |
| **Waveshare ESP32-C6-LCD-1.47** | ESP32-C6, ST7789172x320,1 key + TF slot | builds, not field-tested | [Pure-Wardrive-Waveshare-C6-LCD.bin](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Pure-Wardrive-Waveshare-C6-LCD.bin) |
| **M5 Cardputer Zero** | Linux AArch64, stock APPLaunch | app, not firmware – testing | [Wardrive-test-package.zip](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Wardrive-test-package.zip) |

4 MB ESP32 boards take `Pure-Wardrive-V8-4MB.bin` instead (same firmware,
`no_ota` layout). `esptool --chip esp32c5 flash_id` reports the flash size.
The Cardputer Zero is not flashed at all - it runs the launcher app described
in its own section below.

</details>
<details>
<summary><b>Flashing</b></summary>

Easiest: **[WEB FLASHER](https://thelastoutpostworkshop.github.io/ESPConnect/)**
with the `.bin` for your board at offset `0x0`.

- **first install**: the full `.bin` at `0x0` - erases everything incl. settings
- **every update after that**: the `-app.bin` at `0x10000` - keeps settings,
  credentials and logs

Alternatives: `C5_Py_Flasher_for_v8/c5_flasher.py` or `esptool.py`
(ESP32-C5, 8 MB flash, `default_8MB` partition scheme).

<details>
<summary><b>Building from source</b> (not needed - ready-made builds are in <code>firmware/</code>)</summary>

Requires Arduino-ESP32 core 3.3.4 and the libraries in your sketchbook. Both
live on the J: drive, configured in `arduino-cli.yaml` in the repo root
(`directories.data` = core + tools, `directories.user` = sketchbook with the
libraries). Adjust the two paths if your setup differs.

The panel setup is picked from the board define, so the same sketch builds for
the V8 and for the CYD. `tools/stage-tft-setup.ps1` installs the dispatcher
into the sketchbook once:

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\stage-tft-setup.ps1
```

### V8 / M5 Shark V8

```powershell
.\tools\arduino-cli.exe compile `
  --config-file arduino-cli.yaml `
  --fqbn "esp32:esp32:esp32c5:FlashSize=8M,PartitionScheme=default_8MB,PSRAM=enabled" `
  --build-property "compiler.cpp.extra_flags=-DMARAUDER_V8" `
  --warnings none ./esp32_marauder --output-dir ./build_pure_wardrive_v8
```

The M5 Shark adds `-DM5SHARK_V8`, the 4 MB build uses
`FlashSize=4M,PartitionScheme=no_ota`.

### M5 Cardputer ADV

Uses its own environment in `sketchbooks/CP-ADV` (core 2.0.11). First copy the
sample config and **replace both paths with your own, or the build will fail**:

```powershell
Copy-Item sketchbooks/CP-ADV/arduino-cli.yaml.sample sketchbooks/CP-ADV/arduino-cli.yaml
```

- `data:` - where the ESP32 core 2.0.11 + libraries get installed
  (any empty folder, e.g. `J:/PURE WARDRIVER/pw-env/cpadv-data`)
- `user:` - this repo's `sketchbooks/CP-ADV` folder (absolute path)

The TFT_eSPI setup for the ADV panel must use the **full** `ST7789_DRIVER`
(minimal `_2` leaves the panel black), `USE_HSPI_PORT` (SPI3, like M5GFX),
40 MHz SPI, and `TFT_BGR` colour order.

```powershell
.\tools\arduino-cli.exe compile --config-file sketchbooks/CP-ADV/arduino-cli.yaml `
  --fqbn "esp32:esp32:esp32s3:PartitionScheme=min_spiffs,FlashSize=8M,PSRAM=disabled" `
  --build-property "compiler.cpp.extra_flags=-DMARAUDER_CARDPUTER_ADV" `
  --warnings none ./esp32_marauder --output-dir ./build_cpadv
```

Core 2.0.11 does not produce a merged image, so the full bin is built by hand
(bootloader at `0x0` on the S3):

```powershell
<esptool> --chip esp32s3 merge_bin -o ./firmware/Pure-Wardrive-CP-ADV.bin `
  --flash_mode dio --flash_freq 80m --flash_size 8MB `
  0x0 ./build_cpadv/esp32_marauder.ino.bootloader.bin `
  0x8000 ./build_cpadv/esp32_marauder.ino.partitions.bin `
  0x10000 ./build_cpadv/esp32_marauder.ino.bin
```

### CYD-C5-NM

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\build-cyd.ps1
```

The CYD has 16 MB flash and its own partition layout
(`esp32_marauder/partitions_cyd_c5_16MB.csv`). The script stages it as
`partitions.csv` and removes it again afterwards; run it with `-Clean` if a
build was interrupted.

The panel setup does **not** need switching by hand: `User_Setup_Select.h` in
your sketchbook's TFT_eSPI includes `User_Setup_purewardriver.h`, which picks
the panel setup from the board define. The dispatcher lives in
`tft-setups/User_Setup_purewardriver.h` in this repo and is installed by
`tools/stage-tft-setup.ps1` (also called by the CYD build script):

```c
#ifdef MARAUDER_CYD_C5
  #include <User_Setup_marauder_cyd_c5.h>
#elif defined(MARAUDER_TDISPLAY_S3_190)
  #include <User_Setup_tdisplay_s3_190.h>
#elif defined(MARAUDER_TDISPLAY_S3_114)
  #include <User_Setup_tdisplay_s3_114.h>
#elif defined(MARAUDER_WAVESHARE_C6_LCD)
  #include <User_Setup_waveshare_c6.h>
#else
  #include <User_Setup_marauder_v8.h>
#endif
```

### Headless node targets

Five displayless builds from the same sketch - the boot portal
(`http://wardrive.ui`) is their only frontend and the boot profile falls
back to NODE (no SD slot on these boards):

| Target | Define | FQBN |
| --- | --- | --- |
| `Node-ESP32` | `-DGENERIC_ESP32` | `esp32:esp32:esp32:FlashSize=4M,PartitionScheme=no_ota` |
| `Node-C3` | `-DGENERIC_ESP32_C3` | `esp32:esp32:esp32c3:FlashSize=4M,PartitionScheme=no_ota` |
| `Node-C6` | `-DMARAUDER_M5_NANO_C6` | `esp32:esp32:esp32c6:FlashSize=4M,PartitionScheme=no_ota` |
| `Node-XIAO-S3` | `-DXIAO_ESP32_S3` | `esp32:esp32:esp32s3:FlashSize=8M,PartitionScheme=default_8MB,PSRAM=enabled` |
| `Node-C5` | `-DMARAUDER_C5` | `esp32:esp32:esp32c5:FlashSize=8M,PartitionScheme=default_8MB,PSRAM=enabled` |

```powershell
.\tools\arduino-cli.exe compile `
  --config-file arduino-cli.yaml `
  --fqbn "esp32:esp32:esp32:FlashSize=4M,PartitionScheme=no_ota" `
  --build-property "compiler.cpp.extra_flags=-DGENERIC_ESP32" `
  --warnings none ./esp32_marauder --output-dir ./build_node_esp32
```

### LilyGO T-Display S3 (three builds: two panels + touch)

Two keys, no SD. The key scheme follows the tester's spec: a short click is
Next (GPIO14 / SELECT) and Prev (GPIO0 / BOOT), while a double click **or** a
600 ms hold is Select (GPIO14) and Back (GPIO0). The short click waits300 ms
so a double click can still be recognised - that delay is the price of the
double-click gesture.

```powershell
# original 1.14" panel (ST7789135x240, SPI)
.\tools\arduino-cli.exe compile --config-file arduino-cli.yaml `
  --fqbn "esp32:esp32:esp32s3:FlashSize=8M,PartitionScheme=default_8MB,PSRAM=disabled" `
  --build-property "compiler.cpp.extra_flags=-DMARAUDER_TDISPLAY_S3_114" `
  --warnings none ./esp32_marauder --output-dir ./build_tdisplay_114

# newer 1.9" panel (ST7789170x320, 8-bit parallel) - published as
# Pure-Wardrive-T-Display-S3.bin
# ...same command with -DMARAUDER_TDISPLAY_S3_190 / ./build_tdisplay_190

# same panel with the capacitive layer (CST816S on I2C: SDA18, SCL17,
# RST21, INT16) - BOTH macros are required: TFT_eSPI only knows the panel
# revision, the TOUCH macro switches HAS_TOUCH and the I2C touch driver.
# ...same command with
#     "-DMARAUDER_TDISPLAY_S3_TOUCH -DMARAUDER_TDISPLAY_S3_190"
#   / ./build_tdisplay_touch
```

Flash once and look at the panel: if it stays dark you have the other
revision - build the other target.

### Waveshare ESP32-C6-LCD-1.47 (one key)

One key only (BOOT on GPIO9), no touch, onboard TF slot on the shared SPI
bus (MISO5 / CS4). The single key sits in the SELECT slot: a short click
is Next (the menu wraps, so Back is the first row), a double click or
600 ms hold is Select - the same decoded gestures as the T-Display
SELECT key. The backlight defaults to 50% (the Waveshare datasheet warns
against full brightness) and the brightness screen wraps through the
allowed levels instead of clamping.

```powershell
.\tools\arduino-cli.exe compile --config-file arduino-cli.yaml `
  --fqbn "esp32:esp32:esp32c6:FlashSize=4M,PartitionScheme=no_ota" `
  --build-property "compiler.cpp.extra_flags=-DMARAUDER_WAVESHARE_C6_LCD" `
  --warnings none ./esp32_marauder --output-dir ./build_waveshare_c6
```

Flash with `esptool --chip esp32c6` (merged image:
`Pure-Wardrive-Waveshare-C6-LCD.bin`). After flashing, check the panel:
the dashboard must come up on the 172x320 ST7789 - if it stays dark,
re-check the SPI pins against the Waveshare schematic.

</details>

<details>
<summary><b>Repository</b> (two forges, sync check)</summary>

The project lives on two forges and both carry the same history:

- [codeberg.org/RocketDevil/PURE-WARDRIVER](https://codeberg.org/RocketDevil/PURE-WARDRIVER) - primary
- github.com/RocketDevil/PURE-WARDRIVER - second copy (the GitHub account is
  suspended for the moment, a support case is open)

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\push-all.ps1
powershell -ExecutionPolicy Bypass -File .\tools\push-all.ps1 -Tags
```

The script prints the status per forge and exits with an error when the two
sides differ. Tokens are read from files by the askpass helper, so they never
end up in `.git/config` or in a credential file:

- `J:\PURE WARDRIVER\opencode-work\codeberg.token`
- `J:\PURE WARDRIVER\opencode-work\github.token` (as soon as the account works again)

To verify the failsafe, compare both sides:

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\check-sync.ps1
```

It prints the commit and tag count per forge and lists commits missing on
either side.

</details>

</details>
<details>
<summary><b>M5 Cardputer Zero (Linux app)</b></summary>

The Cardputer Zero is a Linux device, so nothing here is flashed. Wardrive is a
native LVGL application that runs **inside the stock APPLaunch launcher** that
ships with the device - no replacement launcher, no partitioning, nothing
overwritten. It follows one of the boards above over Bluetooth LE and speaks
both GATT dialects from the phone-link section, so a Zero can sit next to an
ESP32 board and show its data.

**Download:** [Wardrive-test-package.zip](https://codeberg.org/RocketDevil/PURE-WARDRIVER/raw/branch/main/firmware/Wardrive-test-package.zip)
- binary, `.desktop` file, icon and an install script. For users who already
  run the stock launcher, that package is all that is needed; the `.deb`
  below replaces APPLaunch itself and is only for a from-scratch install.

Besides receiving records, the app **records them to a WiGLE-compatible CSV**
under `~/wardrive/` and **uploads it itself** over Wi-Fi - so the card never
has to come out for an upload. It joins the network named in
`wifi-upload-credentials.txt` and posts to WDGWars, WiGLE and Wardrift using
the keys from `API.txt`, the same two files the ESP boards read. Each target
is optional.

It also **acts as a board**: it registers the same GATT services, rotates its
advertisement between both service UUIDs every 1280 ms, answers the phone-app
handshakes (`WD:CAPS`, `FR_ACK`, `TIME:REQUEST`) and implements the owner lock
so the Swarm app can claim it with `own`, challenge it with `hello` and release
it with `disown`.

<details>
<summary><b>Install</b></summary>

Three files go into the launcher's own directories. The launcher picks up new
applications within a few seconds; no restart is needed.

| File | Destination |
| --- | --- |
| `Wardrive` | `/usr/share/APPLaunch/bin/Wardrive` |
| `wardrive.desktop` | `/usr/share/APPLaunch/applications/` |
| `wardrive_100.png` | `/usr/share/APPLaunch/share/images/` |

```sh
sudo install -m 0755 Wardrive        /usr/share/APPLaunch/bin/Wardrive
sudo install -m 0644 wardrive.desktop /usr/share/APPLaunch/applications/wardrive.desktop
sudo install -m 0644 wardrive_100.png /usr/share/APPLaunch/share/images/wardrive_100.png
```

The packaged `.deb` ships all three and registers the app in
`preinstalled-desktop-apps.tsv`.

</details>
<details>
<summary><b>Remove</b></summary>

```sh
sudo rm -f /usr/share/APPLaunch/bin/Wardrive \
           /usr/share/APPLaunch/applications/wardrive.desktop \
           /usr/share/APPLaunch/share/images/wardrive_100.png
```

</details>
<details>
<summary><b>Keys</b></summary>

| Key | Action |
| --- | --- |
| `Enter` | Link to the selected board / unlink the linked one |
| `Up` / `Down` | Move through the board list |
| `s` | Open the SCAN screen: arrows pick the target, Enter sends its command, ESC returns to the dashboard |
| `u` | Upload the recorded CSV to every configured target |
| `ESC` | Back to the launcher |

Upload status shows in the blue line at the bottom of the dashboard, for
example `upload: 2 ok/1 failed  wdg=200 wigle=401(...) wrd=200`.

For troubleshooting, run the app with `WARDRIVE_DEBUG=1` to log the whole
D-Bus conversation, queue depths and heartbeats. Problems (a lost connection,
a refused bus name, a BlueZ error) are logged even without it.

</details>
<details>
<summary><b>Building</b></summary>

Lives in `projects/Wardrive` of the
[CardputerZero launcher](https://github.com/CardputerZero/launcher) tree and
builds with that repository's SCons setup. Two flavours:

```sh
# native simulator (x86, for development)
export CONFIG_DEFAULT_FILE=linux_x86_sdl2_config_defaults.mk

# cross-compile (AArch64, what ships)
export CONFIG_DEFAULT_FILE=linux_x86_cross_cp0_config_defaults.mk
export CONFIG_GCC_DUMPMACHINE=aarch64-linux-gnu
export CONFIG_TOOLCHAIN_PREFIX="aarch64-linux-gnu-"

scons -j$(nproc)
```

The cross build downloads the SDK sysroot on its first run. Package
everything into one installer with:

```sh
python3 scripts/debian_packager.py build --builder python
```

`--builder python` matters on a FAT32 or otherwise permission-less checkout:
`dpkg-deb` rejects the `777` permissions those filesystems report, while the
Python writer sets archive modes explicitly.

Two pitfalls worth keeping in mind:

- **Spaces in the checkout path break the GLib includes.** The SDK passes
  `DEFINITIONS` through `MergeFlags()`, which splits on whitespace, so an
  include path containing a space is silently truncated.
  `configure_target_gio()` in `ext_components/cp0_lvgl/SConstruct` therefore
  adds those flags to `PRIVATE_INCLUDE` instead, which is a list and survives.
- **The SDK sysroot ships `/lib` as a symlink** (`lib -> usr/lib`). On a
  filesystem that cannot store symlinks the link step fails with
  `cannot find /lib/.../libm.so.6 inside <sysroot>`; copy the referenced
  libraries into `<sysroot>/lib/...` once.

Status: dashboard, BLE discovery, GATT link, both protocol dialects, the CSV
recorder, Wi-Fi upload and the board side (services, advertisement rotation,
handshakes, the owner lock, DIS/status reads and the spec's word commands) are
implemented and verified against a BlueZ mock that mirrors the real D-Bus
semantics - 20 protocol checks pass end to end.

Still open: exercising the upload against the real endpoints, the RF scan
(stays deferred - the Zero follows boards over BLE instead), and a
user-facing way to edit the configuration on the device.

</details>
</details>
<details>
<summary><b>Planned</b></summary>

- M5Launcher-slot flavor (running-partition detection is in; execution from
  launcher OTA slots is not supported yet - flash standalone at `0x0`)
- Own SD folder structure (`/PURE_WARDRIVER/`) for launcher users

</details>
<details>
<summary><b>Attribution / License</b></summary>

Based on [ESP32Marauder](https://github.com/justcallmekoko/ESP32Marauder)
by JustCallMeKoko, MIT licensed. This project keeps the original `LICENSE`
(MIT) and copyright notice. All pentest/attack modules were removed; wardrive,
GPS, SD, display and upload code paths are retained from upstream.

</details>
