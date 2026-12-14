--[[

  mesh/monitor.lua - what "-v" and a log file show

  Lists every received packet in the log file and reports the push packets
  the client itself has no use for. mesh.lua loads it only for "-v" or a log
  file, as it takes about 8 KB that most sessions have no use for.

]]

local M = {}

local PUSH_ADVERT       <const> = 0x80
local PUSH_PATH_UPDATED <const> = 0x81
local PUSH_RAW_DATA     <const> = 0x84
local PUSH_STATUS_RESP  <const> = 0x87
local PUSH_LOG_RX_DATA  <const> = 0x88
local PUSH_TRACE_DATA   <const> = 0x89
local PUSH_TELEMETRY    <const> = 0x8B
local PUSH_CONTROL_DATA <const> = 0x8E

local PACKET_NAMES = {
  [0x00] = "OK", [0x01] = "ERR", [0x02] = "CONTACT_START", [0x03] = "CONTACT", [0x04] = "CONTACT_END",
  [0x05] = "SELF_INFO", [0x06] = "MSG_SENT", [0x07] = "CONTACT_MSG_V1", [0x08] = "CHANNEL_MSG_V1",
  [0x09] = "CURR_TIME", [0x0A] = "NO_MORE_MSGS", [0x0C] = "BATTERY", [0x10] = "CONTACT_MSG_V3",
  [0x11] = "CHANNEL_MSG_V3", [0x12] = "CHANNEL_INFO",
  [0x80] = "ADVERT", [0x81] = "PATH_UPDATED", [0x82] = "ACK", [0x83] = "MSGS_WAITING", [0x84] = "RAW_DATA",
  [0x85] = "LOGIN_OK", [0x86] = "LOGIN_FAIL", [0x87] = "STATUS_RESP", [0x88] = "LOG_RX_DATA",
  [0x89] = "TRACE_DATA", [0x8A] = "NEW_ADVERT", [0x8B] = "TELEMETRY", [0x8C] = "BINARY_RESP",
  [0x8E] = "CONTROL_DATA",
}

-- Mesh on-wire payload type names (header bits 5-2)
local MESH_TYPES = {
  [0] = "REQ", [1] = "RESP", [2] = "TXT", [3] = "ACK",
  [4] = "ADVERT", [5] = "GRP_TXT", [6] = "RAW",
  [7] = "GRP_DATA", [8] = "PATH",
}

-- A packet's bytes after its code, in hex
local function hex_dump(data)
  local hex = {}
  for i = 2, #data do
    hex[#hex + 1] = string.format("%02X", string.byte(data, i))
  end
  return table.concat(hex, " ")
end

local function signed(byte)
  return byte > 127 and byte - 256 or byte
end

-- PUSH_LOG_RX_DATA: code + SNR + RSSI + raw mesh packet
local function describe_rx(data)
  local header = string.byte(data, 4)
  local payload_type = (header >> 2) & 0x0F
  -- path_len follows the header, then one hash a hop
  local path_len = #data >= 5 and string.byte(data, 5) or 0
  local msg = string.format("%s SNR=%.1f RSSI=%d hops=%d",
    MESH_TYPES[payload_type] or string.format("T%d", payload_type),
    signed(string.byte(data, 2)) / 4.0, signed(string.byte(data, 3)), path_len)
  if path_len > 0 and #data >= 5 + path_len then
    local hashes = {}
    for i = 1, path_len do
      hashes[i] = string.format("%02X", string.byte(data, 5 + i))
    end
    msg = msg .. " [" .. table.concat(hashes, ">") .. "]"
  end

  local payload_start = 6 + path_len

  -- an advert carries the node's name after a 0xFA marker near its end
  if payload_type == 4 and #data > payload_start + 10 then
    for i = #data - 2, payload_start, -1 do
      if string.byte(data, i) == 0xFA then
        local name = data:sub(i + 1)
        local null_pos = name:find("\0")
        if null_pos then name = name:sub(1, null_pos - 1) end
        if #name >= 2 then return msg .. ' "' .. name .. '"' end
        break
      end
    end
  end

  return msg .. string.format(" (%dB)", math.max(0, #data - payload_start + 1))
end

-- verbose is true for "-v"; log writes a line to the log file and is nil without one
function M.install(client, ui, verbose, log)
  -- on screen for "-v", where the UI writes its lines to the log as well, and otherwise in the log alone
  local function note(text)
    if verbose then
      ui:add_system(text, client:estimated_time())
    elseif log then
      log(text)
    end
  end

  -- push packets the client leaves alone; all but the first two are for the log only
  local extra = {
    [PUSH_PATH_UPDATED] = function(data)
      if #data >= 33 then note("path updated: " .. client:lookup_name(data, 2)) end
    end,

    [PUSH_LOG_RX_DATA] = function(data)
      if #data < 4 then return end
      local msg = describe_rx(data)
      if log then log(msg) end
      if verbose then ui:add_system(msg, client:estimated_time()) end
    end,

    -- code + reserved + prefix(6) + data
    [PUSH_STATUS_RESP] = function(data)
      if not log or #data < 9 then return end
      local status = data:sub(9)
      local null_pos = status:find("\0")
      if null_pos then status = status:sub(1, null_pos - 1) end
      log("status from " .. client:lookup_name(data, 3) .. ": " .. status)
    end,

    -- code + reserved + prefix(6) + LPP data
    [PUSH_TELEMETRY] = function(data)
      if not log or #data < 9 then return end
      log("telemetry from " .. client:lookup_name(data, 3) .. " (" .. (#data - 8) .. "B)")
    end,

    -- code + SNR + RSSI + reserved + payload
    [PUSH_RAW_DATA] = function(data)
      if not log or #data < 4 then return end
      log(string.format("raw data: SNR=%.1f RSSI=%d (%dB)",
        signed(string.byte(data, 2)) / 4.0, signed(string.byte(data, 3)), #data - 4))
    end,

    -- code + reserved + path_len + flags + tag(4) + auth(4)
    [PUSH_TRACE_DATA] = function(data)
      if not log or #data < 10 then return end
      log(string.format("trace: path_len=%d flags=0x%02X", string.byte(data, 3), string.byte(data, 4)))
    end,

    -- code + SNR + RSSI + path_len + [path] + payload
    [PUSH_CONTROL_DATA] = function(data)
      if not log or #data < 4 then return end
      log(string.format("control: SNR=%.1f RSSI=%d path=%d (%dB)",
        signed(string.byte(data, 2)) / 4.0, signed(string.byte(data, 3)), string.byte(data, 4), #data))
    end,
  }

  local handle_packet = client.handle_packet

  -- takes the place of the client's own, which it calls for the packets the client knows
  function client:handle_packet(data)
    if #data < 1 then return false end
    local cmd = string.byte(data, 1)

    -- received radio packets are described rather than dumped
    if log and cmd ~= PUSH_LOG_RX_DATA then
      log(string.format("[%s] (%dB): %s", PACKET_NAMES[cmd] or string.format("0x%02X", cmd), #data, hex_dump(data)))
    end

    if handle_packet(self, data) then
      if cmd == PUSH_ADVERT and #data >= 33 then
        note("advert from " .. self:lookup_name(data, 2))
      end
      return true
    end

    local handler = extra[cmd]
    if handler then
      handler(data)
    elseif log then
      log(string.format("unk 0x%02X (%dB): %s", cmd, #data, hex_dump(data)))
    end
    return false
  end

  client:on("channel_info", function(idx, name)
    if name and name ~= "" then
      note("channel " .. idx .. ": " .. name)
    end
  end)
end

return M
