/*** includes ***/

#define _DEFAULT_SOURCE
#define _BSD_SOURCE
#define _GNU_SOURCE

#include "kilo.h"
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <time.h>
#include "keyboard.h"
#include "term.h"
#include "lcd.h"
#include "fs.h"
#ifdef PC_STORAGE
#include "volume.h"
#else
extern bool pc_internal(const char *);
extern FRESULT pc_replace(const char *,const char *);
#endif
#include "browser.h"
#include "ui.h"
#include "sound.h"
#include "corelua.h"
#include "../uzlib/src/uzlib.h"

/*** defines ***/

#define KILO_VERSION "0.2-PicoLua"
#define KILO_TAB_STOP 2
#define KILO_ROW_STEP 256
#define KILO_SCRATCH_STEP 64
#define KILO_OUT_SIZE 512

#define STATUS_NOMEM   "\x1b[7;91m!! Out of memory !!\x1b[m F2 Save  Esc Quit"
#define STATUS_DEFAULT "\x1b[7mF1\x1b[27m Help \x1b[7mF2\x1b[27m Save \x1b[7mF3\x1b[27m Find \x1b[7mF4\x1b[27m Mark \x1b[7mF5\x1b[27m Run \x1b[7mEsc\x1b[27m Quit"
#define STATUS_COMPACT "F1Help F2Save F3Find F4Mark F5Run Esc"
#define STATUS_SHORT "F1Help F2Save Esc"
#define STATUS_MARK    "Mark Mode \x1b[7m^X\x1b[27m Cut \x1b[7m^C\x1b[27m Copy \x1b[7m^V\x1b[27m Paste \x1b[7mESC\x1b[27m Leave"
#define SAVE_SUFFIX ".~tmp"

enum editorKey {
	KEY_NULL = 0,       /* NULL */
	CTRL_C = 3,         /* Ctrl-c */
	CTRL_D = 4,         /* Ctrl-d */
	CTRL_F = 6,         /* Ctrl-f */
	CTRL_H = 8,         /* Ctrl-h */
	TAB = 9,            /* Tab */
	CTRL_L = 12,        /* Ctrl+l */
	ENTER = 13,         /* Enter */
	CTRL_Q = 17,        /* Ctrl-q */
	CTRL_S = 19,        /* Ctrl-s */
	CTRL_U = 21,        /* Ctrl-u */
	CTRL_V = 22,        /* Ctrl-v */
	CTRL_X = 23,        /* Ctrl-x */
	ESC = 27,           /* Escape */
	BACKSPACE =  127,   /* Backspace */

	ARROW_LEFT = 1000,
	ARROW_RIGHT,
	ARROW_UP,
	ARROW_DOWN,
	DEL_KEY,
	HOME_KEY,
	END_KEY,
	PAGE_UP,
	PAGE_DOWN,
	CTRL_TAB,
	SHIFT_ARROW_LEFT,
	SHIFT_ARROW_RIGHT,
};

enum editorHighlight {
	HL_NORMAL = 0,
	HL_COMMENT,
	HL_MLCOMMENT,
	HL_KEYWORD1,
	HL_KEYWORD2,
	HL_STRING,
	HL_NUMBER,
	HL_CONSTANT,
	HL_OPERATOR,
	HL_MATCH
};

enum editorMode {
	MODE_INSERT,
	MODE_MARK
};

#define HL_HIGHLIGHT_NUMBERS (1<<0)
#define HL_HIGHLIGHT_STRINGS (1<<1)
#define HL_LUA (1<<2)

/*** data ***/

struct editorSyntax {
	char *filetype;
	char **filematch;
	char **keywords;
	char *singleline_comment_start;
	char *multiline_comment_start;
	char *multiline_comment_end;
	int flags;
};

// a row holds its text and nothing else, since three copies of every line did not fit a 40 KB file in the heap
typedef struct erow {
	char *chars;
	unsigned size : 31;
	unsigned hl_open_comment : 1;
} erow;

// Remember which F5 copy belongs to this editing session.
struct recovery {
	char path[sizeof("/~f5-99.lua")];
	int revision;
	unsigned mount;
	uint32_t cluster, size, crc;
};

struct editorConfig {
	int cx, cy, want_rx;
	int markx, marky;
	int rx;
	int rowoff;
	int coloff;
	int screenrows;
	int screencols;
	int numrows;
	int rowcap;
	erow *row;
	char *render;
	unsigned char *hl;
	int rsize;
	int rcap;
	int match_row, match_rx, match_len;
	bool nomem;
	int numclipboard;
	erow *clipboard;
	int dirty;
	struct recovery draft;
	char *filename;
	bool has_file; // Only replace a file we have opened or saved.
	char statusmsg[128];
	enum { BAR_KEYS, BAR_INFO, BAR_ERROR, BAR_QUIT, BAR_INPUT } bar;
    uint32_t bar_start, bar_ms;
    unsigned quit_epoch, quit_seconds;
    bool refresh_bar, discard_blocked;
	struct editorSyntax *syntax;
	enum editorMode mode;
	bool redraw_rows;
	bool linenums;
};

struct editorConfig E;

static lua_State *L_state;

// Lua's heap is this heap, so its garbage is given back before an allocation is called failed
static void *kilo_realloc(void *p, size_t size) {
	void *q = realloc(p, size);
	if (!q) {
		lua_gc(L_state, LUA_GCCOLLECT);
		q = realloc(p, size);
		if (!q) E.nomem = true;
	}
	return q;
}

/*** filetypes ***/

char *C_HL_extensions[] = { ".c", ".h", ".cpp", NULL };
char *C_HL_keywords[] = {
	"switch", "if", "while", "for", "break", "continue", "return", "else",
	"struct", "union", "typedef", "static", "enum", "class", "case",

	"int|", "long|", "double|", "float|", "char|", "unsigned|", "signed|",
	"void|", NULL
};

char *Lua_HL_extensions[] = { ".lua", NULL };
char *Lua_HL_keywords[] = {
	/* Keywords */
	"and","break","do","else","elseif","end",
	"false","for","function","goto","if","in",
	"local","nil","not","or","repeat","return",
	"then","true","until","while",

	/* Libs (ending with pipe) will be marked as HL_KEYWORD2 */
	"math|","table|","string|","term|","draw|","keys|","sys|","fs|",
	"colors|","sound|","wifi|","socket|",NULL
};

struct editorSyntax HLDB[] = {
	{
		"c",
		C_HL_extensions,
		C_HL_keywords,
		"//", "/*", "*/",
		HL_HIGHLIGHT_NUMBERS | HL_HIGHLIGHT_STRINGS
	},
	{
		"lua",
		Lua_HL_extensions,
		Lua_HL_keywords,
		"--", "--[[", "]]",
		HL_HIGHLIGHT_NUMBERS | HL_HIGHLIGHT_STRINGS | HL_LUA
	},
};

#define HLDB_ENTRIES (sizeof(HLDB) / sizeof(HLDB[0]))

/*** prototypes ***/

void editorSetStatusMessage(const char *fmt, ...);
static void editorNotice(unsigned ms, const char *fmt, ...);
static void editorKeys(void);
void editorRefreshScreen();
char *editorPrompt(const char *prompt, const char *hint, void (*callback)(char *, int));
void editorEnterExitMark();

/*** terminal ***/

void die(const char *s) {
	write(STDOUT_FILENO, "\x1b[2J", 4);
	write(STDOUT_FILENO, "\x1b[H", 3);

	perror(s);
	exit(1);
}

