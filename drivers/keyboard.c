#include <stdio.h>
#include <stdatomic.h>

#include <pico/stdio.h>
#include "pico/critical_section.h"
#include "pico/util/queue.h"
#include <hardware/gpio.h>
#include <hardware/i2c.h>

#include "keyboard.h"
#include "buttons.h"
#include "../interrupt.h"
#include "power.h"
#include "session.h"
#include "shutdown.h"
#include "standby_io.h"
#include "standby.h"
#include "serial.h"

#define KBD_MOD    i2c1
#define KBD_SDA    6
#define KBD_SCL    7
#define KBD_SPEED  10000 // if dual i2c, then the speed of keyboard i2c should be 10khz
#define KBD_ADDR   0x1F

// Commands defined by the keyboard driver
enum {
	REG_ID_VER = 0x01,     // fw version
	REG_ID_CFG = 0x02,     // config
	REG_ID_INT = 0x03,     // interrupt status
	REG_ID_KEY = 0x04,     // key status
	REG_ID_BKL = 0x05,     // backlight
	REG_ID_DEB = 0x06,     // debounce cfg
	REG_ID_FRQ = 0x07,     // poll freq cfg
	REG_ID_RST = 0x08,     // reset
	REG_ID_FIF = 0x09,     // fifo
	REG_ID_BK2 = 0x0A,     //keyboard backlight
	REG_ID_BAT = 0x0b,     // battery
	REG_ID_C64_MTX = 0x0c, // read c64 matrix
	REG_ID_C64_JS = 0x0d,  // joystick io bits
};

#define I2C_TIMEOUT 50000
volatile atomic_bool i2c_in_use = false;

// Core 0 scans the keyboard. Core 1 reads a stable copy throughout a game tick.
static critical_section_t button_lock;
static button_state_t live_buttons, frame_buttons;

// timer and circular buffer and other ideas taken and modified from BlairLeduc's picocalc-text-starter
// https://github.com/BlairLeduc/picocalc-text-starter/blob/main/drivers/keyboard.c
#define KBD_BUFFER_SIZE 32
static volatile input_event_t rx_buffer[KBD_BUFFER_SIZE];
static volatile uint16_t rx_head = 0;
static volatile uint16_t rx_tail = 0;
static repeating_timer_t key_timer;
queue_t key_fifo;

keyboard_callback_t key_available_callback = NULL;
keyboard_callback_t interrupt_callback = NULL;
keyboard_callback_t screenshot_callback = NULL;
keyboard_callback_t idle_callback = NULL;

static int keyboard_modifiers;

static atomic_bool standby_requested;
static bool serial_input;
static unsigned auto_standby = 300;

unsigned keyboard_auto_standby(void) {
	return auto_standby;
}

void keyboard_set_auto_standby(unsigned seconds) {
	auto_standby = seconds;
}

bool keyboard_serial_input(void) {
	return serial_input;
}

// Called with the periodic scanner stopped and the interpreter parked.
// Give the controller time to select the register before reading its echo.
int standby_exchange(uint8_t reg, uint8_t arg) {
	uint8_t request[] = {reg, arg};
	int size = (reg & 0x80) ? 2 : 1;
	uint8_t reply[2];
	sleep_ms(5);
	if (i2c_write_timeout_us(KBD_MOD, KBD_ADDR, request, size, false, I2C_TIMEOUT) != size) return -1;
	sleep_ms(16);
	if (i2c_read_timeout_us(KBD_MOD, KBD_ADDR, reply, 2, false, I2C_TIMEOUT) != 2) return -1;
	return (reply[1] << 8) | reply[0];
}

// A register selection and its reply form a single bus transaction.
static int keyboard_register(uint8_t command) {
    if (atomic_exchange(&i2c_in_use, true)) return -1;
    uint8_t bytes[2];
    int result = i2c_write_timeout_us(KBD_MOD, KBD_ADDR, &command, 1, false, I2C_TIMEOUT);
    bool ok = result == 1;
    if (ok) {
        result = i2c_read_timeout_us(KBD_MOD, KBD_ADDR, bytes, 2, false, I2C_TIMEOUT);
        ok = result == 2;
    }
    // A timed-out transfer can leave the Pico I2C controller stalled. Reset
    // it once per outage while we own the bus. Never replay a FIFO read.
    static unsigned timeouts;
    if (command == REG_ID_FIF) {
        if (result != PICO_ERROR_TIMEOUT) timeouts = 0;
        else if (timeouts < 3 && ++timeouts == 3) i2c_init(KBD_MOD, KBD_SPEED);
    }
    atomic_store(&i2c_in_use, false);
    return ok ? bytes[0] | (bytes[1] << 8) : -1;
}

