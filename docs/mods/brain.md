# Brain mod

DASH asks the truck brain on your phone directly over Bluetooth, with no Atlas
needed. The phone answers from home (Argos), its own model (Gemma 4 in Termux),
or the cloud as the emergency way out, in that order
([../app/offline-brain.md](../app/offline-brain.md)).

S.C.R.E.E.N has no Bluetooth link to the phone. It asks through Atlas:
S.C.R.E.E.N → truckd `POST /api/ask` → the DASH app → the brain
(A.T.L.A.S `docs/api.md`, "Offline brain").

```
DASH ──Bluetooth (Brain mod)──────────────┐
                                          ▼
S.C.R.E.E.N ──Wi-Fi──> truckd ──> DASH app on the phone ──> home Argos
voice satellites ─────────┘        (it picks the brain)  ──> this phone's model
                                                         ──> cloud (OpenRouter), if allowed
```

## Frames

dash-mod v1, one JSON object of at most 240 bytes each.

| Way | Frame |
| --- | --- |
| DASH → phone (notify on the reports characteristic `6a7c0102`) | `{"m":"brain","t":"ask","id":"k7","from":"dash","q":"engine temp?"}` |
| phone → DASH (write with response on `6a7c0103-4a1e-4d4b-9a54-44415348aa01`) | `{"m":"brain","t":"ans","id":"k7","p":1,"n":2,"ok":1,"x":"Coolant is 205 °F..."}` |

- `id`: DASH's own, 16 characters at most; the answer carries it back.
- A long answer comes in parts: `p` of `n`, at most 6 parts, each frame
  within 240 bytes. The last part ends with `…` if the answer was cut.
- `ok` 0: no brain could answer; `x` says why in plain words.
- The answer characteristic needs the same bonded, encrypted link as the
  reports. DASH ignores writes from a phone that isn't paired.

## Voice

- **DASH:** side button A is push-to-talk (`kPttButton`, GPIO 36). Hold it,
  speak, let go. Over Bluetooth, audio is too much for the classic ESP32 at a
  good quality, so DASH sends the recording over Wi-Fi to truckd
  (`POST /api/ask/voice`), which hands it to the phone. Away from the truck
  (DASH and the phone only), hold-to-talk on the phone itself.
- **S.C.R.E.E.N:** a mic button on the screen (press and hold), and a
  physical button wired to a free GPIO if you want one you can find without
  looking. The ESP32-S3 can also listen for a wake word on the chip later.
- **The phone:** **Hold to talk** on the Atlas page. Whisper runs on the
  phone (`whisper-server` in Termux), so the audio never leaves it.

## Firmware status

The app side is done: it answers `brain` `ask` frames and writes `ans` frames.
DASH's firmware still needs the answer characteristic, an ask screen (the
Talk screen), push-to-talk recording and the upload to truckd. Until then the
phone ignores nothing and DASH sends nothing.
