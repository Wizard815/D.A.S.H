# Phone to watch link

The DASH phone app talks to the watch directly over Bluetooth LE. The watch is the peripheral.

| | UUID |
| --- | --- |
| Service | `6a7c0201-4a1e-4d4b-9a54-44415348aa02` |
| Phone to watch (write with response) | `6a7c0202-…` |
| Watch to phone (notify) | `6a7c0203-…` |

Pairing uses LE Secure Connections with a 6-digit code shown on the watch. The watch refuses writes
on a link that was not paired that way, and sends nothing on one. It keeps one connection.

One JSON frame per write or notification, at most 240 bytes.

| Frame | Meaning |
| --- | --- |
| `{"m":"phone","t":"time","ts":1798500000,"off":-300}` | Unix time and minutes east of UTC. Sent on every connect. |
| `{"m":"phone","t":"face","style":"dial","seconds":true,"art":true}` | Face settings, see [face.md](face.md). |
| `{"m":"phone","t":"call","state":"ring","who":"Alex"}` | `state`: `ring`, `active` or `end`. |
| `{"m":"phone","t":"msg","from":"Alex","text":"On my way"}` | A new message, cut to fit. |
| `{"m":"watch","t":"call","do":"answer"}` | `do`: `answer`, `loud` (answer on speaker), `decline` (or hang up), `speaker` (toggle). |
| `{"m":"watch","t":"bat","pct":64}` | Battery, on connect, when there is one. |
| `{"m":"watch","t":"hello"}` | The watch is listening. |

The watch never logs a frame's contents, and messages are not saved on it or on its SD card.
