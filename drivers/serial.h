#pragma once

#include <stdbool.h>
#include "types.h"

// The console on the PicoCalc's USB-C port, which is a USB-serial bridge on UART0: what the
// terminal draws is also sent there, and what arrives there is read as keys.

#define SERIAL_BAUD_DEFAULT 115200
#define SERIAL_BAUD_MIN 1200
#define SERIAL_BAUD_MAX 2000000

void serial_init(void);
// false, with nothing changed, when the port cannot run at that speed
bool serial_set(bool enabled, unsigned baud);
bool serial_on(void);
unsigned serial_baud(void);

// output, in rows and columns of the terminal's own screen counted from 0
void serial_cell(int col, int row, u16 fg, u16 bg, char c);
void serial_skip(int col, int row, u16 bg, char c);
void serial_erase(int col, int row, u16 bg);
void serial_scroll(int rows, int height);
void serial_clear(void);
void serial_cursor(int col, int row);
void serial_show_cursor(bool shown);

// the next byte received, or -1
int serial_getc(void);
bool serial_rx_ready(void);
// true once after a Ctrl-C that arrived while no program was waiting for a key
bool serial_interrupted(void);
void serial_ctrl_c_is_key(bool is_key);
void serial_poll(void);
