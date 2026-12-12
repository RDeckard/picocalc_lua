-- Checks of the firmware's Lua API, run in picocalc-sim by tools/firmware/check.sh.
--
-- Each case writes "start NAME" before it runs and "pass NAME" or "FAIL NAME: why" after, and the
-- file is flushed after every line, so a case that freezes or halts the device is the one left
-- without a result. /fwcheck.only, when present, holds text a case's name must contain to run.

local RESULTS = "/fwcheck.txt"
local out = fs.open(RESULTS, "w")
local function log(line)
  out:write(line .. "\n")
  out:flush()
end

local only
if fs.exists("/fwcheck.only") then
  local f = fs.open("/fwcheck.only", "r")
  only = (f:readAll() or ""):match("^%s*(.-)%s*$")
  f:close()
  if only == "" then only = nil end
end

-- drawing is done by the other core, which takes eight words at a time: with that core stuck,
-- these calls fill its queue and this one waits for ever
local function drawing_alive()
  for i = 1, 40 do draw.point(0, 0, 0) end
end

local function case(name, body)
  if only and not name:find(only, 1, true) then return end
  log("start " .. name)
  print(name)
  local ok, note = pcall(body)
  -- before the result, so a case that stopped the other core is left without one
  drawing_alive()
  if ok then
    log("pass " .. name .. (note and " (" .. note .. ")" or ""))
  else
    log("FAIL " .. name .. ": " .. tostring(note))
  end
end

local function spin(seconds)
  local stop = os.clock() + seconds
  while os.clock() < stop do end
end

local function interrupted(ok, err)
  assert(not ok, "the loop ran to its end: Break did not arrive")
  assert(tostring(err):find("interrupted", 1, true), tostring(err))
end

-- check.sh presses Break 2.5 s after the script starts and again 2.5 s later, once for each of
-- these two cases, so they come first and in this order

case("break after a script cleared its hook", function()
  debug.sethook(function() end, "", 100000)
  debug.sethook()
  interrupted(pcall(spin, 6))
end)

case("break while a script's hook is set", function()
  local calls = 0
  local function hook() calls = calls + 1 end
  debug.sethook(hook, "", 1000)
  local reported = debug.gethook()
  local ok, err = pcall(spin, 6)
  debug.sethook()
  assert(reported == hook, "debug.gethook did not return the script's hook")
  assert(calls > 0, "the script's hook never ran")
  interrupted(ok, err)
end)

case("timer after a script cleared its hook", function()
  local ticks = 0
  sys.repeatTimer(100, function() ticks = ticks + 1 end)
  debug.sethook(function() end, "", 100000)
  debug.sethook()
  spin(1)
  sys.stopTimer()
  assert(ticks >= 3, "the timer ran " .. ticks .. " times in a second")
end)

case("hook set and cleared on a coroutine", function()
  local co = coroutine.create(function() spin(0.2) return "ended" end)
  local lines = 0
  debug.sethook(co, function() lines = lines + 1 end, "l")
  debug.sethook(co)
  local ok, result = coroutine.resume(co)
  assert(ok and result == "ended", tostring(result))
  assert(lines == 0, "the cleared hook still ran")
end)

