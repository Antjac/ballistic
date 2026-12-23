#!/usr/bin/env python3
"""Ballistic - player 2 on a PC, through the radio's USB-C serial port.

The radio (UV-K5 V3 / UV-K1) runs "Ballistic USB" (dist/BallisticUSB.app),
which sends its frames to the USB port instead of the air.  This script is the
other radio: it answers a HOST GAME, and invites a JOIN GAME.

    python tools/bal_player2.py                  # a bot plays
    python tools/bal_player2.py --manual         # you play, from the keyboard
    python tools/bal_player2.py --loss 0.3 -v    # lose frames, show them all

Needs pyserial (pip install pyserial).  UV Studio and K5Viewer must be closed:
only one program can hold the port.  Ctrl+C quits (the radio is told).

The rules and the frames come from the reference, tests/bal_ref.py; the link
follows doc/PROTOCOL.md, section 4.
"""
import argparse
import os
import queue
import random
import sys
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tests"))
import bal_ref as ref   # noqa: E402

USB_VID, USB_PID = 0x36B7, 0xFFFF       # the F4HWN firmware's USB serial port
TAG = b"BAL0.4"
INVITE_MS = 2000                        # a cable: no air time to spare
ACK_WAIT_MS, TRIES = 1400, 6            # as the radio
STEP_MS, BOOM_MS = 20, 400              # the radio's animation of a shot
THINK_MS = 1000
PING_MS = 45000                         # silence before "still there?"
NAMES = {1: "INVITE", 2: "JOIN", 3: "SHOT", 4: "ACK", 5: "BYE", 6: "PING", 7: "REMATCH"}
WEAPONS = ("shell", "big", "triple", "drill")

LOBBY, JOINING, MATCH = "lobby", "joining", "match"


def int8(v):
    return (v + 128 & 0xFF) - 128


def simulate(game, angle, power, weapon):
    """Play a shot on game.  Returns (weapon really fired, impacts, steps)."""
    weapon, impacts, steps = game.load(weapon), [], 0
    for n in range(ref.WEAPONS[weapon][4]):
        s = game.fire(angle, power, weapon, n)
        while (res := game.step(s)) == ref.FLYING:
            pass
        steps += s["steps"]
        if res == ref.IMPACT:
            impacts.append((s["x"] >> 8, s["y"] >> 8))
            game.explode(*impacts[-1], weapon)
    game.next_turn()
    return weapon, impacts, steps


def bot_aim(game, rng, error):
    """The best shot by brute force, then spoiled by up to `error`.  Returns
    (angle, power, weapon, columns to move)."""
    me = game.turn & 1
    left = game.tank_x[me] > game.tank_x[me ^ 1]
    best, found = -1000, (135 if left else 45, 60)
    for a in range(10, 86, 3):
        angle = 180 - a if left else a
        for power in range(20, 101, 3):
            s = game.fire(angle, power)
            while (res := game.step(s)) == ref.FLYING:
                pass
            if res != ref.IMPACT:
                continue
            x, y = s["x"] >> 8, s["y"] >> 8
            hurt = []
            for i in (me, me ^ 1):
                d = max(abs(x - game.tank_x[i]), abs(y - (game.tank_y(i) - 2)))
                hurt.append(max(0, ref.WEAPONS[ref.SHELL][1] - d))
            # damage first, then the distance to the target
            score = 100 * (hurt[1] - 2 * hurt[0]) - abs(x - game.tank_x[me ^ 1])
            if score > best:
                best, found = score, (angle, power)
    angle = found[0] + rng.randint(-error, error)
    power = found[1] + rng.randint(-error, error)
    # a special weapon now and then, when the shot should hit
    weapon = rng.randrange(8) if best > 0 else ref.SHELL
    if weapon >= len(WEAPONS) or weapon and not game.ammo[me][weapon - 1]:
        weapon = ref.SHELL
    return max(0, min(180, angle)), max(1, min(100, power)), weapon, 0