// Single I2C bus, shared by the scanner and the RD4 handshake. Take the
// existing lock for a complete request/reply, never across a flash write.
static bool lights_ready, lcd_restored;
static int light_request(uint8_t reg, uint8_t level) {
    for (int attempt=0; attempt<4; ++attempt) {
        if (!atomic_exchange(&i2c_in_use,true)) {
            int reply=standby_exchange(reg,level);
            atomic_store(&i2c_in_use,false);
            if (reply>=0 && (reply&255)==(reg&127)) return reply>>8;
        }
        standby_delay_ms(10);
    }
    return -1;
}

void keyboard_lights_start(void) {
    // Core 0, before launching the interpreter. A Pico reboot need not reset
    // the controller. Never restore keyboard brightness from storage.
    lights_ready=true;
    light_request(REG_ID_BK2|0x80,0);
}

void keyboard_lcd_restore(unsigned level) {
    if (!lights_ready) return;
    if (level<16 || level>255) level=16;
    // Don't learn the preceding OS's setting if the controller was unavailable.
    lcd_restored = light_request(REG_ID_BKL|0x80,level)>=0;
}

int keyboard_lcd_read(bool checkpoint) {
    if (!lights_ready || !lcd_restored || standby_dark()) return -1;
    if (checkpoint) return light_request(REG_ID_BKL,0);
    // Cheap poll from the idle loop. Skip a busy bus.
    int reply=keyboard_register(REG_ID_BKL);
    return reply>=0 && (reply&255)==REG_ID_BKL ? reply>>8 : -1;
}

static int i2c_kbd_queue_size(void) {
    int r=keyboard_register(REG_ID_KEY);
    return r<0 ? 0 : r&31;
}

static unsigned short i2c_kbd_read_key(void) {
    int r=keyboard_register(REG_ID_FIF);
    return r<0 ? KEY_NONE : r;
}

static void update_modifiers(unsigned short value) {
	switch (value) {
		case (KEY_CONTROL << 8) | KEY_STATE_PRESSED: keyboard_modifiers |= MOD_CONTROL; break;
		case (KEY_CONTROL << 8) | KEY_STATE_RELEASED: keyboard_modifiers &= ~MOD_CONTROL; break;
		case (KEY_ALT << 8) | KEY_STATE_PRESSED: keyboard_modifiers |= MOD_ALT; break;
		case (KEY_ALT << 8) | KEY_STATE_RELEASED: keyboard_modifiers &= ~MOD_ALT; break;
		case (KEY_LSHIFT << 8) | KEY_STATE_PRESSED: keyboard_modifiers |= MOD_LSHIFT; break;
		case (KEY_LSHIFT << 8) | KEY_STATE_RELEASED: keyboard_modifiers &= ~MOD_LSHIFT; break;
		case (KEY_RSHIFT << 8) | KEY_STATE_PRESSED: keyboard_modifiers |= MOD_RSHIFT; break;
		case (KEY_RSHIFT << 8) | KEY_STATE_RELEASED: keyboard_modifiers &= ~MOD_RSHIFT; break;
	}
}

#include "pico/bootrom.h"
#include "hardware/watchdog.h"

// Ctrl+Alt+Del leaves the restart to the interpreter, which does it between two steps of a
// program and so not part way through a write to the card. A program stuck where the interpreter
// gets no turn is restarted from the keyboard's timer once this long has passed.
#define RESTART_WAIT_MS 1000
static volatile bool restart_requested = false;
static absolute_time_t restart_deadline;

bool keyboard_restart_requested(void) {
	return restart_requested;
}

void keyboard_restart(void) {
	watchdog_reboot(0, 0, 0);
	watchdog_enable(0, 1);
	while (true) tight_loop_contents();
}

