#include <stdlib.h>
#include <malloc.h>

#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>

#include "../drivers/lcd.h"
#include "../drivers/draw.h"
#include "../drivers/fs.h"
#ifdef PC_STORAGE
#include "volume.h"
#endif
#include "modules.h"

#define spritesheet "Spritesheet"

static inline Spritesheet* l_checksprite(lua_State *L, int n) {
	return (Spritesheet*)luaL_checkudata(L, n, spritesheet);
}

Spritesheet* l_newsprite(lua_State *L) {
	Spritesheet* sprite = lua_newuserdata(L, sizeof(Spritesheet));
	// with no bitmap yet, so that the collector has nothing to free if filling the sheet in fails
	memset(sprite, 0, sizeof(Spritesheet));
	luaL_getmetatable(L, spritesheet);
	lua_setmetatable(L, -2);
	return sprite;
}

// a sheet whose bitmap is still there, which close and the collector take away
static Spritesheet* l_usablesprite(lua_State *L, int n) {
	Spritesheet* sprite = l_checksprite(L, n);
	if (!sprite->bitmap) luaL_error(L, "attempt to use a closed sprite sheet");
	return sprite;
}

// Sets the sheet's sizes and makes its bitmap. Returns NULL, or the reason it could not.
static const char* sprite_alloc(Spritesheet* sprite, lua_Integer width, lua_Integer height, lua_Integer count) {
	if (width < 1 || width > INT16_MAX || height < 1 || height > INT16_MAX) return "sprite size out of range";
	if (count < 1 || count > UINT8_MAX) return "a sprite sheet holds 1 to 255 sprites";
	// in 64 bits, as the largest sizes allowed multiply to more than 32 bits hold
	uint64_t bytes = (uint64_t)width * height * count * sizeof(Color);
	if (bytes > INT32_MAX) return "failed to allocate space for bitmap";
	sprite->bitmap = (Color*)malloc(bytes);
	if (!sprite->bitmap) return "failed to allocate space for bitmap";
	sprite->width = width;
	sprite->height = height;
	sprite->count = count;
	return NULL;
}

// the place in the bitmap of a pixel, with each of the three numbers wrapped into its range
static int sprite_pixel(Spritesheet* sprite, lua_Integer x, lua_Integer y, lua_Integer id) {
	x = (x % sprite->width + sprite->width) % sprite->width;
	y = (y % sprite->height + sprite->height) % sprite->height;
	id = (id % sprite->count + sprite->count) % sprite->count;
	return x + y * sprite->width + id * sprite->width * sprite->height;
}

static int l_draw_text(lua_State* L) {
	int x = luaL_checknumber(L, 1);
	int y = luaL_checknumber(L, 2);
	size_t len;
	const char* text = luaL_checklstring(L, 3, &len);
	Color fg = luaL_optinteger(L, 4, RGB(255,255,255));
	Color bg = luaL_optinteger(L, 5, RGB(0,0,0));
	u8 align = luaL_optinteger(L, 6, LCD_ALIGN_LEFT);
	lcd_draw_text(x, y, fg, bg, text, len, align);
	return 0;
}

static int l_draw_clear(lua_State* L) {
	draw_clear();
	return 0;
}

static int l_draw_buffer_enable(lua_State* L) {
	int mode = 0;
	if (lua_type(L, 1) == LUA_TBOOLEAN) {
		if (lua_toboolean(L, 1)) mode = 1;
	} else {
		mode = luaL_checkinteger(L, 1);
	}

	if (mode == LCD_BUFFERMODE_RAM) {
		lua_getglobal(L, "collectgarbage");
		lua_pcall(L, 0, 1, 0);
	}

	lua_pushboolean(L, lcd_buffer_enable(mode));
	return 1;
}

static int l_draw_buffer_blit(lua_State* L) {
	lcd_buffer_blit();
	return 0;
}

static int l_draw_buffer_mode(lua_State* L) {
	lua_pushinteger(L, lcd_get_buffer_mode());
	return 1;
}

static int l_draw_color_from_rgb(lua_State* L) {
	u8 r = luaL_checkinteger(L, 1);
	u8 g = luaL_checkinteger(L, 2);
	u8 b = luaL_checkinteger(L, 3);
	Color color = RGB(r, g, b);
	lua_pushinteger(L, color);  
	return 1;
}

static int l_draw_color_to_rgb(lua_State* L) {
	Color c = luaL_checkinteger(L, 1);
	u8 r = RED(c), g = GREEN(c), b = BLUE(c);
	lua_pushinteger(L, r);
	lua_pushinteger(L, g);
	lua_pushinteger(L, b);
	return 3;
}

