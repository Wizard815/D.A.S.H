# dash-gateway

The DASH app's gateway, an optional add-on: the one HTTPS address the phone
reaches from the road. At home the app uses its mods (truckd, T.I.T.A.N,
FAITH, Omi) directly and doesn't need it. It serves [../docs/app/gateway-api.md](../docs/app/gateway-api.md).
The phone sends only its gateway token; the gateway holds its own truckd,
T.I.T.A.N, Omi and FAITH tokens, so the phone's never leave it.

Go 1.24, standard library only, one container (port 8150).

## Why not the run gateway in T.I.T.A.N / A.U.T.O / Overseer?

That one (`/v1/runs`) lets other AIs run named ops inside one app. This one
is a front door for your phone that holds tokens those apps must not hold:
truckd's owner token (remote start), your own FAITH token and your Omi key.
T.I.T.A.N is for friends and family, and Overseer only reads.

## Routes

| Route | Calls |
| --- | --- |
| `GET /api/v1/reports?since=` | frames heard on MQTT `dash/v1/#` (kept in memory, 2000 max) |
| `GET/POST /api/v1/atlas/fob` | truckd `GET /api/fob`, `POST /api/cmd/fob` |
| `POST /api/v1/atlas/tilt/level` | truckd `POST /api/tilt/level` |
| `POST /api/v1/atlas/lights` | truckd `POST /api/lights` |
| `GET /api/v1/atlas/cam/<id>.jpg?w=` | truckd `GET /api/cam/<id>.jpg` |
| `GET /api/v1/titan/glance` | T.I.T.A.N `GET /api/glance` |
| `POST /api/v1/omi/ask` | Omi `POST /v1/dev/user/ask` (read-only `omi_dev_` key) |
| `POST /api/v1/faith/ask` | FAITH `POST /api/chat`, read to `done`; `confirm`/`approval` summaries → `needs_yes`, never confirmed |
| `GET /healthz` | no token; `ok` |

## Settings (env only)

| Variable | What |
| --- | --- |
| `DASH_GW_TOKEN` | required: the phone's gateway token, 24+ random characters (`openssl rand -hex 24`) |
| `DASH_GW_ADDR` | listen address, default `:8150` |
| `DASH_GW_TRUCKD_URL`, `DASH_GW_TRUCKD_TOKEN` | truckd (over WireGuard) and the gateway's own `atl_` owner token. Pair the gateway like a phone; unpair it in truckd to cut remote access |
| `DASH_GW_TITAN_URL`, `DASH_GW_TITAN_TOKEN` | T.I.T.A.N and its read-only glance token |
| `DASH_GW_OMI_URL`, `DASH_GW_OMI_KEY`, `DASH_GW_OMI_TZ` | Omi's API, a read-only developer key with `conversations:read` (must start `omi_dev_`), your time zone |
| `DASH_GW_FAITH_URL`, `DASH_GW_FAITH_TOKEN` | FAITH and **your own** client token for "DASH gateway" (must start `fapp_`): `POST /api/auth/client` in FAITH |
| `DASH_GW_MQTT_URL`, `_USER`, `_PASS` | the broker for reports: `tcp://mosquitto:1883` or `mqtts://host:8883` |

Each service is optional. A route whose service isn't set answers
`503 {"error":"The gateway has no ... set up"}`.

## Run

```sh
cp compose.example.yml compose.yml   # tokens go in .env
docker compose up -d --build
curl -H "Authorization: Bearer $DASH_GW_TOKEN" https://dash.<your-domain>/api/v1/titan/glance
```

Put it behind your reverse proxy with HTTPS; the app refuses `http://`.

## What goes wrong

- **401 on every call:** the phone's token doesn't match `DASH_GW_TOKEN`.
  A wrong answer waits 200 ms, to slow guessing.
- **502 "refused the gateway's token":** the gateway's token at truckd,
  T.I.T.A.N, Omi or FAITH is wrong or was revoked. Not the phone's fault.
- **502 "didn't answer":** truckd is off or out of signal, or a home app is down.
- **504 "FAITH took too long":** FAITH gets 60 s, others 15 s (Omi 60 s).
- **Reports empty after a restart** until MQTT sends its retained frames.
  The gateway keeps frames in memory only.
- **FAITH asks for a Yes:** the answer carries `needs_yes`; say Yes in the
  FAITH app. The gateway never calls `/api/chat/confirm` or `/api/approvals`.
- It never follows a redirect, so a token can't be sent somewhere else.

## Test

```sh
cd gateway && go test ./...
```

Fakes only: truckd, T.I.T.A.N, Omi, FAITH and an MQTT broker are stand-ins.
