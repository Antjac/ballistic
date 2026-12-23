#!/usr/bin/env python3
"""Ballistic USB against the PC's player 2: the real app (tests/sim/usb_radio.c)
plays whole matches with the real Player2 class of tools/bal_player2.py, in
virtual time.  Run by tests/run_usb.sh:  usb_test.py <usb_radio> <tools dir>
"""
import multiprocessing
import os
import random
import struct
import subprocess
import sys

sys.path.insert(0, sys.argv[2])
import bal_player2 as p2    # noqa: E402

LIMIT_MS = 1200 * 1000      # virtual; a match takes a few minutes


def play(args):
    """match() for the process pool: only plain results go back."""
    r = match(*args)
    r["results"] = r.pop("pc").results
    return r


def match(mode, seed, loss=0.0, quit_turn=-1, junk=False, cut_ms=0):
    """cut_ms: the link is cut for that long from the PC's first shot on."""
    lines, cut_end = [], None
    rng = random.Random(seed)
    pc = p2.Player2(rng=rng, loss=loss, say=lines.append,
                    aim=lambda g: p2.bot_aim(g, rng, 4))
    if junk:
        pc.out += bytes([0xBA, 0x21, 0xBA]) + rng.randbytes(20)   # cut frame, noise
        pc.feed(b"\xba\x25\xba" + rng.randbytes(20))
    radio = subprocess.Popen([sys.argv[1], mode, str(seed), str(quit_turn)],
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE)
    now = 0
    while (head := radio.stdout.read(7)) and len(head) == 7 and now < LIMIT_MS:
        now, _state, n = struct.unpack("<IBH", head)
        data = radio.stdout.read(n)
        pc.now = now
        if cut_ms and cut_end is None and pc.state == p2.MATCH and pc.pending:
            cut_end = now + cut_ms
        if cut_end is not None:
            pc.loss = 1.0 if now < cut_end else loss
        pc.feed(data)
        pc.tick(now)
        radio.stdin.write(struct.pack("<H", len(pc.out)) + pc.out)
        radio.stdin.flush()
        pc.out.clear()
    if now >= LIMIT_MS:
        radio.kill()
    err = radio.communicate()[1].decode().split()
    if radio.returncode or len(err) % 3:
        raise RuntimeError(f"FAIL {mode} seed {seed}: radio exit {radio.returncode}, {err}\n"
                         + "\n".join(lines))
    *matches, (desync, lost, bye) = zip(*[map(int, err)] * 3)
    return dict(matches=matches, desync=desync, lost=lost, bye=bye,
                pc=pc, lines=lines, ms=now)


def rejoin():
    """The radio vanishes during a match, then joins again: a new match."""
    lines = []
    pc = p2.Player2(rng=random.Random(1), say=lines.append, aim=lambda g: (45, 60, 0, 0))

    def join():
        pc.feed(p2.ref.frame(p2.ref.T_JOIN, pc.my_session, 1, "F4AAA",
                             pc.my_seed.to_bytes(4, "little") + bytes([p2.ref.GAME_VERSION]) + p2.TAG))
    join()
    first, now = pc.session, 0
    while not pc.lost and now < 60000:
        now += 10
        pc.tick(now)
    pc.out.clear()
    for _ in range(300):
        now += 10
        pc.tick(now)
    invited = any(p2.ref.frame_open(bytes(pc.out[i:i + p2.ref.FRAME_LEN])) == p2.ref.T_INVITE
                  for i in range(0, len(pc.out), p2.ref.FRAME_LEN))
    join()
    ok = (invited and pc.state == p2.MATCH and pc.session != first
          and pc.game.turn == 0 and not pc.pending and not pc.lost)
    return ok, dict(lines=lines)


def main():
    failures, wins = 0, [0, 0, 0]

    def check(ok, what, r):
        nonlocal failures
        if not ok:
            failures += 1
            print(f"FAIL {what}\n  " + "\n  ".join(r["lines"][-8:]))

    series = ((0.0, 10), (0.2, 10), (0.4, 6))
    jobs = [(("host", "join")[i & 1], i + 1, loss, -1, i % 4 < 2)
            for loss, runs in series for i in range(runs)]
    jobs.append(("host", 3, 0.0, 2))
    jobs += [(mode, 3, 0.0, -1, False, 20000) for mode in ("host", "join")]
    with multiprocessing.Pool(min(4, os.cpu_count() or 1)) as pool:
        played = iter(pool.map(play, jobs, chunksize=1))

    for loss, runs in series:
        turns = resumed = longest = 0
        for i in range(runs):
            mode = ("host", "join")[i & 1]
            r = next(played)
            name = f"{mode} seed {i + 1} loss {loss}"
            done = r["results"]
            check(len(r["matches"]) == len(done) == 2, name + ": match and rematch not finished", r)
            for (winner, radio, state), (w, me, h, desync) in zip(r["matches"], done):
                check((w, h) == (winner, state), name + ": final states differ", r)
                check(me != radio, name + ": wrong roles", r)
                check(not desync and not r["desync"], name + ": DESYNC", r)
                wins[2 if w == 2 else int(w == me)] += 1
            check([m[1] for m in r["matches"]] == ([0, 1] if mode == "host" else [1, 0]),
                  name + ": sides not swapped", r)
            if loss == 0:
                check(not r["lost"], name + ": LINK LOST on a clean link", r)
            resumed += r["lost"]
            turns += sum(s.startswith("turn") for s in r["lines"])
            longest = max(longest, r["ms"])
        print(f"loss {loss:3.0%}: {2 * runs} matches, {turns} shots, "
              f"LINK LOST then resumed in {resumed}, longest {longest / 1000:.0f} s")

    r = next(played)
    check(any("left the game" in s for s in r["lines"]), "radio quits: BYE not seen", r)
    print("radio quits at turn 2: the PC saw it")
    for mode in ("host", "join"):
        r = next(played)
        done = r["results"]
        check(any("answers again" in s for s in r["lines"]) and len(done) >= 1
              and [(m[0], m[2]) for m in done] == [(m[0], m[2]) for m in r["matches"]]
              and not done[0][3] and not r["desync"], mode + ": link cut for 20 s", r)
    ok, r = rejoin()
    check(ok, "radio gone, then joins again", r)
    print("link cut for 20 s: match resumed; radio gone: it can join again")
    print(f"wins: radio {wins[0]}, PC {wins[1]}, draws {wins[2]}")
    if failures:
        raise SystemExit(f"{failures} check(s) FAILED")
    print("OK: Ballistic USB and bal_player2.py agree")


if __name__ == "__main__":
    main()
