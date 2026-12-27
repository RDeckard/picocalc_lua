#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "pico/time.h"

#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/clocks.h"
#include "st7789_lcd.pio.h"

#ifdef PICOCALC_QSPI_PSRAM
#include "psram_qspi.h"
#else
#include "psram_spi.h"
#endif

#include "lcd.h"
#include "lcd_lut.h"
#include "default_font.h"
#include "help_font.h"
#include "fs.h"
#ifdef PC_STORAGE
#include "volume.h"
#endif
#include "../pico_fatfs/fatfs/ff.h"

#define LCD_SCK 10
#define LCD_TX  11
#define LCD_RX  12
#define LCD_CS  13
#define LCD_DC  14
#define LCD_RST 15
#define LCD_PIO pio1
#define SERIAL_CLK_DIV 1.f

void(*lcd_draw_ptr) (u16*,int,int,int,int);
void(*lcd_fill_ptr) (u16,int,int,int,int);
void(*lcd_point_ptr) (u16,int,int);
void(*lcd_clear_ptr) (void);

#ifndef PICOCALC_QSPI_PSRAM
psram_spi_inst_t psram_spi;
psram_spi_inst_t* async_spi_inst;
#endif

uint lcd_sm = 0;
uint lcd_offset;

uint8_t* framebuffer;
int framebuffer_mode;
int lcd_current_height;
static int panel_scroll;

uint16_t lcd_tmpbuf[LCD_TMPBUF_SIZE];

static inline void lcd_set_dc_cs(bool dc, bool cs) {
	gpio_put_masked((1u << LCD_DC) | (1u << LCD_CS), !!dc << LCD_DC | !!cs << LCD_CS);
}

static inline void lcd_write_cmd(const uint8_t *cmd, size_t count) {
	st7789_lcd_wait_idle(LCD_PIO, lcd_sm);
	lcd_set_dc_cs(0, 0);
	st7789_lcd_put(LCD_PIO, lcd_sm, *cmd++);
	if (count >= 2) {
		st7789_lcd_wait_idle(LCD_PIO, lcd_sm);
		lcd_set_dc_cs(1, 0);
		for (size_t i = 0; i < count - 1; ++i)
			st7789_lcd_put(LCD_PIO, lcd_sm, *cmd++);
	}
	st7789_lcd_wait_idle(LCD_PIO, lcd_sm);
	lcd_set_dc_cs(0, 1);
}

static inline void lcd_write16(const uint16_t *data, size_t count) {
	uint16_t color;
	for (size_t i = 0; i < count; ++i) {
		color = *data++;
		st7789_lcd_put(LCD_PIO, lcd_sm, color >> 8);
		st7789_lcd_put(LCD_PIO, lcd_sm, color & 0xff);
	}
}

static inline void lcd_initcmd(const uint8_t *init_seq) {
	const uint8_t *cmd = init_seq;
	while (*cmd) {
		lcd_write_cmd(cmd + 2, *cmd);
		sleep_ms(*(cmd + 1) * 5);
		cmd += *cmd + 2;
	}
}

static void lcd_set_region(int x1, int y1, int x2, int y2) {
	lcd_set_dc_cs(0, 0);
	const uint8_t cmd1[] = {0x2A, (x1 >> 8), (x1 & 0xFF), (x2 >> 8), (x2 & 0xFF)};
	const uint8_t cmd2[] = {0x2B, (y1 >> 8), (y1 & 0xFF), (y2 >> 8), (y2 & 0xFF)};
	lcd_write_cmd(cmd1, 5);
	lcd_write_cmd(cmd2, 5);
	uint8_t cmd = 0x2c; // RAMWR
	lcd_write_cmd(&cmd, 1);
	busy_wait_us(1);
	lcd_set_dc_cs(1, 0);
}

void lcd_blank() {
	// Enter Sleep
	uint8_t cmd = 0x10;
	lcd_write_cmd(&cmd, 1);
}

void lcd_unblank() {
	// Exit Sleep
	uint8_t cmd = 0x11;
	lcd_write_cmd(&cmd, 1);
}

void lcd_on() {
	// Display on
	uint8_t cmd = 0x29;
	lcd_write_cmd(&cmd, 1);
}

void lcd_off() {
	// Display off
	uint8_t cmd = 0x28;
	lcd_write_cmd(&cmd, 1);
}

static inline void normalize_coords(int* x, int* y, int* width, int* height) {
	if (*y < 0) { *height += *y; *y = 0; }
	*y %= lcd_current_height;
	*x = (*x < 0 ? 0 : (*x >= LCD_WIDTH ? LCD_WIDTH : *x));
	*width = (*width < 0 ? 0 : (*x + *width >= LCD_WIDTH ? LCD_WIDTH - *x : *width));
	*height = (*height < 0 ? 0 : (*y + *height >= lcd_current_height ? lcd_current_height - *y : *height));
}

static void lcd_direct_draw(u16* pixels, int x, int y, int width, int height) {
	if (y < 0) { pixels -= y * width; height += y; y = 0; }
	// TODO: clip negative X as well
	normalize_coords(&x, &y, &width, &height);
	lcd_set_region(x, y, x + width - 1, y + height - 1);

	lcd_write16(pixels, width * height);

	st7789_lcd_wait_idle(LCD_PIO, lcd_sm);
	lcd_set_dc_cs(0, 1);
}

static void lcd_direct_fill(u16 color, int x, int y, int width, int height) {
	normalize_coords(&x, &y, &width, &height);
	lcd_set_region(x, y, x + width - 1, y + height - 1);
	
	for (size_t i = 0; i < width * height; ++i) {
		st7789_lcd_put(LCD_PIO, lcd_sm, color >> 8);
		st7789_lcd_put(LCD_PIO, lcd_sm, color & 0xff);
	}

	st7789_lcd_wait_idle(LCD_PIO, lcd_sm);
	lcd_set_dc_cs(0, 1);
}

static void lcd_direct_point(u16 color, int x, int y) {
	lcd_direct_fill(color, x, y, 1, 1);
}

static void lcd_direct_clear() {
	lcd_direct_fill(0, 0, 0, LCD_WIDTH, MEM_HEIGHT);
}

// Each row holds at most two ordered, half-open spans. A zero right edge
// means unused. Bound the work and RAM even for very fragmented drawings.
typedef struct { u16 left, right; } Span;
static Span dirty[LCD_HEIGHT][2];
static int dirty_top = LCD_HEIGHT, dirty_bottom;
static bool redraw_all;

