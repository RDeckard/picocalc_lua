return {
  name = "gopher",
  category = "net",
  desc = "gopher browser",
  needs = {"wifi"},
  run = function(args, sh)
    dofile("/lua/apps/gopher/main.lua")
  end,
}
