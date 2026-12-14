#!/bin/sh
# Prints memory and speed figures for a firmware in picocalc-sim, for comparing builds: what the
# shell holds at its prompt (card/lua/fwprompt.lua), then what data and code cost, how fast the
# interpreter runs and how the collector keeps up (card/lua/fwmeasure.lua, run in place of main.lua).
#
#   tools/firmware/measure.sh UF2 [prompt|lua]
#
# With "prompt" or "lua" only that half runs. PLAIN=1 is for a board without Wi-Fi. Times are
# emulated seconds, which compare between builds but are not the device's.
set -e
here=$(cd "$(dirname "$0")" && pwd)
[ $# -ge 1 ] || { sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if [ "$2" != lua ]; then
    printf 'type run /lua/fwprompt.lua\\n\nwait 4000\n' > "$work/prompt.pcs"
    OVERLAY="$here/card" PULL=/fwprompt.txt "$here/../sim/run.sh" "$1" "$work/prompt.pcs" "$work" || true
    cat "$work/fwprompt.txt" 2>/dev/null || echo "no figures from the shell prompt (did the shell start?)"
fi

if [ "$2" != prompt ]; then
    cp -r "$here/card" "$work/card"
    echo 'local ok, err = xpcall(dofile, debug.traceback, "lua/fwmeasure.lua") if not ok then print(err) end' > "$work/card/lua/main.lua"
    printf 'wait %s\n' "${WAIT_MS:-150000}" > "$work/lua.pcs"
    OVERLAY="$work/card" PULL=/fwmeasure.txt "$here/../sim/run.sh" "$1" "$work/lua.pcs" "$work" || true
    cat "$work/fwmeasure.txt" 2>/dev/null || echo "no figures from fwmeasure.lua"
fi
