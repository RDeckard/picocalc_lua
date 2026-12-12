#!/bin/sh
# Runs card/lua/fwcheck.lua on a firmware in picocalc-sim and reports its cases.
#
#   tools/firmware/check.sh UF2 [TEXT]
#
# With TEXT only the cases whose names contain it run, which is how to see past a case that freezes
# an older firmware. PLAIN=1 is for a board without Wi-Fi. The exit status is 0 when every case passed.
set -e
here=$(cd "$(dirname "$0")" && pwd)
[ $# -ge 1 ] || { sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp -r "$here/card" "$work/card"
[ -n "$2" ] && printf '%s\n' "$2" > "$work/card/fwcheck.only"

{
    printf 'type run /lua/fwcheck.lua\\n\n'
    case "$2" in
        ''|*break*)
            # one Break for each of the first two cases, while their loops run
            printf 'wait 2500\nkey brk\nwait 2500\nkey brk\n' ;;
    esac
    echo 'wait 30000'
    echo 'screenshot fwcheck.png'
} > "$work/keys.pcs"

OVERLAY="$work/card" PULL=/fwcheck.txt "$here/../sim/run.sh" "$1" "$work/keys.pcs" "$work" || true

if [ ! -f "$work/fwcheck.txt" ]; then
    echo "FAIL: the script wrote no results (did the shell start?)"
    exit 1
fi
grep -v '^start ' "$work/fwcheck.txt" || true
status=0
grep -q '^FAIL ' "$work/fwcheck.txt" && status=1
if ! grep -q '^done' "$work/fwcheck.txt"; then
    echo "FAIL $(grep '^start ' "$work/fwcheck.txt" | tail -1 | cut -c7-): the device stopped in this case"
    status=1
fi
exit $status
