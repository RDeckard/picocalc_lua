#pragma once

// Two UTF-8 bytes per entry, one 6 x 8 cell on the LCD. These indices
// are private to help and UI messages. The normal font keeps all 256 glyphs.
#define HELP_LETTERS "àèùÀÈÙéÉâêîôûÂÊÎÔÛäëïöüÿÄËÏÖÜŸçÇœŒæÆ«»"
#define HELP_ASCII "aeuAEUeEaeiouAEIOUaeiouyAEIOUYcCoOaA\"\""
enum { HELP_FIRST = 128, HELP_COUNT = (sizeof HELP_LETTERS - 1) / 2 };
static inline int help_cell(unsigned char c) {
    return c >= HELP_FIRST && c < HELP_FIRST + HELP_COUNT;
}