int editorReadKey() {
	while(true) { // if we didn't return anything useful, do again
		input_event_t event = keyboard_wait_ex(true, true);
		
		if (event.modifiers & MOD_CONTROL) {
			switch(event.code) {
				case KEY_c:
					return CTRL_C;
				case KEY_d:
					return CTRL_D;
				case KEY_f:
					return CTRL_F;
				case KEY_h:
					return CTRL_H;
				case KEY_l:
					return CTRL_L;
				case KEY_q:
					return CTRL_Q;
				case KEY_s:
					return CTRL_S;
				case KEY_u:
					return CTRL_U;
				case KEY_v:
					return CTRL_V;
				case KEY_x:
					return CTRL_X;
				case KEY_TAB:
					return CTRL_TAB;
			}
		} else {
			switch(event.code) {
				case KEY_TAB:
					return TAB;
				case KEY_ENTER:
					return ENTER;
				case KEY_BACKSPACE:
					return BACKSPACE;
				case KEY_ESC:
					return ESC;
				case KEY_DELETE:
					return DEL_KEY;
				case KEY_PAGEUP:
					return PAGE_UP;
				case KEY_PAGEDOWN:
					return PAGE_DOWN;
				case KEY_UP:
				return ARROW_UP;
				case KEY_DOWN:
				return ARROW_DOWN;
				case KEY_RIGHT:
					if (event.modifiers & MOD_SHIFT) return SHIFT_ARROW_RIGHT;
					return ARROW_RIGHT;
				case KEY_LEFT:
					if (event.modifiers & MOD_SHIFT) return SHIFT_ARROW_LEFT;
					return ARROW_LEFT;
				case KEY_HOME:
					return HOME_KEY;
				case KEY_END:
					return END_KEY;
				case KEY_F1:
				case KEY_F2:
				case KEY_F3:
				case KEY_F4:
				case KEY_F5:
					return event.code;
				default:
					if(isprint(event.code))
						return event.code;
			}
		}
	}
	return KEY_NULL; // shouldn't reach
}

int getCursorPosition(int *rows, int *cols) {
	*cols = term_get_x();
	*rows = term_get_y();
	return 0;
}

int getWindowSize(int *rows, int *cols) {
	*cols = term_get_width();
	*rows = term_get_height();
	return 0;
}

/*** syntax highlighting ***/

int is_separator(int c) {
	return isspace(c) || c == '\0' || strchr(",.()+-/*=~%<>[];", c) != NULL;
}

// with no room to grow, the length already held is given and the row is shown cut short
static int editorScratch(int need) {
	if (need > E.rcap) {
		int cap = (need + KILO_SCRATCH_STEP - 1) / KILO_SCRATCH_STEP * KILO_SCRATCH_STEP;
		char *render = kilo_realloc(E.render, cap + 1);
		if (render) E.render = render;
		unsigned char *hl = render ? kilo_realloc(E.hl, cap) : NULL;
		if (hl) {
			E.hl = hl;
			E.rcap = cap;
		}
	}
	return need < E.rcap ? need : E.rcap;
}

void editorRenderRow(erow *row) {
	int tabs = 0;
	int j;
	for (j = 0; j < row->size; j++)
		if (row->chars[j] == '\t') tabs++;

	int cap = editorScratch(row->size + tabs*(KILO_TAB_STOP - 1));

	int idx = 0;
	for (j = 0; j < row->size && idx < cap; j++) {
		if (row->chars[j] == '\t') {
			E.render[idx++] = ' ';
			while (idx % KILO_TAB_STOP != 0 && idx < cap) E.render[idx++] = ' ';
		} else {
			E.render[idx++] = row->chars[j];
		}
	}
	E.render[idx] = '\0';
	E.rsize = idx;
}

// Lua has no special spelling for constants. Recognise the firmware's named
// colours and keys only when qualified, and the usual ALL_CAPS convention.
static int luaConstantLength(int i) {
	const char *p = E.render + i;
	if (!isalpha((unsigned char)*p) && *p != '_') return 0;
	int n = 0;
	bool upper = isupper((unsigned char)*p);
	while (isalnum((unsigned char)p[n]) || p[n] == '_') {
		if (islower((unsigned char)p[n])) upper = false;
		n++;
	}
	if (upper && n > 1) return n;
	const char *list = NULL;
	if (i >= 7 && E.hl[i-7] == HL_KEYWORD2 && !memcmp(p-7, "colors.", 7))
		list = "white orange magenta lightBlue yellow lime pink gray lightGray cyan purple blue brown green red black";
	if (i >= 5 && E.hl[i-5] == HL_KEYWORD2 && !memcmp(p-5, "keys.", 5))
		list = "alt leftShift rightShift control esc left up down right backspace enter capslock pause home delete end pageUp pageDown tab";
	while (list && *list) {
		if (!strncmp(p, list, n) && (list[n] == ' ' || !list[n])) return n;
		list = strchr(list, ' ');
		if (list) list++;
	}
	return 0;
}

int editorHighlight(int in_comment) {
	memset(E.hl, HL_NORMAL, E.rsize);

	if (E.syntax == NULL) return 0;

	char **keywords = E.syntax->keywords;

	char *scs = E.syntax->singleline_comment_start;
	char *mcs = E.syntax->multiline_comment_start;
	char *mce = E.syntax->multiline_comment_end;

	int scs_len = scs ? strlen(scs) : 0;
	int mcs_len = mcs ? strlen(mcs) : 0;
	int mce_len = mce ? strlen(mce) : 0;

	int prev_sep = 1;
	int in_string = 0;
	bool lua = E.syntax->flags & HL_LUA;

	int i = 0;
	while (i < E.rsize) {
		unsigned char c = E.render[i];
		unsigned char prev_hl = (i > 0) ? E.hl[i - 1] : HL_NORMAL;

		if (mcs_len && mce_len && !in_string) {
			if (in_comment) {
				E.hl[i] = HL_MLCOMMENT;
				if (!strncmp(&E.render[i], mce, mce_len)) {
					memset(&E.hl[i], HL_MLCOMMENT, mce_len);
					i += mce_len;
					in_comment = 0;
					prev_sep = 1;
					continue;
				} else {
					i++;
					continue;
				}
			} else if (!strncmp(&E.render[i], mcs, mcs_len)) {
				memset(&E.hl[i], HL_MLCOMMENT, mcs_len);
				i += mcs_len;
				in_comment = 1;
				continue;
			}
		}

		if (scs_len && !in_string && !in_comment) {
			if (!strncmp(&E.render[i], scs, scs_len)) {
				memset(&E.hl[i], HL_COMMENT, E.rsize - i);
				break;
			}
		}

		if (E.syntax->flags & HL_HIGHLIGHT_STRINGS) {
			if (in_string) {
				E.hl[i] = HL_STRING;
				if (c == '\\' && i + 1 < E.rsize) {
					E.hl[i + 1] = HL_STRING;
					i += 2;
					continue;
				}
				if (c == in_string) in_string = 0;
				i++;
				prev_sep = 1;
				continue;
			} else {
				if (c == '"' || c == '\'') {
					in_string = c;
					E.hl[i] = HL_STRING;
					i++;
					continue;
				}
			}
		}

		if (E.syntax->flags & HL_HIGHLIGHT_NUMBERS) {
			if ((isdigit(c) && (prev_sep || prev_hl == HL_NUMBER)) ||
					(c == '.' && prev_hl == HL_NUMBER && (!lua || isdigit((unsigned char)E.render[i+1])))) {
				E.hl[i] = HL_NUMBER;
				i++;
				prev_sep = 0;
				continue;
			}
		}

		if (lua && c && strchr("+-*/%=<>~^&|#", c)) {
			E.hl[i++] = HL_OPERATOR;
			prev_sep = 1;
			continue;
		}
		if (lua && c == '.' && E.render[i+1] == '.') {
			int n = E.render[i+2] == '.' ? 3 : 2;
			memset(E.hl + i, HL_OPERATOR, n);
			i += n;
			prev_sep = 1;
			continue;
		}
		if (lua && prev_sep) {
			int n = luaConstantLength(i);
			if (n) {
				memset(E.hl + i, HL_CONSTANT, n);
				i += n;
				prev_sep = 0;
				continue;
			}
		}
		if (prev_sep) {
			int j;
			for (j = 0; keywords[j]; j++) {
				if (keywords[j][0] != c) continue;
				int klen = strlen(keywords[j]);
				int kw2 = keywords[j][klen - 1] == '|';
				if (kw2) klen--;

				if (!strncmp(&E.render[i], keywords[j], klen) &&
						is_separator((unsigned char)E.render[i + klen])) {
					memset(&E.hl[i], kw2 ? HL_KEYWORD2 : HL_KEYWORD1, klen);
					i += klen;
					break;
				}
			}
			if (keywords[j] != NULL) {
				prev_sep = 0;
				continue;
			}
		}

		prev_sep = is_separator(c);
		i++;
	}

	return in_comment;
}

