#!/bin/bash
# Installs or removes Cascade for the current user: binaries, icon, desktop
# entry, AppStream metadata, man page, shell completions, the browser's native
# messaging host, the unpacked extension, and an optional XDG autostart entry.
set -euo pipefail

root="$(cd "$(dirname "$0")" && pwd)"
prefix="${PREFIX:-$HOME/.local}"
data_home="${XDG_DATA_HOME:-$HOME/.local/share}"
config_home="${XDG_CONFIG_HOME:-$HOME/.config}"
extension_dir="$data_home/cascade/extension"
autostart_file="$config_home/autostart/cascade.desktop"

say() { printf '\033[1;38;5;208m::\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m::\033[0m %s\n' "$*" >&2; }
die() { printf '\033[1;31m::\033[0m %s\n' "$*" >&2; exit 1; }

usage() {
  cat <<'EOF'
Usage: ./install.sh [OPTIONS]

Install Cascade for the current user (default), or remove it.

Options:
  --autostart     Also create an XDG autostart entry running `cascade --background`
  --no-autostart  Remove any Cascade autostart entry instead of creating one
  --uninstall     Remove Cascade application files: binaries, desktop entry,
                  icon, license, AppStream metadata, man page, completions,
                  extension copy, browser native host manifests, and autostart
                  entry. Settings, history and downloads are kept.
  --purge         With --uninstall, also remove the Cascade data/config
                  directories (history, settings, extension data). Never
                  removes your downloads or the download folder.
  -h, --help      Show this help

Environment:
  PREFIX           Installation prefix for binaries and share files (default: ~/.local)
  XDG_DATA_HOME    XDG data directory for app data/extension copy (default: ~/.local/share)
  XDG_CONFIG_HOME  XDG config directory for settings/manifests (default: ~/.config)
EOF
}

check_dependencies() {
  local missing=() tool
  for tool in cmake c++ make pkg-config python3; do
    command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
  done
  if command -v pkg-config >/dev/null 2>&1; then
    pkg-config --exists libcurl 2>/dev/null || missing+=("libcurl (curl)")
    if ! pkg-config --exists Qt6Core Qt6Quick Qt6QuickControls2 Qt6Sql 2>/dev/null; then
      missing+=("Qt 6 development files (qt6-base, qt6-declarative)")
    fi
  fi
  if [ "${#missing[@]}" -gt 0 ]; then
    {
      echo "Missing build dependencies:"
      printf '  - %s\n' "${missing[@]}"
      cat <<'EOF'

On Arch/Omarchy install them with:
  sudo pacman -S --needed base-devel cmake pkgconf qt6-base qt6-declarative \
    qt6-svg curl sqlite hicolor-icon-theme python libarchive boost libtorrent-rasterbar

yt-dlp and ffmpeg are optional (video and audio). libarchive enables archive
extraction when present at build time. libtorrent-rasterbar with Boost headers
(boost) enables native BitTorrent support when present at build time; without
it Cascade still builds without torrent controls.
EOF
    } >&2
    exit 1
  fi
}

remove_file() {
  local path="$1"
  if [ -e "$path" ] || [ -L "$path" ]; then
    rm -f -- "$path" || die "Could not remove $path"
    say "Removed $path"
    removed=$((removed + 1))
  fi
}

path_contains() {
  local parent child
  parent="$(realpath -m -- "$1" 2>/dev/null || true)"
  child="$(realpath -m -- "$2" 2>/dev/null || true)"
  [ -n "$parent" ] && [ -n "$child" ] || return 1
  case "$child/" in
    "$parent/"*) return 0 ;;
    *) return 1 ;;
  esac
}

