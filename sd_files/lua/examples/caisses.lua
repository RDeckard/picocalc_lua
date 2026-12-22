-- Caisses. Push every crate onto a marked spot on the quay.
local folder = fs.exists("/lua/quai.bmp") and "/lua/" or "/lua/examples/"
local tiles <close> = draw.loadBMPSprites(folder .. "quai.bmp", 24, 24)
local width = 12
local maps = {}
do
    local file <close> = assert(fs.open(folder .. "quais.txt", "r"))
    local cells = file:readAll():gsub("%s", "")
    for offset = 1, #cells, 120 do
        maps[#maps + 1] = cells:sub(offset, offset + 119)
    end
end
local arrows = {{keys.left, -1}, {keys.right, 1}, {keys.up, -width}, {keys.down, width}}
local level, map, player, moves, crates, history, arrow, delay

local function cell(i)
    return map:sub(i, i)
end

local function won()
    for i in pairs(crates) do
        if cell(i) ~= "." then return false end
    end
    return true
end

local function open(i)
    return i > 0 and i <= #map and cell(i) ~= "#" and cell(i) ~= "~"
end

local function tile(i)
    if cell(i) == "~" then return 0 end
    if cell(i) == "#" then return 2 end
    local goal = cell(i) == "."
    if crates[i] then return goal and 5 or 4 end
    return goal and 3 or 1
end

local function paint(i)
    local x, y = 16 + (i - 1) % width * 24, 40 + (i - 1) // width * 24
    tiles:blit(x, y, tile(i))
    if i == player then tiles:blit(x, y, 6) end
end

local function status()
    local label = "CAISSES    Dock %d/%d    Moves %d    "
    draw.text(16, 16, label:format(level, #maps, moves), 0x7f5c, 0)
    local text = won() and "Clear!  ENTER next    Z undo             " or
                           "Arrows move   Z undo   R reset   ESC quit"
    draw.text(16, 295, text, 0xff27, 0)
end

local function start(n)
    level, arrow = n, nil
    map = maps[level]
    player = map:find("@", 1, true)
    moves, crates, history = 0, {}, {}
    for i = 1, #map do
        if cell(i) == "$" then crates[i] = true end
        paint(i)
    end
    status()
end

local function move(step)
    local from, to = player, player + step
    if not open(to) then return end
    local beyond
    if crates[to] then
        beyond = to + step
        if not open(beyond) or crates[beyond] then return end
        crates[to], crates[beyond] = nil, true
        paint(beyond)
    end
    if #history == 32 then table.remove(history, 1) end
    history[#history + 1] = {from, beyond}
    player, moves = to, moves + 1
    paint(from)
    paint(to)
    status()
end

local function undo()
    if #history == 0 then return end
    local last = table.remove(history)
    local to, beyond = player, last[2]
    player, moves = last[1], moves - 1
    if beyond then
        crates[to], crates[beyond] = true, nil
        paint(beyond)
    end
    paint(to)
    paint(player)
    status()
end

local function direction()
    for _, pair in ipairs(arrows) do
        local key = pair[1]
        if btnd(key) or (btnh(key) and not btnu(key)) then
            if key ~= arrow or btnd(key) then delay = 0 end
            arrow = key
            delay = delay - 1
            if delay > 0 then return end
            delay = btnd(key) and 11 or 6
            return pair[2]
        end
    end
end

draw.clear()
start(1)
while true do
    local tick = os.clock()
    btn_update()
    if btnd(keys.esc) then break end
    if btnd("r") then
        start(level)
    elseif btnd("z") then
        undo()
    elseif won() then
        if btnd(keys.enter) then start(level % #maps + 1) end
    else
        local step = direction()
        if step then move(step) end
    end
    repeat
        local now = os.clock()
    until now < tick or now - tick >= 0.02
end
term.clear()
