#pragma once
#include <stdbool.h>

// Look up a fixed English message. Never use a filename or program output as
// a lookup key, or a translated string as a printf format.
#ifdef PC_STORAGE
const char *ui_text(const char *english);
void ui_load(void);
void ui_view(bool on);
bool ui_available(void);
void ui_puts(const char *message);
#else
// The standalone editor has no SD pack or PicoCalc terminal.
#define ui_text(s) (s)
#define ui_view(on) ((void)0)
#define ui_available() false
#endif
