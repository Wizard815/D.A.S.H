# Atlas mod (the truck)

A.T.L.A.S (Adventure Tech: Link, Archive, Sync) is the truck homelab, in
[Wizard815/A.T.L.A.S](https://github.com/Wizard815/A.T.L.A.S). DASH shows: OBD2 gauges, check-engine codes in plain words,
sync status, weather, the Pi's own battery and GPS. Read-only.
Message format: [atlas-protocol.md](atlas-protocol.md).

```
 WiCAN (OBD2) ──MQTT──┐
                      ▼
            Pi 3B: truckd + Mosquitto ──── truck Wi-Fi (ch 6) ──── DASH
                      │ UART /dev/ttyAMA0                           ▲
                      ▼                                              │
            ESP32-C3 bridge ─────────── ESP-NOW (ch 6) ─────────────┘
```

DASH uses both paths when it can (**Link: Auto**). MQTT needs DASH on the
truck Wi-Fi. ESP-NOW works with only the bridge, for example when DASH is not
on the truck network.

## On DASH

In `firmware/include/secrets.h`:

```c
#define DASH_ATLAS_WIFI_SSID "Atlas"        // the truck network
#define DASH_ATLAS_WIFI_PASS "..."
#define DASH_ATLAS_PEER_MAC "AA:BB:CC:DD:EE:FF"  // the bridge, printed at its start
#define DASH_ESPNOW_KEY "16-characters..."  // exactly 16, same as the bridge
```

DASH tries home Wi-Fi first, then the truck's, so in the truck it moves over by
itself in about 30 s. The broker is the truck network's router (the Pi), so no
address is needed. Set `DASH_ATLAS_MQTT_HOST` only for a broker elsewhere.

Settings (Links, tap **Atlas**): **Units** US or Metric; **Link** Auto,
ESP-NOW only, or Wi-Fi only.

The Atlas tab has three pages: **Gauges** (coolant, oil, transmission, intake,
battery, fuel, MPG now and trip, range), **Codes** (check-engine light, each
code with words, "Stop soon" on overheating, misfire and oil pressure), **Trip**
(sync, weather, the Pi's battery and mode, position), **Fob** and **Tilt**.

### Tilt page

An attitude ball, like an aircraft's, from truckd's `att` frames (10 times a
second while driving; it needs the IMU in A.T.L.A.S `docs/tilt.md`):

- The horizon tilts with the roll and moves with the pitch. Lines every 10°.
- The gold mark in the middle is the truck. The pointer at the top turns with
  the horizon against the marks at 10°, 20° and 30°.
- Pitch and roll in whole degrees either side, with words (nose up, right).
- The slip ball under it swings out in a turn (full scale 0.3 g).
- The ring turns amber near the limit and red past it, and the line under the
  ball says so in words. Red also comes as a `tilt` alert: red light and three
  long buzzes until you open Atlas.
- **Level here** (tap twice) zeroes the sensor's mount offset through truckd
  (`POST /api/tilt/level`, owner token). Only do it parked on flat ground: on a
  slope every reading after is off by that slope. The phone app has it too.

What goes wrong:

- "Tilt shows while driving. Not heard yet.": truckd sends `att` only while
  driving, or the IMU isn't fitted.
- "Not driving: last reading ...": nothing for 2 s. The ball greys out.
- "Not enough memory to draw the ball": the ball needs about 13 KB while the
  page is open. It's freed when you leave the page.
- DASH passes `att` to the phone over Bluetooth once a second, not 10 times.

### QR button

The **QR** button next to the Atlas heading puts a phone on the truck in two
scans:

1. **Truck Wi-Fi**: a standard join code (`WIFI:T:WPA;S:<name>;P:<password>;;`,
   with `\ ; , : "` escaped) from `DASH_ATLAS_WIFI_SSID` and
   `DASH_ATLAS_WIFI_PASS`. The network's name is written under it; the
   password isn't.
2. Tap the code: **Truck Share**, the copyparty address
   `http://<host>:3923/` to open in the phone's browser. The host is
   `DASH_ATLAS_SHARE_HOST` if set, else the truck router (the Pi) while DASH
   is on the truck Wi-Fi, else `atlas.local`. The port is
   `DASH_ATLAS_SHARE_PORT`.

Tap again to go back to the Wi-Fi code; **Close** returns to the pages.
With no `DASH_ATLAS_WIFI_SSID` the first screen says what to set instead of
a code. Anyone who sees the code can join the truck Wi-Fi, so show it only
to people you'd tell the password.

DASH also sends Atlas alerts and the Atlas summary to a paired phone over
Bluetooth, without Wi-Fi: [ble-reports.md](../ble-reports.md).

### Fob page

The fourth Atlas page drives the fob on the bridge (remote start, lock and unlock)
through truckd's HTTP API (`GET /api/fob`, `POST /api/cmd/fob`,
`POST /api/fob/pause`), never through ESP-NOW frames, so a spoofed frame can't
start the truck. It needs the truck Wi-Fi and a truckd owner token: pair DASH
like a phone and set `DASH_ATLAS_OWNER_TOKEN` (and `DASH_ATLAS_API_HOST` if
truckd isn't the truck router).

- Shows pauses or the last action, and the first three
  schedule entries. The DASH phone app edits the schedule.
- Buttons: Lock, Unlock driver, Unlock all, Start (tap twice within 5 s),
  Skip next, Clear pause.
- The result comes back as a `cmd` frame in the header, as for any command.

## On the Pi

- Mosquitto on the truck network. truckd publishes the frames retained to
  `dash/v1/atlas/<t>` and writes the same lines to the UART.
- UART: add `dtoverlay=miniuart-bt` to `/boot/firmware/config.txt` and
  `enable_uart=1`, take the serial console off (`raspi-config`, Interface,
  Serial: no login shell, hardware on). Use `/dev/ttyAMA0` at 115200.
- An "awake" GPIO that truckd (or a systemd unit) drives high while the Pi
  runs. The bridge watches it.
- hostapd pinned to `channel=6`.

Try it without the truck: `tools/atlas-sim.sh mqtt <broker>` publishes a
drive's worth of frames, and `tools/atlas-sim.sh lines` prints them for a UART.

## The bridge (ESP32-C3 SuperMini, or a classic ESP32)

Firmware in [`bridge/`](../../bridge). Copy `include/bridge_config.example.h`
to `bridge_config.h`, fill in DASH's MAC (Links, Device info), the key and your
home Wi-Fi names, then `cd bridge && pio run -t upload`.

| C3 pin | To |
| --- | --- |
| 20 (RX) | Pi GPIO14 (TXD) |
| 21 (TX) | Pi GPIO15 (RXD) |
| 3 | the Pi's awake GPIO23 (high while running) |
| 4 | the 5 V buck's EN (`BRIDGE_POWER_PIN`): held high while the Pi should be on. The hardware ORs it with ignition. Give EN a pull-down so it stays off while the bridge resets. |
| 10 | ignition sense (`BRIDGE_HAS_ACC 1`): a PC817 from a fused ACC wire, low with the key on |
| 3V3, GND | the always-on 3.3 V micro buck (A.T.L.A.S docs/system-map.md, "Power: lowest draw") |

A classic ESP32 dev board (ESP-WROOM-32, 30 pins, "ESP-32S", CH340 USB) runs
the same firmware: `pio run -e esp32dev -t upload`. Its pins:

| ESP32 pin (board label) | To |
| --- | --- |
| 16 (RX2) | Pi GPIO14 (TXD, header pin 8) |
| 17 (TX2) | Pi GPIO15 (RXD, header pin 10) |
| 27 (D27) | the Pi's awake GPIO |
| 25 (D25) | the 5 V buck's EN (`BRIDGE_POWER_PIN`) |
| 3V3, GND | the always-on 3.3 V micro buck |

The fob, ignition sense and clock (each on when its `BRIDGE_HAS_*` is 1):

| Part | C3 pin | Classic ESP32 |
| --- | --- | --- |
| fob lock button (PC817) | 5 | 18 (D18) |
| fob unlock button (PC817) | 6 | 19 (D19) |
| fob remote start button (PC817) | 7 | 23 (D23) |
| ACC sense (PC817 pulls it low with the key on) | 10 | 26 (D26) |
| DS3231 SDA / SCL | 0 / 1 | 21 / 22 |

Its USB chip, regulator and LED draw about 10 mA even in deep sleep, about
7 Ah a month from the truck battery. Fine while the Pi powers it; for parked
scan mode use a C3 SuperMini.

Older configs with `BRIDGE_WAKE_PIN` still build: it's used as the power pin.

- **Pi on:** relays UART lines to ESP-NOW and back, and holds EN high so the
  key going off doesn't cut the Pi.
- **Pi off:** if the last `sync` it relayed wasn't `synced`, it looks for a
  home Wi-Fi name every 10 minutes and turns the Pi on when it sees one. It
  sleeps between looks (about 10 uA) and wakes at once when the Pi turns on.
  After 10 wakes with no good sync it slows to hourly. With the Pi's LTE
  modem, it also turns the Pi on every `BRIDGE_LTE_SYNC_EVERY_H` hours (6 by
  default) while data is waiting, so small things sync over LTE without home
  Wi-Fi; truckd keeps photos and videos for home.

### The Pi's power

The bridge is the Pi's power switch; there's no Witty Pi.

| Turns the Pi on | Asks truckd to shut down (`{"m":"bridge","t":"off","why":...}` on the UART) |
| --- | --- |
| home Wi-Fi in range with data waiting | `acc`: 60 s after the ignition goes off (time for the last sync) |
| the LTE light sync, every 6 h | `lowbatt`: truckd's `pwr` frames say the reserve pack is under `BRIDGE_LOWBATT_SOC` % (15) |
| a start (Bluetooth or scheduled) while it's off, so truckd logs it and watches the run | `done`: a wake the bridge made, after its sync ends (`synced`, `partial`, `failed`, `off`) or `BRIDGE_AWAKE_MAX_MIN` (30) |
| the ignition (the key powers the 5 V buck directly too) | |

- truckd answers with `bye` and halts. Once the awake pin has been low for
  10 s, the bridge drops EN. It never drops EN while the awake pin is high.
- Ignition comes from the ACC sense pin, or, without one, from the `ign` in
  truckd's `hi` frames. With the ignition on there's no off request; if it
  comes back on after one, the request no longer stands.
- Turned on and never came up (no awake pin in 5 min): EN goes off again.
- Reserve pack low: no sync wakes until it charges. Starts still work.
- **Still up 45 min after an off request with the ignition off:** the bridge
  leaves the power on and sends an alert (`k` `power`, amber) to DASH and to
  truckd's log: "The Pi didn't shut down 45 min after being asked". Check
  truckd's log; the bridge never cuts a running Pi.

- **Remote start over Bluetooth** (with `BRIDGE_START_KEY` set): see below.
  It then wakes every 6 s and listens on Bluetooth for 1.5 s, about 5 mA on
  average instead of 10 uA (measure yours). Use a C3 board with an antenna
  connector and put the antenna on a window.

### Emergency mode

Below the 15 % shutdown, Atlas can stay reachable: the bridge turns the Pi on
for a short check-in every 30 min until the reserve pack is at 3 %.

- Turn it on from truckd (`POST /api/emergency`, which sends
  `{"m":"atlas","t":"emerg","on":1,"floor":3,"every_min":30,"awake_min":2}`
  on the UART), from the DASH phone app over Bluetooth (Power card,
  "Emergency mode over Bluetooth...", tap twice), or with the Pi off by holding
  the box button 10 s, when it's wired to the bridge (`BRIDGE_BUTTON_PIN`).
- While it's on, there's no `lowbatt` off request at 15 % and no sync wakes.
  Each check-in turns the Pi on, then asks it off with `done` after `awake_min`.
- At `floor` the bridge sends `off` `lowbatt` and stops waking the Pi.
- It ends when the truck charges Atlas: the ignition comes on, or truckd's
  `pwr` frame says `chg` 1. It's kept in RTC memory, so a power cut ends it too.
- DASH shows "EMERGENCY: reserve 9%, about 14 h left" from the `power` frame's
  `em` and `eh`.
- The Bluetooth command is signed like a remote start, with `c` `emergency`
  and `sig` the HMAC of `emergency|<nonce>|<exp>`. Status says
  `ok: emergency mode on`. `tools/atlas-sign.sh <key> 90 emergency` makes one.

### The fob

A spare key fob, programmed to the truck, wired to the bridge: one PC817
optocoupler across each of its lock, unlock and remote start buttons, driven
by a bridge pin through a 1 kΩ resistor. The bridge presses them itself, so
remote start, lock, unlock and the start schedule all work with the Pi off.
Wiring and rules: [A.T.L.A.S docs/remote-start.md](https://github.com/Wizard815/A.T.L.A.S/blob/main/docs/remote-start.md).

| From | How |
| --- | --- |
| truckd (app, DASH Fob page) | `{"m":"bridge","t":"fob","a":"start"}` on the UART; `a` is start, lock, unlock_driver or unlock_all |
| a phone near the truck | signed Bluetooth start (below) |
| the schedule | the bridge's own clock (a DS3231 keeps it right) |

- truckd sets the schedule over the UART:
  `{"m":"bridge","t":"sched","e":[[62,420,"start"]],"skip":0,"until":0,"off":[20261224]}`.
  Each entry is days (bit 0 Sunday to bit 6 Saturday; 62 is Monday to Friday),
  minutes after local midnight (420 is 7:00) and the action. Up to 8 entries;
  `skip` 1 skips the next one; `until` pauses everything until that unix time;
  `off` lists up to 4 days off. Answer: `{"m":"bridge","t":"sched","ok":1,"n":1}`.
  It's kept in flash.
- A start is refused when the ignition is on or the last start was under
  10 minutes ago. A scheduled start is also refused while a home Wi-Fi name is
  in range (the truck may be in the garage) unless `BRIDGE_HOME_IS_OUTSIDE` is 1,
  and after 3 scheduled starts that day. Lock and unlock always go through.
- Every action, done or refused, goes to truckd as
  `{"m":"bridge","t":"fob","a":"start","via":"schedule","ok":1,"msg":"done","ts":...}`,
  at once with the Pi on, or the next time it's up (the last 4).
- The schedule's times are local (`BRIDGE_TZ`). Without a DS3231 the bridge's
  clock is lost when it loses power, and the schedule waits until truckd sets
  it again.

### Remote start over Bluetooth

For the DASH phone app near the truck while the Pi is off
([A.T.L.A.S docs/remote-start.md](https://github.com/Wizard815/A.T.L.A.S/blob/main/docs/remote-start.md)).

1. The phone finds a BLE device named `Atlas` with service
   `6a7c0001-4a1e-4d4b-9a54-41544c415331` (it retries for about 10 s, because
   the bridge only listens 1.5 s at a time), asks for a 247-byte MTU, and
   subscribes to the status characteristic `6a7c0003-...`.
2. It writes to the command characteristic `6a7c0002-...`:
   `{"c":"remote_start","nonce":"<16-40 letters, digits, - or _>","exp":<unix s>,"sig":"<hex>"}`
   where `sig` is HMAC-SHA256 of `remote_start|<nonce>|<exp>` with the 32-byte
   start key, which the bridge, truckd and the app share.
3. The bridge checks the signature itself, so strangers can't start the truck
   or drain the battery. It also refuses a nonce it has seen, `exp` in the past or
   more than 120 s ahead (once truckd has set its clock), and more than one
   start a minute.
4. About 6 s later status says `ok: start done`, or `refused: <why>` (a bad
   signature or the start rules above). The bridge presses the fob
   itself; it doesn't wake the Pi. truckd gets the action in the log.

truckd hands the phone the start key at pairing (`start_key` from
`POST /api/pair`). `POST /api/start-key/rotate` makes a new one and truckd
sends it to the bridge over the UART only: `{"m":"bridge","t":"key","k":"<64 hex>"}`,
answered with `{"m":"bridge","t":"key","ok":1}`. The bridge keeps it in flash,
so it survives power loss; `BRIDGE_START_KEY` is only the first one.

### Firmware updates from truckd

truckd can send the bridge new firmware over the same UART, when Atlas is
parked at home (A.T.L.A.S
[docs/updates.md](https://github.com/Wizard815/A.T.L.A.S/blob/main/docs/updates.md)):
an `ota` frame with the size and SHA-256, then `otad` chunks of 128 bytes,
each answered with the bytes taken so far. The image goes into the spare OTA
slot, and the bridge switches only when the SHA-256 matches. It never asks
the Pi to shut down mid-update, and gives up after 30 s of silence. There's
no rollback on the ESP: if new firmware is broken, flash it by hand.
The OTA file is PlatformIO's `firmware.bin`, not the merged image at 0x0.

`tools/atlas-sign.sh <key>` prints a signed request for testing, for example
with nRF Connect on a phone.

## What goes wrong

| You see | Why | Fix |
| --- | --- | --- |
| Links: "listening on ESP-NOW and truck Wi-Fi" | nothing heard yet | Is the truck on? Is DASH on the truck Wi-Fi (status bar "Truck Wi-Fi")? |
| "Asleep, since 3 h ago" | the Pi said bye when the ignition went off | normal while parked |
| "No word since 2 min ago" | frames stopped without a bye | the Pi lost power or truckd stopped |
| "bad DASH_ATLAS_PEER_MAC" | the MAC in secrets.h doesn't parse | use `AA:BB:CC:DD:EE:FF` |
| ESP-NOW silent, MQTT fine | key or channel differ | same 16-character key both sides; DASH must be on channel 6 (on the truck Wi-Fi, or not joined to another network) |
| Codes show only an area ("Engine/transmission: emissions") | a maker-specific code DASH has no words for | have truckd send a `dtx` frame with the words |
