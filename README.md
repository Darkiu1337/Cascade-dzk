# Cascade

A fast, native download manager for Linux, built with Qt Quick and libcurl.
It splits a file into up to 16 connections, survives pauses and restarts,
takes over downloads from the browser, and grabs video and audio with yt-dlp.

No web view. No accounts. No telemetry. No AI. One small process, one window.

![Cascade](./docs/screenshot.png)

## What it does

- **Segmented HTTP(S) and FTP downloads** with up to 16 connections, dynamic
  work stealing, positioned writes into a single `.cascadepart`, and resumable
  segment state that survives a crash or a reboot.
- **Pause, resume, retry and restart** without losing what is already on disk.
  Servers that change the file are detected through `If-Range` and validators.
- **A real browser integration** — Chromium family and Firefox, through the
  same native messaging protocol IDM uses (loopback HTTP with a bearer token).
  Click a link and Cascade takes it over; hold Alt to leave it to the browser.
- **Video and audio** from YouTube, Vimeo, SoundCloud and 1,800+ other sites.
  Pick a resolution and get MP4, or MP3 only. Captured HLS and DASH streams
  work too.
- **Batch links**: paste a list, or expand `file[001-100].zip` and
  `file{a-f}.zip` patterns.
- **Site grabber**: walk a page to a chosen depth, filter by extension, pick
  what to download.
- **System tray, clipboard watch, proxy & rules**: closes to the system tray,
  supports HTTP/SOCKS proxies, category subfolders, duplicate-file rules, queues,
  global and per-download speed limits, and a download time window.
- **Follows Omarchy**: reads the desktop theme (light and dark tonal ramp),
  window rounding, language and right-to-left layout live, with an optional
  built-in Cascade Midnight palette.

## Install

Requires Qt 6, libcurl, cmake, a C++ compiler, and `yt-dlp` + `ffmpeg` for
video. On Omarchy/Arch:

```sh
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative qt6-svg \
  curl yt-dlp ffmpeg
```

Then:

```sh
./install.sh
```

It installs to `~/.local`, registers the browser's native messaging host for
Chrome, Chromium, Brave, Edge, Vivaldi and Opera, copies the unpacked extension
to `~/.local/share/cascade/extension`, and adds the launcher entry.

For the browser extension:

1. **Chrome / Brave / Edge / Vivaldi / Opera** — open `chrome://extensions`,
   enable Developer mode, choose *Load unpacked*, and select
   `~/.local/share/cascade/extension/chromium`.
2. **Firefox** — open `about:debugging#/runtime/this-firefox`, choose
   *Load Temporary Add-on*, and select
   `~/.local/share/cascade/extension/firefox/manifest.json`.

Restart the browser once if it was open during installation. *Settings →
Browser → Repair* rewrites the host manifest if the connection is ever lost.

## Keys

| Key | Action |
|---|---|
| `N` | New download (auto-detects video pages) |
| `B` | Batch links |
| `G` | Site grabber |
| `/` | Search |
| `Space` | Pause or resume the selected download |
| `Enter` | Open the selected file |
| `Delete` | Remove from the list |
| `↑` `↓` | Move through the list |
| `,` | Settings |
| `?` | Shortcuts and help |
| `Ctrl+Q` | Quit |

## How it is built

```
src/downloadengine.*     libcurl multi loop: probe, segments, retries, writes
src/backend.*            queue, SQLite history, settings, IPC, grabber, videos
src/ipcserver.*          loopback HTTP for the native host (token protected)
src/nativehost.cpp       the browser's stdio native messaging host
src/portalfilepicker.*   folder chooser through xdg-desktop-portal
src/tray.*               system tray icon and menu (StatusNotifierItem)
src/Main.qml             the window; the rest of src/*.qml are its parts
extension/               MV3 extension for Chromium and Firefox
```

Downloads are written straight to their final offsets in one part file, then
`fsync`ed and renamed. The database keeps the queue and history; the engine
checkpoints segment positions every 1.5 seconds, so an interrupted download
picks up where it stopped instead of starting again.

The application is a single C++ process with one network thread. The UI is
compiled QML; there is no embedded browser and no JavaScript runtime doing the
work.

## Credits

The browser extension is adapted from [Prism](https://github.com/FortoGraphy/prism-download-manager)
(MIT), keeping its protocol and capture logic. The application scaffold and
theme/translation helpers follow the Omarchy app templates by David Heinemeier
Hansson (MIT). Cascade itself is MIT licensed.
