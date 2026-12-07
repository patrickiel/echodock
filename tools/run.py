# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Patrick Demichiel
"""Run sim/build/probe with parameters and return the output as float arrays (left, right)."""
import os
import subprocess
import tempfile

import array
import math

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROBE = os.path.join(ROOT, "sim", "build", "probe")
IMAGE = os.path.join(ROOT, "dumps", "flash.bin")
RATE = 39060.0


def run(params=None, at=None, inp="impulse", frames=39060, pins=0, image=IMAGE, trace=()):
    """params: {addr: value} written before the input starts. at: [(frame, addr, value)]."""
    with tempfile.NamedTemporaryFile(suffix=".f32", delete=False) as f:
        out = f.name
    cmd = [PROBE, image, "--in", inp, "--frames", str(frames), "--out", out, "--pins", f"{pins:x}"]
    for a, v in (params or {}).items():
        cmd += ["--set", f"{a:x}={v & 0xffffff:x}"]
    for fr, a, v in at or []:
        cmd += ["--at", f"{fr}:{a:x}={v & 0xffffff:x}"]
    tr = out + ".trace"
    if trace:
        for t in trace:
            cmd += ["--trace", t]
        cmd += ["--trace-out", tr]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    d = array.array("f")
    with open(out, "rb") as f:
        d.frombytes(f.read())
    os.unlink(out)
    if not trace:
        return d[0::2], d[1::2]
    t = array.array("I")
    with open(tr, "rb") as f:
        t.frombytes(f.read())
    os.unlink(tr)
    n = len(trace)
    return d[0::2], d[1::2], [[s24(v) for v in t[k::n]] for k in range(n)]


def peaks(x, thresh=0.01, gap=50):
    """(index, value) of local maxima of |x| above thresh, at least gap samples apart."""
    res = []
    for i, v in enumerate(x):
        if abs(v) <= thresh:
            continue
        if res and i - res[-1][0] < gap:
            if abs(v) > abs(res[-1][1]):
                res[-1] = (i, float(v))
            continue
        res.append((i, float(v)))
    return res


def rms(x):
    return math.sqrt(sum(v * v for v in x) / max(1, len(x)))


def s24(v):
    """24-bit word as a signed fraction."""
    v &= 0xFFFFFF
    return (v - (1 << 24) if v & 0x800000 else v) / 8388608.0
