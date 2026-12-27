#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "browser.h"
#include "drivers/ui.h"
#include "drivers/fs.h"
#ifndef PC_STORAGE
#define PC_RAW_FS
#endif
#include "volume.h"
#include "diskio.h"
#include "session.h"
#include "drivers/keyboard.h"
#include "drivers/standby_io.h"
#include "drivers/term.h"
#include "drivers/help_font.h"

typedef struct {
    char dir[FF_MAX_LFN + 1];  // Absolute, including the final slash.
    char selected[FF_LFN_BUF + 1];
} Location;

// Sort one batch at a time. Even a directory full of long names costs less
// than 3 KiB per pane on the Pico. Page by entry number without
// leaving FAT handles open between keystrokes.
typedef struct {
    char names[2048];
    char *items[128];          // '/' prefix for a folder, space for a file
    int first, count, pos;
    bool more;
    const char *offline;
    WORD mount;  // A stale SD listing must never authorize writes on a new card.
} List;

typedef struct {
    Location side[2];
    int active, width, rows;
    bool split;
    bool (*script)(const char *);
} Browser;

static const char *current(const List *list) {
    return list->count ? list->items[list->pos] : "";
}

// Select by name after Kilo or a directory change. For cursor movement
// select by index instead, with -1 meaning the final entry.
static const char *load(List *list, const Location *loc, int target) {
    DIR dir;
    FILINFO info;
    list->first = list->count = list->pos = 0;
    list->more = false;
    bool internal = pc_internal(loc->dir);
    list->offline = NULL;
    if (internal && !session_available()) {
        list->offline = "A: unavailable";
        return NULL;
    }
    FRESULT result = f_opendir(&dir, loc->dir);
    if (result != FR_OK) {
        if (!internal && (disk_status(0) & STA_NOINIT || result == FR_NOT_READY)) {
            list->offline = "B: SD unavailable";
            return NULL;
        }
        list->offline = "Cannot open folder";
        return fs_error_strings[result];
    }
    list->mount = fs_mount_id();

    int used = 0;
    if (strcmp(loc->dir + (loc->dir[1]==':' ? 2:0), "/")) {
        list->items[list->count++] = "/..";
    }
    bool by_name = loc->selected[0] != 0;
    bool found = by_name && !strcmp(loc->selected, "..");
    while ((result = f_readdir(&dir, &info)) == FR_OK && info.fname[0]) {
        if (!strcmp(info.fname, ".") || !strcmp(info.fname, "..")) continue;
        int length = strlen(info.fname) + 2;
        if (used + length > (int)sizeof list->names ||
            list->count == (int)(sizeof list->items / sizeof list->items[0])) {
            if (found || (!by_name && target >= 0 && target < list->first + list->count)) {
                list->more = true;
                break;
            }
            list->first += list->count;
            list->count = used = 0;
        }
        char *item = list->names + used;
        used += length;
        item[0] = info.fattrib & AM_DIR ? '/' : ' ';
        strcpy(item + 1, info.fname);
        int i = list->count++;
        // Keep the parent first, then folders, then regular files.
        while (i > 0) {
            const char *prev = list->items[i - 1];
            if (prev[0] > item[0] || !strcmp(prev, "/..") ||
                (prev[0] == item[0] && strcasecmp(prev, item) <= 0)) break;
            list->items[i] = list->items[i - 1];
            --i;
        }
        list->items[i] = item;
        if (by_name && !strcasecmp(loc->selected, item + 1)) found = true;
    }
    f_closedir(&dir);
    if (result != FR_OK) {
        list->count = 0;
        list->offline = "Cannot read folder";
        return fs_error_strings[result];
    }
    if (found) {
        for (int i = 0; i < list->count; i++)
            if (!strcasecmp(list->items[i] + 1, loc->selected)) list->pos = i;
    } else if (target < 0 || target >= list->first + list->count) {
        if (list->count) list->pos = list->count - 1;
    } else if (target >= list->first) {
        list->pos = target - list->first;
    }
    return NULL;
}

