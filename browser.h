#pragma once
#include <stdbool.h>

// Invoke from the prompt. Release the panes before entering Kilo or running
// a script, then reload them with the current font and card contents.
void sd_browser(bool (*is_script)(const char *name), const char *(*edit)(const char *path),
                void (*run)(const char *path));

// Shortcuts at the built-in prompt use the last file opened, saved or run.
void fm_remember(const char *path);
void fm_prepare_prompt(bool (*script)(const char *));
void fm_prompt(int key, bool (*script)(const char *), const char *(*edit)(const char *),
               void (*run)(const char *));

// F1 in Kilo. The caller redraws the editor on return.
void fm_editor_help(void);
void fm_line_help(unsigned disabled);
