![Stremio Origin](docs/header-rounded.png)

<p align="center">
  <img src="docs/logo-pill.png" width="200" alt="Stremio Origin" align="middle">
  &nbsp;&nbsp;&nbsp;&nbsp;
  <img src="docs/platform-ios.svg" height="72" alt="Apple" align="middle">
</p>

<h1 align="center">Stremio Origin for macOS</h1>

<p align="center">A native macOS port of Stremio Origin, written in C and Objective-C.</p>

<p align="center"><em>Stremio™ is a trademark of its owner. Stremio Origin is independent and unofficial, and is not affiliated with, endorsed by or sponsored by Stremio. Apple and macOS are trademarks of Apple Inc.; the Apple logo only shows which platform this is for. This is a modified macOS port based on upstream <a href="https://github.com/stremio-origin/ios">stremio-origin/ios</a> (v1.2.2), updated December 2026 under GPL-3.0.</em></p>

<p align="center">You bring your own Stremio account and your own addons. The app ships empty and plays only the stream links your addons return.</p>

## Features
- Home, Library, Downloads and Search, with the addons from your Stremio account
- Profiles: up to five people per account, with avatars and an optional PIN lock; addons can be toggled per profile, and local-network profile sync works with Stremio Origin on TV via Cast to TV
- Taste: Love, Like or Not for me, and a **For you** row on Home
- Native desktop navigation with hover highlights, pointing-hand cursors, right-click context menus, and keyboard shortcuts
- Self-contained `libmpv` OpenGL FBO video player with VideoToolbox hardware decoding (MKV, MP4, MOV, WebM, HLS, Live TV, torrents, 10-bit HEVC, HDR10/HLG, AV1, DTS, TrueHD, AC3/E-AC3, FLAC, Opus) and built-in `AVFoundation` fallback
- Seek previews: thumbnail frame previews on the seek bar for debrid and direct links
- Styled subtitles as the film made them, with fonts (Arabic too), size up to 300%, colour, position and sync; format tags on every track (`ASS`, `PGS`, `VobSub`); picture subtitles rendered in-app
- Trakt: link with a code, scrobbling, rows on Home, watched marks and Continue Watching from Trakt
- Best-stream auto-pick, a sources tray with a tab for each addon, and playback speed from 0.5× to 2×
- Offline downloads: torrents and direct links, multi-connection download accelerator (`libsbdl.dylib`, up to 8 parallel connections per file), whole seasons at once, watchable while still downloading, with a native macOS folder picker, **Show in Finder**, and 2-click delete inside the download details (`i`) popup
- Cast to a TV running Stremio Origin, or pair with an Android TV: the TV plays and your Mac acts as the remote
- Torrents through a bundled engine, for playing and for downloads
- Open a stream in IINA, VLC, Infuse, mpv, Movist Pro, Elmedia Player or QuickTime Player
- Live TV and sports from your addons, collections in order, skip intro and recap, and a next-episode card
- 28 languages, Arabic included (right to left); Share logs from the app

