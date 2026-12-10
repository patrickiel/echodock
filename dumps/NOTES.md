# Echo Park (ToneCore) SPI flash: first pass

Source: a read of a working module's SST25VF512 with a TL866 (64 KB).

| file | sha256 |
|---|---|
| flash.bin | 8bcb9dc575782ca72bdb6b07e0a4ce5aa5cff46c1a515d07b8839ee9de9e6e12 |

## Hardware (from falseelectronics.blogspot.com/2017/07/line-6-echo-park.html)
- Module: P89LPC935 (80C51 derivative, its own program in on-chip flash), SST25VF512 SPI flash (64 KB),
  knobs and switches.
- Dock: DSP56364, codec, power, buffers. The DSP program comes from the module at power-up.

## Flash layout
Only 0x0000–0x0CDE is used; the rest is 0xFF.

| offset | size | content |
|---|---|---|
| 0 | 2 | length, u16 BE = 0x0CDC: bytes from offset 3 to the end of the data |
| 2 | 1 | checksum 0xA9 = sum of those 0x0CDC bytes mod 256 |
| 3 | 4 | ASCII `0102` (version 1.02?) |
| 7 | 3288 | 1096 DSP56300 words, 24-bit BE, packed, loaded at P:0..P:$447 |

The flash holds **no 8051 code** and no knob tables: the LPC935's program is not in this image.
The header is not the DSP's own bootstrap format, so the LPC935 reads it and sends it to the DSP
(presumably by SHI bootstrap, like the DL4's 0x4930: count, address, words).

`tools/extract.py <image> <out.p24>` checks the length and checksum and writes the program.
Disassembly: `dsp.asm` (dsp56300's dsp56kDisassemble, `-pc 0`), which decodes cleanly.

## DSP program
- Full image with its own vector table: reset → P:$4E. PLL `PCTL = $FD01B1`.
- ESAI: receive data → $16A, receive even data → $16F (per-sample processing), exception → $163.
  Slots: RSMA/TSMA = 3, network mode, 32-bit slots (TSWS = $1F).
- External memory: AAR0 = $2406B5, AAR1 = $2003B1, BCR = $124A5 (the delay line's SRAM in the dock).
- Port C GPIO: PDRC = 2 when ready (P:$124), possibly a "ready" line to the MCU.
- SHI slave (HCKR = $3000, HCSR = $1189), receive-FIFO interrupt at P:$44 → $128. State machine through X:$65.
  Every word answers with HTX (0 unless stated):

| command word | then | effect |
|---|---|---|
| bit 0 set | addr, value | X:addr = value. **Parameter write** |
| bit 3 set | addr, dummy | the dummy's reply is X:addr. Parameter read |
| other | – | ignored |

This means the DSP gets ready-made X-memory values. The conversion from knob position to value (the
curves, tap tempo, the switch logic) runs in the LPC935, so it is not in this image.

## Clocks and memory
- PCTL $FD01B1: MF 434, PD 16, so core = EXTAL × 27.125. A 3.6864 MHz crystal (a standard value; not
  checked on a board) gives 99.99 MHz, inside the 56364's 100 MHz rating.
- ESAI: HCK = core / 10, bit clock / 4, 2 slots of 32 bits → **Fs = core / 2560 = 39 060 Hz**.
- External SRAM through AAR0 ($240000) / AAR1 ($200000), DMA in packing mode (BPAC set while audio runs):
  three bus addresses per 24-bit sample, so an 8-bit SRAM, $80000 bytes = 512 KB. The delay ring is
  X:$16 = $2AAAA samples (4.47 s), or $15555 per channel (2.24 s) when mode bit 9 is set.
- X:$57 ≠ 0 zero-fills the SRAM by DMA channel 5 and clears itself.

## Emulation (sim/probe.cpp)
`sim/build/probe <image> --set addr=val ... --in impulse|click:N|sine:hz:amp|noise:amp --frames n --out f.f32`
boots the program on dsp56300 (`third_party/`), settles, pokes X memory (what SHI command bit 0 does),
plays the input and writes stereo float32. `--trace x:addr` records a word per sample. `--pins` sets port C
inputs. `tools/run.py` wraps it.

The JIT needs `supportBranchAtLoopEnd`: the DO loop at P:$195 ends with a BSR (the 4 parameter smoothers);
without it only 2 of the 4 run.

All values below were measured this way unless marked *(code)*: read from the disassembly only.

## Parameter map
Values are 24-bit words; "f" is the word as a fraction (−1..1). Smoothed pairs: the module writes the even
address, the DSP glides the odd one toward it every sample (coefficient in brackets).

### Always active
| X addr | default | role | units / range |
|---|---|---|---|
| $0C | 0 | **run**: 0 = the whole delay engine is skipped, output = dry mono sum | 0 / ≠0. The module must set it |
| $3C → $3D (→ $13) | – | **delay time** | samples × 32 (5 fraction bits, interpolated). Glides (Y:$22 = X:$18) |
| $18 | $200 | delay-time glide coefficient: time constant ≈ 2²³ / X:$18 samples ($200: 16 k samples, 0.42 s) | tape-like pitch bend when time changes |
| $11 | 0 | **repeats** (feedback) | gain = 4 × f: $200000 = unity, $100000 = each repeat half the last |
| $3E → $3F | $400000 | **dry level** | f: $400000 → ×0.5 |
| $40 → $41 | $400000 | **wet level** | ×4f relative to the delay input ($400000 → echo = 2 × input × X:$42) |
| $42 → $43 | $7FFFFF | gain into the delay line | f |
| $0D | $1258 | rate of LFO 1 (quadrature sine, Y:$4..$7) | rad/sample = f: $1258 → 3.48 Hz |
| $36 | 0 | **mod depth**: LFO 1 moves the delay time | samples × 32, delay only gets shorter: swing = X:$36 / 32 samples. The two sides move in opposite directions (below) |
| $37 / $39 | 0 | random wander depths (two sample-and-hold generators, Y:$1D/$1F) | samples × 32. Tape wow/flutter |
| $38 / $3A | $32DC | hold time of each random generator | samples ($32DC = 13 020 = 0.33 s) |
| $3B | $7F96BF | smoothing of the delay-time modulation, one one-pole per side (τ ≈ 8 ms). The right side's steps round to whole units (1/32 sample): slow settings make it a slew limiter with a dead band (the nine takes, below) | f near 1 |
| $07 | 0 | bit 0: input stage at P:$432 (envelope/gain, constants X:$66–$6B) on L+R *(code; role unclear)* | |
| $09 | 8 | written to port D (4 outputs) every sample: LED and/or relay *(code)* | bits 0–3 |
| $64 | – | *read back by the module*: $7FFFFF when port C pin 7 is high and pin 8 low (a dock switch?) | |

The delay-time modulation (P:$3D5) adds m = X:$36 × (sin/2 + 1/2) + X:$37 × |r1| + X:$39 × |r2| (r1, r2 the random
generators). With two rings (bit 9) the left side's delay is shortened by m and the right side's by
X:$36 + X:$37 + X:$39 − m, each through its own one-pole (Y:$21, Y:$3C; P:$3F5): the two sides move in opposite
directions, and their delays differ by 2m − (X:$36 + X:$37 + X:$39). Measured: a 440 Hz sine with a 1 Hz LFO comes out
sharp on the left while flat on the right. With one ring only the left side's m is used.

### Mode word X:$4A (r7), set by the module
| bit | block | parameters | measured |
|---|---|---|---|
| 0 | **Swell**: onset detector over 1527-sample windows, gain ramp, 256-sample lookahead (P:$304) | X:$1F rise rate (default $792) *(code)* | |
| 1 | **Sweep**: state-variable filter on the delay input, its frequency X:$14 driven by LFO 2 (P:$1D3, P:$2F9) | X:$0E LFO 2 rate, X:$0F/$10 sweep range, X:$15 damping, X:$5D / X:$63 output mix *(code)* | with the defaults (0) the echo disappears |
| 2 | 3 one-pole low-passes in the loop (darker repeats) | X:$2D, $2E, $2F coefficients | $200000 each: −8 dB at 8 kHz |
| 3 | biquad in the loop plus a direct path | X:$30–$34 coefficients, X:$35 direct gain | |
| 4 | **Reverse**: windowed backwards read in chunks of the delay time (P:$364) | fade in $8BD2 per sample over 235 samples, out × $7D70A4 | |
| 5 | **Ping Pong**: right channel adds a tap at half the delay | | −10 dB unless port C pin 9 is high |
| 6 | **Multi**: extra heads, left at ¼ D, right at ¾ D | | |
| 6+7 | **Multi 2**: heads at ⅜ D (left) and ½ D (right) | | |
| 8 | **Ducking**: envelope (coef X:$23 = $7F96C0) vs threshold, gain = 1 − d + d·g | X:$24 threshold, X:$26 depth d, X:$5E recovery step; g decays × $7FFB53 per sample above the threshold | $26 = $7FFFFF: −10.6 dB after 0.15 s of a 0.2 sine |
| 9 | stereo: two half-length rings, true stereo input. Set by the DSP itself from port C pins 9/7, only when bits 4–6 are clear | | |
| A | **saturation** in the loop: x·k − x·\|x·k\| style soft clip | X:$59 drive, X:$5A extra shift (×2ⁿ), X:$5B output level | $59 = $7FFFFF, $5A = 2: 3rd harmonic −11 dB |
| B | 2-pole low-pass on the wet output (two one-poles, y = (1 − c) x + c y) | X:$5C coefficient c | $400000 (0.5): −5 dB at 4 kHz, −11 dB at 8 kHz; $28F5C3 (0.32): −2 and −6 dB (measured through Tape's Sweep) |
| C | **amplitude LFO** on the delay input (triangle) | X:$44 → $45 rate: period = 2²⁴ / X:$44 samples; X:$60 depth, X:$61 centre: gain = X:$61 + X:$60 × tri | |

How this lines up with the pedal's controls (models Tape / Digital / Analog; Slap, Multi 1/2, Ping Pong,
Reverse, Swell, Sweep, Ducking, Mod, tap tempo, max time 2.5 s): the special modes are bits 0, 1, 4, 5, 6/7, 8;
the models are presumably combinations of bits 2, 3, A, B and C with the wow/flutter generators (Tape), which
fits Analog = darker, saturated repeats and Digital = clean. Slap is presumably just a short time range chosen
by the module. All of that, and every knob curve, is the LPC935's work and has to be designed.

Still at 0 by default and needed for a sound: X:$0C (run), X:$11 (repeats), X:$3C (time), and for bit 1
X:$0E/$0F/$10/$5D.

## Second pass: the rest of the blocks
All measured unless marked *(code)*.

- **Sweep** (bit 1): a Chamberlin state-variable filter, band-pass output, in the loop (it filters every repeat).
  Its frequency coefficient (f = 2 sin(pi fc / Fs)) is X:$10 + X:$0F * g, where g rises from 0 to 1 and back twice per
  cycle of LFO 2 (rate X:$0E, rad/sample). X:$15 is the damping (×2: $200000 = Q 2), X:$5D the output level (×4),
  X:$63 a one-pole smoothing of the output (0 = none, $7FFFFF = frozen).
- **Swell** (bit 0): works with the default X:$1F = $792 (about 0.4 s from silence to full level on a held note).
  It acts on the dry signal as well, and makes the input mono: it runs on L/2 + R/2 (P:$1B6..$1B9) and writes the
  result into both input slots, Y:$0 and Y:$2 (P:$1C9..$1CC). Bit 9 stays set, so the rings are still two.
- **Biquad** (bit 3), in the loop: y = 2 (c30 x[n-2] + c31 x[n-1] + c32 x[n] - c33 y[n-2] - c34 y[n-1]) + c35 x[n],
  c3n = X:$3n, with error feedback *(code, checked with an RBJ low-pass and high-pass)*.
- **Saturation** (bit A): y = (2x' - x'|x'|) * X:$5B with x' = x * X:$59 * 2^X:$5A, limited to ±1.
- **Reverse** (bit 4): a read pointer that runs backwards from the write position for one delay time. It reads up
  to twice the delay time back, so the delay time can't be longer than half the ring.
- **Delay lines**: the clear (X:$57) runs one word past the 512 KB of SRAM (emulator: map up to $300000).
- **Echo levels**: the stereo path (bit 9) gives an echo of 4 × X:$40 times the input, and the mono path
  2 × X:$40 times L+R (not their mean). So a mono input fed to both sides gives the same echo in both paths for the
  same X:$40, and one on the left alone gives 6 dB less in the mono path.
- **Port C**: pin 9 or pin 7 high selects stereo processing for the functions that allow it (bits 4–6 clear).
  Pin 9 low turns Ping Pong's right tap down by 10 dB. X:$64 = pin 7 high and pin 8 low, read back by the module
  *(code)*. Likely jack sensing; the plugin holds pin 9 high.
- **Latency**: input to output is 12 frames on the emulated dock.

## The owner's manual (line6.com, Echo Park Pilot's Handbook rev D)
- Knobs: Mix, Repeat ("1 repeat at the minimum, infinite when all the way up"), Time ("53 ms through 2.235 s per
  side"), Mod (Analog: vibrato, Digital: chorus, Tape: wow & flutter). Function knob, clockwise: Normal (tap),
  tap 8th triplet, tap dotted 8th, Slap, Swell, Sweep, Ducking, Multi 1, Multi 2, Ping Pong, Reverse. Model switch:
  Tape, Digital, Analog. Trails switch.
- Tap tempo: 53 ms to 2.5 s; triplet 13–833 ms, dotted 30–1875 ms, Slap 10–625 ms (knob 10–150 ms). The first
  two taps set the tempo, more within 3 s are averaged. Turning Time overrides the tap. The LED flashes quarter
  notes, green when on and amber in bypass.
- Multi 1/2, Ping Pong and Reverse sum the inputs to mono; the dry signal stays stereo.

The 2.235 s is the stereo ring ($15555 samples); 2.5 s fits only the mono ring. The Time knob covers the
stereo ring, and taps beyond it can only be reached with one ring (or a mono input).

## The controller (core/controller.cpp)
What it does in place of the LPC935, all designed:

| control | X memory |
|---|---|
| Time | $3C: log curve 53 ms .. 2.235 s (Slap 10 .. 150 ms); tap × subdivision, clamped to the manual's ranges and to the ring |
| Repeat | $11: g = 1 - (1 - k)^1.6, ×1.10 for Tape and ×1.06 for Analog (0.3 dB above their loop's smallest loss). Fits a real module at the middle, as far as its Sweep can tell (below) |
| Mix | $40 echo = k² × input (measured at the middle), $3E dry = min(1, 2(1 - k))^1.6 (full in bypass): the dry signal at full up to the middle, echo only at the maximum |
| Mod (measured) | depth d, then through the one-pole $3B. Digital: chorus, 0.571 Hz, d = 28.9 ms × k^4.35, τ 179 ms. Analog: vibrato, 4.13 Hz, d = 7.35 ms × k^2.7, τ 51 ms. Tape: random wow (1.25 + 14 k^2.9 ms, 5.8 s holds), τ 8 ms (the program's own); flutter (0.1 + 0.15 k ms, 70 ms holds) and a 5.5 Hz LFO (0.08 k ms) not measured. All of it scaled down to fit the shortest head less 2 ms |
| Tape | bits 2, 3, A, B: three one-poles at 0.5, a 120 Hz high-pass (Q 0.5), the output low-pass at 0.32, saturation drive 0.75 (the filters measured) |
| Tape tuning (not on the module) | five plugin parameters behind Tape's Mod, for tuning by ear: wow depth ($37, ms at Mod's maximum, scales the curve), wow time ($38), flutter depth ($39), flutter time ($3A), glide ($3B). Their defaults are the settings above |
| Analog | bits 2, 3, A: 2.4 kHz low-pass (Q 0.7) and three one-poles at 0.45 (measured through Sweep), saturation drive 1.3 |
| Digital | no tone blocks |
| Sweep (measured) | LFO 2, $10 low end, $0F range, $15 damping, $5D level × 4. Tape: 0.31 Hz, 125 Hz, 0.45, 0.18, 2.4. Digital: 0.376 Hz, 80 Hz, 0.65, 0.45, 1.0. Analog: 0.376 Hz, 80 Hz, 0.43, 0.27, 1.4. The echo ($40) twice as high as in the other functions |
| Ducking | threshold 0.02, depth 0.85, recovery 0.35 s |
| Bypass | $42 (input to the delay) to 0; without trails also $40 and $11, and the ring is cleared on engaging |

### Switching functions and models
What the module does when the function knob or the model switch moves is the LPC935's, not in this image, and the
manual says nothing of it. What the program shows: it polls its clear (X:$57) every sample, so the module uses it
while running; and between a stereo and a mono function (bits 4–6) it lays the delay line out anew without clearing it
itself, so what the line held would come back from the wrong places. So a new function or model starts with an empty
delay line, and the dry signal passes. Making the change, the controller also has to keep it from clicking: the
program reads the mode word every sample, so a block switched on or off mid-signal makes a step (up to 0.65 on a 0.25
sine). It goes:

1. The echo ($40), the input to the delay line ($42) and the repeats ($11) fade out over 8 ms, written into both
   words of a smoothed pair one frame at a time. Switching Swell (bit 0) on or off fades the dry signal ($3E) too:
   Swell works on the input, before the dry signal and the delay line.
2. The new mode word and the rest are written; the delay time jumps instead of gliding.
3. The delay line is cleared. Where the change is in the loop (bits 1, 2, 3, 6, 7, A: Sweep, the models' tone blocks,
   Multi's heads fed back through Y:$D; or the layout) the clear waits 30 ms, for the blocks just switched on to ring
   out on their old state (Tape's 40 Hz high-pass, τ ≈ 5 ms).
4. Everything fades back in over 8 ms. After Swell comes on, the dry signal and the input wait 260 frames first:
   Swell's 256-sample lookahead (Y:$58, P:$339) only moves while Swell is on and still holds the samples from the last
   time.

Against a switch made at once with a clear, the echo of what is played afterwards is the same (`tools/check.py`,
`echodocktest`), and a switch makes no step above ~0.001 (against 0.1–0.65 before).

The controller does not have the program clear (X:$57): its DMA fill of the SRAM goes through the emulator's per-word
memory path, 5–8 ms within one frame, longer than a host's buffer (256 frames at 48 kHz: 5.3 ms), and the host's
output drops out. `Dock::clearDelay` zeroes the same words directly in 0.05 ms. The JIT costs as much the first time a
block runs, so `Dock` runs every block once when it boots (each mode word the controller uses, on noise and then
silence, ~110 ms), then puts the program's X and Y memory back as they were, so that Ducking's gain and Swell's
envelope do not start from where that run left them (the output is the same, bit for bit). After that no chunk of the
plugin's takes more than 0.5 ms across every function and model change.

For a mono output the plugin sums L and R, and the controller halves the dry level ($3E = $400000) and, except in
Multi and Ping Pong (whose echoes come on one side at a time), the wet level, so that every echo keeps its level.

## A real module: one recording (Dec 2026)
A real module's owner recorded a comparison: clean guitar, then Echo Dock 0.1.0, then the module, both Tape, Normal,
stereo in and out through the same rig (a 160 kb/s AAC stream; knob positions unknown, the delay about 490 ms in
both). By ear: the module's echoes are thin where Echo Dock's are bassy, and in the module the echo "flips from one
side to the other and sort of cuts out".

- **Left against right.** In the module's part the two sides hardly correlate (mid and side as loud; in Echo Dock's
  the side is 5–10 dB down). The time offset between the sides (GCC-PHAT over 0.1 s windows) holds still for a while,
  then jumps: +4.4, −2.8, +7.8, −5.7, +7.0, +12.0, +5.2, −11.3, +6.3 ms, each held to ±0.15 ms, a jump every
  5.80–5.82 s (82.86, 88.68, 94.46 … 117.65 s), and twice the offset on the second repeat. That is the random wow
  generator with a hold of ~227 000 samples and a depth of ~13 ms (the offsets are uniform in ±depth; the largest of
  ten is 12 ms). At the 117.65 s jump the echo makes a falling chirp on the right and a dark gap on the left: a step
  of ~6 ms per side through the default one-pole (X:$3B, τ ≈ 8 ms): the module seems to leave it as it is. Echo Dock
  0.1.0 had ±1.5 ms, new every few hundred ms, which fits its Mod near the maximum. What is left within a hold fits
  the flutter at ~0.25 ms; the sine LFO is not seen.
- **The loop's tone.** After the guitar stops, each repeat is the one before through the loop, so the transfer from
  x(t) to x(t + T) per side (T = 485.71 ms left, 479.46 ms right; bins near the 60 Hz hum and below 0.5 coherence
  left out) is the loop's filter, whatever the guitar and the rig. Against 600–1000 Hz: 125–200 Hz −2.5, 260 Hz −1.9,
  330 Hz −1.1, 420 Hz −0.5; 1.75 kHz −1.3, 2.2 kHz −2.5, 2.8 kHz −4.1, 3.5 kHz −5.2 dB. Three one-poles at 0.5
  ($400000) with a 100 Hz high-pass (Q 0.5) fit within 0.44 dB (or a 160 Hz first-order one, 0.42 dB); Echo Dock 0.1.0's
  0.6 and 40 Hz were 1.39 dB off. The same method on Echo Dock's own tail gives its flat bass back.
- **The Mod knob's curve, its range on Digital and Analog** (the owner: "super weak, not nearly as deep"), Repeat and
  Mix are not in the recording: see the takes below. The 13 ms and the 5.8 s held there (15.6 ms at the maximum);
  the "flip" most likely was Sweep's filter and not the wow.

## A real module: nine takes of the test signal (Dec 2026)
The same owner played `tools/testsignal.py`'s signal through the module, stereo in and out, and recorded nine takes
(48 kHz WAV): Tape with Mod at the maximum, the middle and the minimum; Digital and Analog at the maximum and the
middle; Tape with Mod at the minimum and Repeat at the middle; the same with Mix at the middle. Otherwise Repeat at
the minimum and Mix at the maximum. No photos came with them, so the positions are the take's names.

Two things about the takes themselves:
- **The DAW had shortened the signal** (it cut each part to 96/140 of its length, at the original speed): clicks
  2.4 s apart, 30.86 s of noise, 11.66 s of sine. Each part correlates with the reference at 1:1, so the signal as
  played was put together again from the reference, aligned on the dry signal in the Mix take.
- **Every take has the Sweep filter in it**: a band-pass per side that moves opposite on the two sides. That is the
  program's Sweep block (bit 1) and nothing else in it, so the function knob was on Sweep, not Normal as asked, or
  the module is in Sweep whatever the knob says. Not confirmed with the owner yet. Most likely the first recording
  was the same, and the "flip from side to side that sort of cuts out, like a 1 s LFO" is this filter, not the wow.
  So everything below was measured through Sweep, and the levels of the other functions are still not known.

How: each side's delay against the played noise from the envelope of the cross-correlation over 0.1 s windows (for
fast modulation 20–40 ms windows with the delay's slope searched too); the filter from the output's spectrum, since
the input is white. Then the emulated program was given settings until the same measurements on its output agreed.

- **Mod, Digital**: the left side's delay is a sine at 0.571 Hz, 239.8–264.0 ms at the maximum; the right side a
  trapezoid, 243.5–265.8 ms, with ramps of exactly 1/32 sample per sample and flat ends. At the middle the left
  side moves by 1.3 ms and the right one not at all. The program does all of this by itself once the one-pole after
  the modulation (X:$3B) is slow: the left side's target carries fraction bits, the right side's (the sum less
  the left one's, P:$3FB) does not, so the right one-pole's step rounds to one unit or none, which makes it a slew
  limiter with a dead band of 1 / (1 − c) units. With $3B = $7FFB50 (τ 179 ms) and X:$36 = 28.9 ms the emulated
  ranges are 239.6–263.9 and 243.4–265.7 ms; 1.42 ms gives the middle. The delay time was 266.3 ms.
- **Mod, Analog**: 4.13 Hz, left 260.3–264.9 ms and right 262.0–266.4 ms at the maximum, 0.86 ms on the left at
  the middle. $3B = $7FEF74 (τ 51 ms) with 7.35 ms and 1.15 ms fits the left side within 0.2 ms; the right side
  sits 0.7 ms later on the module than emulated, not understood.
- **Mod, Tape**: wow holds of 5.80 s at every position. The two sides' delays add up to a constant, which gives the
  depth (X:$36 + $37 + $39) without knowing the offsets: 15.6 ms at the maximum, 3.3 ms at the middle, 1.35 ms at
  the minimum. A jump is over within 40 ms: the one-pole is at about its default.
- **The Mod knob** is far from linear: Digital has 5 % of its depth at the middle, Analog 16 %, Tape 14 % above what
  it has at the minimum. Power curves through those points; what is between them is not known, nor whether Digital
  and Analog are at 0 at the minimum.
- **Sweep**: the filter goes up and down every 1.329 s on Digital and Analog and every 1.613 s on Tape, whatever
  Mod says. Its centre goes from 60–80 Hz to 5.4–6.7 kHz on Digital, 2.3–2.5 kHz on Analog and from 110–130 Hz
  to 2.6 kHz on Tape (2 % and 98 % of the strongest band per 20 ms). One octave from the centre the level is 7 dB
  down on Digital, 10 dB on Analog, 12.5 dB on Tape: Q 1.1, 1.9, 2.8. The centre is 6.7 dB above the input on
  Digital, 7.2 dB on Analog, 11.4 dB on Tape (taking the dry signal in the Mix take as unity, which it is to
  −0.57 dB if the rig was). The program's band-pass is unity at its centre (P:$2F9: 2d s / (s² + 2d s + 1)), so
  that level is the echo level ($40) times the filter's ($5D × 4), and only $5D is in the loop.
- **Analog's tone**: with the filter's centre at 0.5–2 kHz, two octaves above it the level is 35 dB down, against
  13 dB on Digital: a low-pass of about four poles near 2.5 kHz. Tape's own filters fit as they were within 2 dB
  above 180 Hz; below, the module has 2–4 dB less, so its high-pass went from 100 to 120 Hz.
- **Tape's highs**: in third-octave bands, with the part coherent with the played signal taken out, the module's
  echo has less than the three one-poles leave from 3 kHz up: 1.0 dB at 3.15 kHz, 1.8 at 4, 2.7 at 5, 4.1 at 6.3,
  6.2 at 8 kHz, the same on takes 1, 2, 3 and 8. That is the shape of two more one-poles, which the program has on
  the echo output (bit B, X:$5C): 0.32 fits within 0.6 dB from 1 to 8 kHz. The takes cannot tell a filter on the
  output from one in the loop (at Repeat's middle the later repeats add next to nothing up there), so that it is
  bit B is a guess from the shape. Above 8 kHz the module still has less (1.5 dB at 10 kHz, 5 dB at 16 kHz, where
  the echo is 45–60 dB under the input).
- **Mix**: at the middle the echo is 11.5 dB below what it is at the maximum (0.266: the square of the knob gives
  0.25), and the dry signal 0.57 dB under the signal sent. At the maximum no dry signal up to 4 kHz (the 31 dB left
  over is the measurement's floor: the emulation, where it is 0, shows the same). Above 5 kHz, where the echo is
  lower and that floor with it, the takes have a part that follows the played signal, flat at 39 dB under it, which
  the emulation has not: a little dry signal through the module or through the rig, not known which.
- **Repeat** at the middle raises the noise's echo level by 0.9 dB over one repeat. That fixes the product of the
  repeat gain and the filter's level in the loop at about 1.7, not either of them: with the curve as it was (0.74
  for Tape at the middle) the filter's level comes to 2.4 and the echo level to 2.0, the program's default for $40.
  A square curve like Mix's would need a filter level above the 4 that $5D can give, so it is not that.

Echo Dock with these settings against the takes, Sweep, same knobs: the sum of the two sides' delays on Tape within
0.1 ms at all three positions; Digital's and Analog's delay ranges as above; the echo's level in 100 Hz–8 kHz within
0.8 dB on every take; the level per octave band within 2 dB from 90 Hz to 5.6 kHz (45–90 Hz: up to 2.8 dB too much on
Analog; above 5.6 kHz, where there is little: within 1 dB on Tape, 4 dB too little on Analog).

## Open questions
- The original's knob curves and per-model settings: only a SHI bus log of a real module (or a read of the
  LPC935) can give them. Recordings of a real module with known knob positions give the settings at those
  positions, as above.
- Takes in Normal: the echo's level against the dry signal without Sweep's filter, the repeat gain by itself, and
  the models' tone and saturation directly.
- What X:$09 drives on the dock (port D, bits 0–3; default 8).
- The X:$07 input stage (an envelope-controlled gain on L+R; off by default).
