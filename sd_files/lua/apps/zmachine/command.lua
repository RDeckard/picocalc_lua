-- Z-machine commands: play interactive fiction (.z1 to .z8 story files) and describe a story file

-- the story file as typed, or with one of the story extensions added
local function find_story(fs_path)
    if fs.exists(fs_path) then return fs_path end
    for _, ext in ipairs({".z3", ".z4", ".z5", ".z8", ".z1", ".z2", ".z6", ".z7"}) do
        if fs.exists(fs_path .. ext) then return fs_path .. ext end
    end
end

return {
    {
        name = "zplay",
        category = "games",
        aliases = {"zork", "zmachine"},
        usage = "<story_file>",
        desc = "run z-machine for <story_file>",
        long = "Supported formats: .z1 through .z8\nExample: zplay zork1.z3",
        args = "path",

        run = function(args, sh)
            local fs_path = find_story(args.v[1])
            if not fs_path then
                return sh:error("File not found: " .. args[1])
            end

            if not fs_path:match("%.z(%d)$") then
                return sh:error("Not a Z-machine file (expected .z1 through .z8): " .. args[1])
            end

            local zmachine = require("zmachine.init")
            local info, err = zmachine.info(fs_path)

            if not info then
                return sh:error("Cannot read story file: " .. (err or "unknown error"))
            end

            print(string.format("Story: Release %d / Serial %s", info.release, info.serial))
            print(string.format("Z-machine version %d, %d KB story file", info.version, math.floor(info.story_size / 1024)))
            print("")

            local ok, run_err = zmachine.run(fs_path)

            if not ok then
                return sh:error("Game error: " .. (run_err or "unknown"))
            end

            print("\nGame ended.")
        end
    },
    {
        name = "zinfo",
        category = "games",
        usage = "<story_file>",
        desc = "show info for z-story_file",
        args = "path",

        run = function(args, sh)
            local fs_path = find_story(args.v[1])
            if not fs_path then
                return sh:error("File not found: " .. args[1])
            end

            local zmachine = require("zmachine.init")
            local info, err = zmachine.info(fs_path)

            if not info then
                return sh:error("Cannot read story: " .. (err or "unknown"))
            end

            print("Z-Machine Story File Information")
            print("=================================")
            print(string.format("File:          %s", fs_path))
            print(string.format("Version:       Z%d", info.version))
            print(string.format("Release:       %d", info.release))
            print(string.format("Serial:        %s", info.serial))
            print(string.format("Story size:    %d bytes (%.1f KB)", info.story_size, info.story_size / 1024))
            print(string.format("Dynamic mem:   %d bytes (%.1f KB)", info.dynamic_size, info.dynamic_size / 1024))
            print("")
            print("Memory Layout:")
            print(string.format("  Static base: 0x%04X", info.static_base))
            print(string.format("  High memory: 0x%04X", info.himem))
            print(string.format("  Initial PC:  0x%04X", info.initial_pc))
            print(string.format("  Dictionary:  0x%04X", info.dictionary))
            print(string.format("  Objects:     0x%04X", info.object_table))
            print(string.format("  Globals:     0x%04X", info.globals))

            if info.version <= 3 then
                print("")
                print("This is a classic V3 game (Zork-era).")
                print("Supports: Status line, basic I/O, save/restore")
            elseif info.version <= 5 then
                print("")
                print("This is an enhanced V" .. info.version .. " game.")
                print("Supports: Split windows, undo, timed input")
            end
        end
    },
}
