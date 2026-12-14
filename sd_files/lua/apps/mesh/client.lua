--[[

  mesh/client.lua - MeshCore Binary Protocol Client

  Handles TCP connection to a MeshCore companion radio node,
  binary frame encoding/decoding, contact storage, and event emission.

  Sync orchestration is handled by the caller (mesh.lua), not here.
  This module only sends frames and emits events.

]]

local Client = {}
Client.__index = Client

-- Protocol constants
local FRAME_OUT     <const> = 0x3C  -- '<' outbound frame marker
local FRAME_IN      <const> = 0x3E  -- '>' inbound frame marker
local MAX_PAYLOAD   <const> = 300

-- Outbound command bytes
local CMD_APP_START       <const> = 0x01
local CMD_SEND_TXT_MSG    <const> = 0x02
local CMD_SEND_CHAN_MSG   <const> = 0x03
local CMD_GET_CONTACTS    <const> = 0x04
local CMD_GET_DEVICE_TIME <const> = 0x05
local CMD_SYNC_NEXT_MSG   <const> = 0x0A
local CMD_GET_BATT        <const> = 0x14
local CMD_SEND_LOGIN      <const> = 0x1A
local CMD_LOGOUT          <const> = 0x1D
local CMD_GET_CHANNEL     <const> = 0x1F

-- Inbound response bytes
local RSP_OK              <const> = 0x00
local RSP_ERR             <const> = 0x01
local RSP_CONTACT_START   <const> = 0x02
local RSP_CONTACT         <const> = 0x03
local RSP_CONTACT_END     <const> = 0x04
local RSP_SELF_INFO       <const> = 0x05
local RSP_MSG_SENT        <const> = 0x06
local RSP_CONTACT_MSG_V1  <const> = 0x07
local RSP_CHANNEL_MSG_V1  <const> = 0x08
local RSP_CURR_TIME       <const> = 0x09
local RSP_NO_MORE_MSGS    <const> = 0x0A
local RSP_BATTERY         <const> = 0x0C
local RSP_CONTACT_MSG_V3  <const> = 0x10
local RSP_CHANNEL_MSG_V3  <const> = 0x11
local RSP_CHANNEL_INFO    <const> = 0x12

-- Push notification bytes (mesh/monitor has those that only -v and a log file show)
local PUSH_ADVERT         <const> = 0x80
local PUSH_ACK            <const> = 0x82
local PUSH_MSGS_WAITING   <const> = 0x83
local PUSH_LOGIN_SUCCESS  <const> = 0x85
local PUSH_LOGIN_FAILED   <const> = 0x86
local PUSH_NEW_ADVERT     <const> = 0x8A

-- Max contacts to store
local MAX_CONTACTS <const> = 200

-- Contacts are not added below this much free memory, which the client needs to go on working
local LOW_MEMORY <const> = 16 * 1024

-- A contact is known by the first six bytes of its public key, kept as two numbers: as a string they cost 39 bytes
local KEY <const> = "<i4I2"

-- One array per field, with type and flags sharing a number: a table for each contact took twice the memory
local function new_contacts()
  return { names = {}, key1 = {}, key2 = {}, kinds = {}, lastmods = {} }
end

function Client.new(config)
  config = config or {}
  local self = setmetatable({
    host = config.host or "192.168.77.222",
    port = config.port or 5000,

    sock = nil,
    recv_buf = "",
    connected = false,

    -- Self info from node
    self_name = nil,
    self_pubkey = nil,
    self_prefix = nil,

    -- Contact storage (key prefix only, no full pubkey)
    contacts = new_contacts(),
    contacts_skipped = 0, -- sent by the node but not kept
    contacts_lastmod = 0, -- for incremental sync

    -- Login state
    logged_in = false,
    login_prefix = nil,
    login_perms = 0,

    -- Channel names
    channel_names = {},       -- index -> name string

    -- Battery
    battery_pct = nil,

    -- Time sync: store node's epoch and os.clock() at sync moment
    time_synced = false,
    node_time_base = 0,    -- node's epoch seconds when synced
    clock_base = 0,         -- os.clock() value when synced
    picocalc_clock_offset = 0, -- node_epoch - os.time() at sync

    -- Event callbacks
    callbacks = {},

    -- Socket timeout for non-blocking reads
    recv_timeout = 0.05,
    connect_timeout = 10000,
  }, Client)

  return self
