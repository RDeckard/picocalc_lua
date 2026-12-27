# tools

Run these tools from the repository root on the build machine. The simulator tests put scripts on a virtual card.

## Preparing a firmware image

[Build and package PicoLua](../README.md#build) with `tools/package_sd.py` for the SD menu. Keep the raw SDK output for the simulator.

## File Manager and keyboard

- `tools/browser/check.sh` exercises the File Manager with simulated internal storage and FAT volumes for both modules.
- `tools/buttons/check.sh` checks key presses, holds and releases.
- `python3 tools/browser/idle.py build-pico/picolua.elf` checks arrow keys and Esc after idle time and I2C timeouts in prompt help. It uses pyelftools and Unicorn. Repeat with `build-pico2_w/picolua.elf`.

## botwarz

Plays BotWarz (`sd_files/lua/apps/botwarz`) under host Lua 5.4 with the device's APIs stubbed.

| Command | What it does |
|---|---|
| `lua5.4 tools/botwarz/tests.lua` | Checks the game's rules one at a time (hits, scans, turning, collisions, limits, script errors) with bots written for each case. Prints each failure and a count. |
| `lua5.4 tools/botwarz/harness.lua` | Plays every bot in `bots/` against every other and checks after each tick that nothing left the arena, overlapped or drew outside it. `PSRAM=0` takes the path without a framebuffer; other settings are listed at the top of the file. |
| `lua5.4 tools/botwarz/limits.lua` | Shows which bots go over an instruction limit of several sizes, and how low each bot's energy falls. |

Run the first two after any change to the game or to a stock bot.

## zmachine

`lua5.4 tools/zmachine/harness.lua sd_files STORY SCRIPT [WORKDIR]` runs the Z-machine interpreter (`sd_files/lua/apps/zmachine`) under host Lua on a story file, typing the lines in SCRIPT, and prints the final screen. Its terminal reports any write that would wrap or scroll. Story files are not kept in this repository.

## gzip

`tools/gzip/check.sh [more.gz ...]` builds uzlib on the host with the gzip window in 4 KB blocks, as the firmware has it, and in one piece, and compares what each decompresses with `gzip -dc`. Run it after touching `submodules/uzlib` or `picolua-api/gzip.c`.

## kilo

`tools/kilo/check.sh` builds the firmware's editor (`submodules/kilo`) for the host with the address and undefined-behaviour sanitizers and runs it from key scripts: the cases in `tools/kilo/cases` must leave the saved file and the screen they expect, then the heap is limited, every allocation is failed in turn, the card is filled, and random keys are typed in heaps of random sizes (`RANDOM_RUNS` and `SEED` set how many and which). Nothing may crash, leak or lose text. Run it after any change to the editor.

`UPDATE=1 tools/kilo/check.sh` rewrites what the cases expect, so read the diff before keeping it. The key script format and the harness's settings are at the top of `harness.c`. Pointers are 8 bytes on the host, so the row table costs twice what it does on the device and the heap figures it prints are high by that much.

## standby

`tools/standby/check.sh` builds the controller protocol on the host. A simulated keyboard checks the stock polling path, optional GP9 wake, a busy or stuck pin, missing replies, both lights and a single power-off request.

## mesh

For the MeshCore client (`sd_files/lua/apps/mesh`).

- `lua5.4 tools/mesh/tests.lua` checks the client's pieces on the host, with the socket and terminal stubbed: contacts loaded, looked up by key, updated and added by adverts, and left out when the list is full or memory is low; timestamps; the message buffer; and what `-v` and a log file add.
- `lua5.4 tools/mesh/session.lua [-raw] [-root SD_FILES] [client arguments]` runs the whole client on the host against a scripted node and keyboard (contacts, messages both ways, every command, every packet kind) and prints the frames it sent, its log file and its screens. With `-raw` it prints every terminal call instead, and two trees can be compared: run it with `-root` on a copy of the old `sd_files` and on this one, in each of the four modes (no arguments, `-v`, `host 5000 log.txt`, both), and `diff` the outputs. Host Lua is 5.4 with 64-bit numbers; the device has 5.5 with 32-bit ones, where a loop variable cannot be assigned to and a float cannot hold an epoch.
- `tools/mesh/fakenode.py PORT CONTACTS [MESSAGES]` stands in for a companion radio, so the client can be run in picocalc-sim without one: start it, then `tools/sim/run.sh` with `WIFI=1` and a script that types `mesh <this machine's address> PORT`. The status bar's `Mem:` figure after the contacts load is the number to watch.

## firmware

Checks and measurements of a built firmware, run in picocalc-sim through `tools/sim/run.sh`. Each takes the UF2 to run, and the scripts they put on the card are in `tools/firmware/card/lua`.

| Command | What it does |
|---|---|
| `tools/firmware/check.sh UF2 [TEXT]` | Runs `fwcheck.lua`: Break and timers after a script has used `debug.sethook`, timers set from their own callbacks, out-of-range arguments to `psram`, `draw`, `sound`, `sys.setClock` and the pin functions, shaded triangles and filled polygons read back from a screenshot, display buffer modes, sprites, malformed sprite, picture and font files, `os.exit`, a gzip reader after an error, file seek, `tail` and `fs.copy`. Prints a line for each case and exits 0 when all passed. A case that freezes or halts the device is reported as the one the device stopped in. |
| `tools/firmware/net.sh UF2 [TEXT]` | Starts `netserver.py` on this machine, starts Wi-Fi with `fwwifi.lua` (first with memory short, which has to work or be refused cleanly), and runs `fwnet.lua`: 40 pings, 400 KB plain downloads with a reader that pauses, a download in small packets, two downloads at once, 100 KB TLS downloads in full-size records with several read sizes, a pausing reader and two handshake sizes, a TLS download beside a plain one, a TLS download started while two plain readers lag, two connections made to the device through a port the simulator forwards, two UDP datagrams read apart, and an HTTP request larger than the send buffer. A download that waits 0.3 s or more for data fails. Then `fwbreak.lua` waits in `accept`, `receive` and `receivefrom` with no timeout, and the runner presses Break in each. Needs `openssl` for the two certificates it makes and deletes. |
| `tools/firmware/measure.sh UF2 [prompt\|lua]` | Prints what the shell holds at its prompt, then what tables, strings, closures and compiled files cost, the largest string that can be made, interpreter speed, and how far free memory dips under each collector setting. For comparing two builds. |

Run the first two after any change to the firmware. With TEXT only the cases whose names contain it run, which is how to see past a case that stops an older firmware: v0.6.10 fails most of them. `PLAIN=1` is for a board without Wi-Fi. The simulator reaches this machine's 127.0.0.1 at 10.0.2.2, which is the address the scripts connect to.

A check that the firmware prints why `lua/main.lua` failed is by eye: run `tools/sim/run.sh` with an `OVERLAY` holding a `lua/main.lua` that raises an error and a script that takes a screenshot.

## layout

`tools/layout/old-files.sh > sd_files/lua/apps/update/old-files.txt` lists every path a release has ever put on the card that the present layout no longer has. The one-time step that brings a card of v0.8.0 or earlier to the present layout (`sd_files/lua/apps/update/migrate.lua`) deletes those and moves what is left, which is the owner's own. Settings, history and screenshots are never listed. Run it again whenever that step should also clear a file that a release once shipped.

`tools/layout/check.sh UF2 [PORT]` takes a card as the v0.8.0 tag has it, with made-up files standing for an owner's own (settings, history, a command, a bot, logs, a backup, a screenshot), through `update` and a restart in picocalc-sim, and checks that every file of the new release is there, that none of the old layout is left and that each of the owner's files is at its new place. The release it installs is this tree's card files, served from this machine. Run it with a v0.8.0 firmware and with the present one after any change to the layout, to `migrate.lua` or to the updater.

## serial

`tools/serial/check.sh UF2 [PORT]` works the shell over the serial console in picocalc-sim, which puts the far end of UART0 on a TCP port of this machine (9790 unless PORT is given), and checks what a terminal program would show: commands with Tab, the arrow keys and Backspace, Ctrl-C while a program runs and at the prompt, 170 lines pasted while a program that reads no keys runs (enough for the firmware to send XOFF), the editor, the pager, and `card/lua/serialpattern.lua`, whose text placed by row and column is compared cell by cell on a terminal larger than the PicoCalc's screen and on one the same size. Two more runs set `serial_baud` and `serial_console` in `/lua/conf/picolua.conf`. `PLAIN=1` is for boards without Wi-Fi, and `KEEP=dir` keeps each run's capture and log.

`tools/serial/console.py capture PORT FILE` saves what the console sends, and `tools/serial/console.py screen FILE [COLS ROWS]` prints what a terminal of that size shows after receiving it, with the rows that scrolled off or were cleared first.

## sim

For picocalc-sim, expected in `picocalc_sim` beside this repository.

- `tools/sim/run.sh UF2 SCRIPT [OUTDIR]` builds a card from `sd_files`, boots the firmware without a window, brings up the shell and plays SCRIPT (keys, waits and screenshots). `WIFI=1` joins the simulator's access point first, and `WIFI=nojoin` leaves starting Wi-Fi to SCRIPT; `FORWARD=HOSTPORT:PORT` has a port on this machine lead to one on the device; `PLAIN=1` is for boards without Wi-Fi; `OVERLAY=dir` adds files to the card; `PULL="/a.txt /b.txt"` copies files the run wrote on the card into OUTDIR afterwards, which is how a test script reports in text instead of on the screen. `SIMLOG=/full/path` keeps what the simulator itself prints, which is where it says that a core has locked up. `SIMARGS` holds further options for the simulator, such as `--uart0-tcp 9790`.
- `tools/sim/cardfile.py IMAGE /path/on/card` prints one file from a card image.
- `tools/sim/sheet.py OUT.png COLUMNS [--crop x0,y0,x1,y1] [--scale K] IN.png...` puts screenshots side by side.
- `tools/sim/card/lua` is copied onto every card the runner builds:
  - `blocks.lua` prints the largest free block and how much memory can be had in 4 KB blocks;
  - `fragment.lua` pins allocations through the free memory, as a long session does;
  - `gzbench.lua` times decompressing `/sd_files-test.tar.gz`;
  - `simwifi.lua` joins the simulator's access point.
