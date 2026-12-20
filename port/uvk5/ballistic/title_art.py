#!/usr/bin/env python3
# Ballistic title screen, drawn at build time on the firmware's app_art Canvas
# (128x64: page 0 = status line, pages 1..7 = frame buffer).
#
#   ART_TITLE: the whole splash screen (1024 B). Its first ART_LOGO_LEN bytes
#   (status line + 2 frame-buffer pages) hold the logo alone, and the menu
#   screens reuse them as a header.
#   Page 7 stays blank: the app blinks "PRESS MENU" there.
import math
from app_art import Canvas, line, W

LOGO_PAGES = 3                    # status line + fb lines 0..1


def ground_y(x):
    """Rolling hills, flat under the two tanks."""
    for tx in (18, 110):
        if abs(x - tx) <= 9:
            x = tx
    return round(45 + 6 * math.sin(x / 15.0 - 0.9) + 2 * math.sin(x / 6.0 + 1.0))


def tank(cv, x, facing, angle_deg):
    """A tank twice the in-game size, resting on the ground at column x."""
    y = ground_y(x)
    for i in range(-6, 7):                          # tracks: wheels and links
        cv.set(x + i, y - 1, 1 if i % 2 == 0 or abs(i) == 6 else 0)
    cv.rect(x - 7, y - 4, x + 7, y - 2)             # hull
    cv.rect(x - 3, y - 7, x + 3, y - 5)             # turret
    a = math.radians(angle_deg)
    ex = x + round(10 * math.cos(a)) * facing
    ey = y - 6 - round(10 * math.sin(a))
    pts = set()
    line(pts, x, y - 6, ex, ey)
    line(pts, x, y - 7, ex, ey - 1)                 # 2 px thick barrel
    for px, py in pts:
        cv.set(px, py)
    return ex, ey - 1


def title_canvas():
    cv = Canvas()
    cv.word("BALLISTIC", 2, kx=0.82, ky=1.0)

    # Hills: solid crest, dithered body down to the prompt page.
    for x in range(W):
        top = ground_y(x)
        for y in range(top, 56):
            if y == top or (x + y) % 2 == 0:
                cv.set(x, y)

    mx, my = tank(cv, 18, 1, 40)
    tank(cv, 110, -1, 35)

    # Dotted trajectory from the muzzle, peaking under the logo, landing short
    # of the right tank.
    land_x, peak_y = 89, 23
    land_y = ground_y(land_x) - 1
    n = 60
    for i in range(0, n + 1):
        t = i / n
        x = mx + (land_x - mx) * t
        # parabola through the muzzle and the landing point, apex peak_y
        base = my + (land_y - my) * t
        y = base - 4 * (min(my, land_y) - peak_y) * t * (1 - t)
        if i % 3 == 0:
            cv.set(round(x), round(y))

    # Explosion at the landing point: a burst of short rays.
    cx, cy = land_x, land_y - 2
    for k in range(10):
        a = 2 * math.pi * k / 10 + 0.2
        r0, r1 = 3, 6 + (k % 2) * 2
        line_pts = set()
        line(line_pts, cx + round(r0 * math.cos(a)), cy - round(r0 * math.sin(a)),
             cx + round(r1 * math.cos(a)), cy - round(r1 * math.sin(a)))
        for px, py in line_pts:
            if py < 56:
                cv.set(px, py)
    cv.rect(cx - 1, cy - 1, cx + 1, cy + 1)
    return cv


def add_title(a, preview_png=None):
    cv = title_canvas()
    pages = cv.pages()                    # checks that page 7 is blank
    a.raw("ART_TITLE", pages)
    a.const("ART_LOGO_LEN", LOGO_PAGES * W)
    if preview_png:
        write_png(cv, preview_png)


def write_png(cv, path, scale=3):
    """LCD-like preview (dark pixels on a pale panel) as a PNG."""
    import struct, zlib
    rows = []
    for y in range(64):
        r = b"\0" + bytes((40 if cv.px[y][x] else 200) for x in range(W) for _ in range(scale))
        rows += [r] * scale
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", W * scale, 64 * scale, 8, 0, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(b"".join(rows)))
                + chunk(b"IEND", b""))
