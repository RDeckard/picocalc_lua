#include "fault.h"

#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"

// A fault (a write to an address that is not memory, the C stack passing its limit) ends in the
// SDK's handler, which stops the device until its power is switched off. The handler here notes
// where the fault was in registers that keep their values through a restart, and restarts.
#define FAULT_MARK 0x4c554146
#define FAULT_STACK_UNUSABLE 0x100

// the handler has a stack of its own, as the one in use may be what failed
uint32_t fault_stack[64];

void __attribute__((used)) fault_record(uint32_t* frame) {
	uint32_t pc = 0, lr = 0, what = get_core_num();
	bool passed_limit = false;
#if defined(__ARM_ARCH_8M_MAIN__)
	// bit 20 of the fault status register is set when the stack pointer passed its limit
	passed_limit = (*(volatile uint32_t*)0xE000ED28 & (1u << 20)) != 0;
#endif
	// the processor saves the two addresses on the stack in use, which it cannot do when that
	// stack has run out or its pointer is outside memory
	if (!passed_limit && (uintptr_t)frame >= SRAM_BASE && (uintptr_t)frame <= SRAM_END - 32) {
		pc = frame[6];
		lr = frame[5];
	} else {
		what |= FAULT_STACK_UNUSABLE;
	}
	watchdog_hw->scratch[0] = FAULT_MARK;
	watchdog_hw->scratch[1] = pc;
	watchdog_hw->scratch[2] = lr;
	watchdog_hw->scratch[3] = what;
	watchdog_reboot(0, 0, 0);
	while (true) tight_loop_contents();
}

void __attribute__((naked)) isr_hardfault(void) {
	__asm volatile (
#if defined(__ARM_ARCH_8M_MAIN__)
		// the limit belongs to the stack that is being left
		"movs r0, #0\n"
		"msr msplim, r0\n"
#endif
		"mov r0, sp\n"
		"ldr r1, =fault_stack + 256\n"
		"mov sp, r1\n"
		"bl fault_record\n"
	);
}

bool fault_last(fault_t* fault) {
	if (watchdog_hw->scratch[0] != FAULT_MARK) return false;
	fault->pc = watchdog_hw->scratch[1];
	fault->lr = watchdog_hw->scratch[2];
	fault->core = watchdog_hw->scratch[3] & 0xff;
	fault->stack_unusable = (watchdog_hw->scratch[3] & FAULT_STACK_UNUSABLE) != 0;
	watchdog_hw->scratch[0] = 0;
	return true;
}