remove_tree() {
  local path="$1" real data_real config_real
  case "$path" in
    ""|"/"|"$HOME"|"$HOME/")
      die "Refusing to remove unsafe path: ${path:-<empty>}"
      ;;
    */cascade)
      ;;
    *)
      die "Refusing to remove unexpected path: $path"
      ;;
  esac
  if [ -L "$path" ]; then
    die "Refusing to remove symlinked path: $path"
  fi
  real="$(realpath -m -- "$path" 2>/dev/null || true)"
  case "$real" in
    ""|"/"|"/cascade")
      die "Refusing to remove unsafe resolved path: ${real:-<empty>}"
      ;;
    */cascade)
      ;;
    *)
      die "Refusing to remove unexpected resolved path: $real"
      ;;
  esac
  data_real="$(realpath -m -- "$data_home" 2>/dev/null || true)"
  config_real="$(realpath -m -- "$config_home" 2>/dev/null || true)"
  case "$real" in
    "$data_real"/*|"$config_real"/*) ;;
    *) die "Refusing to remove path outside XDG data/config directories: $real" ;;
  esac
  if [ -e "$real" ] || [ -L "$real" ]; then
    rm -rf -- "$real" || die "Could not remove $real"
    say "Removed $real"
    removed=$((removed + 1))
  fi
}

download_dir_from_settings() {
  local settings_file="${CASCADE_CONFIG_DIR:-$config_home/cascade}/settings.json"
  local detected=""
  if command -v python3 >/dev/null 2>&1; then
    detected="$(python3 - "$settings_file" <<'PY' 2>/dev/null || true
import json, os, sys
path = sys.argv[1]
value = ""
try:
    with open(path) as f:
        value = str(json.load(f).get("downloadDir") or "")
except Exception:
    pass
print(value or os.path.join(os.path.expanduser("~"), "Downloads"))
PY
)"
  elif [ -f "$settings_file" ]; then
    # Without python3 we cannot safely know the configured download folder.
    printf '%s\n' "__UNREADABLE__"
    return
  fi
  if [ -n "$detected" ]; then
    printf '%s\n' "$detected"
  else
    printf '%s\n' "$HOME/Downloads"
  fi
}

mode=install
purge=0
autostart=0
no_autostart=0
while [ "$#" -gt 0 ]; do
  case "$1" in
    --uninstall) mode=uninstall ;;
    --purge) purge=1 ;;
    --autostart) autostart=1 ;;
    --no-autostart) no_autostart=1 ;;
    -h|--help) usage; exit 0 ;;
    *) die "Unknown option: $1 (try --help)" ;;
  esac
  shift
done

if [ "$purge" -eq 1 ] && [ "$mode" != "uninstall" ]; then
  die "--purge can only be used with --uninstall"
fi
if [ "$autostart" -eq 1 ] && [ "$no_autostart" -eq 1 ]; then
  die "Choose either --autostart or --no-autostart, not both"
fi
if [ "$autostart" -eq 1 ] && [ "$mode" = "uninstall" ]; then
  die "--autostart cannot be combined with --uninstall"
fi

if [ "$mode" = "uninstall" ]; then
  say "Uninstalling Cascade from $prefix"
  if command -v pgrep >/dev/null 2>&1 && pgrep -x cascade >/dev/null 2>&1; then
    if [ "$purge" -eq 1 ]; then
      die "Cascade is running; quit it before running --uninstall --purge."
    fi
    warn "Cascade appears to be running; quit it before uninstalling."
  fi

  removed=0
  download_dir="$(download_dir_from_settings)"
  remove_file "$prefix/bin/cascade"
  remove_file "$prefix/bin/cascade-native-host"

  share_roots=("$prefix/share")
  if [ "$data_home" != "$prefix/share" ]; then
    share_roots+=("$data_home")
  fi
  for share_root in "${share_roots[@]}"; do
    remove_file "$share_root/applications/cascade.desktop"
    remove_file "$share_root/icons/hicolor/scalable/apps/cascade.svg"
    remove_file "$share_root/licenses/cascade/LICENSE"
    remove_file "$share_root/metainfo/dev.cascade.Cascade.metainfo.xml"
    remove_file "$share_root/metainfo/cascade.metainfo.xml"
    remove_file "$share_root/man/man1/cascade.1"
    remove_file "$share_root/bash-completion/completions/cascade"
    remove_file "$share_root/zsh/site-functions/_cascade"
    remove_file "$share_root/fish/vendor_completions.d/cascade.fish"
  done
  remove_file "$autostart_file"
  if command -v update-desktop-database >/dev/null 2>&1; then
    for share_root in "${share_roots[@]}"; do
      update-desktop-database "$share_root/applications" >/dev/null 2>&1 || true
    done
  fi

  if [ -d "$extension_dir" ] || [ -L "$extension_dir" ]; then
    case "$extension_dir" in
      */cascade/extension)
        if [ -n "$data_home" ] && [ "$data_home" != "/" ]; then
          if path_contains "$extension_dir" "$download_dir"; then
            warn "Skipping $extension_dir because it contains download folder $download_dir"
          elif [ -L "$extension_dir" ]; then
            rm -f -- "$extension_dir" || die "Could not remove symlink $extension_dir"
            say "Removed symlink $extension_dir"
            removed=$((removed + 1))
          else
            rm -rf -- "$extension_dir" || die "Could not remove $extension_dir"
            say "Removed $extension_dir"
            removed=$((removed + 1))
          fi
        else
          warn "Refusing to remove extension directory under unsafe data home: $extension_dir"
        fi
        ;;
      *)
        warn "Refusing to remove unexpected extension path: $extension_dir"
        ;;
    esac
  fi

  if command -v python3 >/dev/null 2>&1; then
    removed_manifests="$(python3 - "$config_home" "$HOME" <<'PY'
