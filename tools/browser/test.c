// Exercise the browser on the real LittleFS and FatFs volumes in memory.
#include <assert.h>
#include <stdbool.h>
#include "internal.h"
#include "volume.h"
bool session_available(void) { return internal_ready(); }
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "browser.h"
#include "drivers/ui.h"
#include "drivers/fs.h"
#include "drivers/keyboard.h"
#include "drivers/term.h"
#include "diskio.h"

bool term_help_active, term_ui_active;
static bool english = true;
bool session_help_english(void) { return english; }
bool session_set_help_english(bool value) { english = value; return true; }
static FATFS fs;
WORD fs_mount_id(void) { return fs.id; }
static bool fail_write;
static unsigned char disk[8192][512];
char *fs_error_strings[20] = {[FR_DISK_ERR] = "I/O error", [FR_NO_PATH] = "No path"};
static bool removed;
DSTATUS disk_initialize(BYTE drive) { return removed ? STA_NOINIT : drive; }
DSTATUS disk_status(BYTE drive) { return removed ? STA_NOINIT : drive; }
// Only fail rollback steps. The reads, writes and all other renames
// still use the real volume dispatch and filesystems.
static bool fail_cleanup, fail_rollback;
FRESULT __real_pc_unlink(const char *path);
FRESULT __wrap_pc_unlink(const char *path) {
    if (fail_cleanup && strstr(path, ".BAK")) return FR_DISK_ERR;
    return __real_pc_unlink(path);
}
FRESULT __real_pc_rename(const char *from, const char *to);
FRESULT __wrap_pc_rename(const char *from, const char *to) {
    if (fail_rollback && (strstr(from, ".TMP") || strstr(from, ".BAK"))) return FR_DISK_ERR;
    return __real_pc_rename(from, to);
}
static unsigned disabled;
static bool (*card_changed)(void);
void term_prompt_keys(unsigned mask, bool (*changed)(void)) {
    disabled = mask;
    card_changed = changed;
}
DRESULT disk_ioctl(BYTE drive, BYTE cmd, void *data) {
    (void)data;
    assert(!drive && cmd == CTRL_SYNC);
    return RES_OK;
}
DRESULT disk_read(BYTE drive, BYTE *dst, LBA_t sector, UINT n) {
    assert(!drive && sector + n <= 8192);
    memcpy(dst, disk[sector], n * 512);
    return RES_OK;
}
DRESULT disk_write(BYTE drive, const BYTE *src, LBA_t sector, UINT n) {
    assert(!drive && sector + n <= 8192);
    if (fail_write && sector >= 102) {
        fail_write = false;
        return RES_ERROR;
    }
    memcpy(disk[sector], src, n * 512);
    return RES_OK;
}

static void format(void) {
    memset(disk, 0, sizeof disk);
    memcpy(disk[0], "\xeb\x3c\x90" "MSDOS5.0", 11);
    // 512 bytes per cluster, one reserved sector, two FATs, 512 root entries.
    memcpy(disk[0] + 11, "\0\2\1\1\0\2\0\2\0\x20\xf8\x20\0", 13);
    memcpy(disk[0] + 54, "FAT16   ", 8);
    memcpy(disk[0] + 510, "\x55\xaa", 2);
    memcpy(disk[1], "\xf8\xff\xff\xff", 4);
    memcpy(disk[33], disk[1], 4);
    assert(f_mount(&fs, "", 1) == FR_OK);
}

static unsigned char data[1500];
static void create(const char *path, UINT size) {
    FIL f;
    UINT written;
    assert(f_open(&f, path, FA_WRITE | FA_CREATE_NEW) == FR_OK);
    assert(f_write(&f, data, size, &written) == FR_OK && written == size);
    assert(f_close(&f) == FR_OK);
}
static void check_file(const char *path) {
    unsigned char buf[sizeof data + 1];
    FIL f;
    UINT got;
    assert(f_open(&f, path, FA_READ) == FR_OK);
    assert(f_read(&f, buf, sizeof buf, &got) == FR_OK && got == sizeof data);
    assert(!memcmp(buf, data, got));
    assert(f_close(&f) == FR_OK);
}

