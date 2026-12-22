// Exercise the actual browser and FatFs on a small in-memory FAT16 volume.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "browser.h"
#include "drivers/fs.h"
#include "drivers/keyboard.h"
#include "drivers/term.h"
#include "diskio.h"

static FATFS fs;
static bool fail_write;
static unsigned char disk[8192][512];
char *fs_error_strings[20] = {[FR_DISK_ERR] = "I/O error", [FR_NO_PATH] = "No path"};
DSTATUS disk_initialize(BYTE drive) { return drive; }
DSTATUS disk_status(BYTE drive) { return drive; }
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

static int x, y, width = 53;
static char screen[40][54];
int term_get_width(void) { return width; }
int term_get_height(void) { return 40; }
void term_clear(void) { memset(screen, 0, sizeof screen); }
void term_set_pos(int col, int row) { x = col; y = row; }
void stdio_picocalc_out_chars(const char *s, int n) {
    if (!n || *s == 27) return;
    assert(y >= 0 && y < 40 && x >= 0 && x + n <= width);
    memcpy(screen[y] + x, s, n);
    x += n;
}

typedef struct { int key; const char *before; } Step;
static const Step *next;
input_event_t keyboard_wait_ex(bool nomod, bool pressed) {
    assert(nomod && pressed && next->key);
    assert(width < 48 || (screen[0][0] == 'L' && screen[0][26] == '|' && screen[0][27] == 'R'));
    if (next->before && !strstr(screen[38], next->before)) {
        fprintf(stderr, "Expected '%s', got '%s'\n", next->before, screen[38]);
        assert(0);
    }
    return (input_event_t){KEY_STATE_PRESSED, 0, next++->key};
}

static const char *expected;
static bool script(const char *name) { return !strcasecmp(name, "demo.run"); }
static const char *edit(const char *path) {
    assert(expected && !strcmp(path, expected));
    expected = NULL;
    return NULL;
}
static void play(const Step *steps, const char *file) {
    next = steps;
    expected = file;
    sd_browser(script, edit);
    assert(!expected && !next->key);
}
#define PLAY(file, ...) play((Step[]){__VA_ARGS__, {0, NULL}}, file)
#define KEY(k) {KEY_##k, NULL}
#define TYPE(k) {k, NULL}

int main(void) {
    for (size_t i = 0; i < sizeof data; ++i) data[i] = i % 251;
    format();
    PLAY(NULL, KEY(UP), KEY(TAB), KEY(F5), {KEY_ESC, "Select a file"});
    assert(f_mkdir("out") == FR_OK);
    assert(f_mkdir("src") == FR_OK);
    create("src/demo.run", sizeof data);
    create("src/other.txt", 0);
    create("out/keep.txt", 0);
    // Prepare independent selections and open the file in the right pane.
    PLAY("/src/demo.run", KEY(ENTER), KEY(DOWN), KEY(TAB), KEY(DOWN), KEY(ENTER), KEY(DOWN),
         {KEY_F4, "demo.run"}, {KEY_LEFT, "demo.run"}, {KEY_RIGHT, "keep.txt"},
         {KEY_F5, "demo.run"}, {KEY_F5, "Copied"}, {KEY_ESC, "Already exists"});
    check_file("src/demo.run");
    check_file("out/demo.run");

    create("out/OTHER.TXT", sizeof data);
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(ENTER), KEY(END),
         {KEY_F5, "other.txt"}, {KEY_ESC, "Already exists"});
    check_file("out/OTHER.TXT");

    width = 32;
    PLAY("/out/demo.run", KEY(ENTER), KEY(DOWN), KEY(ENTER), {KEY_TAB, "demo.run"},
         KEY(ENTER), KEY(LEFT), KEY(F5), {KEY_BACKSPACE, "Same folder"}, {KEY_ESC, "out"});
    width = 53;
    PLAY(NULL, KEY(ENTER), KEY(DOWN), KEY(F6), TYPE('/'), TYPE('x'), KEY(ENTER),
         {KEY_F6, "Invalid name"}, TYPE('x'), KEY(ESC), {KEY_F6, "demo.run"},
         TYPE('a'), TYPE('b'), KEY(BACKSPACE), KEY(ENTER), {KEY_ESC, "Renamed"});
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
         KEY(PAGEDOWN), {KEY_PAGEUP, "f148.txt"}, KEY(END), KEY(PAGEUP), KEY(PAGEUP),
         KEY(PAGEUP), KEY(PAGEUP), KEY(DOWN), KEY(DOWN), KEY(DOWN), KEY(DOWN),
         KEY(DOWN), KEY(DOWN), KEY(DOWN), {KEY_F4, "f128.txt"}, {KEY_UP, "f128.txt"},
         {KEY_ESC, "f127.txt"});

    format();
    char long_name[256];
    memset(long_name, 'a', 251);
    strcpy(long_name + 251, ".txt");
    create(long_name, 0);
    PLAY(NULL, KEY(F3), KEY(F3), KEY(F3), KEY(F3), {KEY_F4, ".txt"}, {KEY_ESC, "Path too long"});

    // Fail on the second output sector. Clusters 2 to 4 hold demo.run, 5 holds out.
    format();
    create("demo.run", sizeof data);
    assert(f_mkdir("out") == FR_OK);
    fail_write = true;
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F5), {KEY_ESC, "I/O error"});
    assert(!fail_write);
    check_file("demo.run");
    assert(f_stat("out/demo.run", NULL) == FR_NO_FILE);
    assert(f_mkdir("out/demo.run") == FR_OK);
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F5), {KEY_ESC, "Already exists"});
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
    PLAY(NULL, KEY(ENTER), KEY(TAB), KEY(DOWN), KEY(F5), {KEY_ESC, "card is full"});
    check_file("demo.run");
    assert(f_stat("out/demo.run", NULL) == FR_NO_FILE);
    puts("PASS SD browser: two panes, editor return, copy, conflicts, names, paging, full card");
}
