--[[

  mesh - MeshCore radio client

  Usage:
    mesh [host] [port]              connect to MeshCore node
    mesh -v [host] [port]           connect with verbose output
    mesh [host] [port] [logfile]    log output to /lua/var/log/<logfile>

]]

local c = require("simple-colors")
local stripped = require("stripped")

return {
  name = "mesh",
  category = "net",
  help = c.cyan.."mesh"..c.yellow.." [-v] [host] [port] [logfile]"..c.white.." - MeshCore radio client",
  run = function(args, sh)
    if args then
      arg = args
    end
    local client = stripped.load("/lua/apps/mesh/main.lua")
    term.loadFont("/lua/fonts/ProggyClean.fnt")
    -- an error used to leave the shell in the client's font
    local ok, err = pcall(client)
    term.loadFont("/lua/fonts/HP6x8.fnt")
    if not ok then error(err, 0) end
  end
}
