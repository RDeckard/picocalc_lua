-- What the shell holds while it waits at its prompt, run from the shell in picocalc-sim by
-- tools/firmware/measure.sh. Written to /fwprompt.txt.

collectgarbage()
collectgarbage()
local out = fs.open("/fwprompt.txt", "w")
local total, free = sys.totalMemory(), sys.freeMemory()
out:write(string.format("%s  heap %d  free %d  used %d  lua count %.0f  C stack least free %d of %d\n",
  _VERSION, total, free, total - free, collectgarbage("count") * 1024, sys.stackFree()))

local modules = {}
for name in pairs(package.loaded) do modules[#modules + 1] = name end
table.sort(modules)
out:write("loaded: " .. table.concat(modules, " ") .. "\n")

local commands, text = 0, 0
for _, def in pairs(shell and shell.commands or {}) do
  commands = commands + 1
  for _, v in pairs(def) do
    if type(v) == "string" then text = text + #v end
  end
end
out:write(string.format("shell.commands: %d entries holding %d bytes of text\n", commands, text))
out:close()
print("fwprompt done")