import os
import sys

config_home, home = sys.argv[1], sys.argv[2]

candidates = [
    "google-chrome",
    "google-chrome-beta",
    "google-chrome-unstable",
    "chromium",
    "chromium-dev",
    "BraveSoftware/Brave-Browser",
    "BraveSoftware/Brave-Browser-Beta",
    "BraveSoftware/Brave-Browser-Nightly",
    "BraveSoftware/Brave-Origin",
    "BraveSoftware/Brave-Origin-Beta",
    "BraveSoftware/Brave-Origin-Nightly",
    "microsoft-edge",
    "microsoft-edge-beta",
    "microsoft-edge-dev",
    "vivaldi",
    "vivaldi-snapshot",
    "opera",
    "helium",
    "thorium",
    "ungoogled-chromium",
]

def discover(base, prefix=""):
    if not os.path.isdir(base):
        return
    for entry in sorted(os.listdir(base)):
        full = os.path.join(base, entry)
        if os.path.isdir(os.path.join(full, "NativeMessagingHosts")):
            rel = f"{prefix}/{entry}" if prefix else entry
            if rel not in candidates:
                candidates.append(rel)

discover(config_home)
discover(os.path.join(config_home, "BraveSoftware"), "BraveSoftware")

directories = []
for browser in candidates:
    directories.append(os.path.join(config_home, browser, "NativeMessagingHosts"))

directories.append(os.path.join(home, ".mozilla", "native-messaging-hosts"))
for fork in (".librewolf", ".zen", ".floorp", ".waterfox"):
    directories.append(os.path.join(home, fork, "native-messaging-hosts"))

seen = set()
for directory in directories:
    path = os.path.join(directory, "dev.cascade.host.json")
    if path in seen:
        continue
    seen.add(path)
    if os.path.lexists(path):
        try:
            os.remove(path)
            print(path)
        except OSError as error:
            print(f"warning: could not remove {path}: {error}", file=sys.stderr)
PY
)"
    if [ -n "$removed_manifests" ]; then
      while IFS= read -r manifest_path; do
        [ -n "$manifest_path" ] || continue
        say "Removed $manifest_path"
        removed=$((removed + 1))
      done <<< "$removed_manifests"
    fi
  else
    warn "python3 not found; browser native messaging manifests were not removed."
  fi

  purge_skipped=0
  if [ "$purge" -eq 1 ]; then
    if [ "$download_dir" = "__UNREADABLE__" ]; then
      die "python3 is required to verify that --purge will not delete your configured download folder."
    fi
    download_real="$(realpath -m -- "$download_dir" 2>/dev/null || printf '%s' "$download_dir")"
    download_lexical="$(realpath -m -s -- "$download_dir" 2>/dev/null || printf '%s' "$download_dir")"
    for purge_dir in "$data_home/cascade" "$config_home/cascade"; do
      if [ ! -e "$purge_dir" ] && [ ! -L "$purge_dir" ]; then
        continue
      fi
      purge_real="$(realpath -m -- "$purge_dir" 2>/dev/null || printf '%s' "$purge_dir")"
      purge_lexical="$(realpath -m -s -- "$purge_dir" 2>/dev/null || printf '%s' "$purge_dir")"
      case "$download_real/" in
        "$purge_real/"*)
          warn "Skipping purge of $purge_dir because it contains download folder $download_dir"
          purge_skipped=1
          continue
          ;;
      esac
      case "$download_lexical/" in
        "$purge_lexical/"*)
          warn "Skipping purge of $purge_dir because the configured download path is inside it: $download_dir"
          purge_skipped=1
          continue
          ;;
      esac
      remove_tree "$purge_dir"
    done
  fi

  say "Done"
  echo
  echo "Cascade was uninstalled ($removed item(s) removed)."
  if [ "$purge" -eq 1 ] && [ "$purge_skipped" -eq 1 ]; then
    echo "Application files were removed, but one or more data folders were kept because they contain downloads."
  elif [ "$purge" -eq 1 ]; then
    echo "Application data and settings were purged. Your downloads were not touched."
  else
    echo "Settings, history and your downloads were kept."
    echo "To also remove history, settings and application data:"
    echo "  ./install.sh --uninstall --purge"
  fi
  exit 0
