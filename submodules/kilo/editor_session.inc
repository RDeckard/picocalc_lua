// Accessed only from the editor or its core-1 idle hook. No I/O inside
// interrupts, no copy of the complete source in SRAM.
#include "session.h"
#include "standby_io.h"
#include "internal.h"
static int last_edit, last_x, last_y, observed;
static uint32_t changed, original_crc;
static bool warned, draft_warning;
static const char *row_source(unsigned i,uint32_t *size) {
    *size=E.row[i].size;
    return E.row[i].chars;
}
static bool row_insert(char *row,uint32_t n) {
    return editorInsertRow(E.numrows,row,n) && !E.nomem;
}
static bool fingerprint(const char *path,uint32_t *crc) {
    FIL f;
    if (f_open(&f,path,FA_READ)!=FR_OK) return false;
    *crc=0;
    bool ok=true;
    while (!f_eof(&f)) {
        uint8_t b[256]; UINT n;
        if (f_read(&f,b,sizeof b,&n)!=FR_OK || !n) { ok=false; break; }
        *crc=pc_crc(*crc,b,n);
    }
    return f_close(&f)==FR_OK && ok;
}
static bool checkpoint(bool force) {
    if (force) session_destination(E.filename);
    if (!E.dirty) return true;
    if (last_edit==E.dirty && (!force || (E.cx==last_x && E.cy==last_y))) return true;
    uint32_t now=standby_ms();
    if (observed!=E.dirty) { observed=E.dirty; changed=now; warned=false; }
    if (!force && (warned || now-changed<2000)) return true;
    Session s={E.numrows,E.cx,E.cy,E.has_file,original_crc,{0}};
    bool ok=!E.filename || strlen(E.filename)<sizeof s.name;
    if (ok && E.filename) strcpy(s.name,E.filename);
    if (!ok || !session_write(&s,row_source)) {
        if (!warned) draft_warning=true;
        warned=true;
        return false;
    }
    draft_warning=warned=false;
    last_edit=E.dirty; last_x=E.cx; last_y=E.cy;
    return true;
}
static const char *restore_editor(void) {
    Session s;
    if (!session_load(&s,row_insert)) return "Cannot read draft. Original preserved.";
    if (s.name[0]) {
        E.filename=kilo_realloc(NULL,strlen(s.name)+1);
        if (!E.filename) { session_protect(); return "not enough memory"; }
        strcpy(E.filename,s.name);
        E.has_file=s.original && fingerprint(E.filename,&original_crc) && original_crc==s.original_crc;
        if (E.has_file) fm_remember(E.filename);
        editorSelectSyntaxHighlight();
    }
    E.dirty=last_edit=observed=1;
    E.cx=last_x=s.y==s.rows ? 0:s.x;
    E.cy=last_y=s.y;
    return NULL;
}
