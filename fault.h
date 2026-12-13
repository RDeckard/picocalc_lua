#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
	// the instruction that faulted and where it was called from; both 0 when stack_unusable is set
	uint32_t pc, lr;
	uint32_t core;
	// the C stack had passed its limit, or its pointer was outside memory
	bool stack_unusable;
} fault_t;

// True when the device last restarted because of a fault. Asking clears the record.
bool fault_last(fault_t* fault);
