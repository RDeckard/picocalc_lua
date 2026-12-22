-- From the prompt return the path to the host before Kilo starts. The shell
-- calls dofile without arguments and opens Kilo here as before.
local previous = ...
local embedded = previous ~= nil
previous = previous or ""
local dir = previous:match("^(.*/)") or "/"
local width, height = term.getSize()
local rows = math.max(1, height - 2)

while true do
  local entries = fs.list(dir)
  table.sort(entries, function(a, b)
    if a.isDir ~= b.isDir then return a.isDir end
    return a.name:upper() < b.name:upper()
  end)
  if dir ~= "/" then table.insert(entries, 1, {name="..", isDir=true}) end
  local pos = 1
  for i, v in ipairs(entries) do
    if dir .. v.name == previous then pos = i end
  end
  term.clear()
  while true do
    local top = math.max(1, pos - rows + 1)
    term.setCursorPos(1, 1)
    for i = top, math.min(top + rows - 1, #entries) do
      local v = entries[i]
      local color = v.isDir and 93 or v.name:lower():match("%.lua$") and 96 or 97
      local mark = i == pos and "\27[7m" or ""
      term.write("\27[" .. color .. "m" .. mark .. v.name:sub(1, width - 1) .. "\27[m\27[K\n")
    end
    term.setCursorPos(1, height - 1)
    term.write("\27[93m" .. dir:sub(1, width - 1) .. "\27[m\27[K")
    local _, _, key = keys.wait(true, true)
    if key == keys.esc then
      term.clear()
      return
    elseif #entries > 0 then
      if key == keys.up or key == keys.down then
        pos = (pos - 1 + (key == keys.up and -1 or 1)) % #entries + 1
      elseif key == keys.enter then
        local v = entries[pos]
        if v.name == ".." then
          previous = dir:sub(1, -2)
          dir = previous:match("^(.*/)")
          break
        elseif v.isDir then
          dir = dir .. v.name .. "/"
          previous = ""
          break
        elseif v.name:lower():match("%.lua$") then
          previous = dir .. v.name
          if embedded then return previous end
          edit(previous)
          break
        end
      end
    end
  end
end