void editorRenderRowAt(int at) {
	editorRenderRow(&E.row[at]);
	editorHighlight(at > 0 && E.row[at - 1].hl_open_comment);
}

// a loop and not a call per row, because a comment opened at the top of a long file changes every row below it
void editorUpdateSyntax(int at) {
	for (; at < E.numrows; at++) {
		int open = 0;
		if (E.syntax) {
			editorRenderRow(&E.row[at]);
			open = editorHighlight(at > 0 && E.row[at - 1].hl_open_comment);
		}
		if (open == E.row[at].hl_open_comment) break;
		E.row[at].hl_open_comment = open;
	}
}

void editorUpdateSyntaxAll() {
	int open = 0;
	for (int at = 0; at < E.numrows; at++) {
		if (E.syntax) {
			editorRenderRow(&E.row[at]);
			open = editorHighlight(open);
		}
		E.row[at].hl_open_comment = open;
	}
}

int editorSyntaxToColor(int hl) {
	switch (hl) {
		case HL_COMMENT:
		case HL_MLCOMMENT: return 36;
		case HL_KEYWORD1: return 93;
		case HL_KEYWORD2: return 92;
		case HL_STRING: return 95;
		case HL_NUMBER: return 91;
		case HL_CONSTANT: return 96;
		case HL_OPERATOR: return 37;
		case HL_MATCH: return 94;
		default: return 37;
	}
}

void editorSelectSyntaxHighlight() {
	E.syntax = NULL;
	if (E.filename == NULL) return;

	char *ext = strrchr(E.filename, '.');

	for (unsigned int j = 0; j < HLDB_ENTRIES; j++) {
		struct editorSyntax *s = &HLDB[j];
		unsigned int i = 0;
		while (s->filematch[i]) {
			int is_ext = (s->filematch[i][0] == '.');
			if ((is_ext && ext && !strcasecmp(ext, s->filematch[i])) ||
					(!is_ext && strstr(E.filename, s->filematch[i]))) {
				E.syntax = s;
				editorUpdateSyntaxAll();
				return;
			}
			i++;
		}
	}
}

/*** row operations ***/

int editorRowCxToRx(erow *row, int cx) {
	int rx = 0;
	int j;
	for (j = 0; j < cx; j++) {
		if (row->chars[j] == '\t')
			rx += (KILO_TAB_STOP - 1) - (rx % KILO_TAB_STOP);
		rx++;
	}
	return rx;
}

int editorRowRxToCx(erow *row, int rx) {
	int cur_rx = 0;
	int cx;
	for (cx = 0; cx < row->size; cx++) {
		if (row->chars[cx] == '\t')
			cur_rx += (KILO_TAB_STOP - 1) - (cur_rx % KILO_TAB_STOP);
		cur_rx++;

		if (cur_rx > rx) return cx;
	}
	return cx;
}

bool editorInsertRow(int at, char *s, size_t len) {
	if (at < 0 || at > E.numrows) return false;

	char *chars = kilo_realloc(NULL, len + 1);
	if (!chars) return false;

	// grown in steps, as growing by a row moves the whole table for every line of a file
	if (E.numrows == E.rowcap) {
		erow *rows = kilo_realloc(E.row, sizeof(erow) * (E.rowcap + KILO_ROW_STEP));
		if (!rows) {
			free(chars);
			return false;
		}
		E.row = rows;
		E.rowcap += KILO_ROW_STEP;
	}
	memmove(&E.row[at + 1], &E.row[at], sizeof(erow) * (E.numrows - at));

	memcpy(chars, s, len);
	chars[len] = '\0';
	E.row[at].chars = chars;
	E.row[at].size = len;
	// what the row below was coloured against, so that it is redone only if this row changes it
	E.row[at].hl_open_comment = (at > 0 && E.row[at - 1].hl_open_comment);

	E.numrows++;
	editorUpdateSyntax(at);
	E.dirty++;
	return true;
}

void editorDelRow(int at) {
	if (at < 0 || at >= E.numrows) return;
	free(E.row[at].chars);
	memmove(&E.row[at], &E.row[at + 1], sizeof(erow) * (E.numrows - at - 1));
	E.numrows--;
	editorUpdateSyntax(at);
	E.dirty++;
}

bool editorRowInsertString(erow *row, int at, char *s, size_t len) {
	if (len < 1) return true;
	if (at < 0 || at > row->size) at = row->size;
	char *chars = kilo_realloc(row->chars, row->size + len + 1);
	if (!chars) return false;
	row->chars = chars;
	memmove(&row->chars[at + len], &row->chars[at], row->size - at + 1);
	memcpy(&row->chars[at], s, len);
	row->size += len;
	row->chars[row->size] = '\0';
	editorUpdateSyntax(row - E.row);
	E.dirty++;
	return true;
}

bool editorRowInsertChar(erow *row, int at, int c) {
	if (at < 0 || at > row->size) at = row->size;
	char *chars = kilo_realloc(row->chars, row->size + 2);
	if (!chars) return false;
	row->chars = chars;
	memmove(&row->chars[at + 1], &row->chars[at], row->size - at + 1);
	row->size++;
	row->chars[at] = c;
	editorUpdateSyntax(row - E.row);
	E.dirty++;
	return true;
}

bool editorRowAppendString(erow *row, char *s, size_t len) {
	return editorRowInsertString(row, row->size, s, len);
}

void editorRowDelChar(erow *row, int at) {
	if (at < 0 || at >= row->size) return;
	memmove(&row->chars[at], &row->chars[at + 1], row->size - at);
	row->size--;
	editorUpdateSyntax(row - E.row);
	E.dirty++;
}

bool editorCopyRow(erow* source, int idx, int at, int len) {
	erow* dest = &E.clipboard[idx];
	dest->chars = kilo_realloc(NULL, len + 1);
	if (!dest->chars) return false;
	dest->size = len;
	memcpy(dest->chars, &source->chars[at], len);
	dest->chars[len] = '\0';
	dest->hl_open_comment = 0;
	return true;
}

void editorFreeClipboard() {
	for (int i = 0; i < E.numclipboard; ++i) free(E.clipboard[i].chars);
	free(E.clipboard);
	E.clipboard = NULL;
	E.numclipboard = 0;
}

/*** editor operations ***/

void editorOrderMarkPos(int* m1x, int* m1y, int* m2x, int* m2y) {
	if (E.mode == MODE_MARK) {
		if (E.cy < E.marky || (E.cx < E.markx && E.cy == E.marky)) {
			*m1x = E.cx;
			*m1y = E.cy;
			*m2x = E.markx;
			*m2y = E.marky;
		} else {
			*m1x = E.markx;
			*m1y = E.marky;
			*m2x = E.cx;
			*m2y = E.cy;
		}
		// the cursor can stand on the line after the last, which has no row
		if (*m2y >= E.numrows && E.numrows > 0) {
			*m2y = E.numrows - 1;
			*m2x = E.row[*m2y].size;
		}
	}
}

void editorInsertChar(int c) {
	if (E.cy == E.numrows) {
		if (!editorInsertRow(E.numrows, "", 0)) return;
	}
	if (!editorRowInsertChar(&E.row[E.cy], E.cx, c)) return;
	E.cx++;
	E.redraw_rows = true;
}

bool editorInsertNewline(bool tabs) {
	int new_x = 0;
	if (E.cx == 0) {
		if (!editorInsertRow(E.cy, "", 0)) return false;
	} else {
		erow *row = &E.row[E.cy];
		// count tab indentation in current row
		int num_tabs = 0;
		while (*&row->chars[num_tabs] == '\t') num_tabs++;
		if (!editorInsertRow(E.cy + 1, &row->chars[E.cx], row->size - E.cx)) return false;
		// add tabs to new row
		if (tabs) {
			while (new_x < num_tabs && editorRowInsertChar(&E.row[E.cy+1], 0, '\t')) new_x++;
		}
		row = &E.row[E.cy];
		row->size = E.cx;
		row->chars[row->size] = '\0';
		editorUpdateSyntax(E.cy);
	}
	E.cy++;
	E.cx = new_x;
	E.redraw_rows = true;
	return true;
}

