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

case("timer set again from inside its callback", function()
  local first, second = 0, 0
  sys.repeatTimer(20, function()
    first = first + 1
    sys.repeatTimer(20, function() second = second + 1 end)
  end)
  spin(1)
  sys.stopTimer()
  assert(first == 1 and second > 10, string.format("the first callback ran %d times and its replacement %d", first, second))
  -- each of these is set from the one before, and there are more of them than the SDK has alarms
  local count = 0
  local function again()
    count = count + 1
    if count < 40 then sys.repeatTimer(10, again) else sys.stopTimer() end
  end
  sys.repeatTimer(10, again)
  spin(1.5)
  assert(count == 40, "a chain of 40 timers stopped at " .. count)
  local ticks = 0
  sys.repeatTimer(50, function() ticks = ticks + 1 end)
  spin(0.5)
  sys.stopTimer()
  assert(ticks >= 3, "a timer set after those ran " .. ticks .. " times in half a second")
end)

case("timer whose callback fails", function()
  local calls = 0
  sys.repeatTimer(20, function()
    calls = calls + 1
    error("this error is part of the check")
  end)
  spin(0.5)
  assert(calls == 1, "the failed callback was called " .. calls .. " times")
  local ticks = 0
  sys.repeatTimer(50, function() ticks = ticks + 1 end)
  spin(0.5)
  sys.stopTimer()
  assert(ticks >= 3, "a timer set after it ran " .. ticks .. " times in half a second")
end)

case("pins the chip does not have", function()
  for _, pin in ipairs({-1, 64, 100000}) do
    assert(not pcall(sys.setOutput, pin, true), "setOutput took pin " .. pin)
    assert(not pcall(sys.setPin, pin, true), "setPin took pin " .. pin)
    assert(not pcall(sys.getPin, pin), "getPin took pin " .. pin)
  end
end)

case("os.exit", function()
  local ok, err = pcall(os.exit, 1)
  assert(not ok and tostring(err):find("os.exit", 1, true), tostring(err))
end)

