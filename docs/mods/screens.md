# Screens mod (watch and truck screen)

DASH sends small live updates to two other screens: the ESP32 watch and
[S.C.R.E.E.N](https://github.com/Wizard815/S.C.R.E.E.N), the truck's dash
screen. It's view only. Nothing on either screen can lock, unlock or start
anything through DASH.

In the truck both screens can read A.T.L.A.S themselves, so this mod matters
most for what A.T.L.A.S doesn't carry: the T.I.T.A.N and FAITH lines and
DASH's battery.

## Set up

1. In `firmware/include/secrets.h`, set the Wi-Fi MAC of each screen you have:

   ```cpp
   #define DASH_WATCH_PEER_MAC "AA:BB:CC:DD:EE:FF"
   #define DASH_SCREEN_PEER_MAC ""
   ```

2. Flash DASH. Open the **Screens** tab: it shows DASH's own MAC and Wi-Fi
   channel.
3. On the screen, add DASH's MAC as an ESP-NOW peer (ESPHome: `espnow`,
   `peers`).

With both MACs empty the mod is off.

## Messages

Each is one dash-mod v1 frame (at most 240 bytes), sent by ESP-NOW unicast,
not encrypted.

| From DASH | When |
| --- | --- |
| `{"m":"atlas","t":"alert","id":..,"k":..,"lvl":..,"msg":..,"ts":..}` | at once, as Atlas sent it; `lvl` 0 means it cleared |
| `{"m":"atlas"\|"titan"\|"faith","t":"sum","s":"..","ts":..}` | when it changes, at most every 10 s |
| `{"m":"dash","t":"bat","v":3.92,"pct":71,"ts":..}` | when the percent changes, at most every 10 s |

| To DASH | Meaning |
| --- | --- |
| `{"m":"watch","t":"req"}` | send everything current again. Send it on wake. |
| `{"m":"watch","t":"bat","pct":80}` | the screen's battery; send it once a minute so DASH shows it as there |

S.C.R.E.E.N uses `"m":"screen"`. DASH drops every other frame from a
screen's MAC, so a screen can't speak for Atlas.

## FAITH line

Off by default. The radio link isn't encrypted, so anyone nearby with an
ESP32 can read the lines. Turn it on in Links, tap **Screens**.

## What goes wrong

| You see | Why | Fix |
| --- | --- | --- |
| "not heard yet" | the screen is on another Wi-Fi channel, or it doesn't have DASH's MAC | put both on the same network; check the Screens tab's channel. With several access points on different channels they may not hear each other |
| A line is missing after the screen wakes | DASH only sends changes | the screen sends `req`; repeat it if nothing comes, frames can be lost while DASH's Wi-Fi sleeps |
| No alerts away from the truck | DASH only has alerts it heard from Atlas | expected |
| "bad MAC in secrets.h" | a typo, or it's the Atlas bridge's MAC | fix it |

None of this has run on hardware yet. The watch side isn't written yet.
S.C.R.E.E.N's firmware doesn't listen for these yet, and its board isn't
bought.
