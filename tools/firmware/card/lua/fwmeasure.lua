-- Memory and speed figures for a firmware, run in picocalc-sim by tools/firmware/measure.sh in
-- place of main.lua, so the heap holds nothing but the firmware's own modules. Written to
-- /fwmeasure.txt. Works under Lua 5.4 as well as 5.5, for comparing firmware built with either.

local free0, total, count0 = sys.freeMemory(), sys.totalMemory(), collectgarbage("count")
local out = fs.open("/fwmeasure.txt", "w")
local fmt = string.format
local function P(s)
  out:write(s .. "\n")
  out:flush()
  print(s:sub(1, 52))
end
P(fmt("%s  heap %d  free before main.lua %d  lua count %.0f", _VERSION, total, free0, count0 * 1024))

local function settle() collectgarbage() collectgarbage() end
local function lua_bytes() settle() return math.floor(collectgarbage("count") * 1024 + 0.5) end

local function cost(name, n, build)
  local b, hb = lua_bytes(), sys.freeMemory()
  local keep = build(n)
  local a, ha = lua_bytes(), sys.freeMemory()
  P(fmt("%-26s lua %7d (%6.1f/item)  heap %7d (%6.1f/item)", name, a - b, (a - b) / n, hb - ha, (hb - ha) / n))
  keep = nil
end

P("-- data structures: bytes as Lua counts them, and as the heap lost them")
cost("array 1000 ints", 1000, function(n) local t = {} for i = 1, n do t[i] = i end return t end)
cost("array 1000 floats", 1000, function(n) local t = {} for i = 1, n do t[i] = i + 0.5 end return t end)
cost("array 1000 booleans", 1000, function(n) local t = {} for i = 1, n do t[i] = true end return t end)
cost("array 1024 ints", 1024, function(n) local t = {} for i = 1, n do t[i] = i end return t end)
cost("array 2000 ints", 2000, function(n) local t = {} for i = 1, n do t[i] = i end return t end)
cost("200 empty tables", 200, function(n) local t = {} for i = 1, n do t[i] = {} end return t end)
cost("200 tables {x=,y=}", 200, function(n) local t = {} for i = 1, n do t[i] = {x = i, y = i} end return t end)
cost("200 tables {a,b,c}", 200, function(n) local t = {} for i = 1, n do t[i] = {i, i, i} end return t end)
cost("200 tables 7 fields", 200, function(n)
  local t = {} for i = 1, n do t[i] = {a = i, b = i, c = i, d = i, e = i, f = i, g = i} end return t end)
cost("hash 1000 int keys", 1000, function(n) local t = {} for i = 1, n do t[i * 7919] = i end return t end)
cost("1000 6-char strings", 1000, function(n) local t = {} for i = 1, n do t[i] = fmt("%06d", i) end return t end)
cost("200 60-char strings", 200, function(n)
  local t = {} for i = 1, n do t[i] = string.rep("x", 54) .. fmt("%06d", i) end return t end)
cost("200 closures 1 upval", 200, function(n)
  local t = {} for i = 1, n do local v = i t[i] = function() v = v + 1 return v end end return t end)
cost("50 coroutines", 50, function(n)
  local t = {} for i = 1, n do t[i] = coroutine.create(function() coroutine.yield() end) end return t end)
cost("50 started coroutines", 50, function(n)
  local t = {}
  for i = 1, n do t[i] = coroutine.create(function() coroutine.yield() end) coroutine.resume(t[i]) end
  return t
end)

P("-- compiled code: as loaded / without debug information")
local function codecost(path)
  local b, hb = lua_bytes(), sys.freeMemory()
  local f, err = loadfile(path)
  local a, ha = lua_bytes(), sys.freeMemory()
  if not f then P(fmt("%-34s FAILED %s", path, tostring(err))) return end
  local stripped = #string.dump(f, true)
  local plain = #string.dump(f)
  f = nil
  local b2, hb2 = lua_bytes(), sys.freeMemory()
  local g = load(string.dump(loadfile(path), true), "=s", "b")
  local a2, ha2 = lua_bytes(), sys.freeMemory()
  P(fmt("%-34s lua %6d / %6d  heap %6d / %6d  dump %6d / %6d", path, a - b, a2 - b2, hb - ha, hb2 - ha2, plain, stripped))
  g = nil
