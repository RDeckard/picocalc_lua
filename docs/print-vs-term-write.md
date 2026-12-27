# Choosing between `print()` and `term.write()`

Use `print()` to inspect values at `lua>`. It separates arguments with a tab and adds a newline. Use [`term.write()`](API.md#writetext) when building a prompt or updating part of the screen. It writes one string or number at the cursor and leaves the cursor just after the text.

```lua
term.write("Score: ")
term.write(42)
print()
print("Ready", true)
```

The first line reads `Score: 42`. The empty `print()` ends it. The next line contains `Ready` and `true` separated by a tab.

## How output reaches the screen

- Lua’s [`print`](../submodules/lua-5.5.1/src/lbaselib.c) uses `luaL_tolstring` on each value, then writes the values, separators and newline through standard output. It can call a value’s `__tostring` method.
- The [`term.write` binding](../picolua-api/term.c) takes an existing string directly. A number is converted to a string. For other values, use `tostring` first.

Both paths reach the [terminal driver](../drivers/term.c), which handles ANSI escapes, the LCD and the [serial console](serial-console.md). If a loop already has a formatted string, one `term.write` call can send the whole string. Concatenating values to build that string can itself allocate memory.
