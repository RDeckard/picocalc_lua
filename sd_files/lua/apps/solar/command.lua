return {
  name = "solar",
  category = "util",
  desc = "where the sun, moon and planets are in the sky",
  run = function(args, sh)
    dofile("/lua/apps/solar/main.lua")
  end,
}
