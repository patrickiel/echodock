# Local changes to JUCE

`juce8-linux-webview.patch` applies to JUCE 8.0.15 (https://github.com/juce-framework/JUCE).
Apply with `git -C third_party/JUCE8 apply ../../plugin/patches/juce8-linux-webview.patch`.

1. The Linux WebView loads WebKitGTK, GTK and their libraries by the names they have on every system
   (`libwebkit2gtk-4.1.so.0`, `libgtk-3.so.0`, ...). JUCE 8.0.15 asks for `libwebkit2gtk-4.1.so`, `libgtk-3.so`, ...:
   names that only the development packages install. Without them the WebView stays empty, and so did the editor
   on every machine that Box4 was not built on. JUCE 9 has the same change.
