#pragma once

#include <stdint.h>
#include <string.h>
#include "keyboard.h"

// Each bit corresponds to a physical key code. The timer updates the live
// state even when the ordinary text input queue is full.
typedef struct {
	uint32_t held[8], down[8], up[8];
} button_state_t;

static inline bool button_test(const uint32_t bits[8], uint8_t key) {
	return (bits[key >> 5] & (UINT32_C(1) << (key & 31))) != 0;
}

static inline void button_event(button_state_t *live, uint8_t key, key_state_t state) {
	const unsigned word = key >> 5;
	const uint32_t bit = UINT32_C(1) << (key & 31);
	if (state == KEY_STATE_PRESSED && !(live->held[word] & bit)) {
		live->held[word] |= bit;
		live->down[word] |= bit;
	} else if (state == KEY_STATE_RELEASED && (live->held[word] & bit)) {
		live->held[word] &= ~bit;
		live->up[word] |= bit;
	}
}

// A short tap between samples sets both edges. Only the next sample
// consumes them, so any number of readers can use the same frame.
static inline void button_sample(button_state_t *live, button_state_t *frame) {
	*frame = *live;
	memset(live->down, 0, sizeof live->down);
	memset(live->up, 0, sizeof live->up);
}

static inline void button_begin(button_state_t *live, button_state_t *frame) {
	memset(live->down, 0, sizeof live->down);
	memset(live->up, 0, sizeof live->up);
	memset(frame, 0, sizeof *frame);
}
