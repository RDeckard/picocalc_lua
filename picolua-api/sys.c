#include <stdlib.h>
#include <malloc.h>
#include <ctype.h>

#include "hardware/watchdog.h"
#include "hardware/clocks.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"
#include "pico/bootrom.h"

#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>

#include "modules.h"
#include "../drivers/keyboard.h"
#include "../drivers/fs.h"
#include "../drivers/sound.h"
#include "../drivers/lcd.h"
#include "../drivers/serial.h"
#include "../drivers/term.h"
#include "../corelua.h"
#include "../interrupt.h"
#include "../cstack.h"

extern const char* GIT_DESC;

static int callback_reference = LUA_NOREF;

// how little of Lua's C stack has ever been left unused, and its size
static int l_stack_free(lua_State* L) {
	const char* bottom = lua_cstack_bottom();
	const char* p = bottom;
	while (p < lua_cstack_top() && (unsigned char)*p == LUA_CSTACK_PAINT) p++;
	lua_pushinteger(L, p - bottom);
	lua_pushinteger(L, lua_cstack_top() - bottom);
	return 2;
}
static repeating_timer_t sys_timer;

uint32_t get_total_memory() {
	extern char __bss_end__;
	return lua_cstack_bottom() - &__bss_end__;
}

uint32_t get_free_memory() {
	struct mallinfo m = mallinfo();
	return get_total_memory() - m.uordblks;
}

uint32_t get_system_mhz() {
	return frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS) / 1000ull;
}

bool set_system_mhz(uint32_t clk) {
	// not required to succeed: the SDK would otherwise halt the device on a speed the PLL cannot make
	if (set_sys_clock_khz(clk * 1000ull, false)) {
		sound_setclk();
		lcd_reset_pio();
		return true;
	}
	return false;
}

static int l_get_total_memory(lua_State* L) {
	lua_pushinteger(L, get_total_memory());
	return 1;
}

static int l_get_free_memory(lua_State* L) {
	lua_pushinteger(L, get_free_memory());
	return 1;
}

static int l_reset(lua_State *L) {
	watchdog_reboot(0, 0, 0);
	return 0;
}

static int l_bootsel(lua_State *L) {
	reset_usb_boot(0, 0);
	return 0;
}

// a pin number the chip does not have would be written to memory that is not a pin's
static int check_pin(lua_State *L) {
	lua_Integer pin = luaL_checkinteger(L, 1);
	luaL_argcheck(L, pin >= 0 && pin < NUM_BANK0_GPIOS, 1, "no such pin");
	return (int)pin;
}

static int l_set_output(lua_State *L) {
	int pin = check_pin(L);
	int output = lua_toboolean(L, 2);

	gpio_init(pin);
	gpio_set_dir(pin, output);
	return 0;
}

static int l_set_pin(lua_State *L) {
	int pin = check_pin(L);
	int state = lua_toboolean(L, 2);

	gpio_put(pin, state == 1);
	return 0;
}

static int l_get_pin(lua_State *L) {
	int pin = check_pin(L);
	int state = gpio_get(pin);

	lua_pushboolean(L, state);
	return 1;
}

static int l_keyboard_poll(lua_State* L) {
	input_event_t event = keyboard_poll(false);
	lua_pushinteger(L, event.state);
	lua_pushinteger(L, event.modifiers);
	lua_pushfstring(L, "%c", event.code);
	return 3;
}

static int l_keyboard_peek(lua_State* L) {
	input_event_t event = keyboard_poll(true);
	lua_pushinteger(L, event.state);
	lua_pushinteger(L, event.modifiers);
	lua_pushfstring(L, "%c", event.code);
	return 3;
}

static int l_keyboard_isprint(lua_State* L) {
	const char* c = luaL_checkstring(L, 1);
	lua_pushboolean(L, isprint(c[0]));
	return 1;
}

static int l_keyboard_wait(lua_State* L) {
	bool nomod = luaL_opt(L, lua_toboolean, 1, false);
	bool onlypressed = luaL_opt(L, lua_toboolean, 2, true);
	input_event_t event = keyboard_wait_ex(nomod, onlypressed);
	if (should_interrupt) {
		should_interrupt = false;
		return luaL_error(L, "interrupted");
	}
	lua_pushinteger(L, event.state);
	lua_pushinteger(L, event.modifiers);
	lua_pushfstring(L, "%c", event.code);
	return 3;
}

static int l_btn_update(lua_State *L) {
	keyboard_buttons_update();
	return 0;
}

static unsigned char button_arg(lua_State *L) {
	size_t length;
	luaL_checktype(L, 1, LUA_TSTRING);
	const char *key = lua_tolstring(L, 1, &length);
	luaL_argcheck(L, length == 1, 1, "expected a single key");
	return (unsigned char)key[0];
}

