// Plain text in flash, rendered a row at a time. This must also work in
// Kilo with little heap left, and with no card or internal volume.
typedef enum { PROMPT, FILES, EDITOR, LANGUAGE, DRAWING, POWER, TOPICS } HelpTopic;

#ifdef PC_RUBY
#define LANGUAGE_NAME "Ruby"
#define SAMPLE "A:/demo.rb"
#else
#define LANGUAGE_NAME "Lua"
#define SAMPLE "A:/demo.lua"
#endif

static const char *const prompt_lines[] = {
    "#Prompt",
    " F1    Help at any time       fkeys",
    " On an empty line",
    " F2    File Manager           fm",
    "3F3    Read the last file",
    " F4    Edit the last file or start a new one",
    "5F5    Run the saved script",
    " Grey keys are unavailable.",
    "",
    "#Last file",
    "@",
    "",
    " bootloader   Open the OS menu on SD",
    "",
    "#Try it",
    " Press Esc, then type at the prompt",
#ifdef PC_RUBY
    ">6 * 7",
    " Press Enter. You should see => 42.",
    " puts prints the answer and returns nil.",
    " Type edit to start a new program.",
    " In the editor, type puts 6 * 7",
#else
    ">print(6 * 7)",
    " Press Enter. You should see 42.",
    " Type edit() to start a new program.",
    " In the editor, type print(6 * 7)",
#endif
    " Press F5 to run. Press a key to return.",
    " Press F2 to save. Try " SAMPLE,
    "",
    "#Editing the command line",
    " Up / Down      Earlier / later command",
    " Left / Right   Move the cursor",
    " Home / End     Start / end of line",
    " Ctrl+C         Clear the input",
    " Ctrl+L         Clear the screen",
    " Brk            Interrupt a running program",
    NULL
};

static const char *const files_lines[] = {
    "#File Manager",
    " A             Internal drive of this OS",
    " B             SD card",
    " V             Switch drive in the active pane",
    " Tab           Change pane, even in narrow view",
    " Left / Right  Select the left / right pane",
    " Up / Down     Move selection",
    " PgUp / PgDn   Move one page",
    " Home / End    First / last",
    " Enter         Open folder or edit script",
    " Backspace     Parent folder",
    " Space         More of a long name",
    "",
    "#Work on the selected file",
    " F1  H  ?      Help",
    " F2  Y         Copy to the other pane",
    " F3  L         Read a file (Esc to return)",
    " F4  E         Edit a script or text file",
    " F5            Run the saved script",
    " N             Create and edit a file",
    " R   F6        Rename file",
    " K   F7        Make folder",
    " Del           Delete file or empty folder",
    " Y / N         Confirm / cancel",
    " Esc           Dismiss, cancel or exit FM",
    "",
    "#Copy to SD",
    " Choose a folder on B: in the right pane.",
    " Select a file on A: in the left pane.",
    " Press F2. Only Y can replace an existing file.",
    NULL
};

static const char *const editor_lines[] = {
    "#Editor",
    " F1      Help",
    " F2      Save the current file",
    " Ctrl+S  Save as a new file",
    " F3      Find. Arrows step through matches.",
    "         Enter accepts. Esc goes back.",
    " F4      Start a selection. Move with arrows.",
    " F5      Run the text, including unsaved edits",
    " Brk     Interrupt the running program",
    " Esc     Cancel the current action or quit",
    "",
    "#Edit",
    " Ctrl+C  Copy selection",
    " Ctrl+X  Cut selection",
    " Ctrl+V  Paste",
    " Ctrl+L  Toggle line numbers",
    " Home    Start of line",
    " End     End of line",
    "",
    "#Save",
    " Internal    " SAMPLE,
#ifdef PC_RUBY
    " SD card     B:/demo.rb or demo.rb",
#else
    " SD card     B:/demo.lua or demo.lua",
#endif
    " Ctrl+S keeps the original. Pick a free name.",
    " After saving, F2 updates the new file.",
    " If the file changed elsewhere, use a new name.",
    "",
    "#Leave with unsaved edits",
    " Press Esc, then choose F2 to save and quit,",
    " Esc to keep editing or X to discard the edits.",
    " Waiting keeps your edits.",
    NULL
};

