#pragma once
#include <stdbool.h>

// Invoke from the prompt. Release the panes before entering Kilo or running
// a script, then reload them with the current font and card contents.
void sd_browser(bool (*is_script)(const char *name), const char *(*edit)(const char *path),
                void (*run)(const char *path));