void editorInsertClipboard() {
	if (E.numclipboard < 1) return;

	for (int y = 0; y < E.numclipboard; y++) {
		if (y > 0 && !editorInsertNewline(false)) break;
		if (E.cy == E.numrows && !editorInsertRow(E.numrows, "", 0)) break;
		if (!editorRowInsertString(&E.row[E.cy], E.cx, E.clipboard[y].chars, E.clipboard[y].size)) break;
		E.cx += E.clipboard[y].size;
	}

	E.redraw_rows = true;
}

bool editorCopyMark() {
	if (E.mode != MODE_MARK) return false;
	if (E.cy == E.marky && E.cx == E.markx) return false; // make sure mark is not empty

	int m1x, m1y, m2x, m2y;
	editorOrderMarkPos(&m1x, &m1y, &m2x, &m2y);

	editorFreeClipboard();

	E.clipboard = kilo_realloc(NULL, sizeof(erow) * (m2y - m1y + 1));
	if (!E.clipboard) return false;

	for (int y = m1y; y <= m2y; y++) {
		int from = (y == m1y) ? m1x : 0;
		int to = (y == m2y) ? m2x : (int)E.row[y].size;
		if (!editorCopyRow(&E.row[y], y - m1y, from, to - from)) {
			editorFreeClipboard();
			return false;
		}
		E.numclipboard++;
	}
	return true;
}

void editorDelChar() {
	if (E.cy == E.numrows) return;
	if (E.cx == 0 && E.cy == 0) return;

	erow *row = &E.row[E.cy];
	if (E.cx > 0) {
		editorRowDelChar(row, E.cx - 1);
		E.cx--;
	} else {
		int cx = E.row[E.cy - 1].size;
		if (!editorRowAppendString(&E.row[E.cy - 1], row->chars, row->size)) return;
		E.cx = cx;
		editorDelRow(E.cy);
		E.cy--;
	}

	E.want_rx = editorRowCxToRx(&E.row[E.cy], E.cx);
	E.redraw_rows = true;
}

void editorDelMark() {
	if (E.mode != MODE_MARK) return;
	if (E.cy == E.marky && E.cx == E.markx) return; // make sure mark is not empty

	int m1x, m1y, m2x, m2y, tail_len, y;

	editorOrderMarkPos(&m1x, &m1y, &m2x, &m2y);

	// pick up what's right of mark
	tail_len = E.row[m2y].size - m2x;

	if (m2y == m1y) { // selection is in the same row
		// put it in what's left of mark
		memmove(&E.row[m1y].chars[m1x], &E.row[m2y].chars[m2x], tail_len);
		E.row[m1y].size -= m2x - m1x;
		E.row[m1y].chars[E.row[m1y].size] = '\0';
		editorUpdateSyntax(m1y);
		E.dirty++;
	} else { // multiple rows
		// nothing is cut until the joined row has its room, so a failure leaves the text whole
		char *chars = kilo_realloc(E.row[m1y].chars, m1x + tail_len + 1);
		if (!chars) return;
		memcpy(&chars[m1x], &E.row[m2y].chars[m2x], tail_len);
		chars[m1x + tail_len] = '\0';
		E.row[m1y].chars = chars;
		E.row[m1y].size = m1x + tail_len;
		editorUpdateSyntax(m1y);

		// delete everything that was inbetween
		for (y = 0; y < m2y - m1y; y++) {
			editorDelRow(m1y + 1);
		}
	}

	E.cx = m1x;
	E.cy = m1y;
	E.want_rx = editorRowCxToRx(&E.row[E.cy], E.cx);

	editorEnterExitMark();
}

void editorIndentMark(int tab) {
	int m1x, m1y, m2x, m2y, y;
	editorOrderMarkPos(&m1x, &m1y, &m2x, &m2y);

	for (y = m1y; y <= m2y && y < E.numrows; y++) {
		if (tab == TAB) {
			if (!editorRowInsertChar(&E.row[y], 0, '\t')) break;
			if (y == E.cy) E.cx++;
			if (y == E.marky) E.markx++;
		} else if (tab == CTRL_TAB) {
			if (E.row[y].chars[0] == '\t') {
				if (y == E.cy && E.cx > 0) E.cx--;
				if (y == E.marky && E.markx > 0) E.markx--;
				editorRowDelChar(&E.row[y], 0);
			}
		}
	}

	E.redraw_rows = true;
}

/*** file i/o ***/

#include "editor_session.inc"

const char *editorOpen(const char *filename) {
	FIL fp;
	FRESULT res;

	E.dirty = 0;
	free(E.filename);
	size_t fnlen = strlen(filename)+1;
	E.filename = kilo_realloc(NULL, fnlen);
	if (!E.filename) return "not enough memory";
	memcpy(E.filename,filename,fnlen);

	editorSelectSyntaxHighlight();

	if (fs_exists(filename)) { // if it doesn't exist we're just starting a new file
		res = f_open(&fp, filename, FA_READ);
		if (res != FR_OK) return fs_error_strings[res];

		char *line = NULL;
		UINT len;
		while(!f_eof(&fp)) {
			// a file cut short here would replace the whole one at the next save
			res = fs_readline(&fp, &line, &len);
			if (res == FR_OK && !editorInsertRow(E.numrows,line,len)) res = FR_NOT_ENOUGH_CORE;
			if (res != FR_OK || E.nomem) break;
		}
		free(line);
		f_close(&fp);
		E.dirty = 0;
		if (res == FR_NOT_ENOUGH_CORE || E.nomem) return "not enough memory";
		if (res != FR_OK) return fs_error_strings[res];
		E.has_file = true;
		if (!fingerprint(filename,&original_crc)) return "Cannot verify file";
		fm_remember(filename);
	}
	return NULL;
}

static bool editorWriteFile(const char *filename, struct recovery *draft, bool replace) {
	int len = 0;
	UINT wlen;

	FIL fp;
	FRESULT res;

	// written beside the file and renamed over it, so that a save that fails partway leaves the old file whole
	char beside[FF_MAX_LFN + 1 + sizeof(SAVE_SUFFIX)];
	// Never truncate the original or a recovery file left by an interrupted save.
	int n = snprintf(beside, sizeof(beside), "%s" SAVE_SUFFIX, filename);
	if (n < 0 || n >= (int)sizeof(beside)) {
		editorSetStatusMessage("%s", ui_text("Can't save! Path too long"));
		return false;
	}
	const char *target = beside;
	res = f_open(&fp, target, FA_CREATE_NEW|FA_READ|FA_WRITE);
	if (res == FR_EXIST) {
		editorSetStatusMessage("%s %.80s", ui_text("Check previous save in"), target);
		return false;
	}
	if (res != FR_OK) {
		editorSetStatusMessage("%s: %s", ui_text("Can't save! I/O error"), ui_text(fs_error_strings[res]));
		return false;
	}

	bool full = false;
	for (int j = 0; j < E.numrows && res == FR_OK && !full; j++) {
		erow *row = &E.row[j];
		// the newline goes out in place of the terminator, as one buffer of the whole file may not be had
		row->chars[row->size] = '\n';
		if (draft) draft->crc = uzlib_crc32(row->chars, row->size + 1, draft->crc);
		res = f_write(&fp, row->chars, row->size + 1, &wlen);
		row->chars[row->size] = '\0';
		len += wlen;
		full = (wlen != row->size + 1);
	}

	if (draft) {
		draft->mount = fp.obj.id;
		draft->cluster = fp.obj.sclust;
		draft->size = len;
	}
	FRESULT closed = f_close(&fp);
	if (res == FR_OK) res = closed;

	if (res == FR_OK && !full) {
		// FatFs refuses to rename over a file that appeared during the first save.
		bool replacing = replace && pc_internal(filename);
        if (replacing) res = pc_replace(target,filename);
        else if (replace) res = f_unlink(filename);
		if (!replacing && (res == FR_OK || res == FR_NO_FILE)) {
			res = f_rename(target, filename);
			if (res != FR_OK) {
				// the copy beside is now the only one on the card, so it is kept and named
				editorSetStatusMessage("%s %.80s", ui_text("Can't rename! Text is in"), target);
				return false;
			}
		}
	}
	if (closed == FR_OK && (res != FR_OK || full)) f_unlink(target);
	if (res != FR_OK) {
		editorSetStatusMessage("%s: %s", ui_text("Can't save! I/O error"), ui_text(fs_error_strings[res]));
		return false;
	}
	if (full) {
		editorSetStatusMessage("%s", ui_text("Can't save! Card is full"));
		return false;
	}
	editorNotice(1500, "%d %s %c:", len, ui_text("bytes written to"), pc_internal(filename) ? 'A' : 'B');
	return true;
}