static void remember(Location *loc, const List *list) {
    const char *item = current(list);
    strcpy(loc->selected, *item ? item + 1 : "");
}

static void write_text(const char *text) {
    stdio_picocalc_out_chars(text, strlen(text));
}

#define RESET "\033[m"
#define CYAN "\033[96m"
#define GOLD "\033[93m"
#define SELECT "\033[7m"

// Only F1 and validated messages use extra glyphs. Never feed an SD name to
// the escape parser or use these display bytes for filesystem operations.
static bool translated_text(const char *text);
static void field(int x, int y, int width, const char *style, const char *text) {
    bool accents = term_help_active || translated_text(text);
    char line[256];
    if (width <= 0) return;
    if (width > (int)sizeof line) width = sizeof line;
    int i = 0;
    while (*text && i < width) {
        unsigned char c = *text++;
        line[i++] = (c >= 32 && c < 127) || (accents && help_cell(c)) ? c : '?';
    }
    if (*text && !accents) line[width - 1] = '>';
    memset(line + i, ' ', width - i);
    term_set_pos(x, y);
    write_text(style);
    stdio_picocalc_out_chars(line, width);
    write_text(RESET);
}

static const char *tail(const char *s, int width) {
    int len = strlen(s);
    return len > width ? s + len - width : s;
}

// Redraw the previous and current cursor rows for a move within one page.
// A focus change also updates the header. Skip blank rows on a fresh screen.
static void draw_panel(const Browser *b, const List *list, int side, int old, bool cleared) {
    bool active = side == b->active;
    if (!active && !b->split) return;
    int left = (b->width - 1) / 2;
    int x = b->split && side ? left + 1 : 0;
    int width = b->split && !side ? left : b->width - x;
    int top = list->pos / b->rows * b->rows;
    bool all = old < top || old >= top + b->rows;

    if (all || old == list->pos) {
        const char *style = active ? CYAN SELECT : CYAN;
        char title[] = {side ? 'R' : 'L', list->more ? '>' : list->first ? '<' : ' ', 0};
        field(x, 0, 2, style, title);
        const char *dir = b->side[side].dir;
        bool internal = pc_internal(dir);
        field(x + 2, 0, 2, style, internal ? "A:" : "B:");
        if (internal) dir += 2;
        field(x + 4, 0, width - 4, style, tail(dir, width - 4));
    }
    for (int i = top; i < top + b->rows; ++i) {
        bool selected = i == list->pos;
        if (!all && !selected && i != old) continue;
        int y = i - top + 1;
        if (i >= list->count) {
            if (i && cleared) break;
            if (!i && list->offline) field(x, y, width, GOLD, ui_text(list->offline));
            else field(x, y, width, "", !i ? ui_text("(empty)") : "");
            continue;
        }
        const char *item = list->items[i];
        const char *style = item[0] == '/' ? GOLD : b->script(item + 1) ? CYAN : "";
        if (selected) style = active ? CYAN SELECT : "\033[44m";
        field(x, y, width, style, item);
    }
}

static void draw(const Browser *b, const List *lists) {
    term_clear();
    if (b->split)
        for (int y = 0; y <= b->rows; y++)
            field((b->width - 1) / 2, y, 1, "\033[94m", "|");
    draw_panel(b, &lists[0], 0, -1, true);
    draw_panel(b, &lists[1], 1, -1, true);
    const char *actions = b->width >= 38 ? "F1 Help F2 Copy F3 List F4 Edit F5 Run" :
                          b->width >= 32 ? "F1Help F2Cpy F3List F4Edit F5Run" :
                          b->width >= 16 ? "F1 Help  F2 Copy" : "F1 Help";
    const char *files = b->width >= 48 ? "N New  R Rename  K Mkdir  Del Delete  A Int B SD" :
                        b->width >= 37 ? "N New  R Ren  K Mkdir  Del  A/B Drive" :
                        b->width >= 27 ? "N New R Ren K Mkdir A/B Del" :
                        "A Int  B SD";
    field(0, b->rows + 2, b->width, SELECT, actions);
    field(0, b->rows + 3, b->width, CYAN, files);
}

