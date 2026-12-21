#include "power.h"
#include "keyboard.h"
#include "multicore.h"
#include "sound.h"
#include "standby.h"
#include "term.h"
#include <stdio.h>
#include <string.h>
#if PICO_RP2040
#include "hardware/structs/scb.h"
#endif

static volatile uint32_t pending;

void power_queue(bool off) {
	pending = off ? FIFO_POWEROFF : FIFO_STANDBY;
}

void power_poll(void) {
	uint32_t request = pending;
	if (!request) return;
	pending = 0;

	bool ok = false;
	keyboard_pause();
	if (sound_pause()) {
		if (request == FIFO_POWEROFF) standby_poweroff();
		else ok = standby_run();
		sound_resume();
	}
	keyboard_resume();
	multicore_fifo_push_blocking_inline(ok);
}

bool power_request(bool off) {
	bool cursor = term_get_blinking_cursor();
	if (cursor) term_set_blinking_cursor(false);
	// The request follows all pending draw commands. Park the interpreter
	// on the FIFO until core 0 has resumed the display, sound and keyboard.
#if PICO_RP2040
	uint32_t saved = scb_hw->scr;
	scb_hw->scr = saved | M0PLUS_SCR_SLEEPDEEP_BITS;
	__dsb();
#endif
	multicore_fifo_push_blocking_inline(off ? FIFO_POWEROFF : FIFO_STANDBY);
	bool ok = multicore_fifo_pop_blocking_inline();
#if PICO_RP2040
	scb_hw->scr = saved;
	__dsb();
#endif
	if (cursor) term_set_blinking_cursor(true);
	return ok;
}

bool power_command(const char *line) {
	line += strspn(line, " \t");
	size_t n = strcspn(line, " \t");
	const char *tail = line + n;
	if (tail[strspn(tail, " \t")]) return false;
	bool off = n == 8 && !memcmp(line, "poweroff", 8);
	bool sleep = n == 7 && !memcmp(line, "standby", 7);
	if (!off && !sleep) return false;
	if (keyboard_serial_input()) {
		puts("Use the PicoCalc keyboard for power commands.");
		return true;
	}
	if (off) puts("Powering off...");
	if (!power_request(off)) puts(off ? "Power-off failed" : "Standby failed");
	return true;
}