// A running script can change the file, and the card can be swapped.
static bool editorOwnsDraft(void) {
	FIL fp;
	if (!E.draft.path[0] || f_open(&fp, E.draft.path, FA_READ) != FR_OK) return false;
	bool same = fp.obj.id == E.draft.mount && fp.obj.sclust == E.draft.cluster
		&& f_size(&fp) == E.draft.size;
	uint32_t crc = UINT32_MAX;
	while (same && !f_eof(&fp)) {
		char block[256];
		UINT n;
		same = f_read(&fp, block, sizeof(block), &n) == FR_OK && n != 0;
		if (same) crc = uzlib_crc32(block, n, crc);
	}
	return f_close(&fp) == FR_OK && same && crc == E.draft.crc;
}

static void editorDiscardDraft(void) {
	if (editorOwnsDraft()) f_unlink(E.draft.path);
	E.draft = (struct recovery){0};
}

static bool editorKeepDraft(void) {
	if (E.draft.revision == E.dirty && editorOwnsDraft()) return true;

	// Leave room for a file opened by name but not yet saved.
	const char *base = E.filename ? E.filename : "";
	for (const char *p = base; *p; p++)
		if (*p == '/' || *p == '\\' || *p == ':') base = p + 1;

	struct recovery next = {.revision = E.dirty, .crc = UINT32_MAX};
	for (int i = 1; i <= 99; i++) {
		snprintf(next.path, sizeof(next.path), "/~f5-%02d.lua", i);
		if (!strncasecmp(base, next.path + 1, strlen(next.path) - 1)) continue;
		FRESULT res = f_stat(next.path, NULL);
		if (res == FR_OK) continue;
		if (res != FR_NO_FILE) return false;
		char beside[sizeof(next.path) + sizeof(SAVE_SUFFIX)];
		snprintf(beside, sizeof(beside), "%s" SAVE_SUFFIX, next.path);
		if (fs_exists(beside)) continue;

		// Publish a complete new copy before removing the previous one.
		if (!editorWriteFile(next.path, &next, false)) return false;
		if (strcmp(E.draft.path, next.path)) editorDiscardDraft();
		E.draft = next;
		return true;
	}
	return false;
}

// Save As always requires a free name. Keep the current binding and the
// recovery point until the new file exists and has passed read-back.
static void saveDocument(bool as) {
    if (!as && E.filename && E.has_file) {
        uint32_t current;
        if (!fingerprint(E.filename,&current) || current!=original_crc) {
            E.has_file=false;
            editorSetStatusMessage("%s", ui_text("File changed. Use F2 to save as."));
            free(E.filename); E.filename=NULL;
            return;
        }
    }
    bool prompt = as || !E.filename;
    char *filename = prompt ? editorPrompt("Save as", "ESC to cancel", NULL) : E.filename;
    if (!filename) {
        editorNotice(1500, "%s", ui_text("Save aborted"));
        return;
    }
    bool replace = !as && E.has_file;
    if (!replace && fs_exists(filename)) {
        free(filename);
        if (!prompt) E.filename=NULL;
        editorSetStatusMessage("%s", ui_text(as ? "Name taken. Ctrl+S: choose another" :
                                          "Name taken. F2: choose another name"));
        return;
    }
    if (!editorWriteFile(filename, NULL, replace)) {
        if (prompt) free(filename);
        else if (!E.has_file && !pc_internal(filename)) {
            free(E.filename); E.filename=NULL;
            editorSetStatusMessage("%s", ui_text("Check SD. F2: save as A:/name"));
        }
        return;
    }
    uint32_t verified;
    if (!fingerprint(filename,&verified)) {
        if (prompt) free(filename);
        editorSetStatusMessage("%s", ui_text("Check the saved file"));
        return;
    }
    if (prompt) {
        free(E.filename);
        E.filename=filename;
        editorSelectSyntaxHighlight();
    }
    editorDiscardDraft();
    E.has_file=true;
    original_crc=verified;
    if (!session_clear()) { editorSetStatusMessage("%s", ui_text("Saved. Draft still present.")); return; }
    observed=last_edit=0;
    draft_warning=warned=false;
    E.dirty = 0;
	fm_remember(E.filename);
}

/*** find ***/

void editorFindCallback(char *query, int key) {
	static int last_match = -1;
	static int direction = 1;

	E.match_row = -1;

	if (key == '\r' || key == '\x1b') {
		last_match = -1;
		direction = 1;
		return;
	} else if (key == ARROW_RIGHT || key == ARROW_DOWN) {
		direction = 1;
	} else if (key == ARROW_LEFT || key == ARROW_UP) {
		direction = -1;
	} else {
		last_match = -1;
		direction = 1;
	}

	if (last_match == -1) direction = 1;
	int current = last_match;
	int i;
	for (i = 0; i < E.numrows; i++) {
		current += direction;
		if (current == -1) current = E.numrows - 1;
		else if (current == E.numrows) current = 0;

		erow *row = &E.row[current];
		editorRenderRow(row);
		char *match = strstr(E.render, query);
		if (match) {
			last_match = current;
			E.cy = current;
			E.cx = editorRowRxToCx(row, match - E.render);
			E.rowoff = E.numrows;

			E.match_row = current;
			E.match_rx = match - E.render;
			E.match_len = strlen(query);
			break;
		}
	}
	E.redraw_rows = true;
}

void editorFind() {
	int saved_cx = E.cx;
	int saved_cy = E.cy;
	int saved_coloff = E.coloff;
	int saved_rowoff = E.rowoff;

	char *query = editorPrompt("Search", "Use ESC/Arrows/Enter",
														 editorFindCallback);

	if (query) {
		free(query);
	} else {
		E.cx = saved_cx;
		E.cy = saved_cy;
		E.coloff = saved_coloff;
		E.rowoff = saved_rowoff;
	}
	E.redraw_rows = true;
}

/*** append buffer ***/

// a fixed size sent on as it fills, so that the screen can still be drawn when the heap is spent
struct abuf {
	int len;
	char b[KILO_OUT_SIZE];
};

void abFlush(struct abuf *ab) {
	if (ab->len) write(STDOUT_FILENO, ab->b, ab->len);
	ab->len = 0;
}

void abAppend(struct abuf *ab, const char *s, int len) {
	while (len > 0) {
		if (ab->len == KILO_OUT_SIZE) abFlush(ab);
		int n = KILO_OUT_SIZE - ab->len;
		if (n > len) n = len;
		memcpy(&ab->b[ab->len], s, n);
		ab->len += n;
		s += n;
		len -= n;
	}
}

/*** output ***/

int editorScroll() {
	int old_rowoff = E.rowoff;
	int old_coloff = E.coloff;

	E.rx = 0;
	if (E.cy < E.numrows) {
		E.rx = editorRowCxToRx(&E.row[E.cy], E.cx);
	}

	if (E.cy < E.rowoff) {
		E.rowoff = E.cy;
	}
	if (E.cy >= E.rowoff + E.screenrows) {
		E.rowoff = E.cy - E.screenrows + 1;
	}

	// line number margin, measures longest number width possible on screen
	int margin = 0;
	int longest = (E.screenrows + E.rowoff > E.numrows ? E.numrows : E.screenrows + E.rowoff);
	if (E.linenums) margin = snprintf(NULL, 0, "%d", longest) + 1;
	int screencols = E.screencols - margin;

	if (E.rx < E.coloff) {
		E.coloff = E.rx;
	}
	if (E.rx >= E.coloff + screencols) {
		E.coloff = E.rx - screencols + 1;
	}

	if (E.rowoff != old_rowoff || E.coloff != old_coloff) E.redraw_rows = true;

	return margin;
}