end
for _, p in ipairs { "lua/shell.lua", "lua/modules/readline.lua", "lua/apps/mesh/main.lua", "lua/apps/mesh/client.lua",
    "lua/apps/mesh/ui.lua", "lua/apps/zmachine/vm.lua", "lua/apps/asteroids/main.lua", "lua/modules/http.lua",
    "lua/modules/json.lua", "lua/apps/update/command.lua" } do
  if fs.exists(p) then codecost(p) else P(p .. " missing") end
end

settle()
P("-- largest single string (free now " .. sys.freeMemory() .. ")")
local function largest(make)
  local lo, hi = 0, sys.freeMemory()
  while hi - lo > 512 do
    local mid = (lo + hi) // 2
    settle()
    local ok, s = pcall(make, mid)
    s = nil
    if ok then lo = mid else hi = mid end
  end
  settle()
  return lo
end
P(fmt("string.rep                   %d", largest(function(n) return string.rep("x", n) end)))
local piece = string.rep("y", 1000)
P(fmt("table.concat                 %d", largest(function(n)
  local t = {} for i = 1, n // 1000 do t[i] = piece end return table.concat(t) end)))
P(fmt("s .. s                       %d", largest(function(n) local h = string.rep("z", n // 2) return h .. h end)))

P("-- speed (seconds)")
local function bench(name, f)
  settle()
  local t = os.clock()
  f()
  P(fmt("%-22s %.2f", name, os.clock() - t))
end
bench("int loop 1M", function() local s = 0 for i = 1, 1000000 do s = s + (i & 7) end return s end)
bench("float loop 1M", function() local s = 0.0 for i = 1, 1000000 do s = s + i * 0.5 end return s end)
bench("fib(22)", function()
  local function fib(n) if n < 2 then return n end return fib(n - 1) + fib(n - 2) end return fib(22) end)
bench("array write+read 200k", function()
  local t = {} for i = 1, 5000 do t[i] = i end
  local s = 0 for r = 1, 40 do for i = 1, #t do s = s + t[i] end end return s end)
bench("field rw 200k", function() local o = {x = 0, y = 0} for i = 1, 200000 do o.x = o.x + 1 o.y = o.x end end)
bench("str concat 20k", function() for r = 1, 200 do local s = "" for i = 1, 100 do s = s .. "x" end end end)
bench("format+find 10k", function()
  for i = 1, 10000 do local s = fmt("%d:%s", i, "abc") local a = s:find(":", 1, true) end end)
bench("table churn 50k", function() for i = 1, 50000 do local t = {i, i + 1, x = i} end end)
bench("closure call 200k", function()
  local n = 0 local function f() n = n + 1 return n end for i = 1, 200000 do f() end end)
bench("method call 200k", function()
  local C = {} C.__index = C function C:inc() self.n = self.n + 1 end
  local o = setmetatable({n = 0}, C) for i = 1, 200000 do o:inc() end end)
bench("pcall 100k", function() local function f() return 1 end for i = 1, 100000 do pcall(f) end end)
bench("gsub 2k", function() local s = string.rep("hello world ", 20) for i = 1, 2000 do local r = s:gsub("o", "0") end end)

P("-- collector: 40,000 small tables of garbage, and how far free memory dips meanwhile")
local function gctest(label, live_n)
  settle()
  local live = {}
  for i = 1, live_n do live[i] = {i, i, tostring(i)} end
  settle()
  local f0, c0 = sys.freeMemory(), collectgarbage("count") * 1024
  local minfree = f0
  local t = os.clock()
  for i = 1, 40000 do
    local g = {i, i, i, s = "abc" .. i}
    if i % 32 == 0 then local f = sys.freeMemory() if f < minfree then minfree = f end end
  end
  P(fmt("%-30s live %6.0f  free %6d  least free %6d  dip %6d  %.2f s", label, c0, f0, minfree, f0 - minfree, os.clock() - t))
  live = nil
end
local is55 = _VERSION == "Lua 5.5"
gctest("as the firmware starts, small", 10)
gctest("as the firmware starts, 100 KB", 1100)
collectgarbage("incremental")
gctest("incremental defaults, small", 10)
gctest("incremental defaults, 100 KB", 1100)
if is55 then
  collectgarbage("param", "pause", 120) collectgarbage("param", "stepmul", 600)
else
  collectgarbage("incremental", 120, 600)
end
gctest("pause 120 stepmul 600, small", 10)
gctest("pause 120 stepmul 600, 100 KB", 1100)
collectgarbage("generational")
gctest("generational, small", 10)
gctest("generational, 100 KB", 1100)
collectgarbage("incremental")
settle()
P(fmt("end: free %d  lua count %.0f", sys.freeMemory(), collectgarbage("count") * 1024))
out:close()
