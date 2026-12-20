# Cascade

A fast, native download manager for Linux, built with Qt Quick and libcurl.
It splits a file into up to 16 connections, survives pauses and restarts,
takes over downloads from the browser, grabs video and audio with yt-dlp, and
downloads BitTorrent magnets and .torrent files when built with libtorrent.

No web view. No accounts. No telemetry. No AI. One small process, one window.

![Cascade](./docs/screenshot.png)

## What it does

- **Segmented HTTP(S) downloads** with up to 16 connections (FTP uses a single
  stream), dynamic work stealing, positioned writes into a single
  `.cascadepart`, and resumable segment state that survives a crash or a reboot.
- **Pause, resume, retry and restart** without losing what is already on disk.
  Servers that change the file are detected through `If-Range` and validators.
- **A real browser integration** — Chromium family and Firefox, through the
  same native messaging protocol IDM uses (loopback HTTP with a bearer token).
  Click a link and Cascade takes it over; hold Alt to leave it to the browser.
- **Video and audio** from YouTube, Vimeo, SoundCloud and 1,800+ other sites.
  Pick a resolution and get MP4, or MP3 only. Captured HLS and DASH streams
  work too.
- **BitTorrent** (optional, built with libtorrent-rasterbar): paste a magnet
  link, pick a .torrent file or drop one on the window. Choose files in the
  inspector, cap download and upload speeds, and optionally seed by ratio,
  time or manually (off by default). Settings control the listen port and
  DHT, peer exchange, local discovery and UPnP/NAT-PMP defaults.
- **Batch links**: paste a list, or expand `file[001-100].zip` and
  `file{a-f}.zip` patterns.
- **Site grabber**: walk a page to a chosen depth, filter by extension, pick
  what to download.
- **System tray, clipboard watch, proxy & rules**: closes to the system tray,
  supports HTTP/SOCKS proxies, category subfolders, duplicate-file rules, queues,
  global and per-download speed limits, and a download time window.
- **Verification, priorities and extraction**: verify downloaded files with
  SHA-256/SHA-512 (and MD5/SHA-1 for compatibility) from a pasted hash, a
  sidecar file or server digest; reorder and prioritize queued downloads; and
  extract ZIP/7z/RAR/tar archives (single-file archives) when built with
  libarchive. Metalink (`.meta4`/`.metalink`) manifests queue their files and
  mirrors with checksums.
- **Follows Omarchy**: reads the desktop theme (light and dark tonal ramp),
  window rounding, language and right-to-left layout live, with an optional
  built-in Cascade Midnight palette.

## Install

Requires Qt 6, libcurl, cmake, a C++ compiler, pkg-config, and `python3` for
the native host registration. `libarchive` enables archive extraction when
present at build time. `libtorrent-rasterbar` (with Boost headers, package
`boost` on Arch) enables native BitTorrent support when present at build time;
without it Cascade still builds and torrent controls stay hidden. On
Omarchy/Arch:

```sh
sudo pacman -S --needed base-devel cmake pkgconf qt6-base qt6-declarative \
  qt6-svg curl sqlite hicolor-icon-theme python libarchive boost libtorrent-rasterbar
```

Optional runtime tools: `yt-dlp` and `ffmpeg` for video/audio.

Then:

```sh
./install.sh
```

It installs to `~/.local` (or `PREFIX`), registers the native messaging host
for Chrome, Chromium, Brave, Edge, Vivaldi and Opera (plus existing Firefox
profiles), copies the unpacked extension to `~/.local/share/cascade/extension`,
enables the extension in detected Chromium-family browsers (through their
`--load-extension` flags file) and installs the signed Firefox XPI into detected
Firefox profiles, and adds the launcher entry, icon, AppStream metadata, man
page (`man cascade`) and bash/zsh/fish shell completions. The CMake install
places all of these package files; `install.sh` also builds/copies the extension
if npm is available and writes the browser host manifests.

Installer options:

| Option | Effect |
|---|---|
| `./install.sh` | Build and install for the current user; does not create an autostart entry (use `--no-autostart` to remove an existing one) |
| `./install.sh --autostart` | Also create `~/.config/autostart/cascade.desktop` running `<PREFIX>/bin/cascade --background` |
| `./install.sh --no-autostart` | Remove any existing Cascade autostart entry |
| `./install.sh --uninstall` | Remove binaries, desktop entry, icon, license, AppStream metadata, man page, completions, extension copy, auto-installed browser extensions, browser native host manifests and autostart entry. Keeps settings, history and downloads. |
| `./install.sh --uninstall --purge` | Same as `--uninstall`, and also removes `~/.local/share/cascade` and `~/.config/cascade` (history, settings, extension data). Never removes your downloads or download folder. |
| `./install.sh --help` | Show usage and environment variables |