## macOS Port Changes & Desktop Features
- **Native macOS AppKit shell**: Signed `.app` bundle (`Stremio Origin.app`) with custom macOS icon, dark translucent titlebar, Retina HiDPI scaling, remembered window size, native menu bar, and native full screen (`Ctrl+Cmd+F` or the in-player fullscreen button).
- **Self-contained bundle (zero Homebrew runtime dependencies)**: `tools/macos/bundle-dylibs.py` recursively bundles `libSDL2`, `libSDL3`, `libmpv`, FFmpeg, and all transitive `.dylib`s into `Contents/Frameworks/` with rewritten `@loader_path` install names and `vtool` deployment targets lowered to macOS `12.0` (`minos`), so the app runs out of the box on friends' Macs without Homebrew installed.
- **Pointer-first UI & player controls**: Always-visible pointer while browsing (auto-hides only during idle fullscreen/video playback), hover animations and pointing-hand cursors, **right-click context menus** (with `Details`, **Love / Like / Not for me** Taste marks, and quick actions), point-and-click `✕` close buttons on all sheets (Cast to TV, Cast Remote, Streams, Choices, Download Details, Review), visible `i` info buttons on Downloads cards & episode rows with **Delete download** (2-click safety confirmation), plus a top-left Back button, bottom-right Fullscreen toggle, and **Play from beginning** button in the player.
- **Floating Mini-Player / Picture-in-Picture**: Always-on-top `480×270` aspect-locked floating window across Spaces (`P` shortcut or Mini-player button) with compact hover controls (Expand, Close, Play/Pause, progress bar) and automatic main window size restoration.
- **HDR / EDR & native AirPlay**: 16-bit half-float `GL_RGBA16F` FBO and macOS EDR surface path for Liquid Retina XDR / HDR displays (**Settings → Playback → HDR / XDR output** with automatic SDR fallback), plus native macOS **AirPlay** output selection via `AVRoutePickerView`.
- **Multi-connection download accelerator (`libsbdl.dylib`) & Finder integration**: Native `libcurl` + `pthreads` downloader with up to 8 parallel Range connections per file, single-stream fallback, persistent pause/resume, **Show in Finder** on downloaded items, and **Open downloads folder in Finder** in **Settings → Downloads → Location**.
- **Smooth macOS trackpad & mouse scrolling**: Native AppKit/SDL3 trackpad momentum scrolling (`SDL_MAC_SCROLL_MOMENTUM`) with gesture axis locking, clamped short-page scroll bounds (fixing Library flicker), ProMotion-friendly frame pacing, and expanded macOS image cache/upload budgets (`256 MB` cache / `4 MB` per frame).
- **Interactive Home hero spotlight**: Switch spotlight cards using two-finger horizontal trackpad swipes, horizontal / `Shift`+mouse wheel scrolling, click-and-drag with edge wrap-around, clickable pagination dots, or the `<` / `>` buttons beside the dots—while preserving 5-second auto-rotation.
- **Desktop profile editing & Taste fixes**: Full macOS keyboard editing (`Backspace` / `Return` / `Esc`) for profile names, clickable 2-step Delete confirmation (`Delete` → `Click again to delete`, alongside 1.4 s hold-to-delete), and catalog-based **For you** fallback recommendations when built without a private TMDB key.
- **macOS system integration**: Display sleep prevention during playback (`IOPMAssertionCreateWithName`), macOS Now Playing & media key controls (`MPNowPlayingInfoCenter` / `MPRemoteCommandCenter`), and native folder selection (`NSOpenPanel`).

## Keyboard & Pointer Shortcuts
| Action | Shortcut / Input |
|---|---|
| Home / Library / Downloads | `Cmd+1` / `Cmd+2` / `Cmd+3` |
| Search | `Cmd+F` |
| Settings | `Cmd+,` |
| Close sheet / Go back | `Cmd+W` or `Esc` |
| Native Full Screen | `Ctrl+Cmd+F` (or `F`, double-click video, or bottom-right button) |
| Floating Mini-Player (PiP) | `P` |
| Play from beginning | `0` or `Home` |
| Playback speed step / reset | `[` / `]` / `\` |
| Next episode | `Shift+N` |
| Subtitles & Audio / Episodes | `S` / `E` |
| Picture size / Aspect | `V` |
| Quit | `Cmd+Q` |
| Play / Pause | `Space` or `K` |
| Seek ±10s / ±60s | `Left` / `Right` (`Shift+Left` / `Shift+Right` for ±60s) |
| Volume / Mute | `Up` / `Down`, `M` |
| Subtitles / Toggle OSD | `C` / `I` |
| Horizontal scroll / Carousel | Trackpad two-finger swipe or `Shift` + Scroll wheel |
| Card options menu | Right-click (or `Ctrl` + Click) |

## Install
1. Download the `.dmg` (`Stremio-Origin-1.2.5-macos-arm64.dmg`, formatted as HFS+ for broad macOS compatibility) or `.zip` from [Releases](../../releases).
2. Drag **Stremio Origin.app** into your **Applications** folder.
3. Because the release is ad-hoc signed rather than Apple-notarized, on first launch macOS Gatekeeper may ask to confirm:
   - Open **System Settings → Privacy & Security**, scroll down, and click **Open Anyway**, **or**
   - Run in Terminal:
     ```bash
     xattr -cr "/Applications/Stremio Origin.app"
     ```

## Building from Source
### Requirements
- macOS 12.0 or later (Apple Silicon `arm64`)
- Xcode Command Line Tools (`clang`, `sips`, `vtool`, `codesign`)
- Homebrew dependencies for building:
  ```bash
  brew install sdl2 mpv ffmpeg
  ```

### Build Commands
```bash
# Build Stremio Origin.app (self-contained with bundled dylibs)
tools/macos/build.sh