static bool keyboard_check_special_keys(unsigned char state, unsigned char code) {
	if (state == KEY_STATE_RELEASED) {
		if (keyboard_modifiers == (MOD_CONTROL|MOD_ALT)) {
			if (code == KEY_F1) {
				printf("rebooting to usb boot\n");
				reset_usb_boot(0, 0);
			} else if (code == KEY_DELETE && !restart_requested) {
				restart_deadline = make_timeout_time_ms(RESTART_WAIT_MS);
				restart_requested = true;
			}
		} else {
			if (interrupt_callback && code == KEY_BREAK) {
				interrupt_callback();
			}
		}
	}
	if (state == KEY_STATE_PRESSED && code == KEY_F9 && screenshot_callback) {
		screenshot_callback();
		return true; // consumed — don't queue this key
	}
	return false;
}

// Keys typed on the serial console are taken from the port only as a program asks for one, so
// that what is pasted waits where the far end can be told to pause.
static input_event_t serial_events[2];
static int serial_event_count;
// a byte that ended an escape sequence it was not part of, still to be read as a key
static int serial_unread = -1;
// 0 outside an escape sequence, 1 after ESC, 2 after ESC [, 3 after ESC O
static int serial_escape, serial_escape_number;
static absolute_time_t serial_escape_time;
static bool serial_after_cr;

// how long after an ESC the rest of an arrow or function key's sequence may still arrive
#define SERIAL_ESCAPE_MS 50

// a byte gives a press and a release, as a key on the keyboard does
static void serial_key(int modifiers, int code) {
	serial_events[0] = (input_event_t){KEY_STATE_PRESSED, modifiers, code};
	serial_events[1] = (input_event_t){KEY_STATE_RELEASED, modifiers, code};
	serial_event_count = 2;
}

static void serial_byte(int c) {
	static const short numbered[] = {0, KEY_HOME, KEY_INSERT, KEY_DELETE, KEY_END, KEY_PAGEUP, KEY_PAGEDOWN, KEY_HOME, KEY_END,
		0, 0, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, 0, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10};
	if (serial_escape == 1) {
		serial_escape = c == '[' ? 2 : c == 'O' ? 3 : 0;
		serial_escape_number = 0;
		if (serial_escape) return;
		serial_key(0, KEY_ESC);
		serial_unread = c;
		return;
	}
	if (serial_escape == 2) {
		if (c >= '0' && c <= '9') { serial_escape_number = serial_escape_number * 10 + c - '0'; return; }
		if (c == ';') { serial_escape_number = 0; return; }
		serial_escape = 0;
		int code = 0;
		switch (c) {
			case 'A': code = KEY_UP; break;
			case 'B': code = KEY_DOWN; break;
			case 'C': code = KEY_RIGHT; break;
			case 'D': code = KEY_LEFT; break;
			case 'H': code = KEY_HOME; break;
			case 'F': code = KEY_END; break;
			case '~': if (serial_escape_number < (int)(sizeof(numbered) / sizeof(numbered[0]))) code = numbered[serial_escape_number]; break;
		}
		if (code) serial_key(0, code);
		return;
	}
	if (serial_escape == 3) {
		serial_escape = 0;
		if (c >= 'P' && c <= 'S') serial_key(0, KEY_F1 + c - 'P');
		else if (c == 'H') serial_key(0, KEY_HOME);
		else if (c == 'F') serial_key(0, KEY_END);
		return;
	}
	bool after_cr = serial_after_cr;
	serial_after_cr = false;
	if (c == 27) {
		serial_escape = 1;
		serial_escape_time = make_timeout_time_ms(SERIAL_ESCAPE_MS);
	} else if (c == '\r') {
		serial_key(0, KEY_ENTER);
		serial_after_cr = true;
	} else if (c == '\n') {
		// the line feed of a CR LF pair belongs to the Enter its CR already gave
		if (!after_cr) serial_key(0, KEY_ENTER);
	} else if (c == 127 || c == '\b') {
		serial_key(0, KEY_BACKSPACE);
	} else if (c == '\t') {
		serial_key(0, KEY_TAB);
	} else if (c >= 1 && c <= 26) {
		serial_key(MOD_CONTROL, 'a' + c - 1);
	} else if (c >= 32 && c < 127) {
		serial_key(0, c);
	}
}

