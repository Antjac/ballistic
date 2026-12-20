#!/usr/bin/env bash
# Two-radio simulator: builds the app (tools/build_uvk5.sh, which also checks
# the 4 KiB budget and generates the assets), then compiles the same
# ballistic_app.c twice for the host with tests/sim/ and runs every scenario
# in the firmware's Docker image (it has gcc).  Extra arguments go to the
# simulator (-v: one match, every frame shown).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FW="${FW:-$ROOT/../fw}"
"$ROOT/tools/build_uvk5.sh" >/dev/null
export MSYS_NO_PATHCONV=1
docker run --rm -v "$FW/App/apps:/apps" -v "$ROOT/tests/sim:/sim" \
  -w /apps/ballistic uvk1-uvk5v3 bash -c \
  'gcc -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
     -I/sim -I/apps -I. /sim/sim.c /sim/app_a.c /sim/app_b.c \
     -Wl,--allow-multiple-definition -o /tmp/sim && /tmp/sim '"$*"
