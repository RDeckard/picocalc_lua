-- Run on a writable test card. Reserve a new path before testing save.
local path = "/testsheet.tmp"
fs.open(path, "wx"):close()
local sheet <close> = draw.newSprites(3, 2, 4, 0xabcd)
local pixels = ""
for i = 0, 23 do
    local color = 0x8010 + i * 71
    sheet:setPixel(i % 3, i // 3 % 2, color, i // 6)
    pixels = pixels .. string.pack("<I2", color)
end
sheet:save(path)
local copy <close> = draw.loadSprites(path)
local w, h, count = copy:getSize()
assert(w == 3 and h == 2 and count == 4 and copy:getMask() == 0xabcd)
for i = 0, 23 do
    assert(copy:getPixel(i % 3, i // 3 % 2, i // 6) == 0x8010 + i * 71)
end
local bytes = string.pack("<I2I2BI2", 3, 2, 4, 0xabcd) .. pixels
local f = fs.open(path, "r")
assert(f:readAll() == bytes)
f:close()
for _, size in ipairs({0, 1, 2, 3, 4, 5, 6, 7, #bytes - 1}) do
    f = fs.open(path, "w")
    assert(f:write(bytes:sub(1, size)) == size)
    f:close()
    assert(not pcall(draw.loadSprites, path))
end
fs.delete(path)
print("SPR OK")