static void mark_span(Span *row, Span add) {
	if (!row[0].right) {
		row[0] = add;
		return;
	}

	// Insert by left edge. With three spans, cover the smaller gap.
	Span a = row[0], b = row[1];
	if (add.left < a.left) {
		Span tmp = add;
		add = a;
		a = tmp;
	}
	if (!b.right) {
		b = add;
	} else {
		if (add.left < b.left) {
			Span tmp = add;
			add = b;
			b = tmp;
		}
		if (b.left - a.right < add.left - b.right) {
			if (b.right > a.right) a.right = b.right;
			b = add;
		} else if (add.right > b.right) {
			b.right = add.right;
		}
	}
	// A new window costs 11 command bytes. Up to five extra RGB565
	// pixels cost less, so also join short gaps and overlapping spans.
	if (b.left <= a.right + 5) {
		if (b.right > a.right) a.right = b.right;
		b.right = 0;
	}
	row[0] = a;
	row[1] = b;
}

static void mark_dirty(int x, int y, int width, int height) {
	if (redraw_all || width <= 0 || height <= 0) return;
	if (width == LCD_WIDTH && height == LCD_HEIGHT) {
		redraw_all = true;
		return;
	}
	if (y < dirty_top) dirty_top = y;
	if (y + height > dirty_bottom) dirty_bottom = y + height;
	for (int row = y; row < y + height; ++row)
		mark_span(dirty[row], (Span){x, x + width});
}

static void lcd_psram_draw(u16* pixels, int x, int y, int width, int height) {
	normalize_coords(&x, &y, &width, &height);
	mark_dirty(x, y, width, height);

#ifdef PICOCALC_QSPI_PSRAM
	uint8_t *psram = (uint8_t *)PSRAM_QSPI_BASE;
	for (uint32_t iy = y * LCD_WIDTH; iy < (y + height) * LCD_WIDTH; iy += LCD_WIDTH) {
		memcpy(psram + ((iy + x) << 1), pixels, width << 1);
		pixels += width;
	}
#else
	int remain;
	for (uint32_t iy = y * LCD_WIDTH; iy < (y + height) * LCD_WIDTH; iy += LCD_WIDTH) {
		remain = width;
		for (uint32_t ix = x; ix < (x + width); ix+=10) {
			psram_write(&psram_spi, (iy + ix)<<1, (uint8_t*)pixels, (remain < 10 ? remain<<1 : 20));
			pixels += (remain < 10 ? remain : 10);
			remain -= 10;
		}
	}
#endif
}

static void lcd_psram_fill(u16 color, int x, int y, int width, int height) {
	normalize_coords(&x, &y, &width, &height);
	mark_dirty(x, y, width, height);

#ifdef PICOCALC_QSPI_PSRAM
	/* Fill tmpbuf with the color, then memcpy per row */
	int fill_count = (width < LCD_TMPBUF_SIZE) ? width : LCD_TMPBUF_SIZE;
	for (int i = 0; i < fill_count; i++) lcd_tmpbuf[i] = color;
	uint8_t *psram = (uint8_t *)PSRAM_QSPI_BASE;
	for (uint32_t iy = y * LCD_WIDTH; iy < (y + height) * LCD_WIDTH; iy += LCD_WIDTH) {
		memcpy(psram + ((iy + x) << 1), lcd_tmpbuf, width << 1);
	}
#else
	int remain;
	for (int i = 0; i < 10; i++) lcd_tmpbuf[i] = color;
	for (uint32_t iy = y * LCD_WIDTH; iy < (y + height) * LCD_WIDTH; iy += LCD_WIDTH) {
		remain = width;
		for (uint32_t ix = x; ix < (x + width); ix+=10) {
			psram_write(&psram_spi, (iy + ix)<<1, (uint8_t*)lcd_tmpbuf, (remain < 10 ? remain<<1 : 20));
			remain -= 10;
		}
	}
#endif
}

static void lcd_psram_point(u16 color, int x, int y) {
	if (x >= 0 && y >= 0 && x < LCD_WIDTH && y < LCD_HEIGHT) {
		mark_dirty(x, y, 1, 1);
#ifdef PICOCALC_QSPI_PSRAM
		*(uint16_t *)(PSRAM_QSPI_BASE + ((x + y * LCD_WIDTH) << 1)) = color;
#else
		psram_write16(&psram_spi, (x + y * LCD_WIDTH)<<1, color);
#endif
	}
}

static void lcd_psram_clear() {
	lcd_psram_fill(0, 0, 0, LCD_WIDTH, LCD_HEIGHT);
}

static void lcd_ram_draw(u16* pixels, int x, int y, int width, int height) {
	normalize_coords(&x, &y, &width, &height);
	mark_dirty(x, y, width, height);

	for (uint32_t iy = y * LCD_WIDTH; iy < (y + height) * LCD_WIDTH; iy += LCD_WIDTH) {
		for (uint32_t ix = x; ix < (x + width); ix++) {
			framebuffer[iy+ix] = lcd_to8[*pixels++];
		}
	}
}

static void lcd_ram_fill(u16 color, int x, int y, int width, int height) {
	normalize_coords(&x, &y, &width, &height);
	mark_dirty(x, y, width, height);

	for (uint32_t iy = y * LCD_WIDTH; iy < (y + height) * LCD_WIDTH; iy += LCD_WIDTH) {
		memset(framebuffer + x + iy, lcd_to8[color], width);
	}
}

static void lcd_ram_point(u16 color, int x, int y) {
	if (x >= 0 && y >= 0 && x < LCD_WIDTH && y < LCD_HEIGHT) {
		mark_dirty(x, y, 1, 1);
		framebuffer[x + y * LCD_WIDTH] = lcd_to8[color];
	}
}

static void lcd_ram_clear() {
	redraw_all = true;
	memset(framebuffer, 0, LCD_WIDTH * LCD_HEIGHT);
}

