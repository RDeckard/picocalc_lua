#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>

#include "ff.h"

#include "../drivers/fs.h"

#define filehandle "FileHandle"

static FIL* checkfile(lua_State *L) {
	void *ud = luaL_checkudata(L, 1, filehandle);
	luaL_argcheck(L, ud != NULL, 1, "'FileHandle' expected");
	return (FIL*)ud;
}

//f_open - Open/Create a file
static int l_fs_open(lua_State* L) {
	const TCHAR* path = luaL_checkstring(L, 1);

	static const BYTE modes[] = {
		FA_READ,
		FA_READ | FA_WRITE,
		FA_CREATE_ALWAYS | FA_WRITE,
		FA_CREATE_ALWAYS | FA_WRITE | FA_READ,
		FA_OPEN_APPEND | FA_WRITE,
		FA_OPEN_APPEND | FA_WRITE | FA_READ,
		FA_CREATE_NEW | FA_WRITE,
		FA_CREATE_NEW | FA_WRITE | FA_READ
	};
	static const char *const modenames[] = {
		"r",
		"r+",
		"w",
		"w+",
		"a",
		"a+",
		"wx",
		"w+x"
	};
	
	BYTE mode = luaL_checkoption(L, 2, "r", modenames);

	FIL* fp = lua_newuserdata(L, sizeof(FIL));
	luaL_getmetatable(L, filehandle);
	lua_setmetatable(L, -2);
	FRESULT result = f_open(fp, path, modes[mode]);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	return 1;
}

//f_close - Close an open file
static int l_fs_close(lua_State* L) {
	FIL* fp = checkfile(L);
	if (fp && fp->obj.fs) {
		FRESULT result = f_close(fp);
		if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	}
	return 0;
}

static int push_read(lua_State* L, FIL* fp, UINT to_read) {
	if (to_read >= INT32_MAX) return luaL_error(L, "not enough memory");

	// a Lua buffer is collected for and freed on errors, which malloc is not; the extra byte is Lua's terminator
	luaL_Buffer b;
	char* buffer = luaL_buffinitsize(L, &b, (size_t)to_read + 1);
	UINT read;

	FRESULT result = f_read(fp, buffer, to_read, &read);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);

	if (read > 0) {
		luaL_pushresultsize(&b, read);
	} else {
		lua_pushnil(L);
	}
	return 1;
}

//f_read - Read data from the file
static int l_fs_read(lua_State* L) {
	FIL* fp = checkfile(L);
	return push_read(L, fp, luaL_optinteger(L, 2, 1));
}

// read entire file into a string
static int l_fs_readAll(lua_State* L) {
	FIL* fp = checkfile(L);
	return push_read(L, fp, f_size(fp));
}

static int push_bytes(lua_State* L) {
	lua_pushlstring(L, lua_touserdata(L, 1), lua_tointeger(L, 2));
	return 1;
}

// read until newline
static int l_fs_readLine(lua_State* L) {
	FIL* fp = checkfile(L);

	UINT read;
	char* buffer = NULL;
	FRESULT res = fs_readline(fp, &buffer, &read);
	if (res != FR_OK) { free(buffer); return luaL_error(L, fs_error_strings[res]); }

	if (!buffer) {
		lua_pushnil(L);
		return 1;
	}

	// in a protected call, so that the line's buffer is freed when there is no memory for the string
	lua_pushcfunction(L, push_bytes);
	lua_pushlightuserdata(L, buffer);
	lua_pushinteger(L, read);
	int status = lua_pcall(L, 2, 1, 0);
	free(buffer);
	if (status != LUA_OK) return lua_error(L);
	return 1;
}

// a size past what Lua's 32-bit integers hold goes as a float, which is near it and not negative
static void push_size(lua_State* L, FSIZE_t size) {
	if (size <= INT32_MAX) lua_pushinteger(L, (lua_Integer)size);
	else lua_pushnumber(L, (lua_Number)size);
}

//f_write - Write data to the file
static int l_fs_write(lua_State* L) {
	FIL* fp = checkfile(L);
	int to_write;
	const char* buffer = luaL_checklstring(L, 2, &to_write);
	UINT written;
	
	FRESULT result = f_write(fp, buffer, to_write, &written);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);

	lua_pushinteger(L, written);
	return 1;
}

// write data and append newline
static int l_fs_writeLine(lua_State* L) {
	FIL* fp = checkfile(L);
	int to_write;
	const char* buffer = luaL_checklstring(L, 2, &to_write);
	UINT written;

	FRESULT result = fs_writeline(fp, buffer, to_write, &written);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);

	lua_pushinteger(L, written);
	return 1;
}