end

-- Event system
function Client:on(event, callback)
  if not self.callbacks[event] then
    self.callbacks[event] = {}
  end
  table.insert(self.callbacks[event], callback)
end

function Client:emit(event, ...)
  local cbs = self.callbacks[event]
  if cbs then
    for _, cb in ipairs(cbs) do
      cb(...)
    end
  end
end

-- Connect to the MeshCore node
function Client:connect()
  if self.connected then
    return false, "already connected"
  end

  collectgarbage("collect")

  local sock, err = socket.tcp()
  if not sock then
    return false, "failed to create socket: " .. (err or "unknown")
  end

  self.sock = sock

  local ok, conn_err = sock:connect(self.host, self.port, self.connect_timeout)
  if not ok then
    sock:close()
    self.sock = nil
    return false, "connection failed: " .. (conn_err or "unknown")
  end

  self.connected = true
  self.recv_buf = ""

  self:emit("connecting")

  -- Send APP_START: cmd, app_ver, reserved(6), app_name
  local payload = string.pack("BB", CMD_APP_START, 0x03) .. "\0\0\0\0\0\0" .. "mccli\0"
  self:send_frame(payload)

  self:emit("connected")

  -- Request device time (for timestamps), contacts, and battery
  -- Channel names are fetched after contacts load (by caller) to avoid OOM
  self:get_device_time()
  self:get_contacts()
  self:get_battery()

  return true
end

-- Disconnect from the node
function Client:disconnect()
  if not self.connected then
    return
  end

  if self.sock then
    self.sock:close()
    self.sock = nil
  end

  self.connected = false
  self.recv_buf = ""

  self:emit("disconnected", "disconnected")
  collectgarbage("collect")
end

-- Send a framed payload: [0x3C][size:2 LE][payload]
function Client:send_frame(payload)
  if not self.sock or not self.connected then
    return false
  end

  local size = #payload
  if size > MAX_PAYLOAD then
    self:emit("error", "payload too large: " .. size)
    return false
  end

  local frame = string.pack("<BI2", FRAME_OUT, size) .. payload
  local sent, err = self.sock:send(frame)
  if not sent then
    self:emit("error", "send failed: " .. (err or "unknown"))
    return false
  end

  return true
end

-- Try to receive one complete frame (non-blocking)
-- Returns payload string or nil
function Client:recv_frame()
  -- Check if buffer already contains a complete frame before reading more.
  -- Without this guard, each call reads 303 bytes but only extracts ~151,
  -- causing recv_buf to grow unboundedly during data floods (e.g. contacts).
  local have_frame = false
  if #self.recv_buf >= 3 then
    local m = string.byte(self.recv_buf, 1)
    if m == FRAME_IN then
      local sz = string.unpack("<I2", self.recv_buf, 2)
      if sz <= MAX_PAYLOAD and #self.recv_buf >= 3 + sz then
        have_frame = true
      end
    end
  end

  if not have_frame and self.sock then
    self.sock:settimeout(self.recv_timeout)
    local chunk, err = self.sock:receive(303)
    if chunk then
      self.recv_buf = self.recv_buf .. chunk
    elseif err == "closed" or err == "connection closed" then
      self.connected = false
      self:emit("disconnected", "connection closed by node")
      return nil
    end
  end

  -- Need at least 3 bytes for header
  if #self.recv_buf < 3 then
    return nil
  end

  local marker = string.byte(self.recv_buf, 1)
  if marker ~= FRAME_IN then
    -- Try to find next frame marker
    local pos = self.recv_buf:find(string.char(FRAME_IN), 2, true)
    if pos then
      self.recv_buf = self.recv_buf:sub(pos)
    else
      self.recv_buf = ""
    end
    return nil
  end

  local size = string.unpack("<I2", self.recv_buf, 2)
  if size > MAX_PAYLOAD then
    -- Bad frame, skip marker
    self.recv_buf = self.recv_buf:sub(2)
    return nil
  end

  -- Check if we have the full payload
  if #self.recv_buf < 3 + size then
    return nil
  end

  local payload = self.recv_buf:sub(4, 3 + size)
  self.recv_buf = self.recv_buf:sub(4 + size)

  return payload
