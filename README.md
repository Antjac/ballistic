# Ballistic

A turn-based artillery game for two players, **networked over the air**. It
runs on the UV-K5 V3 and UV-K1 with the F4HWN firmware (Labs edition, overlay
apps). The game core is portable, so the game can be brought to other
terminals later.

> **Local play tested on a UV-K5 V3; over-the-air play not tested yet.** The
> two-radio mode passes the simulator, but has not been played between two
> radios yet.

![title screen](doc/title.png)

![in game](doc/preview.png)

## Layout

```
core/                 portable C99 core (no libc, integers only)
  bal_core.[ch]       terrain, physics, explosions, state fingerprint
  bal_proto.[ch]      24-byte frames (sealing/checking, CRC)
port/uvk5/
  ballistic/          the overlay app: menu, match making, game, FSK driver;
                      title_art.py draws the title screen at build time
  common/             generator of the FSK register sequences (assets)
doc/PROTOCOL.md       normative specification (rules, physics, frames)
tests/                Python reference and agreement test against the C core,
                      decoder test on synthetic recordings (fsk_wav.py)
  sim/                two-radio simulator: the real app, twice, over a lossy channel
tools/bal_player2.py  player 2 on a PC, for Ballistic USB (bot or keyboard)
tools/bal_decode.py   decodes Ballistic frames from a recording (WAV, NFM)
tools/build_uvk5.sh   builds the two apps (over the air, USB) with the firmware's Docker toolchain
tools/size_report.sh  per-function and total size of the app
tools/render_preview.py  renders in-game screens (doc/preview.png) as the app draws them
```

### Memory budget

An overlay app has **4 KiB of RAM for its code, data and variables**, however
much flash is available. Ballistic takes **4088 bytes (99 %)**, leaving 8
bytes. What makes it fit:

- the game state (~140 B) is on the stack, not in the overlay;
- the title screen, texts and register sequences are in the assets (1522 B,
  read on demand): the title is a 1 KiB bitmap copied straight to the screen;
- the small fields of `bal_game_t` come before the terrain: in Thumb-1, a byte
  can only be reached directly up to offset 31;
- size-reducing compiler options (`build.sh`): `-fno-reorder-blocks
  -fno-jump-tables -fno-move-loop-invariants -fno-tree-dominator-opts
  -fno-tree-vrp -fno-tree-fre`, about −115 B;
- `tools/size_report.sh [options]` prints the size of each function and the
  final size, to measure every change.

## Building

Docker Desktop must be running, and the firmware cloned in `../fw` (set `FW` to
put it elsewhere).

```bash
tools/build_uvk5.sh      # → dist/Ballistic.app and dist/BallisticUSB.app
tests/run_tests.sh       # C core against the Python reference, decoder test
tests/run_sim.sh         # two-radio simulator (-v [loss crc seed]: one match, traced)
tests/run_usb.sh         # Ballistic USB against tools/bal_player2.py
```

### Two-radio simulator

`tests/run_sim.sh` compiles the real `ballistic_app.c` twice for the PC and
runs the two copies against a mock of the firmware API, in virtual time. The
mock BK4819 sends each 24-byte frame over a half-duplex channel: a radio that
is transmitting, playing a tone or re-arming its receiver misses the frame, and
the channel drops or corrupts frames at random. A bot plays each radio (menus,
aiming with the core, firing, MENU after `LINK LOST`). It checks:

- 150 full matches from a clean channel up to 40 % frame loss with 5 % CRC
  errors: both radios end with the same game state and a winner, no `DESYNC`,
  and the firmware's sync word is restored on exit;
- hosting alone stops after 24 INVITEs; a guest arriving after 100 s still
  joins; EXIT in a match shows `<callsign> LEFT` on the other radio; a radio
  that goes silent while the other waits for an ACK gives `LINK LOST`.

Known limit: a radio waiting for the opponent's shot has no timeout. If the
other radio disappears during its own turn, `<callsign> TURN` stays on screen
until EXIT.

What it does not model: the real BK4819 timings and modem, the radio
channel itself (fading, interference), the firmware's own tasks. It tests the
app's link logic, not the radio.