void editorDrawRows(struct abuf *ab, int margin) {
	int y;
	int m1x, m1y, m2x, m2y, rowmx, in_mark = 0;
	editorOrderMarkPos(&m1x, &m1y, &m2x, &m2y);

	// shorten screencols by margin
	int screencols = E.screencols - margin;

	for (y = 0; y < E.screenrows; y++) {
		if (E.redraw_rows) {
			int filerow = y + E.rowoff;
			if (filerow >= E.numrows) {
				int padding = margin;
				while (padding--) abAppend(ab, " ", 1);
				if (E.numrows == 0 && y == E.screenrows / 3) {
					char welcome[80];
					int welcomelen = snprintf(welcome, sizeof(welcome),
						"Kilo editor -- version %s", KILO_VERSION);
					if (welcomelen > screencols) welcomelen = screencols;
					padding = (screencols - welcomelen) / 2;
					if (padding) {
						abAppend(ab, "~", 1);
						padding--;
					}
					while (padding--) abAppend(ab, " ", 1);
					abAppend(ab, welcome, welcomelen);
				} else {
					abAppend(ab, "~", 1);
				}
			} else {
				editorRenderRowAt(filerow);
				if (filerow == E.match_row) {
					for (int k = E.match_rx; k < E.match_rx + E.match_len && k < E.rsize; k++) E.hl[k] = HL_MATCH;
				}
				int len = E.rsize - E.coloff;
				if (len < 0) len = 0;
				if (len > screencols) len = screencols;
				char *c = &E.render[E.coloff];
				unsigned char *hl = &E.hl[E.coloff];
				int current_color = -1;
				int j;
				if (E.linenums) {
					char linenumbuf[32];
					int linenumlen = snprintf(linenumbuf, sizeof(linenumbuf), "\x1b[90m%*d \x1b[39m", margin-1, filerow+1);
					abAppend(ab, linenumbuf, linenumlen);
				}
				if (E.mode == MODE_MARK) {
					if (m1y < filerow && m2y > filerow) in_mark = 1;
					if (in_mark == 1) abAppend(ab, "\x1b[7m", 4);
				}
				for (j = 0; j < len; j++) {
					if (E.mode == MODE_MARK) {
						if (in_mark == 0 && filerow == m1y) {
							rowmx = editorRowCxToRx(&E.row[filerow], m1x);
							if (rowmx <= j + E.coloff) {
								in_mark = 1;
								abAppend(ab, "\x1b[7m", 4);
							}
						}
						if (in_mark == 1 && filerow == m2y) {
							rowmx = editorRowCxToRx(&E.row[filerow], m2x);
							if (rowmx <= j + E.coloff) {
								in_mark = 0;
								abAppend(ab, "\x1b[27m", 5);
							}
						}
					}
					if (iscntrl(c[j])) {
						char sym = (c[j] <= 26) ? '@' + c[j] : '?';
						abAppend(ab, "\x1b[7m", 4);
						abAppend(ab, &sym, 1);
						abAppend(ab, "\x1b[m", 3);
						if (current_color != -1) {
							char buf[16];
							int clen = snprintf(buf, sizeof(buf), "\x1b[%dm", current_color);
							abAppend(ab, buf, clen);
						}
					} else if (hl[j] == HL_NORMAL) {
						if (current_color != -1) {
							abAppend(ab, "\x1b[39m", 5);
							current_color = -1;
						}
						abAppend(ab, &c[j], 1);
					} else {
						int color = editorSyntaxToColor(hl[j]);
						if (color != current_color) {
							current_color = color;
							char buf[16];
							int clen = snprintf(buf, sizeof(buf), "\x1b[%dm", color);
							abAppend(ab, buf, clen);
						}
						abAppend(ab, &c[j], 1);
					}
				}
				if (E.mode == MODE_MARK) {
					// edge case: mark starts at end of line
					if (in_mark == 0 && filerow == m1y) {
						rowmx = editorRowCxToRx(&E.row[filerow], m1x);
						if (rowmx >= len) in_mark = 1;
					}
					// edge case: mark ends at end of line
					if (in_mark == 1 && filerow == m2y) {
						rowmx = editorRowCxToRx(&E.row[filerow], m2x);
						if (rowmx >= len) {
							in_mark = 0;
							abAppend(ab, "\x1b[27m", 5);
						}
					}
				}
				abAppend(ab, "\x1b[39m", 6);
			}
			abAppend(ab, "\x1b[K", 3);
		}
		abAppend(ab, "\r\n", 2);
	}
	E.redraw_rows = false;
}

int strlenWithoutANSI(const char* msg, int* real_len) {
	bool in_escape = 0;
	int count = 0;
	if (real_len) (*real_len) = 0;
	while (*msg && count < E.screencols) {
		if (*msg == '\x1b') in_escape = true;
		if (!in_escape) count++;
		if (in_escape && *msg == 'm') in_escape = false;
		*msg++;
		if (real_len) (*real_len)++;
	}
	return count;
}

void editorDrawStatusBar(struct abuf *ab) {
	abAppend(ab, "\x1b[7m", 4);
	char status[80], rstatus[80];
	const char *name = E.filename ? E.filename : ui_text("[No Name]");
    const char *prefix = "";
    if (E.filename && !pc_internal(name) && strncasecmp(name,"B:",2))
        prefix = *name=='/' ? "B:" : "B:/";
    int len = snprintf(status, sizeof(status), "%s%.20s %s",
        prefix, name,
		E.dirty ? ui_text("(modified)") : "");
	int rlen = snprintf(rstatus, sizeof(rstatus), "%d/%d \x1b[92m %d%%",
		E.cy + 1, E.numrows,
		get_battery(NULL)
		//E.syntax ? E.syntax->filetype : "no ft",
	);
	int rlen_ansi = strlenWithoutANSI(rstatus, NULL);
	if (len > E.screencols) len = E.screencols;
	abAppend(ab, status, len);
	while (len < E.screencols) {
		if (E.screencols - len == rlen_ansi) {
			abAppend(ab, rstatus, rlen);
			break;
		} else {
			abAppend(ab, " ", 1);
			len++;
		}
	}
	abAppend(ab, "\x1b[m", 4);
	abAppend(ab, "\r\n", 2);
}

static void editorKeys(void) {
    E.bar = BAR_KEYS;
    E.refresh_bar = true;
}

static void editorQuitText(unsigned seconds) {
    E.quit_seconds = seconds;
    const char *label = E.screencols >= 46 ?
        "Unsaved  F2 Save+quit  X Discard  Esc Back" :
        E.screencols >= 33 ? "Unsaved F2Save XDrop Esc Back" :
        "F2Save XDrop Esc";
    snprintf(E.statusmsg, sizeof E.statusmsg, "%s %us", ui_text(label), seconds);
    E.refresh_bar = true;
}

void editorDrawMessageBar(struct abuf *ab) {
    const char *msg = E.statusmsg;
    if (E.bar == BAR_KEYS)
        msg = E.mode == MODE_MARK ? STATUS_MARK : E.screencols >= 46 ? STATUS_DEFAULT :
              E.screencols >= 37 ? STATUS_COMPACT : STATUS_SHORT;
    abAppend(ab, "\x1b[K", 3);
    int msglen;
    strlenWithoutANSI(msg, &msglen);
    abAppend(ab, msg, msglen);
    abAppend(ab, "\x1b[m", 3);
    E.refresh_bar = false;
}

void editorRefreshScreen() {
	int margin = editorScroll();


	struct abuf ab;
	ab.len = 0;

	abAppend(&ab, "\x1b[m", 3);
	abAppend(&ab, "\x1b[?25l", 6);
	abAppend(&ab, "\x1b[H", 3);

    // Program text keeps the original character set. Enable the extra
    // display cells only for the two status lines, including idle repaint.
    ui_view(false);
	editorDrawRows(&ab, margin);
    if (ui_available()) {
        abFlush(&ab);
        ui_view(true);
    }
	editorDrawStatusBar(&ab);
	editorDrawMessageBar(&ab);

	char buf[32];
	snprintf(buf, sizeof(buf), "\x1b[%d;%dH", (E.cy - E.rowoff) + 1,
																						(E.rx - E.coloff) + 1 + margin);
	abAppend(&ab, buf, strlen(buf));

	abAppend(&ab, "\x1b[?25h", 6);

	abFlush(&ab);
}

