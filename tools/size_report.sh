#!/usr/bin/env bash
# Size of each function of the app, per part (root, then each leaf), without
# inlining, optionally with extra CFLAGS to try.  The build itself prints the
# real size of each part.  Run tools/build_uvk5.sh first.
#   tools/size_report.sh [extra cflags...]
set -euo pipefail
export MSYS_NO_PATHCONV=1
FW="${FW:-$(cd "$(dirname "$0")/../.." && pwd)/fw}"
docker run --rm -v "$FW:/src" -w /src/App/apps/ballistic uvk1-uvk5v3 bash -c '
export PATH=/opt/toolchain/bin:$PATH
eval "$(sed -n "/^CFLAGS=/,/\"\$/p" build.sh)"
for f in ballistic_app leaf_*.c; do
  f=${f%.c}
  arm-none-eabi-gcc $CFLAGS -fno-inline "$@" "-DAPP_TAG=\"BAL0.0\"" -c "$f.c" -o /tmp/n.o
  echo "== $f"
  arm-none-eabi-nm --size-sort -r -S /tmp/n.o | while read -r a sz t n; do echo "$((16#$sz)) $n"; done
done' size_report "$@"
