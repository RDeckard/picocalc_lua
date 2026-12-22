#pragma once
#include <stdbool.h>

// Run at the prompt. The editor may change both the card and the active font.
void sd_browser(bool (*is_script)(const char *name), const char *(*edit)(const char *path));
