#!/usr/bin/env bash
# Ballistic USB against tools/bal_player2.py: builds the apps, then compiles the
# USB variant for the host and lets the two play whole matches (no radio, no
# serial port, no pyserial needed), in the firmware's Docker image.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FW="${FW:-$ROOT/../fw}"
"$ROOT/tools/build_uvk5.sh" >/dev/null
export MSYS_NO_PATHCONV=1
docker run --rm -v "$FW/App/apps:/apps" -v "$ROOT:/b:ro" -e PYTHONDONTWRITEBYTECODE=1 \
  -w /apps/ballistic_usb uvk1-uvk5v3 bash -c \
  'gcc -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
     -I/b/tests/sim -I/apps -I. /b/tests/sim/usb_radio.c -o /tmp/usb_radio &&
   python3 /b/tests/usb_test.py /tmp/usb_radio /b/tools'
