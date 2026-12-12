-- Network checks, run in picocalc-sim by tools/firmware/net.sh against netserver.py.
--
-- Results go to /fwnet.txt as fwcheck.lua writes them: "start NAME", then "pass NAME" or
-- "FAIL NAME: why". /fwnet.port holds the first of netserver.py's ports, and /fwnet.only, when
-- present, text a case's name must contain to run.

local HOST = "10.0.2.2"
local out = fs.open("/fwnet.txt", "w")
local function log(line)
  out:write(line .. "\n")
  out:flush()
end

local base
do
  local f = fs.open("/fwnet.port", "r")
  base = tonumber((f:readAll()))
  f:close()
end

local only
if fs.exists("/fwnet.only") then
  local f = fs.open("/fwnet.only", "r")
  only = (f:readAll() or ""):match("^%s*(.-)%s*$")
  f:close()
  if only == "" then only = nil end
end

local function case(name, body)
  if only and not name:find(only, 1, true) then return end
  log("start " .. name)
  print(name)
  local ok, note = pcall(body)
  if ok then
    log("pass " .. name .. (note and " (" .. note .. ")" or ""))
  else
    log("FAIL " .. name .. ": " .. tostring(note))
  end
end

local function pause(seconds)
  local stop = os.clock() + seconds
  while os.clock() < stop do end
end

-- reads to the end of the connection; returns the byte count, the seconds it took, the longest
-- single wait in receive and how many waits were 0.3 s or more
local function drain(sock, size, gap)
  local bytes, longest, slow, began = 0, 0, 0, os.clock()
  while true do
    local t = os.clock()
    local data = sock:receive(size, 8000)
    local waited = os.clock() - t
    if not data or #data == 0 then break end
    if waited > longest then longest = waited end
    if waited >= 0.3 then slow = slow + 1 end
    bytes = bytes + #data
    if gap > 0 then pause(gap) end
  end
  return bytes, os.clock() - began, longest, slow
end

local function connected(make, port)
  local sock = assert(make())
  local ok, err = sock:connect(HOST, port, 10000)
  if not ok then
    sock:close()
    error("no connection to port " .. port .. ": " .. tostring(err))
  end
  return sock
end

case("40 pings, then a connection", function()
  -- each reply the firmware failed to free took a packet from a pool of 32
  local answered = 0
  for i = 1, 40 do
    local reply = socket.ping(HOST, 2000)
    if reply and reply.success then answered = answered + 1 end
  end
  assert(answered == 40, answered .. " of 40 pings answered")
  local sock = connected(socket.tcp, base)
  local data = sock:receive(1024, 5000)
  sock:close()
  assert(data and #data > 0, "nothing received after the pings")
end)

for _, gap in ipairs { 0, 0.02, 0.05 } do
  case(string.format("plain download, %d ms between reads", gap * 1000), function()
    local sock = connected(socket.tcp, base)
    local bytes, seconds, longest, slow = drain(sock, 4096, gap)
    sock:close()
    local note = string.format("%d bytes in %.1f s, longest wait %.2f s", bytes, seconds, longest)
    assert(bytes == 400000, note)
    assert(slow == 0, note .. ", " .. slow .. " waits of 0.3 s or more")
    return note
  end)
end

case("plain download in small packets, 20 ms between reads", function()
  local sock = connected(socket.tcp, base + 1)
  local bytes, seconds, longest = drain(sock, 512, 0.02)
  sock:close()
  local note = string.format("%d bytes in %.1f s, longest wait %.2f s", bytes, seconds, longest)
  assert(bytes == 40000, note)
  return note
end)

local function tls_download(port, size)
  local sock = connected(socket.tls, port)
  sock:send("GET / HTTP/1.0\r\n\r\n")
  local bytes, seconds = drain(sock, size, 0)
  sock:close()
  local note = string.format("%d bytes in %.1f s", bytes, seconds)
  assert(bytes == 100000, note)
  return note
end

case("TLS download after a short handshake, reads of 4096", function()
  return tls_download(base + 2, 4096)
end)

for _, size in ipairs { 4096, 5000, 7500, 1024 } do
  case("TLS download, reads of " .. size, function()
    return tls_download(base + 3, size)
  end)
end

collectgarbage()
collectgarbage()
log(string.format("done: free %d, C stack least free %d", sys.freeMemory(), (sys.stackFree())))
out:close()
print("fwnet done")
