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
    if (!help_read_line(r, line, sizeof line) || strcmp(line, "PicoLua help 1 fr")) return false;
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
    if (f_open(&r.file, "B:/PicoLua/i18n.fr.txt", FA_READ) == FR_OK) {
        if (!pack && f_size(&r.file) <= 32768) pack = malloc(sizeof *pack);
        if (pack && (f_size(&r.file) > 32768 || !help_topic(&r, pack, topic, source)))
            pack->lines[0] = NULL;  // Keep the other tabs available.
        if (f_close(&r.file) == FR_OK) return pack;
    }
    free(pack);
    return NULL;
}
