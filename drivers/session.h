#pragma once
#include <stdbool.h>
#include <stdint.h>
void session_begin(void);
enum { SAVE_DRAFT = 1, SAVE_FILE = 2 };
unsigned session_error(void);
void session_destination(const char *file);
char session_drive(void);
bool session_save(bool shutdown);
bool session_preferences_saved(void);
void session_idle(void);
bool session_available(void);
bool session_help_english(void);
bool session_set_help_english(bool english);
unsigned session_visible_lcd(void);
bool session_setting(unsigned seconds);
bool session_lines(bool enabled);
bool session_show_lines(void);
bool session_resume(void);
bool session_clear(void);
void session_watch(bool (*checkpoint)(bool));
typedef struct {
    uint32_t rows, x, y, original, original_crc;
    char name[256];
} Session;
typedef const char *(*SessionRead)(unsigned row, uint32_t *len);
typedef bool (*SessionInsert)(char *row, uint32_t len);
bool session_write(const Session *s, SessionRead get);
void session_protect(void);
bool session_load(Session *s, SessionInsert add);
