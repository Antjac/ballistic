#!/usr/bin/env python3
"""Ballistic - reference implementation of the game core and frame format.

Written from doc/PROTOCOL.md, independently of the C code, for two purposes:
  * check that the C core (core/bal_core.c) follows the specification:
    tests/run_tests.sh diffs `python bal_ref.py` against tests/vectors.c;
  * serve as the starting point of a port to another terminal (PC, phone...).

C semantics to keep in mind: uint32 wrap-around, uint8 storage, arithmetic
(floor) right shifts, which Python's >> already does.
"""

W, H = 128, 56
HP, GRAVITY, VSCALE, WIND_MAX = 100, 16, 8, 5
RADIUS, DMG_RANGE, DMG_UNIT, MAX_STEPS = 6, 9, 6, 1000
CHORD = [6, 5, 5, 5, 4, 3, 0]
GAME_VERSION = 1
FLYING, IMPACT, LOST = 0, 1, 2
NONE, DRAW = 0xFF, 2
M32 = 0xFFFFFFFF


def xorshift(s):
    s ^= (s << 13) & M32
    s ^= s >> 17
    s ^= (s << 5) & M32
    return s


def sin_q14(deg):
    sign = 1
    if deg >= 180:
        deg -= 180
        sign = -1
    p = deg * (180 - deg)
    return sign * ((4 * p * 16384) // (40500 - p))   # both operands >= 0


def wind(seed, turn):
    s = (seed ^ ((turn * 0x9E3779B9) & M32)) & M32
    s = s or 1
    s = xorshift(xorshift(s))
    return s % (2 * WIND_MAX + 1) - WIND_MAX


def crc16(data, crc=0xFFFF):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


class Game:
    def __init__(self, seed):
        self.seed = seed
        s = seed or 1
        h = []
        for _ in range(9):
            s = xorshift(s)
            h.append(22 + s % 26)
        self.ground = [(h[x >> 4] * (16 - (x & 15)) + h[(x >> 4) + 1] * (x & 15)) >> 4
                       for x in range(W)]
        s = xorshift(s)
        t0 = 8 + s % 24
        s = xorshift(s)
        t1 = 119 - s % 24
        self.tank_x = [t0, t1]
        for tx in self.tank_x:
            y = self.ground[tx]
            for x in range(tx - 4, tx + 5):
                self.ground[x] = y
        self.hp = [HP, HP]
        self.turn = 0
        self.wind = wind(seed, 0)

    def tank_y(self, i):
        return self.ground[self.tank_x[i]]

    def fire(self, angle, power):
        who = self.turn & 1
        v = power * VSCALE
        return {"x": (self.tank_x[who] << 8) + 128,
                "y": ((self.tank_y(who) - 5) << 8) + 128,
                "vx": (v * sin_q14(angle + 90)) >> 14,
                "vy": -((v * sin_q14(angle)) >> 14),
                "steps": 0}

    def step(self, s):
        s["vx"] += self.wind
        s["vy"] += GRAVITY
        s["x"] += s["vx"]
        s["y"] += s["vy"]
        s["steps"] += 1
        px, py = s["x"] >> 8, s["y"] >> 8
        if px < 0 or px >= W or s["steps"] > MAX_STEPS:
            return LOST
        if py < 0:
            return FLYING
        for i in range(2):
            ty = self.tank_y(i)
            if -3 <= px - self.tank_x[i] <= 3 and ty - 4 <= py < ty:
                return IMPACT
        return IMPACT if py >= self.ground[px] else FLYING

    def next_turn(self):
        self.turn = (self.turn + 1) & 0xFF
        self.wind = wind(self.seed, self.turn)

    def explode(self, x, y):
        for i in range(2):
            d = max(abs(x - self.tank_x[i]), abs(y - (self.tank_y(i) - 2)))
            if d < DMG_RANGE:
                self.hp[i] = max(0, self.hp[i] - (DMG_RANGE - d) * DMG_UNIT)
        for dx in range(-RADIUS, RADIUS + 1):
            cx = x + dx
            if 0 <= cx < W:
                b = min(y + CHORD[abs(dx)], H)
                if b > self.ground[cx]:
                    self.ground[cx] = b
        self.next_turn()

    def winner(self):
        if not self.hp[0] and not self.hp[1]:
            return DRAW
        if not self.hp[0]:
            return 1
        if not self.hp[1]:
            return 0
        return NONE

    def hash(self):
        return crc16(bytes(self.ground) + bytes(self.tank_x) + bytes(self.hp) + bytes([self.turn]))


# ---- frames ----
FRAME_LEN, MAGIC, PROTO_VER = 24, 0xBA, 2
T_INVITE, T_JOIN, T_SHOT, T_ACK, T_BYE = 1, 2, 3, 4, 5


def frame(ftype, session, seq, call, payload=b""):
    f = bytearray(FRAME_LEN)
    f[0] = MAGIC
    f[1] = (PROTO_VER << 4) | ftype
    f[2:4] = session.to_bytes(2, "little")
    f[4] = seq & 0xFF
    f[5:11] = call.encode("ascii").ljust(6, b"\0")[:6]
    f[11:22] = bytes(payload).ljust(11, b"\x55")    # padded with 0x55
    f[22:24] = crc16(f[:22]).to_bytes(2, "little")
    return bytes(f)


def frame_open(f):
    """The frame's type, or 0 when it is not a valid frame of ours."""
    if len(f) != FRAME_LEN or f[0] != MAGIC or f[1] >> 4 != PROTO_VER:
        return 0
    if crc16(f[:22]) != int.from_bytes(f[22:24], "little"):
        return 0
    return f[1] & 15


def main():
    for seed in (1, 42, 0xDEADBEEF, 0x12345678, 0, 0xFFFFFFFF, 7777):
        g = Game(seed)
        r = (seed ^ 0xA5A5A5A5) or 1
        print(f"seed {seed} tanks {g.tank_x[0]} {g.tank_x[1]} wind {g.wind} hash {g.hash():04x}")
        while g.winner() == NONE and g.turn < 200:
            r = xorshift(r)
            angle = 95 + r % 80 if g.turn & 1 else 5 + r % 80
            power = 20 + (r >> 8) % 81
            before = g.hash()
            s = g.fire(angle, power)
            while (res := g.step(s)) == FLYING:
                pass
            x, y = s["x"] >> 8, s["y"] >> 8
            if res == IMPACT:
                g.explode(x, y)
            else:
                g.next_turn()
            print(f"t{g.turn - 1} a{angle} p{power} {'hit' if res == IMPACT else 'lost'} {x} {y} "
                  f"steps {s['steps']} hp {g.hp[0]} {g.hp[1]} wind {g.wind} "
                  f"hash {before:04x}>{g.hash():04x}")
        print(f"winner {g.winner()}")
    f = frame(T_SHOT, 0x1234, 7, "F4ABC", bytes([3, 45, 60]))
    print("frame " + " ".join(f"{b:02x}" for b in f))
    print(f"open {frame_open(f)}")
    bad = bytearray(f)
    bad[12] ^= 1
    print(f"open corrupted {frame_open(bytes(bad))}")


if __name__ == "__main__":
    main()
