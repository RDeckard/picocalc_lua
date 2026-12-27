#include "drivers/ui.h"
#include <stdio.h>
#include <strings.h>
#include <string.h>
#include <stdlib.h>

#include "interrupt.h"
#include "fault.h"
#include "drivers/lcd.h"
#include "drivers/draw.h"
#include "drivers/keyboard.h"
#include "drivers/term.h"
#include "drivers/fs.h"
#include "drivers/sound.h"
#include "drivers/multicore.h"
#include "drivers/power.h"
#include "drivers/session.h"
#include "drivers/shutdown.h"
#include "browser.h"
#include "submodules/kilo/kilo.h"
#include "picolua-api/sys.h"

#include "picolua-api/modules.h"
#include "cstack.h"

#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
#include <ldebug.h>

#define PROMPT "lua> "
// the second of each pair is where the card files of v0.8.0 and earlier keep it
static const char* const STARTUP_FILES[] = {"lua/main.lua", "main.lua"};
static const char* const STARTUP_FONTS[] = {"lua/fonts/default.fnt", "default.fnt"};

extern const char* GIT_DESC;
lua_State *L;
history_t term_history = {{0}, 0};

// Lua stops nesting calls while this much stack is left, for the C a call can still reach (a TLS
// handshake is the deepest known), and gives up reporting that once only the second amount is left
#define CSTACK_SOFT_MARGIN 4096
#define CSTACK_HARD_MARGIN 1536

char *picolua_cstack_soft, *picolua_cstack_hard;

static void __attribute__((noinline)) cstack_init() {
	char* bottom = lua_cstack_bottom();
	char* sp;
	__asm volatile ("mov %0, sp" : "=r" (sp));
	// short of the stack pointer by what memset itself may use
	memset(bottom, LUA_CSTACK_PAINT, sp - 256 - bottom);
	picolua_cstack_soft = bottom + CSTACK_SOFT_MARGIN;
	picolua_cstack_hard = bottom + CSTACK_HARD_MARGIN;
#if defined(__ARM_ARCH_8M_MAIN__)
	// an overrun then faults at once instead of writing over the heap
	__asm volatile ("msr msplim, %0" : : "r" (bottom));
#endif
}

static void l_print (lua_State *L) {
	int n = lua_gettop(L);
	if (n > 0) {  /* any result to be printed? */
		luaL_checkstack(L, LUA_MINSTACK, "too many results to print");
		lua_getglobal(L, "print");
		lua_insert(L, 1);
		if (lua_pcall(L, n, 0, 0) != LUA_OK) fprintf(stderr, "error calling 'print' (%s)", lua_tostring(L, -1));
	}
}

volatile bool should_interrupt = false;
volatile bool should_run_timer = false;
volatile bool should_screenshot = false;

static void keyboard_interrupt() {
	should_interrupt = true;
}

static void keyboard_screenshot() {
	should_screenshot = true;
}

bool sys_timer_callback(repeating_timer_t *rt) {
	should_run_timer = true;
	return true;
}

static const char* first_on_card(const char* const paths[2]) {
	for (int i = 0; i < 2; i++) {
		if (fs_exists(paths[i])) return paths[i];
	}
	return NULL;
}

static void handle_screenshot() {
	char path[40];
	int result = lcd_screenshot_auto(path, sizeof(path));
	if (result == 0) {
		printf("\x1b[93m[screenshot: %s]\x1b[m\n", path);
	} else if (result == -1) {
		printf("\x1b[91m[screenshot: buffer mode required]\x1b[m\n");
	}
	// silently ignore other errors (-2 file, -3 write, -4 full)
}

static void keyboard_idle() {
	if (shutdown_pending()) shutdown_service();
    if (keyboard_restart_requested()) keyboard_restart();
	term_cursor_service();
	if (should_screenshot) {
		should_screenshot = false;
		handle_screenshot();
	}
}

void lua_interrupt(lua_State *L, lua_Debug *ar) {
	if (shutdown_pending()) shutdown_service();
    if (keyboard_restart_requested()) keyboard_restart();
	term_cursor_service();
  if (should_interrupt) {
		should_interrupt = false;
		luaG_runerror(L, "interrupted");
	}
	else if (should_screenshot) {
		should_screenshot = false;
		handle_screenshot();
	}
	else if (should_run_timer) {
		should_run_timer = false;
		sys_timer_execute(L);
	}
}

// lower makes Break more responsive, and as low as 10 costs little speed
#define INTERRUPT_COUNT 50

// the function Lua's debug library installs to run a script's hook
static lua_Hook script_hook;

static void chained_hook(lua_State *L, lua_Debug *ar) {
	lua_interrupt(L, ar);
	script_hook(L, ar);
}

static lua_State* hook_thread(lua_State *L) {
	return lua_isthread(L, 1) ? lua_tothread(L, 1) : L;
}