fi

check_dependencies

say "Building Cascade"
cmake -S "$root" -B "$root/build" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$root/build" -j"$(nproc)"

say "Installing to $prefix"
cmake --install "$root/build" --prefix "$prefix" >/dev/null
installed_desktop="$prefix/share/applications/cascade.desktop"
if [ -f "$installed_desktop" ]; then
  python3 - "$installed_desktop" "$prefix/bin/cascade" <<'PY'
import sys
path, binary = sys.argv[1], sys.argv[2]
def desktop_quote(value):
    value = value.replace("%", "%%")
    value = value.replace("\\", "\\\\").replace('"', '\\"').replace("`", "\\`").replace("$", "\\$")
    # The key-file layer also consumes backslash escapes, so double them.
    value = value.replace("\\", "\\\\")
    return '"' + value + '"'
quoted = desktop_quote(binary)
try_exec = binary.replace("\\", "\\\\")
with open(path) as f:
    lines = f.read().splitlines()
out = []
for line in lines:
    if line.startswith("Exec=cascade"):
        out.append("Exec=" + quoted + line[len("Exec=cascade"):])
    elif line.startswith("TryExec=cascade"):
        out.append("TryExec=" + try_exec)
    else:
        out.append(line)
with open(path, "w") as f:
    f.write("\n".join(out) + "\n")
PY
  if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$prefix/share/applications" >/dev/null 2>&1 || true
  fi
fi

if command -v npm >/dev/null 2>&1; then
  say "Building the browser extension"
  if [ ! -d "$root/extension/node_modules" ]; then
    (cd "$root/extension" && npm install --silent)
  fi
  (cd "$root/extension" && npm run build >/dev/null)
elif [ ! -d "$root/extension/build/chromium" ]; then
  warn "The extension build is missing and npm is not installed; skipping it."
fi

if [ -d "$root/extension/build/chromium" ]; then
  say "Installing the browser extension"
  rm -rf "$extension_dir"
  mkdir -p "$extension_dir"
  cp -r "$root/extension/build/chromium" "$extension_dir/chromium"
  cp -r "$root/extension/build/firefox" "$extension_dir/firefox"
fi

host_bin="$prefix/bin/cascade-native-host"
extension_id="$(cat "$root/extension/keys/extension-id.txt" 2>/dev/null || echo mfnbbccdojpoliahghmaedkjccgognfo)"

say "Registering the native messaging host"
python3 - "$host_bin" "$extension_id" "$config_home" <<'PY'
import json, os, sys

host, extension_id, config_home = sys.argv[1], sys.argv[2], sys.argv[3]
manifest = {
    "name": "dev.cascade.host",
    "description": "Cascade download manager",
    "path": host,
    "type": "stdio",
    "allowed_origins": [f"chrome-extension://{extension_id}/"],
}
firefox = dict(manifest)
firefox.pop("allowed_origins")
firefox["allowed_extensions"] = ["cascade@cascade.local"]

always_create = {
    "google-chrome",
    "chromium",
    "BraveSoftware/Brave-Browser",
    "BraveSoftware/Brave-Origin",
}

candidates = [
    "google-chrome",
    "google-chrome-beta",
    "google-chrome-unstable",
    "chromium",
    "chromium-dev",
    "BraveSoftware/Brave-Browser",
    "BraveSoftware/Brave-Browser-Beta",
    "BraveSoftware/Brave-Browser-Nightly",
    "BraveSoftware/Brave-Origin",
    "BraveSoftware/Brave-Origin-Beta",
    "BraveSoftware/Brave-Origin-Nightly",
    "microsoft-edge",
    "microsoft-edge-beta",
    "microsoft-edge-dev",
    "vivaldi",
    "vivaldi-snapshot",
    "opera",
    "helium",
    "thorium",
    "ungoogled-chromium",
]

