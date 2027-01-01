# Simulator

Run D.A.S.H, the watch screens or a small Arduino sketch on a computer. A web
page shows the screen and the serial log. You click to tap.

It compiles the **real source** for the computer and stands in for the chip.
It is not a chip emulator: it does not run the ESP32 binary.

## Run it

Needs `g++`, `make`, `python3` and cJSON (`libcjson-dev`).

```sh
cd sim
make deps          # once: fetches the libraries the firmware pins
make run           # D.A.S.H and the watch on http://127.0.0.1:8090
make sketch SKETCH=examples/blink/blink.ino   # one sketch instead
make test
```

## In Workshop

```sh
export WORKSHOP_URL=http://<server>:8175 WORKSHOP_KEY=<key>
python3 sim/workshop.py                        # D.A.S.H and the watch
python3 sim/workshop.py --sketch my.ino        # one sketch
```

It prints an address. Log in to Workshop first, then open the address. The
key's limits need `workspaces=1` or more, `ports=on`, `cpus=2`,
`memory_mb=2048`, and `network=on` for the build.

To keep the network off, build the tools image once and put it where
Workshop's Docker can pull it: `docker build -t dash-sim-tools sim/`, then
add `--image <that image> --offline`.

## The bench: a real ESP32 or Android phone

Run this on the computer the USB cables go into (Linux), not in Workshop.

```sh
sudo apt install adb
sudo usermod -aG dialout $USER     # once, then log in again
BENCH_KEY=<12 characters or more> python3 sim/bench.py --host 0.0.0.0
```

Open `http://<that computer>:8091`. The browser asks for a password: type
`BENCH_KEY` (any user name). Without `BENCH_KEY`, the bench prints a new
password each start.

- The emulated boards show if they are built (`make deps`, `make`). The real
  ones get their own tabs when they appear.
- **Phone:** turn on USB debugging, plug it in, and accept the question on the
  phone. You see its screen and can tap and swipe. Use a spare phone: anyone
  with the password, and any model you point at it, can see and touch
  everything on it. A running Android emulator shows up the same way when no
  phone is plugged in.
- **ESP32:** press **Connect** next to its port. The bench never opens a port
  by itself, because a server can have boards that do other jobs (such as a fan
  controller). `--serial /dev/serial/by-id/...` connects one port every time.
  You get its serial log, a box to send lines, and a reset button. Opening a
  port restarts some boards.
- A real board's display can't be read over USB. Look at the board.
- The bench does not flash boards. Disconnect first, then flash as usual.
- It uses plain `http`. Keep it on your own network.
- A model on the phone: `BOARD_KEY=<BENCH_KEY> python3 sim/model.py --url
  http://127.0.0.1:8091 --board phone "..."`.

## Write a sketch for it

- ESP32 Arduino with a 320 x 480 TFT_eSPI screen. `Serial` output and pin
  changes show in the log.
- Declare a function before you use it. The Arduino IDE does this for you;
  this does not.
- Keep `loop()` short. After 5 seconds without a `delay()` or a return, the
  board restarts.
- Touch uses TFT_eSPI's built-in calibration. A sketch that calls `setTouch()`
  reads taps in the wrong place.
- Only TFT_eSPI is linked. Another library needs a line in the Makefile.

## A model on the same board

`model.py` sends the screen to a vision model (any OpenAI-compatible server,
such as Argos) and does what it answers. It can only tap, hold and swipe.

```sh
MODEL_URL=http://<argos>/v1 MODEL=<a model that takes pictures> \
  python3 model.py --watch      # answers the page's "Ask the model" box
```

Behind Workshop, add `--url <the printed address>` and `BOARD_KEY=<key>`.

## What it cannot show

- Real Wi-Fi, Bluetooth, ESP-NOW, SD card speed, battery or power. These are
  stand-ins: the page types the frames in.
- Timing, memory limits, stack overflows and crashes that only the chip has.
  A sketch that works here can still run out of memory on the board.
- The watch's launcher and apps. Only its face, pairing, call and message
  screens are built.
- AVR boards (Uno, Nano). Plain code may run, but registers will not.

So flash the real board before you trust a change.

## Where things are

| Path | What |
|---|---|
| `dash/host.cpp`, `dash/shim/` | the stand-in ESP32: display, touch, Wi-Fi, SD |
| `dash/fixtures/` | made-up replies for FAITH, T.I.T.A.N and Home Assistant |
| `watch/` | the stand-in watch |
| `server.py`, `page.html` | the web page |
| `bench.py` | the same page with real boards and phones |

`server.py` has no login. It listens on this computer only unless you pass
`--host`.
