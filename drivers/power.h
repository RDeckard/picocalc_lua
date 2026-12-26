#pragma once

#include <stdbool.h>
#include <stdint.h>

// Core 1. Only the local, top-level prompt accepts power commands.
bool power_command(const char *line);
bool power_request(bool off);
// Returns an error message on failure. Success restarts the Pico.
const char *power_bootloader(void);

// Core 0. Defer I2C and sleep until we leave the FIFO interrupt.
void power_queue(uint32_t packet);
void power_poll(void);