end

-- Poll for incoming frames (non-blocking)
function Client:poll()
  if not self.connected then
    return false
  end

  local frame = self:recv_frame()
  local count = 0
  while frame do
    self:handle_packet(frame)
    count = count + 1
    collectgarbage("collect")
    if count >= 3 then break end
    frame = self:recv_frame()
  end

  return self.connected
end

-- Dispatch a received packet by its first byte; false for one the client has no use for
function Client:handle_packet(data)
  if #data < 1 then return false end

  local cmd = string.byte(data, 1)

  if cmd == RSP_OK then
    self:emit("resp_ok")
  elseif cmd == RSP_ERR then
    self:emit("error", "node returned error")
  elseif cmd == RSP_SELF_INFO then
    self:handle_self_info(data)
  elseif cmd == RSP_CONTACT_START then
    self:handle_contact_start(data)
  elseif cmd == RSP_CONTACT then
    self:handle_contact(data)
  elseif cmd == RSP_CONTACT_END then
    self:handle_contact_end(data)
  elseif cmd == RSP_MSG_SENT then
    self:handle_msg_sent(data)
  elseif cmd == RSP_CONTACT_MSG_V1 then
    self:handle_contact_msg(data, false)
  elseif cmd == RSP_CONTACT_MSG_V3 then
    self:handle_contact_msg(data, true)
  elseif cmd == RSP_CHANNEL_MSG_V1 then
    self:handle_channel_msg(data, false)
  elseif cmd == RSP_CHANNEL_MSG_V3 then
    self:handle_channel_msg(data, true)
  elseif cmd == RSP_CHANNEL_INFO then
    self:handle_channel_info(data)
  elseif cmd == RSP_CURR_TIME then
    self:handle_curr_time(data)
  elseif cmd == RSP_NO_MORE_MSGS then
    self:emit("no_more_msgs")
  elseif cmd == RSP_BATTERY then
    self:handle_battery(data)
  elseif cmd == PUSH_ACK then
    self:handle_ack(data)
  elseif cmd == PUSH_MSGS_WAITING then
    self:emit("msgs_waiting")
  elseif cmd == PUSH_LOGIN_SUCCESS then
    self:handle_login_success(data)
  elseif cmd == PUSH_LOGIN_FAILED then
    self:emit("login_failed")
  elseif cmd == PUSH_NEW_ADVERT then
    self:handle_new_advert(data)
  elseif cmd == PUSH_ADVERT then
    self:handle_advert(data)
  else
    return false
  end
  return true
end

-- Handle SELF_INFO response
-- Layout: code(1) type(1) tx_power(1) max_tx(1) pubkey(32) lat(4) lon(4)
--         multi_acks(1) loc_policy(1) telemetry(1) manual_add(1)
--         freq(4) bw(4) sf(1) cr(1) name(var, null-terminated)
function Client:handle_self_info(data)
  if #data < 58 then return end

  self.self_pubkey = data:sub(5, 36)
  self.self_prefix = data:sub(5, 10)

  -- Name starts at byte 59 (offset 58)
  local name_start = 59
  if #data >= name_start then
    local name = data:sub(name_start)
    local null_pos = name:find("\0")
    if null_pos then
      name = name:sub(1, null_pos - 1)
    end
    self.self_name = name
  else
    self.self_name = "node"
  end

  self:emit("self_info", self.self_name, self.self_pubkey)