static void status(const Browser *b, const char *style, const char *text) {
    field(0, b->rows + 1, b->width, style, text);
}

// A brief message must expire while the keyboard is idle. No filesystem
// access or interrupt work here. The pane stays allocated during this wait.
static struct {
    const Browser *browser;
    const char *name;
    uint32_t since;
} notice;
static void expire_notice(void) {
    if (notice.browser && standby_ms() - notice.since >= 1500u) {
        status(notice.browser, "", notice.name);
        notice.browser = NULL;
    }
}

static const char copy_cancel[] = "Copy cancelled";
static const char delete_cancel[] = "Delete cancelled";
static const char name_cancel[] = "Cancelled";
static const char backup_left[] = "Copied. Backup left in ~FM*.BAK";
static const char restore_failed[] = "Copy failed. Check ~FM*.BAK and ~FM*.TMP";
static const char cleanup_failed[] = "Copy failed. Check ~FM*.TMP";

static bool recovery_advice(const char *message) {
    // Includes fs_copy_file's warning when a partial file could not be removed.
    return message == backup_left || message == restore_failed || message == cleanup_failed ||
           (message && !strcmp(message, "Copy failed. Check partial file"));
}

// Esc closes a visible notice without leaving FM. A cancellation already
// requested by the user needs no second acknowledgment.
static int next_key(const Browser *b, const char *name, const char *message) {
    if (!message) {
        status(b, "", name);
        return keyboard_getchar();
    }
    if (recovery_advice(message)) {
        message = ui_text(message);
        term_clear();
        for (int row = 0; *message; row++) {
            int n = (int)strlen(message);
            if (n > b->width) n = b->width;
            int more = message[n];
            if (more && !translated_text(message)) {
                char line[sizeof restore_failed];
                if (n >= (int)sizeof line) n = sizeof line - 1;
                memcpy(line, message, n);
                line[n] = 0;
                field(0, row, n, GOLD, line);
            } else field(0, row, n, GOLD, message);
            message += n;
        }
        field(0, b->rows + 3, b->width, SELECT, "Esc Back");
        while (keyboard_getchar() != KEY_ESC) {}
        return 0;
    }
    status(b, GOLD, ui_text(message));
    notice.browser = b;
    notice.name = name;
    notice.since = standby_ms();
    keyboard_set_wait_hook(expire_notice);
    int key = keyboard_getchar();
    keyboard_set_wait_hook(NULL);
    bool visible = notice.browser != NULL;
    notice.browser = NULL;
    if (key == KEY_ESC && visible && message != copy_cancel &&
        message != delete_cancel && message != name_cancel) return 0;
    return key;
}

// Read only a screen at a time. Display control bytes as text, never ANSI.
static const char *list_file(const Browser *b, const char *path, const char *name) {
    FIL file;
    FRESULT result = f_open(&file, path, FA_READ);
    if (result != FR_OK) return fs_error_strings[result];

    char line[256];
    int width = b->width < (int)sizeof line ? b->width : (int)sizeof line - 1;
    int col = 0;
    do {
        term_clear();
        field(0, 0, b->width, CYAN, name);
        int row = 1;
        while (row <= b->rows + 2 && !f_eof(&file)) {
            unsigned char ch;
            UINT got;
            result = f_read(&file, &ch, 1, &got);
            if (result != FR_OK || !got) {
                if (result == FR_OK) result = FR_DISK_ERR;
                break;
            }
            if (ch == '\r') continue;
            if (ch == '\n' || col == width) {
                line[col] = 0;
                field(0, row++, width, "", line);
                col = 0;
            }
            if (ch != '\n') line[col++] = ch == '\t' ? ' ' : ch ? ch : '?';
        }
        if (result != FR_OK) break;
        if (col && row <= b->rows + 2) {
            line[col] = 0;
            field(0, row, width, "", line);
            col = 0;
        }
        if (!f_size(&file)) field(0, 1, width, "", ui_text("(empty file)"));
        field(0, b->rows + 3, b->width, GOLD, ui_text(!col && f_eof(&file) ?
              "End - any key to return" : "Any key: next page   Esc: back"));
        if (keyboard_getchar() == KEY_ESC) break;
    } while (col || !f_eof(&file));
    f_close(&file);
    return result == FR_OK ? NULL : fs_error_strings[result];
}