static int l_draw_color_from_hsv(lua_State* L) {
	u8 h = luaL_checkinteger(L, 1);
	u8 s = luaL_checkinteger(L, 2);
	u8 v = luaL_checkinteger(L, 3);
	Color color = draw_color_from_hsv(h, s, v);
	lua_pushinteger(L, color);  
	return 1;
}

static int l_draw_color_to_hsv(lua_State* L) {
	Color c = luaL_checkinteger(L, 1);
	u8 h, s, v;
	draw_color_to_hsv(c, &h, &s, &v);
	lua_pushinteger(L, h);
	lua_pushinteger(L, s);
	lua_pushinteger(L, v);
	return 3;
}

static int l_draw_color_add(lua_State* L) {
	Color c1 = luaL_checkinteger(L, 1);
	Color c2 = luaL_checkinteger(L, 2);
	Color c = draw_color_add(c1, c2);
	lua_pushinteger(L, c);
	return 1;
}

static int l_draw_color_subtract(lua_State* L) {
	Color c1 = luaL_checkinteger(L, 1);
	Color c2 = luaL_checkinteger(L, 2);
	Color c = draw_color_subtract(c1, c2);
	lua_pushinteger(L, c);
	return 1;
}

static int l_draw_color_mul(lua_State* L) {
	Color c = luaL_checkinteger(L, 1);
	float factor = luaL_checknumber(L, 2);
	Color result = draw_color_mul(c, factor);
	lua_pushinteger(L, result);
	return 1;
}

static int l_draw_point(lua_State* L) {
	i16 x = luaL_checknumber(L, 1);
	i16 y = luaL_checknumber(L, 2);
	Color color = luaL_checkinteger(L, 3);
	draw_point(x, y, color);
	return 0;
}

static int l_draw_rect(lua_State* L) {
	i16 x = luaL_checknumber(L, 1);
	i16 y = luaL_checknumber(L, 2);
	i16 width = luaL_checknumber(L, 3);
	i16 height = luaL_checknumber(L, 4);
	Color color = luaL_checkinteger(L, 5);
	draw_rect(x, y, width, height, color);
	return 0;
}

static int l_draw_fill_rect(lua_State* L) {
	i16 x = luaL_checknumber(L, 1);
	i16 y = luaL_checknumber(L, 2);
	i16 width = luaL_checknumber(L, 3);
	i16 height = luaL_checknumber(L, 4);
	Color color = luaL_checkinteger(L, 5);
	draw_fill_rect(x, y, width, height, color);
	return 0;
}

static int l_draw_line(lua_State* L) {
	i16 x1 = luaL_checknumber(L, 1);
	i16 y1 = luaL_checknumber(L, 2);
	i16 x2 = luaL_checknumber(L, 3);
	i16 y2 = luaL_checknumber(L, 4);
	Color color = luaL_checkinteger(L, 5);
	draw_line(x1, y1, x2, y2, color);
	return 0;
}

static int l_draw_circle(lua_State* L) {
	i16 xm = luaL_checknumber(L, 1);
	i16 ym = luaL_checknumber(L, 2);
	i16 r = luaL_checknumber(L, 3);
	Color color = luaL_checkinteger(L, 4);
	draw_circle(xm, ym, r, color);
	return 0;
}

static int l_draw_fill_circle(lua_State* L) {
	i16 xm = luaL_checknumber(L, 1);
	i16 ym = luaL_checknumber(L, 2);
	i16 r = luaL_checknumber(L, 3);
	Color color = luaL_checkinteger(L, 4);
	draw_fill_circle(xm, ym, r, color);
	return 0;
}

static int l_draw_polygon(lua_State* L) {
	if (!lua_istable(L, 1)) return luaL_error(L, "Expected table for argument #1 (points)");
	int num_coords = luaL_len(L, 1);
	if (num_coords % 2 != 0) return luaL_error(L, "Points table must contain an even number of values (x, y pairs)");
	int n = num_coords;
	float *points = (float *) malloc(num_coords * sizeof(float));
	if (!points) return luaL_error(L, "Memory allocation failed");

	for (int i = 0; i < num_coords; ++i) {
		lua_rawgeti(L, 1, i + 1);
		if (!lua_isnumber(L, -1)) {
			free(points);
			return luaL_error(L, "Non-numeric value in points table at index %d", i + 1);
		}
		points[i] = lua_tonumber(L, -1);
		lua_pop(L, 1); 
	}

	Color color = luaL_checkinteger(L, 2);
	draw_polygon(n, points, color);
	// we trust draw_polygon to eventually free the array
	// because it will be needed on the second core
	//free(points);
	return 0;
}

