return {
  name = "browser",
  category = "util",
  desc = "browse the card's files",
  run = function(args, sh)
    dofile("/lua/apps/browser/main.lua")
  end,
}