static int x, y, width = 53, height = 40;
static bool holding_y;
static uint32_t clock_now;
static keyboard_callback_t wait_hook;
uint32_t standby_ms(void) { return clock_now; }
void keyboard_set_wait_hook(keyboard_callback_t fn) {
    assert(!fn || !wait_hook);
    wait_hook = fn;
}

static unsigned flushes;
static char screen[40][54];
static bool grey[40];
int term_get_width(void) { return width; }
int term_get_height(void) { return height; }
void term_clear(void) {
    for (int i = 0; i < height; ++i) {
        memset(screen[i], ' ', width);
        screen[i][width] = 0;
        grey[i] = false;
    }
}
void term_set_pos(int col, int row) { x = col; y = row; }
void stdio_picocalc_out_chars(const char *s, int n) {
    if (n == 5 && !memcmp(s, "\033[90m", 5)) grey[y] = true;
    if (!n || *s == 27) return;
    assert(y >= 0 && y < height && x >= 0 && x + n <= width);
    memcpy(screen[y] + x, s, n);
    x += n;
}

typedef struct { int key; const char *before; } Step;
static const Step *next;
void keyboard_flush(void) { ++flushes; }
unsigned char keyboard_getstate(unsigned char code) { return code == 'y' && holding_y; }
input_event_t keyboard_wait_ex(bool nomod, bool pressed) {
    assert(nomod && next->key);
    // Negative pseudo-keys advance an idle interval or change the SD
    // without injecting a physical keypress.
    while (next->key <= -1000) {
        int command = next++->key;
        if (command <= -3000) {
            unsigned mask = -3000 - command;
            assert(grey[6] == !!(mask & PROMPT_LIST));
            assert(grey[8] == !!(mask & PROMPT_RUN));
        } else if (command == -2000) removed = true;
        else if (command == -2001) removed = false;
        else {
            assert(wait_hook);
            clock_now += -1000 - command;
            wait_hook();
        }
    }
    assert(next->key);

    if (!pressed) assert(flushes);
    if (screen[0][0] == 'L' && width == 53) {
        assert(screen[0][26] == '|' && screen[0][27] == 'R');
        assert(strstr(screen[height - 2], "F1 Help F2 Copy F3 List F4 Edit F5 Run"));
        if (!pressed)
            assert(strstr(screen[height - 1], "Y Yes   N No   Esc Cancel"));
        else
            assert(strstr(screen[height - 1], "R Rename  K Mkdir  Del Delete"));
    }
    if (next->before) {
        const char *want = next->before;
        int row = height - 3;
        if (*want == '@') {
            row = atoi(want + 1);
            want = strchr(want, ' ') + 1;
        }
        if (!strstr(screen[row], want)) {
            fprintf(stderr, "Expected '%s' in row %d, got '%s'\n", want, row, screen[row]);
            assert(0);
        }
    }
    int key = next++->key;
    if (key == -'y') {
        holding_y = false;
        return (input_event_t){KEY_STATE_RELEASED, 0, 'y'};
    }
    return (input_event_t){KEY_STATE_PRESSED, 0, key};
}

static const char *expected;
static bool script(const char *name) {
    const char *ext = strrchr(name, '.');
    return ext && !strcasecmp(ext, ".run");
}
static const char *edit(const char *path) {
    assert(expected && !strcmp(path, expected));
    expected = NULL;
    return NULL;
}
static void run(const char *path) {
    assert(expected && *expected == '!' && !strcmp(path, expected + 1));
    expected = NULL;
}
static void play(const Step *steps, const char *file) {
    next = steps;
    expected = file;
    sd_browser(script, edit, run);
    assert(!expected && !next->key && !wait_hook);
}
#define START(file, ...) play((Step[]){__VA_ARGS__, {0, NULL}}, file)
// Existing same-card tests deliberately select B: in both panes.
#define PLAY(file, ...) START(file, TYPE('b'), __VA_ARGS__)
#define WAIT(ms) {-(1000 + (ms)), NULL}
#define GREY(mask) {-(3000 + (mask)), NULL}
#define REMOVE {-2000, NULL}
#define INSERT {-2001, NULL}
#define KEY(k) {KEY_##k, NULL}
#define TYPE(k) {k, NULL}