static bool input_name(const Browser *b, const char *prompt, char *name) {
    char label[16];
    snprintf(label, sizeof label, "%s: ", ui_text(prompt));
    prompt = label;
    int len = 0, start = strlen(prompt);
    if (start >= b->width) start = b->width - 1;
    int room = b->width - start;
    field(0, b->rows + 1, start, GOLD, prompt);
    for (;;) {
        name[len] = 0;
        field(start, b->rows + 1, room, SELECT, tail(name, room));
        int key = keyboard_getchar();
        if (key == KEY_ESC) return false;
        if (key == KEY_ENTER) return true;
        if (key == KEY_BACKSPACE && len) --len;
        if (key >= 32 && key < 127 && len < FF_LFN_BUF) name[len++] = key;
    }
}

static bool join(char *path, const char *dir, const char *name) {
    if (strlen(dir) + strlen(name) > FF_MAX_LFN) return false;
    strcpy(path, dir);
    strcat(path, name);
    return true;
}

// Remember a data path, never a line of source constructed from an SD name.
// An absolute path and mount ID prevent reusing it on a different card.
static char recent[FF_MAX_LFN + 1];
static WORD recent_mount;

void fm_remember(const char *path) {
    if (path == recent) return;
    if (!path || !*path) {
        recent[0] = 0;
        return;
    }
    const char *prefix = (path[0] == '/' || path[1]==':') ? "" : "/";
    if (!join(recent, prefix, path)) recent[0] = 0;
    recent_mount = fs_mount_id();
}

// disk_status reads the SD driver's hotplug flag without doing any SPI I/O.
static bool card_changed(void) {
    if (pc_internal(recent)) return false;
    if (recent_mount == fs_mount_id() && !(disk_status(0) & STA_NOINIT)) return false;
    recent[0] = 0;
    return true;
}

static unsigned disabled_shortcuts(bool (*script)(const char *)) {
    FILINFO info;
    if (*recent && !card_changed() && f_stat(recent, &info) == FR_OK &&
        !(info.fattrib & AM_DIR) && (pc_internal(recent) || recent_mount == fs_mount_id()))
        return script(recent) ? 0 : PROMPT_RUN;
    recent[0] = 0;
    return PROMPT_LIST | PROMPT_RUN;
}

#include "fm_help.inc"

void fm_prepare_prompt(bool (*script)(const char *)) {
    unsigned disabled = disabled_shortcuts(script);
    term_prompt_keys(disabled, *recent ? card_changed : NULL);
}

static const char *change_folder(Location *loc, List *list, const char *name) {
    Location next = *loc;
    if (!strcmp(name, "..")) {
        next.dir[strlen(next.dir) - 1] = 0;
        char *child = strrchr(next.dir, '/') + 1;
        strcpy(next.selected, child);
        *child = 0;
    } else {
        if (strlen(next.dir) + strlen(name) + 1 > FF_MAX_LFN) return "Path too long";
        strcat(next.dir, name);
        strcat(next.dir, "/");
        next.selected[0] = 0;
    }
    remember(loc, list);
    const char *error = load(list, &next, 0);
    if (!error) *loc = next;
    else load(list, loc, 0);
    return error;
}

