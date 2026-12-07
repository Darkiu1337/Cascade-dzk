#!/bin/bash
# Installs Cascade for the current user: binary, icon, desktop entry, the
# browser's native messaging host, and the unpacked extension.
set -euo pipefail

root="$(cd "$(dirname "$0")" && pwd)"
prefix="${PREFIX:-$HOME/.local}"
data_home="${XDG_DATA_HOME:-$HOME/.local/share}"
config_home="${XDG_CONFIG_HOME:-$HOME/.config}"
extension_dir="$data_home/cascade/extension"

say() { printf '\033[1;38;5;208m::\033[0m %s\n' "$*"; }

say "Building Cascade"
cmake -S "$root" -B "$root/build" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$root/build" -j"$(nproc)"

say "Installing to $prefix"
cmake --install "$root/build" --prefix "$prefix" >/dev/null

if [ ! -d "$root/extension/build/chromium" ]; then
  if command -v npm >/dev/null 2>&1; then
    say "Building the browser extension"
    (cd "$root/extension" && npm install --silent && npm run build >/dev/null)
  else
    echo "The extension build is missing and npm is not installed; skipping it." >&2
  fi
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

browsers = [
    "google-chrome", "chromium", "BraveSoftware/Brave-Browser",
    "microsoft-edge", "vivaldi", "opera", "helium",
]
for browser in browsers:
    directory = os.path.join(config_home, browser, "NativeMessagingHosts")
    os.makedirs(directory, exist_ok=True)
    path = os.path.join(directory, "dev.cascade.host.json")
    with open(path, "w") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    os.chmod(path, 0o600)

firefox_dir = os.path.join(os.path.expanduser("~"), ".mozilla", "native-messaging-hosts")
os.makedirs(firefox_dir, exist_ok=True)
path = os.path.join(firefox_dir, "dev.cascade.host.json")
with open(path, "w") as f:
    json.dump(firefox, f, indent=2)
    f.write("\n")
os.chmod(path, 0o600)
PY

say "Done"
cat <<EOF

Cascade is installed.

  Run it:            cascade
  Or from the menu:  Super + Space, then type Cascade

  Browser extension:
    Chrome / Brave / Edge / Vivaldi / Opera:
      chrome://extensions -> Developer mode -> Load unpacked
      -> $extension_dir/chromium
    Firefox:
      about:debugging#/runtime/this-firefox -> Load Temporary Add-on
      -> $extension_dir/firefox/manifest.json

  If the browser was open while installing, restart it once so it picks up
  the native host manifest. Settings -> Browser -> Repair rewrites it.

  A background instance (started by the browser) stays windowless and uses
  about 50 MB; the window is built only when you open it.
EOF