class Player2:
    """The other radio, without any I/O: feed() it the received bytes, call
    tick() often, and send what is in `out`.  Times are in ms."""

    def __init__(self, call="PC", aim=None, rng=None, loss=0.0, verbose=False, say=print):
        self.call, self.rng, self.loss = call, rng or random.Random(), loss
        self.aim = aim or (lambda game: bot_aim(game, self.rng, 4))
        self.verbose, self.say = verbose, say
        self.out, self.buf = bytearray(), bytearray()
        self.now = self.seq = 0
        self.state, self.game, self.me, self.session = LOBBY, None, 0, 0
        self.peer, self.desync, self.results = "", False, []
        self.pending = None             # (frame, seq) waiting for its ACK
        self.tries = self.deadline = self.play_at = 0
        self.finished = False           # the last match ended, a rematch may come
        self.heard = 0
        self.lost = False               # our shot is not acknowledged after TRIES
        self.lobby()

    # ---- link ----

    def lobby(self):
        """Wait for a radio.  The last match is kept, to acknowledge its
        last shot again if our ACK got lost."""
        self.state, self.pending, self.lost = LOBBY, None, False
        self.new_invite()
        self.say("Waiting for the radio: 2 HOST GAME or 3 JOIN GAME in Ballistic USB.")

    def new_invite(self):
        self.my_session = self.rng.randrange(1 << 16)
        self.my_seed = self.rng.randrange(1 << 32)
        self.invite_at = self.now + INVITE_MS

    def invite(self):
        if self.now >= self.invite_at:
            self.invite_at = self.now + INVITE_MS
            self.send(ref.T_INVITE, self.my_seed.to_bytes(4, "little") +
                      bytes([ref.GAME_VERSION]) + TAG, self.my_session)

    def delivered(self):
        """Our last reliable frame has reached the radio."""
        if self.lost:
            self.say("The radio answers again.")
        self.pending, self.lost = None, False

    def log(self, arrow, f, note=""):
        if self.verbose:
            self.say(f"  {self.now / 1000:8.2f} s {arrow} {NAMES.get(f[1] & 15, '?'):6} "
                     f"seq {f[4]:3} {f[11:22].hex(' ')}{note}")

    def put(self, f):
        lost = self.rng.random() < self.loss
        self.log("->", f, "  (lost on purpose)" if lost else "")
        if not lost:
            self.out += f

    def send(self, ftype, payload=b"", session=None, reliable=False):
        self.seq = (self.seq + 1) & 0xFF
        f = ref.frame(ftype, self.session if session is None else session,
                      self.seq, self.call, payload)
        if reliable:
            self.pending, self.tries = (f, self.seq), 0
            self.deadline = self.now + ACK_WAIT_MS
        self.put(f)

    def ack(self, f):
        self.send(ref.T_ACK, bytes([f[4], f[1] & 15]), int.from_bytes(f[2:4], "little"))

    def feed(self, data):
        self.buf += data
        while len(self.buf) >= ref.FRAME_LEN:
            f = bytes(self.buf[:ref.FRAME_LEN])
            ftype = ref.frame_open(f)
            if not ftype:
                del self.buf[0]         # find the next frame, wherever it is
                continue
            del self.buf[:ref.FRAME_LEN]
            lost = self.rng.random() < self.loss
            self.log("<-", f, "  (lost on purpose)" if lost else "")
            if not lost:
                self.on_frame(ftype, f)

    def on_frame(self, ftype, f):
        p, session = f[11:22], int.from_bytes(f[2:4], "little")
        self.heard = self.now
        call = f[5:11].rstrip(b"\0").decode("ascii", "replace")
        if ftype == ref.T_INVITE:
            # During a match too: the radio has left it and hosts another.
            if self.state == JOINING or p[4] != ref.GAME_VERSION:
                return
            self.session, self.peer, self.lost = session, call, False
            self.seed = int.from_bytes(p[:4], "little")
            self.state = JOINING
            self.send(ref.T_JOIN, p[:5] + TAG, reliable=True)
        elif ftype == ref.T_JOIN:
            if (self.state == LOBBY or self.lost) and session == self.my_session:
                self.ack(f)
                self.pending, self.lost = None, False
                self.session, self.peer, self.seed = session, call, self.my_seed
                self.start(0)
            elif self.state == MATCH and session == self.session:
                self.ack(f)             # our ACK got lost
        elif ftype == ref.T_REMATCH and self.game:
            if self.state == MATCH and session == (self.session - 1) & 0xFFFF:
                self.ack(f)             # our ACK got lost
            elif session == self.session:
                if self.state == MATCH and self.game.winner() != ref.NONE:
                    self.delivered()    # it saw our last shot
                    self.end_of_turn()
                if self.state == LOBBY and self.finished:
                    self.ack(f)
                    self.session = (session + 1) & 0xFFFF
                    self.seed = int.from_bytes(p[:4], "little")
                    self.start(self.me ^ 1)     # sides are swapped
        elif session != self.session:
            return
        elif ftype == ref.T_PING:
            if self.state == MATCH:
                self.ack(f)
        elif ftype == ref.T_ACK:
            if self.pending and p[0] == self.pending[1]:
                self.delivered()
                if self.state == JOINING:
                    self.start(1)
                elif self.state == MATCH:
                    self.end_of_turn()
        elif ftype == ref.T_SHOT and self.game:
            ahead = int8(p[0] - self.game.turn)
            if ahead > 0 or (ahead == 0 and (self.state != MATCH or self.my_turn())):
                return                  # not now: the radio repeats it
            self.ack(f)
            if ahead == 0:
                self.delivered()        # its shot implies ours arrived
                self.game.tank_x[self.me ^ 1] = max(6, min(121, p[6]))
                self.game.fuel[self.me ^ 1] = p[7]
                if int.from_bytes(p[3:5], "little") != self.game.hash():
                    self.desync = True
                    self.say("DESYNC: the radio's game state differs from ours!")
                self.shoot(p[1], p[2], p[5])
                self.end_of_turn()
        elif ftype == ref.T_BYE:
            if self.state == MATCH and self.game.winner() != ref.NONE:
                self.pending = None     # it leaves after our winning shot
                self.end_of_turn()
            self.finished = False
            if self.state == MATCH:
                self.say(f"{self.peer} left the game.")
                self.lobby()

    # ---- game ----

    def my_turn(self):
        return self.game.turn & 1 == self.me

    def start(self, me):
        self.me, self.game, self.state = me, ref.Game(self.seed), MATCH
        self.desync = self.finished = self.lost = False
        self.pending = None
        self.heard = self.now
        self.say(f"Match against {self.peer or '?'}: seed {self.seed:08x}, "
                 f"you are the tank on the {'right' if me else 'left'}, "
                 f"{'the radio' if me else 'the PC'} shoots first.")
        self.play_at = self.now + THINK_MS

    def shoot(self, angle, power, weapon):
        who = "PC   " if self.my_turn() else "radio"
        turn = self.game.turn
        weapon, impacts, steps = simulate(self.game, angle, power, weapon)
        hp = self.game.hp
        self.say(f"turn {turn:3}  {who} A{angle} P{power} {WEAPONS[weapon]}: "
                 f"{'impact at ' + ' '.join(f'{x},{y}' for x, y in impacts) if impacts else 'out of the field'}, "
                 f"hit points: PC {hp[self.me]}, radio {hp[self.me ^ 1]}")
        # let the radio show the shot before we play the next one
        self.play_at = self.now + steps * STEP_MS + len(impacts) * BOOM_MS + THINK_MS
        self.heard = self.play_at       # its turn starts about then

    def end_of_turn(self):
        w = self.game.winner()
        if w == ref.NONE or self.pending:
            return                      # the last shot must reach the radio
        self.results.append((w, self.me, self.game.hash(), self.desync))
        self.say("DRAW" if w == ref.DRAW else
                 "The PC wins." if w == self.me else "The radio wins.")
        self.lobby()
        self.finished = True
        self.say("Or MENU on the radio for a rematch.")

    def tick(self, now):
        self.now = now
        if self.lost:
            self.invite()               # the radio may have left the match
        if self.pending:
            if now - self.deadline < 0:
                return
            if self.tries >= TRIES and not self.lost:
                if self.state == JOINING:
                    self.say("Link lost: the radio does not answer.")
                    self.lobby()
                    return
                # The match stays open and the shot is repeated until the
                # radio answers, or starts another match.
                self.say("Link lost: the radio does not answer, still trying.")
                self.lost = True
                self.new_invite()
            self.tries += 1
            self.deadline = now + ACK_WAIT_MS
            self.put(self.pending[0])
        elif self.state == LOBBY:
            self.invite()
        elif self.state == MATCH and self.my_turn() and now >= self.play_at:
            shot = self.aim(self.game)
            if shot is None:            # the human has not decided yet
                return
            angle, power, weapon, columns = shot
            for _ in range(abs(columns)):
                self.game.move(1 if columns > 0 else -1)
            h = self.game.hash()
            self.send(ref.T_SHOT, bytes([self.game.turn, angle, power, h & 255, h >> 8,
                      weapon, self.game.tank_x[self.me], self.game.fuel[self.me]]), reliable=True)
            self.shoot(angle, power, weapon)
        elif self.state == MATCH and not self.my_turn() and now - self.heard > PING_MS:
            self.send(ref.T_PING, reliable=True)

    def quit(self):
        if self.state == MATCH or self.finished:
            self.loss = 0
            self.send(ref.T_BYE)