// Storage failures remain readable until the next deliberate action.
// Never infer that a prompt or an error is transient from its wording.
void editorSetStatusMessage(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(E.statusmsg, sizeof E.statusmsg, fmt, ap);
    va_end(ap);
    E.bar = BAR_ERROR;
    E.refresh_bar = true;
}

static void editorNotice(unsigned ms, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(E.statusmsg, sizeof E.statusmsg, fmt, ap);
    va_end(ap);
    E.bar = BAR_INFO;
    E.bar_ms = ms;
    E.bar_start = standby_ms();
    E.refresh_bar = true;
}

static bool editorExpired(void) {
    return (E.bar == BAR_QUIT && E.quit_epoch != keyboard_wait_epoch()) ||
           (uint32_t)(standby_ms() - E.bar_start) >= E.bar_ms;
}

// Run only in the main editor's input loop, never over Help or a running script.
static void editorIdle(void) {
    if (E.bar == BAR_INFO || E.bar == BAR_QUIT) {
        uint32_t elapsed = standby_ms() - E.bar_start;
        if (editorExpired()) editorKeys();
        else if (E.bar == BAR_QUIT) {
            unsigned next = 5 - elapsed / 1000;
            if (next != E.quit_seconds) editorQuitText(next);
        }
    }
    // A background checkpoint must not replace a question or a filename.
    if (draft_warning && E.bar == BAR_KEYS && E.dirty) {
        draft_warning = false;
        editorSetStatusMessage("%s", ui_text("Draft failed. F2 Save  Ctrl+S Save as"));
    }
    if (E.refresh_bar) editorRefreshScreen();
}

/*** input ***/

char *editorPrompt(const char *prompt, const char *hint, void (*callback)(char *, int)) {
	size_t bufsize = 128;
	char *buf = kilo_realloc(NULL, bufsize);
	if (!buf) return NULL;

	size_t buflen = 0;
	buf[0] = '\0';

	while (1) {
		editorSetStatusMessage("%s: %s (%s)", ui_text(prompt), buf, ui_text(hint));
		E.bar = BAR_INPUT;
		editorRefreshScreen();

		int c = editorReadKey();
		if (c == DEL_KEY || c == CTRL_H || c == BACKSPACE) {
			if (buflen != 0) buf[--buflen] = '\0';
		} else if (c == '\x1b') {
			editorKeys();
			if (callback) callback(buf, c);
			free(buf);
			return NULL;
		} else if (c == '\r') {
			if (buflen != 0) {
				editorKeys();
				if (callback) callback(buf, c);
				return buf;
			}
		} else if (!iscntrl(c) && c < 128) {
			if (buflen == bufsize - 1) {
				char *grown = kilo_realloc(buf, bufsize * 2);
				if (grown) {
					buf = grown;
					bufsize *= 2;
				}
			}
			if (buflen < bufsize - 1) {
				buf[buflen++] = c;
				buf[buflen] = '\0';
			}
		}

		if (callback) callback(buf, c);
	}
}

int editorMoveCursor(int key) {
	erow *row = (E.cy >= E.numrows) ? NULL : &E.row[E.cy];
	int old_cx = E.cx;
	int old_cy = E.cy;

	switch (key) {
		case ARROW_LEFT:
			if (E.cx != 0) {
				E.cx--;
			} else if (E.cy > 0) {
				E.cy--;
				E.cx = E.row[E.cy].size;
			}
			break;
		case ARROW_RIGHT:
			if (row && E.cx < row->size) {
				E.cx++;
			} else if (row && E.cx == row->size) {
				E.cy++;
				E.cx = 0;
			}
			break;
		case ARROW_UP:
			if (E.cy != 0) {
				E.cy--;
			}
			break;
		case ARROW_DOWN:
			if (E.cy < E.numrows) {
				E.cy++;
			}
			break;
		case HOME_KEY:
			E.cx = 0;
			break;
		case END_KEY:
			if (E.cy < E.numrows)
				E.cx = E.row[E.cy].size;
			break;
	}

	row = (E.cy >= E.numrows) ? NULL : &E.row[E.cy];

	if (row) {
		if (!(key == ARROW_UP || key == ARROW_DOWN)) E.want_rx = editorRowCxToRx(row, E.cx);
		else E.cx = editorRowRxToCx(row, E.want_rx);
	}

	int rowlen = row ? row->size : 0;
	if (E.cx > rowlen) {
		E.cx = rowlen;
	}

	if (E.mode == MODE_MARK) E.redraw_rows = true;
	return (E.cx - old_cx) + (E.cy - old_cy);
}

