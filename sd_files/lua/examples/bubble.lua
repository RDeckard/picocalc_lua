-- Bubble Universe, inspired by https://forum.clockworkpi.com/t/bubble-universe/19907
local sine = {}
for i = 1, 628 do sine[i] = math.sin(i / 100) end

local function sin(angle)
    return sine[math.floor(angle * 100) % #sine + 1]
end

local x, y, phase = 0, 0, 6
local radius, speed, paused = 70, 2, false

local function frame()
    draw.clear()
    for i = 0, 19 do
        local angle = math.pi * i / 10
        local red = 63 + i * 192 // 20
        for j = 0, 59 do
            local a, b = i + y, angle + x
            local u = sin(a) + sin(b)
            y = sin(math.pi / 2 - a) + sin(math.pi / 2 - b)
            x = u + phase
            local color = colors.fromRGB(red, 63 + j * 192 // 60, 168)
            draw.point(math.floor(160 + u * radius), math.floor(160 + y * radius), color)
        end
    end
    draw.text(6, 5, "BUBBLE   speed " .. speed .. "   radius " .. radius, 0x9efe)
    draw.text(6, 307, "L/R speed  U/D size  SPACE pause  ESC quit", 0x9efe)
    draw.blitBuffer()
end

if not (draw.enableBuffer(2) or draw.enableBuffer(1)) then
    error("No screen buffer available")
end
while true do
    btn_update()
    if btnd(keys.esc) then break end
    if btnd(" ") then paused = not paused end
    if paused then
        local start = os.clock()
        repeat
            local now = os.clock()
        until now < start or now - start >= 0.02
    else
        if btnd(keys.up) and radius < 78 then radius = radius + 4 end
        if btnd(keys.down) and radius > 22 then radius = radius - 4 end
        if btnd(keys.right) and speed < 8 then speed = speed + 1 end
        if btnd(keys.left) and speed > -8 then speed = speed - 1 end
        frame()
        phase = phase + speed * 0.01
    end
end
draw.enableBuffer(0)
term.clear()