static int l_draw_fill_polygon(lua_State* L) {
	if (!lua_istable(L, 1)) return luaL_error(L, "Expected table for argument #1 (points)");
	int num_coords = luaL_len(L, 1);
	if (num_coords % 2 != 0) return luaL_error(L, "Points table must contain an even number of values (x, y pairs)");
	// the number of coordinates, which is what the drawing function counts in
	int n = num_coords;
	float *points = (float *) malloc(num_coords * sizeof(float));
	if (!points) return luaL_error(L, "Memory allocation failed");

	for (int i = 0; i < num_coords; ++i) {
		lua_rawgeti(L, 1, i + 1);
		if (!lua_isnumber(L, -1)) {
			free(points);
			return luaL_error(L, "Non-numeric value in points table at index %d", i + 1);
		}
		points[i] = lua_tonumber(L, -1);
		lua_pop(L, 1); 
	}

	Color color = luaL_checkinteger(L, 2);
	draw_fill_polygon(n, points, color);
	//free(points);
	return 0;
}

static int l_draw_triangle_shaded(lua_State* L) {
	Color c1 = luaL_checkinteger(L, 1);
	float x1 = luaL_checknumber(L, 2);
	float y1 = luaL_checknumber(L, 3);
	Color c2 = luaL_checkinteger(L, 4);
	float x2 = luaL_checknumber(L, 5);
	float y2 = luaL_checknumber(L, 6);
	Color c3 = luaL_checkinteger(L, 7);
	float x3 = luaL_checknumber(L, 8);
	float y3 = luaL_checknumber(L, 9);
	draw_triangle_shaded(c1, x1, y1, c2, x2, y2, c3, x3, y3);
	return 0;
}

/* BMP loading */

typedef struct __attribute__((__packed__)) {
	unsigned char fileMarker1;
	unsigned char fileMarker2;
	unsigned int   bfSize;
	uint16_t unused1;
	uint16_t unused2;
	unsigned int   imageDataOffset;
} FILEHEADER;

typedef struct __attribute__((__packed__)) {
	unsigned int   biSize;
	int            width;
	int            height;
	uint16_t planes;
	uint16_t bitPix;
	unsigned int   biCompression;
	unsigned int   biSizeImage;
	int            biXPelsPerMeter;
	int            biYPelsPerMeter;
	unsigned int   biClrUsed;
	unsigned int   biClrImportant;
} INFOHEADER;

typedef struct __attribute__((__packed__)) {
	unsigned char  b;
	unsigned char  g;
	unsigned char  r;
} IMAGE;

static bool bmp_read(FIL* file, void* dest, UINT size) {
	UINT got;
	return f_read(file, dest, size, &got) == FR_OK && got == size;
}