static bool serial_key_available(void) {
	while (serial_event_count == 0) {
		int c = serial_unread >= 0 ? serial_unread : serial_getc();
		serial_unread = -1;
		if (c < 0) {
			// an ESC with nothing after it is the Esc key and not the start of an arrow key
			if (serial_escape == 1 && time_reached(serial_escape_time)) {
				serial_escape = 0;
				serial_key(0, KEY_ESC);
				continue;
			}
			return false;
		}
		serial_byte(c);
	}
	return true;
}

static bool on_keyboard_timer(repeating_timer_t *rt) {
	if (restart_requested && time_reached(restart_deadline)) keyboard_restart();
	serial_poll();
	if (serial_interrupted() && interrupt_callback) interrupt_callback();
	static bool serial_was_ready;
	bool serial_ready = serial_rx_ready();
	if (serial_ready && !serial_was_ready && key_available_callback) key_available_callback();
	serial_was_ready = serial_ready;
	unsigned short value = i2c_kbd_read_key();
	if (value == 0) return true; // didn't get a i2c read, don't update anything
	update_modifiers(value);
	char state = value & 0xff;
	unsigned char code = value >> 8;
	if (code == KEY_ONOFF) {
		if (state == KEY_STATE_PRESSED) atomic_store(&standby_requested, true);
		return true;
	}
	if (keyboard_check_special_keys(state, code)) return true; // key consumed
	critical_section_enter_blocking(&button_lock);
	button_event(&live_buttons, code, state);
	critical_section_exit(&button_lock);
	input_event_t event = {state, keyboard_modifiers, code};
	queue_try_add(&key_fifo, &event);
	if (key_available_callback) key_available_callback();
	return true;
}

void keyboard_set_key_available_callback(keyboard_callback_t callback) {
	key_available_callback = callback;
}

void keyboard_set_interrupt_callback(keyboard_callback_t callback) {
	interrupt_callback = callback;
}

void keyboard_set_screenshot_callback(keyboard_callback_t callback) {
	screenshot_callback = callback;
}

void keyboard_set_idle_callback(keyboard_callback_t callback) {
	idle_callback = callback;
}

bool keyboard_key_available() {
	return !queue_is_empty(&key_fifo) || serial_key_available();
}

// What was typed or pasted ahead on the serial console is kept for whatever reads next, as a
// terminal keeps it, so only the keyboard's own keys are thrown away.
void keyboard_flush() {
	serial_input = false;
	while (queue_try_remove(&key_fifo, NULL)) tight_loop_contents();
}

unsigned char keyboard_getstate(unsigned char code) {
	critical_section_enter_blocking(&button_lock);
	bool held = button_test(live_buttons.held, code);
	critical_section_exit(&button_lock);
	return held ? KEY_STATE_PRESSED : KEY_STATE_IDLE;
}

void keyboard_buttons_begin(void) {
	critical_section_enter_blocking(&button_lock);
	button_begin(&live_buttons, &frame_buttons);
	critical_section_exit(&button_lock);
}

void keyboard_buttons_update(void) {
	// A game may run without ever calling keys.wait(). Honour a manual
	// standby request here, outside the lock. Games never start the idle timer.
	if (atomic_load(&standby_requested)) {
		atomic_store(&standby_requested, false);
		power_request(false);
	}
	critical_section_enter_blocking(&button_lock);
	button_sample(&live_buttons, &frame_buttons);
	critical_section_exit(&button_lock);
}

bool keyboard_button_down(unsigned char code) {
	return button_test(frame_buttons.down, code);
}

bool keyboard_button_held(unsigned char code) {
	return button_test(frame_buttons.held, code);
}

bool keyboard_button_up(unsigned char code) {
	return button_test(frame_buttons.up, code);
}

input_event_t keyboard_poll(bool peek) {
	input_event_t event;
	if (peek ? queue_try_peek(&key_fifo, &event) : queue_try_remove(&key_fifo, &event)) return event;
	if (!serial_key_available()) return (input_event_t){0, 0, KEY_NONE};
	event = serial_events[0];
	if (!peek) {
		serial_input = true;
		serial_events[0] = serial_events[1];
		serial_event_count--;
	}
	return event;
}

