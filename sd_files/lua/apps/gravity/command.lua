return {
  name = "gravity",
  category = "demos",
  desc = "bodies in orbit under gravity",
  run = function(args, sh)
    dofile("/lua/apps/gravity/main.lua")
  end,
}
