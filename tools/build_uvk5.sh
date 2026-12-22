#!/usr/bin/env bash
# Copy the UV-K5 app, its shared asset helpers and the portable core into the
# firmware tree, then build it with the firmware's Docker toolchain.
# Two apps from the same source: Ballistic (over the air) and Ballistic USB
# (against tools/bal_player2.py on a PC).
# Output: fw/build/Apps/Ballistic.app and BallisticUSB.app (copied to dist/)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FW="${FW:-$ROOT/../fw}"
for APP in ballistic ballistic_usb; do
  DEST="$FW/App/apps/$APP"
  rm -rf "$DEST" && mkdir -p "$DEST"
  find "$ROOT/port/uvk5/ballistic" "$ROOT/port/uvk5/common" "$ROOT/core" -maxdepth 1 -type f -exec cp {} "$DEST/" \;
  chmod +x "$DEST/build.sh" "$DEST/gen_assets.py"
done
(cd "$FW" && ./compile-app.sh ballistic ballistic_usb)
mkdir -p "$ROOT/dist" && cp "$FW/build/Apps/Ballistic.app" "$FW/build/Apps/BallisticUSB.app" "$ROOT/dist/"
