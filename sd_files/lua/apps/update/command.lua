--[[

  update.lua - Check for and install PicoCalc Lua updates

  Checks a remote git forge (GitHub, Forgejo, Gitea) for
  new releases. Downloads SD card file updates and/or
  firmware .uf2 files.

  Before updating, backs up current installation to a
  tar archive in /lua/var/backup/.

  Usage:
    update              - check and install updates
    update check        - check only, don't install
    update config       - show current update config

  Configuration is read from /lua/conf/update.conf when it
  exists; any key it leaves out, or the whole file, falls
  back to DEFAULT_CONFIG below.

]]

local c = require("simple-colors")

------------------------------------------------------------
-- DEFAULT CONFIG
------------------------------------------------------------
local DEFAULT_CONFIG = {
  -- "github", "forgejo", or "gitea"
  platform = "github",
  -- API host (include https://)
  host = "https://api.github.com",
  -- repository owner and name
  owner = "sg",
  repo = "picocalc_lua",
  -- download base URL for release assets
  -- (may differ from API host, e.g. github.com vs api.github.com)
  download_base = "https://github.com/sg/picocalc_lua/releases/download",
  -- release asset patterns: {tag} is the release tag and {board}
  -- the short board name build.sh uses, derived from sys.board
  sd_asset = "sd_files-{tag}.tar.gz",
  uf2_asset = "picolua-{board}-{tag}.uf2",
}

-- on firmware up to v0.6.7 unpacking needs one unbroken 32 KB block for the
-- gzip window, and has failed to get it when the largest block free
-- beforehand was 33 KB or less
local SPARE_BLOCK = 48 * 1024
-- later firmware takes the window in blocks of gzip.blockSize, so that only
-- the amount free matters
local SPARE_TOTAL = 64 * 1024

------------------------------------------------------------
-- HELPERS
------------------------------------------------------------

-- returns the config and where it came from, or nil and an error;
-- a file that exists but will not load is reported rather than
-- silently replaced by the defaults
local function load_config()
  local path = "lua/conf/update.conf"
  local cfg, source = {}, "built-in defaults"
  if fs.exists(path) then
    local ok, result = pcall(dofile, path)
    if not ok then
      return nil, "Cannot load /" .. path .. ": " .. tostring(result)
    end
    if type(result) ~= "table" then
      return nil, "/" .. path .. " must return a table"
    end
    cfg, source = result, "/" .. path
  end
  for k, v in pairs(DEFAULT_CONFIG) do
    if cfg[k] == nil then cfg[k] = v end
  end
  return cfg, source
end

local function memory_is_short()
  -- the second pass frees what the first finalized
  collectgarbage()
  collectgarbage()
  if gzip and gzip.blockSize then return sys.freeMemory() < SPARE_TOTAL end
  local ok, block = pcall(string.rep, "\0", SPARE_BLOCK)
  block = nil
  collectgarbage()
  return not ok
end

local VERSION_FILE = "lua/version.txt"

local function read_version()
  if not fs.exists(VERSION_FILE) then return nil end
  local f = fs.open(VERSION_FILE, "r")
  if not f then return nil end
  local v = f:read(64)
  f:close()
  if v then v = v:match("^%s*(.-)%s*$") end
  return v
end

local function write_version(ver)
  local f = fs.open(VERSION_FILE, "w")
  if not f then return false end
  f:write(ver .. "\n")
  f:flush()
  f:close()
  return true
end

-- the API URL of the latest published release; the newest tag is not
-- asked for, as its release may still be a draft with no files to download
local function latest_release_url(cfg)
  local prefix = ""
  if cfg.platform == "forgejo" or cfg.platform == "gitea" then
    prefix = "/api/v1"
  end
  return cfg.host .. prefix .. "/repos/"
    .. cfg.owner .. "/" .. cfg.repo .. "/releases/latest"
end

-- build download URL for a release asset
local function asset_url(cfg, tag, filename)
  return cfg.download_base .. "/" .. tag .. "/" .. filename
end

-- determine uf2 directory based on board name
local function uf2_dir()
  local board = sys.board or ""
  -- pico2, pico2_w, and pimoroni boards are RP2350-based
  if board:match("pico2") or board:match("rp2350")
    or board:match("pimoroni") then
    return "pico2-apps"
  end
  return "pico1-apps"
end

-- build.sh names firmware by these short names, not the SDK board names
local BOARD_NAMES = {
  pico = "pico",
  pico2 = "pico2",
  pico2_w = "pico2w",
  pimoroni_pico_plus2_w_rp2350 = "pim2w",
}

local function asset_name(pattern, tag)
  local board = sys.board or "unknown"
  board = BOARD_NAMES[board] or board
  return (pattern:gsub("{board}", board):gsub("{tag}", tag))
end

-- true if release a is newer than b; a version without an X.Y.Z
-- number, which is what an archive built from an untagged commit
-- carries, counts as older than any release
local function version_newer(a, b)
  if not a or not b then return a ~= nil end
  local a1, a2, a3 = a:match("^v?(%d+)%.(%d+)%.(%d+)")
  local b1, b2, b3 = b:match("^v?(%d+)%.(%d+)%.(%d+)")
  if not a1 then return a > b end
  if not b1 then return true end
  a1, a2, a3 = tonumber(a1), tonumber(a2), tonumber(a3)
  b1, b2, b3 = tonumber(b1), tonumber(b2), tonumber(b3)
  if a1 ~= b1 then return a1 > b1 end
  if a2 ~= b2 then return a2 > b2 end
  return a3 > b3
end

-- nil when the running firmware's version has no X.Y.Z number: that
-- is someone's own build, which no release can be said to replace
local function firmware_behind(latest)
  local v = sys.version
  if not v or not v:match("^v?%d+%.%d+%.%d+") then return nil end
  return version_newer(latest, v)
end

local function write_install_steps(fw_name, fw_dir)
  term.write("To install firmware:\n")
  term.write("  Back up A: first. This is a raw UF2.\n")
  term.write("  1. Restart holding " .. c.yellow
    .. "F1" .. c.white .. " to open UF2 Loader.\n")
  term.write("  2. Select " .. c.cyan .. fw_name
    .. c.white .. " from /" .. fw_dir .. "/\n")
end

-- ensure a directory exists, creating parents as needed
local function ensure_dir(path)
  if path == "" then return true end
  if fs.exists(path) then return true end
  -- try to create parent first
  local parent = path:match("^(.+)/[^/]+$")
  if parent then ensure_dir(parent) end
  fs.makeDir(path)
  return fs.exists(path)
end

-- stream-download a file, return bytes written or nil + error
local function download_file(url, dest_path, sh)
  -- a request that raises, as one out of memory does, is a failed
  -- download like any other and must still free the module
  local ok, resp = pcall(function()
    local http = require("http")
    collectgarbage("collect")
    return http.get(url, { output_file = dest_path })
  end)

  -- free http module
  package.loaded["http"] = nil
  collectgarbage("collect")

  if not ok then
    return nil, tostring(resp)
  end
  if not resp then
    return nil, "No response from server"
  end
  if resp.status ~= 200 then
    -- clean up partial download
    if fs.exists(dest_path) then fs.delete(dest_path) end
    return nil, "HTTP " .. tostring(resp.status)
  end

  local bytes = resp.streamed_bytes or (resp.body and #resp.body) or 0
  -- if response was buffered (small file), write it out
  if resp.body and not resp.streamed then
    local f = fs.open(dest_path, "w")
    if not f then return nil, "Cannot write " .. dest_path end
    f:write(resp.body)
    f:flush()
    f:close()
  end

  return bytes
end

-- fetch the tag of the latest published release from the forge
local function fetch_latest_tag(cfg, sh)
  local http = require("http")
  collectgarbage("collect")

  local url = latest_release_url(cfg)
  term.write(c.cyan .. "Checking " .. c.white .. url .. "\n")

  local resp = http.get(url)

  -- free modules
  package.loaded["http"] = nil
  collectgarbage("collect")

  if not resp then
    return nil, "No response from server"
  end
  if resp.status == 404 then
    return nil, "No published release"
  end
  if resp.status ~= 200 then
    return nil, "HTTP " .. tostring(resp.status)
  end

  -- the answer describes every file of the release and runs to 10 KB and
  -- more, so the one field wanted is picked out without decoding the rest
  local tag = resp.body and resp.body:match('"tag_name"%s*:%s*"([^"]+)"')
  resp = nil
  collectgarbage("collect")

  if not tag then
    return nil, "Could not find the release's tag in the response"
  end

  return tag
end

------------------------------------------------------------
-- BACKUP
------------------------------------------------------------
local function create_backup(current_version, sh)
  local backup_dir = "lua/var/backup"
  ensure_dir(backup_dir)

  local ver_str = current_version or "unknown"
  ver_str = ver_str:gsub("[^%w%.%-]", "_")
  local archive = backup_dir .. "/backup-" .. ver_str .. ".tar"

  term.write("Backing up to /" .. archive .. "...\n")

  -- collect files/dirs to back up
  local sources = {}
  -- what an update can replace, and the settings; not /lua/var, which holds the backups themselves
  local to_backup = {
    "main.lua", "lua/main.lua", "lua/shell.lua", VERSION_FILE,
    "lua/commands", "lua/apps", "lua/modules", "lua/fonts",
    "lua/examples", "lua/docs", "lua/conf",
  }
  for _, name in ipairs(to_backup) do
    if fs.exists(name) then
      table.insert(sources, name)
    end
  end

  if #sources == 0 then
    sh:warn("Nothing to back up")
    return true
  end

  -- drive the tar command through the shell
  local tar_args = {"c", "/" .. archive}
  for _, s in ipairs(sources) do
    table.insert(tar_args, "/" .. s)
  end
  if sh:execute("tar", tar_args) then
    sh:success("Backup created: /" .. archive)
    return true
  end
  -- what a failed tar leaves behind would pass for a backup
  if fs.exists(archive) then fs.delete(archive) end
  return false, "archive not written"
end

------------------------------------------------------------
-- EXTRACT UPDATE (tar.gz with auto-overwrite)
------------------------------------------------------------
local function extract_update(archive_path, dest, sh)
  -- use tar extract via shell command
  -- the tar extract prompts for overwrites, so we use
  -- a simple approach: extract to a temp dir first isn't
  -- practical on limited storage. Instead, invoke tar x
  -- and the user can answer "All" to overwrite.
  term.write("Extracting update...\n")
  term.write(c.yellow .. "Tip: " .. c.white
    .. "type 'a' at the overwrite prompt to accept all\n\n")
  local tar_args = {"x", archive_path}
  if dest and dest ~= "" then
    table.insert(tar_args, dest)
  end
  return sh:execute("tar", tar_args)
end

------------------------------------------------------------
-- MAIN UPDATE LOGIC
------------------------------------------------------------
local function do_update(args, sh)
  -- check wifi
  if not wifi.isConnected() then
    return sh:error("Wi-Fi not connected. Connect with: wifi on")
  end

  local cfg, source = load_config()
  if not cfg then return sh:error(source) end

  -- read current version
  local current = read_version()
  local current_display = current or "(none)"
  term.write(c.cyan .. "Current version: " .. c.white
    .. current_display .. "\n")
  term.write(c.cyan .. "       Firmware: " .. c.white
    .. (sys.version or "unknown") .. "\n")

  -- fetch latest tag
  local latest, err = fetch_latest_tag(cfg, sh)
  if not latest then
    return sh:error("Failed to check for updates: " .. (err or "unknown"))
  end

  term.write(c.cyan .. " Latest version: " .. c.white
    .. latest .. "\n\n")

  -- the card and the firmware are compared separately, so that a
  -- firmware left behind by an earlier update is offered again
  local sd_behind = not current or version_newer(latest, current)
  local fw_behind = sys.board and firmware_behind(latest)
  if not sd_behind and not fw_behind then
    sh:success("Already up to date!")
    return
  end

  local sd_name = asset_name(cfg.sd_asset, latest)
  local sd_url = asset_url(cfg, latest, sd_name)
  local fw_name = asset_name(cfg.uf2_asset, latest)
  local fw_url = asset_url(cfg, latest, fw_name)
  local fw_dir = uf2_dir()
  local fw_dest = fw_dir .. "/" .. fw_name
  -- a firmware of unknown version is offered alongside the card's files
  local fw_offered = sys.board and fw_behind ~= false
  -- sys.version only changes once the loader has installed the file
  local fw_waiting = fw_offered and fs.exists(fw_dest)

  if sd_behind then
    term.write(c.green .. "Update available!" .. c.white .. "\n\n")
    term.write("Available:\n")
    term.write("  1. SD card files (" .. sd_name .. ")\n")
    if fw_offered then
      term.write("  2. Firmware for " .. sys.board
        .. " (" .. fw_name .. ")\n")
    elseif sys.board then
      term.write("Firmware is up to date.\n")
    end
  else
    term.write("SD card files are up to date.\n")
    term.write(c.green .. "Firmware update available!" .. c.white .. "\n")
    term.write("  " .. fw_name .. "\n")
  end
  term.write("\n")

  if fw_waiting then
    term.write("The firmware is already in /" .. fw_dir .. "/\n")
    term.write("but has not been installed.\n")
    write_install_steps(fw_name, fw_dir)
    term.write("\n")
  end

  -- check-only mode
  if args[1] == "check" then
    if sd_behind then
      term.write("Run 'update' to install.\n")
    elseif not fw_waiting then
      term.write("Run 'update' to download it.\n")
    end
    return
  end

  -- ask what to update
  local do_sd = false
  local do_fw = false
  local ans

  if sd_behind then
    ans = term.read("Update SD card files? [Y/n]: ")
    ans = ans and ans:lower() or "y"
    if ans == "" or ans == "y" then do_sd = true end
  end

  if fw_offered then
    if fw_waiting then
      -- the file is on the card already, so fetching it once more is not the default
      ans = term.read("Download firmware again? [y/N]: ")
      ans = ans and ans:lower() or "n"
      if ans == "y" then do_fw = true end
    else
      ans = term.read("Download firmware update? [Y/n]: ")
      ans = ans and ans:lower() or "y"
      if ans == "" or ans == "y" then do_fw = true end
    end
  end

  if not do_sd and not do_fw then
    term.write("Nothing to do.\n")
    return
  end

  -- only the card's files are at risk, so a firmware download alone
  -- needs neither the memory check nor a backup
  if do_sd then
    -- a session short of memory can fail partway, when the card already
    -- holds some of the new files
    if memory_is_short() then
      term.write("\n")
      sh:warn("memory is low or fragmented.")
      term.write("The update may fail; rebooting first is safer.\n")
      ans = term.read("Continue anyway? [y/N]: ")
      ans = ans and ans:lower() or "n"
      if ans ~= "y" then
        term.write("Cancelled.\n")
        return
      end
    end

    term.write("\n")
    local ok, backup_err = create_backup(current, sh)
    if not ok then
      sh:warn("Backup failed: " .. (backup_err or "unknown"))
      ans = term.read("Continue without backup? [y/N]: ")
      ans = ans and ans:lower() or "n"
      if ans ~= "y" then
        term.write("Cancelled.\n")
        return
      end
    end
  end
  term.write("\n")

  -- download and install SD files
  if do_sd then
    local tmp_archive = "lua/var/tmp_update.tar.gz"  -- fs path (no leading /)
    ensure_dir("lua/var")
    term.write("Downloading " .. sd_name .. "...\n")

    local bytes, dl_err = download_file(sd_url, tmp_archive, sh)
    if not bytes then
      -- clean up
      if fs.exists(tmp_archive) then fs.delete(tmp_archive) end
      return sh:error("Download failed: " .. (dl_err or "unknown"))
    end
    sh:success("Downloaded " .. sh:format_size(bytes))
    term.write("\n")

    -- extract to root of SD card
    -- pass absolute paths so tar resolves them correctly
    local extracted = extract_update("/" .. tmp_archive, "/", sh)

    -- clean up temp file
    if fs.exists(tmp_archive) then fs.delete(tmp_archive) end
    term.write("\n")

    if not extracted then
      sh:error("SD card files were not fully updated.")
      term.write("The card may hold a mix of old and new files.\n")
      term.write("Reboot, then run " .. c.cyan .. "update" .. c.white
        .. " again.\n")
      return false
    end
    write_version(latest)
  end

  -- download firmware
  local fw_saved = false
  if do_fw then
    ensure_dir(fw_dir)
    term.write("Downloading " .. fw_name .. "...\n")

    local bytes, dl_err = download_file(fw_url, fw_dest, sh)
    if not bytes then
      if fs.exists(fw_dest) then fs.delete(fw_dest) end
      sh:error("Firmware download failed: " .. (dl_err or "unknown"))
    else
      fw_saved = true
      sh:success("Firmware saved to /" .. fw_dest
        .. " (" .. sh:format_size(bytes) .. ")")
    end
    term.write("\n")
  end

  -- summary
  local complete = fw_saved or not do_fw
  if complete then
    term.write(c.green .. "Update complete!" .. c.white .. "\n")
  else
    term.write(c.yellow .. "Update incomplete: no firmware was downloaded."
      .. c.white .. "\n")
    term.write("Run " .. c.cyan .. "update" .. c.white
      .. " again to retry it.\n")
  end
  if do_sd then
    term.write("SD files updated to " .. latest .. "\n")
    term.write("Run " .. c.cyan .. "reload" .. c.white
      .. " to reload shell commands.\n")
  end
  if fw_saved then
    term.write("\n")
    write_install_steps(fw_name, fw_dir)
  end
  return complete
end

------------------------------------------------------------
-- SHOW CONFIG
------------------------------------------------------------
local function show_config(sh)
  local cfg, source = load_config()
  if not cfg then return sh:error(source) end
  term.write(c.green .. "Update config" .. c.white .. " from " .. source .. ":\n")
  term.write("  Platform: " .. cfg.platform .. "\n")
  term.write("      Host: " .. cfg.host .. "\n")
  term.write("     Owner: " .. cfg.owner .. "\n")
  term.write("      Repo: " .. cfg.repo .. "\n")
  term.write("  Download: " .. cfg.download_base .. "\n")
  term.write("  SD asset: " .. cfg.sd_asset .. "\n")
  term.write(" UF2 asset: " .. cfg.uf2_asset .. "\n")
  if source == "built-in defaults" then
    term.write("\nCreate /lua/conf/update.conf to override any of these;\n"
      .. "see /lua/apps/update/update.conf.example.\n")
  end
end

------------------------------------------------------------
-- COMMAND ENTRY POINT
------------------------------------------------------------
return {
  name = "update",
  category = "core",
  help = c.cyan .. "update" .. c.yellow .. " [check|config]"
    .. c.white .. " - check for and install updates",
  run = function(args, sh)
    if args[1] == "config" then
      return show_config(sh)
    end
    return do_update(args, sh)
  end,
}
