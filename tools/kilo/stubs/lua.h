#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef struct lua_State lua_State;
#define LUA_OK 0
#define LUA_GCCOLLECT 2
int lua_gc(lua_State *L, int what, ...);
#define LUA_TSTRING 4
typedef const char *(*lua_Reader)(lua_State *L, void *data, size_t *size);
int lua_load(lua_State *L, lua_Reader reader, void *data, const char *name, const char *mode);
int lua_gettop(lua_State *L);
void lua_settop(lua_State *L, int index);
int lua_type(lua_State *L, int index);
int lua_pcall(lua_State *L, int nargs, int nresults, int msgh);
const char *lua_tostring(lua_State *L, int idx);