static void lcd_flush_rows(int left, int right, int top, int bottom) {
	int width = right - left;
	lcd_set_region(left, top, right - 1, bottom - 1);

	for (int row = top; row < bottom; ++row) {
		int offset = row * LCD_WIDTH + left;
		if (framebuffer_mode == LCD_BUFFERMODE_RAM) {
			for (int x = 0; x < width; ++x) {
				uint16_t color = lcd_to16[framebuffer[offset + x]];
				st7789_lcd_put(LCD_PIO, lcd_sm, color >> 8);
				st7789_lcd_put(LCD_PIO, lcd_sm, color & 0xff);
			}
		} else {
#ifdef PICOCALC_QSPI_PSRAM
			uint8_t *psram = (uint8_t *)PSRAM_QSPI_BASE;
			memcpy(lcd_tmpbuf, psram + (offset << 1), width << 1);
#else
			// The PIO driver supports up to 20 bytes per read.
			for (int x = 0; x < width; x += 10) {
				int count = width - x < 10 ? width - x : 10;
				psram_read(&psram_spi, (offset + x) << 1, (uint8_t *)(lcd_tmpbuf + x), count << 1);
			}
#endif
			lcd_write16(lcd_tmpbuf, width);
		}
	}
	st7789_lcd_wait_idle(LCD_PIO, lcd_sm);
	lcd_set_dc_cs(0, 1);
}

void lcd_buffer_blit_local(void) {
	if (framebuffer_mode == LCD_BUFFERMODE_DIRECT) return;
	if (redraw_all) {
		lcd_flush_rows(0, LCD_WIDTH, 0, LCD_HEIGHT);
		memset(dirty, 0, sizeof dirty);
		redraw_all = false;
	} else {
		// Adjacent rows with the same span share a single LCD window.
		for (int i = 0; i < 2; ++i) {
			for (int row = dirty_top; row < dirty_bottom;) {
				Span span = dirty[row][i];
				if (!span.right) { ++row; continue; }
				int top = row;
				do {
					dirty[row++][i].right = 0;
				} while (row < dirty_bottom && dirty[row][i].left == span.left &&
				         dirty[row][i].right == span.right);
				lcd_flush_rows(span.left, span.right, top, row);
			}
		}
	}
	dirty_top = LCD_HEIGHT;
	dirty_bottom = 0;
}

void lcd_draw_local(u16* pixels, int x, int y, int width, int height) {
	lcd_draw_ptr(pixels, x, y, width, height);
}

void lcd_fill_local(u16 color, int x, int y, int width, int height) {
	lcd_fill_ptr(color, x, y, width, height);
}

void lcd_point_local(u16 color, int x, int y) {
	lcd_point_ptr(color, x, y);
}

void lcd_clear_local() {
	lcd_clear_ptr();
}

int lcd_get_buffer_mode(void) {
	return framebuffer_mode;
}

bool lcd_buffer_enable_local(int mode) {
	// refused before the RAM buffer is freed, which the drawing functions selected now may be using
	if (mode != LCD_BUFFERMODE_DIRECT && mode != LCD_BUFFERMODE_PSRAM && mode != LCD_BUFFERMODE_RAM) {
		return false;
	}

	if (mode != LCD_BUFFERMODE_RAM) {
		if (framebuffer) {
			free(framebuffer);
			framebuffer = NULL;
		}
	}

	if (mode == LCD_BUFFERMODE_DIRECT) {
		lcd_draw_ptr = &lcd_direct_draw;
		lcd_fill_ptr = &lcd_direct_fill;
		lcd_point_ptr = &lcd_direct_point;
		lcd_clear_ptr = &lcd_direct_clear;
		framebuffer_mode = mode;
		lcd_current_height = MEM_HEIGHT;
		return true;
	} else if (mode == LCD_BUFFERMODE_PSRAM) {
		lcd_draw_ptr = &lcd_psram_draw;
		lcd_fill_ptr = &lcd_psram_fill;
		lcd_point_ptr = &lcd_psram_point;
		lcd_clear_ptr = &lcd_psram_clear;
		framebuffer_mode = mode;
		lcd_current_height = LCD_HEIGHT;
		redraw_all = true;
		return true;
	} else if (mode == LCD_BUFFERMODE_RAM) {
		if (!framebuffer) {
			framebuffer = malloc(LCD_WIDTH * LCD_HEIGHT);
		}
		if (framebuffer) {
			lcd_draw_ptr = &lcd_ram_draw;
			lcd_fill_ptr = &lcd_ram_fill;
			lcd_point_ptr = &lcd_ram_point;
			lcd_clear_ptr = &lcd_ram_clear;
			framebuffer_mode = mode;
			lcd_current_height = LCD_HEIGHT;
			redraw_all = true;
			return true;
		}
	}

	return false;
}

void lcd_scroll_local(int lines) {
	if (lines > 0 && framebuffer_mode != LCD_BUFFERMODE_DIRECT) redraw_all = true;
	if (framebuffer_mode == LCD_BUFFERMODE_PSRAM) {
		// Software scroll for PSRAM mode
		// In buffer mode, 'lines' is the actual pixel delta to scroll (not cumulative)
		if (lines > 0 && lines < LCD_HEIGHT) {
#ifdef PICOCALC_QSPI_PSRAM
			uint8_t *psram = (uint8_t *)PSRAM_QSPI_BASE;
			// Single memmove for the entire block
			memmove(psram,
			        psram + (lines * LCD_WIDTH << 1),
			        (LCD_HEIGHT - lines) * LCD_WIDTH << 1);
			// Clear the bottom rows
			memset(psram + ((LCD_HEIGHT - lines) * LCD_WIDTH << 1),
			       0, lines * LCD_WIDTH << 1);
#else
			// Shift rows up: copy from [lines..319] to [0..319-lines]
			// Read and write row by row to avoid needing large buffer
			for (int y = 0; y < LCD_HEIGHT - lines; y++) {
				// Read row from position y + lines
				for (int x = 0; x < LCD_WIDTH; x += 10) {
					psram_read(&psram_spi, ((x + (y + lines) * LCD_WIDTH) << 1), (uint8_t*)(lcd_tmpbuf + x), 20);
				}
				// Write to position y
				for (int x = 0; x < LCD_WIDTH; x += 10) {
					psram_write(&psram_spi, ((x + y * LCD_WIDTH) << 1), (uint8_t*)(lcd_tmpbuf + x), 20);
				}
			}
			// Clear the bottom rows
			for (int i = 0; i < 10; i++) lcd_tmpbuf[i] = 0;  // Black
			for (int y = LCD_HEIGHT - lines; y < LCD_HEIGHT; y++) {
				for (int x = 0; x < LCD_WIDTH; x += 10) {
					psram_write(&psram_spi, ((x + y * LCD_WIDTH) << 1), (uint8_t*)lcd_tmpbuf, 20);
				}
			}
#endif
		} else if (lines >= LCD_HEIGHT) {
			// Scrolling more than screen height, just clear
			lcd_psram_clear();
		}
	} else if (framebuffer_mode == LCD_BUFFERMODE_RAM) {
		// Software scroll for RAM mode
		// In buffer mode, 'lines' is the actual pixel delta to scroll (not cumulative)
		if (lines > 0 && lines < LCD_HEIGHT) {
			// Shift rows up using memmove
			memmove(framebuffer, framebuffer + lines * LCD_WIDTH,
			        (LCD_HEIGHT - lines) * LCD_WIDTH);
			// Clear bottom rows
			memset(framebuffer + (LCD_HEIGHT - lines) * LCD_WIDTH, 0,
			       lines * LCD_WIDTH);
		} else if (lines >= LCD_HEIGHT) {
			lcd_ram_clear();
		}
	} else {
		// Direct mode: use hardware scroll (cumulative position)
		lines %= MEM_HEIGHT;
		panel_scroll = lines;
		uint8_t cmd[] = {0x37, (lines >> 8), (lines & 0xFF)};
		lcd_write_cmd(cmd, 3);
	}
}

