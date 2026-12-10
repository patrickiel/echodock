# Echo Dock

A VST3 / Audio Unit / standalone plugin that runs the DSP program of a ToneCore Echo Park module on an emulated DSP56364. It doesn't model the delay: the delay line, filters, saturation and modulation are the original code.

You supply the firmware, read from your own module's flash chip. The plugin contains none.

https://github.com/user-attachments/assets/021b75f3-7d8d-4067-845c-7f01ab3f900c

## Requirements

- **Windows** 10 or 11, 64-bit
- **macOS** 10.15 or later, Apple Silicon or Intel
- **Linux** x86-64, glibc 2.35+ (Ubuntu 22.04, Debian 12, Fedora 36 or newer)

The interface uses the system web view (WebView2 on Windows, `libwebkit2gtk-4.1` or `-4.0` on Linux). Without it the plugin still works, with a plainer window.

## Install

Copy the plugin to your plugin folder:

| | VST3 (`Echo Dock.vst3`) | Audio Unit (`Echo Dock.component`) |
|---|---|---|
| Linux | `~/.vst3` | |
| Windows | `C:\Program Files\Common Files\VST3` | |
| macOS | `~/Library/Audio/Plug-Ins/VST3` | `~/Library/Audio/Plug-Ins/Components` |

Or run the standalone `Echo Dock` app.

On macOS the plugin is unsigned. Allow it once after copying (same for the `.component` or `.app`):

```
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Echo\ Dock.vst3
```

## Add your firmware

Drag the image (`.bin`, or a `.zip` containing it) onto the plugin, or click **Add flash image…**. Only known images are accepted:

| Version | SHA-256 of bytes 0..3294 |
|---|---|
| 1.02 | `e886a61d6d5497f89530c06dc968f0bbf543d52e95f6fc1c5dcda6ac55554f45` |

You do this once: the image is copied to `~/.config/EchoDock` (Linux), `%APPDATA%\EchoDock` (Windows) or `~/Library/EchoDock` (macOS). Projects save the controls, never the firmware.

### Reading the chip

The DSP program is in an **SST25VF512** (8-pin SPI flash, 64 KB) on the module's board. Open the module and read the chip with an SPI programmer (CH341A, TL866, T48…), using a test clip or with the chip off the board. Save it as `.bin`. Reading doesn't change the chip.

If the plugin says *unknown program*, the read was probably bad (check the chip type and clip contact), or your module's version hasn't been tested. The message shows the SHA-256.

## Controls

The module's own:

- **Mix**, **Repeat**, **Time**, **Mod**. Mix brings the echo in gently (12 dB under the dry signal at the middle); above the middle the dry fades out, until only echo remains.
- **Function**: Normal, Tap 8th triplet, Tap dotted 8th, Slap, Swell, Sweep, Ducking, Multi 1, Multi 2, Ping Pong, Reverse.
- **Model** (Tape, Digital, Analog) and **Trails** switches.
- **Footswitch** turns the effect on and off (lit when on). In bypass the dry signal always passes.
- **TAP** sets the tempo: two taps set it, further taps within 3 s are averaged in. Turning Time takes over again. The delay time shows under Time, marked *(tap)* when tapped.
- Knobs: drag up/down, Shift for fine control, double-click for the middle.

Not on the module:

- **Tape tuning** (button in the bar): five sliders for the Tape model's wander, which the module sets by itself. Wow depth and wow time are the slow drift of the delay time, flutter depth and flutter time the fast one, and glide is how fast the delay time moves to each new value. The depths are what Mod at the maximum gives; less Mod gives less. They start at this project's settings (the wow measured from a real module), are saved with the project and can be automated. Drag sideways, Shift for fine control, double-click for the default. Which values the wander takes, and on which side, is the DSP program's own and cannot be set.

Changing function or model restarts the delay line: existing echoes fade out and new ones start (after about 40 ms when the feedback loop changes).

### Stereo

| Functions | Echoes | Max time |
|---|---|---|
| Normal, Sweep, Ducking | true stereo | 2.235 s per side |
| Multi, Ping Pong | mono-summed, dry stays stereo | 2.5 s by tap |
| Reverse | mono-summed, dry stays stereo | 2.235 s |
| Swell | mono-summed, dry included | |

A mono input feeds both sides. So does a stereo input with one side silent (below -80 dBFS for half a second, e.g. a guitar on input 1); a signal on that side brings it back at once, and a true stereo source is never altered. A mono output is the sum of both sides at full echo level.

