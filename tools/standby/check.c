// Exercise the firmware's actual register protocol with simulated keys and faults.
#include "standby.h"
#include "standby_io.h"
#include <assert.h>
#include <stdio.h>

enum controller { STOCK, PIN, BUS, STUCK, LOST_ARM, BAD_SIGNATURE, NO_LIGHTS, FAILED_RESTORE };
static enum controller model;
static uint32_t now, last;
static int lcd, kbd, state, checks, waits, off, frames, restores, keys;
static bool low, claimed;
static int lcd_cap, off_cap, lcd_writes, lcd_probes, off_probes;
static bool bad_ack;

uint32_t standby_ms(void) { return now; }
void standby_delay_ms(uint32_t ms) { now += ms; }
void standby_panel(bool on) { assert(frames++ == (int)on); }
bool standby_claim_pin(void) { claimed = model != BUS; return claimed; }
bool standby_pin_high(void) { return !low || model == STUCK; }
void standby_release_pin(void) { assert(claimed); claimed = false; }

void standby_wait_for_pin(void) {
	assert(claimed && low && state == 0xd3 && frames == 1 && lcd == 0 && kbd == 0);
	assert(++waits <= 2);
	now += 30000;
	if (waits == 2) {
		state = 0xd4;
		low = false;
	}
}

static void check_interval(void) {
	if (checks) assert(now - last == 200);
	last = now;
	assert(++checks <= 10);
}

int standby_exchange(uint8_t reg, uint8_t arg) {
	if (reg == 0x28) {
		++off_probes;
		return off_cap;
	}
	if (reg == 0x8e || reg == 0xa8) {
		assert(arg == 2 && reg == (off_cap == 0xa228 ? 0xa8 : 0x8e));
		assert(++off == off_probes);
		return -1; // lost acknowledgement
	}
	switch (reg) {
	case 5: return model == NO_LIGHTS ? -1 : (lcd << 8) | 5;
	case 10: return (kbd << 8) | 10;
	case 0x29:
		++lcd_probes;
		return lcd_cap;
	case 0xa9:
		assert(lcd_cap == 0xb029 && !arg);
		assert(++lcd_writes == lcd_probes);
		lcd = 0;
		return bad_ack ? 0x1029 : 0x0029;
	case 0x85:
		if (!arg) {
			assert(lcd_cap != 0xb029);
			assert(++lcd_writes == lcd_probes);
		}
		if (frames && ++restores == 1 && model == LOST_ARM) return -1;
		if (frames && model == FAILED_RESTORE) return -1;
		lcd = model == STOCK && !arg ? 16 : arg;
		return (lcd << 8) | 5;
	case 0x8a:
		kbd = arg;
		return (kbd << 8) | 10;
	case 9:
		assert(model == STOCK || model == BAD_SIGNATURE);
		// A normal key and the release of ON/OFF cannot wake the device.
		++keys;
		if (keys == 1) return 0x6101;
		if (keys == 2) return 0x9103;
		check_interval();
		if (checks == 5) kbd = 128;
		if (checks < 7) return 0;
		assert(kbd == 0);
		return 0x9101;
	case 15:
		if (model == STOCK) return -1;
		if (model == BAD_SIGNATURE) return 0xd00a;
		if (state == 0xd5) {
			check_interval();
			if (checks == 3) state = 0xd4;
		}
		return (state << 8) | 15;
	case 0x8f:
		assert(model != STOCK && model != BAD_SIGNATURE);
		switch (arg) {
		case 0x50: state = 0xd0; low = false; break;
		case 0x51: state = 0xd1; low = true; break;
		case 0x52: state = 0xd2; low = false; break;
		case 0x53:
			state = 0xd3;
			low = true;
			if (model == LOST_ARM) return -1;
			break;
		case 0x54: state = 0xd5; break;
		default: assert(0);
		}
		return (state << 8) | 15;
	default: assert(0);
	}
}

int main(void) {
	for (model = STOCK; model <= FAILED_RESTORE; ++model) {
		int initial = model == PIN || model == LOST_ARM ? 0 : 160;
		lcd = initial;
		kbd = initial ? 96 : 0;
		state = 0xd0;
		now = UINT32_MAX - 100;
		checks = waits = frames = restores = keys = 0;
		bool ok = standby_run();
		assert(ok == (model != NO_LIGHTS && model != FAILED_RESTORE));
		assert(!claimed && state == 0xd0 && !low);
		assert(frames == (model == NO_LIGHTS ? 0 : 2));
		assert(kbd == (initial ? 96 : 0));
		if (ok) assert(lcd == (initial ? initial : 16));
		if (model == STOCK || model == BAD_SIGNATURE) assert(checks == 7);
		if (model == BUS || model == STUCK) assert(checks == 3);
		if (model == PIN || model == LOST_ARM) assert(waits == 2);
		if (model == LOST_ARM) assert(restores == 2);
		if (model == FAILED_RESTORE) assert(restores == 3);
	}
	// Both, either or neither; include stale echoes, wrong versions and timeouts.
	const int lcd_replies[] = {0xb029, 0xb028, 0xb129, -1};
	const int off_replies[] = {0xa228, 0xa229, 0xa328, -1};
	model = BUS;
	for (unsigned i = 0; i < 4; ++i) {
		for (unsigned j = 0; j < 4; ++j) {
			lcd_cap = lcd_replies[i];
			off_cap = off_replies[j];
			lcd = 0;
			kbd = 64;
			checks = frames = 0;
			int n = lcd_writes;
			assert(standby_run() && lcd == 16 && kbd == 64);
			assert(lcd_writes == n + 1);
			uint32_t start = now;
			n = off;
			standby_poweroff();
			assert(off == n + 1 && now - start == 7000);
		}
	}
	lcd_cap = 0xb029;
	bad_ack = true;
	frames = 0;
	assert(!standby_run() && !frames && lcd == 16 && kbd == 64);
	puts("Standby and power-off checks passed");
}
