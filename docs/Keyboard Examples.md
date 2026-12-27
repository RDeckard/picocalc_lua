# Keyboard examples for PicoCalc Lua

These scripts run directly from the SD card with the firmware's `btn_update`, `btnd`, `btnh` and `btnu` functions. You can use them independently of the optional shell and its applications.

Copy the scripts from [sd_files/lua/examples](../sd_files/lua/examples/) to `/lua/examples/` on the card. Include `quai.bmp` and `quais.txt` there for Caisses. A card with the [complete shell](Getting%20Started.md#files-on-the-sd-card) already has these files.

At `lua>`, type `dofile("lua/examples/piano.lua")` or open the File Manager with **F2**. If the shell is running, type `exit` first.

In the File Manager, press **B** for the SD card and open `lua`, then `examples` with **Enter**. Select a script and press **F5**. Press **Esc** to stop, then a key to return. Use **F4** to edit the script, **F5** to test your edits and **Esc** to leave the editor.

| Script | Controls |
| --- | --- |
| [balade.lua](../sd_files/lua/examples/balade.lua) | Hold the arrows to move, including diagonals. |
| [piano.lua](../sd_files/lua/examples/piano.lua) | Play up to four notes. Try holding **5** and **6** and releasing one key. **/** and **\\** shift the octave. **[** and **]** change the instrument. |
| [bubble.lua](../sd_files/lua/examples/bubble.lua) | Use Left and Right to set the speed of the 1,200 points, Up and Down for the radius, Space to pause or resume. |
| [caisses.lua](../sd_files/lua/examples/caisses.lua) | Push the orange crates onto the green rings. **Z** undoes a move, **R** resets the dock and **Enter** advances after a win. The fifth dock leads back to the first. |

To make a level, edit [quais.txt](../sd_files/lua/examples/quais.txt). Each dock has ten rows of twelve cells. Surround walkable deck (`_`) with water (`~`) or walls (`#`). Place one player (`@`) and the same number of crates (`$`) and targets (`.`). Leave room to push a single crate at a time. The seven 24 × 24 sprites in [quai.bmp](../sd_files/lua/examples/quai.bmp) show water, deck, wall, target, crate, placed crate and the player. Magenta is transparent.

Piano adapts the [kalimba demo](../sd_files/lua/apps/piano/main.lua) by maple “mavica” syrup and Bubble adapts [Bubble Universe](../sd_files/lua/apps/bubble/main.lua). The maps and graphics in Caisses are original.