end

-- Handle CONTACT_START
function Client:handle_contact_start(data)
  self.contacts = new_contacts()
  self.contacts_skipped = 0
  collectgarbage("collect")
end

-- Name, type with flags above it, and lastmod of a CONTACT or NEW_ADVERT packet
local function parse_contact(data)
  local name = data:sub(101, 132)
  local null_pos = name:find("\0")
  if null_pos then
    name = name:sub(1, null_pos - 1)
  end
  name = name:gsub("%s+$", "")

  local lastmod = 0
  if #data >= 148 then
    lastmod = string.unpack("<I4", data, 145)
  end

  return name, string.byte(data, 34) | string.byte(data, 35) << 8, lastmod
end

function Client:add_contact(data, name, kind, lastmod)
  local c = self.contacts
  local idx = #c.names + 1
  if idx > MAX_CONTACTS or sys.freeMemory() < LOW_MEMORY then
    self.contacts_skipped = self.contacts_skipped + 1
    return nil
  end
  c.names[idx] = name
  c.key1[idx], c.key2[idx] = string.unpack(KEY, data, 2)
  c.kinds[idx] = kind
  c.lastmods[idx] = lastmod
  return idx
end

-- Handle CONTACT
function Client:handle_contact(data)
  if #data < 136 then return end
  self:add_contact(data, parse_contact(data))
  collectgarbage("collect")
end

