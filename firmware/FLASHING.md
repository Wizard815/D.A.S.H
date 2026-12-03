# Flash DASH onto the Freenove 4.0" board

For the Freenove ESP32 Display 4.0" (ESP32-WROOM-32E N4, 4 MB flash,
ST7796 320 × 480 touchscreen, microSD slot). You don't need to build anything.

## 1. Get the file

`dash-freenove40.bin` is one file holding the bootloader, partition table and
DASH. Download it from the newest green **firmware** run on GitHub (Actions >
firmware > Artifacts), or make it yourself with `tools/dash-flash-bin.sh`.

## 2. Flash it

**From the browser (Chrome or Edge, nothing to install):**

1. Plug the board's USB-C into the computer.
2. Open https://espressif.github.io/esptool-js/ and click **Connect**. Pick the
   USB serial port (often "USB-SERIAL CH340").
3. Set **Flash Address** to `0x0`, choose `dash-freenove40.bin`, and click
   **Program**. It takes about a minute.
4. Press the board's reset button (EN/RST).

**From a computer with Python:**

```bash
pip install esptool
esptool.py --chip esp32 --baud 460800 write_flash 0x0 dash-freenove40.bin
```

The first time you can also wipe old firmware with `esptool.py erase_flash` first.

## 3. The SD card

Use FAT32 (cards up to 32 GB format that way by default).

| On the card | What |
| --- | --- |
| `dash.cfg` | your Wi-Fi, truck Wi-Fi and time zone (copy [dash.cfg.example](dash.cfg.example)) |
| `share/` | the files DASH shows and shares; DASH makes it |
| `.dash-atlas-synced` | DASH's note of what it copied to the Truck Share |

Put the card in before turning DASH on: it reads `dash.cfg` once at start.
Only `share/` is ever served on the DASH-Share Wi-Fi, so `dash.cfg` stays private.

## What lives in the ESP32's flash

The firmware itself, plus settings DASH saves: touch calibration and which
links and mods are on. Flashing a new build keeps them. `erase_flash` clears
them, and touch calibration runs again.

## First start

1. DASH asks you to tap the corners to calibrate the touchscreen.
2. Home shows "joining Wi-Fi". With a good `dash.cfg` it says "on Wi-Fi" within
   about 15 s; the clock appears once the time server answers.
3. Open the serial monitor (115200) to see what it's doing. For example,
   `dash.cfg: Wi-Fi "your-network"` means it read the card.

## What the prebuilt file can't do yet

FAITH, T.I.T.A.N, Home Assistant and the Atlas tokens still come from
`include/secrets.h` at build time. For those, build it yourself:

```bash
pip install platformio==6.1.18
cd firmware
cp include/secrets.example.h include/secrets.h   # fill in what you use
pio run -t upload && pio device monitor
```

## What goes wrong

| You see | Why | Fix |
| --- | --- | --- |
| The browser lists no port | no USB driver, or a charge-only cable | Install the CH340 driver; try another cable |
| "Failed to connect" | the board didn't enter download mode | Hold BOOT, tap EN/RST, let go of BOOT, then Connect |
| White or black screen after flashing | not this board, or flashed at the wrong address | Check the board is the Freenove 4.0"; flash again at `0x0` |
| "can't join Wi-Fi: check dash.cfg" | wrong name or password, or the card wasn't read | Check `dash.cfg` (no quotes, 2.4 GHz network) and the serial log |
| Touch is off | calibration was poor | Hold BOOT while turning DASH on to calibrate again |
