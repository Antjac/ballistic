#!/usr/bin/env python3
"""Render in-game screens as the UV-K5 app draws them, for the docs.

Uses the Python reference (tests/bal_ref.py) for the game and the firmware's
LCD emulator and fonts (fw/App/apps/af_lcd.py), and mirrors draw_game() /
draw_status() of port/uvk5/ballistic/ballistic_app.c: keep both in step.

    python tools/render_preview.py doc/preview.png
"""
import os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW = os.environ.get("FW", os.path.join(ROOT, "..", "fw"))
sys.path.insert(0, os.path.join(FW, "App", "apps"))
sys.path.insert(0, os.path.join(ROOT, "tests"))
sys.dont_write_bytecode = True
from af_lcd import Lcd, png              # noqa: E402
from bal_ref import Game, sin_q14, FLYING  # noqa: E402

BAR_LEN = 27                              # 2 sides + 25 fill columns (hp / 4)
WIND_X = 80                               # centre of the wind arrow


def bar(lcd, x0, step, hp):
    """Hit-point gauge in the status line, growing from x0 in direction step."""
    fill = hp >> 2
    for i in range(BAR_LEN):
        m = 0x7E if i in (0, BAR_LEN - 1) or 1 <= i <= fill else 0x42
        lcd.status[x0 + step * i] |= m


def wind_arrow(lcd, w):
    """Arrow centred on WIND_X, 4 px per wind unit (+2), head downwind."""
    if not w:
        lcd.status[WIND_X] |= 0x18           # calm: a dot
        return
    s = 1 if w > 0 else -1
    n = 4 * abs(w) + 2                       # 6..22 px
    x = WIND_X - s * (n >> 1)
    for i in range(n + 1):
        d = n - i                            # distance to the tip
        lcd.status[x + s * i] |= HEAD[d] if d < len(HEAD) else 0x18


HEAD = (0x18, 0x3C, 0x7E)                    # tip, then wider: rows 3-4, 2-5, 1-6


def draw(game, angle, power, shot=None):
    lcd = Lcd()
    for x in range(128):                      # dithered ground, solid crest
        top = game.ground[x]
        for y in range(top, 56):
            if y == top or (x + y) % 2 == 0:
                lcd.pixel(False, x, y)
    who = game.turn & 1
    for i in range(2):
        tx, ty = game.tank_x[i], game.tank_y(i)
        lcd.draw_line(tx - 1, ty - 4, tx + 1, ty - 4)
        for y in range(ty - 3, ty):
            lcd.draw_line(tx - 3, y, tx + 3, y)
        if game.hp[i]:
            a = angle[i]
            lcd.draw_line(tx, ty - 4, tx + ((5 * sin_q14(a + 90)) >> 14),
                          ty - 4 - ((5 * sin_q14(a)) >> 14))
        if i == who:                          # shooter marker
            for k in range(3):
                lcd.draw_line(tx - 2 + k, ty - 13 + k, tx + 2 - k, ty - 13 + k)
    if shot:
        for (px, py) in shot:
            lcd.pixel(False, px, py)
    bar(lcd, 0, 1, game.hp[0])
    bar(lcd, 127, -1, game.hp[1])
    lcd.print_tiny("A%d P%d" % (angle[who], power[who]), 30, 1, True)
    wind_arrow(lcd, game.wind)
    return lcd


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "doc", "preview.png")
    g = Game(42)
    angle, power = [50, 135], [70, 60]
    s = g.fire(angle[0], power[0])
    pts = []
    while g.step(s) == FLYING:
        pts.append((s["x"] >> 8, s["y"] >> 8))
    first = draw(g, angle, power, pts[::3])   # player 1's shot in flight
    g.explode(s["x"] >> 8, s["y"] >> 8)
    second = draw(g, angle, power)            # player 2 aiming, after the hit
    png([first, second], out, scale=4, cols=2, gap=16)


if __name__ == "__main__":
    main()