-- Handle CONTACT_END
function Client:handle_contact_end(data)
  if #data >= 5 then
    self.contacts_lastmod = string.unpack("<I4", data, 2)
  end
  -- Fallback time sync from contact lastmod timestamps
  self:sync_time_from_contacts()
  collectgarbage("collect")
  self:emit("contacts_loaded", #self.contacts.names, self.contacts_skipped)
end

-- Handle contact message (DM) - V1 and V3
function Client:handle_contact_msg(data, is_v3)
  local offset = 2
  if is_v3 then
    offset = offset + 3
  end

  if #data < offset + 12 then return end

  local prefix = data:sub(offset, offset + 5)
  local sender = self:lookup_name(data, offset)
  offset = offset + 6
  local path_len = string.byte(data, offset)
  offset = offset + 1
  local txt_type = string.byte(data, offset)
  offset = offset + 1
  local ts = string.unpack("<I4", data, offset)
  offset = offset + 4
  local text = data:sub(offset)
  local null_pos = text:find("\0")
  if null_pos then
    text = text:sub(1, null_pos - 1)
  end
  text = text:gsub("[\r\n]+", " ")

  self:emit("dm_recv", sender, text, prefix, ts, path_len, txt_type)
end

-- Handle channel message - V1 and V3
function Client:handle_channel_msg(data, is_v3)
  local offset = 2
  if is_v3 then
    offset = offset + 3
  end

  if #data < offset + 7 then return end

  local ch_idx = string.byte(data, offset)
  offset = offset + 1
  local path_len = string.byte(data, offset)
  offset = offset + 1
  local txt_type = string.byte(data, offset)
  offset = offset + 1
  local ts = string.unpack("<I4", data, offset)
  offset = offset + 4
  local text = data:sub(offset)
  local null_pos = text:find("\0")
  if null_pos then
    text = text:sub(1, null_pos - 1)
  end
  text = text:gsub("[\r\n]+", " ")

  self:emit("channel_recv", ch_idx, text, ts, path_len, txt_type)
end

-- Handle MSG_SENT
function Client:handle_msg_sent(data)
  if #data < 2 then return end
  local msg_type = string.byte(data, 2)
  local expected_ack = 0
  local suggested_timeout = 0
  if #data >= 6 then
    expected_ack = string.unpack("<I4", data, 3)
  end
  if #data >= 10 then
    suggested_timeout = string.unpack("<I4", data, 7)
  end
  self:emit("msg_sent", msg_type, expected_ack, suggested_timeout)
end

-- Handle BATTERY
-- Layout: code(1) milli_volts(uint16 LE) used_kb(uint32) total_kb(uint32)
function Client:handle_battery(data)
  if #data >= 3 then
    local mv = string.unpack("<I2", data, 2)
    -- Convert millivolts to voltage string (e.g. 3850 -> "3.85v")
    self.battery_mv = mv
    self.battery_display = string.format("%.2fv", mv / 1000)
    self:emit("battery", mv)
  end
end

-- Handle ACK
function Client:handle_ack(data)
  if #data >= 5 then
    local ack_code = string.unpack("<I4", data, 2)
    self:emit("ack", ack_code)
  end
end

-- Handle LOGIN_SUCCESS
function Client:handle_login_success(data)
  if #data >= 8 then
    self.login_perms = string.byte(data, 2)
    self.login_prefix = data:sub(3, 8)
    self.logged_in = true
    self:emit("login_success", self.login_perms)
  end
end

-- Handle PUSH_ADVERT: code + pubkey(32)
-- Update lastmod on existing contacts
function Client:handle_advert(data)
  if #data < 33 then return end
  local idx = self:find_contact(data, 2)
  if idx then
    local ts = self:get_timestamp()
    if ts > 0 then
      self.contacts.lastmods[idx] = ts
    end
  end
end

-- Handle PUSH_NEW_ADVERT: same format as CONTACT
-- Add new contacts or update existing ones from full contact data
function Client:handle_new_advert(data)
  if #data < 136 then return end

  local name, kind, lastmod = parse_contact(data)
  -- Use current time if packet has no lastmod
  if lastmod == 0 then
    local ts = self:get_timestamp()
    if ts > 0 then lastmod = ts end
  end

  local c = self.contacts
  local idx = self:find_contact(data, 2)
  if idx then
    -- Update existing contact
    c.names[idx] = name
    c.kinds[idx] = kind
    if lastmod > 0 then
      c.lastmods[idx] = lastmod
    end
  else
    self:add_contact(data, name, kind, lastmod)
  end

  -- Emit event for display
  local ctype = kind & 0xFF
  local type_str = ""
  if ctype == 1 then type_str = " [C]"
  elseif ctype == 2 then type_str = " [R]"
  end
  self:emit("new_advert", name .. type_str)
end

-- Handle CURR_TIME response
function Client:handle_curr_time(data)
  if #data >= 5 then
    local node_epoch = string.unpack("<I4", data, 2)
    if node_epoch > 1000000000 then  -- sanity check: after ~2001
      self.node_time_base = node_epoch
      self.clock_base = os.clock()
      self.picocalc_clock_offset = node_epoch - os.time()
      self.time_synced = true
      self:emit("time_synced", node_epoch)
    end
  end
end

-- Sync time from contacts lastmod as fallback
function Client:sync_time_from_contacts()
  if self.time_synced then return end
  local max_lastmod = 0
  for _, lastmod in ipairs(self.contacts.lastmods) do
    if lastmod > max_lastmod then
      max_lastmod = lastmod
    end
  end
  if max_lastmod > 1000000000 then  -- sanity check
    self.node_time_base = max_lastmod
    self.clock_base = os.clock()
    self.picocalc_clock_offset = max_lastmod - os.time()
    self.time_synced = true
    self:emit("time_synced", max_lastmod)
  end
end

-- Get current timestamp using node's clock + elapsed time
function Client:get_timestamp()
  if self.time_synced then
    -- whole seconds are added as an integer: a float here has 24 bits, and the sum was rounded to 128 s
    return self.node_time_base + math.floor(os.clock() - self.clock_base)
  end
  return 0
end

-- Estimate current epoch using os.time() + offset from node sync
function Client:estimated_time()
  if self.time_synced then
    return os.time() + self.picocalc_clock_offset
  end
  return 0
end

-- Request device time from node
function Client:get_device_time()
  local payload = string.pack("B", CMD_GET_DEVICE_TIME)
  return self:send_frame(payload)
end

-- Send a direct message to a contact
function Client:send_dm(contact_idx, text)
  local prefix = self:contact_prefix(contact_idx)
  if not prefix then
    self:emit("error", "invalid contact index")
    return false
  end

  local ts = self:get_timestamp()
  local payload = string.pack("<BBB I4", CMD_SEND_TXT_MSG, 0x00, 0x00, ts) .. prefix .. text
  return self:send_frame(payload)
end

-- Send a channel message
function Client:send_channel_msg(ch_idx, text)
  local ts = self:get_timestamp()
  local payload = string.pack("<BBB I4", CMD_SEND_CHAN_MSG, 0x00, ch_idx, ts) .. text
  return self:send_frame(payload)
end

-- Send SYNC_NEXT_MESSAGE request
function Client:sync_next_message()
  local payload = string.pack("B", CMD_SYNC_NEXT_MSG)
  return self:send_frame(payload)
end

-- Request contact list
function Client:get_contacts()
  local payload = string.pack("<B I4", CMD_GET_CONTACTS, self.contacts_lastmod)
  return self:send_frame(payload)
end

-- Request battery status
function Client:get_battery()
  local payload = string.pack("B", CMD_GET_BATT)
  return self:send_frame(payload)
end

-- Request a single channel's info
function Client:get_channel(idx)
  local payload = string.pack("BB", CMD_GET_CHANNEL, idx)
  return self:send_frame(payload)
end

-- Request all 8 channels
function Client:get_all_channels()
  for i = 0, 7 do
    self:get_channel(i)
  end
end

-- Handle RSP_CHANNEL_INFO: code(1) + channel_idx(1) + name(32, null-padded) + secret(16)
function Client:handle_channel_info(data)
  if #data < 34 then return end
  local idx = string.byte(data, 2)
  local raw_name = data:sub(3, 34)
  local null_pos = raw_name:find("\0")
  if null_pos then raw_name = raw_name:sub(1, null_pos - 1) end
  raw_name = raw_name:gsub("%s+$", "")
  if raw_name ~= "" then
    self.channel_names[idx] = raw_name
  end
  self:emit("channel_info", idx, raw_name)
end

-- Return a display label for a channel: "0:Public" or just "3"
function Client:channel_label(idx)
  local name = self.channel_names[idx]
  if name then
    return idx .. ":" .. name
  end
  return tostring(idx)
end

-- Login with password (uses self_pubkey from SELF_INFO)
function Client:login(password)
  if not self.self_pubkey then
    self:emit("error", "no self info yet, cannot login")
    return false
  end
  local payload = string.pack("B", CMD_SEND_LOGIN) .. self.self_pubkey .. password
  return self:send_frame(payload)
end

-- Logout
function Client:logout()
  if not self.self_pubkey then
    return false
  end
  self.logged_in = false
  local payload = string.pack("B", CMD_LOGOUT) .. self.self_pubkey
  return self:send_frame(payload)
end

-- The six key bytes of a contact, as the node wants them
function Client:contact_prefix(idx)
  local c = self.contacts
  return c.key1[idx] and string.pack(KEY, c.key1[idx], c.key2[idx])
end

-- Name of the contact whose six key bytes are at pos in data, or those bytes in hex
function Client:lookup_name(data, pos)
  local idx = self:find_contact(data, pos)
  if idx then
    return self.contacts.names[idx]
  end
  return string.format("%02x%02x%02x%02x%02x%02x", string.byte(data, pos, pos + 5))
end

-- Index of the contact whose six key bytes are at pos in data
function Client:find_contact(data, pos)
  local k1, k2 = string.unpack(KEY, data, pos)
  local key2 = self.contacts.key2
  -- a search, as a map from key to index cost more than the keys
  for idx, k in ipairs(self.contacts.key1) do
    if k == k1 and key2[idx] == k2 then return idx end
  end
  return nil
end

return Client
