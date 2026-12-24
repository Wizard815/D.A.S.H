# Handoff: D.A.S.H

For any model or person picking this repo up without the earlier chats. Written 2026-12-24. Code and docs in this repo win over this page when they differ.

The handheld and phone app for the truck and the house.

## Read first
- `README.md`, `docs/`, `docs/mods/atlas-protocol.md`, `firmware/FLASHING.md`.
- Handoff share: `memory/truck-and-dash.md`.

## Where things stand
- Home screen widgets merged (PR 7).
- Little of it has run on real hardware or a phone.

## Next steps
- Flash the board and try the app on a real phone, then fix what breaks.
- The board side of the voice/brain link isn't written yet.

## Build and check
- App: `./gradlew testDebugUnitTest`. Gateway: `cd gateway && go test ./...`.

## Don't
- Don't change the app's signing key.
- Don't let the cloud model use home tools.
- Don't put addresses, hostnames, logins, people's names or keys in this repo. Secrets live in environment files on the servers; docs name the variable only.
- Don't deploy, restart or change live settings without Wizard's OK. Tag the running image first so there is a way back.

## The rest of the notes
The full handoff (all systems, live paths, per-topic notes, project memory) is on the homelab NAS share: `HomeLab/handoff/START-HERE.md`. It isn't in this repo because it holds private details.