void lcd_setup_scrolling(int top_fixed_lines, int bottom_fixed_lines) {
	int vertical_scrolling_area = LCD_HEIGHT - (top_fixed_lines + bottom_fixed_lines);
	const uint8_t cmd[] = {0x33,
		(top_fixed_lines >> 8), (top_fixed_lines & 0xFF),
		(vertical_scrolling_area >> 8), (vertical_scrolling_area & 0xFF),
		(bottom_fixed_lines >> 8), (bottom_fixed_lines & 0xff)
	};
	lcd_write_cmd(cmd, 7);
}

font_t font = {
	.glyphs = NULL,
	.glyph_width = 0,
	.glyph_height = 0,
	.glyph_colorbuf = NULL
};

// falling back to the built-in font must work with no memory free, so it can
// be drawn from flash and has a glyph buffer of its own
static const u8 default_glyphs[] = DEFAULT_GLYPHS;
static u16 default_colorbuf[DEFAULT_GLYPH_WIDTH * DEFAULT_GLYPH_HEIGHT];

static const u8 help_rows[HELP_COUNT][8];

// Core 0, after the display FIFO has drained. Use the existing line buffer
// and built-in font even if a script changed fonts or exhausted the heap.
// Direct writes preserve both the terminal shadow and the app framebuffer.
void lcd_power_notice(const char *title, const char *advice, const char *back, const char *off) {
    const char *lines[] = {title, advice, back, off};
    const int width = advice ? 304 : 212;
    const int height = advice ? 128 : 44;
    const int first = (height - 16 - (off ? 84 : back ? 56 : advice ? 28 : 0)) / 2;
    const int left = (LCD_WIDTH - width) / 2;
    const int top = (LCD_HEIGHT - height) / 2;
    const u16 base = RGB(12, 24, 42), accent = RGB(120, 224, 240);
    const u16 warn = RGB(255, 202, 92);
    for (int y = 0; y < height; ++y) {
        const int border = y < 2 || y >= height - 2;
        for (int x = 0; x < width; ++x) {
            lcd_tmpbuf[x] = border || x < 2 || x >= width - 2 ? accent : base;
        }
        if (y >= first) {
            const int row = (y - first) / 28;
            const int scan = ((y - first) % 28) / 2;
            if (scan < DEFAULT_GLYPH_HEIGHT && row < 4 && lines[row]) {
                const char *text = lines[row];
                int x = (width - (int)strlen(text) * DEFAULT_GLYPH_WIDTH * 2) / 2;
                const u16 ink = row == 3 || (!row && back) ? warn : 0xffff;
                while (*text && x >= 0 && x + DEFAULT_GLYPH_WIDTH * 2 <= width) {
                    u8 c = *text++;
                    const u8 bits = help_cell(c) ? help_rows[c - HELP_FIRST][scan] :
                        default_glyphs[c * DEFAULT_GLYPH_HEIGHT + scan];
                    for (int bit = 0; bit < DEFAULT_GLYPH_WIDTH; ++bit, x += 2)
                        if (bits & (0x80 >> bit)) lcd_tmpbuf[x] = lcd_tmpbuf[x + 1] = ink;
                }
            }
        }
        int offset = framebuffer_mode == LCD_BUFFERMODE_DIRECT ? panel_scroll : 0;
        lcd_direct_draw(lcd_tmpbuf, left, (top + y + offset) % lcd_current_height, width, 1);
    }
}

void lcd_restore_buffer(void) {
    if (framebuffer_mode != LCD_BUFFERMODE_DIRECT)
        lcd_flush_rows(8, LCD_WIDTH - 8, 96, LCD_HEIGHT - 96);
}