// Break, screenshots and timers are delivered by lua_interrupt as a hook, which a script's own
// hook would replace and clearing it would remove, so it runs ahead of a script's hook and goes
// back in when a script clears its own
static int l_sethook(lua_State *L) {
	lua_State *target = hook_thread(L);
	int nargs = lua_gettop(L);
	lua_pushvalue(L, lua_upvalueindex(1));
	lua_insert(L, 1);
	lua_call(L, nargs, 0);
	lua_Hook hook = lua_gethook(target);
	if (hook == NULL) lua_sethook(target, lua_interrupt, LUA_MASKCOUNT, INTERRUPT_COUNT);
	else {
		script_hook = hook;
		lua_sethook(target, chained_hook, lua_gethookmask(target), lua_gethookcount(target));
	}
	return 0;
}

// the debug library only reports a script's hook while its own function is the one installed
static int l_gethook(lua_State *L) {
	lua_State *target = hook_thread(L);
	bool chained = lua_gethook(target) == chained_hook;
	int mask = lua_gethookmask(target), count = lua_gethookcount(target);
	if (chained) lua_sethook(target, script_hook, mask, count);
	int nargs = lua_gettop(L);
	lua_pushvalue(L, lua_upvalueindex(1));
	lua_insert(L, 1);
	int status = lua_pcall(L, nargs, LUA_MULTRET, 0);
	if (chained) lua_sethook(target, chained_hook, mask, count);
	if (status != LUA_OK) return lua_error(L);
	return lua_gettop(L);
}

static void wrap_debug_hooks(lua_State *L) {
	lua_getglobal(L, "debug");
	lua_getfield(L, -1, "sethook");
	lua_pushcclosure(L, l_sethook, 1);
	lua_setfield(L, -2, "sethook");
	lua_getfield(L, -1, "gethook");
	lua_pushcclosure(L, l_gethook, 1);
	lua_setfield(L, -2, "gethook");
	lua_pop(L, 1);
}

void lua_pre_script(lua_State *L) {
	keyboard_buttons_begin();
	keyboard_set_interrupt_callback(keyboard_interrupt);
}

void lua_post_script(lua_State *L) {
	// a Break that came too late to stop this script must not stop whatever runs next
	keyboard_set_interrupt_callback(NULL);
	should_interrupt = false;
	sound_stopall();
	sys_stoptimer(L);
	lcd_buffer_enable(0);
	lua_gc(L, LUA_GCCOLLECT);
}

// the C library's exit stops the device for good, so os.exit ends the script with an error instead
static int l_exit(lua_State *L) {
	return luaL_error(L, "os.exit called");
}

// given back to the allocator so that there is memory to print with when a panic is for want of it
static void* panic_reserve;

// A panic is an error raised outside every protected call. Returning from here would end in the C
// library's abort, which stops the device so that it no longer sees Ctrl+Alt+Del, so this waits
// for that key with the message on the screen.
static int panic_wait(lua_State *L) {
	const char *msg = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "error object is not a string";
	free(panic_reserve);
	panic_reserve = NULL;
	fprintf(stderr, "\nLua stopped: %s\nPress Ctrl+Alt+Del to restart.\n", msg);
	while (true) {
		if (keyboard_restart_requested()) keyboard_restart();
		sleep_ms(10);
	}
	return 0;
}

static bool is_script(const char *name) {
	const char *ext = strrchr(name, '.');
	return ext && !strcasecmp(ext, ".lua");
}

static const char *browse_edit(const char *path) {
	const char *error = start_editor(L, path);
	// Kilo re-enables script interrupts on return. The browser is prompt time.
	lua_post_script(L);
	return error;
}

static void browse_run(const char *path) {
	int top = lua_gettop(L);
	lua_pre_script(L);
	int status = luaL_loadfilex(L, path, "t");
	if (status == LUA_OK) status = lua_pcall(L, 0, 0, 0);
	if (status != LUA_OK) {
		const char *msg = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
		fprintf(stderr, "%s\n", msg ? msg : "Lua error");
	}
	lua_settop(L, top);
	lua_post_script(L);
}

// one line typed at the prompt: compiled, run, and its results printed
static int prompt_line(lua_State *L) {
	int key = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
	const char *line = key ? "" : lua_touserdata(L, 1);
	lua_settop(L, 0);
	if (key || !strcmp(line, "fkeys")) {
		lua_post_script(L);
		fm_prompt(key ? key : 1, is_script, browse_edit, browse_run);
		return 0;
	}
	if (!strcmp(line, "fm") || !strcmp(line, "fm()") ||
	    !strcmp(line, "browser") || !strcmp(line, "browser()")) {
		lua_post_script(L);
		sd_browser(is_script, browse_edit, browse_run);
		return 0;
	}

	const char *retline = lua_pushfstring(L, "return %s;", line);
	int status = luaL_loadbuffer(L, retline, strlen(retline), "=stdin");
	if (status != LUA_OK) {
		lua_pop(L, 2);
		status = luaL_loadbuffer(L, line, strlen(line), "=stdin");
	} else lua_remove(L, -2);
	if (status != LUA_OK) return lua_error(L);

	lua_call(L, 0, LUA_MULTRET);
	printf("\x1b[96m");
	l_print(L);
	printf("\x1b[m");
	return 0;
}

