# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Patrick Demichiel
"""Checks the controller and the DSP program together through sim/build/render.

python3 -I tools/check.py [flash.bin]   (default dumps/flash.bin)

Each check renders a short signal and measures the output: echo times, levels, tap tempo, bypass, Tape's tuning, and
that every model and function plays something sensible. Exits 1 if any check fails.
"""
import array
import math
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RENDER = os.path.join(ROOT, "sim", "build", "render")
RATE = 39060.0
FUNCTIONS = ["normal", "triplet", "dotted", "slap", "swell", "sweep", "ducking", "multi1", "multi2", "pingpong", "reverse"]
MODELS = ["tape", "digital", "analog"]


def render(image, **kw):
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as f:
        out = f.name
    cmd = [RENDER, image, "--out", out]
    for k, v in kw.items():
        k = "--" + k.rstrip("_")
        if v is True:
            cmd.append(k)
        elif isinstance(v, (list, tuple)):
            for x in v:
                cmd += [k] + [str(y) for y in (x if isinstance(x, tuple) else (x,))]
        else:
            cmd += [k, str(v)]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode:
        raise RuntimeError(" ".join(cmd) + "\n" + res.stderr[-2000:])
    # the emulator logs to stdout as well: the result is the line render prints last
    info = [l for l in res.stdout.splitlines() if l.startswith("delay ")][-1]
    with open(out, "rb") as f:
        data = f.read()
    os.unlink(out)
    pos = data.index(b"data") + 8
    d = array.array("f")
    d.frombytes(data[pos:])
    return d[0::2], d[1::2], info


def peaks(x, thresh, gap=200):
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


failures = []


def check(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + (": " + detail if detail else ""))
    if not ok:
        failures.append(name)


