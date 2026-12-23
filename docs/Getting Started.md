# PicoCalc Lua Getting Started

To use this fork’s built-in File Manager and game controls, [build the firmware from this branch](../README.md#build). The optional shell’s `update` command defaults to [upstream releases](https://github.com/sg/picocalc_lua/releases/latest). The firmware files are named after the board: `picolua-pico` for the Pico (RP2040), and `picolua-pico2`, `picolua-pico2w` and `picolua-pim2w` for RP2350 boards (Pico 2, Pico 2 W, Pimoroni Pico Plus 2 W). The Pico W is not supported: it has too little RAM for the network buffers and the shell together.

To flash an UF2 firmware to your Pico board, connect a USB cable to it while holding down the BOOTSEL button on it. The BOOTSEL button should be accessible through the grill slots on the back of the PicoCalc. Done correctly, the Pico should show up to your computer as a removable drive where you can simply copy the appropriate UF2 file to.

Alternatively, it's recommended to install [a UF2 bootloader](https://github.com/pelrun/uf2loader) to your board, which then can be used to load PicoCalc Lua from the SD card.

## Defaults

If an SD card is present and able to be mounted, PicoCalc Lua will try to access the following files at boot:

* `lua/fonts/default.fnt`: to automatically set a custom terminal font before startup
* `lua/main.lua`: to run as soon as the Lua machine is initialized, useful for loading modules or setting default values

When one of them is missing, the file of the same name at the card's root is used instead, which is where releases up to v0.8.0 kept them.

## Files on the SD card

Everything this project puts on the card is under `/lua`, apart from a two-line `/main.lua` that firmware up to v0.8.0 needs in order to find `/lua/main.lua`.

| Path | What is there |
|---|---|
| `/lua/main.lua`, `/lua/shell.lua` | The startup script and the shell |
| `/lua/commands/` | Shell commands that are one file each. A `.lua` file of your own placed here becomes a command |
| `/lua/apps/NAME/` | A program made of several files, or with data of its own. Its `command.lua` is what the shell runs for it |
| `/lua/modules/` | Code shared between programs, loaded by name: `require("http")` |
| `/lua/conf/` | Settings: `picolua.conf`, `wifi.conf`, `wx.conf`, `update.conf` and those of the games. No release or update writes here |
| `/lua/var/` | What programs write as they run: the shell's history, logs in `log/`, the updater's backups in `backup/` |
| `/lua/screenshots/` | Pictures taken with the `ss` command or the screenshot key |
| `/lua/fonts/`, `/lua/examples/`, `/lua/docs/` | Terminal fonts, short test scripts and the shell's help text |

Code that belongs to one program is loaded through that program's directory: `require("mesh.ui")` is `/lua/apps/mesh/ui.lua`.

A card set up by v0.8.0 or earlier is brought to this layout the first time it starts after `update` has installed a later release. Shipped files of the old layout are deleted, settings, history, logs and backups are moved to the places above, and files of your own that were in a directory that no longer exists are moved to the directory that replaced it.

## Prompt shortcuts

An empty prompt shows the shortcuts along the bottom of the screen. The bar disappears when you start typing. Press **F1** or type `fkeys` for help and the name of the last file. The prompt remembers the last file opened or saved in Kilo or run from FM. Selecting a name in a pane leaves this choice unchanged.

| Key | Action at `lua>` |
|---|---|
| F1 | Show prompt shortcuts. |
| F2 | Open FM. |
| F3 | Read the last file, one page at a time. |
| F4 | Edit the last file. With no file, start a blank buffer. |
| F5 | Run the saved script from SD. |

Grey keys are inactive. **F3** needs a file and **F5** needs a saved script. Press **F2** to open FM or **F4** to start a new file when none is remembered. These shortcuts work only on an empty prompt. Programs, FM and Kilo keep their own controls.

## File Manager

Type `fm` at the built-in `lua>` prompt. The old `browser` command still works. Both panes start at the SD root. To copy a file, open the destination folder on the right, press **Tab**, select the file on the left and press **F2**.

| Key | Action |
|---|---|
| F1, H or ? | Show the key guide. Press any key to return. |
| Tab or ← / → | Switch panes. Below 48 columns only the active pane is visible. |
| ↑ / ↓, PgUp / PgDn, Home / End | Move through the list. Large folders are sorted in batches. |
| Enter | Open a folder or edit a Lua script. Choose `..` or press Backspace to go up. |
| F2 or Y | Copy a file to the other folder. Only Y confirms replacement. |
| F3 or L | Read a file a page at a time. Press Esc to return early. |
| F4 or E | Edit a script, a text file (`.txt`, `.md`) or a file without an extension in Kilo. |
| F5 | Run the selected Lua script from SD. Press a key when it finishes to return to FM. |
| N | Create an empty file and edit it. Include the extension, e.g. `hello.lua`. Use F4 for an existing file. |
| R or F6 | Rename a file. |
| K or F7 | Make a directory in this pane. |
| Del | Delete a file or empty folder after confirmation. |
| Space | Show the next part of a long name. |
| Esc | Cancel or leave FM. |

Press **N** or **Esc** at a confirmation to keep the original. Replacing a file needs space for a second copy. Paths can be up to 255 bytes including the leading slash.

If FM reports a file such as `~FM00.BAK` or `~FM00.TMP`, check the destination folder. The `.BAK` file holds the previous version and the `.TMP` file holds the new copy. Compare them with the destination if present. Keep the version you need under a free name before deleting anything.

In Kilo, **F1** saves, **F5** runs the current text including unsaved edits and **F2** returns to both selections.

This works without any shell files on the card. The optional SD shell still has its own single-pane browser. Type `exit` there to reach `lua>`.

## Standby and power-off

Tap ON/OFF to put the PicoCalc on standby. Tap it again to return to the same line or unsaved edit. Other keys stay inactive. A running script handles the button the next time it calls [`btn_update()`](API.md#game-buttons), waits for input or returns to the prompt. Try [Balade](../sd_files/lua/examples/balade.lua) to move a sprite with the arrow keys. Press Esc to exit.

At the built-in `lua>` prompt, type one of these commands on the PicoCalc keyboard and press Enter. Leave out the parentheses.

* `standby` puts the device on standby.
* `poweroff` turns it off. Save your work first. Holding ON/OFF also turns the device off.

The prompt and the editor go on standby after five minutes without a key. Try `sys.autoStandby(30)` for 30 seconds or `sys.autoStandby(0)` to turn the timer off. [The setting](API.md#autostandbyseconds) lasts until restart. A script waiting for input can wait indefinitely. If you use the optional shell, type `exit` to reach `lua>`.

Both lights return to their previous levels, with a minimum of 16 for the screen only. Some controllers leave a faint backlight on during standby. On a controller that signals a wake on GP9, the RP2040 can suspend both cores and most clocks. A 30-second timer checks for a missed wake. Without that signal, the Pico checks the button over I²C every 200 ms.

## Serial console

The same session is also on the USB-C port, as a serial console at 115200 baud, so the shell and other text programs can be worked from a terminal program on a computer. `serial_console = false` or `serial_baud = 921600` in `/lua/conf/picolua.conf` turns it off or changes its speed. See [serial-console.md](serial-console.md).

## Running programs

To run a program, you can simply use `dofile` pointing at a valid file in your SD card:

```lua
dofile("script.lua")
```

The programs included in `sd_files` are commands in the shell (`asteroids`, `mandelbrot`, `bubble`; `help` lists them). From the Lua prompt:

```lua
dofile("lua/apps/mandelbrot/main.lua")
dofile("lua/apps/bubble/main.lua")
dofile("lua/apps/asteroids/main.lua")
```

Once you are ready to write your own progams, see the [API reference](API.md) for an overview of the custom functions in PicoCalc Lua.

## Editor

PicoCalc Lua comes with an editor based on [kilo](https://github.com/snaptoken/kilo-src) built into the firmware. Kilo highlights Lua operators and constants such as `MAX_SPEED`, `colors.cyan` and `keys.right`, even before the first save. To launch it, call the `edit` command:

```lua
edit([filename])
```

Use `edit()` for a new buffer or `edit("demo.lua")` to open a file by name. Press **F1** to save to the SD card. For an unnamed buffer, enter an unused filename. If you see `Name taken`, press **F1** again and choose another name. Once you open or save a file, **F1** updates that file.

|               |                            |
| ------------- | -------------------------- |
| Shift+Arrows  | Page up/down, move by word |
| F1            | Save                       |
| F2            | Quit                       |
| F3            | Find                       |
| F4            | Mark mode (select)         |
| F5            | Run the current text       |
| Ctrl-X        | Cut (in mark mode)         |
| Ctrl-C        | Copy (in mark mode)        |
| Ctrl-V        | Paste clipboard            |
| Ctrl-L        | Toggle line numbers        |

Press **F5** to run the current text from memory, including unsaved changes. Press any key to return to the editor. You only need an SD card if your script accesses files on it.

**F5** no longer leaves a copy in `~tmp.lua`. Save with **F1** before switching off. A power loss discards unsaved edits.

An open file takes roughly one and three quarter times its size in memory: the 41 KB `shell.lua` needs a little over 70 KB of the 170 KB or so that a freshly started shell has free on an RP2350 board. `edit` refuses a file that does not fit, with `not enough memory`, and leaves it untouched. If memory runs out while editing, the status line says so; nothing already typed is lost, and F1 still saves.

F1 writes the text to a file beside the original (`name.~tmp`) and renames it over the original only when all of it is written, so a save that fails partway (a full card, say) leaves the old file as it was. The card needs enough space for both copies. If a previous save left a `name.~tmp` file, check its contents and move it to a safe name before saving again.

### ComputerCraft editor

Previously PicoCalc Lua relied on bundling an editor orignally made for the [CC: Tweaked](https://github.com/cc-tweaked/CC-Tweaked) project due to its ease of portability for being written in Lua. However, this editor consumes too much RAM to be used on RP2040 devices and is only suitable for RP2350.

The `lua/main.lua` startup file included in `sd_files` has a commented out invocation to load this editor under the `ccedit` global function. If you enable it, you should see "Editor loaded" on your terminal at boot. In that case, you can start the editor like so:

```lua
ccedit("filename")
```

where `"filename"` is a valid path in your SD card. In case the file doesn't exist, a new one will be created at that path.

## Fonts

You can convert any monospaced bitmap font to the GRASP format for use in PicoCalc Lua by using the [monobit](https://github.com/robhagemans/monobit) utility like so:

```bash
monobit-convert input.bdf to --format=grasp output.fnt
```

Once you have converted and copied the font files to your SD card, you can load them either by renaming them to `default.fnt` in `/lua/fonts` on your card, or like so in runtime:

```lua
term.loadFont("output.fnt")
```
