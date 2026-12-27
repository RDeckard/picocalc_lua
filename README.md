# PicoCalc Lua

PicoLua runs Lua 5.5.1 on the PicoCalc. Write and run scripts, draw graphics and save files on the internal drive, even without an SD card.

[Install](#install) · [First script](#usage) · [Getting Started](docs/Getting%20Started.md) · [Lua quick reference](docs/LUA.md) · [PicoLua API](docs/API.md)

## Install

**Back up your files before changing firmware.** These steps use a [UF2 Loader](https://github.com/RDeckard/uf2loader) that saves internal storage on the SD card (PCVOL1). Direct USB programming and older menus skip that backup.

Use a writable FAT32 card. Put the menu file for your module at the card root. The bootloader cannot read exFAT.

| Module | Build target | Menu file | Packaged image on SD |
|---|---|---|---|
| Pico / Pico H (RP2040) | `pico` | `BOOT2040.UF2` | `/pico1-apps/PicoLua.uf2` |
| Pico 2 W / 2 WH (RP2350) | `pico2_w` | `BOOT2350.UF2` | `/pico2-apps/PicoLua.uf2` |

1. With the PicoCalc off, copy the [packaged image](#build) to the indicated folder. The raw SDK output lacks the storage declaration. The optional shell’s [`update` and `fetch-dev`](docs/update-system.md) commands download raw firmware.
2. Insert the card and hold **F1** at power-on. Use the arrows to select the **PicoLua.uf2** file. **Run** starts the current OS from flash.
3. For **Review**, press **Enter** and check **Leaving** and **Starting**. If the current OS has no storage declaration and you still need its files, press **Esc** and export them first. Confirm the switch with the key shown. Leave the card in until restart and use it again when switching back.

For French help and interface messages, copy the matching [i18n.fr.txt](help/i18n.fr.txt) to `B:/PicoLua/i18n.fr.txt`. Press **L** in **F1** help to change languages, then **Esc** to return. English is built in.

## Usage

At `lua>`, type `edit()` and press **Enter**. If the optional command shell is running, type `exit` first. Enter this line in the editor.

```lua
print(6 * 7)
```

Press **F5** to see `42`, then press a key to resume editing. Press **F2**, type `A:/demo.lua` and press **Enter**. Press **Esc** to dismiss the save message, then **Esc** to leave the editor. At `lua>`, run the saved file with `dofile("A:/demo.lua")`. See [saving and draft recovery](docs/Getting%20Started.md#saving-without-a-card) for other options.

Try [Balade, Piano, Bubble and Caisses](docs/Keyboard%20Examples.md) from the SD card.

| Key or command | Action |
|---|---|
| F1 | [Help](docs/Getting%20Started.md#prompt-shortcuts) in the prompt, File Manager or editor |
| F2 at an empty `lua>` | [File Manager](docs/Getting%20Started.md#file-manager) |
| Tap ON/OFF | Enter or leave standby |
| Hold ON/OFF | [Shut down](docs/Getting%20Started.md#standby-and-power-off) |
| `standby` or `poweroff` | Suspend or shut down from the local prompt |
| `bootloader` | Open the SD menu once from the local prompt |
| Ctrl+Alt+F1 | Reboot into USB BOOTSEL |
| Ctrl+Alt+Del | Reboot |
| Ctrl+C / Ctrl+L | Clear the line / screen |
| Up / Down | Recall earlier / later commands |
| Brk | Interrupt a running program |

## Dependencies

On Ubuntu, install the build tools and clone the Pico SDK next to this repository.

```sh
sudo apt update
sudo apt install build-essential gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib libusb-1.0-0-dev pkg-config git cmake python3
git clone --recurse-submodules --branch 2.3.1 https://github.com/raspberrypi/pico-sdk.git
git clone https://github.com/RDeckard/picocalc_lua.git
cd picocalc_lua
```

## Build

Run from the repository root. Set `board` once for the module in the [installation table](#install). The two targets use separate build directories.

```sh
board=pico  # pico2_w for a Pico 2 W
build="build-$board"
cmake -S . -B "$build" -DPICO_SDK_PATH="$PWD/../pico-sdk" -DPICO_BOARD="$board" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" --parallel
version=$(cut -d '"' -f 2 "$build/version.c")
mkdir -p "$build/sd"
python3 tools/package_sd.py "$board" "$build/picolua.uf2" "$build/sd/PicoLua.uf2" "$version"
```

The [packaging tool](tools/package_sd.py) needs the version embedded in the binary, up to 19 ASCII characters. A Git build uses `git describe`, which can differ from a source archive. Move any previous package aside before repeating the command. [Install](#install) `$build/sd/PicoLua.uf2`, then check `sys.version` at `lua>`.

See [host and simulator tests](tools/README.md) and the [release workflow](docs/release-workflow.md) for development.

## Notes

This tree includes Lua 5.5.1 from the release tarball, with these local changes.
- Added src/CMakeLists.txt, which lists all of the .c files except lua.c and luac.c
- Changed `LUA_32BITS` to `1` in luaconf.h
- `luaL_loadfilex` and `readable` reworked to use `pico_fatfs` calls in lauxlib.c and loadlib.c
- A string buffer that cannot grow collects garbage and tries again, in lauxlib.c
- A C stack overflow is raised from how much stack is really left, in ldo.c, lstate.c and lstate.h

## Credits

* Based on https://github.com/JeremyGrosser/picolua
* Keyboard and LCD drivers based on https://github.com/hisptoot/picocalc_luckfox_lyra
* Font comes from https://polyducks.itch.io/kitchen-sink-textmode-font
* Filesystem based on https://github.com/elehobica/pico_fatfs.git
* Lua-based Editor taken from https://github.com/cc-tweaked/CC-Tweaked
* C-based Editor taken from https://github.com/snaptoken/kilo-src

Run `credits()` at the Lua prompt for more credits. Internal storage uses [littlefs 2.11.3](drivers/littlefs/LICENSE.md).

## References

- [PicoCalc by Clockwork](https://www.clockworkpi.com/picocalc)
- [Getting Started with Raspberry Pi Pico](https://datasheets.raspberrypi.com/pico/getting-started-with-pico.pdf)
- [Raspberry Pi Pico C/C++ SDK](https://datasheets.raspberrypi.com/pico/raspberry-pi-pico-c-sdk.pdf)
- [Lua 5.5 Reference Manual](https://www.lua.org/manual/5.5/manual.html)
- [Programming in Lua](https://www.lua.org/pil/)
