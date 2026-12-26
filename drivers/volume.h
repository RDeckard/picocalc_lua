#pragma once
#include <stdbool.h>
#include "ff.h"
bool pc_internal(const char *p);
FRESULT pc_open(FIL *,const char *,BYTE);
FRESULT pc_close(FIL *);
FRESULT pc_read(FIL *,void *,UINT,UINT *);
FRESULT pc_write(FIL *,const void *,UINT,UINT *);
FRESULT pc_lseek(FIL *,FSIZE_t);
FRESULT pc_sync(FIL *);
FRESULT pc_opendir(DIR *,const char *);
FRESULT pc_closedir(DIR *);
FRESULT pc_readdir(DIR *,FILINFO *);
FRESULT pc_stat(const char *,FILINFO *);
FRESULT pc_mkdir(const char *);
FRESULT pc_unlink(const char *);
FRESULT pc_rename(const char *,const char *);
FRESULT pc_replace(const char *,const char *);
FRESULT pc_getfree(const char *,DWORD *,FATFS **);
bool volume_sync(void);
#ifndef PC_RAW_FS
#define f_open pc_open
#define f_close pc_close
#define f_read pc_read
#define f_write pc_write
#define f_sync pc_sync
#define f_lseek pc_lseek
#define f_opendir pc_opendir
#define f_readdir pc_readdir
#define f_closedir pc_closedir
#define f_mkdir pc_mkdir
#define f_unlink pc_unlink
#define f_stat pc_stat
#define f_rename pc_rename
#define f_getfree pc_getfree
#endif
