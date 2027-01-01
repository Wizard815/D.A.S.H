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

The bench is the simulator page plus real devices. It has two parts:

- a **USB helper** on each server you plug into (codebox, Unraid);
- a **station** in Workshop: one page with the emulated boards and whatever the
  helpers have.

A station can't reach USB itself, so the helper passes the board to it over
your network. Plug into either server and it shows on the station in a few
seconds, with its own tab.

### 1. USB helper, on each server

```sh
cd sim/agent
cp .env.example .env    # set BENCH_KEY, 12 characters or more
docker compose up -d --build
```

### 2. The station

Save these as `<Workshop data>/settings/bench.env`:

```
BENCH_KEY=<password for the station page>
BENCH_REMOTES=codebox=http://<codebox>:8091,unraid=http://<unraid>:8091
BENCH_REMOTE_KEY=<the helpers' BENCH_KEY>
```

Press **Station** in Workshop (or send `/api/runs`) with this repo's forge copy:

```json
{"repo": "<owner>/D.A.S.H", "ref": "<branch>", "build": "sim/station.Dockerfile",
 "keep": true, "hours": 336, "minutes": 30, "cpus": 2, "memory_mb": 4096,
 "network": true, "settings": "bench"}
```

Open the station's web page. The browser asks for a password: type
`BENCH_KEY` (any user name). The station ends when its hours run out (336, which is
14 days, is the most); start it again the same way.

### Using it

- **Phone:** turn on USB debugging, plug it in, and accept the question on the
  phone. You see its screen and can tap and swipe. Use a spare phone: anyone
  with a key, and any model you point at it, can see and touch everything on
  it.
- **ESP32:** press **Connect** next to its port. You get its serial log, a box
  to send lines, and a reset button. Opening a port restarts some boards.
- The bench never opens a port by itself, and refuses one that another program
  has open (shown as "In use"). To hide a port for good, such as a fan
  controller, add it to `BENCH_SKIP` in the helper's `.env`.
- A real board's display can't be read over USB. Look at the board.
- The bench does not flash boards. Disconnect first, then flash as usual.
- It uses plain `http`. Keep it on your own network.
- A model on a phone: `BOARD_KEY=<BENCH_KEY> python3 sim/model.py --url
  <station page> --board codebox-phone "..."`.

### Without Workshop

One computer can do both: `BENCH_KEY=... python3 sim/bench.py --host 0.0.0.0`
(needs `adb`, and your user in the `dialout` group).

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
| `agent/`, `station.Dockerfile` | the USB helper for a server, and the Workshop station |

`server.py` has no login. It listens on this computer only unless you pass
`--host`.
