#include "session.h"
#ifndef PC_STORAGE_TEST
#include "hardware/watchdog.h"
#include "pico/binary_info.h"
// Only images offering this protocol opt in during UF2 packaging.
bi_decl(bi_program_feature("PCLANG1"));
#endif
#include "internal.h"
#include "standby_io.h"
extern void keyboard_lcd_restore(unsigned level);
extern int keyboard_lcd_read(bool checkpoint);
#include "volume.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
extern unsigned keyboard_auto_standby(void);
extern void keyboard_set_auto_standby(unsigned seconds);
#define FS (&internal_fs)
#define SETTINGS "/settings"
#define DRAFT "/draft"
#define TEMP "/next"
#define MAGIC 0x31524450u
static bool (*save_editor)(bool);
static bool lines, saved, protected;
static bool transfer(bool write,lfs_file_t *f,void *buf,unsigned len,uint32_t *crc) {
    if (write) {
        if (lfs_file_write(FS,f,buf,len)!=(int)len) return false;
    } else if (lfs_file_read(FS,f,buf,len)!=(int)len) return false;
    *crc=pc_crc(*crc,buf,len);
    return true;
}
typedef struct { uint32_t version, delay, lines; } Settings;
static bool record_io(bool out,const char *name,void *data, unsigned size) {
    lfs_file_t f;
    if (lfs_file_open(FS,&f,name,out ? LFS_O_WRONLY|LFS_O_CREAT|LFS_O_TRUNC : LFS_O_RDONLY)) return false;
    uint32_t crc=0;
    bool ok=transfer(out,&f,data,size,&crc);
    if (out) ok=ok && lfs_file_write(FS,&f,&crc,4)==4;
    else {
        uint32_t check;
        ok=ok && lfs_file_read(FS,&f,&check,4)==4 && crc==check &&
            lfs_file_size(FS,&f)==size+4;
    }
    return lfs_file_close(FS,&f)==0 && ok;
}
// Preserve the original CRC-protected explicit values (FR=0, EN=1).
// The menu can update an inherited choice, never one made with L in F1.
#define HELP_PREF "/help"
enum { CHOSEN_FR, CHOSEN_EN, INHERITED_FR, INHERITED_EN };
static uint32_t help_language;

static bool store_language(uint32_t value) {
    uint32_t back;
    if (help_language == value) return true;
    if (!internal_ready() || !record_io(true, TEMP, &value, sizeof value) ||
        !record_io(false, TEMP, &back, sizeof back) || back != value ||
        lfs_rename(FS, TEMP, HELP_PREF)) return false;
    help_language = value;
    return true;
}

static void init_help(void) {
    uint32_t hint = 0;
#ifndef PC_STORAGE_TEST
    // Consume this one-shot message even if A: is unavailable. Leave the
    // resident command and all scratch words belonging to other protocols alone.
    if (watchdog_hw->scratch[1] == 0x50434c31u) {
        hint = watchdog_hw->scratch[2];
        watchdog_hw->scratch[1] = 0;
        watchdog_hw->scratch[2] = 0;
    }
#endif
    help_language = INHERITED_EN;
    if (internal_ready()) {
        uint32_t value;
        if (record_io(false, HELP_PREF, &value, sizeof value)) {
            if (value > INHERITED_EN) return;
            help_language = value;
            if (value == CHOSEN_FR || value == CHOSEN_EN) return;
        } else {
            // A read failure is not permission to replace a user's choice.
            struct lfs_info st;
            if (lfs_stat(FS, HELP_PREF, &st) != LFS_ERR_NOENT) return;
        }
    }
    if (hint == 0x4c316672u || hint == 0x4c31656eu) {
        uint32_t value = hint == 0x4c316672u ? INHERITED_FR : INHERITED_EN;
        if (!store_language(value)) help_language = value; // Current session only.
    }
}

bool session_help_english(void) {
    return help_language == CHOSEN_EN || help_language == INHERITED_EN;
}

bool session_set_help_english(bool english) {
    return store_language(english ? CHOSEN_EN : CHOSEN_FR);
}

static bool setting_io(bool out,const char *name,Settings *data) {
    return record_io(out,name,data,sizeof *data) && data->version==1 &&
           data->delay<=86400 && data->lines<2;
}

// Keep /settings readable by the previous OS. This independent private
// record uses the same CRC, read-back and atomic rename as the timer.
#define LCD_PREF "/lcd"
static unsigned persisted_lcd, pending_lcd;
static uint32_t last_probe, stable_since;
static bool failed_lcd;
unsigned session_visible_lcd(void) { return pending_lcd>=16 ? pending_lcd : 16; }
static void init_light(void) {
    uint32_t value=0;
    persisted_lcd=internal_ready() && record_io(false,LCD_PREF,&value,sizeof value) &&
                  value>=16 && value<=255 ? value : 16;
    failed_lcd=false;
    pending_lcd=persisted_lcd;
    stable_since=last_probe=standby_ms();
    keyboard_lcd_restore(persisted_lcd);
}
static void save_light(bool force) {
    if (!internal_ready()) return;
    uint32_t now=standby_ms();
    if (!force && now-last_probe<500) return;
    last_probe=now;
    int level=keyboard_lcd_read(force);
    if (level>=16 && level<=255 && pending_lcd!=(unsigned)level) {
        failed_lcd=false;
        pending_lcd=level;
        stable_since=now;
    }
    // A dark panel (including an RD4 stop from standby) is never a
    // preference. Keep the last known visible sample on any failed read.
    if (pending_lcd==persisted_lcd || (!force && (failed_lcd || now-stable_since<1500))) return;
    uint32_t value=pending_lcd,back;
    if (record_io(true,TEMP,&value,sizeof value) &&
        record_io(false,TEMP,&back,sizeof back) && value==back &&
        !lfs_rename(FS,TEMP,LCD_PREF)) persisted_lcd=value;
    // A full volume must not cause a write loop or prevent a clean shutdown.
    else failed_lcd=true;
}

