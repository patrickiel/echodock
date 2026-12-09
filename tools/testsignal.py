# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Patrick Demichiel
"""Writes the test signal to play through a real module, so that its recording can be measured against Echo Dock.

python3 -I tools/testsignal.py out.wav [rate]   (default 48000 Hz; 24-bit, the same on both channels)

The same every time: the analysis makes the reference again from here. Levels are near a guitar's at a typical
interface output (noise -26 dBFS RMS, clicks -12 dBFS).

| from s | to s | what | gives |
|---|---|---|---|
| 0 | 1 | silence | the noise floor |
| 1, 4.5, 8, 11.5 | | a click (one sample) | dry level, each echo's level, time and tone per side |
| 15 | 60 | white noise | each side's delay over time (the modulation), the echo's tone |
| 60 | 63 | silence | the noise's echoes ring out |
| 63 | 75 | 500 Hz sine | the pitch wobble, by ear and by its beating |
| 75 | 80 | silence | |
"""
import math
import struct
import sys
import wave

CLICKS = (1.0, 4.5, 8.0, 11.5)
NOISE = (15.0, 60.0)
SINE = (63.0, 75.0)
LENGTH = 80.0
CLICK_LEVEL = 0.25
NOISE_RMS = 0.05
SINE_LEVEL = 0.1
SINE_HZ = 500.0
FADE = 0.01


def signal(rate):
    n = int(LENGTH * rate)
    x = [0.0] * n
    for t in CLICKS:
        x[int(t * rate)] = CLICK_LEVEL
    # uniform white noise from xorshift32, so that it does not depend on Python's generator
    s = 0x2545F491
    a, b = int(NOISE[0] * rate), int(NOISE[1] * rate)
    amp = NOISE_RMS * math.sqrt(3.0)
    for i in range(a, b):
        s ^= (s << 13) & 0xFFFFFFFF
        s ^= s >> 17
        s ^= (s << 5) & 0xFFFFFFFF
        x[i] = amp * (s / 2147483648.0 - 1.0) * fade(i - a, b - a, rate)
    a, b = int(SINE[0] * rate), int(SINE[1] * rate)
    for i in range(a, b):
        x[i] = SINE_LEVEL * math.sin(2 * math.pi * SINE_HZ * (i - a) / rate) * fade(i - a, b - a, rate)
    return x


def fade(i, n, rate):
    f = FADE * rate
    return min(1.0, i / f, (n - 1 - i) / f)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    rate = int(sys.argv[2]) if len(sys.argv) > 2 else 48000
    x = signal(rate)
    with wave.open(sys.argv[1], "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(3)
        w.setframerate(rate)
        frames = bytearray()
        for v in x:
            q = max(-8388608, min(8388607, round(v * 8388608.0)))
            b = struct.pack("<i", q)[:3]
            frames += b + b
        w.writeframes(bytes(frames))


if __name__ == "__main__":
    main()