`PREFIX` controls the installation prefix for binaries and packaged share files
(desktop entry, icon, man page, completions); the default is `~/.local`.
`XDG_DATA_HOME` and `XDG_CONFIG_HOME` select the user data/config directories
for the extension copy, history, settings and browser manifests.
`CASCADE_FIREFOX_XPI` overrides which signed Firefox XPI is installed; by
default `install.sh` uses the latest file in `extension/signed/`. Missing
build dependencies are reported with the matching Arch/Omarchy package names.

For the browser extension, `install.sh` configures what it can find:

1. **Chromium-family browsers (Chromium, Brave/Brave Origin, Edge, Vivaldi,
   Helium, Thorium)** — it appends `--load-extension=<extension_dir>/chromium`
   to the browser's `~/.config/<browser>-flags.conf`, which is honored by
   the Arch/Omarchy browser wrappers. Restart the browser to load it.
2. **Firefox and Firefox-based forks** — it copies the Mozilla-signed XPI
   `cascade-firefox-signed.xpi` into each profile's `extensions/` directory
   listed in `profiles.ini` (including profiles under `~/.config/mozilla/firefox`
   and existing fork roots). Restart Firefox to load it.

Manual fallback if a browser was not detected (for example Google Chrome,
which ignores `--load-extension`):

- **Chromium / Brave / Edge / Vivaldi / Opera** — open `chrome://extensions`,
  enable Developer mode, choose *Load unpacked*, and select
  `~/.local/share/cascade/extension/chromium`.
- **Firefox** — open `about:debugging#/runtime/this-firefox`, choose
  *Load Temporary Add-on*, and select
  `~/.local/share/cascade/extension/firefox/manifest.json`, or open the
  signed XPI `~/.local/share/cascade/extension/cascade-firefox-signed.xpi` to
  install it permanently.

Restart the browser once if it was open during installation. *Settings →
Browser → Repair* rewrites the host manifest if the connection is ever lost.

## Desktop integration and CLI

The desktop entry (`share/cascade.desktop`) launches `cascade %U`. Positional
arguments without a subcommand — URLs, magnet links and `.torrent` files sent
by the launcher, file manager or `xdg-open` — resolve their metadata and open
the standalone download popup (name, size, save folder and options) in the
running instance, starting Cascade in the background when none is running.
They never open the main window. It declares
`application/x-bittorrent` and `x-scheme-handler/magnet` MIME associations so
`xdg-open` and the desktop hand magnet links and `.torrent` files directly to
Cascade instead of falling back to a web browser, plus four launcher actions:

| Launcher action | Command | Purpose |
|---|---|---|
| New Download | `cascade --new-download` | Show the app and open the New Download dialog |
| Pause All | `cascade pause-all` | Pause all active downloads |
| Resume All | `cascade resume-all` | Resume paused downloads |
| Open Download Folder | `cascade open-folder` | Open the configured download folder in the file manager |

Run `cascade --help` for the compact summary; the full reference is in
`man cascade`. The local CLI surface is:

| Command | Purpose |
|---|---|
| `cascade add [--paused\|--no-start] [--dir DIR] [--connections N] [--show] [--json] <url\|magnet\|file.torrent...>` | Add HTTP/FTP URLs, magnet links or local .torrent paths directly to the queue in the background without the download popup (for CLI and scripts); JSON output includes `ids`, `count` and per-item `errors` |
| `cascade batch [options] <url...>` | Add a batch of URLs using the batch-link parser; accepts the same options as `add` |
| `cascade list` / `cascade status` | Print queue state as JSON; exits non-zero if no instance is running |
| `cascade pause <id>` / `resume <id>` / `remove <id> [--delete-file]` | Control one download; `remove` without `--delete-file` leaves the file on disk |
| `cascade open <id>` / `extract <id>` / `verify <id>` | Open the file, extract a completed archive (with libarchive), or verify its checksum |
| `cascade pause-all` / `resume-all` / `open-folder` | Queue-wide actions used by the launcher; pausing also pauses seeding torrents |
| `cascade --new-download` | Show the app and open the New Download dialog |
| `cascade [--background] [url...]` | Main entry: launch the app, or open positional URLs, magnet links or `.torrent` files from the launcher (`%U`) in the standalone download popup without showing the main window (`--show` applies only to `add`/`batch` and to showing the app without links) |

`--json` is accepted for script compatibility; commands that return results
print JSON objects. `install.sh` rewrites the installed desktop entry's
`Exec` lines (including launcher actions) to the absolute binary path. It
leaves the path unquoted when it is safe (for example
`/home/you/.local/bin/cascade`) and applies desktop-entry quoting only when it
contains spaces or other reserved characters; a safe unquoted path is what
lets `xdg-open` locate `cascade` directly instead of falling back to
`$BROWSER` or Firefox. See `share/man/cascade.1` for the full command
reference, files and environment variables.

