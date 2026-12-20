#!/usr/bin/env bash
# Copy the UV-K5 app, its shared asset helpers and the portable core into the
# firmware tree, then build it with the firmware's Docker toolchain.
# Output: fw/build/Apps/Ballistic.app (copied to dist/)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FW="${FW:-$ROOT/../fw}"
DEST="$FW/App/apps/ballistic"
rm -rf "$DEST" && mkdir -p "$DEST"
find "$ROOT/port/uvk5/ballistic" "$ROOT/port/uvk5/common" "$ROOT/core" -maxdepth 1 -type f -exec cp {} "$DEST/" \;
chmod +x "$DEST/build.sh" "$DEST/gen_assets.py"
(cd "$FW" && ./compile-app.sh ballistic)
mkdir -p "$ROOT/dist" && cp "$FW/build/Apps/Ballistic.app" "$ROOT/dist/"
