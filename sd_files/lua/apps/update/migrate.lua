-- Brings a card laid out as releases up to v0.8.0 had it, with files at the card's root and
-- directly under /lua, to the present layout. /lua/main.lua runs it while /shell.lua exists.

local OLD_FILES = "/lua/apps/update/old-files.txt"
local MARKER = "/shell.lua"

-- settings, history and logs: {old path, present path}
local FILES = {
  {"/lua/picolua.conf", "/lua/conf/picolua.conf"},
  {"/lua/wifi.conf", "/lua/conf/wifi.conf"},
  {"/lua/wx.conf", "/lua/conf/wx.conf"},
  {"/lua/asteroids.conf", "/lua/conf/asteroids.conf"},
  {"/lua/gravity.conf", "/lua/conf/gravity.conf"},
  {"/lua/shell/update_config.lua", "/lua/conf/update.conf"},
  {"/lua/shell/.shell_history", "/lua/var/shell_history"},
  {"/lua/botwarz/debug.log", "/lua/var/log/botwarz.log"},
  {"/irc_debug.log", "/lua/var/log/irc_debug.log"},
  {"/lua/http.dbg.txt", "/lua/var/log/http.dbg.txt"},
  {"/version.txt", "/lua/version.txt"},
}

-- Directories of the old layout. Once the files a release put there are deleted, anything left
-- in them is the owner's own and is moved: {old directory, present directory}
local DIRS = {
  {"/lua/shell/commands", "/lua/commands"},
  {"/lua/shell/modules", "/lua/modules"},
  {"/lua/shell/screenshots", "/lua/screenshots"},
  {"/lua/shell", "/lua/var"},
  {"/lua/botwarz", "/lua/apps/botwarz"},
  {"/lua/zmachine", "/lua/apps/zmachine"},
  {"/lua/modules/irc", "/lua/apps/irc"},
  -- the mesh client wrote its logs and exports beside its modules
  {"/lua/modules/mesh", "/lua/var/log"},
  {"/fonts", "/lua/fonts"},
  {"/backup", "/lua/var/backup"},
  {"/cc", "/lua/var/cc"},
}

local moved, removed, left = 0, 0, 0

local function make_dirs(path)
  local at = ""
  for part in path:gmatch("[^/]+") do
    at = at .. "/" .. part
    if not fs.exists(at) then fs.makeDir(at) end
  end
end

local function remove(path)
  if pcall(fs.delete, path) then removed = removed + 1 else left = left + 1 end
end

-- With replace set, a file already at the present path is the one to keep and the old one is
-- deleted. Without it the old file stays where it is, so that nothing of the owner's is lost.
local function relocate(old, new, replace)
  if not fs.exists(old) then return end
  if fs.exists(new) then
    if replace then remove(old) else left = left + 1 end
    return
  end
  make_dirs(new:match("^(.*)/[^/]+$"))
  if pcall(fs.move, old, new) then moved = moved + 1 else left = left + 1 end
end

local function relocate_dir(old, new)
  if not fs.exists(old) then return end
  for _, entry in ipairs(fs.list(old) or {}) do
    local from, to = old .. "/" .. entry.name, new .. "/" .. entry.name
    if entry.isDir then relocate_dir(from, to) else relocate(from, to, false) end
  end
  -- fails, leaving the directory, while anything is still in it
  pcall(fs.delete, old)
end

local list = assert(fs.open(OLD_FILES, "r"), OLD_FILES .. " is missing")
local old_files = list:readAll() or ""
list:close()

term.write("Moving the card's files to the new layout...\n")

for _, pair in ipairs(FILES) do
  relocate(pair[1], pair[2], true)
end

for line in old_files:gmatch("[^\r\n]+") do
  local path = "/" .. line
  if path ~= MARKER and fs.exists(path) then remove(path) end
end
old_files = nil

for _, pair in ipairs(DIRS) do
  relocate_dir(pair[1], pair[2])
end

-- the screenshot key of firmware up to v0.8.0 writes to the card's root
for _, entry in ipairs(fs.list("/") or {}) do
  if not entry.isDir and entry.name:match("^screen%d%d%d%.bmp$") then
    relocate("/" .. entry.name, "/lua/screenshots/" .. entry.name, false)
  end
end

-- last, so that a run cut short by a restart is run again
if fs.exists(MARKER) then remove(MARKER) end

term.write(string.format("\27[92mDone:\27[97m %d moved, %d old files removed", moved, removed))
if left > 0 then
  term.write(string.format(", %d left where they were", left))
end
term.write("\n")