int lcd_load_font(const char* filename) {
	if (font.glyphs && font.glyphs != default_glyphs) free(font.glyphs);
	font.glyphs = NULL;
	if (font.glyph_colorbuf && font.glyph_colorbuf != default_colorbuf) free(font.glyph_colorbuf);
	font.glyph_colorbuf = NULL;
	if (font.font_file) { free(font.font_file); font.font_file = NULL; }

	if (!filename || filename[0] == '\0') {
		font.glyphs = (u8*)default_glyphs;
		font.glyph_colorbuf = default_colorbuf;
		font.glyph_count = 256;
		font.glyph_width = DEFAULT_GLYPH_WIDTH;
		font.glyph_height = DEFAULT_GLYPH_HEIGHT;
		font.firstcode = 0;
	} else {
		FRESULT res;
		FIL fp;
		// the file's length in two bytes, then the glyph count, first code, glyph width, glyph
		// height and bytes in a glyph
		uint8_t header[7];
		UINT got = 0;
		res = f_open(&fp, filename, FA_READ);
		if (res != FR_OK) { lcd_load_font(NULL); return res; }
		res = f_read(&fp, header, sizeof(header), &got);
		if (res != FR_OK) { f_close(&fp); lcd_load_font(NULL); return res; }

		uint8_t count = header[2], width = header[4], height = header[5], bytesize = header[6];
		// with other values the terminal would divide by zero or draw from past the glyphs
		if (got != sizeof(header) || count == 0 || width == 0 || height == 0
				|| bytesize != (width / 8 + (width % 8 != 0)) * height) {
			f_close(&fp);
			lcd_load_font(NULL);
			return FR_INVALID_OBJECT;
		}

		font.glyphs = malloc(count * bytesize);
		font.glyph_colorbuf = malloc(height * width * sizeof(u16));
		if (!font.glyphs || !font.glyph_colorbuf) { f_close(&fp); lcd_load_font(NULL); return FR_NOT_ENOUGH_CORE; }
		res = f_read(&fp, font.glyphs, count * bytesize, &got);
		f_close(&fp);
		if (res != FR_OK) { lcd_load_font(NULL); return res; }
		if (got != (UINT)count * bytesize) { lcd_load_font(NULL); return FR_INVALID_OBJECT; }

		font.glyph_count = count;
		font.firstcode = header[3];
		font.glyph_width = width;
		font.glyph_height = height;
		font.font_file = strdup(filename);
	}

	font.bytewidth = font.glyph_width/8 + (font.glyph_width % 8 != 0);
	font.term_width = LCD_WIDTH / font.glyph_width;
	font.term_height = LCD_HEIGHT / font.glyph_height;
	return FR_OK;
}

// An extended glyph number travels in the same FIFO word as an ordinary
// character. A late draw cannot inherit the next screen's character set.
static const u8 help_rows[][8] = {
    {0x40, 0x20, 0x70, 0x08, 0x78, 0x88, 0x78, 0x00}, // à
    {0x40, 0x20, 0x70, 0x88, 0xf8, 0x80, 0x70, 0x00}, // è
    {0x40, 0x20, 0x88, 0x88, 0x88, 0x98, 0x68, 0x00}, // ù
    {0x40, 0x20, 0x70, 0x88, 0xf8, 0x88, 0x88, 0x00}, // À
    {0x40, 0x20, 0xf8, 0x80, 0xf0, 0x80, 0xf8, 0x00}, // È
    {0x40, 0x20, 0x88, 0x88, 0x88, 0x88, 0x70, 0x00}, // Ù
    {0x10, 0x20, 0x70, 0x88, 0xf8, 0x80, 0x70, 0x00}, // é
    {0x10, 0x20, 0xf8, 0x80, 0xf0, 0x80, 0xf8, 0x00}, // É
    {0x20, 0x50, 0x70, 0x08, 0x78, 0x88, 0x78, 0x00}, // â
    {0x20, 0x50, 0x70, 0x88, 0xf8, 0x80, 0x70, 0x00}, // ê
    {0x20, 0x50, 0x20, 0x60, 0x20, 0x20, 0x70, 0x00}, // î
    {0x20, 0x50, 0x70, 0x88, 0x88, 0x88, 0x70, 0x00}, // ô
    {0x20, 0x50, 0x88, 0x88, 0x88, 0x98, 0x68, 0x00}, // û
    {0x20, 0x50, 0x70, 0x88, 0xf8, 0x88, 0x88, 0x00}, // Â
    {0x20, 0x50, 0xf8, 0x80, 0xf0, 0x80, 0xf8, 0x00}, // Ê
    {0x20, 0x50, 0x70, 0x20, 0x20, 0x20, 0x70, 0x00}, // Î
    {0x20, 0x50, 0x70, 0x88, 0x88, 0x88, 0x70, 0x00}, // Ô
    {0x20, 0x50, 0x88, 0x88, 0x88, 0x88, 0x70, 0x00}, // Û
    {0x50, 0x00, 0x70, 0x08, 0x78, 0x88, 0x78, 0x00}, // ä
    {0x50, 0x00, 0x70, 0x88, 0xf8, 0x80, 0x70, 0x00}, // ë
    {0x50, 0x00, 0x20, 0x60, 0x20, 0x20, 0x70, 0x00}, // ï
    {0x50, 0x00, 0x70, 0x88, 0x88, 0x88, 0x70, 0x00}, // ö
    {0x50, 0x00, 0x88, 0x88, 0x88, 0x98, 0x68, 0x00}, // ü
    {0x50, 0x00, 0x88, 0x88, 0x78, 0x08, 0x70, 0x00}, // ÿ
    {0x50, 0x00, 0x70, 0x88, 0xf8, 0x88, 0x88, 0x00}, // Ä
    {0x50, 0x00, 0xf8, 0x80, 0xf0, 0x80, 0xf8, 0x00}, // Ë
    {0x50, 0x00, 0x70, 0x20, 0x20, 0x20, 0x70, 0x00}, // Ï
    {0x50, 0x00, 0x70, 0x88, 0x88, 0x88, 0x70, 0x00}, // Ö
    {0x50, 0x00, 0x88, 0x88, 0x88, 0x88, 0x70, 0x00}, // Ü
    {0x50, 0x00, 0x88, 0x50, 0x20, 0x20, 0x20, 0x00}, // Ÿ
    {0x00, 0x00, 0x70, 0x80, 0x80, 0x88, 0x70, 0x20}, // ç
    {0x70, 0x88, 0x80, 0x80, 0x80, 0x88, 0x70, 0x20}, // Ç
    {0x00, 0x00, 0x50, 0xa8, 0xb8, 0xa0, 0x58, 0x00}, // œ
    {0x78, 0xa0, 0xa0, 0xb8, 0xa0, 0xa0, 0x78, 0x00}, // Œ
    {0x00, 0x00, 0xd0, 0x28, 0xf8, 0xa0, 0x58, 0x00}, // æ
    {0x78, 0xa0, 0xa0, 0xf8, 0xa0, 0xa0, 0xb8, 0x00}, // Æ
    {0x00, 0x00, 0x48, 0x90, 0x48, 0x00, 0x00, 0x00}, // «
    {0x00, 0x00, 0x90, 0x48, 0x90, 0x00, 0x00, 0x00}, // »
};
_Static_assert(sizeof help_rows == HELP_COUNT * 8 && sizeof HELP_ASCII == HELP_COUNT + 1,
               "Keep help glyphs and their fallback in sync");

