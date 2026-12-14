return {
  name = "tracker",
  category = "demos",
  desc = "four-channel music tracker",
  run = function(args, sh)
    dofile("/lua/apps/tracker/main.lua")
  end,
}