case("psram lengths past the allocation", function()
  if not psram then return "skipped: no psram module" end
  local ok, h = pcall(psram.alloc, 4096)
  if not ok or not h then return "skipped: no PSRAM" end
  assert(psram.fill(h, 0, 4096, 0x41) == 4096)
  local s = psram.read(h, 1, -1)
  assert(s and #s == 4095, "read gave " .. tostring(s and #s))
  assert(psram.fill(h, 4000, -1, 0x42) == 96)
  assert(psram.copy(h, 0, h, 100, -1) == 3996)
  assert(psram.write(h, 4090, "0123456789") == 6)
  assert(psram.read(h, 4090, 100) == "012345")
  psram.free(h)
end)

case("lines far longer than the screen", function()
  draw.line(0, 100, 16384, 100, 0)
  draw.line(-30000, -30000, 30000, 30000, 0)
  draw.line(32767, 0, -32768, 1, 0)
  draw.line(-5, 20000, 400, -20000, 0)
  draw.polygon({-20000, 50, 20000, 60, 0, -20000, -20000, 50}, 0)
end)

case("circles far larger than the screen", function()
  draw.circle(160, 160, 20000, 0)
  draw.circle(160, 160, 32767, 0)
  draw.circleFill(160, 160, 20000, 0)
  draw.circleFill(160, 160, 32767, 0)
end)

case("filled polygon with a point far off the screen", function()
  draw.polygonFill({0, 0, 100, 0, 50, 1000000000}, 0)
  draw.polygonFill({0, -1000000000, 100, 0, 50, 50}, 0)
end)

case("wave table stepped back and forth on one wave", function()
  for _, mode in ipairs { sound.tableModes.pingPong, sound.tableModes.loop, sound.tableModes.oneShot } do
    for _, rate in ipairs { 500, -500 } do
      sound.play(0, 36, sound.instrument(7, 1, 0, 1000, 0, 0, mode, 0, rate))
      spin(0.5)
      sound.stop(0)
    end
  end
end)

case("clock speed the PLL cannot make", function()
  local before = sys.getClock()
  assert(sys.setClock(137) == false, "setClock(137) did not return false")
  assert(sys.getClock() == before, "the clock changed")
  assert(sys.setClock(before) == true, "setting the present speed failed")
end)

local SAMPLE = "/fwcheck.tmp"
local function sample()
  local f = fs.open(SAMPLE, "w")
  f:write("line one\nline two\nline three\n")
  f:close()
end

case("seek", function()
  sample()
  local f = fs.open(SAMPLE, "r")
  assert(f:read(4) == "line")
  assert(f:seek("set", 0) == 0, "seek to 0 did not return 0")
  assert(f:read(4) == "line", "seek to 0 did not rewind")
  assert(f:seek("cur") == 4)
  assert(f:seek("cur", -2) == 2)
  assert(f:seek("end") == 29)
  assert(f:seek("end", -5) == 24)
  assert(f:read(5) == "hree\n")
  assert(not pcall(f.seek, f, "end", -800), "a seek to before the start did not fail")
  assert(not pcall(f.seek, f, "set", -1))
  assert(f:seek("cur") == 29, "a refused seek moved the position")
  f:close()
  fs.delete(SAMPLE)
end)

case("tail of a file shorter than its window", function()
  sample()
  local lines, real_print = {}, print
  print = function(s) lines[#lines + 1] = s end
  local ok, err = pcall(function() dofile("/lua/shell/commands/tail.lua").run({ v = { SAMPLE } }) end)
  print = real_print
  fs.delete(SAMPLE)
  assert(ok, err)
  assert(#lines == 3 and lines[1] == "line one" and lines[3] == "line three", #lines .. " lines")
end)

case("copy", function()
  local COPY = "/fwcheck.cpy"
  if fs.exists(COPY) then fs.delete(COPY) end
  fs.copy("/shell.lua", COPY)
  local least = sys.stackFree()
  local a, b = fs.open("/shell.lua", "r"), fs.open(COPY, "r")
  local same, size = true, 0
  while same do
    local x, y = a:read(4096), b:read(4096)
    same = x == y
    if not x or #x == 0 then break end
    size = size + #x
  end
  a:close()
  b:close()
  assert(same, "the copy differs from the file")
  assert(size == fs.getSize("/shell.lua"), "compared " .. size .. " bytes")
  assert(not pcall(fs.copy, "/shell.lua", COPY), "copying onto a file that exists did not fail")
  assert(fs.getSize(COPY) == size, "the refused copy changed its target")
  assert(not pcall(fs.copy, "/fwcheck.nothere", "/fwcheck.cp2"))
  assert(not fs.exists("/fwcheck.cp2"))
  fs.delete(COPY)
  assert(least >= 8000, "fs.copy left " .. least .. " bytes of the C stack unused")
  return "C stack least free " .. least
end)

collectgarbage()
collectgarbage()
log(string.format("done: free %d, C stack least free %d", sys.freeMemory(), (sys.stackFree())))
out:close()
print("fwcheck done")