void lcd_draw_char_local(int x, int y, u16 fg, u16 bg, unsigned c) {
    const u8 *bits = NULL;
    if (c >= 256 && c < 256 + HELP_COUNT) {
        if (font.glyphs == default_glyphs) bits = help_rows[c - 256];
        c = HELP_ASCII[c - 256];
    }
	// a character the font has no glyph for is drawn as the font's first
	int index = (u8)c - (u8)font.firstcode;
	if (index < 0 || index >= font.glyph_count) index = 0;
	if (!bits) bits = font.glyphs + index * font.bytewidth * font.glyph_height;
	for (int j = 0; j < font.glyph_height; j++) {
		for (int i = 0; i < font.glyph_width; i++) {
			int mask = (1 << (7 - i%8));
			font.glyph_colorbuf[i + j * font.glyph_width] = (bits[i / 8] & mask) ? fg : bg;
		}
		bits += font.bytewidth;
	}

	lcd_draw(font.glyph_colorbuf, x, y, font.glyph_width, font.glyph_height);
}

void lcd_draw_text_local(int x, int y, u16 fg, u16 bg, const char* text, size_t len, u8 align) {
	//if (y <= -font.glyph_height || y >= HEIGHT) return;
	if (align == LCD_ALIGN_CENTER) x -= len * font.glyph_width / 2;
	else if (align == LCD_ALIGN_RIGHT) x -= len * font.glyph_width;
	for (int i = 0; i < len; i++) {
		lcd_draw_char(x, y, fg, bg, *text);
		x += font.glyph_width;
		if (x > LCD_WIDTH) return;
		text ++;
	}
}

void lcd_printf(int x, int y, u16 fg, u16 bg, const char* format, ...) {
	char buffer[512];
	va_list list;
	va_start(list, format);
	int result = vsnprintf(buffer, 512, format, list);
	if (result > -1) {
		lcd_draw_text(x, y, fg, bg, buffer, result, LCD_ALIGN_LEFT);
	}
}

static const uint8_t st7789_init_seq[] = {
	// Positive Gamma Control
	16, 0, 0xE0, 0x00, 0x03, 0x09, 0x08, 0x16, 0x0A, 0x3F, 0x78, 0x4C, 0x09, 0x0A, 0x08, 0x16, 0x1A, 0x0F,
	// Negative Gamma Control
	16, 0, 0xE1, 0x00, 0x16, 0x19, 0x03, 0x0F, 0x05, 0x32, 0x45, 0x46, 0x04, 0x0E, 0x0D, 0x35, 0x37, 0x0F,
	// Power Control 1
	3, 0, 0xC0, 0x17, 0x15,
	// Power Control 2
	2, 0, 0xC1, 0x41,
	// VCOM Control
	4, 0, 0xC5, 0x00, 0x12, 0x80,
	// Memory Access Control (0x48=BGR, 0x40=RGB)
	2, 0, 0x36, 0x48,
	// Pixel Interface Format  16 bit colour for SPI
	2, 0, 0x3A, 0x55,
	// Interface Mode Control
	2, 0, 0xB0, 0x00,
	// 60Hz
	3, 0, 0xB1, 0xD0, 0x11,
	// Invert colors on
	1, 0, 0x21,
	// Display Inversion Control
	2, 0, 0xB4, 0x02,
	// Display Function Control
	4, 0, 0xB6, 0x02, 0x02, 0x3B,
	// Entry Mode Set
	2, 0, 0xB7, 0xC6,
	2, 0, 0xE9, 0x00,
	// Adjust Control 3
	5, 0, 0xF7, 0xA9, 0x51, 0x2C, 0x82,
	// Exit Sleep
	1, 0, 0x11,
	// Terminate list
	0
};

void lcd_reset_pio() {
	int cpu_khz = frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS);
	float clkdiv = 1.f;
	if (cpu_khz > 200000) {
		clkdiv = 1.5f;
	}
	st7789_lcd_program_init(LCD_PIO, lcd_sm, lcd_offset, LCD_TX, LCD_SCK, clkdiv);
#ifndef PICOCALC_QSPI_PSRAM
	psram_spi = psram_spi_init_clkdiv(pio0, 0, clkdiv, true);
#endif
}

void lcd_init() {
	// Init GPIO
	gpio_init(LCD_SCK);
	gpio_init(LCD_TX);
	//gpio_init(LCD_RX);
	gpio_init(LCD_CS);
	gpio_init(LCD_DC);
	gpio_init(LCD_RST);

	gpio_set_dir(LCD_SCK, GPIO_OUT);
	gpio_set_dir(LCD_TX, GPIO_OUT);
	//gpio_set_dir(LCD_RX, GPIO_IN);
	gpio_set_dir(LCD_CS, GPIO_OUT);
	gpio_set_dir(LCD_DC, GPIO_OUT);
	gpio_set_dir(LCD_RST, GPIO_OUT);

	// Init PIO
	lcd_offset = pio_add_program(LCD_PIO, &st7789_lcd_program);
	lcd_reset_pio();
#ifdef PICOCALC_QSPI_PSRAM
	psram_qspi_init();
#endif

	lcd_set_dc_cs(0, 1);
	gpio_put(LCD_RST, 1);

	// Reset controller
	gpio_put(LCD_RST, 0);
	busy_wait_us(20); // 20µs reset pulse (10µs minimum)
	gpio_put(LCD_RST, 1);
	busy_wait_us(120000); // 5ms required after reset, but 120ms needed before sleep out command

	// Setup LCD
	lcd_initcmd(st7789_init_seq);
	lcd_set_dc_cs(0, 1);

	lcd_buffer_enable(0);

	lcd_load_font(NULL);

	lcd_clear();
	lcd_on();
}

