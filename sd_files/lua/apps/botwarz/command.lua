return {
  name = "botwarz",
  category = "games",
  desc = "robots programmed in Lua fight in an arena",
  run = function(args, sh)
    dofile("/lua/apps/botwarz/main.lua")
  end,
}
