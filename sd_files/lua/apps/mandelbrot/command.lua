return {
  name = "mandelbrot",
  category = "demos",
  desc = "explore the Mandelbrot set",
  run = function(args, sh)
    dofile("/lua/apps/mandelbrot/main.lua")
  end,
}
