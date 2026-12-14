-- Runs the whole MeshCore client on the host, against a node and a keyboard scripted below, and prints
-- what it did: frames sent, log file lines, and the screen at each "snap" and at the end.
--
--   lua5.4 tools/mesh/session.lua [-raw] [-root SD_FILES] [client arguments]
--
-- The client arguments are those of the mesh command, e.g. "-v", or "host 5000 log.txt" to have it log.
-- -raw prints every terminal call instead of screens, which is the thing to diff between two trees:
--
--   lua5.4 tools/mesh/session.lua -raw -root OLD/sd_files -v > a; lua5.4 tools/mesh/session.lua -raw -v > b; diff a b
--
-- Time is counted in turns of the client's main loop, so two runs of the same code print the same.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]*$") or "."
local root, raw = here .. "/../../sd_files", false
arg = { table.unpack(arg) }
while arg[1] == "-raw" or arg[1] == "-root" do
  if table.remove(arg, 1) == "-raw" then raw = true else root = table.remove(arg, 1) end
end

local W, H = 53, 26
local out = io.stdout
local function say(...) out:write(string.format(...), "\n") end

-- time: one turn of the main loop is 50 ms
local turns = 0
local T0 = 1762992001
os.time = function() return T0 + 100 + turns // 20 end
os.clock = function() return turns * 0.05 end

-- screen
local grid, cx, cy, fg, bg = {}, 1, 1, "white", "black"
local function blank() for y = 1, H do grid[y] = string.rep(" ", W) end end
blank()
local function snap(title)
  if raw then return end
  say("---- %s", title)
  for y = 1, H do say("|%s|", grid[y]) end
end
local function call(name, ...)
  if raw then say("term.%s %s", name, table.concat(table.pack(...), " ")) end
