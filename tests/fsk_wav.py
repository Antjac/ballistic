#!/usr/bin/env python3
"""Test tools/bal_decode.py on synthetic recordings of the UV-K5 physical
layer (doc/PROTOCOL.md, "On the air"): a few frames of a match, written as
FM-discriminator audio with every bit order, byte order and polarity the
decoder accepts, plus noise, a DC offset, a slow drift and a clock error.

This checks the decoder against our reading of the BK4819 settings, not
against a real radio: a recording of the air is still needed for that.
"""
import array
import os
import random
import sys
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import bal_ref as ref       # noqa: E402
import bal_decode as dec    # noqa: E402

RATE = 48000
TAG = b"BAL0.2"


def match_frames():
    """An INVITE, a JOIN and its ACK, one SHOT and its ACK, a BYE."""
    seed = 0xC0FFEE42
    hello = seed.to_bytes(4, "little") + bytes([ref.GAME_VERSION]) + TAG
    g = ref.Game(seed)
    shot = bytes([0, 45, 60]) + g.hash().to_bytes(2, "little")
    return [
        ref.frame(ref.T_INVITE, 0x5A17, 1, "F4ABC", hello),
        ref.frame(ref.T_JOIN, 0x5A17, 1, "F1XYZ", hello),
        ref.frame(ref.T_ACK, 0x5A17, 2, "F4ABC", bytes([1, ref.T_JOIN])),
        ref.frame(ref.T_SHOT, 0x5A17, 3, "F4ABC", shot),
        ref.frame(ref.T_ACK, 0x5A17, 2, "F1XYZ", bytes([3, ref.T_SHOT])),
        ref.frame(ref.T_BYE, 0x5A17, 3, "F1XYZ"),
    ]


def on_air(frame, msb, swap):
    """The bits of one burst: preamble, sync word, data, hardware CRC.  swap:
    the chip sends each 16-bit register high byte first."""
    def words(b):
        return bytes(b[k ^ 1] for k in range(len(b))) if swap else b
    regs = bytes([0xCF, 0x1A, 0x1D, 0xFC])        # REG_5A, REG_5B, low first
    raw = bytes([0xAA] * 7) + words(regs) + words(frame) + b"\x5e\x11"
    return [x for b in raw for x in dec.byte_bits(b, msb)]


def synth(path, msb, swap, invert, rng):
    sps = RATE / (dec.BAUD * (1 + rng.uniform(-0.002, 0.002)))   # clock error
    level = -0.4 if invert else 0.4
    sig = [0.0] * int(RATE * 0.3)
    for f in match_frames():
        start = len(sig)
        for i, bit in enumerate(on_air(f, msb, swap)):
            end = start + int(round(sps * (i + 1)))
            sig += [level if bit else -level] * (end - len(sig))
        sig += [0.0] * int(RATE * rng.uniform(0.2, 0.6))
    smooth = dec.moving_average(sig, RATE / dec.BAUD / 3)      # band-limited
    out = []
    for k, v in enumerate(smooth):
        drift = 0.1 * ((k / RATE) % 2.0 - 1.0)                  # slow DC drift
        out.append(v + 0.15 + drift + rng.gauss(0, 0.08))
    pcm = array.array("h", (max(-32767, min(32767, int(v * 30000))) for v in out))
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm.tobytes())


def main():
    rng = random.Random(1)
    os.makedirs(os.path.join(HERE, "out"), exist_ok=True)
    want = match_frames()
    failed = 0
    for msb in (True, False):
        for swap in (True, False):
            for invert in (False, True):
                path = os.path.join(HERE, "out", "air.wav")
                synth(path, msb, swap, invert, rng)
                samples, rate = dec.read_wav(path)
                bits, _ = dec.slice_bits(samples, rate)
                got = [f for _, f, _, ok in dec.find_frames(bits) if ok]
                label = f"{'MSB' if msb else 'LSB'} first, {'high' if swap else 'low'} byte first, {'inverted' if invert else 'normal'}"
                if got == want:
                    print(f"OK    {label}: {len(got)} frames")
                else:
                    failed += 1
                    print(f"FAIL  {label}: {len(got)} of {len(want)} frames")
    for f in want:
        print("      " + dec.describe(f))
    print("FAIL: decoder" if failed else "OK: decoder reads every variant")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