//f_lseek - Move read/write pointer, Expand size
static int l_fs_seek(lua_State* L) {
	static const int mode[] = {SEEK_SET, SEEK_CUR, SEEK_END};
	static const char *const modenames[] = {"set", "cur", "end", NULL};
	FIL* fp = checkfile(L);
	int op = 1;
	lua_Integer offset = 0;
	if (lua_type(L, 2) == LUA_TNUMBER) {
		offset = luaL_optinteger(L, 2, 0);
	} else {
		op = luaL_checkoption(L, 2, "cur", modenames);
		offset = luaL_optinteger(L, 3, 0);
	}

	// signed and wider than a file position, so a place before the start of the file shows as
	// negative instead of wrapping round to one far past the end
	int64_t target = offset;
	if (mode[op] == SEEK_CUR) target += fp->fptr;
	else if (mode[op] == SEEK_END) target += f_size(fp);
	if (target < 0) return luaL_error(L, "seek to before the start of the file");

	if ((FSIZE_t)target != fp->fptr) {
		FRESULT result = f_lseek(fp, (FSIZE_t)target);
		if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	}

	lua_pushinteger(L, fp->fptr);
	return 1;
}

//f_sync - Flush cached data
static int l_fs_flush(lua_State* L) {
	FIL* fp = checkfile(L);
	FRESULT result = f_sync(fp);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	return 0;
}

//Directory Access
static int l_fs_list(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);

	DIR dp;
	FRESULT result = f_opendir(&dp, path);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);

	FILINFO fp;
	result = f_readdir(&dp, &fp);
	if (result != FR_OK) {
		f_closedir(&dp);
		return luaL_error(L, fs_error_strings[result]);
	}

	lua_newtable(L);
	int i = 0;
	
	while (result == FR_OK && fp.fname[0] != 0) {
		lua_newtable(L);
		lua_pushstring(L, fp.fname);
		lua_setfield(L, -2, "name");
		push_size(L, fp.fsize);
		lua_setfield(L, -2, "size");
		lua_pushboolean(L, fp.fattrib & AM_DIR);
		lua_setfield(L, -2, "isDir");
		lua_rawseti(L, -2, ++i);
		result = f_readdir(&dp, &fp);
	}
	
	f_closedir(&dp);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);

	return 1;
}

//File and Directory Management
//f_stat - Check existance of a file or sub-directory
static int l_fs_getSize(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	FILINFO info;
	FRESULT result = f_stat(path, &info);
	if (result != FR_OK || info.fname[0] == 0) return luaL_error(L, fs_error_strings[result]);
	push_size(L, info.fsize);
	return 1;
}

// is path a directory?
static int l_fs_isDir(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	FILINFO info;
	FRESULT result = f_stat(path, &info);
	if (result != FR_OK || info.fname[0] == 0) return luaL_error(L, fs_error_strings[result]);
	lua_pushboolean(L, info.fattrib & AM_DIR);
	return 1;
}

// is path read only?
static int l_fs_isReadOnly(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	FILINFO info;
	FRESULT result = f_stat(path, &info);
	if (result != FR_OK || info.fname[0] == 0) return luaL_error(L, fs_error_strings[result]);
	lua_pushboolean(L, info.fattrib & AM_RDO);
	return 1;
}

// does path exist?
static int l_fs_exists(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	lua_pushboolean(L, fs_exists(path));
	return 1;
}

// return attributes table like cc
static int l_fs_attribs(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	FILINFO info;
	FRESULT result = f_stat(path, &info);
	if (result != FR_OK || info.fname[0] == 0) return luaL_error(L, fs_error_strings[result]);
	lua_newtable(L);
	push_size(L, info.fsize);
	lua_setfield(L, -2, "size");
	lua_pushboolean(L, info.fattrib & AM_DIR);
	lua_setfield(L, -2, "isDir");
	lua_pushboolean(L, info.fattrib & AM_RDO);
	lua_setfield(L, -2, "isReadOnly");
	lua_pushinteger(L, info.fdate);
	lua_setfield(L, -2, "date");
	lua_pushinteger(L, info.ftime);
	lua_setfield(L, -2, "time");
	return 1;
}

//f_unlink - Remove a file or sub-directory
static int l_fs_delete(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	FRESULT result = f_unlink(path);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	return 0;
}

//f_rename - Rename/Move a file or sub-directory
static int l_fs_rename(lua_State* L) {
	const char* old_path = luaL_checkstring(L, 1);
	const char* new_path = luaL_checkstring(L, 2);
	FRESULT result = f_rename(old_path, new_path);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	return 0;
}

#define COPY_BUFFER_SIZE 8192

