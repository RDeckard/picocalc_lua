# PicoCalc Lua Getting Started

Follow the [SD installation instructions](../README.md#install) for this build. You can use `lua>`, the editor and internal storage without installing any shell files.

## Start at the Lua prompt

Type `print(6 * 7)` at `lua>` and press **Enter** to see `42`. Use `edit()` to start a program. Press **F5** in the [editor](#editor) to run the text, including unsaved edits. Press a key when the program finishes to return to the editor.

If the [optional shell](#files-on-the-sd-card) is installed, answer `n` to `Start command shell?` or type `exit` at the shell prompt to reach `lua>`. On a Wi-Fi board you can also answer `n` to the connection prompt.

## Defaults

If the SD card mounts, PicoLua checks these files at boot. Only use startup scripts you trust.

* `lua/fonts/default.fnt`: to automatically set a custom terminal font before startup
* `lua/main.lua`: to run as soon as the Lua machine is initialized, useful for loading modules or setting default values

When one of them is missing, the file of the same name at the card's root is used instead, which is where releases up to v0.8.0 kept them.

## Saving without a card

Press **F2** in the editor and enter an unused name such as `A:/hello.lua`. Press **Esc** to leave the editor. If a message is still visible, the first press clears it. At `lua>`, use `dofile("A:/hello.lua")` to run it or `edit("A:/hello.lua")` to reopen it. Both `B:/hello.lua` and `hello.lua` refer to the SD card. If you see `A: unavailable`, save to a writable card.

When A: is available, the editor keeps a draft after a two-second pause in typing, before F5, before standby and when a compatible BIOS requests shutdown. A restart restores your draft and cursor without running the draft or the startup script. Use **F2** to save the recovered text or **Ctrl+S** to keep both versions.

## Files on the SD card

To add the shell and bundled programs, back up your SD files, then copy the [lua folder](../sd_files/lua/) to the card root. Check for an existing `/lua/main.lua` first. The separate `/main.lua` in `sd_files` is a launcher for firmware up to v0.8.0. You can skip it on this build. For just the [keyboard examples](Keyboard%20Examples.md), copy only the scripts and assets you want.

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

If `/shell.lua` exists at the card root, the startup script [migrates the old layout](../sd_files/lua/apps/update/migrate.lua). It removes old distribution files and moves settings, history, logs and backups. Keep a separate backup of your changes.

The shell’s [`update`](update-system.md) command defaults to upstream releases. Neither `update` nor `fetch-dev` packages firmware for this menu. Follow the [installation steps](../README.md#install) to protect internal files.

## Prompt shortcuts

Press **F1** at the prompt, in Kilo or in the File Manager. The first tab covers the screen you opened help from. Press **→** for Lua examples, including how to read a line with `term.read()`. **Draw** and **Power** are always available too. Use **← / →** to switch tabs, **↑ / ↓** to scroll long pages and **Esc** to return. Help works without an SD card.

For French help and interface messages, copy this release’s [i18n.fr.txt](../help/i18n.fr.txt) to `B:/PicoLua/i18n.fr.txt`. Press **F1** and then **L**. **L FR** switches to French and **L EN** to English. An asterisk means PicoLua could not save the choice on A:. Press **Esc** to see the new language in the editor, file manager and power warnings. Menu names, keys, commands, code and some technical diagnostics stay in English.

Help starts in English by default. A compatible SD menu can set the initial language when you install PicoLua or switch back to it. Once you choose a language with **L**, your choice takes priority, even after switching OS. A restart, **Run** or an update keeps the current setting. If a translation is missing, unreadable or incompatible, that page or group of messages uses built-in English. Update the text file with the firmware to keep them in sync.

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

Only **Y** confirms a deletion or replacement, including in French. **N**, **Esc** and **Enter** cancel. **O** has no effect. Replacing a file needs space for a second copy. Paths can be up to 255 bytes including the leading slash.

If FM reports `~FM*.BAK` (previous file) or `~FM*.TMP` (new copy), check the destination folder. Use **R** or **F6** to rename the version you need.

Press **Esc** in Kilo to return to FM. If a save message is visible, the first Esc clears it.

## Standby and power-off

Tap ON/OFF to pause. Tap it again to resume with your unsaved edits intact. Some controllers leave a faint backlight on during standby. A running script handles the button the next time it calls [`btn_update()`](API.md#game-buttons), waits for input or returns to the prompt.

At the built-in `lua>` prompt, type a command on the PicoCalc keyboard without parentheses and press Enter.

* `standby` puts the device on standby.
* `bootloader` opens the [SD menu](../README.md#install) once. Leave the card inserted. Restarting clears variables. Only a confirmed OS switch saves the outgoing internal drive to SD, including its draft and preferences. Use the same card to switch back. See [`sys.bootloader()`](API.md#bootloader) for use in a script.
* `poweroff` turns it off. Save your work first. Holding ON/OFF also turns the device off.

On a BIOS with coordinated shutdown, including RD4 and RD7, release **ON/OFF** as soon as `Powering off...` or `Extinction...` appears. In standby, hold briefly and release. The screen stays dark unless saving fails. If a save warning appears, press **Esc** to return to work and save your file. To **turn off and lose unsaved changes** at that warning, release all keys, wait half a second and tap **X**.

**Lights.** Use **Alt+,** to dim the screen and **Alt+.** to brighten it again. A compatible BIOS lets you turn the light off. Some older versions stop at 16. A: keeps the last visible level. **Alt+Space** adjusts the keyboard light. Waking restores a visible screen and the previous keyboard light. Restarting leaves the keyboard light off.

By default, the prompt and the editor go on standby after five minutes without a key. Try `sys.autoStandby(30)` for 30 seconds or `sys.autoStandby(0)` to turn the timer off. A: stores [this setting](API.md#autostandbyseconds) and your choice of line numbers (**Ctrl+L** in the editor). The timer skips running scripts, even while they wait for input.

## Serial console

The same session is also on the USB-C port, as a serial console at 115200 baud, so the shell and other text programs can be worked from a terminal program on a computer. `serial_console = false` or `serial_baud = 921600` in `/lua/conf/picolua.conf` turns it off or changes its speed. See [serial-console.md](serial-console.md).

## Running programs

Use `dofile` with a filename on either drive. This example reads a file from the SD card.

```lua
dofile("script.lua")
```

The programs included in `sd_files` are commands in the shell (`help games` lists games such as `asteroids`). To start one from `lua>`, try one of the following lines.

```lua
dofile("lua/apps/mandelbrot/main.lua")
dofile("lua/apps/bubble/main.lua")
dofile("lua/apps/asteroids/main.lua")
```

Once you are ready to write your own programs, see the [Lua quick reference](LUA.md) and the [PicoLua API](API.md).

## Editor

The [Kilo](https://github.com/snaptoken/kilo-src) editor is built into the firmware. At `lua>`, use `edit()` for a new file or `edit("demo.lua")` to open a file from SD. If the file is missing, it is created when you save.

| Key           | Action                     |
| ------------- | -------------------------- |
| PgUp / PgDn   | Move one page              |
| Shift+← / →   | Move by word               |
| F1            | Help                       |
| F2            | Save                       |
| Ctrl-S        | Save under a new name      |
| Esc           | Back or quit               |
| F3            | Find                       |
| F4            | Mark mode (select)         |
| F5            | Run the current text       |
| Brk           | Interrupt a running script |
| Ctrl-X        | Cut (in mark mode)         |
| Ctrl-C        | Copy (in mark mode)        |
| Ctrl-V        | Paste clipboard            |
| Ctrl-L        | Toggle line numbers        |

Press **Esc** to dismiss a message, end a selection or leave the editor. If there are unsaved changes, choose **F2** to save and quit, **Esc** to keep editing or **X** to discard. Waiting returns to editing.

F2 updates the file shown in the status bar. Ctrl+S saves under an unused name and leaves the original intact. Later F2 saves update the new file.

If F5 cannot save the internal draft, it tries to keep a `~f5-*.lua` copy at the SD card root. Use the name shown after `Recovery:` to open the copy, e.g. `edit("/~f5-01.lua")`. It contains your edits up to that run. Saving with F2 or discarding changes with Esc then X removes the current session’s copy. If you see `No recovery copy for this run`, save manually before restarting.

If `edit` reports `not enough memory`, the file stays untouched. If memory runs out while editing, press **F2** to save the text you already typed.

While saving, the editor needs room for a temporary file beside the original (`name.~tmp`). If a save is interrupted or the final rename fails, this may be the only copy of your text. Check the temporary file and rename it before saving again.

## Fonts

Use [monobit](https://github.com/robhagemans/monobit) on your computer to convert a monospaced bitmap font to GRASP format.

```bash
monobit-convert input.bdf to --format=grasp output.fnt
```

For automatic loading, save the result as `/lua/fonts/default.fnt` on the SD card. To try it first, copy `output.fnt` to the card root and type the following at `lua>`.

```lua
term.loadFont("output.fnt")
```