def main():
    image = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "dumps", "flash.bin")

    # time knob, mix, repeats: Digital, impulse
    L, R, info = render(image, model="digital", time=0.5, mix=0.5, repeat=0.5, signal="impulse", seconds=2.5)
    want = 53 * (2235 / 53) ** 0.5
    p = [x for x in peaks(L, 0.01) if x[0] > 20]
    t = [(i / RATE * 1000) for i, _ in p]
    check("time knob 0.5", len(t) >= 2 and abs(t[0] - want) < 1.0, f"first echo {t[:1]} ms, want {want:.1f}; {info}")
    if len(p) >= 2:
        check("mix 0.5: first echo a quarter of the input", abs(p[0][1] - 0.125) < 0.005, f"{p[0][1]:.3f} for 0.5")
        g = 1 - (1 - 0.5) ** 1.6
        check("repeat 0.5", abs(p[1][1] / p[0][1] - g) < 0.02, f"ratio {p[1][1] / p[0][1]:.3f}, want {g:.3f}")
        check("stereo: both sides alike", abs(peaks(R, 0.01)[1][1] - p[0][1]) < 0.01)

    # tap tempo: taps every 500 ms
    for fn, factor in (("normal", 1), ("dotted", 0.75), ("triplet", 1 / 3), ("slap", 0.25)):
        L, R, info = render(image, model="digital", function=fn, tap=[0.1, 0.6, 1.1], mix=1.0, repeat=0, signal="silence", seconds=1.3)
        check(f"tap 500 ms in {fn}", f"delay {500 * factor:.1f} ms" in info and "quarter 500.0" in info, info)
    _, _, info = render(image, function="normal", tap=[0.1, 0.6, 4.0], signal="silence", seconds=4.2)
    check("tap: a gap over 3 s starts again", "quarter 500.0" in info, info)
    _, _, info = render(image, function="normal", tap=[0.1, 2.9], signal="silence", seconds=3.0)
    check("tap: 2.8 s in stereo stops at the ring's 2.237 s", abs(float(info.split()[1]) - 2236.9) < 0.2, info)
    _, _, info = render(image, function="pingpong", tap=[0.1, 2.9], signal="silence", seconds=3.0)
    check("tap: up to 2.5 s with one ring", "delay 2500.0" in info, info)

    # slap range
    _, _, info = render(image, function="slap", time=1.0, signal="silence", seconds=0.1)
    check("slap knob max 150 ms", "delay 150.0" in info, info)

    # every model and function: echoes come (the output differs from the dry signal after the note), nothing
    # runs away
    DL, DR, _ = render(image, model="digital", mix=0, signal="pluck", seconds=2.0)
    for m in MODELS:
        for fn in FUNCTIONS:
            L, R, info = render(image, model=m, function=fn, time=0.3, mix=0.7, repeat=0.6, mod=0.5, signal="pluck", seconds=2.0)
            a, b = int(0.1 * RATE), int(1.6 * RATE)
            wet = rms([x - y for x, y in zip(L[a:b], DL[a:b])]) + rms([x - y for x, y in zip(R[a:b], DR[a:b])])
            peak = max(max(abs(v) for v in L), max(abs(v) for v in R))
            check(f"{m} {fn}", wet > 0.002 and peak < 0.99, f"echo rms {wet:.4f}, peak {peak:.3f}; {info}")

    # Tape's wander (ep::TapeTune): it moves the two sides apart, so with both depths at 0 they are the same; flutter
    # alone does more the deeper it is; the wow's hold time and the glide reach the program too
    def tape(**kw):
        L, R, _ = render(image, model="tape", time=0.3, mix=1.0, repeat=0, mod=0, signal="sine:440", seconds=8.0, **kw)
        a = int(1.0 * RATE)
        return L[a:], rms([x - y for x, y in zip(L[a:], R[a:])]) / max(1e-9, rms(L[a:]))
    L0, d0 = tape()
    _, none = tape(**{"wow-depth": 0, "flutter-depth": 0})
    check("tape tuning: no wander with both depths at 0", none < 1e-4 and d0 > 0.3, f"sides differ by {none:.5f}, by {d0:.2f} as it comes")
    _, f1 = tape(**{"wow-depth": 0})
    _, f2 = tape(**{"wow-depth": 0, "flutter-depth": 2})
    check("tape tuning: flutter depth", f1 > 0.02 and f2 > 3 * f1, f"sides differ by {f1:.3f} at 0.25 ms, {f2:.3f} at 2 ms")
    for name, kw in (("wow time", {"wow-time": 1.0}), ("flutter time", {"flutter-time": 300}), ("glide", {"glide": 150})):
        L1, _ = tape(**kw)
        d = rms([x - y for x, y in zip(L0, L1)]) / rms(L0)
        check(f"tape tuning: {name} changes the echo", d > 0.05, f"{d:.2f} of the echo")

    # endless repeats stay bounded
    for m in MODELS:
        L, R, info = render(image, model=m, time=0.2, mix=1.0, repeat=1.0, signal="pluck", seconds=6.0)
        n = len(L)
        a, b = rms(L[n // 2:3 * n // 4]), rms(L[3 * n // 4:])
        check(f"{m}: repeat max keeps going, bounded", b > 0.01 and max(abs(v) for v in L) < 0.99, f"rms {a:.3f} then {b:.3f}")

    # bypass: trails ring out, without trails the echoes stop at once
    L, R, _ = render(image, model="digital", time=0.25, mix=1.0, repeat=0.7, signal="pluck", seconds=3.0, off=0.7, trails=True)
    check("trails: echoes go on in bypass", rms(L[int(1.0 * RATE):int(1.5 * RATE)]) > 0.005)
    L, R, _ = render(image, model="digital", time=0.25, mix=1.0, repeat=0.7, signal="pluck", seconds=3.0, off=0.7)
    check("no trails: silent soon after bypass", rms(L[int(1.0 * RATE):int(1.5 * RATE)]) < 0.001, f"{rms(L[int(1.0 * RATE):int(1.5 * RATE)]):.5f}")
    L, R, _ = render(image, model="digital", time=0.25, mix=1.0, repeat=0.7, signal="pluck", seconds=3.0, off=0.7, on=0.8)
    check("no trails: old echoes are gone after engaging again", rms(L[int(1.0 * RATE):int(1.5 * RATE)]) < 0.001)

    # turning the function knob or the model switch makes no click. A steady 110 Hz sine has a small second
    # difference, so a step stands out: through every function and back, then the models. The largest stays near what
    # the functions make themselves (Reverse's crossfades, about 0.01); a block switched mid-signal makes 0.1 to 0.6
    order = FUNCTIONS[1:] + FUNCTIONS[-2::-1]
    switches = [(round(1.0 + 0.25 * i, 2), fn) for i, fn in enumerate(order)]
    t = 1.0 + 0.25 * len(order)
    switches += [(round(t + 0.25 * i, 2), m) for i, m in enumerate(["tape", "analog", "digital", "analog", "tape", "digital"])]
    L, R, _ = render(image, model="digital", time=0.3, mix=0.5, repeat=0.5, signal="sine:110", seconds=t + 2.0, switch=switches)
    step = max(abs(x[i] - 2 * x[i - 1] + x[i - 2]) for x in (L, R) for i in range(int(0.9 * RATE), len(x)))
    check("function knob and model switch: no clicks", step < 0.03, f"largest second difference {step:.4f}")

    print(f"{len(failures)} failed" if failures else "all passed")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
