# PicoCalc Lua Getting Started

Use the [SD installation instructions](../README.md#install) for this build. The optional shell’s `update` command retrieves upstream releases. Changing OS that way can overwrite your internal files.

## Defaults

If an SD card is present and able to be mounted, PicoCalc Lua will try to access the following files at boot:

* `lua/fonts/default.fnt`: to automatically set a custom terminal font before startup
* `lua/main.lua`: to run as soon as the Lua machine is initialized, useful for loading modules or setting default values

When one of them is missing, the file of the same name at the card's root is used instead, which is where releases up to v0.8.0 kept them.

## Saving without a card

Press **F2** in the editor and use `A:/hello.lua`. Run it with `dofile("A:/hello.lua")`. Both `B:/hello.lua` and `hello.lua` refer to the SD card. Use the [matching bootloader menu](../README.md#install) when switching OS.

With A: available the editor keeps a draft after a two-second pause in typing, before F5, before standby and when a compatible BIOS requests shutdown. At startup the editor restores your draft and cursor, skipping the startup script. Save the recovered text with **F2**. If the original has changed, choose a new name.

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

Press **F1** at the prompt, in Kilo or in the File Manager. Help opens on the current topic, even without an SD card. Use **← / →** to change topics, **↑ / ↓** to scroll and **Esc** to return. You can look up a command while typing it.

Use **F2–F5** on an empty `lua>` line. The prompt remembers the last file opened or saved in Kilo or run from FM. Grey keys are unavailable.

| Key | Action at `lua>` |
|---|---|
| F1 or `fkeys` | Open help and see the name of the last file. |
| F2 | Open the File Manager (FM). |
| F3 | Read the last file, one page at a time. |
| F4 | Edit the last file. With no file, start a blank buffer. |
| F5 | Run the saved script. |

## File Manager

Type `fm` or `browser` at the built-in `lua>` prompt. If you use the optional shell, type `exit` first. FM opens with internal storage (A:) on the left and the SD card (B:) on the right. To copy a file to SD, press **→** and open the destination folder. Press **←**, select the file and press **F2**. If you insert a card while FM is open, press **B** in the target pane to refresh it.

| Key | Action |
|---|---|
| F1, H or ? | Open help. Press Esc to return to the same selection. |
| A or B | Open the internal drive or SD card in the active pane. V switches between them. |
| Tab or ← / → | Switch panes. Below 48 columns only the active pane is visible. |
| ↑ / ↓, PgUp / PgDn, Home / End | Move through the list. Large folders are sorted in batches. |
| Enter | Open a folder or edit a Lua script. Choose `..` or press Backspace to go up. |
| F2 or Y | Copy a file to the other folder. Only Y confirms replacement. |
| F3 or L | Read a file a page at a time. Press Esc to return early. |
| F4 or E | Edit a script, a text file (`.txt`, `.md`) or a file without an extension in Kilo. |
| F5 | Run the selected Lua script. Press a key when it finishes to return to FM. |
| N | Create an empty file and edit it. Include the extension, e.g. `hello.lua`. Use F4 for an existing file. |
| R or F6 | Rename a file. |
| K or F7 | Make a directory in this pane. |
| Del | Delete a file or empty folder after confirmation. |
| Space | Show the next part of a long name. |
| Esc | Dismiss a message, cancel the current action or leave FM. |

Press **N** or **Esc** at a confirmation to keep the original. Replacing a file needs space for a second copy. Paths can be up to 255 bytes including the leading slash.

If FM reports `~FM*.BAK` (previous file) or `~FM*.TMP` (new copy), check the destination folder. Use **F6** to rename the version you need.

Press **Esc** in Kilo to return to FM. If a save message is visible, the first Esc clears it.

## Standby and power-off

Tap ON/OFF to pause. Tap it again to resume with your unsaved edits intact. Some controllers leave a faint backlight on during standby. A running script handles the button the next time it calls [`btn_update()`](API.md#game-buttons), waits for input or returns to the prompt.

At the built-in `lua>` prompt, type a command on the PicoCalc keyboard without parentheses and press Enter.

* `standby` puts the device on standby.
* `bootloader` opens the OS menu. Keep the SD card in the PicoCalc. The Pico restarts and loses variables. See [`sys.bootloader()`](API.md#bootloader) for use in a script.
* `poweroff` turns it off. Save your work first. Holding ON/OFF also turns the device off.

With BIOS RD4 and the screen on, release **ON/OFF** as soon as `Powering off...` appears. In standby, press and hold briefly, then release. The screen stays off. If saving fails, the screen comes on. In the warning, **Esc** returns to your work so you can save it. To turn off and lose unsaved changes, pause and tap **X**. Your last good save remains available.

**Keep both versions.** In the editor, F2 saves the current file on the drive shown in the status bar. Ctrl+S saves under a new, unused name and leaves the original intact. Further saves update the new file. During an OS switch the menu copies the entire internal drive A:, including its saved draft and preferences. Files on B: remain on the SD card.

**Lights.** Use Alt+, to dim the screen and Alt+. to brighten it. A: remembers the last visible setting. Alt+Space adjusts the keyboard light. Waking restores both lights. Restarting leaves the keyboard light off.


The prompt and the editor go on standby after five minutes without a key. Try `sys.autoStandby(30)` for 30 seconds or `sys.autoStandby(0)` to turn the timer off. A: stores [this setting](API.md#autostandbyseconds) and your choice of line numbers (**Ctrl+L** in the editor). The timer skips running scripts, even while they wait for input.

## Serial console

The same session is also on the USB-C port, as a serial console at 115200 baud, so the shell and other text programs can be worked from a terminal program on a computer. `serial_console = false` or `serial_baud = 921600` in `/lua/conf/picolua.conf` turns it off or changes its speed. See [serial-console.md](serial-console.md).

## Running programs

To run a program, you can simply use `dofile` pointing at a file on either volume:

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

PicoCalc Lua comes with an editor based on [kilo](https://github.com/snaptoken/kilo-src) built into the firmware. To launch it, call the `edit` command:

```lua
edit([filename])
```

If you omit `filename`, F2 asks for an unused name. `edit("demo.lua")` opens that file if it exists or creates it when you save.

|               |                            |
| ------------- | -------------------------- |
| Shift+Arrows  | Page up/down, move by word |
| F1            | Help                       |
| F2            | Save                       |
| Ctrl-S        | Save under a new name      |
| Esc           | Back or quit               |
| F3            | Find                       |
| F4            | Mark mode (select)         |
| F5            | Run current file           |
| Ctrl-X        | Cut (in mark mode)         |
| Ctrl-C        | Copy (in mark mode)        |
| Ctrl-V        | Paste clipboard            |
| Ctrl-L        | Toggle line numbers        |

Press **Esc** to dismiss a message, end a selection or leave the editor. If there are unsaved changes, choose **F2** to save and quit, **Esc** to keep editing or **X** to discard. Waiting returns to editing.

You can try unsaved changes with F5, even without an SD card. Use F2 to save them.

If the internal draft could not be saved at F5, look for `~f5-*.lua` in the root of the SD card. Open the copy by name, e.g. `edit("/~f5-01.lua")`. It contains your edits up to that run. Saving with F2 or discarding changes with Esc then X removes the current session’s copy.

An open file takes roughly one and three quarter times its size in memory: the 41 KB `shell.lua` needs a little over 70 KB of the 170 KB or so that a freshly started shell has free on an RP2350 board. `edit` refuses a file that does not fit, with `not enough memory`, and leaves it untouched. If memory runs out while editing, the status line says so; nothing already typed is lost, and F2 still saves.

F2 writes the text to a file beside the original (`name.~tmp`) and renames it over the original only when all of it is written, so a save that fails partway (a full card, say) leaves the old file as it was. The card needs room for both for that moment. If `name.~tmp` already exists, check its contents and rename it before saving again.

### ComputerCraft editor

Previously PicoCalc Lua relied on bundling an editor orignally made for the [CC: Tweaked](https://github.com/cc-tweaked/CC-Tweaked) project due to its ease of portability for being written in Lua. However, this editor consumes too much RAM to be used on RP2040 devices and is only suitable for RP2350.

The `lua/main.lua` startup file included in `sd_files` has a commented out invocation to load this editor under the `ccedit` global function. If you enable it, you should see "Editor loaded" on your terminal at boot. In that case, you can start the editor like so:

```lua
ccedit("filename")
```

where `"filename"` is a valid path on either volume. In case the file doesn't exist, a new one will be created at that path.

## Fonts

You can convert any monospaced bitmap font to the GRASP format for use in PicoCalc Lua by using the [monobit](https://github.com/robhagemans/monobit) utility like so:

```bash
monobit-convert input.bdf to --format=grasp output.fnt
```

Once you have converted and copied the font files to your SD card, you can load them either by renaming them to `default.fnt` in `/lua/fonts` on your card, or like so in runtime:

```lua
term.loadFont("output.fnt")
```