static const char *const language_lines[] = {
#ifdef PC_RUBY
    "#Ruby   Try this in the editor",
    ">def square(n)",
    ">  n * n",
    ">end",
    ">1.upto(5) do |i|",
    ">  puts square(i)",
    ">end",
    " Press F5 to see 1, 4, 9, 16 and 25.",
    "",
    "#Arrays start at 0",
    ">names = [\"Ana\", \"Lee\"]",
    ">puts names[0]",
    ">names.each { |name| puts name }",
    "",
    "#Decisions",
    ">x = 12",
    ">if x > 10",
    ">  puts \"big\"",
    ">else",
    ">  puts \"small\"",
    ">end",
    "",
    "#Open or run a file at the prompt",
    ">edit \"A:/demo.rb\"",
    ">run \"A:/demo.rb\"",
#else
    "#Lua   Try this in the editor",
    ">local function square(n)",
    ">  return n * n",
    ">end",
    ">for i = 1, 5 do",
    ">  print(square(i))",
    ">end",
    " Press F5 to see 1, 4, 9, 16 and 25.",
    "",
    "#Lists start at 1",
    ">local names = {\"Ana\", \"Lee\"}",
    ">print(names[1])",
    ">for _, name in ipairs(names) do",
    ">  print(name)",
    ">end",
    "",
    "#Decisions",
    ">local x = 12",
    ">if x > 10 then",
    ">  print(\"big\")",
    ">else",
    ">  print(\"small\")",
    ">end",
    "",
    "#Open or run a file at the prompt",
    ">edit(\"A:/demo.lua\")",
    ">dofile(\"A:/demo.lua\")",
#endif
    NULL
};

static const char *const drawing_lines[] = {
    "#Pixels   0,0 is the top left",
    " Enter this example in the editor. Press F5.",
#ifdef PC_RUBY
    ">Draw.clear",
    ">Draw.circle(160,160,50,Colors::CYAN)",
    ">s = Draw.new_sprites(16,16)",
    ">16.times do |i|",
    ">  s.set_pixel(i,i,Colors::YELLOW)",
    ">end",
    ">s.blit(152,152)",
    ">s.close",
#else
    ">draw.clear()",
    ">draw.circle(160,160,50,colors.cyan)",
    ">local s <close> = draw.newSprites(16,16)",
    ">for i = 0, 15 do",
    ">  s:setPixel(i,i,colors.yellow)",
    ">end",
    ">s:blit(152,152)",
#endif
    " Look for a yellow line inside a cyan circle.",
    "",
    "#Game controls",
    " Poll once per frame. Hold Right to count.",
    " Release it to see the count. Esc stops.",
#ifdef PC_RUBY
    ">x = 0",
    ">loop do",
    ">  btn_update",
    ">  break if btnd(Keys::ESC)",
    ">  x += 1 if btnh(Keys::RIGHT)",
    ">  puts x if btnu(Keys::RIGHT)",
    ">  sleep 0.02",
    ">end",
#else
    ">local x = 0",
    ">while true do",
    ">  btn_update()",
    ">  if btnd(keys.esc) then break end",
    ">  if btnh(keys.right) then x = x + 1 end",
    ">  if btnu(keys.right) then print(x) end",
    ">  local t = os.clock()",
    ">  repeat until os.clock() - t >= 0.02",
    ">end",
#endif
    "",
    " btnd   New press",
    " btnh   Held down",
    " btnu   Released",
    NULL
};

static const char *const power_lines[] = {
    "#Standby",
    " Tap ON/OFF to sleep. Tap again to resume.",
    " Memory, variables and the editor stay live.",
    " Type standby at the local prompt to sleep.",
    " Set a 60 second idle delay (0 disables it)",
#ifdef PC_RUBY
    ">Sys.auto_standby(60)",
#else
    ">sys.autoStandby(60)",
#endif
    "",
    "#Turn off",
    " Save with F2 in the editor. Hold ON/OFF",
    " to turn off. Release at Powering off...",
    " The next boot starts a fresh session.",
    "",
    "#Draft recovery",
    " With A: available the editor keeps a draft",
    " after a short pause, before F5 and on sleep.",
    " BIOS RD4 also requests a save before power-off.",
    " A draft reopens at your cursor on restart.",
    " It does not replace the original file.",
    " F2 saves the recovered text.",
    "",
    "#If shutdown cannot save",
    " Esc returns to work. Use F2 in the editor.",
    " Ctrl+S saves to a different file.",
    " To turn off and lose edits, pause and tap X.",
    "",
    "#Switch OS",
    " Type bootloader at the local prompt.",
    " From a program, use",
#ifdef PC_RUBY
    ">Sys.bootloader",
#else
    ">sys.bootloader()",
#endif
    " Keep the SD card in. The Pico restarts.",
    " Drafts on A: survive. Variables are lost.",
    " A menu or save error keeps you here.",
    " You can also hold F1 while turning on.",
    " The menu copies all of A: to the SD card,",
    " including saved drafts and preferences.",
    " B: files stay on the card. Use it to return.",
    "",
    "#Lights",
    " Alt+, dims the screen. Alt+. brightens it.",
    " A: remembers the last visible brightness.",
    " Alt+Space changes the keyboard light.",
    " It starts off after a restart.",
    NULL
};

