// Adapted from RDeckard/graphite_picocalc_gc at f7f8207, src/platform/standby*.cpp.
// Copyright (c) 2026 Teck Yian Lim. MIT license, see standby.LICENSE.

#include "standby.h"
#include "standby_io.h"
#ifdef PC_STORAGE
#include "shutdown.h"
#include "session.h"
#endif

static const uint8_t LCD = 0x05;
static const uint8_t KEYBOARD = 0x0a;
static const uint8_t FIFO = 0x09;
static const uint8_t OFF = 0x0e;
// Probe each optional command independently, immediately before use.
static const uint8_t SHORT_OFF = 0x28;
static const uint8_t LCD_OFF = 0x29;
static const uint8_t WRITE = 0x80;
static const uint16_t ON_OFF_PRESSED = 0x9101;
static const int FIFO_CAPACITY = 31;
static const uint32_t POLL_MS = 200;

// Optional southbridge protocol. An ordinary keyboard has no such register.
// A write is safe only after an exact register + ready signature.
static const uint8_t STANDBY = 0x0f;
static const uint8_t CANCEL = 0x50;
static const uint8_t PULL = 0x51;
static const uint8_t RELEASE = 0x52;
static const uint8_t ARM = 0x53;
static const uint8_t POLL = 0x54;

static const int READY = 0xd0;
static const int TEST_LOW = 0xd1;
static const int TEST_HIGH = 0xd2;
static const int ARMED = 0xd3;
static const int AWAKE = 0xd4;
static const int BUS = 0xd5;

static int value(uint8_t reg, uint8_t arg) {
	const int reply = standby_exchange(reg, arg);
	return reply >= 0 && (reply & 0xff) == (reg & 0x7f) ? reply >> 8 : -1;
}

static int command(uint8_t cmd) {
	return value(STANDBY | WRITE, cmd);
}

static int darken() {
	const bool explicit_off = value(LCD_OFF, 0) == 0xb0;
	const int level = value((explicit_off ? LCD_OFF : LCD) | WRITE, 0);
	// Only the legacy command may clamp zero to the stock minimum.
	if ((level != 0 && (explicit_off || level != 16)) || value(KEYBOARD | WRITE, 0) != 0) {
		return -1;
	}
	return level;
}

static bool keep_dark(int minimum) {
	// Stock firmware handles the Alt shortcuts locally. Only write
	// brightness again if a shortcut actually turned a light back on.
	const int lcd = value(LCD, 0);
	const int kbd = value(KEYBOARD, 0);
	if (lcd < 0 || kbd < 0) {
		return false;
	}
	return (lcd == minimum && kbd == 0) || darken() == minimum;
}

static bool wait_for_key(int minimum) {
	uint32_t last_check = standby_ms();
	unsigned failures = 0;
	for (;;) {
#ifdef PC_STORAGE
        // A lost standby signature must not hide a subsequent long press.
        if (shutdown_check() != SD_IDLE) return shutdown_pending();
#endif
		const uint32_t start = standby_ms();
		for (int i = 0; i < FIFO_CAPACITY; ++i) {
			const int event = standby_exchange(FIFO, 0);
			if (event == ON_OFF_PRESSED) {
				return true;
			}
			const int state = event & 0xff;
			if (event < 0 || (event != 0 && (state < 1 || state > 4 || (event >> 8) == 0))) {
				if (++failures == 4) {
					return false;
				}
				break;
			}
			failures = 0;
			if (event == 0) {
				break;
			}
		}
		// Alt shortcuts on a stock controller can light the panel locally.
		if (standby_ms() - last_check >= 1000) {
			last_check = standby_ms();
			if (!keep_dark(minimum)) {
				return false;
			}
		}
		const uint32_t elapsed = standby_ms() - start;
		const uint32_t interval = failures != 0 ? 50 : POLL_MS;
		if (elapsed < interval) {
			standby_delay_ms(interval - elapsed);
		}
	}
}

