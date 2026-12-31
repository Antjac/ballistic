# Changelog

What changes for players and for the protocol. The apps are in the
[releases](https://github.com/Antjac/ballistic/releases).

| Ballistic | Firmware F4HWN | Protocol / rules | Plays over the air with |
|---|---|---|---|
| 0.4.0 to 0.4.2 | **v8.0.0** | 2 / 2 | 0.4 |
| 0.2.0, 0.2.1 | v7 (Labs) | 2 / 1 | 0.2 |
| 0.1.0, 0.1.1 | v7 (Labs) | 1 / 1 | 0.1 |

There was no 0.3.

## 0.4.2 - 2026-12-30

Plays with 0.4.0 and 0.4.1. **First 0.4 tested on real radios** (UV-K5 V3 and
UV-K1): over the air between two radios, on a single radio, Ballistic USB, and
with UV Studio's live view connected.

### Fixed
- Shots no longer leave by themselves with a cable on the K-plug (UV Studio's
  live view): its data line shares a contact with `PTT`, which fired. `PTT` is
  now ignored everywhere, and only `MENU` fires.

## 0.4.1 - 2026-12-26

Plays with 0.4.0. Only run in the simulator before 0.4.2.

### Changed
- Over the air and over USB, the other player's tank drives to its new place,
  column by column, before its shot leaves, instead of jumping there. Nothing
  more is transmitted: the frames and the rules are those of 0.4.0.

## 0.4.0 - 2026-12-23

**Requires the firmware v8.0.0**, and does not run on v7 or older. Only run in
the simulator before 0.4.2.

### Added
- Play alone against the radio: `4 VS BOT`, three levels.
- Weapons (`5`): shell, big, triple and drill. Falls of more than 8 px hurt.
- Driving the tank (`7` / `9`), with 30 columns of fuel per match.
- Terrains: cliffs, mesas and islands, besides the hills.
- The trail of your last shot while aiming.
- Rematch with `MENU` at the end of a match: the players swap sides, the score
  is kept.
- History of the matches by callsign (`5 HISTORY`).
- Sound: whistle, engine, explosions, tunes. `*` turns it off or on.
- Protocol: PING and REMATCH frames.

### Changed
- The callsign comes from the firmware's `MyCall` menu, no longer from the boot
  message.
- Rules version 2, tag `BAL0.4`. The SHOT frame also carries the weapon, the
  tank's position and the fuel.
- The app is paged: about 8 KiB of code in the 4 KiB overlay.
- `bal_player2.py` and `bal_decode.py` follow the new rules and frames.

### Fixed
- No more endless wait: if the other radio disappears during its own turn,
  `LINK LOST` shows after about a minute.
- BYE is sent twice, so that quitting is less often missed.

## 0.2.1 - 2026-12-22

### Added
- Ballistic USB (`dist/BallisticUSB.app`, not in the release): play against a
  PC running `tools/bal_player2.py`, with nothing on the air.

### Changed
- The other player's callsign is shown: `F4ABC TURN` and `F4ABC LEFT` instead of
  `OPPONENT TURN` and `OPPONENT LEFT`.

## 0.2.0 - 2026-12-20

Local play tested on a UV-K5 V3.

### Added
- `tools/bal_decode.py` decodes the frames from a recording.
- ASCII tag `BAL0.2` in INVITE and JOIN, to tell what is on the air.

### Changed
- Frames are no longer scrambled, so that anyone can decode them. Protocol
  version 2, not compatible with 0.1.x.
- Payloads are padded with `0x55` instead of zeros.

## 0.1.1 - 2026-12-20

### Added
- Two-radio simulator (`tests/run_sim.sh`).

### Fixed
- On the result screen, `MENU` after `LINK LOST` sends the winning shot again
  instead of leaving: the other radio no longer stays on `OPPONENT TURN`.

## 0.1.0 - 2026-12-20

First build: local match, host and join over the air (FSK, 1200 baud), title
screen, hit-point gauges and wind arrow. Hosting stops after 2 minutes without
a player.