## Installing

With [UV Studio](https://armel.github.io/uvstudio/): Community → Install a
.app, then pick `dist/Ballistic.app`. The firmware must be F4HWN Labs with
overlay API level 3 or later.

## Playing

1. Callsign: it must be on **line 1 of the boot message**. It is sent in every
   frame. Without a callsign, only the local mode is available.
2. Both radios on **the same frequency, in FM**. Pick an amateur band
   frequency suitable for data, at low power.
3. F then 7, pick **Ballistic**: the title screen shows, any key opens the
   menu (EXIT quits), then:
   - `1 LOCAL 2 PLAYERS`: local game (two players on the same radio);
   - `2 HOST GAME`: host (sends an INVITE about every 5 s, and gives up after
     2 minutes with `NO PLAYER FOUND`);
   - `3 JOIN GAME`: join (waits for an INVITE, then `MENU` joins the host
     shown).

| Key | In game |
|---|---|
| `4` / `6` | turn the barrel left / right (hold to repeat) |
| `UP` / `DOWN` | power + / − |
| `MENU` or `PTT` | fire |
| `MENU` | after `LINK LOST`: send again; at the end of a game: back to the menu |
| `EXIT` | quit (over the air, tells the opponent with a BYE) |

On screen:

- **hit points**: a gauge at each end of the status line, player 1 on the left,
  player 2 on the right (it empties towards the edge);
- **wind**: the arrow in the middle points downwind, 4 px longer per unit of
  strength (−5..+5); a dot means no wind;
- **aim**: `A45 P60` is the shooter's angle and power;
- **turn**: a small arrow above the tank whose turn it is.

## Playing against a PC (USB)

**Ballistic USB** (`dist/BallisticUSB.app`) is the same game, built from the
same source, with its frames sent to the USB-C serial port instead of the
modem: a PC plays the second radio, and **nothing is transmitted**. It tests
the screens, the keys and the link logic on a real radio, not the modem or the
radio channel.

> Tested against the simulated radio (`tests/run_usb.sh`), not on a real one yet.

It needs a radio whose USB-C port carries data (UV-K5 V3, UV-K1; on older
UV-K5s it only charges) and a data cable.

1. Install `dist/BallisticUSB.app` with UV Studio, then **close UV Studio**:
   only one program can hold the port.
2. `python -m pip install pyserial`, then `python tools/bal_player2.py` (it
   finds the radio's port; `--port COM7` to choose it).
3. On the radio, start **Ballistic USB**, then `2 HOST GAME` (the PC joins), or
   `3 JOIN GAME` and `MENU` once `PC` shows (the PC hosts and shoots first).
   A callsign is needed, as over the air.

A bot plays by default (`--error 0` aims best, `--error 15` badly);
`--manual` lets you play from the keyboard; `--loss 0.3` loses 30 % of the
frames to exercise the repeats and `LINK LOST`; `-v` shows every frame.
If the radio stops answering, the script keeps the match open and repeats its
shot until the radio answers or starts another match.
`NO PC ON USB` on the radio means the script is not running.

## Amateur radio use

Ballistic transmits, so it is for licensed radio amateurs, each with their own
callsign (the one in the firmware's boot message). Check your country's rules
before playing on the air (in France, the class 3 novice licence does not
allow data modes).

**Every frame carries the sender's callsign in ASCII; frames are neither
encrypted nor scrambled, the protocol is public (`doc/PROTOCOL.md`), and
`tools/bal_decode.py` decodes a recording of them.** The first frames of a
game also carry the tag `BAL0.2` (Ballistic, version 0.2), so a listener can
tell what is on the air.

Points worth knowing:

- pick a free frequency in a data segment of your band plan, away from APRS,
  repeaters and calling frequencies, and listen before hosting;
- hosting stops on its own after 2 minutes;
- your logbook rules apply to these contacts too.

## License

Apache License 2.0, see [LICENSE](LICENSE). Parts are derived from the
[F4HWN firmware](https://github.com/armel/uv-k1-k5v3-firmware-custom) by
Armel F4HWN (Apache 2.0): see [NOTICE](NOTICE).
