-- Waits that only Break can end, run in picocalc-sim by tools/firmware/net.sh after fwnet.lua.
--
-- net.sh presses Break 4, 7 and 10 seconds after starting this, once for each case, so every
-- case has to be waiting when its turn comes: a case that /fwnet.only leaves out waits in a loop
-- instead. Results go to /fwbreak.txt as fwnet.lua writes its own, and end with "breaks done".

local HOST = "10.0.2.2"
local out = fs.open("/fwbreak.txt", "w")
local function log(line)
  out:write(line .. "\n")
  out:flush()
end

local function content(path)
  if not fs.exists(path) then return nil end
  local f = fs.open(path, "r")
  local text = (f:readAll() or ""):match("^%s*(.-)%s*$")
  f:close()
  return text ~= "" and text or nil
end

local base = tonumber(content("/fwnet.port"))
local only = content("/fwnet.only")

local function case(name, prepare)
  local wait, finish = function() while true do end end, function() end
  local wanted = not only or name:find(only, 1, true)
  if wanted then
    log("start " .. name)
    wait, finish = prepare()
  end
  local began = os.clock()
  local ok, err = pcall(function()
    wait()
    -- Break's error is raised at the interpreter's next check, which has to come inside this call
    for _ = 1, 1000 do end
  end)
  local took = os.clock() - began
  finish()
  if not wanted then return end
  if not ok and tostring(err):find("interrupted", 1, true) and took > 1 and took < 6 then
    log(string.format("pass %s (after %.1f s)", name, took))
  else
    log(string.format("FAIL %s: after %.1f s the wait ended with %s", name, took, tostring(err)))
  end
end

case("Break ends accept with no timeout", function()
  local server = assert(socket.tcp())
  assert(server:bind(7001))
  assert(server:listen(1))
  return function() server:accept(0) end, function() server:close() end
end)

case("Break ends receive with no timeout", function()
  local sock = assert(socket.tcp())
  -- this listener sends nothing until it is sent a line
  assert(sock:connect(HOST, base + 4, 10000))
  return function() sock:receive(100) end, function() sock:close() end
end)

case("Break ends receivefrom with no timeout", function()
  local sock = assert(socket.udp())
  assert(sock:bind(7002))
  return function() sock:receivefrom(100) end, function() sock:close() end
end)

log("breaks done")
out:close()
