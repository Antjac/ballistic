# Ballistic: game and protocol specification (v1)

This document is the reference for every port (UV-K5, PC, ESP32, phone…). Two
conforming terminals can play together even if they share no code. The
reference implementation is `tests/bal_ref.py`, and `tests/run_tests.sh`
checks that the C core (`core/`) produces exactly the same results.

- Game version (rules and physics): `GAME_VERSION = 1`
- Protocol version (frames): `PROTO_VER = 1`

## 1. Principle: send the shots, not the game state

Every terminal runs the same simulation, in integers only. From the same seed
and the same shots `(angle, power)`, two terminals reach **bit-identical**
states, so a turn carries only a few bytes. A state fingerprint (`hash`) goes
with each shot to detect any divergence.

Mandatory arithmetic rules:
- `uint32`: arithmetic modulo 2³²;
- right shift of signed numbers: arithmetic, i.e. rounding towards −∞ (as
  Python's `>>` and GCC/Clang do);
- divisions: on non-negative values only (so the result does not depend on the
  truncation direction);
- `ground[]`, `hp[]`, `tank_x[]`, `turn`: stored as unsigned 8-bit values.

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
for x = 0..127: k = x >> 4; f = x & 15
                ground[x] = (h[k]*(16-f) + h[k+1]*f) >> 4
s = xorshift(s); tank_x[0] = 8 + s % 24
s = xorshift(s); tank_x[1] = 119 - s % 24
for i = 0, 1 (in this order): y = ground[tank_x[i]]
                ground[x] = y for x = tank_x[i]-4 .. tank_x[i]+4
hp = [100, 100]; turn = 0; wind = wind(seed, 0)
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

## 3. Shot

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

- **LOST**: `turn += 1`, then `wind = wind(seed, turn)`.
- **IMPACT** at `(px, py)`: call `explode(px, py)`.

### Explosion

```
for i = 0, 1 (damage first: the crater moves the tanks):
    d = max(|x - tank_x[i]|, |y - (tank_y(i) - 2)|)
    if d < 9: hp[i] = max(0, hp[i] - (9 - d) * 6)        (54 for a direct hit)
for dx = -6..6, cx = x + dx in 0..127:
    b = min(y + CHORD[|dx|], 56)   with CHORD = [6,5,5,5,4,3,0]
    if b > ground[cx]: ground[cx] = b
turn += 1; wind = wind(seed, turn)
```

End of the game: if both `hp` are 0 it is a draw; otherwise the player still
alive wins.

### State fingerprint

`hash = CRC16(ground[0..127] ‖ tank_x[0..1] ‖ hp[0..1] ‖ turn)` using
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
| 11–21 | payload, zero padded |
| 22–23 | CRC-16/CCITT-FALSE of bytes 0–21 |

Frames are sent **in the clear**: no encryption, no obfuscation, and the
callsign is in every frame (amateur radio rules).

| Type | Name | Payload | Reliable |
|---|---|---|---|
| 1 | INVITE | seed u32, GAME_VERSION u8 | no, repeated every 3 to 4 s |
| 2 | JOIN | — (session = the INVITE's) | yes |
| 3 | SHOT | turn u8, angle u8, power u8, hash u16 (state **before** the shot) | yes |
| 4 | ACK | acknowledged seq u8, acknowledged type u8 | no |
| 5 | BYE | — | no |

Apart from INVITE, a frame whose session is not the game's is ignored.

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

### Game flow

```
Host                                   Guest
INVITE(session, seed) ... (repeated) →
                                    ←  JOIN(session)          [reliable]
ACK                                  →
--- both call new(seed); the host is player 0 and shoots first ---
SHOT(turn 0, angle, power, hash)     →                        [reliable]
                                    ←  ACK
            (both simulate the shot)
                                    ←  SHOT(turn 1, ...)
ACK                                  →
...
BYE (quit)                           →
```

## 5. Physical layers

The protocol does not depend on the medium: a physical layer only has to carry
24-byte blocks.

- **UV-K5 / UV-K1 (current)**: the BK4819 FSK modem at 1200 bauds, FM on the
  VFO frequency, with the same settings as BEAM/AirCopy (REG_58 `0x00C1`,
  REG_72 `0x3065`, hardware CRC on, 7-byte preamble, 4-byte sync word) and a
  24-byte packet (REG_5D `0x1700`). The FIFO takes 16-bit words,
  `byte[2i] | byte[2i+1] << 8`. Every BK4819 or BK4829 based terminal is
  compatible.
- **Options for other terminals**:
  - the 24 bytes in the information field of an AX.25 UI frame (AFSK 1200,
    Bell 202), to go through Direwolf, a sound card or a TNC;
  - a UV-K5 acting as a USB modem (the overlay apps' serial API).