static int arm(bool pin) {
	// GP9 shares a UART line. Prove it follows the controller in both
	// directions before relying on its level. Never drive it from the Pico.
	if (!pin) {
		const int reply = command(POLL);
		return reply < 0 ? value(STANDBY, 0) : reply;
	}
	if (!standby_pin_high() || command(PULL) != TEST_LOW || standby_pin_high() ||
		command(RELEASE) != TEST_HIGH || !standby_pin_high()) {
		return command(CANCEL) == READY ? command(POLL) : -1;
	}
	const int reply = command(ARM);
	// A failed read does not mean the ARM write failed. The button may
	// already be latched. Don't clear it by starting another negotiation.
	return reply < 0 ? value(STANDBY, 0) : reply;
}

static bool wait_for_controller(void) {
	const bool pin = standby_claim_pin();
	uint32_t last = standby_ms();
	int state = arm(pin);
	while (state == ARMED || state == BUS) {
#ifdef PC_STORAGE
        // A long press between the last poll and ARM has no new edge.
        // Check before sleeping and again on each watchdog wake-up.
        if (shutdown_check() != SD_IDLE) {
            state=AWAKE;
            break;
        }
#endif
		if (state == ARMED && pin) {
			if (!standby_pin_high()) {
				standby_wait_for_pin();
			}
		} else {
			const uint32_t elapsed = standby_ms() - last;
			if (elapsed < POLL_MS) {
				standby_delay_ms(POLL_MS - elapsed);
			}
		}
		last = standby_ms();
		// Verify even a rising edge. A disconnected wire is not a button.
		state = value(STANDBY, 0);
		for (int attempt = 1; state < 0 && attempt < 3; ++attempt) {
			standby_delay_ms(10);
			state = value(STANDBY, 0);
		}
		if (state == ARMED && (!pin || standby_pin_high())) {
			state = command(POLL);
		}
	}
	// Both wake and failure must hand the keyboard back to the application.
	bool ready = command(CANCEL) == READY;
	if (!ready) ready = command(CANCEL) == READY;
	if (pin) {
		standby_release_pin();
	}
	return ready && state == AWAKE;
}

void standby_poweroff(void) {
	// Stock 1.7 clamps a two-second request to six seconds. Even if the
	// reply is lost, the controller may be counting down. Keep the bus
	// and SD idle for the full interval and never resend the command.
	const uint8_t reg = value(SHORT_OFF, 0) == 0xa2 ? SHORT_OFF : OFF;
	standby_exchange(reg | WRITE, 2);
	standby_delay_ms(7000);
}

static bool restore(uint8_t reg, uint8_t level) {
	// A missed reply must not leave the screen black. Retrying a level
	// is safe, unlike issuing a second power-off request.
	for (int attempt = 0; attempt < 3; ++attempt) {
		if (value(reg | WRITE, level) == level) return true;
	}
	return false;
}

// Retain both levels across the core-1 checkpoint. A normal wake restores
// them here. A long press keeps the display dark unless shutdown fails.
static uint8_t screen_level, keys_level;
static bool dark;
bool standby_dark(void) { return dark; }

bool standby_restore(void) {
    if (!dark) return true;
    standby_panel(true);
    bool screen = restore(LCD, screen_level);
    bool keys = restore(KEYBOARD, keys_level);
    dark = false;
    return screen && keys;
}

bool standby_run(void) {
    const int lcd = value(LCD, 0);
    const int kbd = value(KEYBOARD, 0);
    if (lcd < 0 || kbd < 0) return false;
    screen_level = lcd < 16 ? 16 : lcd;
#ifdef PC_STORAGE
    if (lcd<16) screen_level=session_visible_lcd();
#endif
    keys_level = kbd;
#ifdef PC_STORAGE
    // Check here even when core 0 last polled less than 300 ms ago.
    Shutdown reason = shutdown_check();
    if (reason != SD_IDLE) return reason != SD_UNKNOWN;
#endif
    const int minimum = darken();
    if (minimum < 0) {
        restore(LCD, screen_level);
        restore(KEYBOARD, keys_level);
        return false;
    }
    standby_panel(false);  // DISPOFF retains the frame in GRAM
    dark = true;
    bool woke = value(STANDBY, 0) == READY ? wait_for_controller() : wait_for_key(minimum);
#ifdef PC_STORAGE
    reason = shutdown_check();
    if (shutdown_pending()) return true;
    if (reason == SD_UNKNOWN) woke = false;
#endif
    return standby_restore() && woke;
}
