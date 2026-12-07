# Third-party components

Echo Dock's own code is licensed under the GNU General Public License, version 3 or later (`LICENSE`).
A built plugin also contains the components below, so a binary is distributed as a whole under the
GNU Affero General Public License, version 3 (`LICENSE-AGPL-3.0`).

Every binary download carries a `licenses/` folder with the full licence text of each component.
`plugin/collect-licenses.sh` fills that folder from the checked-out sources.
The builds use the checkouts in `third_party/`, with the patches in `plugin/patches/` and `sim/patches/` applied.

No module firmware is part of Echo Dock or of any component listed here.

## Linked into the plugin

| Component | Version | Licence | Source |
|---|---|---|---|
| JUCE framework, with the change in `plugin/patches/` | 8.0.15 | AGPL-3.0 | https://github.com/juce-framework/JUCE |
| dsp56300 emulator, with the changes in `sim/patches/` | commit 5694221 | GPL-3.0 | https://github.com/dsp56300/dsp56300 |
| AsmJit (part of dsp56300) | as pinned by dsp56300 | zlib | https://github.com/dsp56300/asmjit |
| VST 3 SDK (bundled with JUCE) | as bundled | MIT, © Steinberg Media Technologies GmbH | https://github.com/steinbergmedia/vst3sdk |
| Audio Unit SDK (bundled with JUCE; macOS builds only) | as bundled | Apache-2.0, © Apple Inc. | https://github.com/apple/AudioUnitSDK |
| HarfBuzz (bundled with JUCE) | as bundled | Old MIT | https://github.com/harfbuzz/harfbuzz |
| SheenBidi (bundled with JUCE) | as bundled | Apache-2.0 | https://github.com/Tehreer/SheenBidi |
| libpng (bundled with JUCE) | as bundled | libpng / zlib | http://www.libpng.org |
| IJG JPEG library (bundled with JUCE) | as bundled | Independent JPEG Group licence | https://www.ijg.org |
| zlib (bundled with JUCE) | as bundled | zlib | https://zlib.net |
| FLAC (bundled with JUCE) | as bundled | BSD-3-Clause, © Xiph.Org Foundation | https://xiph.org/flac |
| Ogg Vorbis (bundled with JUCE) | as bundled | BSD-3-Clause, © Xiph.Org Foundation | https://xiph.org/vorbis |
| Microsoft WebView2 loader (Windows builds only) | 1.0.1901.177 | Microsoft WebView2 SDK licence | https://www.nuget.org/packages/Microsoft.Web.WebView2 |

This software is based in part on the work of the Independent JPEG Group.

## Used at run time, not included

- **Linux:** the system's WebKitGTK 4.1 and GTK 3 libraries (LGPL).
- **macOS:** the system's WebKit framework.
- **Windows:** the Microsoft Edge WebView2 runtime.

## Trademarks

VST is a registered trademark of Steinberg Media Technologies GmbH.
Line 6, ToneCore and Echo Park are trademarks of Yamaha Guitar Group, Inc., named only to say which firmware Echo
Dock runs. Echo Dock is not affiliated with or endorsed by Yamaha Guitar Group or Line 6.
