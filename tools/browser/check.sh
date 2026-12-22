#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fat=submodules/pico_fatfs/fatfs
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -I. -Ifatfs_conf -I"$fat" \
    tools/browser/test.c browser.c drivers/copy.c "$fat/ff.c" "$fat/ffunicode.c" \
    -o "$work/test"
"$work/test"
