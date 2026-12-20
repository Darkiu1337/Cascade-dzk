<div align="center">

<img src="./share/cascade.svg" alt="Cascade logo" width="84" height="84" />

# Cascade

**A fast, native download manager for Linux — Qt Quick, libcurl, zero bloat.**

No web view. No accounts. No telemetry. No AI. One small process, one window.

[![License: MIT](https://img.shields.io/badge/license-MIT-38bdf8?style=flat-square)](./LICENSE)
[![CI](https://img.shields.io/github/actions/workflow/status/Darkiu1337/Cascade-dzk/test.yml?branch=master&style=flat-square&label=tests)](https://github.com/Darkiu1337/Cascade-dzk/actions)
[![Platform](https://img.shields.io/badge/platform-Linux-a78bfa?style=flat-square)](#install)
[![Stack](https://img.shields.io/badge/stack-C%2B%2B17%20%C2%B7%20Qt%206%20%C2%B7%20libcurl-5eead4?style=flat-square)](#architecture--security)

[Features](#features) · [Screenshots](#screenshots) · [Install](#install) · [CLI & Keys](#cli--keyboard-shortcuts) · [Security](#architecture--security)

</div>

<p align="center">
  <img src="./docs/screenshot.png" alt="Cascade main window showing active segmented download, speed graph, and queue" width="100%" />
</p>

## Features

| Area | What Cascade does |
|---|---|
| **Segmented HTTP(S)** | Up to **16 connections** per file (FTP uses 1), dynamic work stealing, positioned writes into a single `.cascadepart`, and 1.5 s checkpointing that survives pauses, crashes, and reboots. Detects changed remote files via `If-Range` and validators. |
| **Browser Capture** | Chromium-family and Firefox MV3 extension over a local native messaging host (`127.0.0.1` + bearer token). Takes over downloads before Save-As; hold `Alt` to bypass. Includes media sniffing, floating video download button, and **Add link** popup. |
| **Video & Audio** | Downloads from YouTube, Vimeo, SoundCloud, and 1,800+ sites (plus captured HLS/DASH streams) via `yt-dlp` and `ffmpeg`. Pick a resolution for MP4 or extract MP3 audio. |
| **BitTorrent** *(optional)* | Built with `libtorrent-rasterbar`. Supports magnet links and `.torrent` files, inspector file selection, speed caps, optional seeding (ratio/time/manual, off by default), listen port, DHT, PEX, LSD, and UPnP/NAT-PMP. |
| **Batch & Site Grabber** | Paste URL lists or expand patterns (`file[001-100].zip`, `file{a-f}.zip`). Walk pages to a chosen depth with extension filters, or resolve MediaFire, Gofile, Pixeldrain, and Archive.org links. |
| **Verify & Extract** | Checksums (`SHA-256`, `SHA-512`, `MD5`, `SHA-1`) from pasted hash, sidecar file, or server digest. Metalink (`.meta4`/`.metalink`) queues files, mirrors, and hashes. Optional `libarchive` extraction for ZIP/7z/RAR/tar single-file archives. |
| **Queue & Controls** | Priorities, duplicate-file rules, category subfolders, clipboard watch, HTTP/SOCKS proxies, custom User-Agent, per-host site rules, global/per-item speed limits, lane mode, download time window, and system tray (`StatusNotifierItem`). |
| **Themes & i18n** | Follows Omarchy theme (light/dark), window rounding, language, and RTL live — or switch to the built-in **Cascade Midnight** palette. Includes English and Brazilian Portuguese catalogs. |

## Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <img src="./docs/screenshots/torrent.png" alt="BitTorrent inspector with peers, ratio, and file selection" /><br />
      <sub><b>BitTorrent inspector</b> — peers, ratio, tracker & file selection</sub>
    </td>
    <td align="center" width="50%">
      <img src="./docs/screenshots/add-download.png" alt="New download dialog supporting URLs, magnet links, and .torrent files" /><br />
      <sub><b>New download</b> — URL, magnet, <code>.torrent</code> & connections</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="./docs/screenshots/grabber.png" alt="Site grabber dialog with link depth and extension filters" /><br />
      <sub><b>Site grabber</b> — depth crawl, hosters & extension filters</sub>
    </td>
    <td align="center" width="50%">
      <img src="./docs/screenshots/settings-downloads.png" alt="Download settings with concurrency, proxy, and site rules" /><br />
      <sub><b>Settings</b> — limits, proxies, site rules & post-queue actions</sub>
    </td>
  </tr>
</table>

## Install

### 1. Dependencies (Arch / Omarchy)

Required: Qt 6 (`base`, `declarative`, `svg`), `libcurl`, `sqlite`, `cmake`, `pkg-config`, a C++17 compiler, and `python3`.  
Optional build deps: `libarchive` (extraction), `libtorrent-rasterbar` + `boost` (BitTorrent).  
Optional runtime deps: `yt-dlp`, `ffmpeg` (video/audio).

```sh
sudo pacman -S --needed base-devel cmake pkgconf qt6-base qt6-declarative \
  qt6-svg curl sqlite hicolor-icon-theme python libarchive boost libtorrent-rasterbar
```

### 2. Build & Install

```sh
git clone https://github.com/Darkiu1337/Cascade-dzk.git
cd Cascade-dzk
./install.sh
```

`install.sh` installs to `~/.local` (override with `PREFIX`), sets up launcher entry, icons, AppStream metadata, `man cascade`, and bash/zsh/fish completions, registers the browser native messaging host, and configures detected browsers automatically:

- **Chromium, Brave/Brave Origin, Edge, Vivaldi, Helium, Thorium** — adds `--load-extension=~/.local/share/cascade/extension/chromium` to `~/.config/<browser>-flags.conf`.
- **Firefox & forks** — installs the signed XPI (`cascade-firefox-signed.xpi`) into detected profiles listed in `profiles.ini`.

Restart your browser once after installing. Use *Settings → Browser → Repair* if the bridge ever disconnects.

<details>
<summary><b>Installer options & manual browser setup</b></summary>

| Command | Effect |
|---|---|
| `./install.sh` | Build and install for the current user (autostart off by default) |
| `./install.sh --autostart` | Also add `~/.config/autostart/cascade.desktop` (`--background`) |
| `./install.sh --no-autostart` | Remove any existing autostart entry |
| `./install.sh --uninstall` | Remove app, desktop files, and browser integration (keeps history/settings/downloads) |
| `./install.sh --uninstall --purge` | Also delete `~/.local/share/cascade` and `~/.config/cascade` (never touches downloads) |

Environment overrides: `PREFIX`, `XDG_DATA_HOME`, `XDG_CONFIG_HOME`, `CASCADE_FIREFOX_XPI`.

**Manual fallback** (e.g. Google Chrome, which ignores `--load-extension`):
- **Chromium-family:** `chrome://extensions` → Developer mode → *Load unpacked* → `~/.local/share/cascade/extension/chromium`
- **Firefox:** open `~/.local/share/cascade/extension/cascade-firefox-signed.xpi` to install permanently (or load `extension/firefox/manifest.json` temporarily in `about:debugging`).

See [`packaging/README.md`](./packaging/README.md) for the Arch `PKGBUILD` recipe and [`extension/README.md`](./extension/README.md) for extension development details.

</details>

## CLI & Keyboard Shortcuts

Launching a URL, `magnet:` link, or `.torrent` file from a file manager or `xdg-open` opens only the **standalone download popup** in the running instance (starting Cascade in the background if needed) without raising the main window.

| Command | Action |
|---|---|
| `cascade add [--paused\|--no-start] [--dir DIR] [--connections N] [--show] [--json] <url\|magnet\|file.torrent...>` | Queue downloads directly in the background |
| `cascade batch [options] <url...>` | Queue URLs using the batch pattern parser |
| `cascade list` / `cascade status` | Print queue state as JSON |
| `cascade pause\|resume\|remove\|open\|extract\|verify <id>` | Control one download (`remove --delete-file` deletes from disk) |
| `cascade pause-all` / `resume-all` / `open-folder` | Queue-wide actions (also exposed as launcher actions) |
| `cascade --new-download` / `--background` | Open the New Download dialog / start hidden |

Run `man cascade` or `cascade --help` for the full reference.

<details>
<summary><b>Keyboard shortcuts</b></summary>

| Key | Action | Key | Action |
|---|---|---|---|
| `N` | New download | `Space` | Pause / resume selected |
| `B` | Batch links | `Enter` | Open selected file |
| `G` | Site grabber | `Delete` | Remove from list |
| `/` | Search | `↑` `↓` / `Home` `End` / `PgUp` `PgDn` | Navigate list |
| `,` | Settings (`1`–`6` switch tabs) | `Ctrl+Shift+P` / `Ctrl+Shift+R` | Pause / resume queue |
| `?` | Shortcuts & help | `Ctrl+O` | Open download folder |
| `Esc` | Clear focus / selection | `Ctrl+Q` | Quit |

</details>

## Architecture & Security

- **Single native process:** C++17 + compiled Qt Quick UI with one `libcurl` network thread (plus an optional `libtorrent` thread). No embedded browser, daemon, or privileged helper.
- **Direct offset writes:** Segments write straight into one `.cascadepart` file, then `fsync` and rename on completion.
- **Private local IPC:** The browser bridge binds only to `127.0.0.1` with a random bearer token stored in owner-only `~/.local/share/cascade/ipc.json`. Native messaging manifests allow only Cascade's Chromium ID and `cascade@cascade.local`.
- **Your data stays yours:** Settings (`~/.config/cascade/settings.json`), SQLite history/cookies (`~/.local/share/cascade/cascade.db`), and torrent state (`~/.local/share/cascade/torrents/`) are per-user. Uninstalling or purging never deletes downloaded files.

<details>
<summary><b>Repository layout</b></summary>

```text
src/downloadengine.*     libcurl multi loop (probe, segments, retries, writes)
src/torrentengine.*      optional libtorrent session thread
src/backend.*            queue, SQLite history, settings, IPC, grabber, video
src/extractor.*          optional libarchive extraction
src/ipcserver.*          token-protected loopback HTTP bridge
src/nativehost.cpp       browser stdio native messaging host
src/portalfilepicker.*   xdg-desktop-portal folder and .torrent picker
src/tray.*               StatusNotifierItem tray icon and menu
src/*.qml                Qt Quick interface
extension/               MV3 extension source (Chromium & Firefox) + signed XPI
share/                   desktop entry, icon, AppStream metadata, man page, completions
packaging/               Arch PKGBUILD and packaging notes
```

</details>

## Credits & License

Browser extension adapted from [Prism](https://github.com/FortoGraphy/prism-download-manager) (MIT). Application scaffold and theme/translation helpers follow the Omarchy app templates by David Heinemeier Hansson (MIT).

Released under the [MIT License](./LICENSE).
