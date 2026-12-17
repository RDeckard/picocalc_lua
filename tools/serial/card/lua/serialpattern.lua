-- test only: text placed by row and column, which tools/serial/check.sh compares with what the
-- serial console shows; it expects the 53 by 40 screen of the default font
term.clear()
for y = 1, 40 do
  term.setCursorPos(1, y)
  term.write(string.format("row %02d", y))
end
term.setCursorPos(20, 5)   term.write("five")
term.setCursorPos(48, 40)  term.write("corner")
term.setCursorPos(1, 7)    term.clearLine()
term.setCursorPos(4, 9)    term.write("\27[K")
term.setCursorPos(1, 12)   term.write("row 12")
term.setCursorPos(1, 20)   term.write(string.rep("w", 60))
term.setCursorPos(30, 30)  term.write("\27[93myellow\27[97m \27[44mon blue\27[40m")
term.setCursorPos(1, 40)   term.write("\n\n")
term.setCursorPos(1, 1)    term.write("TOP")
keys.wait(true, true)
