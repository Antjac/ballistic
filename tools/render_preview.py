#!/usr/bin/env python3
"""Render screens of the app for the docs, from the real app: the simulator
dumps what it draws in a run against the bot (tests/run_sim.sh -s), this adds
the texts with the firmware's LCD emulator and fonts (fw/App/apps/af_lcd.py).

    tests/run_sim.sh -s /sim/screens.bin 3
    python tools/render_preview.py tests/sim/screens.bin doc/preview.png
"""
import os, struct, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW = os.environ.get("FW", os.path.join(ROOT, "..", "fw"))
sys.path.insert(0, os.path.join(FW, "App", "apps"))
sys.dont_write_bytecode = True
from af_lcd import Lcd, png              # noqa: E402

MENU, HISTORY, AIM, OVER, BOOM = 1, 3, 7, 9, 11     # ST_* of ballistic.h


def screens(path):
    """(state, texts, Lcd) of each screen."""
    data, i = open(path, "rb").read(), 0
    while i < len(data):
        n, = struct.unpack_from("<I", data, i)
        d, i = data[i + 4:i + 4 + n], i + 4 + n
        lcd, texts, rest = Lcd(), [], d[1 + 128 * 8:]
        lcd.status = bytearray(d[1:129])
        lcd.fb = [bytearray(d[129 + 128 * k:257 + 128 * k]) for k in range(7)]
        while rest:
            kind, x, end, line = chr(rest[0]), rest[1], rest[2], rest[3]
            s, rest = rest[4:].split(b"\0", 1)
            s = s.decode("ascii")
            texts.append(s)
            if kind == "n":
                lcd.print_normal(s, x, end, line)
            else:
                lcd.print_tiny(s, x, line, kind == "s")
        yield d[0], texts, lcd


def main():
    shots = list(screens(sys.argv[1]))

    def pick(state, k=0, having=""):
        found = [lcd for st, texts, lcd in shots
                 if st == state and (not having or any(having in t for t in texts))]
        return found[min(k, len(found) - 1)]

    aims = [n for n, (st, _, _) in enumerate(shots) if st == AIM]
    # the last frame before our third shot: aimed, with the trail of the second
    ends = [n for n in aims if n + 1 < len(shots) and shots[n + 1][0] != AIM]
    booms = [n for n, (st, _, _) in enumerate(shots) if st == BOOM]
    png([pick(MENU), shots[ends[min(2, len(ends) - 1)]][2], shots[booms[5]][2],
         shots[ends[-1]][2], pick(OVER), pick(HISTORY)], sys.argv[2], scale=4, cols=2, gap=16)


if __name__ == "__main__":
    main()
