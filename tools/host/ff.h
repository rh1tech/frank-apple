/* frank-apple — tools/host_render: FatFs on stdio, rooted at $SD (default .) */
#pragma once
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
typedef unsigned int UINT;
typedef uint32_t FSIZE_t;
typedef enum { FR_OK = 0, FR_NO_FILE = 4 } FRESULT;
typedef struct { FILE *fp; } FIL;
typedef struct { DIR *d; char path[512]; } FFDIR;
typedef struct { FSIZE_t fsize; uint8_t fattrib; char fname[256]; } FILINFO;
#define FA_READ 1
#define AM_HID 0x02
#define AM_SYS 0x04
#define AM_DIR 0x10
FRESULT f_open(FIL *f, const char *path, int mode);
FRESULT f_read(FIL *f, void *buf, UINT n, UINT *got);
FRESULT f_lseek(FIL *f, FSIZE_t pos);
FRESULT f_close(FIL *f);
FRESULT f_unlink(const char *path);
FRESULT f_stat(const char *path, FILINFO *fi);
FRESULT f_opendir(FFDIR *d, const char *path);
FRESULT f_readdir(FFDIR *d, FILINFO *fi);
FRESULT f_closedir(FFDIR *d);
FSIZE_t f_size(FIL *f);