static const struct {
    const char *name;
    const char *const *lines;
} topics[TOPICS] = {
    {"Prompt", prompt_lines}, {"Files", files_lines}, {"Editor", editor_lines},
    {LANGUAGE_NAME, language_lines}, {"Draw", drawing_lines}, {"Power", power_lines}
};

static void help_header(int width, int height, int topic) {
    // All tabs on the usual 53- and 40-column displays.
    int n = 0;
    for (int i = 0; i < TOPICS; i++) n += strlen(topics[i].name) + 1;
    if (width >= n) {
        int col = 0;
        for (int i = 0; i < TOPICS; i++) {
            int w = strlen(topics[i].name);
            field(col, 0, w, i == topic ? CYAN SELECT : CYAN, topics[i].name);
            col += w + 1;
        }
    } else {
        field(0, 0, width, CYAN SELECT, topics[topic].name);
        char pos[] = {'1'+topic, '/', '0'+TOPICS, 0};
        field(width-3, 0, 3, CYAN SELECT, pos);
    }
    const char *nav = width >= 44 ? "Left/Right Topic   Up/Down Scroll   Esc Back" :
                      width >= 30 ? "< > Topic   Up/Dn Scroll   Esc" :
                      width >= 20 ? "< > Topic   Esc Back" : "< >  Esc";
    field(0, height-1, width, SELECT, nav);
}

// Count and wrap lines without allocating a text buffer for the whole page.
// Leading marker characters belong to static text only. Never parse names.
static int help_page(int width, int height, int topic, int skip, unsigned disabled) {
    const char *const *lines = topics[topic].lines;
    int pos = 0;
    int room = height - 3;
    int wrap = width - 1;
    if (wrap > 53) wrap = 53;
    while (*lines) {
        const char *text = *lines++;
        char marker = *text;
        if (marker) text++;
        if (marker == '@') text = *recent ? recent : "(none)";
        const char *style = marker == '#' ? GOLD : marker == '>' ? "\033[92m" :
            (marker == '3' || marker == '5') && (disabled & (1u << (marker-'0'))) ?
            "\033[90m" : "";
        do {
            int len = strlen(text);
            if (len > wrap) {
                len = wrap;
                if (marker != '>' && marker != '@') {
                    while (len > 0 && text[len] != ' ') --len;
                    if (!len) len = wrap;
                }
            }
            if (pos >= skip && pos < skip + room) {
                char row[54];
                memcpy(row, text, len);
                row[len] = 0;
                field(0, 2 + pos - skip, wrap, style, row);
            }
            pos++;
            text += len;
            if (marker != '>' && marker != '@') while (*text == ' ') ++text;
        } while (*text);
    }
    return pos;
}

static void show_help(int topic, unsigned disabled) {
    int width = term_get_width(), height = term_get_height();
    if (width < 12 || height < 5) return;
    int skip = 0;
    for (;;) {
        term_clear();
        help_header(width, height, topic);
        int room = height - 3;
        int count = help_page(width, height, topic, skip, disabled);
        if (skip) field(width-1, 2, 1, GOLD, "^");
        if (skip + room < count) field(width-1, height-2, 1, GOLD, "v");
        int key = keyboard_getchar();
        if (key == KEY_ESC) break;
        if (key == KEY_LEFT || key == KEY_RIGHT) {
            topic = (topic + TOPICS + (key == KEY_LEFT ? -1 : 1)) % TOPICS;
            skip = 0;
            continue;
        }
        if (key == KEY_HOME) skip = 0;
        else if (key == KEY_END) skip = count;
        else if (key == KEY_UP) skip--;
        else if (key == KEY_DOWN) skip++;
        else if (key == KEY_PAGEUP) skip -= room;
        else if (key == KEY_PAGEDOWN) skip += room;
        if (skip > count-room) skip = count-room;
        if (skip < 0) skip = 0;
    }
    term_clear();
}

void fm_editor_help(void) {
    unsigned disabled = 0;
    const char *ext = strrchr(recent, '.');
    if (!*recent || card_changed()) disabled = PROMPT_LIST | PROMPT_RUN;
#ifdef PC_RUBY
    else if (!ext || (strcasecmp(ext, ".rb") && strcasecmp(ext, ".rbw"))) disabled = PROMPT_RUN;
#else
    else if (!ext || strcasecmp(ext, ".lua")) disabled = PROMPT_RUN;
#endif
    show_help(EDITOR, disabled);
}

void fm_line_help(unsigned disabled) {
    show_help(PROMPT, disabled);
}
