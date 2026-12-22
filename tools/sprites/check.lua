-- Run on a writable test card. Never overwrite an existing file.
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
