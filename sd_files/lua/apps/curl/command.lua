return {
  name = "curl",
  category = "net",
  usage = "[options] <url>",
  desc = "make an HTTP request; -h lists the options",
  needs = {"wifi"},
  run = function(args, sh)
    require("curl.curl")(table.unpack(args))
  end,
}
