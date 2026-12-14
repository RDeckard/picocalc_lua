-- Debug information is a fifth to a quarter of a loaded program, so large ones are loaded without it;
-- set the global KEEP_DEBUG_INFO to get line numbers in their errors back.
local M = {}

function M.load(path)
  local chunk = assert(loadfile(path))
  if not KEEP_DEBUG_INFO then
    local code = string.dump(chunk, true)
    chunk = nil
    collectgarbage()
    chunk = assert(load(code, "=" .. path, "b"))
  end
  return chunk
end

function M.require(name)
  local mod = package.loaded[name]
  if mod == nil then
    mod = M.load(assert(package.searchpath(name, package.path)))()
    if mod == nil then mod = true end
    -- kept where require keeps its own, so that neither loads what the other has
    package.loaded[name] = mod
    collectgarbage()
  end
  return mod
end

return M
