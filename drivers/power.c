#include "power.h"
#include "ui.h"
#include "session.h"
#include "shutdown.h"
#include "keyboard.h"
#include "multicore.h"
#include "sound.h"
#include "standby.h"
#include "standby_io.h"
#include "lcd.h"
#include "term.h"
#include "volume.h"
#include "pc_bootmenu.h"
#include <stdio.h>
#include <string.h>
#if PICO_RP2040
#include "hardware/structs/scb.h"
#endif

static volatile uint32_t pending;
static uint32_t shown_at;
// Both cores are serialized by the power FIFO. While this overlay is
// visible the interpreter cannot change language or replace its cache.
static void notice(const char *title, const char *advice, const char *back, const char *off) {
    lcd_power_notice(ui_text(title), advice ? ui_text(advice) : NULL,
                     back ? ui_text(back) : NULL, off ? ui_text(off) : NULL);
}

void power_queue(uint32_t packet) { pending = packet; }

// The scanner is stopped and the interpreter waits on the FIFO. Ignore
// serial input, the local queue and everything in the controller before
// its first empty reply. A decision needs a new, complete physical tap.
static void failed_cut(Shutdown result);

static bool discard_confirmed(void) {
    bool held = keyboard_getstate(KEY_x) || keyboard_getstate(KEY_X);
    uint32_t quiet = standby_ms(), pressed = 0;
    bool empty = false, tapped = false;
    unsigned failures = 0;
    keyboard_flush();
    for (;;) {
        shutdown_tick(false); // keep the BIOS lease while the user decides
        if (shutdown_pending()) {
            Shutdown again = shutdown_answer(false);
            if (again != SD_CANCELLED) failed_cut(again);
            shutdown_finish(again);
            if (again != SD_CANCELLED) return false;
            tapped = empty = false;
        }
        int key = standby_exchange(9, 0);
        if (key == 0) {
            if (!empty) quiet=standby_ms();
            empty = true;
            failures = 0;
            continue;
        }
        int code = key >> 8, state = key & 255;
        if (key < 0 || !code || state < KEY_STATE_PRESSED || state > KEY_STATE_LONG_HOLD) {
            tapped = empty = false;
            if (++failures == 3) {
                notice("Keyboard unavailable", "Check your work.", "Save before retrying.", NULL);
                standby_delay_ms(2200);
                return false;
            }
            continue;
        }
        failures = 0;
        if (code == KEY_ESC && state == KEY_STATE_PRESSED && empty) return false;
        // The BIOS can repeat a held letter as another press. Only a
        // new tap after 400 ms of quiet can accept loss. Esc needs no wait.
        uint32_t now=standby_ms();
        bool armed=empty && now-quiet>=400;
        empty=false;
        if (code != KEY_x && code != KEY_X) {
            tapped = false;
            continue;
        }
        if (state == KEY_STATE_RELEASED) {
            if (tapped && now-pressed<500 && shutdown_check() == SD_IDLE) return true;
            tapped = held = false;
        } else {
            tapped = armed && !held && state == KEY_STATE_PRESSED;
            pressed = now;
            held = true;
        }
    }
}

static void failure_notice(void) {
    unsigned error = session_error();
    const char *why = error == SAVE_DRAFT ? "Draft not saved on A:" :
        error == SAVE_FILE ? "File write failed" : "Draft and file failed";
    char drive=session_drive();
    const char *fix=error!=SAVE_DRAFT ? "Check storage and retry." :
        drive=='A' ? "Esc, then F2 saves to A:" :
        drive=='B' ? "Esc, then F2 saves to B:" : "Esc, then F2 to name it.";
    notice(why, fix, "Esc  Return to work", "X  Turn off, lose edits");
}

// A committed cut normally removes power before this returns. A missing
// reply is not a cancellation. Keep storage quiet for the BIOS fallback
// window, then restore a usable screen if the machine is still alive.
static void failed_cut(Shutdown result) {
    if (result == SD_UNKNOWN || result == SD_COMMITTED) {
        uint32_t elapsed = shutdown_elapsed();
        if (elapsed < 5100) standby_delay_ms(5100 - elapsed);
    }
    standby_restore();
    notice(result == SD_UNKNOWN ? "No shutdown reply" : "Still powered on",
                     "Check your work.", "Save before retrying.", NULL);
    standby_delay_ms(2200);
}

static void finish_request(bool saved) {
    if (saved && !standby_dark()) {
        // Count saving time towards readability. Never extend a slow
        // checkpoint or consume the tail of the BIOS safety window.
        uint32_t elapsed = standby_ms() - shown_at;
        if (elapsed < 500 && shutdown_elapsed() < 3500)
            standby_delay_ms(500 - elapsed);
    }
    bool requested = shutdown_requested();
    Shutdown result = shutdown_answer(saved);
    if (saved && result == SD_UNKNOWN) result = shutdown_answer(false);
    if (!requested || saved || result != SD_CANCELLED) {
        failed_cut(result);
        shutdown_finish(result);
    } else if (!standby_restore()) {
        // Do not offer a blind destructive choice on a failed display.
        failed_cut(SD_STOPPED);
        shutdown_finish(result);
    } else {
        // CANCEL was confirmed. Nothing on this path edits storage.
        shutdown_finish(result);
        failure_notice();
        if (discard_confirmed()) {
            notice("Powering off...", "Leaving edits unsaved", NULL, NULL);
            standby_poweroff(); // single software request, even on a lost reply
            failed_cut(SD_STOPPED);
        }
    }
    keyboard_flush();
    lcd_restore_buffer();
    keyboard_resume();
}

