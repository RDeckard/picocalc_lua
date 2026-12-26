// Memory-backed NOR for the real A: volume. FatFs is mounted separately on B:.
#include <assert.h>
typedef struct { uint8_t id[8]; } pico_unique_board_id_t;
static void pico_get_unique_board_id(pico_unique_board_id_t *id) {
    memcpy(id->id, "browser1", 8);
}
static uint8_t flash[END-START];
static bool layout(void) {
    memset(flash, 255, sizeof flash);
    return true;
}
static const uint8_t *mapped(uint32_t rel) {
    assert(rel >= START && rel < END);
    return flash + (rel - START);
}
static bool change(uint32_t off, const void *data) {
    unsigned n = data ? PAGE : SECTOR;
    assert(off >= BASE + START && off + n <= BASE + END && !(off % n));
    uint8_t *dest = flash + (off - BASE - START);
    if (!data) memset(dest, 255, n);
    else for (unsigned i = 0; i < n; ++i) {
        uint8_t b = ((const uint8_t *)data)[i];
        assert((dest[i] & b) == b);
        dest[i] = b;
    }
    return true;
}
