# PicoCalc Lua

A Lua interpreter for PicoCalc. It contains a REPL, basic API to draw graphics, read keys and access internal files and the SD card.

* Based on https://github.com/JeremyGrosser/picolua
* Keyboard and lcd drivers based on https://github.com/hisptoot/picocalc_luckfox_lyra
* Font comes from https://polyducks.itch.io/kitchen-sink-textmode-font
* Filesystem based on https://github.com/elehobica/pico_fatfs.git
* Lua-based Editor taken from https://github.com/cc-tweaked/CC-Tweaked
* C-based Editor taken from https://github.com/snaptoken/kilo-src

You can find more credits running `credits()` at the Lua prompt

## Dependencies

```
sudo apt update
sudo apt install build-essential gcc-arm-none-eabi git cmake python3

git clone --recurse-submodules --branch 2.3.1 https://github.com/raspberrypi/pico-sdk.git
git clone --recurse-submodules https://github.com/RDeckard/picocalc_lua.git
cd picocalc_lua
```

## Build

```
cmake -S . -B build -DPICO_SDK_PATH=../pico-sdk -DPICO_BOARD=pico2_w # change depending on your board
cd build
make
```
## Install

**Before switching OS**, back up your files and keep the same SD card with this PicoCalc. Use the storage-aware menu for your board. A direct USB flash or a menu that does not protect storage can erase internal files.

For the current menu, take `SD/pico/pico1-apps/PicoLua.uf2` for Pico 1 or `SD/pico2_w/pico2-apps/PicoLua.uf2` for Pico 2 W from the distribution. At the end of the distribution build, `loader/declare.py` adds the storage declaration to each packaged UF2 in `SD/`. The raw SDK images in `apps/` lack this declaration. If you rebuild, repeat the packaging step before installing. Only the earlier catalogue menu requires a matching `/UF2Loader/OS.BIN`.

Hold **F1** at power-on and check the names and backup action before confirming.

Internal storage uses [littlefs 2.11.3](drivers/littlefs/LICENSE.md).

## Usage

In the editor press **F2** to save as `A:/demo.lua` without a card or `demo.lua` on SD. Run it with `dofile("A:/demo.lua")` or `dofile("demo.lua")`.

Try [Balade, Piano, Bubble and Caisses](docs/Keyboard%20Examples.md) from the Lua prompt. The example scripts and their assets live on the SD card.

|               |                        |
| ------------- | ---------------------- |
| Tap ON/OFF    | Enter or leave standby |
| Hold ON/OFF   | [Shut down](docs/Getting%20Started.md#standby-and-power-off) |
| `standby`     | Standby at `lua>`      |
| `poweroff`    | Shut down at `lua>`    |
| F1            | [Help](docs/Getting%20Started.md#prompt-shortcuts) in the prompt, File Manager or editor |
| F2 at `lua>`  | [File Manager](docs/Getting%20Started.md#file-manager) |
| Ctrl-Alt-F1   | Reboot in BOOTSEL mode |
| Ctrl-Alt-Del  | Reboot                 |
| Enter         | Excute                 |
| Ctrl-C        | Clear line             |
| Ctrl-L        | Clear screen           |
| Up/Down       | Small history          |

See [Getting Started](docs/Getting%20Started.md) and [API.md](docs/API.md) for full API documentation

## Notes

The lua-5.5.1 distribution is copied from the release source tarball with the following modifications:
- Added src/CMakeLists.txt, which lists all of the .c files except lua.c and luac.c
- Changed `LUA_32BITS` to `1` in luaconf.h
- `luaL_loadfilex` and `readable` reworked to use `pico_fatfs` calls in lauxlib.c and loadlib.c
- A string buffer that cannot grow collects garbage and tries again, in lauxlib.c
- A C stack overflow is raised from how much stack is really left, in ldo.c, lstate.c and lstate.h

## References

- [PicoCalc by Clockwork](https://www.clockworkpi.com/picocalc)
- [Getting Started with Raspberry Pi Pico](https://datasheets.raspberrypi.com/pico/getting-started-with-pico.pdf)
- [Raspberry Pi Pico C/C++ SDK](https://datasheets.raspberrypi.com/pico/raspberry-pi-pico-c-sdk.pdf)
- [Lua 5.5 Reference Manual](https://www.lua.org/manual/5.5/manual.html)
- [Programming in Lua](https://www.lua.org/pil/)