bool in_word(int off) {
	int look_at = E.cx + off;
	if (E.cy >= E.numrows) return false;
	if (look_at < 0) return false;
	if (look_at >= E.row[E.cy].size) return false;
	char c = E.row[E.cy].chars[look_at];
	if ((c >= 'a' && c <= 'z') ||
			(c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') ||
			(c == '_'))
		return true;
	return false;
}

void editorMoveCursorWord(int key) {
	int arrow = (key == SHIFT_ARROW_LEFT ? ARROW_LEFT : ARROW_RIGHT);
	int off = (key == SHIFT_ARROW_LEFT ? -1 : 0);
	int old_cy = E.cy;
	if (!in_word(off)) while (!in_word(off)) if (E.cy != old_cy || editorMoveCursor(arrow) == 0) break;
	if (in_word(off)) while (in_word(off)) if (E.cy != old_cy || editorMoveCursor(arrow) == 0) break;
}

void editorEnterExitMark() {
	if (E.mode == MODE_INSERT) {
		E.mode = MODE_MARK;
		E.markx = E.cx;
		E.marky = E.cy;
	} else {
		E.mode = MODE_INSERT;
		editorKeys();
		E.redraw_rows = true;
	}
}

// Stream the edited text directly into Lua. Each row is followed by
// one newline, including blank rows, just like the saved source file.
typedef struct {
	int row;
	bool newline;
} EditorReader;

static const char *readEditor(lua_State *L, void *data, size_t *len) {
	(void)L;
	EditorReader *reader = data;
	if (reader->row == E.numrows) {
		*len = 0;
		return NULL;
	}
	if (!reader->newline) {
		erow *line = &E.row[reader->row];
		const char *p = line->chars;
		*len = line->size;
		if (reader->row == 0) {
			// Match luaL_loadfile's UTF-8 BOM and shebang handling.
			if (*len >= 3 && !memcmp(p, "\xef\xbb\xbf", 3)) {
				p += 3;
				*len -= 3;
			}
			if (*len && *p == '#') *len = 0;
		}
		if (*len) {
			reader->newline = true;
			return p;
		}
	}
	reader->row++;
	reader->newline = false;
	*len = 1;
	return "\n";
}

static void runProgram(void) {
	bool stored = E.dirty && checkpoint(true);
	bool backed_up = E.dirty && !stored && editorKeepDraft();
	ui_view(false);
	term_clear();
	keyboard_flush();
	term_set_blinking_cursor(false);
	lua_State *L = L_state;
	int top = lua_gettop(L);
	lua_gc(L, LUA_GCCOLLECT);
	lua_pre_script(L);

	EditorReader reader = {0};
	char name[FF_MAX_LFN + 2];
	snprintf(name, sizeof name, "@%s", E.filename ? E.filename : "(editor)");
	int status = lua_load(L, readEditor, &reader, name, "t");
	if (status == LUA_OK) status = lua_pcall(L, 0, 0, 0);
	if (status != LUA_OK) {
		const char *msg = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
		fprintf(stderr, "%s\n", msg ? msg : "Lua error");
	}
	lua_settop(L, top);
	lua_post_script(L);

	printf("\x1b[%d;%dH", E.screenrows+2, 1);
    ui_view(true);
    const char *resume = ui_text("Press any key...");
    write(STDOUT_FILENO, resume, strlen(resume));
	keyboard_flush();
	keyboard_wait_ex(false, true);
	term_clear();
	if (backed_up) editorSetStatusMessage("Recovery: %s", E.draft.path);
	else if (stored) editorNotice(1500, "%s", ui_text("Draft saved in A:"));
	else if (E.dirty) editorSetStatusMessage("%s", ui_text("No recovery copy for this run"));
	E.redraw_rows = true;
}

static void editorAskQuit(void) {
    keyboard_flush();
    E.discard_blocked = keyboard_getstate('x') || keyboard_getstate('X');
    E.bar = BAR_QUIT;
    E.bar_ms = 5000;
    E.bar_start = standby_ms();
    E.quit_epoch = keyboard_wait_epoch();
    editorQuitText(5);
}

static int editorConfirmQuit(int key) {
    // Recheck at dispatch as well as while idle. At the deadline the old
    // decision has expired even if a key arrived before the next redraw.
    if (editorExpired() || key == ESC) {
        editorKeys();
        return 0;
    }
    if (key == KEY_F2) {
        editorKeys();
        saveDocument(false);
        return !E.dirty;
    }
    if (key != 'x' && key != 'X') return 0;
    if (E.discard_blocked) {
        editorKeys();
        return 0;
    }
    if (!session_clear()) {
        editorSetStatusMessage("%s", ui_text("Cannot discard draft"));
        return 0;
    }
    editorDiscardDraft();
    return 1;
}

int editorProcessKeypress() {
    keyboard_set_wait_hook(editorIdle);
    int c = editorReadKey();
    keyboard_set_wait_hook(NULL);
    if (E.bar == BAR_QUIT) return editorConfirmQuit(c);
    if (E.bar == BAR_INFO || E.bar == BAR_ERROR) {
        editorKeys();
        if (c == ESC) return 0;
    }
    if (c == KEY_F1) {
        fm_editor_help();
        E.redraw_rows = true;
        return 0;
    }
    bool handled = true;
    if (E.mode == MODE_INSERT) {
        switch (c) {
            case CTRL_C:
            case CTRL_X:
                break;

            case ESC:
                if (!E.dirty) return 1;
                editorAskQuit();
                break;

            case CTRL_S:
                saveDocument(true);
                break;

            case KEY_F2:
                saveDocument(false);
                break;

            case KEY_F3:
				editorFind();
				break;

			case KEY_F5:
				runProgram();
				break;

			case CTRL_TAB:
				if (E.cy < E.numrows && E.row[E.cy].chars[0] == '\t') {
					editorRowDelChar(&E.row[E.cy], 0);
					if (E.cx > 0) E.cx--;
					E.redraw_rows = true;
				}
				break;

			default:
				handled = false;
		}
	} else if (E.mode == MODE_MARK) {
		switch (c) {
			case KEY_F2:
			case KEY_F3:
			case KEY_F5:
				break;

			case TAB:
			case CTRL_TAB:
				editorIndentMark(c);
				break;

			case CTRL_C:
				editorCopyMark();
				editorEnterExitMark();
				break;

			case CTRL_X:
				// text that could not be copied is not then cut
				if (editorCopyMark()) editorDelMark();
				break;

			case ESC:
				editorEnterExitMark();
				break;

			default:
				handled = false;
		}
	}

	// common keypresses
	if (!handled) {
		switch (c) {
			case ENTER:
				if (E.mode == MODE_MARK) editorDelMark();
				editorInsertNewline(true);
				break;
	
			case KEY_F4:
				editorEnterExitMark();
				break;
	
			case DEL_KEY:
				if (E.mode != MODE_MARK) editorMoveCursor(ARROW_RIGHT);
			case BACKSPACE:
			case CTRL_H:
				if (E.mode == MODE_MARK) editorDelMark();
				else editorDelChar();
				break;
	
			case PAGE_UP:
			case PAGE_DOWN:
				{
					int times = E.screenrows - 1;
					while (times--)
						editorMoveCursor(c == PAGE_UP ? ARROW_UP : ARROW_DOWN);
				}
				break;
	
			case SHIFT_ARROW_LEFT:
			case SHIFT_ARROW_RIGHT:
				editorMoveCursorWord(c);
				break;
	
			case HOME_KEY:
			case END_KEY:
			case ARROW_UP:
			case ARROW_DOWN:
			case ARROW_LEFT:
			case ARROW_RIGHT:
				editorMoveCursor(c);
				break;
	
			case CTRL_L:
				if (session_lines(!E.linenums)) E.linenums = !E.linenums;
                else editorNotice(3000, "%s", ui_text("Cannot save preference"));
				E.redraw_rows = true;
				break;
	
			case CTRL_V:
				if (E.mode == MODE_MARK) editorDelMark();
				editorInsertClipboard();
				break;
	
			default:
				if (E.mode == MODE_MARK) editorDelMark();
				editorInsertChar(c);
				break;
		}
	}

	return 0;
}

/*** init ***/

void initEditor() {
	E.cx = 0;
	E.cy = 0;
	E.rx = 0;
	E.rowoff = 0;
	E.coloff = 0;
	E.numrows = 0;
	E.rowcap = 0;
	E.row = NULL;
	E.render = NULL;
	E.hl = NULL;
	E.rsize = 0;
	E.rcap = 0;
	E.match_row = -1;
	E.nomem = false;
	E.numclipboard = 0;
	E.clipboard = NULL;
	E.dirty = 0;
	E.draft = (struct recovery){0};
	E.filename = NULL;
	E.has_file = false;
	E.statusmsg[0] = '\0';
	editorKeys();
	E.syntax = NULL;
	E.redraw_rows = true;
	E.mode = MODE_INSERT;
	E.linenums = session_show_lines();
    last_edit=observed=0;
    draft_warning=warned=false; original_crc=0;

	if (getWindowSize(&E.screenrows, &E.screencols) == -1) die("getWindowSize");
	E.screenrows -= 2;
}

static void editorFree() {
	for (int i = 0; i < E.numrows; ++i) free(E.row[i].chars);
	free(E.row);
	E.row = NULL;
	E.numrows = 0;

	editorFreeClipboard();

	free(E.render);
	E.render = NULL;
	free(E.hl);
	E.hl = NULL;

	free(E.filename);
	E.filename = NULL;
}

const char session_sentinel[]="";
const char *start_editor(lua_State* L, const char* filename) {
	// F5 can call edit() again. Kilo owns one editor buffer.
	if (L_state) return "editor already open";
	L_state = L;

	// consider kilo to be outside lua context
	// mostly because of keybaord interrupt
	lua_post_script(L);

	initEditor();
	E.syntax = &HLDB[1];

	const char *err = NULL;
	if (!editorScratch(KILO_SCRATCH_STEP)) err = "not enough memory";
	else if (filename==session_sentinel) err = restore_editor();
	else if (filename && filename[0] != '\0') err = editorOpen(filename);
	if (err) {
		editorFree();
		L_state = NULL;
		lua_pre_script(L);
		return err;
	}

	session_watch(checkpoint);
    if (filename == session_sentinel) editorNotice(3000, "%s", ui_text("Recovered draft. F2 Save"));

    bool memory_failure = false;
    while (1) {
        // Redrawing a long line can itself fail. Report that failure once,
        // without drowning out a later save result or quit confirmation.
        bool failed = E.nomem;
        E.nomem = false;
        if (failed && !memory_failure && E.bar != BAR_QUIT) {
            if (E.mode == MODE_MARK) editorEnterExitMark();
            editorSetStatusMessage(STATUS_NOMEM);
            E.redraw_rows = true;
        }
        memory_failure = failed;
		editorRefreshScreen();
		if (editorProcessKeypress() != 0) break;
	}
	session_watch(NULL);
    ui_view(false);

	editorFree();

	write(STDOUT_FILENO, "\x1b[2J", 4);
	write(STDOUT_FILENO, "\x1b[H", 3);

	L_state = NULL;
	// returning to lua context
	lua_pre_script(L);

	return NULL;
}