def discover(base, prefix=""):
    if not os.path.isdir(base):
        return
    for entry in os.listdir(base):
        full = os.path.join(base, entry)
        if os.path.isdir(os.path.join(full, "NativeMessagingHosts")):
            rel = f"{prefix}/{entry}" if prefix else entry
            if rel not in candidates:
                candidates.append(rel)

discover(config_home)
discover(os.path.join(config_home, "BraveSoftware"), "BraveSoftware")

registered = []
for browser in candidates:
    profile_dir = os.path.join(config_home, browser)
    if browser not in always_create and not os.path.exists(profile_dir):
        continue
    directory = os.path.join(profile_dir, "NativeMessagingHosts")
    os.makedirs(directory, exist_ok=True)
    path = os.path.join(directory, "dev.cascade.host.json")
    with open(path, "w") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    os.chmod(path, 0o644)
    registered.append(browser)

home = os.path.expanduser("~")
firefox_dirs = [os.path.join(home, ".mozilla", "native-messaging-hosts")]
for fork in (".librewolf", ".zen", ".floorp", ".waterfox"):
    base = os.path.join(home, fork)
    if os.path.exists(base):
        firefox_dirs.append(os.path.join(base, "native-messaging-hosts"))

for ff_dir in firefox_dirs:
    os.makedirs(ff_dir, exist_ok=True)
    path = os.path.join(ff_dir, "dev.cascade.host.json")
    with open(path, "w") as f:
        json.dump(firefox, f, indent=2)
        f.write("\n")
    os.chmod(path, 0o644)

print("  Registered for:", ", ".join(registered) + ", firefox")
PY

if [ "$autostart" -eq 1 ]; then
  say "Installing the autostart entry"
  mkdir -p "$(dirname "$autostart_file")"
  python3 - "$autostart_file" "$prefix/bin/cascade" <<'PY'
import sys
path, binary = sys.argv[1], sys.argv[2]
def desktop_quote(value):
    value = value.replace("%", "%%")
    value = value.replace("\\", "\\\\").replace('"', '\\"').replace("`", "\\`").replace("$", "\\$")
    value = value.replace("\\", "\\\\")
    return '"' + value + '"'
escaped = desktop_quote(binary)[1:-1]
text = f"""[Desktop Entry]
Type=Application
Version=1.0
Name=Cascade
Name[pt_BR]=Cascade
Comment=Start Cascade in the background for browser downloads
Comment[pt_BR]=Iniciar o Cascade em segundo plano para downloads do navegador
Exec="{escaped}" --background
Icon=cascade
Terminal=false
Hidden=false
X-GNOME-Autostart-enabled=true
"""
with open(path, "w") as f:
    f.write(text)
PY
  chmod 644 "$autostart_file"
  echo "  $autostart_file"
elif [ "$no_autostart" -eq 1 ]; then
  if [ -e "$autostart_file" ] || [ -L "$autostart_file" ]; then
    rm -f -- "$autostart_file"
    say "Removed autostart entry: $autostart_file"
  else
    say "No autostart entry to remove"
  fi
fi

say "Done"
cat <<EOF

Cascade is installed.

  Run it:            cascade
  Or from the menu:  Super + Space, then type Cascade

  Launcher actions:  New Download, Pause All, Resume All, Open Download Folder
  Manual page:       man cascade
  Shell completions: bash, zsh and fish (restart your shell to pick them up)

  Background at login (optional, off by default):
    ./install.sh --autostart      installs $autostart_file
    ./install.sh --no-autostart   removes it

  Uninstall:
    ./install.sh --uninstall          remove app files, keep settings and downloads
    ./install.sh --uninstall --purge  also remove history and settings

  Browser extension:
    Chrome / Brave (including Brave Origin) / Edge / Vivaldi / Opera / Helium:
      chrome://extensions -> Developer mode -> Load unpacked
      -> $extension_dir/chromium
    Firefox:
      about:debugging#/runtime/this-firefox -> Load Temporary Add-on
      -> $extension_dir/firefox/manifest.json

  If the browser was open while installing, reload the extension (or restart
  the browser once) so it picks up the native host manifest.
  Settings -> Browser -> Repair rewrites it at any time.
EOF
