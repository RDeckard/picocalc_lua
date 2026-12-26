#include <stddef.h>
#include "fs.h"
#ifdef PC_STORAGE
#include "volume.h"
#endif

// Both the file browser and the language binding use this path. Only an
// output created here can ever be removed, even for FAT case/alias matches.
const char *fs_copy_file(const char *from, const char *to, void *buffer, UINT capacity) {
    FIL src, dest;
    FRESULT result = f_open(&src, from, FA_READ);
    if (result != FR_OK) return fs_error_strings[result];
    result = f_open(&dest, to, FA_CREATE_NEW | FA_WRITE);
    if (result != FR_OK) {
        f_close(&src);
        // FatFs also returns FR_DENIED for an existing folder or read-only file.
        if (result == FR_EXIST || (result == FR_DENIED && f_stat(to, NULL) == FR_OK))
            return "Already exists";
        return fs_error_strings[result];
    }

    const char *error = NULL;
    while (!f_eof(&src)) {
        UINT got, written;
        result = f_read(&src, buffer, capacity, &got);
        if (result != FR_OK || !got) {
            error = result == FR_OK ? "Short read" : fs_error_strings[result];
            break;
        }
        result = f_write(&dest, buffer, got, &written);
        if (result != FR_OK || written != got) {
            // FatFs returns FR_OK and a short write when the card fills up.
            error = result == FR_OK ? "The card is full" : fs_error_strings[result];
            break;
        }
    }
    f_close(&src);
    result = f_close(&dest);
    if (!error && result != FR_OK) error = fs_error_strings[result];
    if (error && f_unlink(to) != FR_OK) return "Copy failed. Check partial file";
    return error;
}
