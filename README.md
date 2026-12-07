# Echo Dock

An audio plugin (VST3, Audio Unit on macOS, and standalone app) that runs the DSP program of a 2000s modular stereo delay: a ToneCore Echo Park module. It doesn't model the delay; it runs the module's own DSP code on an emulated DSP56364, so the delay line, the filters, the saturation and the modulation are the original's.

You supply the firmware: the read of your module's SPI flash chip. The plugin contains none.

<p><img src="docs/echodock.png" alt="The Echo Dock face" width="50%"></p>

## What it needs

- **Windows** 10 or 11, 64-bit. Nothing else has to be installed.
- **macOS** 10.15 or later, on Apple Silicon or Intel.
- **Linux** on x86-64 with glibc 2.35 or later: Ubuntu 22.04, Debian 12, Fedora 36 or anything newer.
- A host that loads VST3 plugins or, on macOS, Audio Units (Logic, GarageBand), or the standalone app.

The face is drawn by the system's web view: WebView2 on Windows (part of Windows 11, and on nearly every Windows 10), WebKitGTK on Linux (`libwebkit2gtk-4.1` or `-4.0`). Nothing for it is bundled: the plugin uses the system's. Where it is missing the plugin still works, with a plainer window.

## Using it

1. **Install.** Copy `Echo Dock.vst3` to your VST3 folder:
   - Linux: `~/.vst3`
   - Windows: `C:\Program Files\Common Files\VST3`
   - macOS: `~/Library/Audio/Plug-Ins/VST3`

   For Logic, GarageBand and other hosts that load Audio Units, copy `Echo Dock.component` to `~/Library/Audio/Plug-Ins/Components` instead. They find it the next time they start.

   Or run the standalone `Echo Dock` app.

   macOS blocks downloads that are not signed with a paid Apple developer certificate, and Echo Dock is not. Allow it once in the Terminal, after copying it:

   ```
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Echo\ Dock.vst3
   ```

   For the Audio Unit and the app, the same with the path to `Echo Dock.component` or `Echo Dock.app`.
2. **Add your firmware.** Open the plugin and drag the image onto it, or click **Add flash image…**.
   - A `.bin` or a `.zip` with it inside both work.
   - The part of the chip that is in use is checked by SHA-256. Only these images are accepted:

     | Version | SHA-256 of bytes 0..3294 |
     |---|---|
     | 1.02 | `e886a61d6d5497f89530c06dc968f0bbf543d52e95f6fc1c5dcda6ac55554f45` |

   - You only do this once. The accepted image is copied to a private folder on your computer and found again by every instance and project:
     - Linux: `~/.config/EchoDock`
     - Windows: `%APPDATA%\EchoDock`
     - macOS: `~/Library/EchoDock`
3. **Play.** The controls are the module's:
   - **Mix**, **Repeat**, **Time** and **Mod** knobs. Mix comes up to equal echo and dry at the middle; past it the dry signal fades out, and at the maximum only the echo is left (in bypass the dry signal always passes).
   - The **function knob**: Normal, Tap 8th triplet, Tap dotted 8th, Slap, Swell, Sweep, Ducking, Multi 1, Multi 2, Ping Pong, Reverse. A change of function or model starts the delay line afresh: the echoes so far fade out, and what you play from then on is echoed (from about 40 ms after the change where it alters the feedback loop: Sweep, Multi, the model, or between a stereo and a mono function). The dry signal passes, apart from Swell, which shapes it.
   - **Model** switch: Tape, Digital, Analog. **Trails** switch.
   - The **footswitch** switches the effect on and off; its ring is lit while the effect is on.
   - **TAP** sets the tempo. The first two taps set it, and further taps within 3 s are averaged in. Turning Time takes over from the tapped tempo again. The delay time shows under the Time knob, marked (tap) while the tapped tempo sets it.
   - Each knob: drag up and down, Shift for fine control, double-click for the middle position.

A project saves the controls. It never contains the firmware.

### Mono and stereo

Normal, Sweep and Ducking run in true stereo, with up to 2.235 s per side. Multi, Ping Pong and Reverse sum the input to mono for the echoes, as the original does; the dry signal stays stereo. Swell sums the input to mono, the dry signal included, as the original's DSP program does. Multi and Ping Pong reach 2.5 s by tap; Reverse stops at 2.235 s.

Mono and stereo both work, in and out. A mono input feeds both sides, as on the dock. So does a stereo input with one side empty, like a guitar on input 1 of a stereo track: after half a second of playing with the other side silent (below -80 dBFS, an unplugged input), that side takes the other's signal. Anything on it brings it back at once, and once both sides have carried a signal of their own the input stays stereo, so a stereo source is never changed. A mono output is the sum of both sides, with every echo as loud as in stereo.

