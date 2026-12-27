#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "types.h"

#define ANSI_STACK_SIZE 16

#define DEFAULT_FG 15
#define DEFAULT_BG 0

#define HISTORY_MAX 32
typedef struct {
	char* buffer[HISTORY_MAX];
	int current;
} history_t;

#define CURSOR_BLINK_MS 300

void stdio_picocalc_init();
void stdio_picocalc_deinit();
void stdio_picocalc_out_chars(const char *buf, int length);
// the entry of the 16 colour palette that a colour is, or -1, and the colour of an entry
int term_palette_index(u16 colour);
u16 term_palette_colour(int index);
// sends the whole screen to the serial terminal again
void term_serial_repaint();
extern bool term_help_active, term_ui_active;
void term_clear();
bool term_redraw();
void term_erase_line(int y);
void term_erase_current_line();
int term_get_width();
int term_get_height();
int term_get_x();
int term_get_y();
void term_set_pos(int x, int y);
u16 term_get_fg();
u16 term_get_bg();
void term_set_fg(u16 color);
void term_set_bg(u16 color);
bool term_get_blinking_cursor();
void term_set_blinking_cursor(bool enabled);
void term_cursor_service();
void term_blit(const char* text, const char* fg, const char* bg);
enum { PROMPT_LIST = 1u << 3, PROMPT_RUN = 1u << 5 };
// Supply a bit per unavailable function key (bit 1 = F1). The optional
// callback checks for a card change without accessing the filesystem.
void term_prompt_keys(unsigned disabled, bool (*changed)(void));
// With prompt history, a negative result requests that built-in F-key.
int term_readline(const char* prompt, char* buffer, int max_length, history_t* history);
