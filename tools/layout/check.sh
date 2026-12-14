#!/bin/sh
# Takes a card as v0.8.0 left it, with made-up files standing for an owner's own, through `update`
# and a restart in picocalc-sim, and checks where every file ended up.
#
#   tools/layout/check.sh UF2 [PORT]
#
# The card comes from the v0.8.0 tag. The release it updates to is this tree's card files as
# make-sd-archive.sh packs them, served by a web server on this machine's PORT (default 9760) in
# place of the release host. UF2 has to be for a board with Wi-Fi: a v0.8.0 firmware is what a real
# card meets, and a later one has to give the same result. The exit status is 0 when every file is
# where it should be.
set -e
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
[ $# -ge 1 ] || { sed -n '2,11p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }
port=${2:-9760}
new=v99.0.0

work=$(mktemp -d)
server=
trap '[ -n "$server" ] && kill "$server" 2>/dev/null; rm -rf "$work"' EXIT

mkdir "$work/old" "$work/out"
(cd "$repo" && git archive v0.8.0 sd_files) | tar -x -C "$work/old"
card=$work/old/sd_files

put() {
    mkdir -p "$(dirname "$card/$1")"
    printf '%s\n' "$2" > "$card/$1"
}
put lua/picolua.conf 'return {
  time_zone = 3,
}'
put lua/asteroids.conf 'return {}'
put lua/shell/update_config.lua "return {
  platform = \"github\",
  host = \"http://10.0.2.2:$port\",
  owner = \"o\",
  repo = \"r\",
  download_base = \"http://10.0.2.2:$port/dl\",
}"
put lua/shell/.shell_history 'ls'
put lua/shell/commands/mycmd.lua 'return { name = "mycmd", help = "mycmd", run = function() print("ran") end }'
put lua/botwarz/bots/mybot.lua 'bot.name = "Mine"'
put lua/botwarz/debug.log 'log'
put lua/modules/mesh/mylog.txt 'log'
put irc_debug.log 'log'
put version.txt 'v0.8.0'
put backup/backup-v0.7.0.tar 'backup'
put cc/mine.txt 'mine'
put screen001.bmp 'picture'
put fonts/myfont.fnt 'font'
# a script of the owner's directly under /lua, which also lists the card for the checks below
put lua/myscript.lua 'local out = fs.open("/listing.txt", "w")
local function walk(dir)
  for _, e in ipairs(fs.list(dir == "" and "/" or dir) or {}) do
    local path = dir .. "/" .. e.name
    if e.isDir then walk(path) else out:write(path .. "\n") end
  end
end
walk("")
out:close()
print("listing written")'

# run.sh takes any Wi-Fi settings off the card it builds, so the made-up ones go on afterwards
mkdir -p "$work/over/lua"
printf 'made-up Wi-Fi settings for the layout check\n' > "$work/over/lua/wifi.conf"

archive=$work/www/dl/$new/sd_files-$new.tar.gz
mkdir -p "$work/www/repos/o/r/releases" "$work/www/dl/$new"
VERSION=$new "$repo/make-sd-archive.sh" "$archive" >/dev/null
printf '{"url": "x", "tag_name": "%s", "draft": false}\n' "$new" > "$work/www/repos/o/r/releases/latest"
python3 -m http.server --bind 127.0.0.1 "$port" -d "$work/www" >/dev/null 2>&1 &
server=$!
sleep 1

# Enter takes the card files, n declines the firmware, a overwrites every file; after the restart the
# two answers are for the Wi-Fi and shell questions
cat > "$work/keys.pcs" <<'EOF'
type update\n
wait 12000
key enter
wait 2000
type n\n
wait 22000
type a\n
wait 15000
key ctrl+alt+del
wait 9000
type n\n
wait 2500
type y\n
wait 6000
type run /lua/myscript.lua\n
wait 6000
EOF

WIFI=1 SD="$card" OVERLAY="$work/over" \
    PULL="/listing.txt /lua/conf/wifi.conf /lua/conf/picolua.conf /lua/conf/update.conf /lua/version.txt" \
    "$here/../sim/run.sh" "$1" "$work/keys.pcs" "$work/out" >/dev/null 2>&1 || true

if [ ! -f "$work/out/listing.txt" ]; then
    echo "FAIL: no listing came back (did the update finish and the shell start again?)"
    exit 1
fi

status=0
fail() {
    echo "FAIL $1"
    status=1
}
sort "$work/out/listing.txt" > "$work/have"
tar -tzf "$archive" | sed 's#^#/#' | sort > "$work/shipped"
sed 's#^#/#' "$repo/sd_files/lua/apps/update/old-files.txt" | sort > "$work/old-files"
cat > "$work/owner" <<'EOF'
/listing.txt
/lua/apps/botwarz/bots/mybot.lua
/lua/commands/mycmd.lua
/lua/conf/asteroids.conf
/lua/conf/gravity.conf
/lua/conf/picolua.conf
/lua/conf/update.conf
/lua/conf/wifi.conf
/lua/conf/wx.conf
/lua/fonts/myfont.fnt
/lua/myscript.lua
/lua/screenshots/screen001.bmp
/lua/var/backup/backup-v0.7.0.tar
/lua/var/backup/backup-v0.8.0.tar
/lua/var/cc/mine.txt
/lua/var/log/botwarz.log
/lua/var/log/irc_debug.log
/lua/var/log/mylog.txt
/lua/var/shell_history
EOF

missing=$(comm -13 "$work/have" "$work/shipped" | tr '\n' ' ')
[ -z "$missing" ] || fail "the release's files missing from the card: $missing"
left=$(comm -12 "$work/have" "$work/old-files" | tr '\n' ' ')
[ -z "$left" ] || fail "files of the old layout still on the card: $left"
astray=$(sort "$work/owner" | comm -13 "$work/have" - | tr '\n' ' ')
[ -z "$astray" ] || fail "the owner's files not at: $astray"
# what run.sh itself puts on every card is expected too
(cd "$here/../sim/card" && find . -type f | sed 's#^\.##') | cat - "$work/shipped" "$work/owner" | sort > "$work/expected"
extra=$(comm -23 "$work/have" "$work/expected" | tr '\n' ' ')
[ -z "$extra" ] || fail "files where none should be: $extra"

cmp -s "$work/out/wifi.conf" "$work/over/lua/wifi.conf" || fail "the Wi-Fi settings did not arrive unchanged"
grep -q 'time_zone = 3' "$work/out/picolua.conf" || fail "picolua.conf is not the owner's"
grep -q "10.0.2.2:$port" "$work/out/update.conf" || fail "update.conf is not the owner's"
[ "$(cat "$work/out/version.txt")" = "$new" ] || fail "/lua/version.txt does not hold $new"

[ $status = 0 ] && echo "pass: $(wc -l < "$work/have") files on the card, each where it should be"
exit $status
