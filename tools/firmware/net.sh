#!/bin/sh
# Starts Wi-Fi with card/lua/fwwifi.lua, first with memory short and then with it free, and then
# runs card/lua/fwnet.lua on a Wi-Fi firmware in picocalc-sim against netserver.py: pings, plain
# downloads with a slow reader, TLS downloads in full-size records, and connections made to the device.
# Then it runs card/lua/fwbreak.lua and presses Break in each of its waits.
#
#   tools/firmware/net.sh UF2 [TEXT]
#
# With TEXT only the cases whose names contain it run. BASE_PORT (default 9470) is the first of the
# seven local ports taken: six listeners, and one (BASE_PORT + 5) forwarded to port 7000 on the device. Certificates are made for the run with openssl and deleted
# after it. The exit status is 0 when every case passed.
set -e
here=$(cd "$(dirname "$0")" && pwd)
[ $# -ge 1 ] || { sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }
base=${BASE_PORT:-9470}

work=$(mktemp -d)
server=
trap '[ -n "$server" ] && kill "$server" 2>/dev/null; rm -rf "$work"' EXIT

# the short handshake is under one TCP segment, the long one over
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=s \
    -keyout "$work/small.key" -out "$work/small.pem" 2>/dev/null
openssl req -x509 -newkey rsa:4096 -nodes -days 2 -subj "/CN=picocalc firmware check/O=a longer name to fill the certificate" \
    -keyout "$work/big.key" -out "$work/big.pem" 2>/dev/null

"$here/netserver.py" "$base" "$work/small.pem" "$work/small.key" "$work/big.pem" "$work/big.key" > "$work/server.log" 2>&1 &
server=$!
sleep 1
kill -0 "$server" 2>/dev/null || { cat "$work/server.log"; echo "FAIL: the listeners did not start"; exit 1; }

cp -r "$here/card" "$work/card"
printf '%s\n' "$base" > "$work/card/fwnet.port"
[ -n "$2" ] && printf '%s\n' "$2" > "$work/card/fwnet.only"
{
    printf 'type run /lua/fwwifi.lua\\n\nwait 20000\n'
    printf 'type run /lua/fwnet.lua\\n\nwait %s\nscreenshot fwnet.png\n' "${WAIT_MS:-200000}"
    printf 'type run /lua/fwbreak.lua\\n\nwait 4000\nkey brk\nwait 3000\nkey brk\nwait 3000\nkey brk\nwait 3000\n'
} > "$work/keys.pcs"

WIFI=nojoin FORWARD="127.0.0.1:$((base + 5)):7000" OVERLAY="$work/card" PULL="/fwwifi.txt /fwnet.txt /fwbreak.txt" \
    "$here/../sim/run.sh" "$1" "$work/keys.pcs" "$work" || true

[ -n "$VERBOSE" ] && sed 's/^/server: /' "$work/server.log"
if [ ! -f "$work/fwnet.txt" ]; then
    echo "FAIL: the script wrote no results (did the shell start and Wi-Fi join?)"
    exit 1
fi
touch "$work/fwbreak.txt" "$work/fwwifi.txt"
grep -v '^start \|^wifi done' "$work/fwwifi.txt" || true
grep -v '^start ' "$work/fwnet.txt" || true
grep -v '^start \|^breaks done' "$work/fwbreak.txt" || true
status=0
grep -q '^FAIL ' "$work/fwwifi.txt" "$work/fwnet.txt" "$work/fwbreak.txt" && status=1
if ! grep -q '^done' "$work/fwnet.txt"; then
    echo "FAIL $(grep '^start ' "$work/fwnet.txt" | tail -1 | cut -c7-): the device stopped in this case"
    status=1
elif ! grep -q '^breaks done' "$work/fwbreak.txt"; then
    echo "FAIL $(grep '^start ' "$work/fwbreak.txt" | tail -1 | cut -c7-): Break did not end this wait"
    status=1
fi
exit $status
