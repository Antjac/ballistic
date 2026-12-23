#!/usr/bin/env python3
"""Ballistic - decode the frames in a recording of the UV-K5 physical layer.

Input: a WAV file of the FM discriminator output, as an SDR program records it
in NFM mode (or a receiver's flat audio output).  For the best results turn
de-emphasis off and give the audio at least 5 kHz of bandwidth: the signal is
1200-baud 2-FSK, a square wave at 600 Hz on a preamble.

    python3 tools/bal_decode.py recording.wav [--all] [--bits]

Prints one line per frame: time, callsign, frame type and its fields.  --all
also prints the frames whose CRC fails; --bits shows which bit order and
polarity matched.

Only the Python standard library is needed.  The frame format is described in
doc/PROTOCOL.md; this decoder is written from that document.

How it works: remove the DC offset, low-pass, slice, recover the bit clock
from the transitions, then look for the 4-byte sync word 1A CF FC 1D.  The
BK4819's bit order and byte order on the air are not documented, and an SDR
may invert the polarity, so every combination is tried and the frame's own
CRC tells which one is right.
"""
import array
import sys
import wave

BAUD = 1200
FRAME_LEN = 24
MAGIC = 0xBA
SYNC = bytes([0x1A, 0xCF, 0xFC, 0x1D])
TYPES = {1: "INVITE", 2: "JOIN", 3: "SHOT", 4: "ACK", 5: "BYE", 6: "PING", 7: "REMATCH"}


def crc16(data, crc=0xFFFF):
    """CRC-16/CCITT-FALSE."""
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def read_wav(path):
    """Mono samples as floats in -1..1 (first channel), and the sample rate."""
    with wave.open(path, "rb") as w:
        rate, width, chans = w.getframerate(), w.getsampwidth(), w.getnchannels()
        raw = w.readframes(w.getnframes())
    if width == 1:
        s = [(b - 128) / 128.0 for b in raw]
    elif width == 2:
        s = [v / 32768.0 for v in array.array("h", raw)]
    elif width == 4:
        s = [v / 2147483648.0 for v in array.array("i", raw)]
    else:
        sys.exit(f"unsupported sample width: {width * 8} bits")
    return s[::chans], rate


def moving_average(x, n):
    """Centred moving average over n samples."""
    n = max(1, int(n))
    out, acc, half = [0.0] * len(x), 0.0, n // 2
    pref = [0.0]
    for v in x:
        acc += v
        pref.append(acc)
    for i in range(len(x)):
        a, b = max(0, i - half), min(len(x), i - half + n)
        out[i] = (pref[b] - pref[a]) / (b - a)
    return out


def slice_bits(x, rate):
    """Hard bits with their sample index: resynchronise the bit clock on every
    transition, sample in the middle of each bit."""
    sps = rate / BAUD
    dc = moving_average(x, sps * 32)                  # remove the offset
    y = moving_average([a - b for a, b in zip(x, dc)], sps / 2)
    bits, where = [], []
    prev = y[0] > 0
    next_at = sps / 2
    for i, v in enumerate(y):
        cur = v > 0
        if cur != prev:
            next_at = i + sps / 2
            prev = cur
        if i >= next_at:
            bits.append(1 if cur else 0)
            where.append(i)
            next_at += sps
    return bits, where


def byte_bits(b, msb_first):
    r = range(7, -1, -1) if msb_first else range(8)
    return [(b >> k) & 1 for k in r]


def bits_byte(bits, msb_first):
    v = 0
    for k, bit in enumerate(bits):
        v |= bit << (7 - k if msb_first else k)
    return v


def variants():
    """(name, sync bit pattern, msb_first, swap) for every bit order, sync
    byte order and polarity.  swap: the data's 16-bit words are sent high
    byte first, like the sync word's registers."""
    swapped = bytes([SYNC[1], SYNC[0], SYNC[3], SYNC[2]])
    for msb in (True, False):
        for swap, sync in ((True, SYNC), (False, swapped)):
            pattern = [x for b in sync for x in byte_bits(b, msb)]
            for inv in (False, True):
                name = f"{'MSB' if msb else 'LSB'} first, sync {sync.hex()}{', inverted' if inv else ''}"
                yield name, [x ^ inv for x in pattern], msb, swap, inv


def find_frames(bits):
    """(bit index, frame bytes, variant name) for every sync word found."""
    found = []
    text = "".join(map(str, bits))
    for name, pattern, msb, swap, inv in variants():
        n = len(pattern)
        need = n + FRAME_LEN * 8
        key = "".join(map(str, pattern))
        i = text.find(key)
        while 0 <= i <= len(bits) - need:
            at, i = i, text.find(key, i + 1)
            data = bits[at + n:at + need]
            raw = bytes(bits_byte([x ^ inv for x in data[k:k + 8]], msb)
                        for k in range(0, len(data), 8))
            orders = (raw, bytes(raw[k ^ 1] for k in range(FRAME_LEN)))
            best = None
            for f in (orders[1], orders[0]) if swap else orders:
                if f[0] == MAGIC and crc16(f[:22]) == f[22] | f[23] << 8:
                    best = f
                    break
            found.append((at + n, best or orders[1 if swap else 0], name, best is not None))
    found.sort()
    return found


def describe(f):
    ver, t = f[1] >> 4, f[1] & 15
    call = f[5:11].rstrip(b"\0").decode("ascii", "replace")
    session = f[2] | f[3] << 8
    p = f[11:22]
    head = f"{call:<6} {TYPES.get(t, f'type {t}'):<6} session {session:04x} seq {f[4]:3d}"
    if ver != 2:
        head += f" (protocol v{ver})"
    if t in (1, 2):
        seed = int.from_bytes(p[0:4], "little")
        tag = p[5:11].decode("ascii", "replace")
        return f"{head}  seed {seed:08x} game v{p[4]} tag {tag}"
    if t == 3:
        more = f" weapon {p[5]} x {p[6]} fuel {p[7]}" if p[5] < 4 else ""    # since 0.4
        return f"{head}  turn {p[0]} angle {p[1]} power {p[2]} hash {p[3] | p[4] << 8:04x}{more}"
    if t == 7:
        return f"{head}  seed {int.from_bytes(p[:4], 'little'):08x}"
    if t == 4:
        return f"{head}  acks seq {p[0]} ({TYPES.get(p[1], p[1])})"
    return head


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    if len(args) != 1:
        sys.exit(__doc__)
    samples, rate = read_wav(args[0])
    if rate < 4 * BAUD:
        sys.exit(f"sample rate too low: {rate} Hz (at least {4 * BAUD} Hz)")
    bits, where = slice_bits(samples, rate)
    good = 0
    for i, f, name, ok in find_frames(bits):
        if not ok and "--all" not in argv:
            continue
        t = where[min(i, len(where) - 1)] / rate
        line = f"{t:8.2f} s  {describe(f) if ok else 'bad CRC ' + f.hex(' ')}"
        if "--bits" in argv:
            line += f"  [{name}]"
        print(line)
        good += ok
    print(f"{good} frame(s) decoded", file=sys.stderr)
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
