<div align="center">

<img src="./share/cascade.svg" alt="Cascade" width="72" />

# Cascade

**Fast, native download manager for Linux — C++17, Qt 6 Quick, and `libcurl`.**

[![Tests](https://img.shields.io/github/actions/workflow/status/Darkiu1337/Cascade-dzk/test.yml?branch=master&style=flat-square&label=tests)](https://github.com/Darkiu1337/Cascade-dzk/actions)
[![Stack](https://img.shields.io/badge/stack-C%2B%2B17%20%C2%B7%20Qt%206%20%C2%B7%20libcurl-c8323c?style=flat-square)](#install)
[![License: MIT](https://img.shields.io/badge/license-MIT-6e7681?style=flat-square)](./LICENSE)

[Features](#features) · [Screenshots](#screenshots) · [Install](#install) · [CLI & Shortcuts](#cli--shortcuts)

</div>

<p align="center">
  <img src="./docs/screenshot.png" alt="Cascade main window" width="100%" />
</p>

## Features

| Area | Highlights |
|---|---|
| **Segmented HTTP(S)** | Up to 16 parallel connections per file with dynamic work stealing, direct `.cascadepart` writes, crash-safe checkpointing, and `If-Range` verification. |
| **Browser Capture** | Chromium-family and Firefox MV3 extension over a loopback-only native messaging host (`127.0.0.1` + bearer token), media sniffing, and **Add link** popup. |
| **Video & Audio** | Downloads from YouTube, Vimeo, SoundCloud, and 1,800+ sites (plus HLS/DASH) via `yt-dlp` and `ffmpeg`. |
| **BitTorrent** *(optional)* | `libtorrent-rasterbar` support for magnet links and `.torrent` files, file selection, seeding limits, DHT, PEX, LSD, and UPnP/NAT-PMP. |
| **Batch & Grabber** | URL lists, range patterns (`file[001-100].zip`), depth crawling with extension filters, and hoster resolution (MediaFire, Gofile, Pixeldrain, Archive.org). |
| **Verify & Queue** | Checksums (`SHA-256`/`512`, `MD5`, `SHA-1`), Metalink, optional `libarchive` extraction, proxies, per-host rules, speed limits, scheduling, and system tray. |
| **Themes & i18n** | Built-in dark/crimson theme with optional live light/dark system palette support; English and Brazilian Portuguese catalogs. |

## Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <img src="./docs/screenshots/torrent.png" alt="BitTorrent inspector" /><br />
      <sub><b>BitTorrent</b> — peers, ratio, tracker & file selection</sub>
    </td>
    <td align="center" width="50%">
      <img src="./docs/screenshots/add-download.png" alt="New download dialog" /><br />
      <sub><b>New download</b> — URL, magnet, <code>.torrent</code> & connections</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="./docs/screenshots/grabber.png" alt="Site grabber dialog" /><br />
      <sub><b>Site grabber</b> — depth crawl & extension filters</sub>
    </td>
    <td align="center" width="50%">
      <img src="./docs/screenshots/settings-downloads.png" alt="Download settings" /><br />
      <sub><b>Settings</b> — limits, proxies & per-site rules</sub>
    </td>
  </tr>
</table>

## Install

```sh
git clone https://github.com/Darkiu1337/Cascade-dzk.git
cd Cascade-dzk
./install.sh
```

Or build the Arch package from [`packaging/arch/PKGBUILD`](./packaging/arch/PKGBUILD):

```sh
cd packaging/arch && makepkg -si
```

<details>
<summary><b>Dependencies, flags & browser setup</b></summary>

- **Arch Linux:** `sudo pacman -S --needed base-devel cmake ninja pkgconf qt6-base qt6-declarative qt6-svg curl sqlite hicolor-icon-theme python libarchive boost libtorrent-rasterbar` *(optional runtime: `yt-dlp`, `ffmpeg`)*

| Flag | Effect |
|---|---|
| `--prefix <dir>` | Install to a custom prefix (default: `~/.local`, or `$PREFIX`) |
| `--autostart` / `--no-autostart` | Manage `~/.config/autostart/cascade.desktop` |
| `--uninstall` / `--uninstall --purge` | Remove app files (and optionally config/data; never touches downloads) |

`./install.sh` automatically registers the browser native host and extension for Chromium-family browsers and Firefox profiles. Restart your browser once after installing. Development: `./bin/build && ./bin/test -V`.

</details>

## CLI & Shortcuts

| Command / Key | Action |
|---|---|
| `cascade add [--paused] [--dir DIR] <url\|magnet\|file.torrent>` | Queue downloads in the background |
| `cascade list` / `status` / `pause` / `resume` / `remove <id>` | Inspect or control the queue (`man cascade` for full reference) |
| `N` / `B` / `G` / `/` | New download / Batch / Site grabber / Search |
| `Space` / `Enter` / `Delete` | Pause-resume / Open / Remove selected |
| `Ctrl+,` / `,` / `?` / `Ctrl+Q` | Settings / Shortcuts / Quit |

## Credits & License

Browser extension adapted from [Prism](https://github.com/FortoGraphy/prism-download-manager) (MIT).

MIT — see [LICENSE](./LICENSE).