Autostart is opt-in and off by default. `./install.sh --autostart` writes
`$XDG_CONFIG_HOME/autostart/cascade.desktop` (usually
`~/.config/autostart/cascade.desktop`) with an absolute
`Exec=<PREFIX>/bin/cascade --background` (quoted only when the path needs it);
`./install.sh --no-autostart` or deleting that file disables it.

### Permissions and security notes

- Cascade runs entirely as the current user. It has no daemon, no privileged
  helper, no accounts and no telemetry.
- The browser bridge listens only on `127.0.0.1` (the loopback interface) and
  requires a random bearer token. The port and token are kept in
  `~/.local/share/cascade/ipc.json` with owner-only permissions; do not expose
  or share `CASCADE_DATA_DIR`.
- Native messaging manifests allow only the Cascade Chromium extension ID
  and the Firefox ID `cascade@cascade.local`. `install.sh` writes manifests
  for known Chromium-family browsers plus discovered profiles and existing
  Firefox profiles; *Settings → Browser → Repair* rewrites them on demand.
- Settings (`~/.config/cascade/settings.json`), history and captured cookies
  (`~/.local/share/cascade/cascade.db`) are private per-user files. They stay
  on disk after `--uninstall` unless `--uninstall --purge` is used.
- Downloads are written to the configured download folder (normally
  `~/Downloads`); uninstalling or purging never deletes downloads, and purge
  skips any data/config folder that contains the configured download folder.

## Packaging

Packaging assets live alongside the app sources:

- `share/cascade.desktop` — launcher entry and actions.
- `share/dev.cascade.Cascade.metainfo.xml` — AppStream metadata (`CC0-1.0`
  metadata, MIT project license).
- `share/man/cascade.1` — man page (`man cascade`).
- `share/completions/cascade.{bash,zsh,fish}` — shell completions.
- `packaging/arch/PKGBUILD` — Arch/Omarchy package recipe.
- `packaging/README.md` — install paths, CMake rules, PKGBUILD walkthrough and
  validation commands.

The Arch recipe expects a local release archive named
`cascade-1.0.0.tar.gz` with a top-level `cascade-1.0.0/` directory until a
tagged upstream release tarball URL exists; see `packaging/README.md` for the
`git archive` command, checksum step and `makepkg -si` instructions. The
package installs the browser extension under `/usr/share/cascade/extension`
when built with npm, including the signed Firefox XPI; *Load unpacked* from that
folder for Chromium or open the signed XPI for Firefox. `install.sh` remains
the option that writes native messaging manifests and installs the browser
extensions into your home directory.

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
| `Home` / `End` | First or last download |
| `PageUp` / `PageDown` | Move a page in the list |
| `Ctrl+Shift+P` / `Ctrl+Shift+R` | Pause or resume the queue |
| `Ctrl+O` | Open download folder |
| `Tab` | Move focus between controls |
| `,` | Settings |
| `?` | Shortcuts and help |
| `Ctrl+Q` | Quit |

## How it is built

```
src/downloadengine.*     libcurl multi loop: probe, segments, retries, writes
src/torrentengine.*      libtorrent session on its own thread (optional build)
src/backend.*            queue, SQLite history, settings, IPC, grabber, videos
src/extractor.*          archive extraction (libarchive when available)
src/ipcserver.*          loopback HTTP for the native host (token protected)
src/nativehost.cpp       the browser's stdio native messaging host
src/portalfilepicker.*   folder and .torrent chooser through xdg-desktop-portal
src/tray.*               system tray icon and menu (StatusNotifierItem)
src/Main.qml             the window; the rest of src/*.qml are its parts
extension/               MV3 extension for Chromium and Firefox
share/                   desktop entry, AppStream metadata, man page, completions
packaging/               Arch PKGBUILD and packaging notes
```

Downloads are written straight to their final offsets in one part file, then
`fsync`ed and renamed. The database keeps the queue and history; the engine
checkpoints segment positions every 1.5 seconds, so an interrupted download
picks up where it stopped instead of starting again.

The application is a single C++ process with one network thread (plus a
dedicated libtorrent thread when built with torrent support). The UI is
compiled QML; there is no embedded browser and no JavaScript runtime doing the
work. Torrent metadata, .fastresume files and resolved .torrent copies live
only in the private data directory (`$XDG_DATA_HOME/cascade/torrents/`) with
owner-only permissions; downloaded files stay in the chosen download folder.

## Credits

The browser extension is adapted from [Prism](https://github.com/FortoGraphy/prism-download-manager)
(MIT), keeping its protocol and capture logic. The application scaffold and
theme/translation helpers follow the Omarchy app templates by David Heinemeier
Hansson (MIT). Cascade itself is MIT licensed.