static int l_btnd(lua_State *L) {
	lua_pushboolean(L, keyboard_button_down(button_arg(L)));
	return 1;
}

static int l_btnh(lua_State *L) {
	lua_pushboolean(L, keyboard_button_held(button_arg(L)));
	return 1;
}

static int l_btnu(lua_State *L) {
	lua_pushboolean(L, keyboard_button_up(button_arg(L)));
	return 1;
}

static int l_keyboard_state(lua_State* L) {
	const char* code = luaL_checkstring(L, 1);
	lua_pushboolean(L, keyboard_getstate(code[0]) == KEY_STATE_PRESSED);
	return 1;
}

static int l_keyboard_flush(lua_State* L) {
	keyboard_flush();
	return 0;
}

static int l_keyboard_available(lua_State* L) {
	bool nomod = luaL_opt(L, lua_toboolean, 1, false);
	bool onlypressed = luaL_opt(L, lua_toboolean, 2, true);
	lua_pushboolean(L, keyboard_has_key(nomod, onlypressed));
	return 1;
}

static int l_get_battery(lua_State* L) {
	bool charging = false;
	int battery = get_battery(&charging);
	lua_pushinteger(L, battery);
	lua_pushboolean(L, charging);
	return 2;
}

static int l_get_clock(lua_State* L) {
	lua_pushinteger(L, get_system_mhz());
	return 1;
}

static int l_set_clock(lua_State* L) {
	uint16_t clk = luaL_checkinteger(L, 1);
	lua_pushboolean(L, set_system_mhz(clk));
	return 1;
}

void sys_stoptimer(lua_State* L) {
	// only a timer that was set: cancelling and releasing what was never there upsets both lists
	if (callback_reference == LUA_NOREF) return;
	cancel_repeating_timer(&sys_timer);
	luaL_unref(L, LUA_REGISTRYINDEX, callback_reference);
	callback_reference = LUA_NOREF;
}

void sys_timer_execute(lua_State* L) {
	// the timer was stopped after it last fired
	if (callback_reference == LUA_NOREF) return;

	// the reference is left as it is during the call, so that the callback can itself set
	// another timer or stop this one
	lua_rawgeti(L, LUA_REGISTRYINDEX, callback_reference);
	if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
		const char* msg = lua_tostring(L, -1);
		fprintf(stderr, "%s\n", msg ? msg : "error in timer callback");
		lua_pop(L, 1);
		sys_stoptimer(L);
	}
}

static int l_repeatingtimer(lua_State* L) {
	int interval = luaL_checkinteger(L, 1);
	luaL_checktype(L, 2, LUA_TFUNCTION);

	sys_stoptimer(L);

	lua_settop(L, 2);
	callback_reference = luaL_ref(L, LUA_REGISTRYINDEX);
	if (!add_repeating_timer_ms(interval, sys_timer_callback, NULL, &sys_timer)) {
		sys_stoptimer(L);
		return luaL_error(L, "no timer free");
	}

	return 0;
}

static int l_stoptimer(lua_State* L) {
	sys_stoptimer(L);
	return 0;
}

// sys.autoStandby([seconds]) gives the session timeout. Zero disables it.
static int l_fkey(lua_State *L) {
	lua_Integer number = luaL_checkinteger(L, 1);
	luaL_argcheck(L, number >= 1 && number <= 5, 1, "expected F1 to F5");
	if (lua_gettop(L) > 1) {
		size_t length = 0;
		const char *command = NULL;
		if (!lua_isnil(L, 2)) {
			luaL_checktype(L, 2, LUA_TSTRING);
			command = lua_tolstring(L, 2, &length);
		}
		const char *error = term_set_fkey(number, command, length);
		if (error) return luaL_error(L, "%s", error);
	}
	lua_pushstring(L, term_fkey(number));
	return 1;
}

static int l_auto_standby(lua_State *L) {
	if (lua_gettop(L)) {
		lua_Integer seconds = luaL_checkinteger(L, 1);
		luaL_argcheck(L, seconds >= 0 && seconds <= 86400, 1, "expected 0 to 86400 seconds");
		keyboard_set_auto_standby((unsigned)seconds);
	}
	lua_pushinteger(L, keyboard_auto_standby());
	return 1;
}

// sys.serial([on [, baud]]) sets the console on the USB-C serial port, and gives whether it is on and its speed
static int l_serial(lua_State *L) {
	if (lua_gettop(L) > 0) {
		bool on = lua_toboolean(L, 1);
		lua_Integer baud = luaL_optinteger(L, 2, serial_baud());
		luaL_argcheck(L, baud >= SERIAL_BAUD_MIN && baud <= SERIAL_BAUD_MAX, 2, "the speed must be from 1200 to 2000000 baud");
		serial_set(on, (unsigned)baud);
		// at a new speed, or newly on, the terminal program has yet to be sent what is on the screen
		term_serial_repaint();
	}
	lua_pushboolean(L, serial_on());
	lua_pushinteger(L, serial_baud());
	return 2;
}

