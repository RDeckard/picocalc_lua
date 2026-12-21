#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
drivers="$here/../../drivers"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=c11 -Wall -Wextra -Werror -I"$drivers" "$drivers/standby.c" "$here/check.c" -o "$work/check"
"$work/check"
