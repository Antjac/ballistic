#!/usr/bin/env bash
# Build tests/vectors.c for the host (in the firmware's Docker image, which has
# gcc) and check its output against the Python reference, line for line.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export MSYS_NO_PATHCONV=1
OUT="$ROOT/tests/out"
mkdir -p "$OUT"
docker run --rm -v "$ROOT:/b" -w /b/tests uvk1-uvk5v3 bash -c \
  'gcc -std=c99 -O2 -Wall -Wextra -Werror -I../core vectors.c ../core/bal_core.c ../core/bal_proto.c -o /tmp/v && /tmp/v' \
  > "$OUT/c.txt"
(cd "$ROOT/tests" && python bal_ref.py) > "$OUT/py.txt"
if diff -q --strip-trailing-cr "$OUT/c.txt" "$OUT/py.txt" >/dev/null; then
  echo "OK: C core and Python reference agree ($(wc -l < "$OUT/c.txt") lines)"
else
  diff --strip-trailing-cr "$OUT/c.txt" "$OUT/py.txt" | head -20
  echo "FAIL: C core and Python reference differ"; exit 1
fi
(cd "$ROOT/tests" && python fsk_wav.py) | tail -1
