#include <lua.h>
#include <lauxlib.h>

#include "sys.h"
#include "fs.h"
#include "draw.h"
#include "term.h"
#include "sound.h"
#ifdef PICOCALC_HAS_WIFI
#include "wifi.h"
#include "socket.h"
#endif
#include "psram.h"
#include "gzip.h"
#include "../corelua.h"
#include "../drivers/draw.h"
#include "../drivers/term.h"
#include "../drivers/lcd.h"

#include "../submodules/kilo/kilo.h"

static int l_fs_editor(lua_State* L) {
	const char* path = luaL_optstring(L, 1, "");

	const char* err = start_editor(L, path);
	if (err) return luaL_error(L, "cannot edit %s: %s", path, err);

	return 0;
}

static int l_credits(lua_State* L) {
	/*lua_bootscreen(); */

	printf("\x1b[93m________________________________________\n");
	printf("\n");
	printf("\x1b[93mOriginal RP2040 Lua port\n\x1b[96m  Jeremy Grosser\n\n");
	printf("\x1b[93mInitial PicoCalc conversion\n\x1b[96m  Benoit Favre (benob)\n\n");
	printf("\x1b[93mExtensions and additional drivers\n\x1b[96m  maple \"mavica\" syrup\n\x1b[37m  <maple@maple.pet>\n");
	int width = font.glyph_width * 4;
	int height = font.glyph_height * 2 / 5;
	int y = term_get_y() * font.glyph_height;
	Color flag[] = {
		RGB(88, 199, 242),
		RGB(237, 163, 178),
		RGB(247, 247, 247),
		RGB(237, 163, 178),
		RGB(88, 199, 242)
	};

	printf("       This software was brought\n");
	printf("       to you by a trans woman!\n\n");
	for (int i = 0; i < 5; i++) {
		draw_fill_rect(10, y + i * height, width, height, flag[i]);
	}

	printf("\x1b[93mSpecial thanks\n\x1b[96m  Willem van der Jagt (wkjagt)\n  Blair Leduc (blaireleduc.me)\n  James Churchill (pelrun)\n\n\x1b[m");
	printf("\x1b[93mWi-fi, socket, TLS drivers, QSPI PSRAM,\n");
	printf("\x1b[93m" LUA_RELEASE ", Lua command shell & utilities\n\x1b[96m  Steve (hacks the) Gibson\n\x1b[37m  <steve@stevegibson.com>\n\n");

	printf("\x1b[37m,-----------------------------------.\n");
                printf("|           In memory of            |\n");
                printf("|  Rebecca \"Burger Becky\" Heineman  |\n");
                printf("|           (1963-2025)             |\n");
	        printf("`-----------------------------------'\n");

	return 0;
}

void modules_register_wrappers(lua_State *L) {
	luaL_requiref(L, "sys", &luaopen_sys, 1);
	luaL_requiref(L, "keys", &luaopen_keys, 1);
	luaL_requiref(L, "fs", &luaopen_fs, 1);
	luaL_requiref(L, "term", &luaopen_term, 1);
	luaL_requiref(L, "draw", &luaopen_draw, 1);
	luaL_requiref(L, "colors", &luaopen_color, 1);
	luaL_requiref(L, "sound", &luaopen_sound, 1);
#ifdef PICOCALC_HAS_WIFI
	luaL_requiref(L, "wifi", &luaopen_wifi, 1);
	luaL_requiref(L, "socket", &luaopen_socket, 1);
#endif
	luaL_requiref(L, "psram", &luaopen_psram, 1);
	luaL_requiref(L, "gzip", &luaopen_gzip, 1);

	lua_register(L, "edit", l_fs_editor);
	lua_register(L, "credits", l_credits);
}