int luaopen_sys(lua_State *L) {
	static const luaL_Reg syslib_f [] = {
		{"totalMemory", l_get_total_memory},
		{"freeMemory", l_get_free_memory},
		{"stackFree", l_stack_free},
		{"reset", l_reset},
		{"bootsel", l_bootsel},
		{"setOutput", l_set_output},
		{"getPin", l_get_pin},
		{"setPin", l_set_pin},
		{"battery", l_get_battery},
		{"getClock", l_get_clock},
		{"setClock", l_set_clock},
		{"repeatTimer", l_repeatingtimer},
		{"stopTimer", l_stoptimer},
		{"serial", l_serial},
		{"autoStandby", l_auto_standby},
		{"fkey", l_fkey},
		{NULL, NULL}
	};
	
	luaL_newlib(L, syslib_f);

	lua_pushstring(L, PICO_BOARD);
	lua_setfield(L, -2, "board");

	lua_pushstring(L, GIT_DESC);
	lua_setfield(L, -2, "version");

	lua_pushstring(L, LUA_RELEASE);
	lua_setfield(L, -2, "luaVersion");

#ifdef PICOCALC_HAS_WIFI
	lua_pushboolean(L, 1);
#else
	lua_pushboolean(L, 0);
#endif
	lua_setfield(L, -2, "hasWifi");

	return 1;
}

int luaopen_keys(lua_State *L) {
	static const luaL_Reg keyslib_f [] = {
		{"wait", l_keyboard_wait},
		{"poll", l_keyboard_poll},
		{"peek", l_keyboard_peek},
		{"flush", l_keyboard_flush},
		{"getState", l_keyboard_state},
		{"isAvailable", l_keyboard_available},
		{"isPrintable", l_keyboard_isprint},
		{NULL, NULL}
	};

	lua_register(L, "btn_update", l_btn_update);
	lua_register(L, "btnd", l_btnd);
	lua_register(L, "btnh", l_btnh);
	lua_register(L, "btnu", l_btnu);
	luaL_newlib(L, keyslib_f);

	lua_pushcharconstant(L, "alt",        KEY_ALT);
	lua_pushcharconstant(L, "leftShift",  KEY_LSHIFT);
	lua_pushcharconstant(L, "rightShift", KEY_RSHIFT);
	lua_pushcharconstant(L, "control",    KEY_CONTROL);
	lua_pushcharconstant(L, "esc",        KEY_ESC);
	lua_pushcharconstant(L, "left",       KEY_LEFT);
	lua_pushcharconstant(L, "up",         KEY_UP);
	lua_pushcharconstant(L, "down",       KEY_DOWN);
	lua_pushcharconstant(L, "right",      KEY_RIGHT);
	lua_pushcharconstant(L, "backspace",  KEY_BACKSPACE);
	lua_pushcharconstant(L, "enter",      KEY_ENTER);
	lua_pushcharconstant(L, "capslock",   KEY_CAPSLOCK);
	lua_pushcharconstant(L, "pause",      KEY_PAUSE);
	lua_pushcharconstant(L, "home",       KEY_HOME);
	lua_pushcharconstant(L, "delete",     KEY_DELETE);
	lua_pushcharconstant(L, "end",        KEY_END);
	lua_pushcharconstant(L, "pageUp",     KEY_PAGEUP);
	lua_pushcharconstant(L, "pageDown",   KEY_PAGEDOWN);
	lua_pushcharconstant(L, "tab",        KEY_TAB);

	lua_newtable(L);
	lua_pushintegerconstant(L, "idle",     KEY_STATE_IDLE);
	lua_pushintegerconstant(L, "pressed",  KEY_STATE_PRESSED);
	lua_pushintegerconstant(L, "released", KEY_STATE_RELEASED);
	lua_pushintegerconstant(L, "hold",     KEY_STATE_HOLD);
	lua_pushintegerconstant(L, "longHold", KEY_STATE_LONG_HOLD);
	lua_setfield(L, -2, "states");

	lua_newtable(L);
	lua_pushintegerconstant(L, "ctrl",       MOD_CONTROL);
	lua_pushintegerconstant(L, "alt",        MOD_ALT);
	lua_pushintegerconstant(L, "shift",      MOD_SHIFT);
	lua_pushintegerconstant(L, "leftShift",  MOD_LSHIFT);
	lua_pushintegerconstant(L, "rightShift", MOD_RSHIFT);
	lua_setfield(L, -2, "modifiers");

	return 1;
}
