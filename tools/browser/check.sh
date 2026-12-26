#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fat=submodules/pico_fatfs/fatfs
lang=PC_LUA
if test -f mruby.defines; then lang=PC_RUBY; fi
for rp2040 in 1 0; do
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror ${CFLAGS:-} \
        -I. -Idrivers -Ifatfs_conf -I"$fat" -Itools/browser -D"$lang"=1 \
        -DPC_STORAGE=1 -DPC_STORAGE_TEST -DPICO_RP2040="$rp2040" \
        -DPICO_RP2350="$((1-rp2040))" -DLFS_NO_ERROR -DLFS_NO_WARN -DLFS_NO_DEBUG \
        tools/browser/test.c browser.c drivers/copy.c drivers/internal.c drivers/volume.c \
        drivers/littlefs/lfs.c drivers/littlefs/lfs_util.c "$fat/ff.c" "$fat/ffunicode.c" \
        -Wl,--wrap=pc_unlink,--wrap=pc_rename -o "$work/test"
    "$work/test"
done
