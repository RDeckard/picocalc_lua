#pragma once
#include <stdbool.h>

// Set when Break is pressed and cleared as the interpreter raises "interrupted"; a wait in a
// driver that finds it set returns early and leaves it set for the interpreter.
extern volatile bool should_interrupt;
