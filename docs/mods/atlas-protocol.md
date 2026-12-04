# Atlas protocol (dash-mod v1)

How Atlas (truckd on the truck's Pi) and DASH talk. Agreed with the truck
homelab design. The general frame rules are in [README.md](README.md): one
JSON object, at most 240 bytes, `"m":"atlas"`, metric, missing means unknown.

## Paths

| Path | Notes |
| --- | --- |
| MQTT on the truck Wi-Fi | truckd publishes each frame retained to `dash/v1/atlas/<t>`; `dtx` goes to `dash/v1/atlas/dtx/<code>`. DASH publishes to `dash/v1/atlas/dash`. Mosquitto runs on the Pi. |
| ESP-NOW | through the Atlas bridge (ESP32-C3 on the Pi's UART) or any ESP peer. Channel 6: the truck AP is pinned there in hostapd. |
| UART Pi to bridge | one frame per line, 115200 8N1, `/dev/ttyAMA0` with `dtoverlay=miniuart-bt` |

## From Atlas

| `t` | Fields | When |
| --- | --- | --- |
| `hi` | `from` ("truckd"), `up` seconds, `ign` 0/1, `mode` driving / share / sync, `ts` | every 10 s |
| `bye` | `why` (ign_off, ...) | right before the Pi powers off. DASH shows "Asleep" instead of "no word". |
| `obd` | `ect` `iat` `oil` `atf` (deg C), `v` volts, `rpm`, `kph`, `fuel` %, `l100` and `l100a` (L/100 km now and trip average), `rng` km | every 2 s while driving |
| `dtc` | `mil` 0/1, `codes` up to 8, like `"P0420"`. An empty list means cleared. | on change and every 60 s |
| `dtx` | `c` code, `d` plain words up to 100 characters | optional, once per code. Without it DASH uses its own table for common codes, then the code's area. |
| `sync` | `st` waiting / syncing / synced / partial (light sync over LTE; photos and videos wait for home Wi-Fi) / failed / off, `q` records waiting, `last` unix time of the last good sync, `via`, `err` | on change |
| `wx` | `c`, `rh` %, `hpa`, `txt`, `hi`, `lo` | every few minutes |
| `pwr` | `v`, `soc` % of the Pi's own battery, `src` the live source: `truck`, `overland` (the overland solar battery) or `reserve` | every minute |
| `gps` | `lat`, `lon`, `kph`, `hdg` | every 5 s while moving |
| `att` | `p` pitch in degrees (nose up +), `r` roll in degrees (leaning right +), `g` lateral g for the slip ball (+ swings it right), `w` warning 0, 2 (amber) or 3 (red). See A.T.L.A.S `docs/tilt.md`. | 10 times a second while driving |
| `alert` | `id` (e.g. `a_123`), `k` cooler / cam / theft / lowbatt / tilt / power (from the bridge: the Pi didn't shut down when asked), `lvl` 1 info, 2 warning, 3 urgent (0 clears that `id`), `msg` plain words, `snap` 1 when a camera snapshot is waiting in the phone app | when it happens; again with `lvl` 0 when it's over |
| `cmd` | `id` (the request's nonce), `what` (e.g. "start"), `ok` 0/1, `msg` plain words | after an owner command (remote start) sent over truckd's HTTP API, so every screen sees it happened |

Examples:

```json
{"m":"atlas","t":"hi","s":41,"from":"truckd","up":120,"ign":1,"mode":"driving","ts":1764214000}
{"m":"atlas","t":"obd","s":42,"ect":92,"iat":31,"oil":101,"atf":85,"v":14.1,"rpm":1800,"kph":96,"fuel":62,"l100":13.2,"l100a":12.8,"rng":402}
{"m":"atlas","t":"dtc","s":43,"mil":1,"codes":["P0420","P0171"]}
{"m":"atlas","t":"sync","s":44,"st":"waiting","q":37,"last":1764200000,"via":"home wifi","err":""}
{"m":"atlas","t":"bye","s":45,"why":"ign_off"}
```

## More mods

For Power, Lights, Cams, Mesh and Water ([atlas-more.md](atlas-more.md)). DASH's
Atlas mod hands these to them.

| `t` | Fields | When |
| --- | --- | --- |
| `power` | `src` the supply running Atlas now: `truck` (engine running only), `house` (the external battery or power station) or `reserve` (Atlas's own pack, to shut down); `run` 0/1 engine; `tv` truck volts; `hv` house volts (left out with nothing plugged in); `hsoc` house %; `hin` / `hout` house watts in (solar, charger) and out; `hh` hours left; `hn` its name (up to 16); `rv`, `rsoc` reserve; `w` 0, 2 or 3; `em` 1 in emergency mode, with `eh` its hours left | every 10 s and on change |
| `lights` | `n` names (up to 8), `on` 0/1 each, `lvl` 0 to 100 each, or `null` for on/off-only channels; `lock` why a channel is held off, in words | on change |
| `cams` | `c` list of `[id, name]`; ids are `[a-z0-9_-]` | when cameras come and go |
| `water` | up to 4 tanks: `n` names (up to 12), `l` litres, `cap` capacity in litres, `c` °C or `null`, `dl` days left at the last day's use or `null`; `w` 0, 2 or 3 | every minute and on change |
| `node` | one Meshtastic node: `id`, `n` name (up to 24), `lat`, `lon`, `at` unix time of that position, `snr`, `bat` %, `hops` | when a position is heard; all known nodes after `req` |

`pwr` stays as it was (the Pi's own supply line on the Atlas screen); `power`
is the fuller picture.

Over truckd's HTTP API with the owner token:

| Call | Does |
| --- | --- |
| `POST /api/lights {"ch":0,"on":1,"lvl":100}` | sets a channel; answers with the new `lights` frame, or an error status with the reason in words |
| `GET /api/cam/<id>.jpg?w=320` | a baseline JPEG, at most 320 x 240 and 40 KB |
| `GET /api/maps` | `[{"name","bytes","bbox":[w,s,e,n],"z":[min,max]}]` |
| `GET /api/maps/<name>.tar` | the pack: `maps/<z>/<x>/<y>.jpg`, 256 px tiles |

## From DASH

| `t` | Meaning |
| --- | --- |
| `req` | send everything now. DASH sends it on connect, when its Atlas screen opens, and every minute over ESP-NOW while it hears nothing. |

## For the bridge itself (`"m":"bridge"`, UART only)

| `t` | Meaning |
| --- | --- |
| `ping` / `pong` | the bridge answers with its MAC |
| `need` | `sync` 1 or 0: whether data is waiting. The bridge also reads every `sync` frame it relays. |
| `hi` | the bridge says its MAC when it starts |
| `fob` | truckd to bridge: press now (`a` start, lock, unlock_driver, unlock_all). Bridge to truckd: what it did (`a`, `via` app / ble / schedule, `ok`, `msg`, `ts`) |
| `sched` | truckd to bridge: the start schedule (`e`, `skip`, `until`, `off`); answered with `ok` and `n`. See [atlas.md](atlas.md), "The fob" |
| `off` | bridge to truckd: please shut down. `why` is `acc` (ignition off 60 s), `lowbatt` (reserve pack under `BRIDGE_LOWBATT_SOC`, or at the floor in emergency mode) or `done` (a wake the bridge made is over). truckd answers with `bye` and halts; the bridge cuts the 5 V buck 10 s after the awake pin drops. |
| `emerg` | truckd to bridge: emergency mode `on` 1 or 0, `floor` % (3), `every_min` (30), `awake_min` (2). The bridge answers with `on`, `floor` and `every_min` as it keeps them. See [atlas.md](atlas.md), "Emergency mode" |

## Owner tools (not on these frames)

Pairing, status, the share mode (`POST /api/share/mode`), the share QR
(`GET /api/share/qr`, which also returns an owner login link) and remote start
go over truckd's HTTP API with an owner key, from the DASH phone app's Atlas
mod: see
[A.T.L.A.S docs/api.md](https://github.com/Wizard815/A.T.L.A.S/blob/main/docs/api.md).

The Truck Share files are served by copyparty at `http://atlas.local:3923`,
not truckd. The Atlas mod logs in with the owner account and uses copyparty's
own HTTP API to list, download with Range, show thumbnails, upload (resumable),
delete, move and hide files. Guests can read `/`, read and write `/drop`, and
can't see `/private`; unpost is off. See
[A.T.L.A.S docs/share.md](https://github.com/Wizard815/A.T.L.A.S/blob/main/docs/share.md).
Remote start carries a nonce and expires in 30 s or less; its result comes
back as a `cmd` frame.

## Rules

- DASH itself is read-only. Commands go over HTTP with the owner key, never
  as frames, so a spoofed ESP-NOW frame can't start the truck.
- Over 240 bytes: the bridge drops it; MQTT still delivers it.

## Alerts on DASH

DASH shows the newest alert on the Atlas Home card (`Theft: Ignition on, no
owner nearby`) and in the Atlas header, and signals it on its light and
vibration motor until you open the Atlas tab, which counts as seen. The same
`id` sent again doesn't buzz again; a new `id` or a higher level does.

| `lvl` | Light | Motor | Again |
| --- | --- | --- | --- |
| 1 info (lid closed again, back on truck power) | blue, steady | one short buzz | no |
| 2 warning (cooler over 4 °C, camp cam motion, low battery) | amber, slow blink | two buzzes | every 5 min until seen |
| 3 urgent (theft: ignition on with no owner, towed, box opened; food warm for hours; tilt past the red limit) | red, fast blink | three long buzzes | every 30 s until seen |

Example: `{"m":"atlas","t":"alert","s":88,"id":"a_17","k":"cooler","lvl":2,"msg":"Cooler at 6 °C for 20 min","ts":1764300000}`.
The motor needs the MCP23017 fitted (`DASH_HAS_EXPANDER=1`); without it DASH
uses the light alone. Snapshots stay in the phone app: DASH only says one is
waiting.