# ---- keyboard ----

def field(game):
    """The field in text: one character for 2 x 4 pixels."""
    rows = []
    for y in range(0, ref.H, 4):
        row = ["#" if min(game.ground[x], game.ground[x + 1]) < y + 4 else " "
               for x in range(0, ref.W, 2)]
        for i in range(2):
            if (game.tank_y(i) - 1) // 4 == y // 4:
                row[game.tank_x[i] // 2] = str(i + 1)
        rows.append("|" + "".join(row) + "|")
    return "\n".join(rows)


class Keyboard:
    """Asks for "angle power weapon move" without blocking the link."""

    def __init__(self):
        self.lines, self.asked = queue.Queue(), None
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in sys.stdin:
            self.lines.put(line)

    def __call__(self, game):
        key = (game.seed, game.turn)
        if self.asked != key:
            self.asked = key
            while not self.lines.empty():       # typed before our turn
                self.lines.get()
            w = game.wind
            print(field(game))
            print(f"You are tank {(game.turn & 1) + 1}.  Wind: "
                  f"{'none' if not w else f'{abs(w)} to the ' + ('right' if w > 0 else 'left')}")
            me = game.turn & 1
            print("Weapons: 0 shell, " + ", ".join(
                f"{i} {WEAPONS[i]} x{game.ammo[me][i - 1]}" for i in (1, 2, 3))
                + f".  Fuel: {game.fuel[me]}")
            self.prompt()
        try:
            line = self.lines.get_nowait()
        except queue.Empty:
            return None
        try:
            angle, power, weapon, columns = (list(map(int, line.split())) + [0, 0])[:4]
            if 0 <= angle <= 180 and 1 <= power <= 100 and 0 <= weapon < len(WEAPONS):
                return angle, power, weapon, columns
        except ValueError:
            pass
        self.prompt()
        return None

    @staticmethod
    def prompt():
        print("angle (0 right, 90 up, 180 left), power (1-100), then if you like the weapon "
              "(0-3) and columns to move (- left), e.g. 135 60 or 135 60 1 -5: ",
              end="", flush=True)


# ---- main ----

def find_port(list_ports):
    ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == (USB_VID, USB_PID)]
    if len(ports) == 1:
        return ports[0]
    sys.exit("No radio on USB: is it switched on, with a data cable?" if not ports else
             f"Several radios ({', '.join(ports)}): choose one with --port.")


