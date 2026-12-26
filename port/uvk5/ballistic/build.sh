#!/usr/bin/env bash
set -euo pipefail

# Built in a directory named ballistic_usb (tools/build_uvk5.sh makes it): the
# variant that plays against a PC through the USB serial port.
DIR="$(basename "$PWD")"
APP="ballistic"
APP_NAME="Ballistic"
DEFS=""
REQUIRE=""
if [ "$DIR" = ballistic_usb ]; then
  APP_NAME="Ballistic USB"
  DEFS="-DBAL_USB"
  REQUIRE="--require serial"
  export BAL_USB=1
fi
APP_VER="0.4.1"
APP_TAG="BAL${APP_VER%.*}"     # in INVITE/JOIN: name + version, 6 ASCII bytes
APP_API_MIN=5                  # firmware v8.0.0: paged apps, record log
APP_VMA=${APP_VMA:-0x20000280}
LEAF_WIN_SIZE=0x480            # the root gets the rest: 4096 - window
LEAVES="menu game setup hist turn link aim"  # LEAF_* order of ballistic.h, and of app.ld
LEAF_NAMES="menu game setup hist turn link aim"
OUT="${APP_NAME// /}"

CC=/opt/toolchain/bin/arm-none-eabi-gcc
OBJCOPY=/opt/toolchain/bin/arm-none-eabi-objcopy
command -v arm-none-eabi-gcc >/dev/null 2>&1 && { CC=arm-none-eabi-gcc; OBJCOPY=arm-none-eabi-objcopy; }

command -v "$CC" >/dev/null 2>&1 || { echo "❌ ARM compiler not found: $CC"; exit 1; }
command -v "$OBJCOPY" >/dev/null 2>&1 || { echo "❌ ARM objcopy not found: $OBJCOPY"; exit 1; }

CFLAGS="-mcpu=cortex-m0plus -mthumb -Os -std=gnu11 -ffreestanding -fno-builtin -fno-common \
  -fomit-frame-pointer -fno-tree-loop-distribute-patterns \
  -fno-reorder-blocks -fno-jump-tables -fno-move-loop-invariants -fno-tree-dominator-opts -fno-tree-vrp -fno-tree-fre -ffunction-sections -fdata-sections -Wall -Wextra"
LDFLAGS="-nostdlib -nostartfiles -T app.ld -Wl,--defsym,APP_VMA=${APP_VMA} \
  -Wl,--defsym,LEAF_WIN_SIZE=${LEAF_WIN_SIZE} \
  -Wl,--gc-sections -Wl,-Map=${DIR}.map -Wl,--build-id=none -Wl,--no-warn-rwx-segments"

rm -f ./*.app ./*.elf ./*.bin ./*.o

step() { printf '\r  🔨 %-13s [%d/5] %-8s' "$APP_NAME" "$1" "$2"; }
trap 'printf "\r  ❌ %-13s build failed            \n" "$APP_NAME"' ERR

step 1 assets  ; python3 ./gen_assets.py "${APP}_assets.bin" "${APP}_assets.h"
step 2 compile
OBJS="${APP}_app.o"
for SRC in "${APP}_app" $(printf 'leaf_%s ' $LEAVES); do
  "$CC" $CFLAGS $DEFS "-DAPP_TAG=\"${APP_TAG}\"" -c "$SRC.c" -o "$SRC.o"
done
for L in $LEAVES; do OBJS="$OBJS leaf_$L.o"; done
step 3 link    ; "$CC" $CFLAGS $LDFLAGS $OBJS -lgcc -o "${APP}.elf"
step 4 objcopy ; "$OBJCOPY" -O binary -j .app "${APP}.elf" "${APP}.bin"
N=0; PACK=""
for L in $LEAVES; do
  "$OBJCOPY" -O binary -j ".leaf$N" "${APP}.elf" "leaf$N.bin"
  PACK="$PACK --leaf leaf$N.bin"; N=$((N + 1))
done
step 5 pack    ; python3 ../pack_app.py "${APP}.bin" "${OUT}.app" \
                   --name "$APP_NAME" --ver "$APP_VER" --api-min "$APP_API_MIN" \
                   --vma "${APP_VMA}" --win-size "$LEAF_WIN_SIZE" --log-sectors 1 \
                   $REQUIRE --assets "${APP}_assets.bin" $PACK >/dev/null
trap - ERR
. ../app_report.sh
app_report "$APP_NAME" "${OUT}.app" "${APP}.bin"
