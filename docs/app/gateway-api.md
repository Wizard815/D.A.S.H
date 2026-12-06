# Gateway API (v1)

The gateway is your own server on the internet (for example
`https://dash.thefellashub.com`). The DASH app uses it when it is away from the
truck and home networks: when truckd or T.I.T.A.N don't answer, it asks the
gateway instead. Nothing here is a cloud service; you run it.

In the app this is `Gateway` in `android/core/src/main/kotlin/dash/core/Gateway.kt`.
It implements the same interfaces as the local clients (`AtlasOwner`,
`TitanBoard`) plus `ReportFeed`, so a gateway can be swapped in or out.

The gateway itself is in [../../gateway/](../../gateway/README.md): one small
Go container (port 8150) that serves everything below.

## Rules

- **HTTPS only.** The app refuses an `http://` gateway.
- Every request carries `Authorization: Bearer <gateway token>`. The gateway
  checks it and answers `401 {"error":"..."}` if it's wrong.
- The gateway keeps its **own** truckd owner token and T.I.T.A.N glance
  token (pair it with truckd like a phone). The phone's tokens never go to it.
  Unpairing the gateway in truckd cuts remote access.
- Errors are JSON: `{"error":"plain words"}`. The app shows the words.
- No redirects: the app doesn't follow them, so a token never goes elsewhere.

## Endpoints

### `GET /api/v1/reports?since=<unix s>`

Recent dash-mod v1 frames (see [../mods/README.md](../mods/README.md)), as
the gateway heard them (for example from MQTT `dash/v1/#`).

```json
{"now":1764300100,"frames":[
  {"m":"atlas","t":"hi","s":41,"from":"truckd","up":120,"ign":1,"mode":"driving","ts":1764300000},
  {"m":"atlas","t":"alert","s":88,"id":"a_17","k":"cooler","lvl":2,"msg":"Cooler at 6 °C for 20 min","ts":1764300050},
  {"m":"titan","t":"sum","s":"All 12 up"}
]}
```

- Oldest first, at most 200. `since` is optional; without it, the latest
  frame of each `m`/`t`, like MQTT's retained messages.
- Each frame should carry `ts` (unix seconds) when known; the app uses it as
  "heard at". Frames up to 1024 bytes are accepted (MQTT can carry over 240).

### `GET /api/v1/atlas/fob`

truckd's `GET /api/fob`, passed through as is (status code and body).

### `POST /api/v1/atlas/fob`

Body `{"c":"lock","nonce":"<16-40>","exp":<unix s>}`, the same as truckd's
`POST /api/cmd/fob`. `c` is `lock`, `unlock_driver`, `unlock_all` or `start`.
The gateway forwards it to truckd with its own owner token and passes back
truckd's status (`202` accepted) and body. The app sends the same nonce it
tried locally, so truckd never runs a command twice.

### `POST /api/v1/atlas/tilt/level`

Level here: forwarded to truckd's `POST /api/tilt/level` with the gateway's
owner token. `200` or `204` means done. Only useful while parked on flat
ground, so the app asks first.

### `POST /api/v1/atlas/lights`

`{"ch":0,"on":1,"lvl":100}` (`lvl` only for dimmable channels): forwarded to
truckd's `POST /api/lights` with the gateway's owner token. `200` answers with
truckd's new `lights` frame; an error carries truckd's reason in `error`
("Bar stays off above 25 mph").

### `GET /api/v1/atlas/cam/<id>.jpg?w=640`

A trail cam snapshot: forwarded to truckd's `GET /api/cam/<id>.jpg`, the JPEG
passed back as is (`Content-Type: image/jpeg`). `<id>` is `[a-z0-9_-]` only;
refuse anything else. `503` while the camera hub is starting. The app asks
about every 2 s through the gateway, so keep pictures small.

### `GET /api/v1/titan/glance`

T.I.T.A.N's `GET /api/glance`, passed through as is.

## Home tools (the truck brain calls home)

The truck brain on the phone (docs/app/offline-brain.md) asks your own
servers through the app's mods first (Omi, T.I.T.A.N, FAITH, with the
phone's own tokens). When they don't answer, it asks the gateway, which holds
its own Omi, T.I.T.A.N and FAITH tokens; then the phone sends only its
gateway token.

| Tool | Gateway route | The gateway calls |
| --- | --- | --- |
| `omi_search` | `POST /api/v1/omi/ask` `{"question":"..."}` → `{"answer":"..."}` | Omi's `POST /v1/dev/user/ask` with a read-only `omi_dev_` key (your own conversations) |
| `homelab_status` | `GET /api/v1/titan/glance` (above) | T.I.T.A.N's `GET /api/glance` |
| `ask_faith` | `POST /api/v1/faith/ask` `{"text":"..."}` → `{"text":"...","needs_yes":"..."?}` | FAITH's `POST /api/chat` with **your own** FAITH client token (`fapp_...`, made for "DASH gateway"), reading the stream to its `done` text |

Rules for the gateway:

- **Read only.** When FAITH answers with a `confirm` or `approval` event, put
  its summary in `needs_yes` and read on to `done` for FAITH's own words.
  Never call `/api/chat/confirm` or `/api/approvals`: the change waits for
  your Yes in the FAITH app.
- **Only you.** Use your own FAITH and Omi tokens, never the household's or
  anyone else's. The answers go to your phone only.
- Keep answers short (the app cuts them at 700 characters anyway) and give up
  after 60 s with `504 {"error":"FAITH took too long"}`.
- Questions are at most 400 characters.

In the app, these tools are offered only when a gateway is set up, never to
the cloud model, and they say "Home isn't reachable" when the phone has no
internet (on a trip), so the model carries on with the truck tools.

## Status codes

| Code | Meaning |
| --- | --- |
| 200 / 202 | done / accepted |
| 401 | wrong gateway token |
| 502 | truckd or T.I.T.A.N didn't answer the gateway (the truck may be off or out of signal) |
| 504 | it answered too slowly |

Remote start through the gateway is still checked by truckd: nonce, `exp`
at most 30 s ahead, and its safety checks.