void lua_bootscreen() {
	term_clear();
	printf("    \x1b[93mPicoCalc Lua\x1b[m %s\n", GIT_DESC);
	printf("    %u bytes free\n", get_free_memory());
	draw_fill_circle(2*font.glyph_width - font.glyph_height / 2, font.glyph_height * 1.125, font.glyph_height / 1.6, RGB(100,100,255));
	draw_fill_circle(2*font.glyph_width + font.glyph_height * 0.375, font.glyph_height * 0.25, font.glyph_height / 4, RGB(100,100,255));
	draw_fill_circle(2*font.glyph_width - font.glyph_height / 4, font.glyph_height * 0.875, font.glyph_height / 4, RGB(255,255,255));
}

void lua_main() {
	int status;
	size_t len;
	char ch;

	cstack_init();
	L = luaL_newstate();
	// collecting the newest objects often keeps more of the heap free, for less work, than the incremental defaults
	lua_gc(L, LUA_GCGEN);
	// raising the error from the keyboard callback itself hangs, so a hook does it
	lua_sethook(L, lua_interrupt, LUA_MASKCOUNT, INTERRUPT_COUNT);
	luaL_openselectedlibs(L, ~LUA_IOLIBK, 0);
	wrap_debug_hooks(L);
	panic_reserve = malloc(512);
	lua_atpanic(L, panic_wait);
	lua_getglobal(L, "os");
	lua_pushcfunction(L, l_exit);
	lua_setfield(L, -2, "exit");
	lua_pop(L, 1);

	keyboard_set_screenshot_callback(keyboard_screenshot);
	keyboard_set_idle_callback(keyboard_idle);

	modules_register_wrappers(L);
	int mounted = fs_mount();
    session_begin();
    ui_load();

	const char* startup_font = mounted ? first_on_card(STARTUP_FONTS) : NULL;
	if (startup_font) lcd_load_font(startup_font);

	lua_bootscreen();

	fault_t fault;
	if (fault_last(&fault)) {
		if (fault.stack_unusable) {
			printf("\x1b[91mRestarted after a fault on core %lu with the C stack\nrun out or its pointer outside memory.\x1b[m\n",
				(unsigned long)fault.core);
		} else {
			printf("\x1b[91mRestarted after a fault at %08lx,\ncalled from %08lx, on core %lu.\x1b[m\n",
				(unsigned long)fault.pc, (unsigned long)fault.lr, (unsigned long)fault.core);
		}
		// waits, so that the message can be read and a fault in the startup file does not
		// restart the device over and over unseen
		ui_puts("Press a key to go on.");
		keyboard_flush();
		keyboard_wait_ex(true, true);
	}

	if (mounted) {
		printf("\x1b[92m%s!\x1b[m\n", ui_text("SD card mounted"));
		if (!fs_crc_checked()) printf("\x1b[93mThis card refuses CRC checks, so reads are unchecked\x1b[m\n");

		const char* startup_file = session_resume() ? NULL : first_on_card(STARTUP_FILES);
		if (startup_file) {
			lua_pre_script(L);
			if (luaL_dofile(L, startup_file) != LUA_OK) {
				const char *msg = lua_tostring(L, -1);
				fprintf(stderr, "%s\n", msg ? msg : "the startup file failed");
			}
			lua_post_script(L);
		}
	}

    ui_puts("F1 Help   Power for lights");
    if (session_resume()) {
        extern const char session_sentinel[];
        const char *why=start_editor(L,session_sentinel);
        lua_post_script(L);
        if (why) ui_puts(why);
    }

    while (1) {
        char line[256];
		keyboard_flush();
		lcd_buffer_enable(0);
		term_set_blinking_cursor(true);
		fm_prepare_prompt(is_script);
		int length = term_readline(PROMPT, line, sizeof(line), &term_history);
		term_set_blinking_cursor(false);

		lua_settop(L, 0);
		if (length >= 0 && power_command(line)) continue;

		lua_pre_script(L);

		// in a protected call, as running out of memory outside one while the line is compiled
		// would be a panic
		lua_pushcfunction(L, prompt_line);
		if (length < 0) lua_pushinteger(L, -length);
		else lua_pushlightuserdata(L, line);
		if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
			const char *msg = lua_tostring(L, -1);
			fprintf(stderr, "%s\n", msg ? msg : "error object is not a string");
		}

		lua_post_script(L);
	}

	lua_close(L);
}
