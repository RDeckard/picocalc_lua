/* PicoCalc UF2 Loader: request the SD menu once, without entering USB BOOTSEL.
 * Standalone so installing an OS does not require the loader's sources. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifndef PC_MENU_HOST_TEST
#include "hardware/watchdog.h"
#include "hardware/sync.h"
#if PICO_RP2350
#include "hardware/structs/qmi.h"
#endif
#endif

#if PICO_RP2040
#define PC_MENU_FILE "BOOT2040.UF2"
#elif PICO_RP2350
#define PC_MENU_FILE "BOOT2350.UF2"
#else
#error "Unsupported PicoCalc CPU"
#endif

/* A bare UF2 installed by USB may have no resident to receive the request.
 * Check the program marker (RP2040) or relocated app partition (RP2350).
 * A compatible resident is still a prerequisite. */
static inline bool pc_menu_mapped(void) {
#ifdef PC_MENU_HOST_TEST
    return true;
#elif PICO_RP2040
    return *(const volatile uint32_t *)(XIP_BASE + 0x110u) == 0xe98cc638u;
#else
    return (qmi_hw->atrans[0] & QMI_ATRANS0_BASE_BITS) != 0;
#endif
}

/* The resident loads a dense ARM RAM image, reserving its top 8 KiB.
 * Read every block before leaving the OS. UF2 framing is not a signature.
 * The caller owns the stream and must also check close/sync errors. */
static inline bool pc_menu_valid(void *ctx, uint32_t file_bytes,
                                 bool (*read_block)(void *, uint8_t *)) {
    const uint32_t base = 0x20000000u;
#if PICO_RP2040
    const uint32_t top = 0x20042000u, vectors = 1;
#else
    const uint32_t top = 0x20082000u, vectors = 0;
#endif
    const uint32_t count = file_bytes / 512u;
    if (file_bytes % 512u || count <= vectors || count > (top - base - 8192u) / 256u)
        return false;
    uint32_t block[128], family = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!read_block(ctx, (uint8_t *)block) ||
            block[0] != 0x0a324655u || block[1] != 0x9e5d5157u ||
            block[127] != 0x0ab16f30u || block[2] != 0x2000u ||
            block[3] != base + 256u * i || block[4] != 256u ||
            block[5] != i || block[6] != count)
            return false;
        if (!i) {
            family = block[7];
#if PICO_RP2040
            if (family != 0xe48bff56u) return false;
#else
            if (family != 0xe48bff59u && family != 0xe48bff5bu) return false;
#endif
        }
        if (block[7] != family) return false;
        if (i == vectors) {
            const uint32_t sp = block[8], pc = block[9];
            if (sp <= base || sp > top || (sp & 3u) ||
                !(pc & 1u) || pc < base || pc >= base + count * 256u)
                return false;
        }
    }
    return pc_menu_mapped();
}

#ifndef PC_MENU_HOST_TEST
/* Same wire format as bl_stage3_command(BOOT_SD, 0). Arm it only after
 * all writes and the BIOS handoff have succeeded. Stage 3 clears scratch[0]. */
static inline __attribute__((noreturn)) void pc_menu_reboot(void) {
    (void)save_and_disable_interrupts();
    watchdog_hw->scratch[1] = 1;
    watchdog_hw->scratch[2] = 0;
    watchdog_hw->scratch[0] = 0xe98cc638u;
    watchdog_reboot(0, 0, 0);
    for (;;) tight_loop_contents();
}
#endif