static bool matches_key(input_event_t event, bool nomod, bool onlypressed) {
	if (onlypressed && event.state != KEY_STATE_PRESSED) return false;
	if (event.code == KEY_NONE) return false;
	if (nomod && (event.code == KEY_CONTROL || event.code == KEY_ALT ||
			event.code == KEY_LSHIFT || event.code == KEY_RSHIFT)) return false;
	return true;
}

// Drop filtered releases and modifiers but leave the matching key for wait().
bool keyboard_has_key(bool nomod, bool onlypressed) {
	while (keyboard_key_available()) {
		input_event_t event = keyboard_poll(true);
		if (matches_key(event, nomod, onlypressed)) return true;
		keyboard_poll(false);
	}
	return false;
}

static keyboard_callback_t wait_hook;
static unsigned wait_epoch;

void keyboard_set_wait_hook(keyboard_callback_t callback) {
    wait_hook = callback;
}

// Invalidate an open confirmation across standby or a power dialog, even if
// the system clock stopped or a key is already waiting when the UI resumes.
unsigned keyboard_wait_epoch(void) { return wait_epoch; }

input_event_t keyboard_wait_ex(bool nomod, bool onlypressed) {
	input_event_t event;
	while(true) {
		// Only the prompt and Kilo have no script interrupt handler installed.
		// In particular, waiting in keys.wait() or term.read() is program time.
		bool automatic = !interrupt_callback && auto_standby;
		absolute_time_t deadline = make_timeout_time_ms(auto_standby * 1000u);
		// a program waiting here is one a Ctrl-C on the serial console cannot interrupt, so it gets it as a key
		serial_ctrl_c_is_key(true);
		while (shutdown_pending() || !keyboard_key_available()) {
            if (shutdown_pending()) {
                wait_epoch++;
                shutdown_service();
                // The user may have spent longer than the idle delay deciding.
                deadline = make_timeout_time_ms(auto_standby * 1000u);
                continue;
            }
			session_idle();
			if (interrupt_callback && should_interrupt) {
				serial_ctrl_c_is_key(false);
				return (input_event_t){KEY_STATE_PRESSED, 0, KEY_ENTER};
			}
			if (atomic_load(&standby_requested) || (automatic && time_reached(deadline))) {
				atomic_store(&standby_requested, false);
				wait_epoch++;
				power_request(false);
				deadline = make_timeout_time_ms(auto_standby * 1000u);
			}
			if (wait_hook) wait_hook();
			if (idle_callback) idle_callback();
			tight_loop_contents();
		}
		serial_ctrl_c_is_key(false);

		event = keyboard_poll(false);
		if (matches_key(event, nomod, onlypressed)) break;
	}
	return event;
}

void keyboard_pause(void) {
	cancel_repeating_timer(&key_timer);
	atomic_store(&standby_requested, false);
}

void keyboard_resume(void) {
	// Releases may have been swallowed by the controller during standby.
	keyboard_modifiers = 0;
	// The timer is stopped and the interpreter is parked during resume.
	memset(&live_buttons, 0, sizeof live_buttons);
	memset(&frame_buttons, 0, sizeof frame_buttons);
	add_repeating_timer_ms(10, on_keyboard_timer, NULL, &key_timer);
}

int keyboard_init() {
	i2c_init(KBD_MOD, KBD_SPEED);
	gpio_set_function(KBD_SCL, GPIO_FUNC_I2C);
	gpio_set_function(KBD_SDA, GPIO_FUNC_I2C);
	gpio_pull_up(KBD_SCL);
	gpio_pull_up(KBD_SDA);
	critical_section_init(&button_lock);
	queue_init(&key_fifo, sizeof(input_event_t), KBD_BUFFER_SIZE);
	while (i2c_kbd_read_key() != 0); // Drain queue
	shutdown_tick(true);
	keyboard_resume();
	return 0;
}

int get_battery(bool* charging) {
	int result=keyboard_register(REG_ID_BAT);
    if (result<0) return -1;
    result >>= 8;
	if (charging) *charging = (result & 1<<7) != 0;
	return result & ~(1<<7);
}