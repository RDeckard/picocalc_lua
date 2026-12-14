return {
  name = "asteroids",
  category = "games",
  usage = "[tune]",
  desc = "shoot the rocks, or tune its sounds",
  args = "string?",
  run = function(args, sh)
    if args[1] == "tune" then
      dofile("/lua/apps/asteroids/tune.lua")
    elseif args[1] then
      return sh:error("Unknown option: " .. args[1])
    else
      dofile("/lua/apps/asteroids/main.lua")
    end
  end,
}
