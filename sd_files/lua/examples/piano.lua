-- Based on the PicoCalc Lua piano by maple "mavica" syrup (BSD-3-Clause).
-- Four independent voices. The notes spread outwards from the middle.
local keyboard = "23456789wertyuiosdfghjklxcvbnm,."
local scale = "56473829tyrueiwoghfjdkslbnvmc,x."
local names = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"}
local tones = {"pluck", "sine", "triangle", "string", "violin", "voice",
               "square", "pulse", "thin", "warp", "noise"}
local octave, tone, instrument = 3, 1
local voices, ages, nextVoice = {}, {}, 0

local function note(key)
    return octave * 12 + scale:find(key, 1, true) - 1
end

local function paint(key, active)
    local i = keyboard:find(key, 1, true) - 1
    local x, y = 9 + i % 8 * 38, 57 + i // 8 * 53
    local n = note(key)
    local name = names[n % 12 + 1]
    local bg, fg = 0xef7f, 0x1106
    if #name == 2 then bg, fg = 0x220b, 0xef7f end
    if active then bg, fg = 0x5ef7, 0x1106 end
    draw.rectFill(x, y, 35, 48, bg)
    draw.rectFill(x, y + 44, 35, 4, 0x4aef)
    draw.text(x + 14, y + 9, key:upper(), fg, bg)
    draw.text(x + 8, y + 27, name .. (n // 12), fg, bg)
end

local function tune()
    sound.stopAll()
    voices = {}
    instrument = sound.instrument(sound.presets[tones[tone]])
    instrument.volume, instrument.sustain = 0.24, 0.5
    draw.text(12, 32, "Octave " .. octave .. "   " .. tones[tone] .. "          ", 0xfda7)
    for i = 1, #keyboard do paint(keyboard:sub(i, i)) end
end

local function release(ch)
    sound.stop(ch)
    paint(voices[ch], false)
    voices[ch] = nil
end

local function play(key)
    local ch = nextVoice
    for i = 0, 3 do
        if not voices[i] then ch = i; break end
    end
    if voices[ch] then release(ch) end
    nextVoice = (ch + 1) % 4
    voices[ch], ages[ch] = key, 0
    sound.play(ch, note(key), instrument)
    paint(key, true)
end

draw.clear()
draw.text(12, 12, "PIANO  /  KALIMBA", 0x5ef7)
draw.text(12, 282, "/ \\  OCTAVE     [ ]  TONE      ESC  EXIT")
tune()
while true do
    local start = os.clock()
    btn_update()
    if btnd(keys.esc) then break end
    local oldOctave, oldTone = octave, tone
    if btnd("/") and octave > 0 then octave = octave - 1 end
    if btnd("\\") and octave < 6 then octave = octave + 1 end
    if btnd("[") then tone = (tone - 2) % #tones + 1 end
    if btnd("]") then tone = tone % #tones + 1 end
    if oldOctave ~= octave or oldTone ~= tone then tune() end
    for ch = 0, 3 do
        local key = voices[ch]
        if key then
            ages[ch] = ages[ch] + 1
            if btnd(key) or (ages[ch] >= 3 and (btnu(key) or not btnh(key))) then
                release(ch)
            end
        end
    end
    for i = 1, #keyboard do
        local key = keyboard:sub(i, i)
        if btnd(key) then play(key) end
    end
    repeat
        local now = os.clock()
    until now < start or now - start >= 0.01
end
sound.stopAll()
term.clear()
