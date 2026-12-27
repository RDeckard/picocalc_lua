#include <stdio.h>

#include "pico/stdlib.h"
#include "pico/sync.h"
#include "hardware/uart.h"
#include "hardware/irq.h"

#include "serial.h"
#include "term.h"
#include "help_font.h"

#define SERIAL_UART  uart0
#define SERIAL_TX    0
#define SERIAL_RX    1

#define XON     0x11
#define XOFF    0x13
#define CTRL_C  0x03

// the bridge's RTS and CTS lines are not wired, so the far end is paused with XOFF at RX_STOP and resumed with XON at RX_START
#define RX_SIZE   4096
#define RX_STOP   (RX_SIZE * 3 / 4)
#define RX_START  (RX_SIZE / 4)

static bool enabled;
static bool port_ready;
static unsigned baud = SERIAL_BAUD_DEFAULT;

static char rx_buf[RX_SIZE];
static volatile uint32_t rx_head;  // written only by the interrupt
static volatile uint32_t rx_tail;  // written only by the reader
static volatile uint32_t rx_discard_to;
static volatile bool rx_discard;
static volatile bool rx_hold;      // whether the far end should be paused
static volatile bool rx_held;      // what it was last told
static volatile bool interrupted;
static volatile bool ctrl_c_is_key;

// both cores write to the port: the Lua core what the terminal draws, the other XON and XOFF
static critical_section_t tx_lock;

// where the far end's cursor is, and the colours and cursor state it was last given
static int ucol, urow;
static int ufg, ubg;
static bool ucursor;
// how many cells from the cursor on are known to hold spaces in the current background colour
static int spaces_ahead;
// stepping over up to this many of them by sending the spaces takes no more bytes than moving the cursor
#define SPACES_MAX 4

static void flow_service(void) {
	if (rx_hold == rx_held) return;
	critical_section_enter_blocking(&tx_lock);
	bool hold = rx_hold;
	if (hold != rx_held && uart_is_writable(SERIAL_UART)) {
		uart_get_hw(SERIAL_UART)->dr = hold ? XOFF : XON;
		rx_held = hold;
	}
	critical_section_exit(&tx_lock);
}

static void serial_irq(void) {
	uart_hw_t *hw = uart_get_hw(SERIAL_UART);
	while (!(hw->fr & UART_UARTFR_RXFE_BITS)) {
		uint32_t dr = hw->dr;
		// noise, such as a cable being plugged in
		if (dr & (UART_UARTDR_FE_BITS | UART_UARTDR_BE_BITS)) continue;
		char c = (char)dr;
		if (c == CTRL_C && !ctrl_c_is_key) {
			// as a terminal does, the interrupt also throws away what was typed ahead of it
			rx_discard_to = rx_head;
			rx_discard = true;
			interrupted = true;
			continue;
		}
		if (rx_head - rx_tail < RX_SIZE) {
			rx_buf[rx_head & (RX_SIZE - 1)] = c;
			rx_head++;
		}
	}
	if (rx_head - rx_tail >= RX_STOP) rx_hold = true;
	flow_service();
}

int serial_getc(void) {
	if (!enabled) return -1;
	if (rx_discard) {
		rx_tail = rx_discard_to;
		rx_discard = false;
	}
	int c = -1;
	if (rx_tail != rx_head) {
		c = (unsigned char)rx_buf[rx_tail & (RX_SIZE - 1)];
		rx_tail++;
	}
	if (rx_hold && rx_head - rx_tail <= RX_START) rx_hold = false;
	flow_service();
	return c;
}

bool serial_rx_ready(void) {
	return enabled && !rx_discard && rx_tail != rx_head;
}

bool serial_interrupted(void) {
	bool was = interrupted;
	interrupted = false;
	return was;
}

void serial_ctrl_c_is_key(bool is_key) {
	ctrl_c_is_key = is_key;
}

// called every few milliseconds, so that an XON or XOFF the port had no room for is still sent
void serial_poll(void) {
	if (enabled) flow_service();
}

static void put_char(char c) {
	flow_service();
	while (true) {
		critical_section_enter_blocking(&tx_lock);
		bool room = uart_is_writable(SERIAL_UART);
		if (room) uart_get_hw(SERIAL_UART)->dr = c;
		critical_section_exit(&tx_lock);
		if (room) return;
		tight_loop_contents();
	}
}

static void put(const char *s) {
	while (*s) put_char(*s++);
}

static void put_number(const char *format, int n) {
	char buf[16];
	snprintf(buf, sizeof(buf), format, n);
	put(buf);
}

// The terminal's white on black is sent as the far end's own default colours, so that a terminal
// program set to dark text on a light background stays readable.
static void put_colour(bool background, u16 colour) {
	int base = background ? 40 : 30;
	int index = term_palette_index(colour);
	if (index == (background ? DEFAULT_BG : DEFAULT_FG)) {
		put_number("\x1b[%dm", base + 9);
	} else if (index >= 0) {
		put_number("\x1b[%dm", index < 8 ? base + index : base + 60 + index - 8);
	} else {
		// any other colour is the nearest of the 216 that every terminal program has
		int r = (colour >> 11) << 3, g = ((colour >> 5) & 0x3f) << 2, b = (colour & 0x1f) << 3;
		int level[3] = {r, g, b};
		for (int i = 0; i < 3; i++) level[i] = level[i] < 48 ? 0 : level[i] < 115 ? 1 : (level[i] - 35) / 40;
		put_number(background ? "\x1b[48;5;%dm" : "\x1b[38;5;%dm", 16 + 36 * level[0] + 6 * level[1] + level[2]);
	}
}