// Screenshot - save framebuffer to BMP file
// Returns: 0 success, -1 wrong mode, -2 file error, -3 write error
int lcd_screenshot(const char* filename) {
	if (framebuffer_mode == LCD_BUFFERMODE_DIRECT) {
		return -1;  // No readable framebuffer in direct mode
	}

	FIL file;
	FRESULT res;
	UINT bw;

	res = f_open(&file, filename, FA_CREATE_ALWAYS | FA_WRITE);
	if (res != FR_OK) {
		return -2;
	}

	// BMP file header (14 bytes)
	uint8_t bmp_header[14] = {
		'B', 'M',           // Signature
		0x42, 0x20, 0x03, 0x00,  // File size: 66 + 204800 = 204866 (0x00032042)
		0x00, 0x00,         // Reserved
		0x00, 0x00,         // Reserved
		0x42, 0x00, 0x00, 0x00   // Pixel data offset: 66 (0x42)
	};

	// BMP info header (40 bytes)
	uint8_t bmp_info[40] = {
		0x28, 0x00, 0x00, 0x00,  // Info header size: 40
		0x40, 0x01, 0x00, 0x00,  // Width: 320 (0x140)
		0x40, 0x01, 0x00, 0x00,  // Height: 320 (positive = bottom-up)
		0x01, 0x00,              // Planes: 1
		0x10, 0x00,              // Bits per pixel: 16
		0x03, 0x00, 0x00, 0x00,  // Compression: 3 (BI_BITFIELDS)
		0x00, 0x20, 0x03, 0x00,  // Image size: 204800 (0x00032000)
		0x00, 0x00, 0x00, 0x00,  // X pixels per meter
		0x00, 0x00, 0x00, 0x00,  // Y pixels per meter
		0x00, 0x00, 0x00, 0x00,  // Colors used
		0x00, 0x00, 0x00, 0x00   // Important colors
	};

	// RGB565 color masks (12 bytes)
	uint8_t color_masks[12] = {
		0x00, 0xF8, 0x00, 0x00,  // Red mask: 0xF800
		0xE0, 0x07, 0x00, 0x00,  // Green mask: 0x07E0
		0x1F, 0x00, 0x00, 0x00   // Blue mask: 0x001F
	};

	// Write headers
	res = f_write(&file, bmp_header, 14, &bw);
	if (res != FR_OK || bw != 14) { f_close(&file); return -3; }

	res = f_write(&file, bmp_info, 40, &bw);
	if (res != FR_OK || bw != 40) { f_close(&file); return -3; }

	res = f_write(&file, color_masks, 12, &bw);
	if (res != FR_OK || bw != 12) { f_close(&file); return -3; }

	// Write pixel data row by row, bottom to top (BMP format)
	uint16_t row_buf[LCD_WIDTH];

	for (int y = LCD_HEIGHT - 1; y >= 0; y--) {
		if (framebuffer_mode == LCD_BUFFERMODE_PSRAM) {
#ifdef PICOCALC_QSPI_PSRAM
			memcpy(row_buf, (uint8_t *)PSRAM_QSPI_BASE + ((y * LCD_WIDTH) << 1), LCD_WIDTH * 2);
#else
			// Read row from PSRAM (10 pixels at a time like existing code)
			for (int x = 0; x < LCD_WIDTH; x += 10) {
				psram_read(&psram_spi, (x + y * LCD_WIDTH) << 1, (uint8_t*)(row_buf + x), 20);
			}
#endif
		} else if (framebuffer_mode == LCD_BUFFERMODE_RAM) {
			// Convert 8-bit indexed to 16-bit RGB565
			for (int x = 0; x < LCD_WIDTH; x++) {
				row_buf[x] = lcd_to16[framebuffer[x + y * LCD_WIDTH]];
			}
		}

		res = f_write(&file, row_buf, LCD_WIDTH * 2, &bw);
		if (res != FR_OK || bw != LCD_WIDTH * 2) {
			f_close(&file);
			return -3;
		}
	}

	f_close(&file);
	return 0;
}

#define SCREENSHOT_DIR "lua/screenshots"

// Take screenshot with auto-generated filename (screen001.bmp, screen002.bmp, ...) in SCREENSHOT_DIR
// Writes the chosen path into out_path (up to out_path_size bytes).
// Returns: 0 success, -1 wrong mode, -2 file error, -3 write error, -4 no free filename
int lcd_screenshot_auto(char* out_path, size_t out_path_size) {
	FILINFO finfo;
	// the card files make this directory at startup, but the key also works on a card without them
	f_mkdir("lua");
	f_mkdir(SCREENSHOT_DIR);
	for (int i = 1; i <= 999; i++) {
		snprintf(out_path, out_path_size, SCREENSHOT_DIR "/screen%03d.bmp", i);
		if (f_stat(out_path, &finfo) != FR_OK) {
			// File doesn't exist — use this name
			return lcd_screenshot(out_path);
		}
	}
	out_path[0] = '\0';
	return -4; // all 999 slots full
}

