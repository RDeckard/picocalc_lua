return {
  name = "boxworld",
  category = "games",
  desc = "push every box onto a mark",
  run = function(args, sh)
    dofile("/lua/apps/boxworld/main.lua")
  end,
}