static int l_draw_load_spritesheet_bmp(lua_State* L) {
	const char* filename = luaL_checkstring(L, 1);
	int spr_width = luaL_optinteger(L, 2, 0);
	int spr_height = luaL_optinteger(L, 3, 0);
	Color spr_mask = luaL_optinteger(L, 4, RGB(255, 0, 255));
	Spritesheet* sprite = l_newsprite(L);
	FIL file;
	FILEHEADER fh;
	INFOHEADER ih;

	FRESULT res = f_open(&file, filename, FA_READ);
	if (res != FR_OK) return luaL_error(L, fs_error_strings[res]);
	const char* problem = "invalid or unsupported BMP format";
	if (!bmp_read(&file, &fh, sizeof fh) || !bmp_read(&file, &ih, sizeof ih)) goto fail;
	if (fh.fileMarker1 != 'B' || fh.fileMarker2 != 'M' || ih.biSize < sizeof ih || ih.planes != 1 ||
		(ih.bitPix != 24 && ih.bitPix != 32)) goto fail;
	// Also accept 32-bit BI_BITFIELDS files with the usual BGR byte order.
	if (ih.biCompression != 0) {
		uint32_t masks[3];
		if (ih.biCompression != 3 || ih.bitPix != 32 || !bmp_read(&file, masks, sizeof masks) ||
			masks[0] != 0xff0000 || masks[1] != 0xff00 || masks[2] != 0xff) goto fail;
	}

	// A negative height denotes top-down storage, which we don't support.
	if (ih.width < 1 || ih.width > INT16_MAX || ih.height < 1 || ih.height > INT16_MAX) goto fail;
	int bytes = ih.bitPix / 8;
	int stride = (ih.width * bytes + 3) & ~3;
	if (fh.imageDataOffset < f_tell(&file) || fh.imageDataOffset < sizeof fh + (uint64_t)ih.biSize ||
		fh.imageDataOffset + (uint64_t)stride * ih.height > f_size(&file)) goto fail;

	if (spr_width == 0) spr_width = ih.width;
	if (spr_height == 0) spr_height = ih.height;
	if (spr_width < 1 || spr_height < 1 || ih.width % spr_width != 0 || ih.height % spr_height != 0) {
		problem = "image size is not a multiple of sprite size";
		goto fail;
	}

	int across = ih.width / spr_width;
	sprite->mask = spr_mask;
	problem = sprite_alloc(sprite, spr_width, spr_height, across * (ih.height / spr_height));
	if (problem) goto fail;

	// Read in file order. A small fixed buffer also consumes the unused alpha byte.
	problem = "could not read BMP pixels";
	if (f_lseek(&file, fh.imageDataOffset) != FR_OK) goto fail;
	for (int y = ih.height - 1; y >= 0; --y) {
		u8 block[96];
		for (int x = 0; x < ih.width;) {
			int n = sizeof block / bytes;
			if (n > ih.width - x) n = ih.width - x;
			if (!bmp_read(&file, block, n * bytes)) goto fail;
			for (int i = 0; i < n; ++i, ++x) {
				const u8* px = &block[i * bytes];
				int id = (y / spr_height) * across + x / spr_width;
				int dest = (id * spr_height + y % spr_height) * spr_width + x % spr_width;
				sprite->bitmap[dest] = RGB(px[2], px[1], px[0]);
			}
		}
		int pad = stride - ih.width * bytes;
		if (pad && !bmp_read(&file, block, pad)) goto fail;
	}
	f_close(&file);
	return 1;

fail:
	f_close(&file);
	free(sprite->bitmap);
	sprite->bitmap = NULL;
	return luaL_error(L, "%s", problem);
}

static int l_draw_load_spritesheet(lua_State* L) {
	const char* filename = luaL_checkstring(L, 1);
	FIL file;

	FRESULT res = f_open(&file, filename, FA_READ);
	if (res != FR_OK) return luaL_error(L, fs_error_strings[res]);
	
	Spritesheet* sprite = l_newsprite(L);

	// the sizes are checked before they reach the sheet, as the file may hold anything
	i16 width = 0, height = 0;
	u8 count = 0;
	UINT got = 0;
	res = f_read(&file, &width, sizeof(width), &got);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }
	res = f_read(&file, &height, sizeof(height), &got);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }
	res = f_read(&file, &count, sizeof(count), &got);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }
	res = f_read(&file, &sprite->mask, sizeof(sprite->mask), &got);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }

	const char* problem = sprite_alloc(sprite, width, height, count);
	if (problem) { f_close(&file); return luaL_error(L, problem); }

	UINT bitmap_size = sprite->width * sprite->height * sprite->count * sizeof(Color);
	res = f_read(&file, sprite->bitmap, bitmap_size, &got);
	f_close(&file);
	if (res != FR_OK) return luaL_error(L, fs_error_strings[res]);
	if (got != bitmap_size) return luaL_error(L, "sprite file is shorter than its sizes say");

	return 1;
}

static int l_draw_new_spritesheet(lua_State* L) {
	lua_Integer spr_width = luaL_optinteger(L, 1, 16);
	lua_Integer spr_height = luaL_optinteger(L, 2, 16);
	lua_Integer spr_count = luaL_optinteger(L, 3, 1);
	Color spr_mask = luaL_optinteger(L, 4, RGB(255, 0, 255));
		
	Spritesheet* sprite = l_newsprite(L);
	sprite->mask = spr_mask;

	const char* problem = sprite_alloc(sprite, spr_width, spr_height, spr_count);
	if (problem) return luaL_error(L, problem);
	memset(sprite->bitmap, 0, sprite->width * sprite->height * sprite->count * sizeof(Color));

	return 1;
}