static void background(u16 bg) {
	if (bg == ubg) return;
	put_colour(true, bg);
	ubg = bg;
	spaces_ahead = 0;
}

static void colours(u16 fg, u16 bg) {
	if (fg != ufg) { put_colour(false, fg); ufg = fg; }
	background(bg);
}

// Rows are moved to relative to the current one, so the far end's window may be taller than this
// screen: a line feed scrolls it at its own last row, wherever that is.
static void move(int col, int row) {
	if (row == urow && col == ucol + spaces_ahead) {
		for (; spaces_ahead > 0; spaces_ahead--, ucol++) put_char(' ');
		return;
	}
	spaces_ahead = 0;
	if (row != urow) {
		if (row > urow) for (int i = urow; i < row; i++) put_char('\n');
		else put_number("\x1b[%dA", urow - row);
		put_char('\r');
		urow = row;
		ucol = 0;
	}
	if (col != ucol) {
		if (col == 0) put_char('\r');
		else put_number("\x1b[%dG", col + 1);
		ucol = col;
	}
}

void serial_cell(int col, int row, u16 fg, u16 bg, char c) {
	if (!enabled) return;
	move(col, row);
	colours(fg, bg);
	if ((term_help_active || term_ui_active) && help_cell(c)) {
		unsigned i = ((unsigned char)c - HELP_FIRST) * 2;
		put_char(HELP_LETTERS[i]);
		put_char(HELP_LETTERS[i + 1]);
	} else put_char((c >= 32 && c < 127) ? c : ' ');
	ucol++;
}

// a cell the far end already shows as it should, which the spaces between words mostly are
void serial_skip(int col, int row, u16 bg, char c) {
	if (enabled && row == urow && col == ucol + spaces_ahead && c == ' ' && bg == ubg && spaces_ahead < SPACES_MAX) spaces_ahead++;
}

// erases from the given cell to the end of its row
void serial_erase(int col, int row, u16 bg) {
	if (!enabled) return;
	move(col, row);
	background(bg);
	put("\x1b[K");
}

void serial_scroll(int rows, int height) {
	if (!enabled || rows <= 0) return;
	spaces_ahead = 0;
	move(ucol, height - 1);
	// a row scrolled in takes the background colour in force, and the terminal's are blank
	background(term_palette_colour(DEFAULT_BG));
	for (int i = 0; i < rows; i++) put_char('\n');
}

void serial_clear(void) {
	if (!enabled) return;
	put("\x1b[m\x1b[2J\x1b[H");
	ucol = urow = spaces_ahead = 0;
	ufg = term_palette_colour(DEFAULT_FG);
	ubg = term_palette_colour(DEFAULT_BG);
}

void serial_cursor(int col, int row) {
	if (enabled) move(col, row);
}

void serial_show_cursor(bool shown) {
	if (!enabled || shown == ucursor) return;
	put(shown ? "\x1b[?25h" : "\x1b[?25l");
	ucursor = shown;
}

static void start(void) {
	if (port_ready) uart_set_baudrate(SERIAL_UART, baud);
	else uart_init(SERIAL_UART, baud);
	port_ready = true;
	gpio_set_function(SERIAL_TX, UART_FUNCSEL_NUM(SERIAL_UART, SERIAL_TX));
	gpio_set_function(SERIAL_RX, UART_FUNCSEL_NUM(SERIAL_UART, SERIAL_RX));
	// with nothing driving the line it would otherwise pick up noise that reads as keys
	gpio_pull_up(SERIAL_RX);

	rx_tail = rx_head;
	rx_discard = false;
	interrupted = false;
	// what the far end shows and how it is set are not known until it has been cleared
	ucol = urow = spaces_ahead = 0;
	ufg = ubg = -1;
	ucursor = true;
	enabled = true;
	uart_set_irqs_enabled(SERIAL_UART, true, false);

	// a far end left paused by an earlier run would otherwise never send again
	rx_hold = false;
	rx_held = true;
	flow_service();
}

// The port itself is left running, as its interrupt may be part way through on the other core;
// giving up the pins is what takes it off the line.
static void stop(void) {
	enabled = false;
	uart_set_irqs_enabled(SERIAL_UART, false, false);
	uart_tx_wait_blocking(SERIAL_UART);
	gpio_deinit(SERIAL_TX);
	gpio_deinit(SERIAL_RX);
	gpio_disable_pulls(SERIAL_RX);
}

bool serial_set(bool enable, unsigned rate) {
	if (rate < SERIAL_BAUD_MIN || rate > SERIAL_BAUD_MAX) return false;
	if (enabled) stop();
	baud = rate;
	if (enable) start();
	return true;
}

bool serial_on(void) {
	return enabled;
}

unsigned serial_baud(void) {
	return baud;
}

void serial_init(void) {
	critical_section_init(&tx_lock);
	irq_set_exclusive_handler(UART_IRQ_NUM(SERIAL_UART), serial_irq);
	// The port holds 32 bytes, under 3 milliseconds' worth at the default speed and far less at
	// the highest, and the keyboard's timer alone keeps this core for several milliseconds at a time.
	irq_set_priority(UART_IRQ_NUM(SERIAL_UART), PICO_HIGHEST_IRQ_PRIORITY);
	irq_set_enabled(UART_IRQ_NUM(SERIAL_UART), true);
	start();
}
