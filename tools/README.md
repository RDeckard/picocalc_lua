# tools

Test runners and helpers that work on the build machine, not on the PicoCalc. Nothing here goes onto the SD card or into the firmware.

## botwarz

Plays BotWarz (`sd_files/lua/botwarz`) under host Lua 5.4 with the device's APIs stubbed.

| Command | What it does |
|---|---|
| `lua5.4 tools/botwarz/tests.lua` | Checks the game's rules one at a time (hits, scans, turning, collisions, limits, script errors) with bots written for each case. Prints each failure and a count. |
| `lua5.4 tools/botwarz/harness.lua` | Plays every bot in `bots/` against every other and checks after each tick that nothing left the arena, overlapped or drew outside it. `PSRAM=0` takes the path without a framebuffer; other settings are listed at the top of the file. |
| `lua5.4 tools/botwarz/limits.lua` | Shows which bots go over an instruction limit of several sizes, and how low each bot's energy falls. |

Run the first two after any change to the game or to a stock bot.

## zmachine

`lua5.4 tools/zmachine/harness.lua sd_files STORY SCRIPT [WORKDIR]` runs the Z-machine interpreter (`sd_files/lua/zmachine`) under host Lua on a story file, typing the lines in SCRIPT, and prints the final screen. Its terminal reports any write that would wrap or scroll. Story files are not kept in this repository.

## gzip

`tools/gzip/check.sh [more.gz ...]` builds uzlib on the host with the gzip window in 4 KB blocks, as the firmware has it, and in one piece, and compares what each decompresses with `gzip -dc`. Run it after touching `submodules/uzlib` or `picolua-api/gzip.c`.

## kilo

`tools/kilo/check.sh` builds the firmware's editor (`submodules/kilo`) for the host with the address and undefined-behaviour sanitizers and runs it from key scripts: the cases in `tools/kilo/cases` must leave the saved file and the screen they expect, then the heap is limited, every allocation is failed in turn, the card is filled, and random keys are typed in heaps of random sizes (`RANDOM_RUNS` and `SEED` set how many and which). Nothing may crash, leak or lose text. Run it after any change to the editor.

`UPDATE=1 tools/kilo/check.sh` rewrites what the cases expect, so read the diff before keeping it. The key script format and the harness's settings are at the top of `harness.c`. Pointers are 8 bytes on the host, so the row table costs twice what it does on the device and the heap figures it prints are high by that much.

## mesh

For the MeshCore client (`sd_files/lua/mesh.lua`).

- `lua5.4 tools/mesh/tests.lua` checks the client's pieces on the host, with the socket and terminal stubbed: contacts loaded, looked up by key, updated and added by adverts, and left out when the list is full or memory is low; timestamps; the message buffer; and what `-v` and a log file add.
- `lua5.4 tools/mesh/session.lua [-raw] [-root SD_FILES] [client arguments]` runs the whole client on the host against a scripted node and keyboard (contacts, messages both ways, every command, every packet kind) and prints the frames it sent, its log file and its screens. With `-raw` it prints every terminal call instead, and two trees can be compared: run it with `-root` on a copy of the old `sd_files` and on this one, in each of the four modes (no arguments, `-v`, `host 5000 log.txt`, both), and `diff` the outputs. Host Lua is 5.4 with 64-bit numbers; the device has 5.5 with 32-bit ones, where a loop variable cannot be assigned to and a float cannot hold an epoch.
- `tools/mesh/fakenode.py PORT CONTACTS [MESSAGES]` stands in for a companion radio, so the client can be run in picocalc-sim without one: start it, then `tools/sim/run.sh` with `WIFI=1` and a script that types `mesh <this machine's address> PORT`. The status bar's `Mem:` figure after the contacts load is the number to watch.

## sim

For picocalc-sim, expected in `picocalc_sim` beside this repository.

- `tools/sim/run.sh UF2 SCRIPT [OUTDIR]` builds a card from `sd_files`, boots the firmware without a window, brings up the shell and plays SCRIPT (keys, waits and screenshots). `WIFI=1` joins the simulator's access point first; `PLAIN=1` is for boards without Wi-Fi; `OVERLAY=dir` adds files to the card.
- `tools/sim/sheet.py OUT.png COLUMNS [--crop x0,y0,x1,y1] [--scale K] IN.png...` puts screenshots side by side.
- `tools/sim/card/lua` is copied onto every card the runner builds:
  - `blocks.lua` prints the largest free block and how much memory can be had in 4 KB blocks;
  - `fragment.lua` pins allocations through the free memory, as a long session does;
  - `gzbench.lua` times decompressing `/sd_files-test.tar.gz`;
  - `simwifi.lua` joins the simulator's access point.
