return {
  name = "piano",
  category = "demos",
  desc = "play notes on the keyboard",
  run = function(args, sh)
    dofile("/lua/apps/piano/main.lua")
  end,
}
