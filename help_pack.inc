#define HELP_HEADER "PicoLua help 1 fr"
#define HELP_PATH "B:/PicoLua/i18n.fr.txt"

// The SD pack is optional. Cache one topic until the next tab change.
// No open file across a key wait and no I/O while scrolling.
typedef struct {
    char text[2048];
    const char *lines[65];
} HelpPack;

typedef struct {
    FIL file;
    unsigned char buf[256];
    UINT offset, length;
} HelpReader;

// Decode in place. Reject controls (including terminal escapes), unsupported
// characters and malformed UTF-8 before anything reaches the terminal.
static bool help_decode(char *line) {
    unsigned char *p = (unsigned char *)line;
    while (*p) {
        unsigned c = *p++;
        if (c >= 32 && c < 127) {
            *line++ = c;
            continue;
        }
        int i = 0;
        while (i < HELP_COUNT && ((unsigned char)HELP_LETTERS[2*i] != c ||
               (unsigned char)HELP_LETTERS[2*i+1] != *p)) ++i;
        if (i == HELP_COUNT) return false;
        ++p;
        *line++ = HELP_FIRST + i;
    }
    *line = 0;
    return true;
}

static bool help_read_line(HelpReader *r, char *line, size_t cap) {
    size_t n = 0;
    for (;;) {
        if (r->offset == r->length) {
            r->offset = 0;
            if (f_read(&r->file, r->buf, sizeof r->buf, &r->length) != FR_OK) return false;
            if (!r->length) {
                if (!n) return false;
                break;
            }
        }
        unsigned char c = r->buf[r->offset++];
        if (c == '\n') break;
        if (!c || n + 1 >= cap) return false;
        line[n++] = c;
    }
    if (n && line[n-1] == '\r') --n;
    line[n] = 0;
    return true;
}

static bool help_topic(HelpReader *r, HelpPack *pack, int topic, const char *const *source) {
    static const char *const sections[] = {
        "[prompt]", "[files]", "[editor]", "[lua]", "[draw]", "[power]"
    };
    char line[160];
    if (!help_read_line(r, line, sizeof line) || strcmp(line, HELP_HEADER)) return false;
    do {
        if (!help_read_line(r, line, sizeof line)) return false;
    } while (strcmp(line, sections[topic]));

    // This format is a translation. Reuse styling, disabled keys and dynamic
    // values from the original, and keep code examples byte-for-byte intact.
    size_t used = 0;
    int n = 0;
    while (source[n]) {
        if (n >= 64 || !help_read_line(r, line, sizeof line) ||
            !help_decode(line) || *line == '[') return false;
        char marker = source[n][0];
        if ((!marker) != (!*line) || (marker == '>' && strcmp(line, source[n])) ||
            (marker == '@' && strcmp(line, "@")) || (marker == '#' && *line != '#')) return false;
        const char *text = line + (marker == '#' || marker == '>' || marker == '@');
        size_t len = strlen(text) + 1;
        if (used + 1 + len > sizeof pack->text) return false;
        pack->lines[n++] = pack->text + used;
        pack->text[used++] = marker;
        memcpy(pack->text + used, text, len);
        used += len;
    }
    pack->lines[n] = NULL;
    return help_read_line(r, line, sizeof line) && !strcmp(line, "[/]");
}

static HelpPack *help_load(HelpPack *pack, int topic, const char *const *source) {
    HelpReader r;
    r.offset = r.length = 0;
    if (f_open(&r.file, HELP_PATH, FA_READ) == FR_OK) {
        if (!pack && f_size(&r.file) <= 32768) pack = malloc(sizeof *pack);
        if (pack && (f_size(&r.file) > 32768 || !help_topic(&r, pack, topic, source)))
            pack->lines[0] = NULL;  // Keep the other tabs available.
        if (f_close(&r.file) == FR_OK) return pack;
    }
    free(pack);
    return NULL;
}

// Messages are separate from the current F1 page. Only French sessions
// need this cache. File operations, idle callbacks and shutdown displays
// must never open the SD card to look up a message.
#include "help/messages.inc"
enum { UI_COUNT = sizeof ui_keys / sizeof ui_keys[0] };
typedef struct {
    uint16_t offset[UI_COUNT];
    char text[3456];
} Messages;
static Messages *messages;

static bool translated_text(const char *text) {
    uintptr_t p = (uintptr_t)text;
    return messages && p >= (uintptr_t)messages->text &&
           p - (uintptr_t)messages->text < sizeof messages->text;
}

static bool read_messages(HelpReader *r, Messages *dst) {
    char line[160];
    if (!help_read_line(r, line, sizeof line) || strcmp(line, HELP_HEADER)) return false;
    do {
        if (!help_read_line(r, line, sizeof line)) return false;
    } while (strcmp(line, "[messages]"));

    size_t used = 0;
    for (unsigned i = 0; i < UI_COUNT; i++) {
        if (!help_read_line(r, line, sizeof line)) return false;
        char *value = strchr(line, '|');
        if (!value) return false;
        *value++ = 0;
        if (strcmp(line, ui_keys[i].key) || !*value || !help_decode(value) ||
            strpbrk(value, "%|")) return false;
        size_t n = strlen(value);
        if (n > ui_keys[i].width || used + n + 1 > sizeof dst->text) return false;
        dst->offset[i] = used;
        memcpy(dst->text + used, value, n + 1);
        used += n + 1;
    }
    return help_read_line(r, line, sizeof line) && !strcmp(line, "[/]");
}

void ui_load(void) {
    // At startup and after closing F1. No previous lookup remains in use.
    Messages *old = messages;
    messages = NULL;
    free(old);
    if (session_help_english()) return;
    HelpReader r;
    r.offset = r.length = 0;
    if (f_open(&r.file, HELP_PATH, FA_READ) != FR_OK) return;
    Messages *next = f_size(&r.file) <= 32768 ? malloc(sizeof *next) : NULL;
    bool ok = next && read_messages(&r, next);
    if (f_close(&r.file) == FR_OK && ok) messages = next;
    else free(next);
}

const char *ui_text(const char *english) {
    if (messages) {
        unsigned lo = 0, hi = UI_COUNT;
        while (lo < hi) {
            unsigned i = (lo + hi) / 2;
            int order = strcmp(english, ui_keys[i].key);
            if (!order) return messages->text + messages->offset[i];
            if (order < 0) hi = i;
            else lo = i + 1;
        }
    }
    return english;
}

bool ui_available(void) {
    return messages != NULL;
}

void ui_view(bool on) {
    term_ui_active = on && messages;
}

void ui_puts(const char *message) {
    bool restore = term_ui_active;
    ui_view(true);
    puts(ui_text(message));
    term_ui_active = restore;
}
