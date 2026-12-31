# Ballistic

A turn-based artillery game: two players **networked over the air** or on the
same radio, or one player against the radio. It runs on the UV-K5 V3 and UV-K1 as an overlay app of the F4HWN firmware
**v8.0.0**. The game core is portable, so the game can be brought to other
terminals later.

> **Firmware F4HWN v8.0.0 required.** Ballistic 0.4 uses paged apps and the
> record log, new in v8.0.0 (overlay API level 5): it does not run on v7 or
> older. The other way round, Ballistic 0.2.x is for firmware v7 and is refused
> by v8.0.0, which changed the format of the apps. With firmware v7, take
> [Ballistic 0.2.1](https://github.com/Antjac/ballistic/releases/tag/v0.2.1).
>
> **Tested on real radios**, UV-K5 V3 and UV-K1, with Ballistic 0.4.2: over the
> air between two radios, on a single radio, Ballistic USB against a PC, and
> with UV Studio's live view connected.
>
> **Both players need 0.4**: the rules changed, 0.2 and 0.4 do not see each
> other's games.

![title screen](doc/title.png)

![in game](doc/preview.png)

## Layout

```
core/                 portable C99 core (no libc, integers only)
  bal_core.[ch]       flight, wind, weapons
  bal_gen.c           a new playfield; bal_move.c: driving the tank;
  bal_turn.c          ammunition, explosions, state fingerprint
  bal_proto.[ch]      24-byte frames (sealing/checking, CRC)
port/uvk5/
  ballistic/          the overlay app: ballistic_app.c stays in memory (main
                      loop, FSK driver), the leaf_*.c are loaded in turn;
                      title_art.py draws the title screen at build time
  common/             linker script, generator of the FSK register sequences
CHANGELOG.md          what each version changes, and the firmware it needs
doc/PROTOCOL.md       normative specification (rules, physics, frames)
tests/                Python reference and agreement test against the C core,
                      decoder test on synthetic recordings (fsk_wav.py)
  sim/                two-radio simulator: the real app, twice, over a lossy channel
tools/bal_player2.py  player 2 on a PC, for Ballistic USB (bot or keyboard)
tools/bal_decode.py   decodes Ballistic frames from a recording (WAV, NFM)
tools/build_uvk5.sh   builds the two apps (over the air, USB) with the firmware's Docker toolchain
tools/size_report.sh  size of each function, for the root and each leaf
tools/render_preview.py  renders screens of the real app (doc/preview.png), from the simulator
```

### Memory budget

In firmware v8.0.0 an overlay app still has **4 KiB of RAM for its code, data
and variables**, but it can be paged: a root stays in memory, and *leaves* are
copied from the flash into a window of that RAM when needed. Ballistic is about
8 KiB of code:

- the root (about 2.8 KiB): main loop, FSK driver, sound,
  frames, physics of a shot in flight;
- seven leaves, one at a time in a 1152-byte window: menu, drawing the match,
  aiming, new match and bot, history, end of a shot, received frames.

`ballistic.h` gives the rules (a leaf never calls another one). The leaf that
draws the match is almost full (24 bytes left), the others have room to grow,
and new features can come as new leaves. The game state (~140 B)
and the trails of the shots are on the stack; the title screen, texts and
register sequences are in the assets, read on demand. The build prints the size
of the root and of each leaf; `tools/size_report.sh [options]` prints the size
of each function.

## Building

Docker Desktop must be running, and the firmware cloned in `../fw` (set `FW` to
put it elsewhere), at tag **v8.0.0** or later.

```bash
tools/build_uvk5.sh      # → dist/Ballistic.app and dist/BallisticUSB.app
tests/run_tests.sh       # C core against the Python reference, decoder test
tests/run_sim.sh         # two-radio simulator (-v [loss crc seed]: one run, traced)
tests/run_usb.sh         # Ballistic USB against tools/bal_player2.py
```

### Two-radio simulator

`tests/run_sim.sh` compiles the real app twice for the PC and
runs the two copies against a mock of the firmware API, in virtual time. The
mock BK4819 sends each 24-byte frame over a half-duplex channel: a radio that
is transmitting, playing a tone or re-arming its receiver misses the frame, and
the channel drops or corrupts frames at random. A bot plays each radio (menus,
aiming with the core, driving, changing weapon, firing, MENU after `LINK
LOST`, rematches). It checks:

- 150 runs of 1 to 3 matches in a row, from a clean channel up to 40 % frame
  loss with 5 % CRC errors: both radios end each match with the same game state
  and a winner, no `DESYNC`, and the firmware's sync word is restored on exit;
- hosting alone stops after 24 INVITEs; a guest arriving after 100 s still
  joins; EXIT in a match shows `<callsign> LEFT` on the other radio; a radio
  that goes silent gives `LINK LOST`, during either player's turn;
- matches against the bot at each level, with nothing transmitted, and the
  history that follows;
- the other player's tank drives to its new place one column at a time, and
  its shot does not leave if a player quits meanwhile;
- only `MENU` fires: the pulses that a cable puts on `PTT` do nothing;
- no leaf is called while another one is loaded, nothing is drawn outside the
  screen, the radio never transmits during a sound, and the speaker is off on
  exit.

What it does not model: the real BK4819 timings and modem, the radio
channel itself (fading, interference), the firmware's own tasks. It tests the
app's link logic, not the radio.

## Installing

Take `Ballistic.app` from the
[releases](https://github.com/Antjac/ballistic/releases) (or `dist/`), then with
[UV Studio](https://armel.github.io/uvstudio/): Community → Install a .app. The radio must run the **F4HWN firmware
v8.0.0** (Fusion). When upgrading from v7, install the app again: v8.0.0 stores
the apps differently. Installing or updating Ballistic erases its history.

## Playing

1. Callsign: set it in the firmware's **`MyCall`** menu (new in v8.0.0; the boot
   message is no longer used). It is sent in every frame. Without a callsign,
   only the local game and the bot are available. Ballistic sends its first 6
   characters.
2. Both radios on **the same frequency, in FM**. Pick an amateur band
   frequency suitable for data, at low power.
3. F then 7, pick **Ballistic**: the title screen shows, any key opens the
   menu (EXIT quits), then:
   - `1 LOCAL 2 PLAYERS`: local game (two players on the same radio);
   - `2 HOST GAME`: host (sends an INVITE about every 5 s, and gives up after
     2 minutes with `NO PLAYER FOUND`);
   - `3 JOIN GAME`: join (waits for an INVITE, then `MENU` joins the host
     shown);
   - `4 VS BOT`: alone against the radio, `1 EASY`, `2 MEDIUM` or `3 HARD`;
     nothing is transmitted;
   - `5 HISTORY`: matches won (`W`), lost (`L`) and drawn (`D`) against the 6
     latest opponents, by callsign, over the last 60 matches. Only finished
     matches count, and not the two-player local games.

| Key | In game |
|---|---|
| `4` / `6` | turn the barrel left / right (hold to repeat) |
| `UP` / `DOWN` | power + / − |
| `7` / `9` | drive the tank left / right, hold to keep going (30 columns of fuel per match); two falling notes: blocked, or out of fuel |
| `5` | next weapon |
| `MENU` | fire (`PTT` does nothing: a cable on the K-plug can trigger it) |
| `MENU` | after `LINK LOST`: send again; at the end of a match: rematch |
| `*` | sound on / off, also in the menus (remembered) |
| `EXIT` | quit (over the air, tells the opponent with a BYE) |

On screen:

- **hit points**: a gauge at each end of the status line, player 1 on the left,
  player 2 on the right (it empties towards the edge);
- **wind**: the arrow in the middle points downwind, 4 px longer per unit of
  strength (−5..+5); a dot means no wind;
- **aim**: `A45 P60` is the shooter's angle and power; the dots are your
  previous shot, to correct it;
- **weapon** and **fuel** left, under the status line: `7< FUEL 30 >9` also
  recalls the keys that drive the tank;
- **turn**: a small arrow above the tank whose turn it is.

### Weapons

| Weapon | Per match | Effect |
|---|---|---|
| `SHELL` | unlimited | 54 points for a direct hit |
| `BIG` | 1 | wide blast and crater, up to 70 points |
| `TRIPLE` | 2 | three small shells, 6 degrees apart, up to 30 points each |
| `DRILL` | 2 | up to 30 points, and a deep shaft the tank falls into |

A fall of more than 8 px costs 2 points per extra pixel.

The playfield is hills, cliffs, mesas or two islands. A tank climbs steps of 3
px at most and cannot drive into the void.

### Rematch

At the end of a match, `MENU` on either radio starts another one: the players
swap sides, so the other one shoots first, and the score is kept. `EXIT` leaves.

If the other radio is silent for 45 s during its own turn, yours asks whether
it is still there (`PING`), and shows `LINK LOST` if nothing answers.

### Sound

The pitch of the keys follows the aim, the shell whistles as it flies, and
explosions, hits, your turn, a found game and the end of a match each have their
own sound. `*` turns it all off or on.

A radio cannot receive while it plays a note, so between two radios there is
less of it: the shell only whistles on its way down, and the keys do not beep
when they repeat.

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
`--manual` lets you play from the keyboard (angle, power, then if you like the
weapon and the columns to drive); `--loss 0.3` loses 30 % of the
frames to exercise the repeats and `LINK LOST`; `-v` shows every frame.
If the radio stops answering, the script keeps the match open and repeats its
shot until the radio answers or starts another match.
`NO PC ON USB` on the radio means the script is not running.

## Amateur radio use

Ballistic transmits, so it is for licensed radio amateurs, each with their own
callsign (the firmware's `MyCall`). Check your country's rules
before playing on the air (in France, the class 3 novice licence does not
allow data modes).

**Every frame carries the sender's callsign in ASCII; frames are neither
encrypted nor scrambled, the protocol is public (`doc/PROTOCOL.md`), and
`tools/bal_decode.py` decodes a recording of them.** The first frames of a
game also carry the tag `BAL0.4` (Ballistic, version 0.4), so a listener can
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