case("gzip reader after a decoding error", function()
  local path = "/fwcheck-bad.gz"
  local f = fs.open(path, "w")
  -- a gzip header, then a block of a type that does not exist
  f:write("\31\139\8\0\0\0\0\0\0\3" .. ("\255"):rep(64))
  f:close()
  local reader = gzip.open(path)
  local ok = pcall(reader.read, reader, 100)
  local again_ok, again = pcall(reader.read, reader, 100)
  reader:close()
  fs.delete(path)
  assert(not ok, "the bad data was read without an error")
  assert(again_ok and again == nil, "the next read gave " .. tostring(again))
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

-- Runs body with drawing going to the PSRAM frame buffer and returns a function that gives the
-- colour of a pixel body left there, read from a screenshot, and a function to call when done.
local PICTURE = "/fwcheck.bmp"
local function drawn(body)
  assert(draw.enableBuffer(1), "no PSRAM frame buffer")
  draw.clear()
  body()
  -- these return once the other core has taken them, which it does after finishing body's drawing
  drawing_alive()
  local ok, err = draw.screenshot(PICTURE)
  draw.enableBuffer(0)
  assert(ok, err)
  local f = fs.open(PICTURE, "r")
  return function(x, y)
    -- 16 bits a pixel after a 66 byte header, bottom row first
    f:seek("set", 66 + ((319 - y) * 320 + x) * 2)
    local low, high = f:read(2):byte(1, 2)
    return low | high << 8
  end, function()
    f:close()
    fs.delete(PICTURE)
  end
end

local RED, GREEN, BLUE, WHITE = 0xF800, 0x07E0, 0x001F, 0xFFFF

case("shaded triangle", function()
  local pixel, done = drawn(function()
    draw.triangle(RED, 160, 40, GREEN, 60, 240, BLUE, 260, 240)
  end)
  local middle, outside = pixel(160, 170), pixel(20, 20)
  local top, left, right = pixel(160, 44), pixel(66, 238), pixel(254, 238)
  done()
  local note = string.format("middle %04x, outside %04x, by the corners %04x %04x %04x", middle, outside, top, left, right)
  assert(middle ~= 0 and outside == 0, note)
  assert(top >> 11 > 24 and left >> 5 & 63 > 48 and right & 31 > 24, note)
  return note
end)

case("shaded triangle with corners off the screen", function()
  local pixel, done = drawn(function()
    draw.triangle(WHITE, -200, -100, WHITE, 900, 160, WHITE, -200, 700)
  end)
  local inside = pixel(10, 160)
  done()
  assert(inside == WHITE, string.format("%04x at the left edge", inside))
end)

case("filled polygon uses all of its points", function()
  local pixel, done = drawn(function()
    draw.polygonFill({100, 100, 220, 100, 220, 220, 100, 220}, WHITE)
  end)
  local got = {pixel(160, 160), pixel(210, 110), pixel(110, 210), pixel(90, 160)}
  done()
  local note = string.format("%04x %04x %04x inside, %04x outside", got[1], got[2], got[3], got[4])
  assert(got[1] == WHITE and got[2] == WHITE and got[3] == WHITE and got[4] == 0, note)
end)

case("text with a zero byte in it", function()
  for _ = 1, 20 do draw.text(0, 300, "ab\0cd" .. ("x"):rep(40), 0, 0) end
end)

case("unknown buffer mode", function()
  assert(draw.enableBuffer(2), "no RAM frame buffer")
  local refused = draw.enableBuffer(3) == false
  local mode = draw.getBufferMode()
  -- with the buffer freed and its mode still selected, this wrote from address 0
  draw.clear()
  local again = draw.enableBuffer(2)
  draw.enableBuffer(0)
  assert(refused and mode == 2 and again, string.format("refused %s, mode then %s, selected again %s", refused, mode, again))
end)

case("sprite pixels outside the sheet", function()
  local sheet = draw.newSprites(4, 4, 2)
  local w, h, count = sheet:getSize()
  assert(w == 4 and h == 4 and count == 2, string.format("made %dx%d with %d sprites", w, h, count))
  sheet:setPixel(-1, -1, 0x1234, 0)
  sheet:setPixel(5, 6, 0x4321, 3)
  local a, b = sheet:getPixel(3, 3, 0), sheet:getPixel(1, 2, 1)
  assert(a == 0x1234 and b == 0x4321, string.format("%04x %04x", a, b))
  -- drawn flipped at each edge, where the old clipping read past the sheet
  for flip = 0, 3 do
    sheet:blit(318, 318, 1, flip)
    sheet:blit(-2, -2, 1, flip)
  end
end)

case("sprite sheet sizes out of range", function()
  for _, size in ipairs({{0, 4, 1}, {4, -1, 1}, {4, 4, 0}, {4, 4, 256}, {40000, 4, 1}, {30000, 30000, 255}}) do
    local ok, err = pcall(draw.newSprites, size[1], size[2], size[3])
    assert(not ok, string.format("%d x %d x %d was accepted", size[1], size[2], size[3]))
  end
end)

local function file_of(path, bytes)
  local f = fs.open(path, "w")
  f:write(bytes)
  f:close()
end

-- a 24 bit picture of the width and height given, whose pixel x, y is the colour x * 8, y * 8, 255
local function bmp(width, height)
  local row_fill = ("\0"):rep((4 - width * 3 % 4) % 4)
  local rows = {}
  for y = height - 1, 0, -1 do
    local row = {}
    for x = 0, width - 1 do row[#row + 1] = string.char(255, y * 8, x * 8) end
    rows[#rows + 1] = table.concat(row) .. row_fill
  end
  local pixels = table.concat(rows)
  return "BM" .. string.pack("<I4I2I2I4", 54 + #pixels, 0, 0, 54)
    .. string.pack("<I4i4i4I2I2I4I4i4i4I4I4", 40, width, height, 1, 24, 0, #pixels, 0, 0, 0, 0) .. pixels
end

case("24 bit pictures as sprites", function()
  local path = "/fwcheck-sprites.bmp"
  for _, width in ipairs({4, 5, 6, 7, 8}) do
    file_of(path, bmp(width, 3))
    local sheet = draw.loadBMPSprites(path)
    for y = 0, 2 do
      for x = 0, width - 1 do
        local want = colors.fromRGB(x * 8, y * 8, 255)
        local got = sheet:getPixel(x, y)
        assert(got == want, string.format("width %d: pixel %d,%d is %04x, not %04x", width, x, y, got, want))
      end
    end
  end
  fs.delete(path)
end)

case("sprite and font files that are not what they say", function()
  local path = "/fwcheck-bad.bin"
  -- a sprite file's width, height, count and mask, with no pixels after them
  file_of(path, string.pack("<i2i2B", 100, 100, 9) .. string.pack("<I2", 0))
  assert(not pcall(draw.loadSprites, path), "a sprite file with no pixels loaded")
  file_of(path, string.pack("<i2i2B", -3, 100, 9) .. string.pack("<I2", 0))
  assert(not pcall(draw.loadSprites, path), "a sprite file with a width below zero loaded")
  file_of(path, bmp(4, 3):sub(1, 22) .. string.pack("<i4", -3) .. bmp(4, 3):sub(27))
  assert(not pcall(draw.loadBMPSprites, path), "a picture with a height below zero loaded")
  -- a font's length, glyph count, first code, width, height and bytes in a glyph
  local font = term.getFont()
  for _, header in ipairs({{255, 0, 0, 8, 8}, {255, 0, 6, 0, 8}, {255, 0, 6, 8, 3}, {255, 0, 6, 8, 8}}) do
    file_of(path, string.pack("<I2BBBBB", 7, table.unpack(header)) .. ("\255"):rep(100))
    local loaded = term.loadFont(path)
    print("still drawing text")
    assert(not loaded, "a font file with the header " .. table.concat(header, " ") .. " loaded")
  end
  term.loadFont(font)
  fs.delete(path)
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
  local ok, err = pcall(function() dofile("/lua/commands/tail.lua").run({ v = { SAMPLE } }) end)
  print = real_print
  fs.delete(SAMPLE)
  assert(ok, err)
  assert(#lines == 3 and lines[1] == "line one" and lines[3] == "line three", #lines .. " lines")
end)

case("copy", function()
  local COPY = "/fwcheck.cpy"
  if fs.exists(COPY) then fs.delete(COPY) end
  fs.copy("/lua/shell.lua", COPY)
  local least = sys.stackFree()
  local a, b = fs.open("/lua/shell.lua", "r"), fs.open(COPY, "r")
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
  assert(size == fs.getSize("/lua/shell.lua"), "compared " .. size .. " bytes")
  assert(not pcall(fs.copy, "/lua/shell.lua", COPY), "copying onto a file that exists did not fail")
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
