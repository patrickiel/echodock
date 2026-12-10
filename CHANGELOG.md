# Changelog

What changed for people who use Echo Dock, newest first. Each release has one section, `## <version> (<date>)`;
its text becomes the release notes.

## 0.3.0 (2026-12-10)

Measured from nine recordings of a real module:

- Mod works as on the module. It does little up to the middle and a lot past it: Digital's chorus now reaches 29 ms (it had 6) and is slower, Analog's vibrato 7 ms (it had 1.5), and on Digital the two sides move differently, as they do on the module. Tape keeps a little wow with Mod at the minimum.
- Sweep is the module's: a much wider and faster filter that wanders between the two sides (about every 1.3 s, on Tape 1.6 s), narrower and louder on Tape and Analog.
- Mix brings the echo in more gently: at the middle it is 12 dB under the dry signal, where it used to be as loud. New instances start with Mix at the middle.
- Analog's repeats lose more of their highs.
- Tape's echo is darker above 3 kHz (6 dB less at 8 kHz).
- New: Tape tuning, opened from the bar. Five sliders for what the pedal has no knobs for: the depth and the hold time of Tape's wow and of its flutter, and how fast the delay time glides to each new value. They start at the measured settings, are saved with the project and can be automated.
- Hosts that sort plugins by maker now list Echo Dock under "patrickiel" instead of "Echo Dock Project".
- Projects saved with an older version open with the same knob settings but sound different: the echo is quieter below the maximum of Mix, and Mod is weaker below the middle and stronger above. Check Mix and Mod in them.

## 0.2.0 (2026-12-09)

- Tape sounds like a real module's: thinner repeats with less of their highs cut, and a deep, slow wow that sets the echo on one side and every few seconds may throw it to the other with a pitch swoop. Measured from a recording of a real module.
- Mod goes deeper on Digital (chorus) and Analog (vibrato), after a real module's owner found it far too shallow.
- Projects saved with 0.1.0 open as before, with the same knob settings, but Tape, Digital and Analog sound different, so check the Mod and Repeat knobs in them.

## 0.1.0 (2026-12-08)

- First release: the ToneCore Echo Park module's DSP program as a VST3, an Audio Unit (macOS) and a standalone app, with the module's controls: Mix, Repeat, Time and Mod, the function knob, the Tape / Digital / Analog switch, Trails, tap tempo and the footswitch.
- You add the image read from your own module's SPI flash chip; none is included.
- The knob curves and the Tape, Digital and Analog settings are this project's own, tuned by ear: the module's controller program has not been read.
