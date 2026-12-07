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

if command -v npm >/dev/null 2>&1; then
  say "Building the browser extension"
  if [ ! -d "$root/extension/node_modules" ]; then
    (cd "$root/extension" && npm install --silent)
  fi
  (cd "$root/extension" && npm run build >/dev/null)
elif [ ! -d "$root/extension/build/chromium" ]; then
  echo "The extension build is missing and npm is not installed; skipping it." >&2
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

say "Done"
cat <<EOF

Cascade is installed.

  Run it:            cascade
  Or from the menu:  Super + Space, then type Cascade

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
