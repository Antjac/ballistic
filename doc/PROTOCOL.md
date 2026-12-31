# Ballistic: game and protocol specification (v2)

This document is the reference for every port (UV-K5, PC, ESP32, phone…). Two
conforming terminals can play together even if they share no code. The
reference implementation is `tests/bal_ref.py`, and `tests/run_tests.sh`
checks that the C core (`core/`) produces exactly the same results.

- Game version (rules and physics): `GAME_VERSION = 2` (Ballistic 0.4).
  Version 1 (0.2) had hills only, one weapon, and neither driving, PING nor
  REMATCH: a terminal ignores the INVITEs of another version
- Protocol version (frames): `PROTO_VER = 2` (since Ballistic 0.2). Version 1
  (Ballistic 0.1.x) had the same frames, sent with the BK4819 scrambler on
  and zero padding: the two cannot hear each other.

## 1. Principle: send the shots, not the game state

Every terminal runs the same simulation, in integers only. From the same seed
and the same shots `(position, weapon, angle, power)`, two terminals reach **bit-identical**
states, so a turn carries only a few bytes. A state fingerprint (`hash`) goes
with each shot to detect any divergence.

Mandatory arithmetic rules:
- `uint32`: arithmetic modulo 2³²;
- integer square roots: rounded down;
- right shift of signed numbers: arithmetic, i.e. rounding towards −∞ (as
  Python's `>>` and GCC/Clang do);
- divisions: on non-negative values only (so the result does not depend on the
  truncation direction);
- `ground[]`, `hp[]`, `tank_x[]`, `turn`, `fuel[]`, `ammo[][]`: stored as unsigned 8-bit values.

## 2. Playfield

- A 128 × 56 px area, with `y = 0` at the top.
- `ground[x]` is the `y` of the topmost ground pixel of column `x`. The value
  56 means there is no ground left.
- `tank_y(i) = ground[tank_x[i]]`: each tank rests on the ground, so it falls
  by itself when a crater opens under it.

### Generator

```
xorshift(s): s ^= s << 13; s ^= s >> 17; s ^= s << 5   (uint32)
```

### New game: `new(seed)`

```
s = seed ? seed : 1
for k = 0..8:   s = xorshift(s); h[k] = 22 + s % 26
s = xorshift(s); kind = s % 4      (0 hills, 1 cliffs, 2 mesas, 3 islands)
for x = 0..127: k = x >> 4; f = x & 15
                if kind = 1: f = 0
                if kind = 2: f = 0 if f < 8, else 2 * (f - 8)
                ground[x] = (h[k]*(16-f) + h[k+1]*f) >> 4
                if kind = 3 and 54 <= x < 74: ground[x] = 56
s = xorshift(s); tank_x[0] = 8 + s % 24
s = xorshift(s); tank_x[1] = 119 - s % 24
for i = 0, 1 (in this order): y = ground[tank_x[i]]
                ground[x] = y for x = tank_x[i]-4 .. tank_x[i]+4
hp = [100, 100]; fuel = [30, 30]; turn = 0; wind = wind(seed, 0)
ammo = [[1, 2, 2], [1, 2, 2]]      (rounds of weapons 1, 2, 3 for each player)
```

### Wind of the turn

```
wind(seed, turn): s = seed ^ (turn * 0x9E3779B9)   (uint32); if s == 0: s = 1
                  s = xorshift(xorshift(s))
                  return (s % 11) - 5                  → -5..+5
```

### Integer sine (Bhaskara I approximation, Q14)

```
sin_q14(d), d in 0..359: sign = +1; if d >= 180: d -= 180, sign = -1
                         p = d * (180 - d)
                         return sign * ((4 * p * 16384) / (40500 - p))
cos_q14(a) = sin_q14(a + 90)
```

## 3. Turn

### Driving

Before firing, the shooter `who = turn & 1` may drive, one column at a time.
A move from `x` to `n = x ± 1` is allowed if all of this holds:

- `fuel[who] > 0`;
- `n` is in 6..59 for player 0, 68..121 for player 1;
- `ground[n] < 56` and `ground[x] - ground[n] <= 3` (going down is free).

Then `tank_x[who] = n; fuel[who] -= 1`. Only the final position and the fuel
left are sent.

### Weapons

| No. | Weapon | radius | range | unit | depth | shells | rounds |
|---|---|---|---|---|---|---|---|
| 0 | shell | 6 | 9 | 6 | 0 | 1 | unlimited |
| 1 | big | 10 | 14 | 5 | 0 | 1 | 1 |
| 2 | triple | 4 | 6 | 5 | 0 | 3 | 2 |
| 3 | drill | 3 | 5 | 6 | 14 | 1 | 2 |

Firing takes one round of the weapon. With no round left, or an unknown number,
the shell is fired instead.

The shells of a triple are fired **one after the other**: each one flies and
explodes before the next leaves, from where the tank then stands, even if the
shooter has no hit points left. Shell `n` (0, 1, 2) has the angle
`angle + (n - 1) * 6`, limited to 0..180.

### Flight

The shooter is `turn & 1`, with `angle` in 0..180 (0 = to the right, 90 = up,
180 = to the left) and `power` in 1..100. Positions are Q8 (1/256 px).

```
v  = power * 8
x  = (tank_x[who] << 8) + 128
y  = ((tank_y(who) - 5) << 8) + 128
vx = (v * cos_q14(angle)) >> 14
vy = -((v * sin_q14(angle)) >> 14)
```

One simulation step (the animation plays one every 20 ms):

```
vx += wind; vy += 16; x += vx; y += vy; steps += 1
px = x >> 8; py = y >> 8
if px < 0 or px >= 128 or steps > 1000: LOST
if py < 0: FLYING                 (above the screen: the shot goes on)
for i = 0, 1: if |px - tank_x[i]| <= 3 and tank_y(i)-4 <= py < tank_y(i): IMPACT
if py >= ground[px]: IMPACT, else FLYING
```

- **LOST**: nothing happens.
- **IMPACT** at `(px, py)`: call `explode(px, py)`.

After the last shell: `turn += 1`, then `wind = wind(seed, turn)`.

### Explosion

```
before[i] = tank_y(i) for i = 0, 1
for i = 0, 1 (damage first: the crater moves the tanks):
    d = max(|x - tank_x[i]|, |y - (tank_y(i) - 2)|)
    if d < range: hp[i] = max(0, hp[i] - (range - d) * unit)
for dx = -radius..radius, cx = x + dx in 0..127:
    b = min(y + depth + isqrt(radius*radius - dx*dx), 56)
    if b > ground[cx]: ground[cx] = b
for i = 0, 1:
    fall = tank_y(i) - before[i] - 8
    if fall > 0: hp[i] = max(0, hp[i] - 2 * fall)
```

End of the game: if both `hp` are 0 it is a draw; otherwise the player still
alive wins.

### State fingerprint

`hash = CRC16(ground[0..127] ‖ tank_x[0..1] ‖ hp[0..1] ‖ turn ‖
fuel[0..1] ‖ ammo[0][0..2] ‖ ammo[1][0..2])` using
CRC-16/CCITT-FALSE (polynomial 0x1021, initial value 0xFFFF, no reflection, no
final XOR).

## 4. Frames

Every frame is 24 bytes long. Multi-byte fields are little endian.

| Bytes | Field |
|---|---|
| 0 | magic `0xBA` |
| 1 | `(PROTO_VER << 4) \| type` |
| 2–3 | session id (picked at random by the host) |
| 4 | sender's sequence number (wraps from 255 to 0) |
| 5–10 | sender's callsign, ASCII, padded with NUL bytes (0x00) |
| 11–21 | payload, padded with `0x55` |
| 22–23 | CRC-16/CCITT-FALSE of bytes 0–21 |

Frames are sent **in the clear**: no encryption, no scrambling, and the
callsign is in every frame, in ASCII (amateur radio rules). Any 1200-baud FSK
decoder reads them; `tools/bal_decode.py` is one (see section 6).

The padding byte `0x55` (`01010101`) keeps the bit stream from long runs of
identical bits, which the receiver needs to hold its bit timing.

| Type | Name | Payload | Reliable |
|---|---|---|---|
| 1 | INVITE | seed u32, GAME_VERSION u8, tag (6 ASCII bytes) | no, repeated every 5 to 5.5 s, 24 times at most (~2 min) |
| 2 | JOIN | the INVITE's seed, the guest's GAME_VERSION and tag (session = the INVITE's) | yes |
| 3 | SHOT | turn u8, angle u8, power u8, hash u16, weapon u8, tank_x u8, fuel u8 | yes |
| 4 | ACK | acknowledged seq u8, acknowledged type u8 | no |
| 5 | BYE | — | no, sent twice, 0.7 s apart |
| 6 | PING | — | yes |
| 7 | REMATCH | seed u32 of the next match | yes |

In a SHOT, `tank_x` and `fuel` are the shooter's after driving. The receiver
sets them (`tank_x` limited to 6..121), then compares `hash`: it is the state
after driving and **before** the shot, the round not yet taken.
A terminal may show the tank driving there before the shot; the way it took is
not sent.

Apart from INVITE and a repeated REMATCH (below), a frame whose session is not
the game's is ignored.

The **tag** says, in plain ASCII, what is on the air: `BAL` (Ballistic)
followed by the application's version without its patch number, for example
`BAL0.4`. A decoded INVITE or JOIN thus reads `F4ABC ... BAL0.4` without this
document. It is informative: receivers do not check it (`GAME_VERSION` and
`PROTO_VER` decide compatibility).

### Reliability (stop-and-wait)

- A reliable frame is repeated until its ACK arrives, at most 6 transmissions,
  waiting 1.4 s plus a random 0 to 0.5 s between them. After that, the
  terminal shows `LINK LOST` and the user can send it again.
- The receiver acknowledges **every** reliable frame of the session it
  receives, duplicates included, after 150 ms (the time the sender needs to
  get back to receive).
- A SHOT received for turn `t` also acknowledges the other player's previous
  SHOT (implicit acknowledgement).
- A SHOT for a turn already played (`turn` lower than the current turn) is a
  duplicate: it is acknowledged but not played again.
- A SHOT for a future turn, or for the current turn while the terminal is not
  waiting for a shot yet (its own shot is still in flight), **is not
  acknowledged**: the sender repeats it, and it is played when received again.
- If the received `hash` differs from the local state, the terminal reports a
  desynchronisation.
- A terminal that has heard nothing for 45 s while waiting for the other
  player's shot sends a PING. A terminal in a match acknowledges it at any time.
  No answer after the 6 transmissions: `LINK LOST`. A SHOT received meanwhile
  stands for the ACK.

### Rematch

When the match is over and its last SHOT acknowledged, either player may send
REMATCH, in the session of that match. The receiver, if its match is over too,
acknowledges it. Both then start `new(seed)` with **session + 1** and the sides
swapped: player 1 becomes player 0 and shoots first.

- A REMATCH also acknowledges the last SHOT.
- A REMATCH of session − 1 is a duplicate: it is acknowledged, in its own
  session, and nothing else happens.
- If both players ask at the same time, the host (of the INVITE) ignores the
  guest's REMATCH, and the guest accepts the host's and drops its own.

### Game flow

```
Host                                   Guest
INVITE(session, seed) ... (repeated) →
                                    ←  JOIN(session)          [reliable]
ACK                                  →
--- both call new(seed); the host is player 0 and shoots first ---
SHOT(turn 0, angle, power, ...)      →                        [reliable]
                                    ←  ACK
            (both simulate the shot)
                                    ←  SHOT(turn 1, ...)
ACK                                  →
...
                                    ←  REMATCH(seed)          [reliable]
ACK                                  →
--- new(seed), session + 1; the guest is now player 0 and shoots first ---
...
BYE (quit)                           →
```

## 5. Physical layers

The protocol does not depend on the medium: a physical layer only has to carry
24-byte blocks.

- **UV-K5 / UV-K1 (current)**: the BK4819 FSK modem at 1200 bauds, FM on the
  VFO frequency, with the settings of BEAM/AirCopy (REG_58 `0x00C1`,
  REG_72 `0x3065`, hardware CRC on, 7-byte preamble, 4-byte sync word) but
  the scrambler off, and a 24-byte packet (REG_5D `0x1700`). The FIFO takes 16-bit words,
  `byte[2i] | byte[2i+1] << 8`. Every BK4819 or BK4829 based terminal is
  compatible. See [On the air](#6-on-the-air) for what an SDR receives.
- **Options for other terminals**:
  - the 24 bytes in the information field of an AX.25 UI frame (AFSK 1200,
    Bell 202), to go through Direwolf, a sound card or a TNC;
  - a UV-K5 acting as a USB modem (the overlay apps' serial API).
- **USB serial (Ballistic USB, no radio)**: the 24-byte frames back to back on
  the radio's USB-C serial port, nothing added. The receiver slides over the
  bytes until the magic, the version and the CRC match.

## 6. On the air

What a receiver sees on the UV-K5 physical layer, in transmission order:

| Part | Length | Notes |
|---|---|---|
| preamble | 7 bytes | `0xAA`/`0x55` alternating (REG_59 bits 7–4 = 6) |
| sync word | 4 bytes | `1A CF FC 1D` (REG_5A `0x1ACF`, REG_5B `0xFC1D`) |
| data | 24 bytes | the Ballistic frame (section 4), as is |
| CRC | 2 bytes | added and checked by the BK4819 (REG_5C `0x5665`) |

About 37 bytes, so roughly 0.25 s at 1200 bauds, plus the transmitter's
start-up and tail delays.

### No scrambling

The BK4819 has an FSK scrambler (REG_59 bit 13), which the firmware's
BEAM/AirCopy turn on. Beken does not publish its polynomial, so a generic FSK
decoder could not read scrambled bytes. Since protocol version 2 Ballistic
keeps it **off** in both directions: REG_59 = `0x0868` to transmit (bit 11
TX enable) and `0x1068` to receive (bit 12 RX enable). The 24 data bytes are
on the air exactly as in section 4.

Without the scrambler nothing breaks up long runs of identical bits, hence
the `0x55` padding. Matches have been played over the air this way (Ballistic
0.4.2, UV-K5 V3 and UV-K1). How well the BK4819 keeps bit timing through the
runs that remain (a callsign's NUL padding, zero bytes in a seed or a hash) has
not been measured.

### Sync word

The app sets the 4-byte sync word itself: REG_5A = `0x1ACF`, REG_5B =
`0xFC1D`, the CCSDS attached sync marker, chosen for its low autocorrelation
and because it looks nothing like the `AA`/`55` preamble. Left alone, the sync
word would be whatever the BK4819 last held (the firmware's MDC roger beep
writes `55 55 55 AA`), and two radios that disagree on it never hear each
other. The app reads the firmware's value at start and writes it back on exit,
so AirCopy and the MDC roger keep working.

The byte order on the air follows the BK4819's handling of those registers,
which is not documented: a third-party receiver should try `1ACFFC1D` and its
byte-swapped form `CF1A1DFC`, with either bit order.

### Decoding a recording

`tools/bal_decode.py` (Python 3, standard library only) reads a WAV file of
the FM discriminator output, as an SDR program records it in NFM mode
(de-emphasis off, 5 kHz of audio bandwidth or more), and prints every frame:

```
    0.37 s  F4ABC  INVITE session 5a17 seq   1  seed c0ffee42 game v2 tag BAL0.4
    1.13 s  F1XYZ  JOIN   session 5a17 seq   1  seed c0ffee42 game v2 tag BAL0.4
    1.91 s  F4ABC  ACK    session 5a17 seq   2  acks seq 1 (JOIN)
    2.46 s  F4ABC  SHOT   session 5a17 seq   3  turn 0 angle 45 power 60 hash 1694 weapon 0 x 21 fuel 30
```

The BK4819's bit order and byte order on the air, and the polarity an SDR
gives, are not documented: the decoder tries every combination and keeps the
one whose frame CRC checks (`--bits` shows which). `tests/fsk_wav.py` tests it
on synthetic recordings of every combination; it has not met a real one yet.


### Channel use

- A host sends an INVITE every 5 to 5.5 s and gives up after 24 of them, about
  2 minutes (the menu then shows `NO PLAYER FOUND`). A transmitter duty cycle
  of about 6 % while hosting.
- Searching for a game is receive only.
- During a match a radio only transmits its own shot (up to 6 tries), the
  ACKs, a BYE, and a PING every 45 s at most while it waits for a long turn.
