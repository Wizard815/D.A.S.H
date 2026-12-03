# More Atlas mods: Power, Lights, Cams, Mesh, Water

Five mods that ride on the Atlas link. Each has its own screen, Home card and
On/Off switch in **Links**, and a build flag (`DASH_MOD_POWER`,
`DASH_MOD_LIGHTS`, `DASH_MOD_CAMS`, `DASH_MOD_MESH`, `DASH_MOD_WATER`, all `1` by default). They
only build when `DASH_MOD_ATLAS=1`, and they need no setup of their own: they
use the Atlas mod's link (ESP-NOW or MQTT) for frames, and its truckd URL and
`DASH_ATLAS_OWNER_TOKEN` for anything that changes something or sends a
picture. The hardware for each is in
[A.T.L.A.S docs/mods.md](https://github.com/Wizard815/A.T.L.A.S/blob/main/docs/mods.md).

With more than two mods that have a screen, they share the **Mods** tab, which
pages ("More 1/2") when the list is longer than the screen. Links pages the
same way.

## Power

Which supply runs Atlas, and how the house battery is doing.

| Supply | When |
| --- | --- |
| Truck | only while the engine runs, so the starter battery is never drained |
| House | the external battery (a 12 V pack with its own ESP monitor, or a power station like a Jackery with solar) whenever it's plugged in and the engine is off |
| Reserve | Atlas's own small pack: only to finish a sync and shut down cleanly |

The screen has three cards (Truck, House, Reserve) with volts, percent and an
"In use" tag. The Home card says it in one line: `Jackery 82%, solar 45 W,
31 h left`, or `Reserve pack 40%: shutting down soon`, which counts as needing
a look.

In emergency mode (`em` 1) it says `EMERGENCY: reserve 9%, about 14 h left`
in red. How it works and how to turn it on: [atlas.md](atlas.md), "Emergency
mode".

## Lights

Up to 8 channels from the light module (light bar, ditch, rock and amber
lights): a 2 × 4 grid of toggles. Tap a dimmable channel and a **Dim** row
(25, 50, 75, 100 %) appears for it. A tap sends `POST /api/lights` to truckd
with the owner token; DASH shows truckd's answer, so the screen always matches
what the lights really did.

truckd keeps the rules, not DASH: the light bar stays off above road speed, and
everything turns off a while after the truck is parked. When it refuses, DASH
shows its reason in words ("Bar stays off above 25 mph").

## Cams

The trail cams (front bumper, under the diff, rockers) on the camera hub. Open
the screen and DASH fetches `GET /api/cam/<id>.jpg?w=320` over and over, about
3 to 6 pictures a second on the truck Wi-Fi. The buttons along the top pick a
camera; tap the picture to pause. Pictures never go over ESP-NOW: it's too
slow, and frames aren't for pictures.

DASH borrows 40 KB for the picture only while the screen is open.

## Mesh

Where your Meshtastic friends last pinged from. Atlas's own Meshtastic radio
hears their positions and sends one `node` frame per node; DASH keeps the 16
newest.

- **List**: name, distance and direction from the truck (`2.8 km NW`, or miles
  with the Atlas Units setting), how long ago, battery and hops. The dot is
  green under 15 minutes, amber under 2 hours, grey after.
- **Map**: offline map tiles from DASH's SD card with the truck and the
  nodes. `-` and `+` zoom, **Centre** goes back to the truck, tapping a node
  shows its name and age.
- **Get maps**: copies the tile pack that covers where the truck is from Atlas
  to the SD card (`GET /api/maps`, then `/api/maps/<name>.tar`, owner token).
  Tiles land in `/maps/<z>/<x>/<y>.jpg`, 256 px baseline JPEG. A state at zoom
  8 to 14 is a few hundred MB; do it on the truck Wi-Fi while parked.

## Water

How much water is left in each tank (up to 4), its temperature and roughly how
many days it lasts. The Home card names the tank that needs a look first: one
that may freeze (1 °C / 34 °F or colder), then one at 20 % or less. Otherwise
it reads `Camp 3.6 gal (72%), about 2 days`.

The kit, for a 5 gal bucket or jug (about $15 to $25):

| Part | For | About |
| --- | --- | --- |
| ESP32-C3 SuperMini | reads the sensors, sends to Atlas | $4 |
| A bathroom-scale load cell set (4 × 50 kg half bridges) + HX711, under a plywood disc | the weight is the water: 1 L = 1 kg, nothing in the water | $8 |
| DS18B20 waterproof probe, taped to the outside low on the bucket | freeze warning | $3 |
| Or, for a fixed tank: 4 non-contact XKC-Y25 level switches on the outside wall | 25 % steps | $3 each |
| 18650 cell + TP4056, or 5 V from the truck | power; it sleeps between readings | $5 |

- It reads once a minute and sends over ESP-NOW to the bridge (or MQTT on the
  truck Wi-Fi). truckd keeps the history, works out days left from the last
  day's use, and sends the `water` frame.
- Tare it once with the empty bucket (Atlas web page, Mods, Water, "Empty
  now") and set the capacity in litres.
- What goes wrong: a scale on uneven ground reads light, so put the disc on
  something flat. Ultrasonic sensors (JSN-SR04T) don't work in a bucket: they
  can't see closer than about 20 cm.

## Frames

Added to [atlas-protocol.md](atlas-protocol.md), "More mods":

```json
{"m":"atlas","t":"power","src":"house","run":0,"tv":12.4,"hv":12.9,"hsoc":82,"hin":45,"hout":18,"hh":31,"hn":"Jackery","rv":13.2,"rsoc":96,"w":0}
{"m":"atlas","t":"lights","n":["Bar","Ditch","Rock","Amber"],"on":[1,0,1,0],"lvl":[null,null,60,0],"lock":"Bar off above 25 mph"}
{"m":"atlas","t":"cams","c":[["front","Front"],["under","Under"]]}
{"m":"atlas","t":"water","n":["Camp","Grey"],"l":[13.6,4],"cap":[18.9,20],"c":[3.1,null],"dl":[2.4,null],"w":0}
{"m":"atlas","t":"node","id":"!a1b2c3d4","n":"Jess","lat":38.91,"lon":-106.98,"at":1764214000,"snr":6.5,"bat":71,"hops":1}
```

The phone gets `power` and `water` (each at most every 10 s), `lights` and `node` over
Bluetooth too ([../ble-reports.md](../ble-reports.md)).

## What goes wrong

- **"No word from Atlas"** on all four: they live on the Atlas link. Fix Atlas
  first ([atlas.md](atlas.md)).
- **Cams says "Cameras need the owner token"**, or Lights and Get maps do
  nothing: set `DASH_ATLAS_OWNER_TOKEN` and the truckd URL in the Atlas
  settings.
- **"Join the truck Wi-Fi to watch the cameras"**: over ESP-NOW alone DASH
  can't reach truckd, so lights, cams and maps need the truck Wi-Fi.
- **Cams stays on "Asking Front..."**: truckd turns the camera hub on when the
  screen opens; the first picture takes about 10 s.
- **"Picture too big"**: the hub sent more than 40 KB; truckd must scale it
  (`w=320`).
- **The map is grey squares**: no tiles for that place or zoom on the SD card.
  Tap **Get maps** on the truck Wi-Fi, or copy a pack to `/maps` from a
  computer.
- **"Atlas has no map packs yet"**: make one at home (A.T.L.A.S docs/mods.md,
  Offline maps). When no pack covers the truck, DASH takes the first one.
- **A friend is missing**: they only show once their node sends a position,
  and positions at 0,0 (no GPS fix) are skipped.
- **The House card is empty with the Jackery plugged in**: Atlas only counts
  the house battery as connected above 1 V or with a percent from its monitor.
  Check the monitor's wiring to Atlas.

## Next ideas (not built)

- **Camp panel**: a guest screen for friends at camp, so nobody needs your
  DASH or phone. First as a page truckd serves at `http://atlas.local/camp`
  (any old phone or tablet on a stand, kiosk mode), later as an ESP32-S3
  touchscreen running DASH's `dash_core`. Guests see camp, weather, water,
  music and the movie; it has no truck controls and no owner token.
- **Music**: the Pi plays music from the SSD (mpd) to a Bluetooth speaker
  through a USB Bluetooth adapter (the built-in radio is busy with Wi-Fi).
  Spotify Connect (librespot) works on the Pi with Premium and internet.
  Spotify's offline downloads only play in the Spotify app, so on the trail
  those play from a phone. DASH, S.C.R.E.E.N and the camp panel get play,
  pause and skip.