#ifdef PC_RUBY
#define LANG "Ruby"
#define INPUT_LINE "@13 name = gets"
#else
#define LANG "Lua"
#define INPUT_LINE "@12 local name = term.read"
#endif

int main(void) {
    for (size_t i = 0; i < sizeof data; ++i) data[i] = i % 251;
    format();
    // Boot with no internal drive. No implicit B: destination in the left pane.
    START(NULL, {KEY_LEFT, "@0 L A:/"}, {KEY_ESC, "@1 A: unavailable"});
    assert(internal_begin());
    PLAY(NULL, KEY(UP), KEY(TAB), KEY(F2), {KEY_ESC, "Select a file"}, KEY(ESC));
    assert(f_mkdir("out") == FR_OK);
    assert(f_mkdir("src") == FR_OK);
    create("src/demo.run", sizeof data);
    create("src/other.txt", 0);
    create("out/keep.txt", 0);
    // Prepare independent selections and open the file in the right pane.
    PLAY("/src/demo.run", KEY(ENTER), KEY(DOWN), KEY(TAB), KEY(DOWN), KEY(ENTER), KEY(DOWN),
         {KEY_F4, "demo.run"}, {KEY_LEFT, "demo.run"}, {KEY_RIGHT, "keep.txt"},
         {KEY_F2, "demo.run"}, {KEY_F2, "Copied"}, {KEY_ESC, "Overwrite /out/demo.run? [Y/N]"}, {KEY_ESC, "Copy cancelled"});
    check_file("src/demo.run");
    check_file("out/demo.run");

    create("out/OTHER.TXT", sizeof data);
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(ENTER), KEY(END),
         {KEY_F2, "other.txt"}, {'n', "Overwrite /out/OTHER.TXT? [Y/N]"}, {KEY_ESC, "Copy cancelled"});
    check_file("out/OTHER.TXT");

    width = 32;
    PLAY("/out/demo.run", KEY(ENTER), KEY(DOWN), KEY(ENTER), {KEY_TAB, "demo.run"},
         KEY(ENTER), KEY(LEFT), KEY(F2), {KEY_BACKSPACE, "Same folder"}, {KEY_ESC, "out"});
    width = 53;
    PLAY(NULL, KEY(ENTER), KEY(DOWN), KEY(F6), TYPE('/'), TYPE('x'), KEY(ENTER),
         {KEY_F6, "Invalid name"}, TYPE('x'), KEY(ESC), {KEY_F6, "Cancelled"},
         TYPE('a'), TYPE('b'), KEY(BACKSPACE), KEY(ENTER), {KEY_ESC, "Renamed"}, KEY(ESC));
    check_file("out/a");
    assert(f_stat("out/demo.run", NULL) == FR_NO_FILE);
    PLAY(NULL, KEY(F7), TYPE('.'), TYPE('.'), KEY(ENTER), {KEY_F7, "Invalid name"},
         TYPE('a'), KEY(ENTER), {KEY_TAB, "Folder created"}, KEY(HOME), {KEY_ESC, "a"});
    assert(f_stat("a", NULL) == FR_OK);

    format();
    for (int i = 0; i < 270; ++i) {
        char file[22];
        snprintf(file, sizeof file, "f%03d.txt", i);
        create(file, 0);
    }
    PLAY("/f128.txt", KEY(END), {KEY_DOWN, "f269.txt"}, {KEY_UP, "f000.txt"},
         {KEY_HOME, "f269.txt"}, KEY(PAGEDOWN), KEY(PAGEDOWN), KEY(PAGEDOWN),
         KEY(PAGEDOWN), {KEY_PAGEUP, "f144.txt"}, KEY(END), KEY(PAGEUP), KEY(PAGEUP),
         KEY(PAGEUP), KEY(PAGEUP),
         KEY(DOWN), KEY(DOWN), KEY(DOWN), {KEY_F4, "f128.txt"}, {KEY_UP, "f128.txt"},
         {KEY_ESC, "f127.txt"});

    format();
    char long_name[256];
    memset(long_name, 'a', 251);
    strcpy(long_name + 251, ".txt");
    create(long_name, 0);
    PLAY(NULL, KEY(SPACE), KEY(SPACE), KEY(SPACE), KEY(SPACE), {KEY_F4, ".txt"}, {KEY_ESC, "Path too long"}, KEY(ESC));

    // Help and the read-only viewer must leave the cursor in place.
    format();
    unsigned char saved[sizeof data];
    memcpy(saved, data, sizeof data);
    memset(data, 'a', sizeof data);
    memcpy(data, "first\r\nsecond\033[2J\n", 18);
    create("demo.run", sizeof data);
    create("read.txt", 0);
    height = 25;
    PLAY("!/demo.run", KEY(F1), {KEY_RIGHT, "@2 File Manager"}, {KEY_LEFT, "@2 " LANG},
         {KEY_ESC, "@2 File Manager"}, KEY(F3),
         {' ', "@1 first"}, {KEY_ESC, "@1 aaaaa"}, {KEY_F5, "demo.run"}, {KEY_SPACE, "@24 Press any key to return to FM"}, {KEY_ESC, "demo.run"});
    PLAY(NULL, KEY(END), KEY(F5), {'l', "Select a script"}, {KEY_ESC, "@1 (empty file)"},
         {'?', "read.txt"}, {KEY_ESC, "@2 File Manager"}, {KEY_ESC, "read.txt"});
    PLAY("/demo.run", TYPE('E'), KEY(ESC));
    check_file("demo.run");
    width = 32;
    height = 12;
    PLAY(NULL, TYPE('h'), {KEY_DOWN, "@11 < > Topic"}, {KEY_ESC, "@0 Files"},
         KEY(F3), {KEY_ESC, "@2 second?[2J"}, {KEY_ESC, "demo.run"});
    width = 53;
    height = 40;
    memcpy(data, saved, sizeof data);

    // K, N, R and Del are direct keys. Refuse collisions, including FAT case
    // variants, and require a fresh confirmation for each deletion.
    format();
    create("a.txt", sizeof data);
    PLAY(NULL, TYPE('n'), TYPE('A'), TYPE('.'), TYPE('T'), TYPE('X'), TYPE('T'), KEY(ENTER),
         {'N', "Already exists - use F4 to edit"}, KEY(ESC), {KEY_ESC, "Cancelled"});
    check_file("a.txt");
    PLAY("/b.txt", TYPE('N'), TYPE('b'), TYPE('.'), TYPE('t'), TYPE('x'), TYPE('t'), KEY(ENTER),
         {'r', "b.txt"}, TYPE('a'), TYPE('.'), TYPE('t'), TYPE('x'), TYPE('t'), KEY(ENTER),
         {KEY_DELETE, "Already exists"}, {KEY_ESC, "Delete /b.txt? [Y/N]"},
         {KEY_DELETE, "Delete cancelled"}, {'n', "Delete /b.txt?"}, {KEY_ESC, "Delete cancelled"});
    assert(f_stat("b.txt", NULL) == FR_OK);
    PLAY(NULL, KEY(END), KEY(DELETE), KEY(DELETE), {'Y', "Delete /b.txt? [Y/N]"},
         {'K', "Deleted"}, TYPE('d'), KEY(ENTER), {KEY_ENTER, "Folder created"},
         {KEY_DELETE, ".."}, {KEY_TAB, "Select a file or empty folder"}, KEY(HOME),
         KEY(DELETE), {KEY_ESC, "Folder open in other pane"}, KEY(ESC));
    assert(f_stat("b.txt", NULL) == FR_NO_FILE && f_stat("d", NULL) == FR_OK);
    create("d/child", sizeof data);
    PLAY(NULL, KEY(F3), {KEY_DELETE, "Select a file to list"}, {'y', "Delete /d? [Y/N]"},
         {KEY_ESC, "Folder not empty"}, KEY(ESC));
    check_file("d/child");
    PLAY(NULL, KEY(ENTER), KEY(DOWN), KEY(DELETE), TYPE('y'), KEY(BACKSPACE), KEY(DELETE),
         {'Y', "Delete /d? [Y/N]"}, {KEY_ESC, "Deleted"}, KEY(ESC));
    assert(f_stat("d", NULL) == FR_NO_FILE);
    check_file("a.txt");

    // Refuse to overwrite with the held Y shortcut, keep unrelated backups
    // and preserve the original name if only the case differs.
    format();
    create("demo.run", sizeof data);
    assert(f_mkdir("out") == FR_OK);
    create("out/DEMO.RUN", 0);
    create("out/~FM00.TMP", sizeof data);
    create("out/~FM00.BAK", sizeof data);
    holding_y = true;
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), TYPE('y'), {'y', "Overwrite /out/DEMO.RUN?"},
         TYPE(-'y'), {'n', "[Y/N]"}, {KEY_ESC, "Copy cancelled"});
    FILINFO st;
    assert(f_stat("out/demo.run", &st) == FR_OK && st.fsize == 0);
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F2), {'Y', "Overwrite /out/DEMO.RUN?"},
         {KEY_ESC, "Copied"}, KEY(ESC));
    check_file("demo.run");
    check_file("out/demo.run");
    check_file("out/~FM00.BAK");
    check_file("out/~FM00.TMP");
    assert(f_stat("out/~FM01.TMP", NULL) == FR_NO_FILE);
    assert(f_stat("out/~FM01.BAK", NULL) == FR_NO_FILE);
    assert(f_stat("out/demo.run", &st) == FR_OK && !strcmp(st.fname, "DEMO.RUN"));
    // The programmatic copy API never replaces an existing file.
    char block[512];
    assert(!strcmp(fs_copy_file("demo.run", "out/demo.run", block, sizeof block), "Already exists"));

    // A replacement may fail while writing the temporary file.
    format();
    create("demo.run", sizeof data);
    assert(f_mkdir("out") == FR_OK);
    create("out/demo.run", 0);
    fail_write = true;
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F2), TYPE('y'), {KEY_ESC, "I/O error"}, KEY(ESC));
    assert(!fail_write);
    check_file("demo.run");
    assert(f_stat("out/demo.run", &st) == FR_OK && st.fsize == 0);
    assert(f_stat("out/~FM00.TMP", NULL) == FR_NO_FILE);

    // Fail on the second output sector. Clusters 2 to 4 hold demo.run, 5 holds out.
    format();
    create("demo.run", sizeof data);
    assert(f_mkdir("out") == FR_OK);
    fail_write = true;
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F2), {KEY_ESC, "I/O error"}, KEY(ESC));
    assert(!fail_write);
    check_file("demo.run");
    assert(f_stat("out/demo.run", NULL) == FR_NO_FILE);
    assert(f_mkdir("out/demo.run") == FR_OK);
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F2), {KEY_ESC, "Cannot overwrite a folder"}, KEY(ESC));
    check_file("demo.run");

    // Leave room for only the first of three clusters. The partial copy
    // must be removed, and the original must remain readable.
    format();
    create("demo.run", sizeof data);
    assert(f_mkdir("out") == FR_OK);
    FIL filler;
    DWORD clusters;
    FATFS *vol;
    assert(f_getfree("/", &clusters, &vol) == FR_OK);
    assert(f_open(&filler, "fill", FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_expand(&filler, (clusters - 1) * 512, 1) == FR_OK);
    assert(f_close(&filler) == FR_OK);
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F2), {KEY_ESC, "card is full"}, KEY(ESC));
    check_file("demo.run");
    assert(f_stat("out/demo.run", NULL) == FR_NO_FILE);
    create("out/demo.run", 0);
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F2), TYPE('y'), {KEY_ESC, "card is full"}, KEY(ESC));
    check_file("demo.run");
    assert(f_stat("out/demo.run", &st) == FR_OK && st.fsize == 0);
    assert(f_stat("out/~FM00.TMP", NULL) == FR_NO_FILE);
    // Prompt keys share FM's viewer and Kilo. The selected path is tied
    // to the current card and follows a rename, never a delete.
    format();
    create("demo.run", sizeof data);
    fm_remember(NULL);
    fm_prepare_prompt(script);
    assert(disabled == ((1u << 3) | (1u << 5)) && !card_changed);
    next = (Step[]){{0, NULL}};
    fm_prompt(3, script, edit, run);
    fm_prompt(5, script, edit, run);
    expected = "";
    fm_prompt(4, script, edit, run);
    assert(!expected);
    fm_remember("demo.run");
    fm_prepare_prompt(script);
    assert(!disabled && card_changed && !card_changed());
    next = (Step[]){{KEY_RIGHT, "@12 /demo.run"}, {KEY_RIGHT, "@2 " LANG},
                    {KEY_LEFT, "@2 Pixels"}, {KEY_LEFT, "@2 " LANG},
                    {KEY_ESC, "@2 Prompt"}, {0, NULL}};
    fm_prompt(1, script, edit, run);
    assert(!next->key);
    next = (Step[]){{KEY_RIGHT, "@0 R B:/"}, {KEY_ESC, "demo.run"}, {0, NULL}};
    fm_prompt(2, script, edit, run);
    assert(!next->key);
    next = (Step[]){{KEY_ESC, "@0 /demo.run"}, {0, NULL}};
    fm_prompt(3, script, edit, run);
    assert(!next->key);
    expected = "/demo.run";
    fm_prompt(4, script, edit, run);
    assert(!expected);
    expected = "!/demo.run";
    fm_prompt(5, script, edit, run);
    assert(!expected);
    PLAY(NULL, TYPE('r'), TYPE('x'), KEY(ENTER), {KEY_ESC, "Renamed"}, KEY(ESC));
    fm_prepare_prompt(script);
    assert(disabled == (1u << 5));
    fm_prompt(5, script, edit, run);
    next = (Step[]){{KEY_ESC, "@0 /x"}, {0, NULL}};
    fm_prompt(3, script, edit, run);
    assert(!next->key);
    expected = "/x";
    fm_prompt(4, script, edit, run);
    assert(!expected);
    PLAY(NULL, KEY(DELETE), TYPE('y'), {KEY_ESC, "Deleted"}, KEY(ESC));
    expected = "";
    fm_prompt(4, script, edit, run);
    assert(!expected);
    create("demo.run", sizeof data);
    fm_prepare_prompt(script);
    assert(disabled == ((1u << 3) | (1u << 5)));
    fm_remember("/demo.run");
    fm_prepare_prompt(script);
    assert(disabled == 0 && card_changed);
    removed = true;
    assert(card_changed());
    removed = false;
    fm_prepare_prompt(script);
    assert(disabled == ((1u << 3) | (1u << 5)) && !card_changed);

    // Replacing a card with one containing the same name must not re-enable it.
    fm_remember("/demo.run");
    format();
    create("demo.run", sizeof data);
    next = (Step[]){{0, NULL}};
    fm_prompt(5, script, edit, run);
    fm_prepare_prompt(script);
    assert(disabled == ((1u << 3) | (1u << 5)));
    fm_remember("/demo.run");
    fm_prepare_prompt(script);
    assert(!disabled);
    assert(f_unlink("demo.run") == FR_OK);
    fm_prompt(3, script, edit, run);
    fm_prompt(5, script, edit, run);
    fm_prepare_prompt(script);
    assert(disabled == ((1u << 3) | (1u << 5)));
    // A: is left, B: is right. An ordinary Esc dismisses a fresh notice.
    // Once the notice has expired the same Esc exits FM.
    format();
    create("A:/inside.run", sizeof data);
    START(NULL, {KEY_F2, "@0 L A:/"},
          WAIT(1499), {KEY_ESC, "Copied"}, {KEY_ESC, "inside.run"});
    check_file("inside.run");
    check_file("A:/inside.run");
    create("A:/second.run", sizeof data);
    clock_now = UINT32_MAX - 100;
    START(NULL, KEY(DOWN), {KEY_F2, "second.run"},
          WAIT(1500), {KEY_ESC, "second.run"});
    check_file("second.run");
    START(NULL, KEY(F2), TYPE('y'), {KEY_DOWN, "Copied"}, {KEY_ESC, "second.run"});
    START(NULL, KEY(TAB), KEY(DOWN), KEY(TAB), TYPE('b'), {KEY_TAB, "@0 L B:/"},
          {KEY_LEFT, "second.run"}, TYPE('V'), {KEY_TAB, "@0 L A:/"},
          {KEY_ESC, "second.run"});
    // An unavailable or removed card is never remapped to A:.
    removed = true;
    START(NULL, {KEY_F2, "@1 B: SD unavailable"}, {KEY_ESC, "B: SD unavailable"},
          {KEY_RIGHT, "inside.run"}, INSERT, TYPE('B'), {KEY_ESC, "inside.run"});
    START(NULL, REMOVE, KEY(F2), {KEY_ESC, "SD changed"}, {KEY_ESC, "@1 B: SD unavailable"});
    removed = false;
    START(NULL, KEY(F2), REMOVE, {'Y', "Overwrite"}, {KEY_ESC, "SD changed"}, KEY(ESC));
    removed = false;
    check_file("inside.run");
    START(NULL, KEY(RIGHT), KEY(DELETE), REMOVE, {'Y', "Delete"}, {KEY_ESC, "SD changed"}, KEY(ESC));
    removed = false;
    check_file("inside.run");
    // Narrow view shows one pane. Tab still selects the other destination.
    format();
    create("card.run", sizeof data);
    width = 32;
    height = 12;
    START(NULL, {KEY_TAB, "@0 L A:/"}, {KEY_F2, "@0 R B:/"},
          {KEY_TAB, "Copied"}, KEY(HOME), {KEY_ESC, "card.run"});
    check_file("A:/card.run");
    // A recovery hint is not timed. Enter cannot dismiss it.
    fail_cleanup = true;
    START(NULL, KEY(F2), TYPE('y'), {KEY_ENTER, "@0 Copied. Backup left in ~FM*.BAK"},
          {KEY_ESC, "@11 Esc Back"}, {KEY_ESC, "card.run"});
    fail_cleanup = false;
    check_file("~FM00.BAK");
    check_file("card.run");
    width = 12;
    height = 5;
    fail_rollback = true;
    START(NULL, KEY(F2), TYPE('y'), {KEY_ENTER, "@0 Copy failed."},
          {KEY_ESC, "@4 Esc Back"}, {KEY_ESC, "card.run"});
    fail_rollback = false;
    check_file("~FM01.BAK");
    check_file("~FM00.TMP");
    puts("PASS A:/B: copies, hot removal, idle notices, fresh confirmations and recovery messages");

    // One context tab plus three common tabs, even without a card.
    removed = true;
    fm_remember(NULL);
    width = 53;
    height = 40;
    next = (Step[]){{KEY_RIGHT, "@2 Editor"}, {KEY_UP, "@2 " LANG},
        {KEY_RIGHT, INPUT_LINE}, {KEY_RIGHT, "@2 Pixels"}, {KEY_RIGHT, "@2 Standby"},
        {KEY_ESC, "@2 Editor"}, {0, NULL}};
    fm_editor_help();
    assert(!next->key);
    next = (Step[]){GREY(PROMPT_LIST | PROMPT_RUN), {KEY_HOME, "@14 bootloader"},
        {KEY_ESC, "@12 (none)"}, {0, NULL}};
    fm_line_help(PROMPT_LIST | PROMPT_RUN);
    assert(!next->key);
    fm_remember("A:/card.run");
    next = (Step[]){GREY(PROMPT_RUN), {KEY_ESC, "@12 A:/card.run"}, {0, NULL}};
    fm_line_help(PROMPT_RUN);
    assert(!next->key);
    next = (Step[]){GREY(0), {KEY_ESC, "@6 F3"}, {0, NULL}};
    fm_line_help(0);
    assert(!next->key);
    width = 32;
    height = 12;
    next = (Step[]){{KEY_DOWN, "@0 Prompt"}, {KEY_UP, "@2 F1"}, {KEY_END, "@2 Prompt"},
        {KEY_HOME, "@2 ^"}, {KEY_PAGEDOWN, "@2 Prompt"}, {KEY_PAGEUP, "@2 Grey keys"},
        {KEY_LEFT, "@2 Prompt"}, {KEY_ESC, "@0 Power"}, {0, NULL}};
    fm_line_help(0);
    assert(!next->key);
    width = 12;
    height = 5;
    next = (Step[]){KEY(RIGHT), KEY(END), KEY(DOWN), KEY(LEFT), {KEY_ESC, "@2 Editor"}, {0, NULL}};
    fm_editor_help();
    assert(!next->key);
    puts("PASS F1: prompt, editor and FM context, 4 tabs, last file, grey keys, scroll and no SD");
    // Put the actual optional translation on the FAT card.
    removed = false;
    format();
    width = 53;
    height = 40;
    FILE *source = fopen("help/i18n.fr.txt", "rb");
    assert(source);
    FIL pack;
    const char *path = "B:/PicoLua/i18n.fr.txt";
    assert(f_mkdir("B:/PicoLua") == FR_OK);
    assert(f_open(&pack, path, FA_WRITE | FA_CREATE_NEW) == FR_OK);
    size_t n;
    UINT written;
    while ((n = fread(data, 1, sizeof data, source))) {
        assert(f_write(&pack, data, n, &written) == FR_OK && n == written);
    }
    assert(!ferror(source) && !fclose(source) && f_close(&pack) == FR_OK);
    fm_remember(NULL);
    next = (Step[]){GREY(PROMPT_LIST | PROMPT_RUN), {'L', "@0 L FR"},
        GREY(PROMPT_LIST | PROMPT_RUN), {KEY_DOWN, "@0 L EN"},
        {KEY_RIGHT, "@12 (aucun)"}, {KEY_RIGHT, "@11 Saisie au clavier"},
        {KEY_RIGHT, "@13 Touches de jeu"}, {'l', "@2 Veille"},
        {KEY_ESC, "@2 Standby"}, {0, NULL}};
    fm_line_help(PROMPT_LIST | PROMPT_RUN);
    assert(!next->key && english && !term_help_active);
    next = (Step[]){{'L', "@0 L FR"}, {KEY_ESC, "@4 Enregistrer le fichier"}, {0, NULL}};
    fm_editor_help();
    assert(!next->key && !english && !term_help_active);
    // Unlike the command labels, confirmations follow the F1 selection.
    assert(ui_available() && !strcmp(ui_text("Delete"), "Supprimer"));
    assert(!strcmp(ui_text("Y Yes  N No"), "Y Oui  N Non"));
    assert(!strcmp(ui_text("Y Yes   N No   Esc Cancel"), "Y Oui   N Non   Esc Annuler"));
    assert(!strcmp(ui_text("Powering off..."), "Extinction..."));
    assert(!strcmp(ui_text("Unlisted"), "Unlisted"));
    // A clipped first page cannot replace the built-in reference.
    assert(f_open(&pack, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
    assert(f_write(&pack, "PicoLua help 1 fr", 17, &written) == FR_OK && written == 17);
    assert(f_close(&pack) == FR_OK);
    next = (Step[]){{KEY_ESC, "@3 Help at any time"}, {0, NULL}};
    fm_line_help(0);
    assert(!next->key && !term_help_active);
    ui_load();
    assert(!ui_available() && !strcmp(ui_text("Delete"), "Delete"));
    puts("PASS SD help: FAT long name, context, fallback, examples, grey shortcuts and language choice");
    puts("PASS prompt keys: no file, script, text, deletion, removal and remount");
    puts("PASS FM: navigation, help, run, list, edit, mkdir, rename, delete, copy, recovery, full card");
}
