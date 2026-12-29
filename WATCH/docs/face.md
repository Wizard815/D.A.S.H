# Watch face settings

One JSON object, at most 240 bytes (one DASH frame). Fields left out keep their value.
Unknown fields are ignored; a wrong type or value rejects the whole message.

| Field | Values | Default |
| --- | --- | --- |
| `style` | `"dark"`, `"white"`, `"dial"` | `"dark"` |
| `seconds` | true, false | true |
| `art` | true, false: the drawing on the dark and white faces | true |

The watch stores it and applies it with `watch_face_set_config()`. The DASH phone app's Watch screen
sends it over [the link](link.md) in a frame with `"m":"phone","t":"face"`.