static const char *move_cursor(const Browser *b, List *list, int key) {
    int pos = list->pos;
    int target = list->first + pos;
    if (key == KEY_HOME) target = 0;
    else if (key == KEY_END) target = -1;
    else if (key == KEY_PAGEUP) target = target > b->rows ? target - b->rows : 0;
    else if (key == KEY_PAGEDOWN) target += b->rows;
    else if (key == KEY_UP) target--;
    else if (key == KEY_DOWN) {
        target++;
        if (pos + 1 == list->count && !list->more) target = 0;
    } else return NULL;

    if (target >= list->first && target < list->first + list->count) {
        list->pos = target - list->first;
    } else {
        Location loc = b->side[b->active];
        loc.selected[0] = 0;
        const char *error = load(list, &loc, target);
        if (error) return error;
        pos = -1;
    }
    draw_panel(b, list, b->active, pos, false);
    return NULL;
}

// Keep the end of the name and the confirmation visible even on narrow screens.
static bool confirm(const Browser *b, const char *verb, const char *path) {
    char label[16];
    snprintf(label, sizeof label, "%s ", ui_text(verb));
    verb = label;
    const char suffix[] = "? [Y/N]";
    const char *choice = ui_text(b->width >= 30 ? "Y Yes   N No   Esc Cancel" : "Y Yes  N No");
    field(0, b->rows + 3, b->width, SELECT, choice);
    int start = strlen(verb), end = b->width - (int)strlen(suffix);
    if (start + 4 > end) {
        status(b, GOLD, verb);
        field(0, b->rows + 2, b->width, GOLD, tail(path, b->width));
    } else {
        status(b, GOLD, verb);
        if ((int)strlen(path) > end - start) {
            field(start, b->rows + 1, 3, GOLD, "...");
            start += 3;
        }
        int room = end - start;
        const char *visible = tail(path, room);
        field(start, b->rows + 1, room, GOLD, visible);
        field(start + strlen(visible), b->rows + 1, strlen(suffix), GOLD, suffix);
    }
    // A held Y (the copy shortcut) must not also approve replacement.
    keyboard_flush();
    bool wait_y = keyboard_getstate('y') || keyboard_getstate('Y');
    for (;;) {
        input_event_t e = keyboard_wait_ex(true, false);
        bool yes = e.code == 'y' || e.code == 'Y';
        if (yes && e.state == KEY_STATE_RELEASED) wait_y = false;
        if (e.state != KEY_STATE_PRESSED) continue;
        if (yes && !wait_y) return true;
        if (e.code == 'n' || e.code == 'N' || e.code == KEY_ESC || e.code == KEY_ENTER)
            return false;
    }
}

// Use unused 8.3 names for a complete replacement and for rollback. Never
// truncate the destination or take over a previous recovery file.
static const char *spare_name(const char *dir, const char *ext, char *path) {
    char name[] = "~FM00.TMP";
    strcpy(name + 6, ext);
    for (int i = 0; i < 100; ++i) {
        name[3] = '0' + i / 10;
        name[4] = '0' + i % 10;
        if (!join(path, dir, name)) return "Path too long";
        FRESULT result = f_stat(path, NULL);
        if (result == FR_NO_FILE) return NULL;
        if (result != FR_OK) return fs_error_strings[result];
    }
    return "No free temporary name";
}