## Limits

- The module has two programs. Echo Dock runs the **DSP program** from the flash. The **controller program**, in the module's P89LPC935 microcontroller, hasn't been read, so Echo Dock has its own (`core/controller.cpp`).
- Parameter units were measured on the emulated DSP (`dumps/NOTES.md`); ranges come from the owner's manual (Time 53 ms–2.235 s, tap up to 2.5 s, Slap 10–150 ms). The Mod knob on all three models, the Sweep function, the Mix knob's echo level and Tape's and Analog's filters were measured from recordings of a real module, at the knob positions recorded. The rest (the other functions' settings, the curves between the measured points, the saturation) is tuned by ear and won't match a real module exactly. A log of the SHI bus between a real module and its dock would settle them.
- Latency is reported to the host.

## Building

Requires CMake ≥ 3.22, a C++17 compiler, and on Linux the WebKitGTK 4.1 and GTK 3 dev packages.

```
git clone --depth 1 --branch 8.0.15 https://github.com/juce-framework/JUCE third_party/JUCE8
git -C third_party/JUCE8 apply ../../plugin/patches/juce8-linux-webview.patch
git clone https://github.com/dsp56300/dsp56300 third_party/dsp56300
git -C third_party/dsp56300 checkout 5694221
git -C third_party/dsp56300 submodule update --init --recursive
git -C third_party/dsp56300 apply ../../sim/patches/dsp56300-dl4.patch
cmake -S plugin -B plugin/build -DCMAKE_BUILD_TYPE=Release
cmake --build plugin/build -j --target EchoDock_VST3 EchoDock_Standalone
```

Output goes to `plugin/build/EchoDock_artefacts/Release/` (on macOS also target `EchoDock_AU`).

Tests and command-line tools (`sim/` needs only dsp56300):

```
cmake -S sim -B sim/build -DCMAKE_BUILD_TYPE=Release && cmake --build sim/build -j
python3 -I tools/check.py <flash.bin>                          # controller + DSP checks
cmake --build plugin/build --target echodocktest && plugin/build/echodocktest <flash.bin>   # processor
sim/build/render <flash.bin> --model tape --time 0.4 --repeat 0.6 --out out.wav       # listen
```

## Layout

| Path | Contents |
|---|---|
| `core/` | The dock (DSP56364 on dsp56300), flash image check, controller |
| `plugin/` | JUCE plugin: audio, resampling, input sensing, flash library, WebView editor |
| `sim/` | CLI tools: `probe` (DSP with hand-set parameters), `render` (DSP with the controller) |
| `ui/index.html` | Editor page; open in a browser to preview (`?demo`, `&about`) |
| `tools/` | Analysis and check scripts |
| `dumps/NOTES.md` | Flash layout and DSP parameter map (images and extracts stay out of the repo) |
| `docs/` | README screenshot |

To redo the screenshot, serve `ui/` (e.g. `python3 -m http.server 8765` inside it) and run:

```sh
google-chrome --headless=new --hide-scrollbars --force-device-scale-factor=2 --window-size=560,640 \
  --screenshot=docs/echodock.png "http://127.0.0.1:8765/index.html?demo"
```

## Legal

- **License:** Copyright © 2026 Patrick Demichiel. The code here is free software under the GNU General Public License, version 3 or later ([LICENSE](LICENSE)). A built plugin also contains JUCE 8 (AGPLv3) and dsp56300 (GPLv3), so binaries are distributed as a whole under the GNU Affero General Public License, version 3 ([LICENSE-AGPL-3.0](LICENSE-AGPL-3.0)). There is no warranty.
- **Source code:** https://github.com/patrickiel/echodock. Changes to dsp56300 are in `sim/patches/`, to JUCE in `plugin/patches/`.
- **Third-party components:** listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). If you pass a binary on, include its `licenses` folder; `plugin/collect-licenses.sh <folder>` creates it.
- **Firmware:** none is included or downloaded. The firmware is © its owner; use an image read from a module you own.
- **Trademarks:** Line 6, ToneCore and Echo Park are trademarks of Yamaha Guitar Group, Inc., named here only to say which firmware the plugin runs. Echo Dock is an independent project, not affiliated with or endorsed by Yamaha Guitar Group or Line 6. VST is a registered trademark of Steinberg Media Technologies GmbH.
