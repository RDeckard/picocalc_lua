// Host tests use the same transition logic as the Pico's keyboard timer.
#include <assert.h>
#include <stdio.h>
#include "buttons.h"

static button_state_t live, frame;

static void check(unsigned char key, bool down, bool held, bool up) {
	assert(button_test(frame.down, key) == down);
	assert(button_test(frame.held, key) == held);
	assert(button_test(frame.up, key) == up);
}

int main(void) {
	const unsigned char right = KEY_RIGHT, up = KEY_UP;
	button_sample(&live, &frame);
	check(right, false, false, false);

	button_event(&live, right, KEY_STATE_PRESSED);
	check(right, false, false, false);
	button_sample(&live, &frame);
	check(right, true, true, false);
	check(right, true, true, false);
	for (int i = 0; i < 80; i++) {
		button_event(&live, right, KEY_STATE_PRESSED);
		button_event(&live, right, KEY_STATE_HOLD);
		button_event(&live, right, KEY_STATE_LONG_HOLD);
		button_sample(&live, &frame);
		check(right, false, true, false);
	}

	button_event(&live, up, KEY_STATE_PRESSED);
	button_sample(&live, &frame);
	check(right, false, true, false);
	check(up, true, true, false);
	button_event(&live, right, KEY_STATE_RELEASED);
	check(right, false, true, false);
	button_sample(&live, &frame);
	check(right, false, false, true);
	check(up, false, true, false);
	button_event(&live, right, KEY_STATE_RELEASED);
	button_event(&live, up, KEY_STATE_RELEASED);
	button_sample(&live, &frame);
	check(right, false, false, false);
	check(up, false, false, true);

	// Press + release within a frame, then release + press within a frame.
	button_event(&live, 'x', KEY_STATE_PRESSED);
	button_event(&live, 'x', KEY_STATE_RELEASED);
	button_sample(&live, &frame);
	check('x', true, false, true);
	button_sample(&live, &frame);
	check('x', false, false, false);
	button_event(&live, 'x', KEY_STATE_PRESSED);
	button_sample(&live, &frame);
	button_event(&live, 'x', KEY_STATE_RELEASED);
	button_event(&live, 'x', KEY_STATE_PRESSED);
	button_sample(&live, &frame);
	check('x', true, true, true);

	// Starting a second program drops old edges but keeps physical holds.
	button_event(&live, up, KEY_STATE_PRESSED);
	button_begin(&live, &frame);
	check('x', false, false, false);
	button_sample(&live, &frame);
	check(up, false, true, false);
	check('x', false, true, false);

	// All key codes including byte boundaries and high-bit arrows.
	live = (button_state_t){0};
	for (int i = 0; i < 256; ++i) button_event(&live, i, KEY_STATE_PRESSED);
	button_sample(&live, &frame);
	for (int i = 0; i < 256; ++i) check(i, true, true, false);
	for (int i = 1; i < 256; i += 2) button_event(&live, i, KEY_STATE_RELEASED);
	button_sample(&live, &frame);
	for (int i = 0; i < 256; ++i) check(i, false, !(i & 1), i & 1);
	puts("PASS buttons: repeats, chords, edges, start, stability and all 256 codes");
}