## Getting the firmware image (from your own module)

The module's DSP program is in an SST25VF512, an 8-pin SPI flash chip of 64 KB on the module's board.

1. Unplug the module from its dock and open it.
2. Read the chip with an SPI flash programmer (CH341A, TL866, T48 or similar) as an **SST25VF512**, with a test clip on the chip or with the chip off the board, and save the result as a `.bin` file.
3. Close the module again; reading the chip doesn't change it.

If the plugin says *unknown program*, the read was probably bad (check the chip type and the clip's contact) or your module has a version that hasn't been tested. The message shows the SHA-256.

## Limits

- The module has two programs. The **DSP program**, in its SPI flash, is what Echo Dock runs. The **controller program**, inside the module's P89LPC935 microcontroller, turns the knobs and switches into the DSP's parameter values. It has not been read, so Echo Dock has its own controller (`core/controller.cpp`).
- The DSP's parameters and their units were measured on the emulated DSP (`dumps/NOTES.md`). The ranges come from the owner's manual: Time 53 ms to 2.235 s, tap tempo up to 2.5 s, Slap 10 to 150 ms, and the tap subdivisions. The knob curves and the settings behind Tape, Digital and Analog are this project's own, tuned by ear, so they won't match a real module exactly. A log of the SHI bus between a real module and its dock would settle them.
- The latency is reported to the host.

## Building

Requirements: CMake ≥ 3.22, a C++17 compiler, and on Linux the WebKitGTK 4.1 and GTK 3 development packages.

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

The results are in `plugin/build/EchoDock_artefacts/Release/`: the VST3 and the standalone app, and on macOS the Audio Unit as well (target `EchoDock_AU`).

The tools in `sim/` need only dsp56300:

```
cmake -S sim -B sim/build -DCMAKE_BUILD_TYPE=Release && cmake --build sim/build -j
python3 -I tools/check.py <flash.bin>                          # controller + DSP checks
cmake --build plugin/build --target echodocktest && plugin/build/echodocktest <flash.bin>   # processor
sim/build/render <flash.bin> --model tape --time 0.4 --repeat 0.6 --out out.wav       # listen
```

## Layout

| Path | Contents |
|---|---|
| `core/` | The dock (the DSP56364 on the dsp56300 emulator), the flash image check, and the controller. |
| `plugin/` | The JUCE plugin: audio, resampling, input sensing, flash library, and the WebView editor. |
| `sim/` | Command-line tools: `probe` runs the DSP program with parameters poked by hand, `render` runs it with the controller. |
| `ui/index.html` | The editor page. Open it in a browser to preview it (`?demo`, `&about`). |
| `tools/` | Analysis and check scripts. |
| `dumps/NOTES.md` | The flash layout and the DSP program's parameter map. Images and anything extracted from them stay out of the repository. |
| `docs/` | The README screenshot, rendered from the editor page in demo mode (see below). |

To redo the screenshot, serve `ui/` (for example `python3 -m http.server 8765` inside it) and run:

```sh
google-chrome --headless=new --hide-scrollbars --force-device-scale-factor=2 --window-size=560,640 \
  --screenshot=docs/echodock.png "http://127.0.0.1:8765/index.html?demo"
```

## Legal

- **License:** Copyright © 2026 Patrick Demichiel. The code here is free software under the GNU General Public License, version 3 or later ([LICENSE](LICENSE)). A built plugin also contains JUCE 8 (AGPLv3) and dsp56300 (GPLv3), so binaries are distributed as a whole under the GNU Affero General Public License, version 3 ([LICENSE-AGPL-3.0](LICENSE-AGPL-3.0)). There is no warranty.
- **Source code:** https://github.com/patrickiel/echodock. The changes made to dsp56300 are in `sim/patches/`, those to JUCE in `plugin/patches/`.
- **Third-party components:** listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). If you pass a binary on, include its `licenses` folder; `plugin/collect-licenses.sh <folder>` creates it.
- **Firmware:** none is included or downloaded. The firmware is © its owner; use an image read from a module you own.
- **Trademarks:** Line 6, ToneCore and Echo Park are trademarks of Yamaha Guitar Group, Inc., named here only to say which firmware the plugin runs. Echo Dock is an independent project, not affiliated with or endorsed by Yamaha Guitar Group or Line 6. VST is a registered trademark of Steinberg Media Technologies GmbH.
