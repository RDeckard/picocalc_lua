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
-- single wait in receive with the byte it came after, and how many waits were 0.3 s or more
local function drain(sock, size, gap)
  local bytes, longest, slow, began = 0, "0.00 s", 0, os.clock()
  local worst = 0
  while true do
    local t = os.clock()
    local data = sock:receive(size, 8000)
    local waited = os.clock() - t
    if not data or #data == 0 then break end
    if waited > worst then
      worst = waited
      longest = string.format("%.2f s after byte %d", waited, bytes)
    end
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
    local note = string.format("%d bytes in %.1f s, longest wait %s", bytes, seconds, longest)
    assert(bytes == 400000, note)
    assert(slow == 0, note .. ", " .. slow .. " waits of 0.3 s or more")
    return note
  end)
end

case("plain download in small packets, 20 ms between reads", function()
  local sock = connected(socket.tcp, base + 1)
  local bytes, seconds, longest = drain(sock, 512, 0.02)
  sock:close()
  local note = string.format("%d bytes in %.1f s, longest wait %s", bytes, seconds, longest)
  assert(bytes == 40000, note)
  return note
end)

case("two plain downloads at once, 20 ms between reads", function()
  -- each connection's unread backlog is held in packets from the one pool
  local socks = { connected(socket.tcp, base), connected(socket.tcp, base) }
  local bytes, open, longest, slow, began = { 0, 0 }, 2, 0, 0, os.clock()
  while open > 0 do
    for i = 1, 2 do
      if socks[i] then
        local t = os.clock()
        local data = socks[i]:receive(4096, 8000)
        local waited = os.clock() - t
        if not data or #data == 0 then
          socks[i]:close()
          socks[i] = nil
          open = open - 1
        else
          if waited > longest then longest = waited end
          if waited >= 0.3 then slow = slow + 1 end
          bytes[i] = bytes[i] + #data
          pause(0.02)
        end
      end
    end
  end
  local note = string.format("%d and %d bytes in %.1f s, longest wait %.2f s", bytes[1], bytes[2], os.clock() - began, longest)
  assert(bytes[1] == 400000 and bytes[2] == 400000, note)
  assert(slow == 0, note .. ", " .. slow .. " waits of 0.3 s or more")
  return note
end)

local function tls_download(port, size, gap)
  local sock = connected(socket.tls, port)
  sock:send("GET / HTTP/1.0\r\n\r\n")
  local bytes, seconds, longest, slow = drain(sock, size, gap or 0)
  sock:close()
  local note = string.format("%d bytes in %.1f s, longest wait %s", bytes, seconds, longest)
  assert(bytes == 100000, note)
  assert(slow == 0, note .. ", " .. slow .. " waits of 0.3 s or more")
  return note
end

for _, gap in ipairs { 0.02, 0.05 } do
  case(string.format("TLS download, reads of 4096, %d ms between reads", gap * 1000), function()
    return tls_download(base + 3, 4096, gap)
  end)
end

case("TLS and plain downloads at once, 20 ms between reads", function()
  -- a TLS record still to be decrypted and a plain backlog both wait in packets from the pool
  local secure, plain = connected(socket.tls, base + 3), connected(socket.tcp, base)
  secure:send("GET / HTTP/1.0\r\n\r\n")
  local socks, bytes, open, longest, began = { secure, plain }, { 0, 0 }, 2, 0, os.clock()
  local where = ""
  while open > 0 do
    for i = 1, 2 do
      if socks[i] then
        local t = os.clock()
        local data = socks[i]:receive(2048, 8000)
        local waited = os.clock() - t
        if not data or #data == 0 then
          socks[i]:close()
          socks[i] = nil
          open = open - 1
        else
          if waited > longest then
            longest = waited
            where = string.format(" after %s byte %d", i == 1 and "TLS" or "plain", bytes[i])
          end
          bytes[i] = bytes[i] + #data
          pause(0.02)
        end
      end
    end
  end
  local note = string.format("%d TLS and %d plain bytes in %.1f s, longest wait %.2f s%s", bytes[1], bytes[2],
    os.clock() - began, longest, where)
  assert(bytes[1] == 100000 and bytes[2] == 400000, note)
  assert(longest < 0.3, note)
  return note
end)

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