# Build and launch immediately
tools/macos/build.sh --run

# Build .app and package distributable HFS+ .dmg and .zip
tools/macos/build.sh --dmg
```
Outputs are placed in `build/macos/`:
- `build/macos/Stremio Origin.app`
- `build/macos/Stremio-Origin-<version>-macos-arm64.dmg`
- `build/macos/Stremio-Origin-<version>-macos-arm64.zip`

> **Optional private keys**: Like upstream, open-source builds ship with `SBX_GEN == 0` and no bundled TMDB/Trakt keys (see [NOTICE-keys.md](NOTICE-keys.md)). You can optionally configure your own `TMDB_API_KEY`, `TRAKT_CLIENT_ID`, or a custom 64-hex-char `SBX_G1` encryption key in `~/origin-build/keys.env` before building.

## Compatibility
macOS 12.0 (Monterey) or later on Apple Silicon (`arm64`), tested up through macOS 26.x and 27.x. See [docs/macos.md](docs/macos.md) for technical details.

## Privacy
- Sign-in goes directly to Stremio. Your account stays on your Mac.
- One switch in **Settings → About** controls optional scrubbed device/crash diagnostics. Never titles, links or accounts.
- Share logs are sent only when you press **Share logs**.
- Casting talks only to TVs on your own network.

## Trakt
Trakt is optional. You link it with a code and the sign-in stays on your Mac. While it is linked, what you watch is added to your Trakt history, and the app reads your Trakt name, stats, history, watchlist, recommendations, watched marks and paused positions to show them in the app. Unlink any time: **Settings → Trakt → Disconnect Trakt**.

Stremio Origin uses Trakt but is not endorsed or certified by Trakt.

## Support & Bug Reports
- **macOS port bugs & issues**: Please open an issue in [this repository's Issues](../../issues) — **do not** report macOS-specific bugs to the upstream `stremio-origin/ios` issue tracker.
- **Support the original Stremio Origin project**:
  - <img src="docs/heart.svg" height="18" align="top"> Original author: [Ko-fi](https://ko-fi.com/simussu) <img src="docs/heart.svg" height="18" align="top">
  - <img src="docs/discord.svg" height="18" align="top"> Upstream community: [Discord](https://discord.gg/SJEtyV3kW6)

## Credits
- Upstream iOS/tvOS project: [stremio-origin/ios](https://github.com/stremio-origin/ios)
- Interface sounds: [Interface Sounds](https://kenney.nl/assets/interface-sounds) by Kenney (CC0)
- Glass styling: [liquid-glass-react](https://github.com/rdev/liquid-glass-react) by rdev (modified version)
- Torrents: [Nuvio Engine](https://github.com/NuvioMedia/nuvio-engine) (GPL-3.0, modified version)
- Country flags: [Twemoji](https://github.com/jdecked/twemoji) by Twitter, Inc. and contributors (CC-BY 4.0)
- Video & system libraries: `libmpv` (LGPL-2.1+ / GPL-2.0+), FFmpeg, SDL2 / SDL3, and bundled dependencies listed in [third_party/licenses/README.txt](third_party/licenses/README.txt)

## Licence
GPL-3.0, see [LICENSE](LICENSE). This repository is a modified macOS port of [stremio-origin/ios](https://github.com/stremio-origin/ios) distributed under the same GPL-3.0 licence. Third-party components and their licences are documented in [third_party/licenses/README.txt](third_party/licenses/README.txt).

Provided as is, for personal use on devices you own.
