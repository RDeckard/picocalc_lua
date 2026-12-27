# Lua 5.5 quick reference for PicoCalc

Try a single expression such as `6 * 7` at `lua>`. For a multi-line example, type `edit()` and press **Enter**, then type the example in the editor and press **F5**. Each block below is a separate program.

[Getting started](Getting%20Started.md) · [PicoLua API](API.md) · [Lua 5.5 manual](https://www.lua.org/manual/5.5/)

## Values, variables and comments

```lua
-- A comment lasts until the end of the line.
--[[ A longer comment
     can span several lines. ]]
local two, four = 2, 4
local message = "Answer"
print(message .. " = " .. (two + four) * 7)
print(type(message), type(two))  -- string, number
```

Use `local` for names you only need in the current block. Each line at the prompt runs as a separate chunk, so use a global such as `n = 6` to keep a value for the next command. Restarting clears the session.

| Operation | Lua |
|---|---|
| Add, subtract, multiply, divide | `+`, `-`, `*`, `/` |
| Floor division, remainder, power | `//`, `%`, `^` |
| Equal, unequal | `==`, `~=` |
| Compare | `<`, `<=`, `>`, `>=` |
| Combine conditions | `and`, `or`, `not` |
| Concatenate, get length | `..`, `#` |

Only `false` and `nil` count as false in a condition. Both `0` and `""` count as true.

## Conditions and loops

```lua
for n = 1, 5 do
  if n == 1 then
    print("first")
  elseif n < 5 then
    print(n)
  else
    print("last")
  end
end
```

The optional third number in a `for` loop is the step. Use `break` to leave a loop early. A `repeat` loop always runs its body at least once.

```lua
for n = 6, 2, -2 do print(n) end  -- 6, 4, 2

local n = 0
while n < 3 do
  n = n + 1
end
repeat
  print(n)
  n = n - 1
until n == 0
```

## Tables and sequences

Tables can store named fields and numbered entries. For a sequence, start at index 1 and keep the entries consecutive. Use `ipairs` for a sequence in order, or `pairs` for all fields in unspecified order.

```lua
local point = {x = 20, y = 10}
print(point.x, point["y"])
for key, value in pairs(point) do
  print(key, value)
end

local names = {"Lee", "Ana"}
table.insert(names, "Jo")
table.sort(names)
print(names[1], #names)  -- Ana, 3
for i, name in ipairs(names) do
  print(i, name)
end
table.remove(names, 2)
print(table.concat(names, ", "))  -- Ana, Lee
```

## Functions

```lua
local function square(n)
  return n * n
end

local function report(label, ...)
  print(label, ...)
end

report("squares", square(2), square(3))
print "Hello"  -- same as print("Hello")
```

A call with one string or table literal can omit the parentheses. Use them for other arguments.

## Methods and metatables

A colon passes the object as the first argument. For example, `a:withdraw(200)` calls `a.withdraw(a, 200)`. Here each account has its own balance. Lua looks up missing methods in `Account` through the `__index` field of its metatable.

```lua
local Account = {}
Account.__index = Account

function Account:new(balance)
  return setmetatable({balance = balance or 0}, self)
end

function Account:withdraw(amount)
  self.balance = self.balance - amount
end

function Account:__tostring()
  return "Balance: " .. self.balance
end

local a = Account:new(9000)
a:withdraw(200)
print(a)  -- Balance: 8800
```

Other metamethods include `__newindex` for assignments to missing fields, `__add` for addition and `__mul` for multiplication. `rawget` and `rawset` access a table directly.

## Strings and numbers

```lua
local s = "Hello"
print(s:upper(), s:sub(1, 2), #s)
print(s:find("ll"))  -- 3, 4
for word in ("one two"):gmatch("%a+") do
  print(word)
end
print(tonumber("8f", 16))  -- 143
print(math.sqrt(144))       -- 12
print(math.floor(7 / 2))    -- 3
```

`#s` counts bytes. Use `utf8.len(s)` to count UTF-8 code points. PicoLua uses 32-bit integers and 32-bit floating-point numbers.

## Files and the PicoCalc

PicoLua uses [`fs`](API.md#fs---filesystem) for file access. The standard `io` library is disabled. Save [the first script](../README.md#usage) as `A:/demo.lua` before trying this example.

```lua
local file <close> = fs.open("A:/demo.lua", "r")
print(file:readAll())
```

The file closes when the block ends. Use `dofile("A:/demo.lua")` at the prompt to run the file. `loadfile` compiles a file and returns a function you can call later. Use `B:/` or omit the drive letter for files on the SD card.

Check [`sys.board` and `sys.version`](API.md#board) for your module and firmware. To return to the SD menu, type `bootloader` on the PicoCalc keyboard at `lua>` or call [`sys.bootloader()`](API.md#bootloader) from a program. Save first. A restart loses variables.
