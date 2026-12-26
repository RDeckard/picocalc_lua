# Keyboard examples for PicoCalc Lua

These scripts run directly from the SD card with the firmware's `btn_update`, `btnd`, `btnh` and `btnu` functions. You can use them independently of the optional shell and its applications.

Copy the scripts from [sd_files/lua/examples](../sd_files/lua/examples/) to `/lua/` on the card. Include `quai.bmp` and `quais.txt` for Caisses. A copy of the complete `sd_files` tree also works.

At `lua>`, type `fm`, select a script and press **F5**. Press **Esc** to exit the example, then press a key to return to FM. To change the code, press **F4** and try it with **F5** in Kilo. **Esc** returns to FM. You can also run the script from the prompt with `dofile("lua/piano.lua")`.

| Script | Controls |
| --- | --- |
| [balade.lua](../sd_files/lua/examples/balade.lua) | Hold the arrows to move, including diagonals. |
| [piano.lua](../sd_files/lua/examples/piano.lua) | Play up to four notes. Try holding **5** and **6** and releasing one key. **/** and **\\** shift the octave. **[** and **]** change the instrument. |
| [bubble.lua](../sd_files/lua/examples/bubble.lua) | Use Left and Right to set the speed of the 1,200 points, Up and Down for the radius, Space to pause or resume. |
| [caisses.lua](../sd_files/lua/examples/caisses.lua) | Push the orange crates onto the green rings. **Z** undoes a move, **R** resets the dock and **Enter** advances after a win. The fifth dock leads back to the first. |

To make a level, edit [quais.txt](../sd_files/lua/examples/quais.txt). Each dock has ten rows of twelve cells. Surround walkable deck (`_`) with water (`~`) or walls (`#`). Place one player (`@`) and the same number of crates (`$`) and targets (`.`). Leave room to push a single crate at a time. The seven 24 × 24 sprites in [quai.bmp](../sd_files/lua/examples/quai.bmp) show water, deck, wall, target, crate, placed crate and the player. Magenta is transparent.

Piano adapts the [kalimba demo](../sd_files/lua/apps/piano/main.lua) by maple “mavica” syrup and Bubble adapts [Bubble Universe](../sd_files/lua/apps/bubble/main.lua). The maps and graphics in Caisses are original.