static const char *copy_to(const Browser *b, const char *src, const char *dir, const char *name) {
    char dest[FF_MAX_LFN + 1], block[512];
    if (!join(dest, dir, name)) return "Path too long";
    FILINFO info;
    FRESULT result = f_stat(dest, &info);
    if (result == FR_NO_FILE) {
        status(b, GOLD, ui_text("Copying..."));
        return fs_copy_file(src, dest, block, sizeof block);
    }
    if (result != FR_OK) return fs_error_strings[result];
    if (info.fattrib & AM_DIR) return "Cannot overwrite a folder";
    if (info.fattrib & AM_RDO) return "Read-only file";
    // A short FAT alias may refer to a different long file name.
    if (strcasecmp(info.fname, name)) return "Name conflicts with a FAT alias";
    if (!join(dest, dir, info.fname)) return "Path too long";
    WORD before = fs_mount_id();
    if (!confirm(b, "Overwrite", dest)) return copy_cancel;
    if ((!pc_internal(src) || !pc_internal(dest)) &&
        ((disk_status(0) & STA_NOINIT) || before != fs_mount_id())) return "SD changed. Check both panes";

    char temp[FF_MAX_LFN + 1], old[FF_MAX_LFN + 1];
    const char *error = spare_name(dir, "TMP", temp);
    if (!error) error = spare_name(dir, "BAK", old);
    if (error) return error;
    status(b, GOLD, ui_text("Copying..."));
    error = fs_copy_file(src, temp, block, sizeof block);
    if (error) return error;
    result = f_rename(dest, old);
    if (result == FR_OK) {
        result = f_rename(temp, dest);
        if (result == FR_OK)
            return f_unlink(old) == FR_OK ? NULL : backup_left;
        if (f_rename(old, dest) != FR_OK)
            return restore_failed;
    }
    if (f_unlink(temp) != FR_OK) return cleanup_failed;
    return fs_error_strings[result];
}

static bool changed(const Location *loc, const List *list) {
    return !list->offline && !pc_internal(loc->dir) &&
           ((disk_status(0) & STA_NOINIT) || list->mount != fs_mount_id());
}

static const char *modify(Browser *b, List *lists, int key, char *path) {
    Location *here = &b->side[b->active], *there = &b->side[1 - b->active];
    const char *item = current(&lists[b->active]);
    bool copy = key == KEY_F2, rename = key == KEY_F6, del = key == KEY_DELETE;
    if (lists[b->active].offline) return lists[b->active].offline;
    if (copy && lists[1 - b->active].offline) return lists[1 - b->active].offline;
    char src[FF_MAX_LFN + 1], name[FF_LFN_BUF + 1];
    const char *message;
    if (copy || rename || del) {
        if (del) {
            if (!*item || !strcmp(item, "/..")) return "Select a file or empty folder";
        } else if (*item != ' ') return "Select a file";
        if (!join(src, here->dir, item + 1)) return "Path too long";
    }
    if (copy) {
        // Both absolute paths are built only from the names returned by readdir.
        if (!strcasecmp(here->dir, there->dir)) return "Same folder";
        const char *error = copy_to(b, src, there->dir, item + 1);
        // Throw away key presses that arrived while copying.
        if (error != copy_cancel) keyboard_flush();
        if (error) return error;
        message = "Copied";
    } else if (del) {
        if (*item == '/') {
            size_t n = strlen(src);
            if (!strncasecmp(src, there->dir, n) && there->dir[n] == '/')
                return "Folder open in other pane";
        }
        if (!confirm(b, "Delete", src)) return delete_cancel;
        if (changed(here, &lists[b->active])) return "SD changed. Check selection";
        // FatFs refuses non-empty directories. No recursive deletion.
        FRESULT result = f_unlink(src);
        if (*item == '/' && result == FR_DENIED) return "Folder not empty or protected";
        if (result != FR_OK) return fs_error_strings[result];
        if (!strcasecmp(src, recent)) fm_remember(NULL);
        message = "Deleted";
    } else {
        bool create = key == 'n';
        const char *prompt = create ? "New file" : rename ? "Rename" : "Mkdir";
        if (!input_name(b, prompt, name)) return name_cancel;
        if (changed(here, &lists[b->active])) return "SD changed. Check selection";
        int n = strlen(name);
        if (!n || name[0] == ' ' || name[n - 1] == ' ' || name[n - 1] == '.' ||
            strpbrk(name, "\\/:*?\"<>|")) return "Invalid name";
        if (!join(path, here->dir, name)) return "Path too long";
        FILINFO info;
        FRESULT result = f_stat(path, &info);
        if (result == FR_OK) {
            if (create && !(info.fattrib & AM_DIR)) return "Already exists - use F4 to edit";
            return "Already exists";
        }
        if (result != FR_NO_FILE) return fs_error_strings[result];
        if (create) {
            FIL file;
            result = f_open(&file, path, FA_WRITE | FA_CREATE_NEW);
            if (result == FR_OK) result = f_close(&file);
            message = NULL;
        } else {
            result = rename ? f_rename(src, path) : f_mkdir(path);
            message = rename ? "Renamed" : "Folder created";
        }
        if (result != FR_OK) return fs_error_strings[result];
    }

    if (rename && !strcasecmp(src, recent)) fm_remember(path);

    // Remember both cursors for a redraw or for the return from Kilo.
    if (del) {
        for (int i = 0; i < 2; ++i) {
            Location *loc = &b->side[i];
            if (!strcmp(loc->dir, here->dir) && !strcmp(loc->selected, item + 1))
                loc->selected[0] = 0;
        }
    } else if (!copy) {
        if (rename && !strcmp(here->dir, there->dir) && !strcmp(there->selected, item + 1))
            strcpy(there->selected, name);
        strcpy(here->selected, name);
    }
    return message;
}

