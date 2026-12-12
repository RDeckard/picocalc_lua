-- Checks the MeshCore client on the host, with the socket, the terminal and the device's sys table stubbed:
-- packet handling, the contact store, timestamps, the message buffer and what "-v" and a log file add.
--
--   lua5.4 tools/mesh/tests.lua
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]*$") or "."
local fails, passes = 0, 0
local function check(name, cond, detail)
  if cond then passes = passes + 1 else fails = fails + 1; print("FAIL: " .. name .. (detail and ("  -- " .. tostring(detail)) or "")) end
end

local free = 100 * 1024
sys = { freeMemory = function() return free end }
local sent = {}
socket = {
  tcp = function()
    return {
      connect = function() return true end,
      send = function(_, data) sent[#sent + 1] = data; return #data end,
      settimeout = function() end,
      receive = function() return nil, "timeout" end,
      close = function() end,
    }
  end,
}

local written = {}
colors = setmetatable({}, { __index = function(_, name) return name end })
term = setmetatable({
  getSize = function() return 40, 12 end,
  write = function(text) written[#written + 1] = text end,
  getTextColor = function() return "white" end,
  getBackgroundColor = function() return "black" end,
}, { __index = function() return function() end end })

local modules = here .. "/../../sd_files/lua/modules/mesh/"
local Client = assert(loadfile(modules .. "client.lua"))()
local UI = assert(loadfile(modules .. "ui.lua"))()
local monitor = assert(loadfile(modules .. "monitor.lua"))()
package.loaded["lua/modules/mesh/emoji"] = assert(loadfile(modules .. "emoji.lua"))()

local function pubkey(i) return string.rep(string.char(i % 256, i // 256), 16) end
local function contact_packet(code, i, name, ctype, lastmod)
  return string.char(code) .. pubkey(i) .. string.char(ctype, 7, 0xFF) .. string.rep("\0", 64)
    .. name .. string.rep("\0", 32 - #name) .. string.pack("<I4", 0) .. string.rep("\0", 8) .. string.pack("<I4", lastmod)
end

local function connected()
  local c = Client.new({})
  local events = {}
  for _, name in ipairs{"contacts_loaded", "new_advert", "dm_recv", "time_synced", "error", "advert"} do
    c:on(name, function(...) events[#events + 1] = table.pack(name, ...) end)
  end
  assert(c:connect())
  sent = {}
  return c, events
end
local function last(events, name)
  for i = #events, 1, -1 do if events[i][1] == name then return events[i] end end
end
local function load_contacts(c, count)
  c:handle_packet("\2")
  for i = 1, count do
    c:handle_packet(contact_packet(3, i, "Node " .. i .. "  ", 1 + i % 2, 1700000000 + i))
  end
  c:handle_packet("\4" .. string.pack("<I4", 1700009999))
end

do
  local c, ev = connected()
  load_contacts(c, 3)
  local k = c.contacts
  check("three contacts kept", #k.names == 3 and #k.key1 == 3 and #k.key2 == 3 and #k.kinds == 3 and #k.lastmods == 3)
  check("name is trimmed", k.names[2] == "Node 2", k.names[2])
  check("the key is kept as numbers", math.type(k.key1[2]) == "integer" and math.type(k.key2[2]) == "integer")
  check("and gives back the key's first six bytes", c:contact_prefix(2) == pubkey(2):sub(1, 6))
  check("type, flags and lastmod", k.kinds[2] & 0xFF == 1 and k.kinds[3] & 0xFF == 2 and k.kinds[1] >> 8 == 7 and k.lastmods[3] == 1700000003)
  local e = last(ev, "contacts_loaded")
  check("contacts_loaded reports the count and none left out", e and e[2] == 3 and e[3] == 0)
  check("time falls back to the newest contact", last(ev, "time_synced") and last(ev, "time_synced")[2] == 1700000003)
  check("a key is found", c:find_contact("xx" .. pubkey(3), 3) == 3)
  check("an unknown key is not", c:find_contact("abcdef", 1) == nil)
  check("nor one that differs in its last two bytes", c:find_contact(pubkey(3):sub(1, 4) .. "zz", 1) == nil)
  check("a name is looked up", c:lookup_name(pubkey(1), 1) == "Node 1")
  check("an unknown sender is shown in hex", c:lookup_name("..abcdef", 3) == "616263646566")

  c:handle_packet(string.char(0x10, 40, 0, 0) .. pubkey(2):sub(1, 6) .. string.char(1, 0) .. string.pack("<I4", 1700000500) .. "hi\r\nthere\0junk")
  e = last(ev, "dm_recv")
  check("a direct message names its sender", e and e[2] == "Node 2" and e[3] == "hi there", e and e[3])

  check("a direct message is sent", c:send_dm(2, "yo") == true)
  local frame = sent[#sent]
  check("it carries the contact's prefix", frame and frame:sub(1, 1) == "<" and frame:sub(11, 16) == pubkey(2):sub(1, 6) and frame:sub(17) == "yo")
  check("an index past the list is refused", c:send_dm(9, "yo") == false and last(ev, "error") ~= nil)
  check("a known packet is reported as handled, another not", c:handle_packet("\0") == true and c:handle_packet("\x81" .. pubkey(1)) == false)

  c:handle_packet(contact_packet(0x8A, 2, "Renamed", 2, 1700000900))
  check("an advert from a known node updates it", #k.names == 3 and k.names[2] == "Renamed" and k.kinds[2] == 2 | 7 << 8 and k.lastmods[2] == 1700000900)
  c:handle_packet(contact_packet(0x8A, 40, "Newcomer", 1, 0))
  check("an advert from a new node adds it", #k.names == 4 and k.names[4] == "Newcomer" and c:find_contact(pubkey(40), 1) == 4)
  check("with the time it was heard", k.lastmods[4] >= 1700000003, k.lastmods[4])
  check("and is announced", last(ev, "new_advert") and last(ev, "new_advert")[2] == "Newcomer [C]")

  local before = k.lastmods[1]
  c:handle_packet("\128" .. pubkey(1))
  check("a plain advert refreshes lastmod", k.lastmods[1] >= before)

  c:handle_packet("\2")
  check("a new list replaces the old", #c.contacts.names == 0 and c.contacts_skipped == 0)
end

do
  local c, ev = connected()
  load_contacts(c, 205)
  local e = last(ev, "contacts_loaded")
  check("the list stops at 200", #c.contacts.names == 200 and e[2] == 200 and e[3] == 5, e[3])
  check("the last kept is the 200th", c.contacts.names[200] == "Node 200")
  c:handle_packet(contact_packet(0x8A, 300, "Late", 1, 0))
  check("a new node is not added to a full list", #c.contacts.names == 200 and c:find_contact(pubkey(300), 1) == nil)
end

do
  local c, ev = connected()
  c:handle_packet("\2")
  for i = 1, 10 do
    if i == 5 then free = 12 * 1024 end
    c:handle_packet(contact_packet(3, i, "Node " .. i, 1, 1700000000))
  end
  c:handle_packet("\4" .. string.pack("<I4", 0))
  free = 100 * 1024
  local e = last(ev, "contacts_loaded")
  check("contacts stop when memory is low", #c.contacts.names == 4 and e[2] == 4 and e[3] == 6, e[2])
  check("no field ran ahead of the others", #c.contacts.key1 == 4 and #c.contacts.key2 == 4 and #c.contacts.kinds == 4 and #c.contacts.lastmods == 4)
end

-- the device's floats have 24 bits, so a sum that is to stay exact must not go through one above 2^24
local function largest_float_floored(fn)
  local floor, largest = math.floor, 0
  math.floor = function(x)
    if math.type(x) == "float" and math.abs(x) > largest then largest = math.abs(x) end
    return floor(x)
  end
  local result = table.pack(pcall(fn))
  math.floor = floor
  assert(result[1], result[2])
  return largest, table.unpack(result, 2)
end

do
  local c, ev = connected()
  local clock = os.clock
  local now = 100.25
  os.clock = function() return now end
  c:handle_packet("\9" .. string.pack("<I4", 1762992001))
  check("the node's time is taken", last(ev, "time_synced") and last(ev, "time_synced")[2] == 1762992001)
  now = 103.75
  local largest, ts = largest_float_floored(function() return c:get_timestamp() end)
  check("a timestamp is the node's time plus whole seconds", ts == 1762992004 and math.type(ts) == "integer", ts)
  check("and no float the size of an epoch is formed on the way", largest < 2 ^ 24, largest)
  c:send_channel_msg(0, "x")
  check("it goes out exactly", sent[#sent] == "<" .. string.pack("<I2", 8) .. "\3\0\0" .. string.pack("<I4", 1762992004) .. "x")
  os.clock = clock
end

do
  local c = connected()
  load_contacts(c, 2)
  c:handle_packet("\x12\0" .. "Public" .. string.rep("\0", 26 + 16))
  local ui = UI.new(c)
  ui:init()
  ui:add_message("Node 1", "hi", "dm_in", nil, 1762992001)
  ui:add_message("Node 2", "yo", "dm_out", nil, 1762992002)
  ui:add_message("Ann", "hello all", "chan_in", 0, 1762992003)
  ui:add_message("", "mine", "chan_out", 3, 1762992004)
  ui:add_system("note")
  ui:add_error("oops", 1762992005)
  ui:add_message("", "sent", "ack", nil, 1762992006)
  check("a message is one string", type(ui.message_buffer[1]) == "string" and #ui.message_buffer == 7)
  local function shown(i) local prefix, text, kind = ui:format_message(ui.message_buffer[i]) return prefix .. text, kind end
  check("a direct message in", shown(1) == "[00:00:01] [Node 1] hi", shown(1))
  check("a direct message out", shown(2) == "[00:00:02] [-> Node 2] yo", shown(2))
  check("a channel message in, with its sender", shown(3) == "[00:00:03] <0:Public> Ann: hello all", shown(3))
  check("a channel message out", shown(4) == "[00:00:04] <3> mine", shown(4))
  check("a system line without a time", shown(5) == "*** note", shown(5))
  check("an error and an ack", shown(6) == "[00:00:05] !!! oops" and shown(7) == "[00:00:06]   > sent")
  check("each kind has its color", select(2, shown(1)) == 1 and select(2, shown(7)) == 7)

  ui.tz_offset = -5
  check("a time zone west", ui:format_time(1762992001) == "[19:00:01] ", ui:format_time(1762992001))
  ui.tz_offset = 5.5
  local largest, text = largest_float_floored(function() return ui:format_time(1762992001) end)
  check("a time zone with a half hour", text == "[05:30:01] " and largest < 2 ^ 24, text)
  ui.tz_offset = 0

  ui:add_message("Node 1", "\xF0\x9F\x98\x84 and \xE2\x80\x9Cquotes\xE2\x80\x9D", "dm_in", nil, 0)
  check("emoji and typography are made plain on the way in", shown(8) == '[Node 1] :smile: and "quotes"', shown(8))

  ui:clear_messages()
  for i = 1, 45 do ui:add_system("line " .. i .. (i == 44 and string.rep(" long", 12) or "")) end
  check("the buffer stops at 40", #ui.message_buffer == 40 and #ui.line_counts == 40 and shown(1) == "*** line 6", shown(1))
  written = {}
  ui:refresh()
  local screen = table.concat(written)
  check("the newest lines are drawn", screen:find("*** line 45", 1, true) and not screen:find("*** line 30", 1, true))
  check("a long one is wrapped and counted as its lines", ui.line_counts[39] == 2 and ui.line_counts[40] == 1, ui.line_counts[39])
  ui:add_system("one more")
  check("the counts move with the messages", ui.line_counts[38] == 2 and ui.line_counts[40] == 0)
  ui:clear_messages()
  check("clearing empties both", #ui.message_buffer == 0 and #ui.line_counts == 0)
end

do
  local function monitored(verbose, logging)
    local c = connected()
    load_contacts(c, 2)
    local lines = {}
    local ui = { add_system = function(_, text, ts) lines[#lines + 1] = "ui: " .. text end }
    monitor.install(c, ui, verbose, logging and function(text) lines[#lines + 1] = "log: " .. text end)
    return c, lines
  end
  local rx = "\x88\xF0\xB0\x11\2\x1A\x2B" .. string.rep("\5", 12) .. "\xFAHilltop\0"

  local c, lines = monitored(false, true)
  c:handle_packet("\x80" .. pubkey(1))
  check("a log lists each packet and names an advert's sender",
    lines[1] == "log: [ADVERT] (33B): " .. string.rep("01 00", 16, " ") and lines[2] == "log: advert from Node 1", lines[2])
  check("the client still handles what it knows", c.contacts.lastmods[1] >= 1700000001)
  c, lines = monitored(false, true)
  c:handle_packet("\x81" .. pubkey(2))
  c:handle_packet(rx)
  c:handle_packet("\x87\0" .. pubkey(1):sub(1, 6) .. "up 5d\0x")
  c:handle_packet("\x8B\0" .. "abcdef" .. "12345")
  c:handle_packet("\x84\xF4\xA0\0abcdef")
  c:handle_packet("\x89\0\3\x81" .. string.rep("\1", 8))
  c:handle_packet("\x8E\x10\xB0\2\1\2xyz")
  c:handle_packet("\x90\xAA")
  c:handle_packet("\x12\2" .. "Hikers" .. string.rep("\0", 26 + 16))
  c:handle_packet("")
  local want = {
    "log: [PATH_UPDATED] (33B): " .. string.rep("02 00", 16, " "), "log: path updated: Node 2",
    'log: ADVERT SNR=-4.0 RSSI=-80 hops=2 [1A>2B] "Hilltop"',
    "log: [STATUS_RESP] (15B): 00 01 00 01 00 01 00 75 70 20 35 64 00 78", "log: status from Node 1: up 5d",
    "log: [TELEMETRY] (13B): 00 61 62 63 64 65 66 31 32 33 34 35", "log: telemetry from 616263646566 (5B)",
    "log: [RAW_DATA] (10B): F4 A0 00 61 62 63 64 65 66", "log: raw data: SNR=-3.0 RSSI=-96 (6B)",
    "log: [TRACE_DATA] (12B): 00 03 81 01 01 01 01 01 01 01 01", "log: trace: path_len=3 flags=0x81",
    "log: [CONTROL_DATA] (9B): 10 B0 02 01 02 78 79 7A", "log: control: SNR=4.0 RSSI=-80 path=2 (9B)",
    "log: [0x90] (2B): AA", "log: unk 0x90 (2B): AA",
    "log: [CHANNEL_INFO] (50B): 02 48 69 6B 65 72 73" .. string.rep(" 00", 42), "log: channel 2: Hikers",
  }
  for i = 1, math.max(#want, #lines) do
    check("log line " .. i, lines[i] == want[i], tostring(lines[i]) .. "  /  " .. tostring(want[i]))
  end

  c, lines = monitored(true, false)
  c:handle_packet("\x80" .. pubkey(1))
  c:handle_packet("\x81" .. pubkey(2))
  c:handle_packet(rx)
  c:handle_packet("\x87\0" .. pubkey(1):sub(1, 6) .. "up 5d\0x")
  c:handle_packet("\x90\xAA")
  check("-v alone shows adverts, paths and radio packets and nothing else",
    #lines == 3 and lines[1] == "ui: advert from Node 1" and lines[2] == "ui: path updated: Node 2"
    and lines[3] == 'ui: ADVERT SNR=-4.0 RSSI=-80 hops=2 [1A>2B] "Hilltop"', table.concat(lines, " | "))

  c, lines = monitored(true, true)
  c:handle_packet(rx)
  check("with both, a radio packet goes to the log and the screen", #lines == 2 and lines[1]:sub(1, 5) == "log: " and lines[2]:sub(1, 4) == "ui: ")
  c:handle_packet("\x88\1\2\x7C")
  check("a radio packet of unknown type and no payload", lines[3] == "log: T15 SNR=0.2 RSSI=2 hops=0 (0B)", lines[3])
end

print(string.format("%d checks, %d failed", passes + fails, fails))
os.exit(fails == 0 and 0 or 1)
