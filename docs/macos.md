# Stremio Origin for macOS

Native macOS port of Stremio Origin built with C, Objective-C (AppKit / Metal / CoreVideo / AudioToolbox), SDL2, OpenGL, and bundled `libmpv` / `AVFoundation`.

## Features & Desktop Changes
- **Native macOS app bundle** (`Stremio Origin.app`) with custom macOS icon, dark translucent titlebar, Retina HiDPI scaling, remembered window size (`macWinSize`), native full screen (`Ctrl+Cmd+F`), and menu bar.
- **Self-contained distribution**: `tools/macos/bundle-dylibs.py` recursively copies `libSDL2`, `libSDL3`, `libmpv`, FFmpeg, and all transitive non-system `.dylib`s into `Contents/Frameworks/`, rewrites `@loader_path` references, and uses `vtool` to lower `minos` to macOS `12.0`—so end users need zero Homebrew runtime dependencies.
- **Video playback**:
  - Primary: bundled `libmpv` OpenGL FBO renderer with VideoToolbox hardware decoding (MKV, MP4, MOV, WebM, HLS, Live TV, torrents, 10-bit HEVC, HDR10/HLG, AV1, DTS, TrueHD, AC3/E-AC3, FLAC, Opus, styled ASS/SSA and PGS/VobSub/DVB subtitles).
  - Fallback: built-in `AVFoundation` (`AVPlayer`) backend with optional local FFmpeg HLS remuxing.
- **Pointer-first desktop controls**:
  - Always-visible pointer while navigating (auto-hidden only during idle video playback), pointing-hand hover cursors, hover highlights, and right-click context menus (including the **Love / Like / Not for me** Taste marks row).
  - Video player top-left Back button and bottom-right Fullscreen toggle button (replacing touch-only swipe-down-to-close).
- **Smooth macOS scrolling & performance**:
  - Native AppKit/SDL3 trackpad momentum scrolling (`SDL_MAC_SCROLL_MOMENTUM`) with gesture axis locking, guarded short-page scroll bounds, ProMotion-friendly frame delta timing, and macOS image cache/upload budgets (`256 MB` / `4 MB` per frame).
- **Interactive Home hero carousel**:
  - Two-finger horizontal trackpad swipes, horizontal / `Shift`+wheel stepping, click-drag with wrap-around, clickable pagination dots, and `<` / `>` buttons beside the dots—while keeping 5-second auto-rotation.
- **Desktop profile editor**:
  - Full keyboard editing (`Backspace` / `Return` / `Esc`), pane-aligned Delete hit testing with 2-click confirmation (`Delete` → `Click again to delete`) plus 1.4 s hold support, and catalog-based **For you** recommendations fallback when no private TMDB key is configured.
- **System integration**:
  - Display sleep prevention during playback (`IOPMAssertionCreateWithName`), macOS Now Playing / media key integration (`MPNowPlayingInfoCenter`, `MPRemoteCommandCenter`), native folder picker (`NSOpenPanel`), and external player launching (IINA, VLC, Infuse, mpv, Movist Pro, Elmedia Player, QuickTime Player).
  - Keyboard shortcuts: `Cmd+1..3` (Home/Library/Downloads), `Cmd+F` (Search), `Cmd+,` (Settings), `Cmd+W` (Close/Back), `Cmd+Q` (Quit), `Ctrl+Cmd+F` (Full Screen), `Cmd+A/C/X/V` in text fields, `Space`/`K` (Play/Pause), `Left`/`Right` (`Shift` for ±60s), `Up`/`Down` (Volume), `M` (Mute), `C` (Subtitles), `F` (Full Screen in player), `I` (Toggle player OSD), `Esc` (Back).

## Build Requirements
- macOS 12.0+ (Apple Silicon `arm64`)
- Xcode Command Line Tools (`clang`, `sips`, `vtool`, `codesign`)
- Homebrew build dependencies:
  ```bash
  brew install sdl2 mpv ffmpeg
  ```

## Building & Packaging
```bash
# Build Stremio Origin.app
tools/macos/build.sh

# Build and launch
tools/macos/build.sh --run

# Build .app and package HFS+ .dmg + companion .zip
tools/macos/build.sh --dmg
```

Outputs in `build/macos/`:
- `build/macos/Stremio Origin.app`
- `build/macos/Stremio-Origin-<version>-macos-arm64.dmg` (HFS+ image with `How to Install.txt` and `/Applications` shortcut)
- `build/macos/Stremio-Origin-<version>-macos-arm64.zip`