static int l_draw_sprite_save(lua_State* L) {
	Spritesheet* sprite = l_usablesprite(L, 1);
	const char* filename = luaL_checkstring(L, 2);
	FIL file;

	FRESULT res = f_open(&file, filename, FA_WRITE | FA_CREATE_ALWAYS);
	if (res != FR_OK) return luaL_error(L, fs_error_strings[res]);
	
	res = f_write(&file, &sprite->width, sizeof(sprite->width), NULL);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }
	res = f_write(&file, &sprite->height, sizeof(sprite->height), NULL);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }
	res = f_write(&file, &sprite->count, sizeof(sprite->count), NULL);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }
	res = f_write(&file, &sprite->mask, sizeof(sprite->mask), NULL);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }

	int bitmap_size = sprite->width * sprite->height * sprite->count * sizeof(Color);
	res = f_write(&file, sprite->bitmap, bitmap_size, NULL);
	if (res != FR_OK) { f_close(&file); return luaL_error(L, fs_error_strings[res]); }

	f_close(&file);

	return 0;
}

static int l_draw_sprite_getsize(lua_State* L) {
	Spritesheet* sprite = l_checksprite(L, 1);

	lua_pushinteger(L, sprite->width);
	lua_pushinteger(L, sprite->height);
	lua_pushinteger(L, sprite->count);
	return 3;
}

static int l_draw_sprite_getmask(lua_State* L) {
	Spritesheet* sprite = l_checksprite(L, 1);

	lua_pushinteger(L, sprite->mask);
	return 1;
}

static int l_draw_sprite_setmask(lua_State* L) {
	Spritesheet* sprite = l_checksprite(L, 1);
	Color color = luaL_checkinteger(L, 2);

	sprite->mask = color;
	return 0;
}

static int l_draw_sprite_getpixel(lua_State* L) {
	Spritesheet* sprite = l_usablesprite(L, 1);
	lua_Integer x = luaL_checkinteger(L, 2);
	lua_Integer y = luaL_checkinteger(L, 3);
	lua_Integer spriteid = luaL_optinteger(L, 4, 0);

	lua_pushinteger(L, sprite->bitmap[sprite_pixel(sprite, x, y, spriteid)]);
	return 1;
}

static int l_draw_sprite_setpixel(lua_State* L) {
	Spritesheet* sprite = l_usablesprite(L, 1);
	lua_Integer x = luaL_checkinteger(L, 2);
	lua_Integer y = luaL_checkinteger(L, 3);
	Color color = luaL_checkinteger(L, 4);
	lua_Integer spriteid = luaL_optinteger(L, 5, 0);

	sprite->bitmap[sprite_pixel(sprite, x, y, spriteid)] = color;
	return 0;
}

static int l_draw_free_spritesheet(lua_State* L) {
	Spritesheet* sprite = l_checksprite(L, 1);

	if(sprite->bitmap) free(sprite->bitmap);
	sprite->bitmap = NULL;

	return 0;
}

static int l_draw_sprite_blit(lua_State* L) {
	Spritesheet* sprite = l_usablesprite(L, 1);
	i16 x = luaL_checkinteger(L, 2);
	i16 y = luaL_checkinteger(L, 3);
	u8 spriteid = luaL_optinteger(L, 4, 0);
	u8 flip = luaL_optinteger(L, 5, 0);

	draw_sprite(x, y, sprite, spriteid, flip);

	return 0;
}

static int l_draw_screenshot(lua_State* L) {
	const char* filename = luaL_checkstring(L, 1);
	int result = lcd_screenshot(filename);

	if (result == 0) {
		lua_pushboolean(L, 1);
		return 1;
	}

	lua_pushnil(L);
	switch (result) {
		case -1:
			lua_pushstring(L, "Screenshot requires buffer mode (PSRAM or RAM). Use draw.enableBuffer(1) first.");
			break;
		case -2:
			lua_pushstring(L, "Failed to create file");
			break;
		case -3:
			lua_pushstring(L, "Failed to write to file");
			break;
		default:
			lua_pushstring(L, "Screenshot failed");
			break;
	}
	return 2;
}

static int l_draw_show_bmp(lua_State* L) {
	const char* filename = luaL_checkstring(L, 1);
	int x = luaL_optinteger(L, 2, 0);
	int y = luaL_optinteger(L, 3, 0);

	int result = lcd_show_bmp(filename, x, y);
	if (result == 0) {
		lua_pushboolean(L, 1);
		return 1;
	}

	lua_pushnil(L);
	switch (result) {
		case -1:
			lua_pushstring(L, "Cannot open file");
			break;
		case -2:
			lua_pushstring(L, "Invalid or unsupported BMP format");
			break;
		case -3:
			lua_pushstring(L, "Error reading file");
			break;
		default:
			lua_pushstring(L, "Unknown error");
			break;
	}
	return 2;
}