// Core 0 only, outside interrupts. Power packets are ordered with drawing
// and flash operations. Never wait here for a core-1 storage operation.
static bool power_handle(uint32_t request) {
    if (request == FIFO_BOOTLOADER) {
        keyboard_pause();
        // Keep core 1 parked. Do not let the next poll claim a fresh lease.
        if (shutdown_disarm()) pc_menu_reboot();
        keyboard_resume();
        return false;
    }
    if (request == FIFO_POWER_CHECK) {
        shutdown_tick(true);
        return shutdown_pending();
    }
    if (request == FIFO_POWER_NOTICE) {
        keyboard_pause();
        if (!shutdown_requested()) return false;
        if (!standby_dark()) notice("Powering off...", NULL, NULL, NULL);
        shown_at = standby_ms();
        return true;
    }
    if (request == FIFO_POWER_COMMIT || request == FIFO_POWER_ABORT) {
        finish_request(request == FIFO_POWER_COMMIT);
        return true;
    }
    bool ok = false;
    keyboard_pause();
    if (sound_pause()) {
        if (request == FIFO_POWEROFF) {
            if (shutdown_check() == SD_IDLE) standby_poweroff();
        } else ok = standby_run();
        sound_resume();
    }
    shutdown_tick(true);
    keyboard_resume();
    return ok;
}

void power_poll(void) {
    uint32_t request = pending;
    if (!request) { shutdown_tick(false); return; }
    pending = 0;
    bool ok = power_handle(request);
    multicore_fifo_push_blocking_inline(ok);
}

static bool power_call(uint32_t request) {
    multicore_fifo_push_blocking_inline(request);
    return multicore_fifo_pop_blocking_inline();
}

void shutdown_service(void) {
    if (!shutdown_pending()) return;
    bool cursor = term_get_blinking_cursor();
    if (cursor) term_set_blinking_cursor(false);
    // Let core 0 finish the overlay before parking it for flash writes.
    bool saved = power_call(FIFO_POWER_NOTICE) && session_save(true);
    power_call(saved ? FIFO_POWER_COMMIT : FIFO_POWER_ABORT);
    // If execution resumes, a cancellation or a power failure occurred.
    if (lcd_get_buffer_mode() == LCD_BUFFERMODE_DIRECT) term_redraw();
    if (cursor) term_set_blinking_cursor(true);
}

bool power_request(bool off) {
    // When a short event wins the scheduling race, query the BIOS before
    // starting the standby checkpoint. Recheck again just before darkening.
    if (shutdown_pending() || (shutdown_enabled() && power_call(FIFO_POWER_CHECK))) {
        shutdown_service();
        return true;
    }
    bool saved = session_save(off);
    if (shutdown_pending()) { shutdown_service(); return true; }
    if (!saved) {
        if (off || !(session_error() & SAVE_DRAFT)) ui_puts("Save failed. Check storage.");
        if (off) return false;
    }
    bool cursor = term_get_blinking_cursor();
    if (cursor) term_set_blinking_cursor(false);
#if PICO_RP2040
    uint32_t scr = scb_hw->scr;
    scb_hw->scr = scr | M0PLUS_SCR_SLEEPDEEP_BITS;
    __dsb();
#endif
    bool ok = power_call(off ? FIFO_POWEROFF : FIFO_STANDBY);
#if PICO_RP2040
    scb_hw->scr = scr;
    __dsb();
#endif
    if (shutdown_pending()) { shutdown_service(); ok = true; }
    if (cursor) term_set_blinking_cursor(true);
    return ok;
}

static bool menu_read(void *ctx, uint8_t *block) {
    UINT got;
    return f_read(ctx, block, 512, &got) == FR_OK && got == 512;
}

const char *power_bootloader(void) {
    if (shutdown_pending()) return "Shutdown in progress";
    if (!pc_menu_mapped()) return "PicoCalc bootloader not detected";
    // Sync before validation: a running program may still have the menu
    // file open for writing. Leave all its handles usable if we stay here.
    if (!session_save(true)) return "Save failed. Check storage.";
    if (!session_preferences_saved()) return "Cannot save brightness on A:";
    FIL file;
    if (f_open(&file, "B:/" PC_MENU_FILE, FA_READ) != FR_OK)
        return "Cannot open B:/" PC_MENU_FILE;
    // The resident uses Petit FatFs, which cannot mount exFAT.
    bool exfat = file.obj.fs->fs_type == FS_EXFAT;
    FSIZE_t size = f_size(&file);
    bool valid = !exfat && size <= UINT32_MAX && pc_menu_valid(&file, (uint32_t)size, menu_read);
    if (f_close(&file) != FR_OK || !valid)
        return exfat ? "Menu needs FAT. exFAT unsupported." : "Invalid or unreadable " PC_MENU_FILE;
    power_call(FIFO_BOOTLOADER);
    return "BIOS busy or unavailable";
}

bool power_command(const char *line) {
	line += strspn(line, " \t");
	size_t n = strcspn(line, " \t");
	const char *tail = line + n;
	if (tail[strspn(tail, " \t")]) return false;
	bool off = n == 8 && !memcmp(line, "poweroff", 8);
	bool sleep = n == 7 && !memcmp(line, "standby", 7);
	bool menu = n == 10 && !memcmp(line, "bootloader", 10);
	if (!off && !sleep && !menu) return false;
	if (keyboard_serial_input()) {
		ui_puts("Use the PicoCalc keyboard for power commands.");
		return true;
	}
	if (menu) {
		ui_puts(power_bootloader());
		return true;
	}
	if (off) ui_puts("Powering off...");
	if (!power_request(off)) ui_puts(off ? "Power-off failed" : "Standby failed");
	return true;
}
