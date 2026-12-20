# Packaging and desktop integration

This directory contains the Arch/Omarchy package recipe. The desktop entry,
AppStream metadata, man page, and shell completions live under `share/` so
both `install.sh` (via CMake) and distribution packages install the same
files.

## Files

| Path | Installed location |
|---|---|
| `share/cascade.desktop` | `/usr/share/applications/cascade.desktop` |
| `share/cascade.svg` | `/usr/share/icons/hicolor/scalable/apps/cascade.svg` |
| `share/dev.cascade.Cascade.metainfo.xml` | `/usr/share/metainfo/dev.cascade.Cascade.metainfo.xml` |
| `share/man/cascade.1` | `/usr/share/man/man1/cascade.1` |
| `share/completions/cascade.bash` | `/usr/share/bash-completion/completions/cascade` |
| `share/completions/cascade.zsh` | `/usr/share/zsh/site-functions/_cascade` |
| `share/completions/cascade.fish` | `/usr/share/fish/vendor_completions.d/cascade.fish` |
| `LICENSE` | `/usr/share/licenses/cascade/LICENSE` |

### CMake install rules

The top-level `CMakeLists.txt` installs the two binaries, desktop entry, icon,
license, AppStream metadata, man page and shell completions; `install.sh` uses
`cmake --install` and therefore gets all of them. The PKGBUILD's `package()`
keeps the same installs as an idempotent fallback in case it is built against
an older CMake file.

## Desktop entry and actions

The main entry uses `Exec=cascade %U`: launchers, file managers and
`xdg-open` pass URLs, magnet links or `.torrent` files to Cascade as
positional arguments without a subcommand. Cascade resolves them and opens
the standalone download popup (without the main window) in the running
instance, or starts a background instance when none is running; `cascade add`
still queues downloads directly in the background for CLI and scripts. The
entry declares `MimeType=application/x-bittorrent;x-scheme-handler/magnet;` so
the desktop routes `.torrent` files and magnet links to Cascade via
`xdg-open` instead of a web browser, and `install.sh`/`PKGBUILD` refresh the
desktop database when `update-desktop-database` is available. `install.sh`
writes the installed `Exec` lines (including actions) with the absolute
binary path unquoted when it is safe (for example
`/home/you/.local/bin/cascade`) and quotes/escapes it only when the path
contains spaces or other reserved characters, keeping `xdg-open`'s command
lookup working. The four launcher actions use the local CLI contract:

| Action | `Exec=` | Purpose |
|---|---|---|
| New Download | `cascade --new-download` | Show the app and open the New Download dialog |
| Pause All | `cascade pause-all` | Pause all active downloads |
| Resume All | `cascade resume-all` | Resume paused downloads |
| Open Download Folder | `cascade open-folder` | Open the configured download folder |

CLI surface documented in `man cascade` and the completions: `add <url|magnet|file.torrent...>`,
`batch <url...>`, `list`/`status`, `pause`/`resume`/`remove`/`open`/`extract`/
`verify <id>`, `pause-all`, `resume-all`, `open-folder`, `--new-download`,
`--background`, `--show` (with `add`/`batch` or no links), `--json`, `--paused`/`--no-start`, `--dir`,
`--connections`, and `--delete-file`. If the CLI contract changes, update the
desktop actions and completions together.

Torrent MIME associations (`application/x-bittorrent` and
`x-scheme-handler/magnet`) route `.torrent` files and `magnet:` links through
`xdg-open` to Cascade's standalone download popup, without a browser
fallback. Cascade also exports/imports a JSON queue format
(`cascade-queue`), but no file-open handler for a dedicated queue MIME type
is wired into the binary, so that association is not claimed.

Autostart is opt-in through the installer (`./install.sh --autostart`),
which writes `$XDG_CONFIG_HOME/autostart/cascade.desktop` (usually
`~/.config/autostart/cascade.desktop`) with an absolute
`Exec=<prefix>/bin/cascade --background` (quoted only when the path needs it).
It is not installed by default; remove it with `./install.sh --no-autostart`
or by deleting the file.

## Arch / Omarchy package

Prerequisites:

```sh
sudo pacman -S --needed base-devel cmake pkgconf qt6-base qt6-declarative \
  qt6-svg curl sqlite libarchive boost libtorrent-rasterbar hicolor-icon-theme nodejs npm
```

Optional runtime tools: `yt-dlp` and `ffmpeg`. `libarchive` is a dependency
of the Arch package because the binary links it when present at build time;
`libtorrent-rasterbar` (with `boost` headers at build time) enables native
BitTorrent support; the npm/node packages build the browser extension for
packaging.

Because there is no tagged release yet, `packaging/arch/PKGBUILD` expects a
release archive rather than inventing an upstream tarball URL:

```sh
cd packaging/arch
# From the repository root, with a clean commit/tag:
git archive --prefix="cascade-1.0.0/" -o packaging/arch/cascade-1.0.0.tar.gz HEAD
sha256sum packaging/arch/cascade-1.0.0.tar.gz
```

Put the resulting hash in place of `REPLACE_WITH_SHA256SUM` in the PKGBUILD
(or run `updpkgsums` inside `packaging/arch`), then build and install:

```sh
cd packaging/arch
makepkg -si
```

Once a release tag exists, the `source=` line can point at the tagged
archive URL, keeping the `cascade-$pkgver/` directory prefix or adjusting
`cd` in `build()`/`package()` to match the extracted directory.

Installed files:

- `/usr/bin/cascade` and `/usr/bin/cascade-native-host`
- `/usr/share/applications/cascade.desktop`
- `/usr/share/icons/hicolor/scalable/apps/cascade.svg`
- `/usr/share/metainfo/dev.cascade.Cascade.metainfo.xml`
- `/usr/share/man/man1/cascade.1`
- bash, zsh, and fish completions
- `/usr/share/licenses/cascade/LICENSE`
- `/usr/share/cascade/extension/{chromium,firefox}` when npm is available,
  plus `cascade-firefox-signed.xpi` from `extension/signed/`

The native messaging host manifests are written per user at runtime by
`cascade`'s *Settings → Browser → Repair* action, or at install time by
`install.sh`. `install.sh` also enables the unpacked extension in detected
Chromium-family browsers via their `*-flags.conf` and installs the signed
Firefox XPI into detected Firefox profiles. The package itself does not write
into a user's home directory; load the packaged extension unpacked from
`/usr/share/cascade/extension/chromium` or `/usr/share/cascade/extension/firefox/manifest.json`.

## Validation

```sh
desktop-file-validate share/cascade.desktop
appstreamcli validate share/dev.cascade.Cascade.metainfo.xml
xmllint --noout share/dev.cascade.Cascade.metainfo.xml
bash -n install.sh share/completions/cascade.bash
man -l share/man/cascade.1
```

The AppStream metadata deliberately has no screenshot or URL entries until
a public release URL is available; AppStream requires remote image URLs for
screenshots, and placeholder links would be broken metadata. Add a
`<url type="homepage">` and `<screenshots>` block at release time.
