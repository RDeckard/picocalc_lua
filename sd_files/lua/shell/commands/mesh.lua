--[[

  mesh - MeshCore radio client

  Usage:
    mesh [host] [port]              connect to MeshCore node
    mesh -v [host] [port]           connect with verbose output
    mesh [host] [port] [logfile]    log output to /lua/modules/mesh/<logfile>

]]

local c = require("lua/modules/simple-colors")
local stripped = require("lua/modules/stripped")

return {
  name = "mesh",
  category = "net",
  help = c.cyan.."mesh"..c.yellow.." [-v] [host] [port] [logfile]"..c.white.." - MeshCore radio client",
  run = function(args, sh)
    if args then
      arg = args
    end
    local client = stripped.load("/lua/mesh.lua")
    term.loadFont("fonts/ProggyClean.fnt")
    -- an error used to leave the shell in the client's font
    local ok, err = pcall(client)
    term.loadFont("fonts/HP6x8.fnt")
    if not ok then error(err, 0) end
  end
}