def main():
    ap = argparse.ArgumentParser(description="Ballistic: player 2 on a PC, through USB.")
    ap.add_argument("--port", help="serial port, e.g. COM7 (default: find the radio)")
    ap.add_argument("--manual", action="store_true", help="play from the keyboard")
    ap.add_argument("--error", type=int, default=4, metavar="N",
                    help="the bot misses its aim by up to N degrees / power units (default 4)")
    ap.add_argument("--call", default="PC", help="name shown on the radio, 6 characters at most")
    ap.add_argument("--loss", type=float, default=0.0, metavar="P",
                    help="lose each frame with this probability, both ways (0 to 1)")
    ap.add_argument("-v", "--verbose", action="store_true", help="show every frame")
    args = ap.parse_args()
    if not (args.call.isascii() and 1 <= len(args.call) <= 6):
        ap.error("--call: 1 to 6 ASCII characters")
    if args.error < 0 or not 0 <= args.loss <= 1:
        ap.error("--error must be >= 0 and --loss between 0 and 1")
    try:
        import serial
        from serial.tools import list_ports
    except ImportError:
        sys.exit("pyserial is missing: python -m pip install pyserial")

    rng = random.Random()
    aim = Keyboard() if args.manual else lambda game: bot_aim(game, rng, args.error)
    name = args.port or find_port(list_ports)
    try:
        port = serial.Serial(name, 38400, timeout=0.01, write_timeout=1)
    except serial.SerialException as e:
        sys.exit(f"Cannot open {name} (UV Studio or K5Viewer still open?): {e}")
    print(f"Radio on {name}.  Ctrl+C quits.")
    p2 = Player2(args.call, aim, rng, args.loss, args.verbose)
    t0 = time.monotonic()

    def flush():
        if p2.out:
            port.write(bytes(p2.out))
            p2.out.clear()

    try:
        while True:
            data = port.read(1)
            p2.now = int((time.monotonic() - t0) * 1000)
            p2.feed(data + port.read(port.in_waiting) if data else b"")
            p2.tick(p2.now)
            flush()
    except KeyboardInterrupt:
        p2.quit()
        flush()
        port.flush()
        print("\nBye.")
    except serial.SerialException as e:
        sys.exit(f"\nUSB link lost (radio unplugged or switched off?): {e}")
    finally:
        port.close()


if __name__ == "__main__":
    main()
