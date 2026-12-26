// Adapt the file operations actually used by the language, Kilo and FM.
// Keep bare paths on the SD. Card removal must never redirect a write.
#define PC_RAW_FS
#include "volume.h"
#include "internal.h"
#include <stdlib.h>
#include <string.h>
#define FS (&internal_fs)
#define N (FF_MAX_LFN + 8)
static FATFS drive;
static FIL *writers[16];
typedef struct {
    lfs_file_t file;
    struct lfs_file_config config;
    char name[];
} Handle;

static FRESULT result(int r) {
    switch (r) {
    case LFS_ERR_NOENT: return FR_NO_FILE;
    case LFS_ERR_EXIST: return FR_EXIST;
    case LFS_ERR_NOTDIR: return FR_NO_PATH;
    case LFS_ERR_NOMEM: return FR_NOT_ENOUGH_CORE;
    case LFS_ERR_NAMETOOLONG: case LFS_ERR_INVAL: return FR_INVALID_NAME;
    case LFS_ERR_NOSPC: case LFS_ERR_FBIG: case LFS_ERR_NOTEMPTY:
    case LFS_ERR_ISDIR: return FR_DENIED;
    case LFS_ERR_BADF: return FR_INVALID_OBJECT;
    default: return r<0 ? FR_DISK_ERR : FR_OK;
    }
}
bool pc_internal(const char *p) { return (*p=='A'||*p=='a') && p[1]==':'; }
static const char *card(const char *p) { return (*p=='B'||*p=='b') && p[1]==':' ? p+2 : p; }
static FRESULT path(const char *p,char *out,bool allow_root) {
    if (!internal_ready()) return FR_NOT_READY;
    p+=2;
    if (*p=='/') ++p;
    if (strlen(p)>FF_MAX_LFN || (!*p && !allow_root)) return FR_INVALID_NAME;
    // Keep /draft and /settings out of the public tree even via ../
    for (const char *q=p;*q;) {
        size_t n=strcspn(q,"/\\:");
        if (!n || (q[n] && q[n]!='/') || (n==1 && q[0]=='.') ||
            (n==2 && !memcmp(q,"..",2))) return FR_INVALID_NAME;
        for (size_t j=0;j<n;j++) if ((unsigned char)q[j]<32) return FR_INVALID_NAME;
        q+=n;
        if (*q) ++q;
    }
    strcpy(out,"/user/");
    strcat(out,p);
    return FR_OK;
}
#define PATH(name,p,root) char name[N]; do { FRESULT rc=path(p,name,root); if(rc) return rc; } while(0)
static Handle *handle(FIL *f) { return (Handle *)f->dir_ptr; }
static bool busy(const char *name) {
    for (size_t i=0;i<16;++i) {
        FIL *w=writers[i];
        if (w && w->obj.fs==&drive && !strcmp(handle(w)->name,name)) return true;
    }
    return false;
}
static void position(FIL *fp) {
    fp->fptr=lfs_file_tell(FS,&handle(fp)->file);
    fp->obj.objsize=lfs_file_size(FS,&handle(fp)->file);
}
static FRESULT open_internal(FIL *fp,const char *p,BYTE mode) {
    PATH(name,p,false);
    if (busy(name)) return FR_LOCKED;
    int flags=(mode&FA_WRITE) ? (mode&FA_READ? LFS_O_RDWR:LFS_O_WRONLY) : LFS_O_RDONLY;
    if (mode&FA_CREATE_NEW) flags|=LFS_O_CREAT|LFS_O_EXCL;
    if (mode&FA_CREATE_ALWAYS) flags|=LFS_O_CREAT|LFS_O_TRUNC;
    if (mode&FA_OPEN_ALWAYS) flags|=LFS_O_CREAT;
    Handle *h=calloc(1,sizeof *h+strlen(name)+1);
    if (!h) return FR_NOT_ENOUGH_CORE;
    strcpy(h->name,name);
    h->config.buffer=fp->buf;
    int r=lfs_file_opencfg(FS,&h->file,name,flags,&h->config);
    if (r<0) { free(h); return result(r); }
    if ((mode&FA_OPEN_APPEND)==FA_OPEN_APPEND) {
        r=lfs_file_seek(FS,&h->file,0,LFS_SEEK_END);
        if (r<0) { lfs_file_close(FS,&h->file); free(h); return result(r); }
    }
    fp->dir_ptr=(BYTE *)h;
    fp->obj.fs=&drive;
    fp->flag=mode;
    position(fp);
    return FR_OK;
}
FRESULT pc_open(FIL *fp,const char *p,BYTE mode) {
    memset(fp,0,sizeof *fp);
    size_t i=0;
    if (mode&FA_WRITE) {
        while (i<16 && writers[i]) ++i;
        if (i==16) return FR_TOO_MANY_OPEN_FILES;
    }
    FRESULT r=pc_internal(p) ? open_internal(fp,p,mode) : f_open(fp,card(p),mode);
    if (!r && (mode&FA_WRITE)) writers[i]=fp;
    return r;
}
FRESULT pc_close(FIL *fp) {
    for (size_t i=0;i<16;i++) if (writers[i]==fp) writers[i]=NULL;
    if (fp->obj.fs!=&drive) return f_close(fp);
    Handle *h=handle(fp);
    FRESULT rc=result(lfs_file_close(FS,&h->file));
    free(h);
    fp->dir_ptr=NULL;
    fp->obj.fs=NULL;
    return rc;
}
FRESULT pc_sync(FIL *fp) {
    if (fp->obj.fs!=&drive) return f_sync(fp);
    return fp->err ? fp->err : result(lfs_file_sync(FS,&handle(fp)->file));
}
bool volume_sync(void) {
    bool ok=true;
    for (size_t i=0;i<16;i++)
        if (writers[i] && pc_sync(writers[i])!=FR_OK) ok=false;
    return ok;
}
FRESULT pc_read(FIL *fp,void *buf,UINT n,UINT *got) {
    *got=0;
    if (fp->obj.fs!=&drive) return f_read(fp,buf,n,got);
    if (!(fp->flag&FA_READ)) return FR_DENIED;
    int r=lfs_file_read(FS,&handle(fp)->file,buf,n);
    if (r<0) return fp->err=result(r);
    *got=r;
    position(fp);
    return FR_OK;
}
FRESULT pc_write(FIL *fp,const void *buf,UINT n,UINT *done) {
    *done=0;
    if (fp->obj.fs!=&drive) return f_write(fp,buf,n,done);
    if (!(fp->flag&FA_WRITE)) return FR_DENIED;
    int r=lfs_file_write(FS,&handle(fp)->file,buf,n);
    if (r<0) return fp->err=result(r);
    *done=r;
    position(fp);
    return FR_OK;
}
FRESULT pc_lseek(FIL *fp,FSIZE_t off) {
    if (fp->obj.fs!=&drive) return f_lseek(fp,off);
    if (off>LFS_FILE_MAX) return FR_INVALID_PARAMETER;
    if (!(fp->flag&FA_WRITE) && off>f_size(fp)) off=f_size(fp);
    int r=lfs_file_seek(FS,&handle(fp)->file,off,LFS_SEEK_SET);
    if (r<0) return result(r);
    position(fp);
    return FR_OK;
}
static void describe(FILINFO *to,const struct lfs_info *from) {
    if (!to) return;
    memset(to,0,sizeof *to);
    to->fattrib=from->type==LFS_TYPE_DIR ? AM_DIR : AM_ARC;
    to->fsize=from->size;
    strcpy(to->fname,from->name);
}
FRESULT pc_stat(const char *p,FILINFO *i) {
    if (!pc_internal(p)) return f_stat(card(p),i);
    PATH(name,p,true);
    struct lfs_info inf;
    int r=lfs_stat(FS,name,&inf);
    if (!r) describe(i,&inf);
    return result(r);
}
FRESULT pc_opendir(DIR *d,const char *p) {
    if (!pc_internal(p)) return f_opendir(d,card(p));
    PATH(name,p,true);
    lfs_dir_t *dir=calloc(1,sizeof *dir);
    if (!dir) return FR_NOT_ENOUGH_CORE;
    int r=lfs_dir_open(FS,dir,name);
    if (r<0) { free(dir); return result(r); }
    d->obj.fs=&drive;
    d->dir=(BYTE *)dir;
    return FR_OK;
}
FRESULT pc_closedir(DIR *d) {
    if (d->obj.fs!=&drive) return f_closedir(d);
    int r=lfs_dir_close(FS,(lfs_dir_t *)d->dir);
    free(d->dir);
    d->dir=NULL;
    d->obj.fs=NULL;
    return result(r);
}
FRESULT pc_readdir(DIR *d,FILINFO *to) {
    if (d->obj.fs!=&drive) return f_readdir(d,to);
    if (!to) return result(lfs_dir_rewind(FS,(lfs_dir_t *)d->dir));
    struct lfs_info inf;
    int r;
    do r=lfs_dir_read(FS,(lfs_dir_t *)d->dir,&inf);
    while (r>0 && (!strcmp(inf.name,".")||!strcmp(inf.name,"..")));
    if (r>0) describe(to,&inf);
    else to->fname[0]=0;
    return result(r);
}
FRESULT pc_mkdir(const char *p) {
    if (!pc_internal(p)) return f_mkdir(card(p));
    PATH(name,p,false);
    return result(lfs_mkdir(FS,name));
}
FRESULT pc_unlink(const char *p) {
    if (!pc_internal(p)) return f_unlink(card(p));
    PATH(name,p,false);
    return busy(name)?FR_LOCKED:result(lfs_remove(FS,name));
}
FRESULT pc_replace(const char *a,const char *b) {
    if (!pc_internal(a)||!pc_internal(b)) return FR_INVALID_DRIVE;
    PATH(from,a,false);
    PATH(to,b,false);
    if (busy(from)||busy(to)) return FR_LOCKED;
    return result(lfs_rename(FS,from,to));
}
FRESULT pc_rename(const char *a,const char *b) {
    if (pc_internal(a)!=pc_internal(b)) return FR_INVALID_DRIVE;
    if (!pc_internal(a)) return f_rename(card(a),card(b));
    FRESULT r=pc_stat(b,NULL);
    return !r?FR_EXIST:r==FR_NO_FILE?pc_replace(a,b):r;
}
FRESULT pc_getfree(const char *p,DWORD *free,FATFS **out) {
    if (!pc_internal(p)) return f_getfree(card(p),free,out);
    if (!internal_ready()) return FR_NOT_READY;
    int used=lfs_fs_size(FS);
    if (used<0) return result(used);
    drive.csize=8;
    drive.n_fatent=FS->block_count+2;
    *free=(uint32_t)used<FS->block_count ? FS->block_count-used:0;
    *out=&drive;
    return FR_OK;
}
