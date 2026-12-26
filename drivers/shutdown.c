#include "shutdown.h"
#include "standby_io.h"
#include <stdatomic.h>

enum { QUERY=0x14, WRITE=0x94, CLAIM=0x61, DONE=0x62, CANCEL=0x63, DISARM=0x64 };
enum { AVAILABLE=0xd8, CLAIMED, REQUEST, ACK };
static atomic_uint state;
static atomic_bool registered;
static bool reported;
static uint32_t next_probe, next_renew, requested_at;

// RD3 and the recovery loader can answer 0x14. Validate both bytes.
static int exchange(int op) {
    int reply = standby_exchange(op ? WRITE : QUERY, op);
    int status = reply >> 8;
    return reply >= 0 && (reply & 255) == QUERY &&
           status >= AVAILABLE && status <= ACK ? status : -1;
}

bool shutdown_enabled(void) { return atomic_load(&registered); }
bool shutdown_requested(void) { return atomic_load(&state) == SD_REQUEST; }
bool shutdown_pending(void) { return atomic_load(&state) != SD_IDLE; }
uint32_t shutdown_elapsed(void) { return standby_ms() - requested_at; }

static Shutdown observe(int r) {
    // A stuck cut must not trap the user in an endless series of warnings.
    // Wait for a new online state before treating another edge as fresh.
    if (r == AVAILABLE || r == CLAIMED) reported = false;
    if (reported && (r == ACK || r == REQUEST)) return SD_UNKNOWN;
    if (r == ACK || (shutdown_enabled() && r == REQUEST)) {
        if (!shutdown_pending()) requested_at = standby_ms();
        atomic_store(&state, r == ACK ? SD_COMMITTED : SD_REQUEST);
    }
    return atomic_load(&state);
}

void shutdown_tick(bool force) {
    uint32_t now = standby_ms();
    if (shutdown_pending() || (!force && (int32_t)(now - next_probe) < 0)) return;
    extern atomic_bool volatile i2c_in_use;
    if (atomic_exchange(&i2c_in_use, true)) return;
    int r = exchange(0);
    // A new Pico session discards the previous lease and any stale request.
    if (!shutdown_enabled() && (r == REQUEST || r == CLAIMED || r == AVAILABLE))
        r = exchange(DISARM);
    if (r == AVAILABLE || (r == CLAIMED && (int32_t)(now-next_renew) >= 0)) {
        r = exchange(CLAIM);
        if (r == CLAIMED) {
            atomic_store(&registered, true);
            next_renew = now + 2000;
        }
    }
    observe(r);
    next_probe = now + (shutdown_enabled() ? 300 : 3000);
    atomic_store(&i2c_in_use, false);
}

// Fresh, exclusive probe immediately before touching a light. No write on
// an unknown signature. A failed transfer must not look like a short press.
Shutdown shutdown_check(void) {
    if (shutdown_pending() || !shutdown_enabled()) return atomic_load(&state);
    for (int i = 0; i < 3; ++i) {
        int r = exchange(0);
        if (r == CLAIMED || r == REQUEST || r == ACK) return observe(r);
        if (r == AVAILABLE) {
            r = exchange(CLAIM);
            if (r == CLAIMED || r == REQUEST || r == ACK) return observe(r);
        }
    }
    requested_at = standby_ms();
    atomic_store(&state, SD_UNKNOWN);
    return SD_UNKNOWN;
}

// Core 0 only, with the scanner paused. Older controllers never claimed a
// lease. A live power request takes precedence over a voluntary reboot.
bool shutdown_disarm(void) {
    if (shutdown_pending()) return false;
    if (!shutdown_enabled()) return true;
    for (int attempt = 0; attempt < 3; ++attempt) {
        int r = exchange(0);
        if (r == CLAIMED) r = exchange(DISARM);
        if (r == AVAILABLE) {
            atomic_store(&registered, false);
            return true;
        }
        if (r == REQUEST || r == ACK) {
            observe(r);
            return false;
        }
    }
    // A lost reply can hide a successful DISARM. Recheck our lease promptly.
    next_probe = standby_ms();
    return false;
}

Shutdown shutdown_answer(bool saved) {
    if (atomic_load(&state) == SD_COMMITTED) return SD_COMMITTED;
    bool sent = false;
    // A lost write reply can mean the BIOS has already acted. Query again
    // before each retry. A later idle status cannot acknowledge a commit.
    for (int attempt = 0; attempt < 4; ++attempt) {
        int r = exchange(0);
        if (r == REQUEST && attempt < 3) {
            sent = true;
            r = exchange(saved ? DONE : CANCEL);
        }
        if (r == ACK) return SD_COMMITTED;
        if (!saved && sent && r == CLAIMED) return SD_CANCELLED;
        if (r == CLAIMED || r == AVAILABLE) return SD_STOPPED;
    }
    return SD_UNKNOWN;
}

void shutdown_finish(Shutdown result) {
    reported = result == SD_COMMITTED || result == SD_UNKNOWN;
    atomic_store(&state, SD_IDLE);
    next_probe = standby_ms();
}
