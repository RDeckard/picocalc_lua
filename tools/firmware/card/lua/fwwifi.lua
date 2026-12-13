-- Starts Wi-Fi for tools/firmware/net.sh, which runs this before fwnet.lua.
--
-- The first try is made with less memory free than the network's heap needs in one piece. The
-- firmware has either to start anyway (one that holds that heap from boot does) or to refuse and
-- then start once the memory is given back. After that this joins the simulator's access point.
-- Results go to /fwwifi.txt as fwnet.lua writes its own, and end with "wifi done".

local out = fs.open("/fwwifi.txt", "w")
local function log(line)
  out:write(line .. "\n")
  out:flush()
end

local NAME = "Wi-Fi started with memory short, then with it free"
log("start " .. NAME)
local ok, note = pcall(function()
  local hold = {}
  -- ends below 50 KB free, or sooner if what is free is in pieces too small for another string
  pcall(function()
    while sys.freeMemory() > 50000 do hold[#hold + 1] = ("x"):rep(4000) end
  end)
  local free = sys.freeMemory()
  assert(free < 64000, "only got the free memory down to " .. free)
  local short, why = wifi.init("US")
  hold = nil
  collectgarbage()
  if short then return "started with " .. free .. " free" end
  local started, err = wifi.init("US")
  assert(started, "refused with " .. free .. " free (" .. tostring(why) .. "), and then with "
    .. sys.freeMemory() .. " free (" .. tostring(err) .. ")")
  return "refused with " .. free .. " free (" .. tostring(why) .. "), then started"
end)
log((ok and "pass " or "FAIL ") .. NAME .. (ok and " (" or ": ") .. tostring(note) .. (ok and ")" or ""))

wifi.connect("PicoCalc-Sim", "simulator", wifi.AUTH_WPA2, 15000)
local stop = os.clock() + 15
while not wifi.isConnected() and os.clock() < stop do end
log(wifi.isConnected() and "wifi done" or "FAIL the simulator's access point was not joined")
out:close()
