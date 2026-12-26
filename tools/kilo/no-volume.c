// Legacy removable-card cases exercise the editor with A: unavailable.
#include <stddef.h>
#include "ff.h"
#include "session.h"
#include "standby_io.h"

bool session_lines(bool v) { (void)v; return true; }
bool session_show_lines(void) { return false; }
void session_watch(bool (*cb)(bool)) { (void)cb; }
void session_protect(void) {}
void session_destination(const char *file) { (void)file; }
bool session_clear(void) { return true; }
bool session_write(const Session *s,SessionRead read) { return false; }
bool session_load(Session *s,SessionInsert insert) { return false; }
bool pc_internal(const char *p) { return false; }
FRESULT pc_replace(const char *a,const char *b) { return FR_INVALID_DRIVE; }
uint32_t pc_crc(uint32_t c,const void *buf,size_t len) {
    const uint8_t *p=buf;
    c=~c;
    while(len--) {
        c^=*p++;
        for (int b=0;b<8;b++) c=(c>>1)^(0xedb88320u & -(c&1));
    }
    return ~c;
}