typedef enum { EXIT_FM, EDIT_FILE, RUN_FILE } Action;

static int shortcut(int key) {
    switch (key) {
        case 'h': case 'H': case '?': return KEY_F1;
        case 'l': case 'L': return KEY_F3;
        case 'e': case 'E': return KEY_F4;
        case 'y': case 'Y': return KEY_F2;
        case 'r': case 'R': return KEY_F6;
        case 'k': case 'K': return KEY_F7;
        case 'N': return 'n';
        default: return key;
    }
}

static const char *reload(Browser *b, List *lists, const char *message) {
    for (int i = 0; i < 2; ++i) {
        const char *error = load(&lists[i], &b->side[i], 0);
        if (error && !message) message = error;
    }
    draw(b, lists);
    return message;
}

static Action pick(Browser *b, List *lists, char *path, const char *message) {
    message = reload(b, lists, message);
    int offset = 0;
    for (;;) {
        int side = b->active;
        Location *loc = &b->side[side];
        List *list = &lists[side];
        const char *item = current(list);
        const char *name = *item ? item + 1 : "";
        int key = shortcut(next_key(b, name + offset, message));
        if (recovery_advice(message))
            draw(b, lists);
        message = NULL;
        if (!key) continue;
        if (key == KEY_ESC) return EXIT_FM;
        if (key == KEY_SPACE) {
            offset += b->width - 1;
            if (offset >= (int)strlen(name)) offset = 0;
            continue;
        }
        offset = 0;
        if (key == 'a' || key == 'A' || key == 'b' || key == 'B' || key == 'v' || key == 'V') {
            bool internal = key == 'a' || key == 'A' ||
                            ((key == 'v' || key == 'V') && !pc_internal(loc->dir));
            remember(&b->side[1-side], &lists[1-side]);
            strcpy(loc->dir, internal ? "A:/" : "/");
            loc->selected[0] = 0;
            message = reload(b, lists, NULL);
        } else if (key == KEY_F1) {
            show_help("Files", files_lines, 0);
            ui_view(true);
            draw(b, lists);
        } else if (changed(loc, list) ||
                   (key == KEY_F2 && changed(&b->side[1-side], &lists[1-side]))) {
            // An SD swap must not reuse a selection on another card.
            for (int i = 0; i < 2; ++i) {
                if (pc_internal(b->side[i].dir)) remember(&b->side[i], &lists[i]);
                else b->side[i] = (Location){.dir = "/"};
            }
            message = reload(b, lists, "SD changed. Check selection");
        } else if (key == KEY_TAB || key == KEY_LEFT || key == KEY_RIGHT) {
            b->active = key == KEY_TAB ? 1 - side : key == KEY_RIGHT;
            if (side != b->active) {
                for (int i = 0; i < 2; i++)
                    draw_panel(b, &lists[i], i, b->split ? lists[i].pos : -1, false);
            }
        } else if (key == KEY_F2 || key == KEY_F6 || key == KEY_F7 ||
                   key == KEY_DELETE || key == 'n') {
            for (int i = 0; i < 2; ++i) remember(&b->side[i], &lists[i]);
            message = modify(b, lists, key, path);
            if (key == 'n' && !message) return EDIT_FILE;
            message = reload(b, lists, message);
        } else if ((key == KEY_BACKSPACE && strcmp(loc->dir + (loc->dir[1]==':' ? 2:0), "/")) ||
                   (key == KEY_ENTER && *item == '/')) {
            message = change_folder(loc, list, key == KEY_BACKSPACE ? ".." : name);
            draw_panel(b, list, side, -1, false);
        } else if (key == KEY_F3) {
            if (*item != ' ') message = "Select a file to list";
            else if (!join(path, loc->dir, name)) message = "Path too long";
            else {
                message = list_file(b, path, name);
                draw(b, lists);
            }
        } else if (key == KEY_ENTER || key == KEY_F5 || key == KEY_F4) {
            const char *ext = strrchr(name, '.');
            bool text = !ext || !strcasecmp(ext, ".txt") || !strcasecmp(ext, ".md");
            if (*item != ' ' || (!b->script(name) && !(key == KEY_F4 && text))) {
                message = key == KEY_F5 ? "Select a script to run" :
                          "Select a script or F4 on a text file";
            } else if (!join(path, loc->dir, name)) {
                message = "Path too long";
            } else {
                for (int i = 0; i < 2; ++i) remember(&b->side[i], &lists[i]);
                return key == KEY_F5 ? RUN_FILE : EDIT_FILE;
            }
        } else if (!list->count && key == KEY_HOME) {
            message = load(list, loc, 0);
            draw_panel(b, list, side, -1, false);
        } else if (list->count) {
            message = move_cursor(b, list, key);
        }
    }
}

