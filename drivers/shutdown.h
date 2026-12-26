#pragma once
#include <stdbool.h>
#include <stdint.h>

// Core 0 owns the bus. The periodic probe shares it with the scanner.
// The other operations run with the scanner stopped and core 1 parked.
typedef enum { SD_IDLE, SD_REQUEST, SD_COMMITTED, SD_CANCELLED, SD_STOPPED, SD_UNKNOWN } Shutdown;
void shutdown_tick(bool force);
Shutdown shutdown_check(void);
bool shutdown_disarm(void);
Shutdown shutdown_answer(bool saved);
void shutdown_finish(Shutdown result);
bool shutdown_enabled(void);
bool shutdown_requested(void);
bool shutdown_pending(void);
uint32_t shutdown_elapsed(void);

// Core 1, only at safe points outside storage operations.
void shutdown_service(void);
