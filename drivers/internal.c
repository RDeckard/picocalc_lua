// XIP offsets are relative to the application. SDK erase/program offsets
// are physical. A volume belongs to exactly one board and one OS.
#include "internal.h"
#include <string.h>
#if PICO_RP2040
#define START 0x100000u
#define END   0x1fc000u
#define MODEL 1
#define BASE  0u
#elif PICO_RP2350
#define START 0x128000u
#define END   0x3fe000u
#define MODEL 2
#define BASE  0x2000u
#else
#error "Unsupported target"
#endif
#define SECTOR 4096u
#define PAGE 256u
#define BLOCKS ((END-START)/SECTOR-1)
#ifdef PC_LUA
#define OWNER 'L'
#else
#define OWNER 'R'
#endif
#ifdef PC_STORAGE_TEST
#include "test_flash.h"
#else
#include "pico/unique_id.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "multicore.h"
#if PICO_RP2350
#include "hardware/structs/qmi.h"
#endif
_Static_assert(BASE+END <= PICO_FLASH_SIZE_BYTES, "volume out of flash");
static const uint8_t *mapped(uint32_t rel) { return (const uint8_t *)(XIP_BASE+rel); }
static bool layout(void) {
    extern char __flash_binary_end;
    if ((uintptr_t)&__flash_binary_end > XIP_BASE+START-PAGE) return false;
#if PICO_RP2350
    uint32_t map = qmi_hw->atrans[0];
    if (((map & QMI_ATRANS0_BASE_BITS) >> QMI_ATRANS0_BASE_LSB) != BASE/SECTOR ||
        ((map & QMI_ATRANS0_SIZE_BITS) >> QMI_ATRANS0_SIZE_LSB) < END/SECTOR) return false;
#endif
    return get_core_num() == 1;
}

// Core 0 already owns the SIO FIFO IRQ for graphics. Use its ordered
// queue instead of installing a competing SDK lockout IRQ handler.
static volatile uint32_t parked;
void __no_inline_not_in_flash_func(flash_park_core0)(void) {
    uint32_t irq = save_and_disable_interrupts();
    __dmb();
    parked = 1;
    while (parked == 1) __asm volatile ("nop");
    __dmb();
    parked = 0;
    restore_interrupts(irq);
}
static bool change(uint32_t physical, const void *data) {
    if (get_core_num()!=1 || physical < BASE+START || physical >= BASE+END ||
        (physical % (data ? PAGE : SECTOR))) return false;
    // The program source can itself reside in XIP. Always stage it in SRAM.
    static uint32_t page[PAGE/4];
    if (data) memcpy(page,data,PAGE);
    uint32_t irq = save_and_disable_interrupts();
    multicore_fifo_push_blocking_inline(FIFO_FLASH_PARK);
    while (parked != 1) tight_loop_contents();
    __dmb();
    if (data) flash_range_program(physical,(const uint8_t *)page,PAGE);
    else flash_range_erase(physical,SECTOR);
    __dmb();
    parked = 2;
    while (parked) __asm volatile ("nop");
    restore_interrupts(irq);
    return true;
}
#endif

lfs_t internal_fs;
static bool ready;
bool internal_ready(void) { return ready; }
uint32_t pc_crc(uint32_t crc, const void *ptr, size_t n) {
    const uint8_t *p=ptr;
    crc=~crc;
    while (n--) {
        crc ^= *p++;
        for (int bit=0;bit<8;bit++) crc=(crc>>1) ^ ((0u-(crc&1u))&0xedb88320u);
    }
    return ~crc;
}
static bool erased(uint32_t pos, uint32_t n) {
    const uint8_t *p=mapped(pos);
    while (n--) if (*p++!=255) return false;
    return true;
}
static int read_block(const struct lfs_config *c, lfs_block_t b, lfs_off_t off, void *p, lfs_size_t n) {
    (void)c;
    if (b>=BLOCKS || off>SECTOR || n>SECTOR-off) return LFS_ERR_IO;
    memcpy(p,mapped(START+(b+1)*SECTOR+off),n);
    return 0;
}
static int program_block(const struct lfs_config *c, lfs_block_t b, lfs_off_t off, const void *p, lfs_size_t n) {
    (void)c;
    if (b>=BLOCKS || off>SECTOR || n>SECTOR-off || off%PAGE || n%PAGE) return LFS_ERR_IO;
    uint32_t pos=START+(b+1)*SECTOR+off;
    for (uint32_t i=0;i<n;i+=PAGE) {
        const uint8_t *src=(const uint8_t *)p+i;
        if (!change(BASE+pos+i,src) || memcmp(mapped(pos+i),src,PAGE)) return LFS_ERR_IO;
    }
    return 0;
}
static int erase_block(const struct lfs_config *c,lfs_block_t b) {
    (void)c;
    if (b>=BLOCKS) return LFS_ERR_IO;
    uint32_t pos=START+(b+1)*SECTOR;
    if (erased(pos,SECTOR)) return 0;
    return change(BASE+pos,NULL) && erased(pos,SECTOR) ? 0 : LFS_ERR_IO;
}
static int barrier(const struct lfs_config *c) { (void)c; return 0; }
static uint8_t readbuf[PAGE],progbuf[PAGE],look[32];
static const struct lfs_config cfg={
    .read=read_block,.prog=program_block,.erase=erase_block,.sync=barrier,
    .read_size=16,.prog_size=PAGE,.block_size=SECTOR,.block_count=BLOCKS,
    .block_cycles=200,.cache_size=PAGE,.lookahead_size=sizeof look,
    .read_buffer=readbuf,.prog_buffer=progbuf,.lookahead_buffer=look,
};
bool internal_begin(void) {
    ready=false;
    if (!layout()) return false;
    uint8_t h[PAGE];
    memset(h,255,sizeof h);
    memcpy(h,"PCALFS01",8);
    h[8]=OWNER; h[9]=MODEL;
    uint32_t bytes=END-START;
    memcpy(h+12,&bytes,4);
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    memcpy(h+16,id.id,8);
    uint32_t crc=pc_crc(0,h,24);
    memcpy(h+24,&crc,4);
    if (erased(START,END-START)) {
        if (lfs_format(&internal_fs,&cfg) || !change(BASE+START,h)) return false;
    }
    // Never reformat on a mount error, even with a valid board marker.
    if (memcmp(h,mapped(START),PAGE) || !erased(START+PAGE,SECTOR-PAGE) ||
        lfs_mount(&internal_fs,&cfg)) return false;
    struct lfs_info st;
    int r=lfs_stat(&internal_fs,"/user",&st);
    if (r==LFS_ERR_NOENT) r=lfs_mkdir(&internal_fs,"/user");
    else if (!r && st.type!=LFS_TYPE_DIR) return false;
    return ready=r==0;
}