void sd_browser(bool (*is_script)(const char *), const char *(*edit)(const char *),
                void (*run)(const char *)) {
    Browser b = {.side = {{.dir = "A:/"}, {.dir = "/"}}, .script = is_script};
    if (!session_available()) b.active = 1;
    const char *message = NULL;
    for (;;) {
        b.width = term_get_width();
        b.rows = term_get_height() - 4;
        b.split = b.width >= 48;
        if (b.width < 12 || b.rows < 1) {
            write_text("Screen too small\n");
            return;
        }
        List *lists = malloc(2 * sizeof *lists);
        if (!lists) {
            write_text("Not enough memory\n");
            return;
        }
        char path[FF_MAX_LFN + 1];
        ui_view(true);
        Action action = pick(&b, lists, path, message);
        ui_view(false);
        free(lists);
        term_clear();
        if (action == EXIT_FM) return;
        if (action == EDIT_FILE) {
            message = edit(path);
        } else {
            keyboard_flush();
            fm_remember(path);
            run(path);
            ui_view(true);
            field(0, term_get_height() - 1, term_get_width(), GOLD, ui_text("Press any key to return to FM"));
            keyboard_flush();
            keyboard_wait_ex(true, true);
            ui_view(false);
            message = NULL;
        }
    }
}

void fm_prompt(int key, bool (*script)(const char *), const char *(*edit)(const char *),
               void (*run)(const char *)) {
    int width = term_get_width(), height = term_get_height();
    if (width < 12 || height < 11) {
        write_text("Screen too small\n");
        return;
    }
    unsigned disabled = disabled_shortcuts(script);
    if (key < 1 || key > 5 || (disabled & (1u << key))) return;
    if (key == 1) {
        fm_line_help(disabled);
    } else if (key == 2) {
        sd_browser(script, edit, run);
    } else if (key == 3) {
        Browser viewer = {.width = width, .rows = height - 4};
        ui_view(true);
        const char *error = list_file(&viewer, recent, recent);
        ui_view(false);
        term_clear();
        if (error) ui_puts(error);
    } else if (key == 4) {
        const char *error = edit(recent);
        if (error) ui_puts(error);
    } else if (key == 5) {
        term_clear();
        keyboard_flush();
        run(recent);
    }
}