end
colors = setmetatable({}, { __index = function(_, name) return name end })
term = {
  getSize = function() return W, H end,
  clear = function() call("clear") blank() end,
  clearLine = function() call("clearLine") grid[cy] = string.rep(" ", W) end,
  setCursorPos = function(x, y) call("setCursorPos", x, y) cx, cy = x, y end,
  setCursorBlink = function(on) call("setCursorBlink", tostring(on)) end,
  setTextColor = function(c) call("setTextColor", c) fg = c end,
  setBackgroundColor = function(c) call("setBackgroundColor", c) bg = c end,
  getTextColor = function() return fg end,
  getBackgroundColor = function() return bg end,
  loadFont = function() end,
  write = function(text)
    call("write", string.format("%q", text))
    local row = grid[cy]
    if row and cx <= W then
      text = text:gsub("[^\32-\126]", "?"):sub(1, W - cx + 1)
      grid[cy] = row:sub(1, cx - 1) .. text .. row:sub(cx + #text)
    end
    cx = cx + #text
  end,
}
draw = { blitBuffer = function() end, enableBuffer = function() return true end }
sys = { freeMemory = function() return 100 * 1024 end }
print = function(...) say("print: %s", table.concat({ ... }, "\t")) end

-- files: the log and /export
fs = {
  open = function(path, mode)
    say("fs.open %s %s", path, mode)
    local fh = {}
    function fh:writeLine(text) say("  %s: %s", path, text) end
    function fh:flush() end
    function fh:close() say("fs.close %s", path) end
    return fh
  end,
}

-- the node
local function frame(payload) return ">" .. string.pack("<I2", #payload) .. payload end
local function pubkey(i) return string.rep(string.char(16 + i, 200 - i, i, 0xFE), 8) end
local NAMES = { "Ridge Repeater", "N0CALL mobile", "Basecamp", 'Quote "Q" node', "Solar Node East" }
local function contact(code, i, name, lastmod)
  return string.char(code) .. pubkey(i) .. string.char(1 + i % 2, i, 0xFF) .. string.rep("\0", 64)
    .. name .. string.rep("\0", 32 - #name) .. string.pack("<I4", 0) .. string.rep("\0", 8) .. string.pack("<I4", lastmod)
end
local queued = {
  "\x10\40\0\0" .. pubkey(2):sub(1, 6) .. "\1\0" .. string.pack("<I4", T0 - 500) .. "direct, with a smile \xF0\x9F\x98\x84",
  "\x11\40\0\0\0\2\0" .. string.pack("<I4", T0 - 400)
    .. "Basecamp: a channel message that is long enough to be wrapped onto a second line of the screen",
  "\x10\40\0\0" .. "\9\9\9\9\9\9" .. "\1\0" .. string.pack("<I4", T0 - 300) .. "from a stranger\r\nin two lines",
  "\x08\1\2\0" .. string.pack("<I4", T0 - 200) .. "old-format channel message",
}
local pushes = {
  advert = "\x80" .. pubkey(1),
  advert_unknown = "\x80" .. string.rep("\7", 32),
  new_advert = contact(0x8A, 9, "Newcomer", 0),
  renamed = contact(0x8A, 2, "Basecamp II", T0 - 5),
  path = "\x81" .. pubkey(3),
  rx_advert = "\x88\xF0\xB0\x11\2\x1A\x2B" .. string.rep("\5", 12) .. "\xFAHilltop R1\0",
  rx_text = "\x88\x18\xA6\x08\0" .. string.rep("\3", 20),
  rx_short = "\x88\1\2\x7C",
  status = "\x87\0" .. pubkey(1):sub(1, 6) .. "uptime 5d\0junk",
  telemetry = "\x8B\0" .. pubkey(4):sub(1, 6) .. "\1\2\3\4\5",
  raw = "\x84\xF4\xA0\0abcdef",
  trace = "\x89\0\3\x81" .. string.rep("\1", 8),
  control = "\x8E\x10\xB0\2\1\2xyz",
  binary = "\x8C\1\2\3",
  unknown = "\x90\xAA\xBB",
  ack = "\x82" .. string.pack("<I4", 0x1234),
  waiting = "\x83",
  login_ok = "\x85\3" .. pubkey(0):sub(1, 6),
  login_failed = "\x86",
  err = "\1",
  empty = "",
}
local inbox, sent_frames = "", 0
local function node(p)
  local cmd = p:byte(1)
  sent_frames = sent_frames + 1
  say("sent 0x%02X: %s", cmd, (p:sub(2):gsub(".", function(c) return string.format("%02x", c:byte()) end)))
  local reply = ""
  if cmd == 0x01 then
    reply = frame("\5\1\20\22" .. pubkey(0) .. string.rep("\0", 12) .. string.pack("<I4I4", 910525, 62500) .. "\7\5" .. "TestNode\0")
  elseif cmd == 0x05 then
    reply = frame("\9" .. string.pack("<I4", T0))
  elseif cmd == 0x04 then
    reply = frame("\2" .. string.pack("<I4", #NAMES))
    for i, name in ipairs(NAMES) do reply = reply .. frame(contact(3, i, name, T0 - i * 60)) end
    reply = reply .. frame("\4" .. string.pack("<I4", T0))
  elseif cmd == 0x14 then
    reply = frame("\x0C" .. string.pack("<I2I4I4", 3987, 100, 4096))
  elseif cmd == 0x1F then
    local name = ({ [0] = "Public", [2] = "Hikers" })[p:byte(2)] or ""
    reply = frame("\x12" .. p:sub(2, 2) .. name .. string.rep("\0", 32 - #name) .. string.rep("\0", 16))
  elseif cmd == 0x0A then
    reply = frame(table.remove(queued, 1) or "\x0A")
  elseif cmd == 0x02 then
    reply = frame("\6\0" .. string.pack("<I4I4", 0x1234, 4000))
  else
    reply = frame("\0")
  end
  inbox = inbox .. reply
end
socket = {
  tcp = function()
    local s, buf = {}, ""
    function s:connect() return true end
    function s:settimeout() end
    function s:close() say("socket closed") end
    function s:send(data)
      buf = buf .. data
      while #buf >= 3 and #buf >= 3 + string.unpack("<I2", buf, 2) do
        local size = string.unpack("<I2", buf, 2)
        node(buf:sub(4, 3 + size))
        buf = buf:sub(4 + size)
      end
      return #data
    end
    function s:receive(n)
      if inbox == "" then return nil, "timeout" end
      local chunk = inbox:sub(1, n)
      inbox = inbox:sub(n + 1)
      return chunk
    end
    return s
  end,
}

-- the keyboard: text is typed a key a turn; <name> is a key, <N> waits N turns, <snap> prints the screen,
-- <push NAME> has the node send one of the packets above
local SCRIPT = table.concat {
  "<60><snap><push advert><push advert_unknown><push new_advert><push renamed><push path><8>",
  "<push rx_advert><push rx_text><push rx_short><push status><push telemetry><push raw><push trace><8>",
  "<push control><push binary><push unknown><push waiting><push err><push empty><12><snap>",
  "/contacts<enter><4><snap><down><down><pageDown><home><down><enter><4>",
  "hello :wave: there<enter><6><push ack><6>",
  "/target<enter>/target nobody<enter>/msg 3 by number<enter><6>/msg solar by name<enter><6><snap>",
  "/ch<enter>/ch 2<enter>on hikers<enter><6><push ack><push ack><4>/ch public and back<enter><6>",
  "/ch 7<enter>/ch nowhere<enter><snap>",
  "/login secret<enter><4><push login_ok><4>/logout<enter><push login_failed><4>",
  "/tz<enter>/tz -5<enter>/tz x<enter>/battery<enter>/sync<enter><8>",
  "/export c.csv<enter>/help<enter>/help msg<enter>/nonsense<enter><snap>",
  "<shift+up><shift+up><snap><shift+down><pageUp><pageDown>",
  "abc<left><left><backspace><delete><home>x<end>y<up><up><down><down><enter><4>",
  "/clear<enter><4><snap>/disconnect<enter><4>/connect<enter><40>/quit<enter>",
}
local script, wait = {}, 0
for text, key in SCRIPT:gmatch("([^<]*)<([^>]*)>") do
  for c in text:gmatch(".") do script[#script + 1] = c end
  script[#script + 1] = "<" .. key .. ">"
end
keys = {
  states = { pressed = "pressed" },
  modifiers = { shift = 1 },
  isPrintable = function(c) return c:match("^[\32-\126]$") ~= nil end,
}
for _, name in ipairs { "enter", "esc", "backspace", "delete", "left", "right", "up", "down", "home", "end", "pageUp", "pageDown" } do
  keys[name] = "<" .. name .. ">"
end
local at = 0
function keys.poll()
  turns = turns + 1
  if wait > 0 then wait = wait - 1 return nil end
  at = at + 1
  local k = script[at]
  if not k then return keys.states.pressed, 0, keys.esc end
  local name = k:match("^<(.*)>$")
  if not name then return keys.states.pressed, 0, k end
  if tonumber(name) then wait = tonumber(name) return nil end
  if name == "snap" then snap("turn " .. turns) return nil end
  if name:match("^push ") then
    inbox = inbox .. frame(assert(pushes[name:sub(6)], name))
    return nil
  end
  local shifted = name:match("^shift%+(.*)")
  return keys.states.pressed, shifted and 1 or 0, assert(keys[shifted or name], name)
end

-- the client's own loader, without the stripping
package.loaded["stripped"] = {
  load = function(path) return assert(loadfile(root .. path)) end,
  require = function(name)
    local mod = package.loaded[name]
    if mod == nil then
      mod = assert(loadfile(root .. "/lua/apps/" .. name:gsub("%.", "/") .. ".lua"))()
      package.loaded[name] = mod
    end
    return mod
  end,
}

time_zone = 0
local ok, err = pcall(assert(loadfile(root .. "/lua/apps/mesh/main.lua")))
snap("end, after " .. turns .. " turns and " .. sent_frames .. " frames sent")
if not ok then say("ERROR: %s", tostring(err)) os.exit(1) end