void session_begin(void) {
    lines=saved=protected=false;
    save_editor=NULL;
    bool available=internal_begin();
    init_help();
    init_light();
    if (!available) {
        puts("A: unavailable. Use the SD card.");
        return;
    }
    Settings prefs;
    if (setting_io(false,SETTINGS,&prefs)) {
        keyboard_set_auto_standby(prefs.delay);
        lines=prefs.lines;
    }
    struct lfs_info st;
    int r=lfs_stat(FS,DRAFT,&st);
    saved=r!=LFS_ERR_NOENT;
    protected=saved;
    if (saved && r<0) puts("Draft read error");
}
bool session_available(void) { return internal_ready(); }
static bool update(unsigned delay,bool show) {
    if (keyboard_auto_standby()==delay && lines==show) return true;
    if (delay>86400) return false;
    if (internal_ready()) {
        Settings p={1,delay,show},back;
        if (!setting_io(true,TEMP,&p) || !setting_io(false,TEMP,&back) ||
            memcmp(&back,&p,sizeof p) || lfs_rename(FS,TEMP,SETTINGS)) return false;
    }
    keyboard_set_auto_standby(delay);
    lines=show;
    return true;
}
bool session_setting(unsigned seconds) { return update(seconds,lines); }
bool session_lines(bool enabled) { return update(keyboard_auto_standby(),enabled); }
bool session_show_lines(void) { return lines; }
void session_watch(bool (*cb)(bool)) { save_editor=cb; }
void session_idle(void) { if (save_editor) save_editor(false); save_light(false); }
// Core 0 reads this only while core 1 waits for the power reply.
static char destination;
void session_destination(const char *file) {
    destination=file && *file ? (pc_internal(file) ? 'A':'B') : 0;
}
char session_drive(void) { return destination; }
static unsigned save_error;
unsigned session_error(void) { return save_error; }
bool session_save(bool shutdown) {
    (void)shutdown;
    destination=0;
    bool ok=!save_editor || save_editor(true);
    save_error = ok ? 0 : SAVE_DRAFT;
    if (!volume_sync()) save_error |= SAVE_FILE;
    if (!save_error) save_light(true);
    return !save_error;
}
// A failed LCD write never vetoes power-off. A voluntary switch can wait.
bool session_preferences_saved(void) { return pending_lcd==persisted_lcd; }
bool session_resume(void) { return saved; }
bool session_clear(void) {
    // If restoration failed, the user is closing a different document.
    // Preserve the inaccessible draft and allow the new document to close.
    if (!saved || protected) return true;
    if (lfs_remove(FS,DRAFT)) return false;
    saved=false;
    return true;
}

// Counted rows preserve empty lines and embedded zero bytes. Check the
// envelope before allocating and never regard a truncated read as EOF.
static bool read_session(const char *name,Session *data,SessionInsert add,uint32_t expected) {
    lfs_file_t f;
    if (lfs_file_open(FS,&f,name,LFS_O_RDONLY)) return false;
    uint32_t crc=0,magic,check;
    int length=lfs_file_size(FS,&f);
    bool ok=length>=(int)sizeof *data+8 && transfer(false,&f,&magic,4,&crc) &&
        magic==MAGIC && transfer(false,&f,data,sizeof *data,&crc) &&
        data->rows<=(uint32_t)length/4 && data->name[sizeof data->name-1]==0 &&
        data->y<=data->rows && data->original<=1;
    char buf[128];
    for (unsigned i=0;ok && i<data->rows;i++) {
        uint32_t n;
        if (!transfer(false,&f,&n,4,&crc) || n>(uint32_t)length || n>512*1024 ||
            (i==data->y && data->x>n)) { ok=false; break; }
        if (add) {
            char *line=malloc(n+1);
            ok=line && transfer(false,&f,line,n,&crc) && add(line,n);
            free(line);
        } else {
            while (n && ok) {
                unsigned k=n>sizeof buf?sizeof buf:n;
                ok=transfer(false,&f,buf,k,&crc);
                n-=k;
            }
        }
    }
    ok=ok && lfs_file_read(FS,&f,&check,4)==4 && crc==check &&
        lfs_file_tell(FS,&f)==length && (add || crc==expected);
    return lfs_file_close(FS,&f)==0 && ok;
}
bool session_write(const Session *data,SessionRead get) {
    if (!internal_ready() || protected) return false;
    lfs_file_t f;
    if (lfs_file_open(FS,&f,TEMP,LFS_O_WRONLY|LFS_O_CREAT|LFS_O_TRUNC)) return false;
    uint32_t crc=0,magic=MAGIC;
    bool ok=transfer(true,&f,&magic,4,&crc) && transfer(true,&f,(void *)data,sizeof *data,&crc);
    for (unsigned i=0;ok && i<data->rows;i++) {
        uint32_t n;
        const char *row=get(i,&n);
        ok=transfer(true,&f,&n,4,&crc) && transfer(true,&f,(void *)row,n,&crc);
    }
    ok=ok && lfs_file_write(FS,&f,&crc,4)==4;
    Session back;
    if (lfs_file_close(FS,&f) || !ok || !read_session(TEMP,&back,NULL,crc) ||
        lfs_rename(FS,TEMP,DRAFT)) {
        lfs_remove(FS,TEMP);
        return false;
    }
    saved=true;
    return true;
}
void session_protect(void) { protected=saved; }
bool session_load(Session *s,SessionInsert add) {
    if (!saved || !read_session(DRAFT,s,add,0)) return false;
    protected=false;
    return true;
}
