#pragma once

#include <stdbool.h>

// Run only with exclusive access to the controller, after the display FIFO is drained.
bool standby_run(void);
void standby_poweroff(void);

bool standby_dark(void);
bool standby_restore(void);
