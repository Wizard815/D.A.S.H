# Offline truck brain

On a car ride with no internet, your phone answers the truck's questions with
its own small model. Questions come from DASH, the S.C.R.E.E.N dash screen and
voice. Atlas's Pi 3B is too weak to run a model, so the phone does it.

```
DASH / S.C.R.E.E.N / voice ──> truckd (Pi) ──> home FAITH/Argos   when home answers
                                   │
                                   └──> this phone's model          when it doesn't
                                         (DASH app ⇄ Termux llama-server)
```

- **The phone picks the brain.** truckd hands questions to the DASH app while
  it's polling, and the app tries **home (Argos)**, then **this phone's model**,
  then **the cloud** (OpenRouter or any OpenAI-style API over 4G) if you
  allowed it. Without the phone, truckd asks home itself (A.T.L.A.S
  `docs/api.md`, "Offline brain").
- **DASH can also ask directly** over Bluetooth with the Brain mod
  ([../mods/brain.md](../mods/brain.md)). S.C.R.E.E.N asks through Atlas.
- **The phone dials out.** The DASH app long-polls truckd for questions and posts
  the answers back, so nothing on the phone listens on the truck network.
- **Built for a small model.** A short prompt, six read-only tools, the last six
  messages and three tool rounds (`android/core/.../Brain.kt`).
- **It can only look.** The tools read what DASH and truckd report: gauges and
  tilt, engine codes, position, weather, Atlas's alerts, power and sync, and the
  fob module's status. Mods add their own read tools once they've been heard:
  Power (`power_status`), Lights (`lights_status`), Mesh (`mesh_friends`), so a
  small model only sees the tools for what your truck has. Lock, unlock and start stay buttons on the Fob page.
- **It can call home, read only, through the mods.** `omi_search` (your Omi
  conversations, Omi mod), `homelab_status` (T.I.T.A.N mod) and `ask_faith`
  (FAITH mod, as you; a change waits for your Yes in the FAITH app). Each
  tool is offered only when its mod is set up in Settings (Omi: address and a
  read-only `omi_dev_` key; FAITH: your own `fapp_` token) or a gateway is.
  The mods are asked first; when they don't answer (you're away from home)
  and a gateway is set, the gateway asks for you with its own tokens
  ([gateway-api.md](gateway-api.md), "Home tools"). The gateway is optional.
  The cloud model never gets these tools, and with no way home they answer
  "Home isn't reachable". No family data.

## Set it up (once)

1. Install **Termux** from F-Droid or its GitHub releases, then the model and
   Whisper as in Omi's guide (`omi-local/omi-host/PHONE-LLM.md`, steps 1 to 4).
   Use **Gemma 4 E4B** (`unsloth/gemma-4-E4B-it-GGUF`, Q4_K_M, 5.0 GB) on a
   phone with 12 GB of RAM or more, or **Gemma 4 E2B** (3.1 GB) on a smaller one.
   Omi, DASH and FAITH share this one model.
2. Save this as `~/bin/phone-ai.sh` in Termux and run `chmod +x ~/bin/phone-ai.sh`:

   ```sh
   #!/data/data/com.termux/files/usr/bin/sh
   # The phone's model (8081) and Whisper (8080). Args: start (default) | stop.
   MODEL="$HOME/models/gemma-4-E4B-it-Q4_K_M.gguf"   # or gemma-4-E2B-it-Q4_K_M.gguf
   THREADS=4
   if [ "$1" = "stop" ]; then
     pkill llama-server; pkill whisper-server; termux-wake-unlock; exit 0
   fi
   mkdir -p "$HOME/logs"
   termux-wake-lock
   pgrep -f llama-server >/dev/null || nohup llama-server -m "$MODEL" \
     --host 127.0.0.1 --port 8081 -c 4096 -t "$THREADS" \
     --jinja --reasoning-budget 0 --api-key "$(cat "$HOME/.llama-key")" \
     > "$HOME/logs/llama-server.log" 2>&1 &
   pgrep -f whisper-server >/dev/null || nohup whisper-server \
     -m "$HOME/models/ggml-base.en.bin" --host 127.0.0.1 --port 8080 -t "$THREADS" \
     > "$HOME/logs/whisper-server.log" 2>&1 &
   ```

3. Let other apps start it: add `allow-external-apps = true` to
   `~/.termux/termux.properties`, then run `termux-reload-settings`.
4. In the DASH app, open **Settings → Offline truck brain**:
   - tap **Allow DASH to run commands in Termux** and say yes (and yes to
     notifications, so you can see it's on);
   - paste the key from `cat ~/.llama-key`;
   - switch on **Answer the truck from this phone** and tap **Save**.
5. Set Termux's battery use to **Unrestricted**, and do the same for DASH.

## Brain sources

**Settings → Truck brain sources.** Tried in this order; a source that isn't
set up, or doesn't answer at all, is skipped.

| Source | Address | Notes |
| --- | --- | --- |
| Home (Argos) | `http://argos.lan:8080/v1`, or your gateway's address | the big models; on home Wi-Fi, or over 4G if you expose Argos (with a key) |
| This phone | `http://127.0.0.1:8081/v1` | Gemma 4 in Termux; no data used; the lean loop |
| Cloud | `https://openrouter.ai/api/v1` | off by default; https only; uses 4G data and costs money. A model id such as `google/gemma-4-26b-a4b-it` |

The cloud doesn't see where the truck is (the position and mesh tools are left
out) unless you switch on **Let the cloud see where the truck is**.

## Speaking

- **Hold to talk** on the Atlas page records with the phone's mic while you
  hold it (15 s at most), and `whisper-server` in Termux turns it into words.
  The audio stays on the phone. The first time, Android asks for the mic.
- Spoken questions from DASH and S.C.R.E.E.N come through truckd as
  recordings; the phone transcribes them the same way and sends back what it
  heard with the answer.

## What happens on a ride

- A notification, "Offline truck brain", shows while it's on.
- When the phone can reach truckd (it's on the truck's Wi-Fi), DASH starts the
  model in Termux. Loading takes 10 to 30 seconds.
- Questions from the truck are answered from then on. You can also ask on the
  Atlas page (**Ask the truck**), which works even without truckd.
- After 10 minutes without truckd, DASH stops the model again (only if DASH
  started it), so it doesn't drain the battery at home.

## What goes wrong

- **"Termux refused"**: `allow-external-apps = true` is missing, or Termux
  wasn't restarted after adding it.
- **"The phone's model isn't running"**: the script path is wrong, the model
  file name in the script doesn't match, or Android killed Termux. Read
  `~/logs/llama-server.log`. On Android 12 and newer, turn off the phantom
  process killer (Omi's guide, step 5).
- **"The phone's model refused the key"**: the key in Settings doesn't match
  `~/.llama-key`.
- **Answers about readings are empty**: the tools read what DASH reports over
  Bluetooth. Keep DASH paired and in range.
- **Slow first answer**: a phone reads a prompt at about 50 to 500 tokens a
  second. The lean prompt keeps this to a few seconds; a long question history
  makes it slower.
- **Hot phone**: a 4B model on the CPU heats a phone in minutes. Use E2B, or stop
  the model when you don't need it.