int luaopen_draw(lua_State *L) {
	static const luaL_Reg drawlib_f [] = {
		{"text", l_draw_text},
		{"clear", l_draw_clear},
		{"point", l_draw_point},
		{"rect", l_draw_rect},
		{"rectFill", l_draw_fill_rect},
		{"line", l_draw_line},
		{"circle", l_draw_circle},
		{"circleFill", l_draw_fill_circle},
		{"polygon", l_draw_polygon},
		{"polygonFill", l_draw_fill_polygon},
		{"triangle", l_draw_triangle_shaded},
		{"enableBuffer", l_draw_buffer_enable},
		{"blitBuffer", l_draw_buffer_blit},
		{"getBufferMode", l_draw_buffer_mode},
		{"screenshot", l_draw_screenshot},
		{"showBMP", l_draw_show_bmp},
		{"newSprites", l_draw_new_spritesheet},
		{"loadSprites", l_draw_load_spritesheet},
		{"loadBMPSprites", l_draw_load_spritesheet_bmp},
		{NULL, NULL}
	};
	
	static const luaL_Reg drawlib_spritemeta[] = {
		{"__index", NULL},
		{"blit", l_draw_sprite_blit},
		{"getSize", l_draw_sprite_getsize},
		{"getPixel", l_draw_sprite_getpixel},
		{"setPixel", l_draw_sprite_setpixel},
		{"getMask", l_draw_sprite_getmask},
		{"setMask", l_draw_sprite_setmask},
		{"save", l_draw_sprite_save},
		{"__gc", l_draw_free_spritesheet},
		{"__close", l_draw_free_spritesheet},
		{NULL, NULL}
	};
	
	luaL_newlib(L, drawlib_f);

	luaL_newmetatable(L, spritesheet);
	luaL_setfuncs(L, drawlib_spritemeta, 0);
	lua_pushvalue(L, -1);
	lua_setfield(L, -2, "__index");
	lua_setfield(L, -2, spritesheet);

	lua_pushintegerconstant(L, "flip_horizontal", DRAW_MIRROR_H);
	lua_pushintegerconstant(L, "flip_vertical", DRAW_MIRROR_V);
	lua_pushintegerconstant(L, "flip_both", DRAW_MIRROR_H | DRAW_MIRROR_V);
	lua_pushintegerconstant(L, "align_left", LCD_ALIGN_LEFT);
	lua_pushintegerconstant(L, "align_center", LCD_ALIGN_CENTER);
	lua_pushintegerconstant(L, "align_right", LCD_ALIGN_RIGHT);
	
	return 1;
}

int luaopen_color(lua_State *L) {
	static const luaL_Reg colorlib_f [] = {
		{"fromRGB", l_draw_color_from_rgb},
		{"toRGB", l_draw_color_to_rgb},
		{"fromHSV", l_draw_color_from_hsv},
		{"toHSV", l_draw_color_to_hsv},
		{"add", l_draw_color_add},
		{"subtract", l_draw_color_subtract},
		{"multiply", l_draw_color_mul},
		{NULL, NULL}
	};
	
	luaL_newlib(L, colorlib_f);

	lua_pushintegerconstant(L, "white", RGB(240, 240, 240));
	lua_pushintegerconstant(L, "orange", RGB(242, 178, 51));
	lua_pushintegerconstant(L, "magenta", RGB(229, 127, 216));
	lua_pushintegerconstant(L, "lightBlue", RGB(153, 178, 242));
	lua_pushintegerconstant(L, "yellow", RGB(222, 222, 108));
	lua_pushintegerconstant(L, "lime", RGB(127, 204, 25));
	lua_pushintegerconstant(L, "pink", RGB(242, 178, 204));
	lua_pushintegerconstant(L, "gray", RGB(76, 76, 76));
	lua_pushintegerconstant(L, "lightGray", RGB(153, 153, 153));
	lua_pushintegerconstant(L, "cyan", RGB(76, 153, 178));
	lua_pushintegerconstant(L, "purple", RGB(178, 102, 229));
	lua_pushintegerconstant(L, "blue", RGB(51, 102, 204));
	lua_pushintegerconstant(L, "brown", RGB(127, 102, 76));
	lua_pushintegerconstant(L, "green", RGB(87, 166, 78));
	lua_pushintegerconstant(L, "red", RGB(204, 76, 76));
	lua_pushintegerconstant(L, "black", RGB(17, 17, 17));
	
	return 1;
}
