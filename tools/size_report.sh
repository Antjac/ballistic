#!/usr/bin/env bash
# Per-function size of the overlay app (no inlining, to see each function),
# plus the real linked size with a list of extra CFLAGS to try.
#   tools/size_report.sh [extra cflags...]
set -euo pipefail
export MSYS_NO_PATHCONV=1
FW="${FW:-$(cd "$(dirname "$0")/../.." && pwd)/fw}"
docker run --rm -v "$FW:/src" -w /src/App/apps/ballistic uvk1-uvk5v3 bash -c '
export PATH=/opt/toolchain/bin:$PATH
BASE="-mcpu=cortex-m0plus -mthumb -Os -std=gnu11 -ffreestanding -fno-builtin -fno-common -fomit-frame-pointer -fno-tree-loop-distribute-patterns -ffunction-sections -fdata-sections -fno-reorder-blocks -fno-jump-tables -fno-move-loop-invariants -fno-tree-dominator-opts -fno-tree-vrp -fno-tree-fre -DAPP_TAG=\"BAL0.0\""
arm-none-eabi-gcc $BASE -fno-inline -c ballistic_app.c -o /tmp/n.o
arm-none-eabi-nm --size-sort -S /tmp/n.o | while read a sz t n; do echo "$((16#$sz)) $n"; done | sort -n | tail -${TOP:-25}
arm-none-eabi-gcc $BASE '"$*"' -nostdlib -nostartfiles -T app.ld -Wl,--defsym,APP_VMA=0x20000280 -Wl,--gc-sections -Wl,--no-warn-rwx-segments ballistic_app.c -lgcc -o /tmp/a.elf
E=$(arm-none-eabi-nm /tmp/a.elf | grep -E " __app_end$" | cut -d" " -f1); echo "linked size (code+data+bss): $((16#$E - 0x20000280)) B"
'
