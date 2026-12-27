-- Run with writable A: and a test SD card. Never overwrite an existing file.
local name = "/testbmp.tmp"
local function check(bytes, width, height, expect)
    local f = assert(fs.open(name, "wx"))
    assert(f:write(bytes) == #bytes)
    f:close()
    local ok, sheet = pcall(draw.loadBMPSprites, name, width, height)
    fs.delete(name)
    if expect then
        assert(ok, sheet)
        local loaded <close> = sheet
        expect(loaded)
    else
        assert(not ok)
    end
end

local function bmp(w, h, depth, pixels, masks)
    local extra = masks or ""
    local offset = 54 + #extra
    return "BM" .. string.pack("<I4I4I4I4i4i4I2I2I4I4", offset + #pixels, 0,
        offset, 40 + #extra, w, h, 1, depth, masks and 3 or 0, #pixels)
        .. string.rep("\0", 16) .. extra .. pixels
end

-- Two rows of three pixels, including 3 padding bytes at the end of each row.
local r, g, b = "\0\0\255", "\0\255\0", "\255\0\0"
local rgb = bmp(3, 2, 24, b .. r .. g .. "pad" .. g .. b .. r .. "pad")
check(rgb, 1, 1, function(s)
    local w, h, count = s:getSize()
    assert(w == 1 and h == 1 and count == 6)
    assert(s:getPixel(0, 0, 0) == 0x07e0 and s:getPixel(0, 0, 3) == 0x001f)
    assert(s:getPixel(0, 0, 2) == 0xf800)
end)
local masks = string.pack("<I4I4I4I4", 0xff0000, 0xff00, 0xff, 0xff000000)
local pixels = r .. "\0" .. b .. "\255"
local function pair(s)
    assert(s:getPixel(0, 0) == 0xf800 and s:getPixel(1, 0) == 0x001f)
end
check(bmp(2, 1, 32, pixels, masks), 2, 1, pair)
check(bmp(2, 1, 32, pixels), 2, 1, pair)
check(rgb:sub(1, 20), 1, 1)
check(rgb:sub(1, -2), 1, 1)
check(rgb, 2, 1)
check(bmp(2, 1, 32, pixels, string.rep("\0", 16)), 2, 1)
print("BMP OK")

-- Reserve each path exclusively before testing save, which replaces its target.
for _, drive in ipairs({"A:", "B:"}) do
    local path = drive .. "/testsheet.tmp"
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
    print(drive .. " sprites OK")
end
