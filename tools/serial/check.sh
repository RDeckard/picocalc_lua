#!/bin/sh
# Works the shell over the serial console in picocalc-sim and checks what a terminal program on
# the USB-C port would show.
#
#   tools/serial/check.sh UF2 [PORT]
#
# PORT (default 9790) is a TCP port on this machine that the simulator puts the far end of UART0
# on. Three runs:
#   session   the default settings: commands typed over the port, with Tab, the arrow keys and
#             Backspace; Ctrl-C while a program runs and at the prompt; 170 lines pasted while a
#             program that reads no keys runs, which is enough for the firmware to ask the far end
#             to pause; the editor and the pager; and card/lua/serialpattern.lua, whose screen is
#             compared cell by cell on a terminal larger than the PicoCalc's screen and on one the
#             same size
#   baud      serial_baud = 921600 in /lua/conf/picolua.conf
#   off       serial_console = false in /lua/conf/picolua.conf
#
# KEEP=DIR in the environment keeps each run's script, capture (uart.bin) and simulator log in DIR;
# "tools/serial/console.py screen DIR/session/uart.bin" then shows a run as a terminal would.
set -e
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
if [ $# -lt 1 ]; then
    sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'
    exit 1
fi
uf2=$(realpath "$1")
port=${2:-9790}
work=$(mktemp -d)
trap '[ -z "$KEEP" ] || { mkdir -p "$KEEP" && cp -r "$work"/. "$KEEP"; }; rm -rf "$work"' EXIT

# run NAME [FILE]: plays $work/NAME.pcs with $work/NAME.card over the card, leaving what the console
# sent in $work/NAME/uart.bin and the card's FILE beside it
run() {
    mkdir -p "$work/$1" "$work/$1.card/lua"
    cp -r "$here/card"/. "$work/$1.card/"
    python3 "$here/console.py" capture "$port" "$work/$1/uart.bin" &
    capture=$!
    SIMARGS="--uart0-tcp 127.0.0.1:$port" OVERLAY="$work/$1.card" SIMLOG="$work/$1/sim.log" PULL="$2" \
        "$repo/tools/sim/run.sh" "$uf2" "$work/$1.pcs" "$work/$1" || { echo "fail: the simulator stopped in the $1 run"; exit 1; }
    wait $capture
}

conf() {
    mkdir -p "$work/$1.card/lua/conf"
    printf 'return {\n  time_zone = 0,\n  %s,\n}\n' "$2" > "$work/$1.card/lua/conf/picolua.conf"
}

state='eval local on, baud = sys.serial() print("serial " .. tostring(on) .. " " .. baud)'

{
    printf 'uart0 send %s\\r\nwait 1500\n' "$state"
    cat <<'EOF'
uart0 send ls /lua/mod\t\r
wait 3000
uart0 send \e[A\r
wait 3000
uart0 send eval print(6*7)\e[D\e[D\b+\r
wait 2000
uart0 send eval while true do end\r
wait 2000
EOF
    printf 'uart0 send \003\nwait 1500\n'
    cat <<'EOF'
uart0 send eval print("after " .. "break")\r
wait 1500
uart0 send half a line
wait 800
EOF
    printf 'uart0 send \003\nwait 800\n'
    cat <<'EOF'
uart0 send eval print("shell " .. "alive")\r
wait 1500
EOF
    printf '%s\n' 'uart0 send eval local t = os.clock() while os.clock() - t < 3 do end\r'
    i=0
    # printf, as echo in some shells would make the \r a carriage return in this file and not the script's own escape
    while [ $i -lt 170 ]; do printf '%s\n' 'uart0 send eval n=(n or 0)+1\r'; i=$((i + 1)); done
    cat <<'EOF'
uart0 send eval print("pasted " .. n)\r
wait 50000
uart0 send edit /serial.txt\r
wait 2000
uart0 send y\r
wait 2500
uart0 send typed in the editor\r
wait 3000
uart0 send \eOP
wait 2500
uart0 send \eOQ
wait 2500
uart0 send cat /serial.txt\r
wait 2000
uart0 send page /lua/docs/shell-help.txt\r
wait 3000
uart0 send \e[B\e[B\e[B
wait 2500
uart0 send q
wait 1500
uart0 send run /lua/serialpattern.lua\r
wait 4000
EOF
} > "$work/session.pcs"
run session

conf baud 'serial_baud = 921600'
printf 'uart0 send %s\\r\nwait 2000\n' "$state" > "$work/baud.pcs"
run baud

conf off 'serial_console = false'
cat > "$work/off.pcs" <<'EOF'
uart0 send eval print("typed " .. "over serial")\r
wait 2000
type eval local f = fs.open("/serial-off.txt", "w") f:write(tostring(sys.serial())) f:close()\n
wait 2000
EOF
run off /serial-off.txt

python3 -B - "$here" "$work" "$repo/sd_files/lua/docs/shell-help.txt" <<'EOF'
import sys
here, work, help_file = sys.argv[1:4]
sys.path.insert(0, here)
from console import Terminal

def terminal(name, cols=80, rows=45):
    term = Terminal(cols, rows)
    with open("%s/%s/uart.bin" % (work, name), "rb") as f:
        term.feed(f.read())
    return term

def fail(message, lines=None):
    if lines is not None:
        print("\n".join(lines[-60:]))
    sys.exit("fail: " + message)

def after(lines, line, what):
    """The index after the first row that is exactly line."""
    if line not in lines:
        fail("%s: no row is %r" % (what, line), lines)
    return lines.index(line) + 1

term = terminal("session")
lines = term.lines()
prompt = "[/:> "
after(lines, "serial true 115200", "the default settings")
if lines.count(prompt + "ls /lua/modules/") != 2:
    fail("Tab and then the Up arrow should each give the command 'ls /lua/modules/'", lines)
i = after(lines, prompt + "eval print(6+7)", "the arrow keys and Backspace within a line")
if lines[i] != "13":
    fail("the edited line should have printed 13", lines)
i = after(lines, prompt + "eval while true do end", "the endless loop")
if "interrupted" not in " ".join(lines[i:i + 3]):
    fail("Ctrl-C did not stop a running program", lines)
after(lines, prompt + 'eval print("after " .. "break")', "the prompt after Ctrl-C, with nothing typed into it")
after(lines, "after break", "the command after Ctrl-C")
i = after(lines, prompt + "half a line", "the line given up with Ctrl-C")
if lines[i] != prompt + 'eval print("shell " .. "alive")':
    fail("Ctrl-C at the prompt should leave a fresh prompt", lines)
after(lines, "shell alive", "the shell after Ctrl-C at its prompt")
if any(l.startswith("lua>") for l in lines):
    fail("the shell ended", lines)
after(lines, "pasted 170", "170 lines pasted at once")
with open("%s/session/uart.bin" % work, "rb") as f:
    sent = f.read()
# XON is also the first byte sent, so a pause that ended gives two
if sent.count(b"\x13") != 1 or sent.count(b"\x11") != 2:
    fail("the paste should have had the firmware send one XOFF and then an XON")
i = after(lines, prompt + "cat /serial.txt", "the file written in the editor")
if lines[i] != "typed in the editor":
    fail("the editor did not save what was typed over the console", lines)

# the pager's last row says which lines of the file are on the screen, 39 rows above it
with open(help_file) as f:
    help_lines = f.read().split("\n")
status = [i for i, l in enumerate(lines) if "[q]Quit" in l]
if not status or not lines[status[0]].strip().startswith("4-"):
    fail("the pager should have scrolled down three lines", lines)
shown = [l.strip() for l in lines[status[0] - 39:status[0] - 34]]
if shown != [l.strip() for l in help_lines[3:8]]:
    fail("the pager's first rows should be the file from its fourth line on, and are %r" % shown, lines)

# serialpattern.lua
rows = ["row %02d" % y for y in range(1, 41)]
def put(row, col, text):
    line = rows[row - 1].ljust(53)
    rows[row - 1] = (line[:col - 1] + text + line[col - 1 + len(text):]).rstrip()
put(5, 20, "five")
put(40, 48, "corner")
rows[6] = ""
rows[8] = "row"
rows[19] = "w" * 53
put(21, 1, "w" * 7)
put(30, 30, "yellow on blue")
# its last steps scroll the PicoCalc's screen two rows and write TOP on the first row
same_size = rows[2:] + ["", ""]
same_size[0] = "TOP" + same_size[0][3:]
larger = rows[:2] + same_size + [""] * 3
for name, cols, height, want in (("larger than", 80, 45, larger), ("the same size as", 53, 40, same_size)):
    got = [term.text(r) for r in terminal("session", cols, height).screen]
    if got != want:
        for a, b in zip(got, want):
            print("%-55s %s %s" % (a, "  " if a == b else "!=", b))
        fail("serialpattern.lua looks different on a terminal %s the PicoCalc's screen" % name)

lines = terminal("baud").lines()
after(lines, "serial true 921600", "serial_baud = 921600")
if sum("PicoCalc Lua" in l and "Shell" not in l for l in lines) < 2:
    fail("the screen should be sent again once the speed has changed", lines)

lines = terminal("off").lines()
if any("Loaded modules" in l or "typed over serial" in l for l in lines):
    fail("serial_console = false left the console on", lines)
with open("%s/off/serial-off.txt" % work) as f:
    if f.read() != "false":
        fail("sys.serial() should say the console is off")
print("pass: the shell, Ctrl-C, a paste, the editor, the pager and both settings, over the serial console")
EOF