static int l_fs_copy(lua_State* L) {
	const char* src_path = luaL_checkstring(L, 1);
	const char* tgt_path = luaL_checkstring(L, 2);
	FIL src, tgt;
	FRESULT result;
	UINT read, written;
	// from Lua's heap: on the C stack it would leave too little for the calls below it
	char* buffer = lua_newuserdatauv(L, COPY_BUFFER_SIZE, 0);

	result = f_open(&src, src_path, FA_READ);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	result = f_open(&tgt, tgt_path, FA_CREATE_NEW | FA_WRITE);
	if (result != FR_OK) {
		f_close(&src);
		return luaL_error(L, fs_error_strings[result]);
	}

	bool full = false;
	while (result == FR_OK && !full && !f_eof(&src)) {
		result = f_read(&src, buffer, COPY_BUFFER_SIZE, &read);
		if (result != FR_OK) break;
		result = f_write(&tgt, buffer, read, &written);
		// a full card is not an error to FatFs: it writes what fits
		full = result == FR_OK && written < read;
	}

	f_close(&src);
	FRESULT closed = f_close(&tgt);
	if (result == FR_OK) result = closed;
	if (result != FR_OK || full) {
		// the target was created by this call, so nothing older is lost with it
		f_unlink(tgt_path);
		return luaL_error(L, full ? "the card is full" : fs_error_strings[result]);
	}

	return 0;
}

//f_mkdir - Create a sub-directory
static int l_fs_mkdir(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	FRESULT result = f_mkdir(path);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);
	return 0;
}


//Volume Management and System Configuration
//f_getfree - Get free space on the volume
static int l_fs_getfree(lua_State* L) {
	const char* path = luaL_optstring(L, 1, "");

	FATFS *fs;
	DWORD fre_clust, fre_sect, tot_sect;

	FRESULT result = f_getfree(path, &fre_clust, &fs);
	if (result != FR_OK) return luaL_error(L, fs_error_strings[result]);

	DWORD total_sectors = (fs->n_fatent - 2) * fs->csize;
	DWORD free_sectors = fre_clust * fs->csize;

	lua_pushinteger(L, free_sectors / 2);
	lua_pushinteger(L, total_sectors / 2);
	return 2;
}

/*
complete(...)	Provides completion for a file or directory name, suitable for use with _G.read.
find(path)	Searches for files matching a string with wildcards.
isDriveRoot(path)	Returns true if a path is mounted to the parent filesystem.
-list(path)	Returns a list of files in a directory.
combine(path, ...)	Combines several parts of a path into one full path, adding separators as needed.
getName(path)	Returns the file name portion of a path.
getDir(path)	Returns the parent directory portion of a path.
-getSize(path)	Returns the size of the specified file.
-exists(path)	Returns whether the specified path exists.
-isDir(path)	Returns whether the specified path is a directory.
-isReadOnly(path)	Returns whether a path is read-only.
-makeDir(path)	Creates a directory, and any missing parents, at the specified path.
-move(path, dest)	Moves a file or directory from one path to another.
-copy(path, dest)	Copies a file or directory to a new path.
-delete(path)	Deletes a file or directory.
-open(path, mode)	Opens a file for reading or writing at a path.
getDrive(path)	Returns the name of the mount that the specified path is located on.
-getFreeSpace(path)	Returns the amount of free space available on the drive the path is located on.
getCapacity(path)	Returns the capacity of the drive the path is located on.
-attributes(path)	Get attributes about a specific file or folder.
*/

int luaopen_fs(lua_State *L) {
	static const luaL_Reg fslib_m[] = {
		{"read", l_fs_read},
		{"readAll", l_fs_readAll},
		{"readLine", l_fs_readLine},
		{"seek", l_fs_seek},
		{"write", l_fs_write},
		{"writeLine", l_fs_writeLine},
		{"flush", l_fs_flush},
		{"close", l_fs_close},
		{"__gc", l_fs_close},
		{"__close", l_fs_close}, // lets Lua code use "local f <close> = fs.open(...)"
		{NULL, NULL}
	};
	
	static const luaL_Reg fslib_f [] = {
		{"open", l_fs_open},
		{"list", l_fs_list},
		{"makeDir", l_fs_mkdir},
		{"getSize", l_fs_getSize},
		{"isDir", l_fs_isDir},
		{"isReadOnly", l_fs_isReadOnly},
		{"attributes", l_fs_attribs},
		{"exists", l_fs_exists},
		{"delete", l_fs_delete},
		{"move", l_fs_rename},
		{"copy", l_fs_copy},
		{"getFreeSpace", l_fs_getfree},
		{NULL, NULL}
	};
	
	luaL_newlib(L, fslib_f);

	luaL_newmetatable(L, filehandle);
	luaL_setfuncs(L, fslib_m, 0);
	lua_pushvalue(L, -1);
	lua_setfield(L, -2, "__index");

	lua_setfield(L, -2, filehandle);
	
	return 1;
}