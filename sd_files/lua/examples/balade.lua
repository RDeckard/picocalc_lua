-- Move with the arrows, including diagonals. Press Esc to quit.
local x, y = 152, 152
local tile <close> = draw.newSprites(16, 16)
for i = 0, 15 do
  tile:setPixel(i, i, colors.cyan)
  tile:setPixel(15 - i, i, colors.yellow)
end
draw.clear()
tile:blit(x, y)

while true do
  local start = os.clock()
  btn_update()
  if btnd(keys.esc) then break end

  -- Include a tap that started and ended between two updates.
  local dx, dy = 0, 0
  if btnh(keys.left)  or btnd(keys.left)  then dx = dx - 4 end
  if btnh(keys.right) or btnd(keys.right) then dx = dx + 4 end
  if btnh(keys.up)    or btnd(keys.up)    then dy = dy - 4 end
  if btnh(keys.down)  or btnd(keys.down)  then dy = dy + 4 end

  if dx ~= 0 or dy ~= 0 then
    draw.rectFill(x, y, 16, 16, 0)
    x, y = (x + dx) % 308, (y + dy) % 308
    tile:blit(x, y)
  end
  repeat
    local now = os.clock()
  until now < start or now - start >= 0.02
end
print("Fin")
