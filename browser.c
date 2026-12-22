#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "browser.h"
#include "drivers/fs.h"
#include "drivers/keyboard.h"
#include "drivers/term.h"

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
    FRESULT result = f_opendir(&dir, loc->dir);
    if (result != FR_OK) return fs_error_strings[result];

    int used = 0;
    if (strcmp(loc->dir, "/")) {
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

// The terminal font has printable ASCII only. Never feed an SD name to
// the escape parser or use these display bytes for filesystem operations.
static void field(int x, int y, int width, const char *style, const char *text) {
    char line[256];
    if (width <= 0) return;
    if (width > (int)sizeof line) width = sizeof line;
    int i = 0;
    while (*text && i < width) {
        unsigned char c = *text++;
        line[i++] = c >= 32 && c < 127 ? c : '?';
    }
    if (*text) line[width - 1] = '>';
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
        field(x + 2, 0, width - 2, style, tail(b->side[side].dir, width - 2));
    }
    for (int i = top; i < top + b->rows; ++i) {
        bool selected = i == list->pos;
        if (!all && !selected && i != old) continue;
        int y = i - top + 1;
        if (i >= list->count) {
            if (i && cleared) break;
            field(x, y, width, "", !i ? "(empty)" : "");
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
    field(0, b->rows + 2, b->width, SELECT, b->width >= 50 ?
          "Tab Swap F3 Name F4 Edit F5 Copy F6 Ren F7 Dir Esc" :
          "Tab F4Edit F5Copy F6Ren F7Dir Esc");
}

static void status(const Browser *b, const char *style, const char *text) {
    field(0, b->rows + 1, b->width, style, text);
}

static bool input_name(const Browser *b, bool rename, char *name) {
    const char *prompt = rename ? "Rename: " : "Mkdir: ";
    int len = 0, start = strlen(prompt), room = b->width - start;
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

static const char *modify(Browser *b, List *lists, int key) {
    Location *here = &b->side[b->active], *there = &b->side[1 - b->active];
    const char *item = current(&lists[b->active]);
    bool copy = key == KEY_F5, rename = key == KEY_F6;
    char src[FF_MAX_LFN + 1], dest[FF_MAX_LFN + 1], name[FF_LFN_BUF + 1];

    if (copy || rename) {
        if (*item != ' ') return "Select a file";
        if (!join(src, here->dir, item + 1)) return "Path too long";
    }
    if (copy) {
        if (!strcasecmp(here->dir, there->dir)) return "Same folder";
        if (!join(dest, there->dir, item + 1)) return "Path too long";
        status(b, GOLD, "Copying...");
        char block[512];
        const char *error = fs_copy_file(src, dest, block, sizeof block);
        if (error) return error;
    } else {
        if (!input_name(b, rename, name)) return NULL;
        int n = strlen(name);
        if (!n || name[0] == ' ' || name[n - 1] == ' ' || name[n - 1] == '.' ||
            strpbrk(name, "\\/:*?\"<>|")) return "Invalid name";
        if (!join(dest, here->dir, name)) return "Path too long";
        // FatFs permits renaming a file onto an alias of itself.
        FRESULT result = f_stat(dest, NULL);
        if (result == FR_OK) return "Already exists";
        if (result != FR_NO_FILE) return fs_error_strings[result];
        result = rename ? f_rename(src, dest) : f_mkdir(dest);
        if (result != FR_OK) return fs_error_strings[result];
    }

    // Refresh both panes, even when both show the same directory.
    for (int i = 0; i < 2; i++) remember(&b->side[i], &lists[i]);
    if (!copy) {
        if (rename && !strcmp(here->dir, there->dir) && !strcmp(there->selected, item + 1))
            strcpy(there->selected, name);
        strcpy(here->selected, name);
    }
    const char *error = load(&lists[0], &b->side[0], 0);
    const char *other = load(&lists[1], &b->side[1], 0);
    draw(b, lists);
    if (error || other) return error ? error : other;
    return copy ? "Copied" : rename ? "Renamed" : "Folder created";
}

// Return a full path for Kilo, or false for Esc. The lists only live here.
static bool pick(Browser *b, List *lists, char *path, const char *message) {
    for (int i = 0; i < 2; ++i) {
        const char *error = load(&lists[i], &b->side[i], 0);
        if (error) message = error;
    }
    draw(b, lists);
    int offset = 0;
    for (;;) {
        int side = b->active;
        Location *loc = &b->side[side];
        List *list = &lists[side];
        const char *item = current(list);
        const char *name = *item ? item + 1 : "";
        if (message) status(b, GOLD, message);
        else status(b, "", name + offset);
        message = NULL;

        int key = keyboard_getchar();
        if (key == KEY_ESC) return false;
        if (key == KEY_F3) {
            offset += b->width - 1;
            if (offset >= (int)strlen(name)) offset = 0;
            continue;
        }
        offset = 0;
        if (key == KEY_TAB || key == KEY_LEFT || key == KEY_RIGHT) {
            b->active = key == KEY_TAB ? 1 - side : key == KEY_RIGHT;
            if (side != b->active) {
                for (int i = 0; i < 2; i++)
                    draw_panel(b, &lists[i], i, b->split ? lists[i].pos : -1, false);
            }
        } else if (key == KEY_F5 || key == KEY_F6 || key == KEY_F7) {
            message = modify(b, lists, key);
        } else if ((key == KEY_BACKSPACE && strcmp(loc->dir, "/")) ||
                   (key == KEY_ENTER && *item == '/')) {
            message = change_folder(loc, list, key == KEY_BACKSPACE ? ".." : name);
            draw_panel(b, list, side, -1, false);
        } else if ((key == KEY_ENTER || key == KEY_F4) && *item) {
            const char *ext = strrchr(name, '.');
            bool text = ext && (!strcasecmp(ext, ".txt") || !strcasecmp(ext, ".md"));
            if (*item == '/' || (!b->script(name) && !(key == KEY_F4 && text))) {
                message = "Select a script or F4 on a text file";
            } else if (!join(path, loc->dir, name)) {
                message = "Path too long";
            } else {
                for (int i = 0; i < 2; i++) remember(&b->side[i], &lists[i]);
                return true;
            }
        } else if (!list->count && key == KEY_HOME) {
            message = load(list, loc, 0);
            draw_panel(b, list, side, -1, false);
        } else if (list->count) {
            message = move_cursor(b, list, key);
        }
    }
}

void sd_browser(bool (*is_script)(const char *), const char *(*edit)(const char *)) {
    Browser b = {.side = {{.dir = "/"}, {.dir = "/"}}, .script = is_script};
    const char *message = NULL;
    for (;;) {
        b.width = term_get_width();
        b.rows = term_get_height() - 3;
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
        bool open = pick(&b, lists, path, message);
        free(lists);
        term_clear();
        if (!open) return;
        message = edit(path);
    }
}
