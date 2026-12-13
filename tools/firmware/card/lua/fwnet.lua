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

-- reads the sockets in turn to the end of each, 20 ms after every read, and fails on a wrong
-- byte count or a wait of 0.3 s or more; labels and sizes are in the order of the sockets
local function together(socks, labels, sizes, read)
  local bytes, open, longest, where, began = {}, #socks, 0, "", os.clock()
  for i = 1, #socks do bytes[i] = 0 end
  while open > 0 do
    for i = 1, #socks do
      if socks[i] then
        local t = os.clock()
        local data = socks[i]:receive(read, 8000)
        local waited = os.clock() - t
        if not data or #data == 0 then
          socks[i]:close()
          socks[i] = false
          open = open - 1
        else
          if waited > longest then
            longest = waited
            where = string.format(" after %s byte %d", labels[i], bytes[i])
          end
          bytes[i] = bytes[i] + #data
          pause(0.02)
        end
      end
    end
  end
  local got = {}
  for i = 1, #socks do got[i] = bytes[i] .. " " .. labels[i] end
  local note = string.format("%s bytes in %.1f s, longest wait %.2f s%s", table.concat(got, ", "),
    os.clock() - began, longest, where)
  for i = 1, #socks do assert(bytes[i] == sizes[i], note) end
  assert(longest < 0.3, note)
  return note
end

case("two plain downloads at once, 20 ms between reads", function()
  -- each connection's unread backlog is held in packets from the one pool
  local socks = { connected(socket.tcp, base), connected(socket.tcp, base) }
  return together(socks, { "first", "second" }, { 400000, 400000 }, 4096)
end)

case("two connections made to the device, with data sent before they are accepted", function()
  local server = assert(socket.tcp())
  assert(server:bind(7000))
  assert(server:listen(2))
  local control = connected(socket.tcp, base + 4)
  control:send("2\n")
  pause(1.5)
  for _ = 1, 2 do
    local client = assert(server:accept(5000))
    local line = assert(client:receive(100, 5000))
    assert(client:send(line:upper()))
    client:close()
  end
  server:close()
  local verdict = control:receive(200, 8000)
  control:close()
  assert(verdict and verdict:find("^ok"), "the other end reports: " .. tostring(verdict))
  -- the port can be taken again only if the first listener really closed
  local again = assert(socket.tcp())
  assert(again:bind(7000))
  assert(again:listen(1))
  again:close()
  return (verdict:gsub("%s+$", ""))
end)

case("two datagrams answered before either is read", function()
  local sock = assert(socket.udp())
  assert(sock:sendto("one", HOST, base + 4))
  assert(sock:sendto("the second", HOST, base + 4))
  pause(1)
  local size = sock:available()
  local got = {}
  for i = 1, 2 do
    local data, ip, port = sock:receivefrom(100, 3000)
    got[i] = string.format("%q from %s:%s", tostring(data), tostring(ip), tostring(port))
  end
  sock:close()
  local from = string.format(" from %s:%d", HOST, base + 4)
  local note = got[1] .. ", " .. got[2] .. ", first size " .. tostring(size)
  assert(got[1] == '"one"' .. from and got[2] == '"the second"' .. from and size == 3, note)
  return note
end)

case("HTTP request with a body four times the send buffer", function()
  local http = require("lua/modules/http")
  local line, sum = {}, 0
  for i = 1, 90 do
    line[i] = string.char(32 + i)
    sum = sum + 32 + i
  end
  local body = table.concat(line):rep(134)
  sum = sum * 134
  local response, err = http.post(string.format("http://%s:%d/sum", HOST, base + 6), body, "text/plain")
  assert(response, "post failed: " .. tostring(err))
  local want = string.format("%d %d", #body, sum)
  assert(response.body == want, "sent " .. want .. ", the other end counted " .. tostring(response.body))
  return want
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
  return together({ secure, plain }, { "TLS", "plain" }, { 100000, 400000 }, 2048)
end)

case("TLS download started while two plain readers lag, 20 ms between reads", function()
  -- the plain backlogs are moved into the heap that the TLS session opened after them needs
  local first, second = connected(socket.tcp, base), connected(socket.tcp, base)
  pause(0.5)
  local secure = connected(socket.tls, base + 3)
  secure:send("GET / HTTP/1.0\r\n\r\n")
  return together({ first, second, secure }, { "first", "second", "TLS" }, { 400000, 400000, 100000 }, 2048)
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
