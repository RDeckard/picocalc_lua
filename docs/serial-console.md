# Serial console

The PicoCalc's USB-C port is a USB-serial bridge (a CH340) wired to the Pico's UART0 on GP0 and GP1. The firmware puts a second console there: what the terminal draws on the screen is also sent to the port, and what a terminal program sends is read as keys. The screen and keyboard keep working, and both show the same session.

It is on from power-up at 115200 baud, 8 data bits, no parity, 1 stop bit.

## Connecting

A USB-C data cable to a computer is all it takes. The bridge is powered by the PicoCalc, so the port appears on the computer only while the PicoCalc is switched on, and the DIP switch on the mainboard has to be off.

| Computer | Port | For example |
|---|---|---|
| Linux | `/dev/ttyUSB0` | `picocom -b 115200 -f x /dev/ttyUSB0` |
| macOS | `/dev/cu.usbserial-*` or `/dev/cu.wchusbserial*` | `picocom -b 115200 -f x /dev/cu.usbserial-XXXX` |
| Windows | `COMn`, with the WCH CH340 driver | PuTTY or Tera Term, 115200 baud, XON/XOFF flow control |

Nothing appears until the PicoCalc next writes something, so press Enter for a fresh prompt, or run `clear` to have the whole screen in step.

The PicoCalc's screen is 53 columns by 40 rows with the default font. The shell and anything else that prints line after line works in a terminal window of any height that is at least 53 columns wide. Programs that place text by row and column, such as `edit`, `page`, `mesh` and `irc`, need a window of at least 53 by 40.

## What works and what does not

- Text works: `print`, `term.write`, cursor positioning, clearing, the 16 terminal colours and the nearest of 216 for any other colour, the line editor with its history and Tab completion, `term.read`, the editor and the pager.
- Graphics drawn with `draw` are not sent. A game shows on the serial console only the text it writes.
- A serial port has no key release, so each character arrives as a key pressed and released at once. Programs that test whether a key is held down (`keys.getState`) do not see serial keys.
- Use the PicoCalc keyboard at `lua>` for [`standby`, `poweroff` and `bootloader`](Getting%20Started.md#standby-and-power-off). The prompt rejects these commands over serial.
- Use the SD card to transfer files.

## Keys

| Typed in the terminal program | Key on the PicoCalc |
|---|---|
| Enter, Backspace, Tab, Esc | the same |
| Arrow keys, Home, End, Insert, Delete, Page Up, Page Down | the same |
| F1 to F10 | the same |
| Ctrl with a letter | Ctrl with that letter |
| Ctrl-C | Break, while a program is running |

Ctrl-C stops a running program as the Break key does, and throws away anything typed ahead of it. While a program is waiting for a key, Ctrl-C reaches it as a key instead: at the shell prompt it gives up the line being typed.

Ctrl-S and Ctrl-Q are the characters XON/XOFF flow control uses, so a terminal program with that flow control turned on keeps them for itself. In the editor, press F1 for help, F2 to save and Esc to quit.

## Pasting

Received characters wait in a 4 KB buffer until a program reads them, so several lines can be pasted at a prompt and each is read in turn. The bridge's RTS and CTS lines are not connected, so the PicoCalc sends XOFF when the buffer is three quarters full and XON when it has emptied to a quarter. With XON/XOFF flow control turned on in the terminal program (`-f x` for picocom) a paste of any length arrives whole. Without it, what does not fit in the buffer is lost.

## Settings

Two entries in `/lua/conf/picolua.conf` change it at startup:

```lua
return {
  serial_console = false,  -- no console on the USB-C serial port
  serial_baud = 921600,    -- its speed, from 1200 to 2000000 (115200 when not set)
}
```

The startup messages printed before `/lua/main.lua` reads the settings go out at 115200 baud. When the settings change the speed, the screen is sent again at the new one.

Call [`sys.serial()`](API.md#serialon-baud) to check the current state and speed, or `sys.serial(on, baud)` to change them.

Text is drawn on the screen at about 19,000 characters a second, and at 115200 baud the port carries 11,520. A program that prints a great deal therefore takes about twice as long as it would with the console off, whether or not anything is connected to the port.

`serial_baud = 921600` removes that slowdown. The cost is on the receiving side: the port holds 32 arriving bytes, which is nearly 3 milliseconds' worth at 115200 baud and a third of a millisecond's at 921600, so anything that keeps interrupts off for longer than that loses pasted characters.

`serial_console = false` removes the slowdown too, and frees GP0 and GP1.

## Testing

`tools/serial/check.sh UF2` works the shell over the port in picocalc-sim; see [tools/README.md](../tools/README.md).