// Display BMP file directly to screen at position (x, y)
// Streams row-by-row for minimal memory usage (~2KB)
// Supports 16-bit RGB565, 24-bit BGR, and 32-bit BGRA formats
// Returns: 0 success, -1 file error, -2 invalid format, -3 read error
int lcd_show_bmp(const char* filename, int x, int y) {
	FIL file;
	FRESULT res;
	UINT br;

	// BMP headers
	uint8_t file_header[14];
	uint8_t info_header[40];

	res = f_open(&file, filename, FA_READ);
	if (res != FR_OK) return -1;

	// Read file header (14 bytes)
	res = f_read(&file, file_header, 14, &br);
	if (res != FR_OK || br != 14) { f_close(&file); return -3; }

	// Check BMP signature
	if (file_header[0] != 'B' || file_header[1] != 'M') {
		f_close(&file);
		return -2;
	}

	// Read info header (40 bytes)
	res = f_read(&file, info_header, 40, &br);
	if (res != FR_OK || br != 40) { f_close(&file); return -3; }

	// Parse header fields
	uint32_t data_offset = file_header[10] | (file_header[11] << 8) |
	                       (file_header[12] << 16) | (file_header[13] << 24);
	int32_t width = info_header[4] | (info_header[5] << 8) |
	                (info_header[6] << 16) | (info_header[7] << 24);
	int32_t height = info_header[8] | (info_header[9] << 8) |
	                 (info_header[10] << 16) | (info_header[11] << 24);
	uint16_t bit_depth = info_header[14] | (info_header[15] << 8);
	uint32_t compression = info_header[16] | (info_header[17] << 8) |
	                       (info_header[18] << 16) | (info_header[19] << 24);

	// Validate bit depth (16, 24, or 32)
	if (bit_depth != 16 && bit_depth != 24 && bit_depth != 32) {
		f_close(&file);
		return -2;
	}

	// For 16-bit, verify it's RGB565 (compression = BI_BITFIELDS = 3)
	int is_rgb565 = 0;
	if (bit_depth == 16) {
		if (compression == 3) {
			// Read color masks to verify RGB565
			uint32_t r_mask, g_mask, b_mask;
			res = f_read(&file, &r_mask, 4, &br);
			res = f_read(&file, &g_mask, 4, &br);
			res = f_read(&file, &b_mask, 4, &br);
			if (r_mask == 0xF800 && g_mask == 0x07E0 && b_mask == 0x001F) {
				is_rgb565 = 1;
			} else {
				f_close(&file);
				return -2;  // Unsupported 16-bit format
			}
		} else {
			f_close(&file);
			return -2;  // 16-bit without bitfields not supported
		}
	}

	// Handle negative height (top-down BMP)
	int top_down = (height < 0);
	if (top_down) height = -height;

	// Calculate row size with padding (rows are padded to 4-byte boundaries)
	int bytes_per_pixel = bit_depth / 8;
	int row_size = ((width * bytes_per_pixel) + 3) & ~3;

	// Allocate row buffer for reading (max 32-bit = 4 bytes per pixel)
	uint8_t* read_buf = malloc(row_size);
	if (!read_buf) { f_close(&file); return -3; }

	// Allocate RGB565 output buffer for one row
	uint16_t* row_buf = malloc(width * 2);
	if (!row_buf) { free(read_buf); f_close(&file); return -3; }

	// walk the screen top to bottom; bottom-up files store that row last
	for (int i = 0; i < height; i++) {
		int row = top_down ? i : height - 1 - i;
		int screen_y = y + i;

		// Skip rows outside screen
		if (screen_y < 0 || screen_y >= lcd_current_height) continue;

		// Seek to row in file
		uint32_t row_offset = data_offset + (uint32_t)row * row_size;
		res = f_lseek(&file, row_offset);
		if (res != FR_OK) { free(read_buf); free(row_buf); f_close(&file); return -3; }

		// Read row data
		res = f_read(&file, read_buf, row_size, &br);
		if (res != FR_OK || br != row_size) {
			free(read_buf); free(row_buf); f_close(&file);
			return -3;
		}

		// Convert to RGB565 if needed
		if (bit_depth == 16 && is_rgb565) {
			// Already RGB565, just copy
			memcpy(row_buf, read_buf, width * 2);
		} else if (bit_depth == 24) {
			// Convert BGR to RGB565
			for (int px = 0; px < width; px++) {
				uint8_t b = read_buf[px * 3];
				uint8_t g = read_buf[px * 3 + 1];
				uint8_t r = read_buf[px * 3 + 2];
				row_buf[px] = RGB(r, g, b);
			}
		} else if (bit_depth == 32) {
			// Convert BGRA to RGB565 (ignore alpha)
			for (int px = 0; px < width; px++) {
				uint8_t b = read_buf[px * 4];
				uint8_t g = read_buf[px * 4 + 1];
				uint8_t r = read_buf[px * 4 + 2];
				row_buf[px] = RGB(r, g, b);
			}
		}

		// Calculate how many pixels to draw (clip to screen width)
		int draw_x = x;
		int draw_width = width;
		int src_offset = 0;

		if (draw_x < 0) {
			src_offset = -draw_x;
			draw_width += draw_x;
			draw_x = 0;
		}
		if (draw_x + draw_width > LCD_WIDTH) {
			draw_width = LCD_WIDTH - draw_x;
		}

		if (draw_width > 0) {
			lcd_draw(row_buf + src_offset, draw_x, screen_y, draw_width, 1);
		}
	}

	free(read_buf);
	free(row_buf);
	f_close(&file);
	return 0;
}

int lcd_fifo_receiver(uint32_t message) {
	uint32_t x, y, fg, bg, width, height, c;
	char* text;

	switch (message) {
		case FIFO_LCD_POINT:
			fg = multicore_fifo_pop_blocking_inline();
			x = multicore_fifo_pop_blocking_inline();
			y = multicore_fifo_pop_blocking_inline();
			lcd_point_local((u16)fg, (int)x, (int)y);
			return 1;

		case FIFO_LCD_DRAW:
			fg = multicore_fifo_pop_blocking_inline();
			x = multicore_fifo_pop_blocking_inline();
			y = multicore_fifo_pop_blocking_inline();
			width = multicore_fifo_pop_blocking_inline();
			height = multicore_fifo_pop_blocking_inline();
			lcd_draw_local((u16*)fg, (int)x, (int)y, (int)width, (int)height);
			return 1;

		case FIFO_LCD_FILL:
			fg = multicore_fifo_pop_blocking_inline();
			x = multicore_fifo_pop_blocking_inline();
			y = multicore_fifo_pop_blocking_inline();
			width = multicore_fifo_pop_blocking_inline();
			height = multicore_fifo_pop_blocking_inline();
			lcd_fill_local((u16)fg, (int)x, (int)y, (int)width, (int)height);
			return 1;

		case FIFO_LCD_CLEAR:
			lcd_clear_local();
			return 1;

		case FIFO_LCD_BUFEN:
			x = multicore_fifo_pop_blocking_inline();
			multicore_fifo_push_blocking_inline((uint32_t)lcd_buffer_enable_local((int)x));
			return 1;

		case FIFO_LCD_BUFBLIT:
			lcd_buffer_blit_local();
			return 1;

		case FIFO_LCD_CHAR:
			x = multicore_fifo_pop_blocking_inline();
			y = multicore_fifo_pop_blocking_inline();
			fg = multicore_fifo_pop_blocking_inline();
			bg = multicore_fifo_pop_blocking_inline();
			c = multicore_fifo_pop_blocking_inline();
			lcd_draw_char_local((int)x, (int)y, (u16)fg, (u16)bg, c);
			return 1;

		case FIFO_LCD_TEXT:
			x = multicore_fifo_pop_blocking_inline();
			y = multicore_fifo_pop_blocking_inline();
			fg = multicore_fifo_pop_blocking_inline();
			bg = multicore_fifo_pop_blocking_inline();
			c = multicore_fifo_pop_blocking_inline();
			width = multicore_fifo_pop_string(&text);
			lcd_draw_text_local((int)x, (int)y, (u16)fg, (u16)bg, text, width, (u8)c);
			free(text);
			return 1;

		case FIFO_LCD_SCROLL:
			height = multicore_fifo_pop_blocking_inline();
			lcd_scroll_local((int)height);
			return 1;

		default:
			return 0;
	}
}
