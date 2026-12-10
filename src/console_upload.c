#include "console_upload.h"
#include "ff.h"
#include "frank/platform.h"
#include "pico/stdlib.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRANSFER_BLOCK 512
#define TRANSFER_LIMIT (16u * 1024u * 1024u)
#define TRANSFER_PATH 192

static bool parse_number(const char **input, int base, uint32_t *value)
{
    while (**input == ' ') ++*input;
    if (**input == '-' || **input == '+') return false;
    char *end;
    errno = 0;
    unsigned long number = strtoul(*input, &end, base);
    if (errno || end == *input || *end != ' ' || number > UINT32_MAX)
        return false;
    *value = number;
    *input = end + 1;
    return true;
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, unsigned size)
{
    for (unsigned i = 0; i < size; i++) {
        crc ^= data[i];
        for (unsigned b = 0; b < 8; b++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return crc;
}

void apple_console_upload(const char *args)
{
    uint32_t size, expected;
    if (!parse_number(&args, 10, &size) || !parse_number(&args, 16, &expected) ||
        size > TRANSFER_LIMIT || args[0] != '/' || strlen(args) >= TRANSFER_PATH) {
        printf("UPLOAD ERROR expected SIZE CRC32 /PATH (max 16 MiB)\n");
        return;
    }
    for (const char *p = args; *p; p++)
        if ((unsigned char)*p < 32 || (unsigned char)*p >= 127 || *p == '~') {
            printf("UPLOAD ERROR invalid path\n");
            return;
        }
    FILINFO info;
    FRESULT result = f_stat(args, &info);
    if (result != FR_NO_FILE) {
        printf("UPLOAD ERROR destination exists or cannot be checked (%d)\n", result);
        return;
    }
    char partial[TRANSFER_PATH + 8];
    snprintf(partial, sizeof(partial), "%s.upload", args);
    FIL file;
    result = f_open(&file, partial, FA_CREATE_NEW | FA_WRITE);
    if (result != FR_OK) {
        printf("UPLOAD ERROR cannot create temporary file (%d)\n", result);
        return;
    }
    bool opened = true;
    uint8_t block[TRANSFER_BLOCK];
    absolute_time_t total_timeout = make_timeout_time_ms(120000);
    printf("UPLOAD READY %u\n", TRANSFER_BLOCK);
    fflush(stdout);
    for (uint32_t offset = 0; offset < size;) {
        UINT count = size - offset < TRANSFER_BLOCK ? size - offset : TRANSFER_BLOCK;
        absolute_time_t timeout = make_timeout_time_ms(5000);
        for (UINT i = 0; i < count;) {
            frank_watchdog_feed();
            if (time_reached(timeout) || time_reached(total_timeout)) {
                printf("UPLOAD ERROR timeout at %lu\n", (unsigned long)(offset + i));
                goto fail;
            }
            int c = getchar_timeout_us(1000);
            if (c >= 0) block[i++] = (uint8_t)c;
        }
        UINT written = 0;
        result = f_write(&file, block, count, &written);
        if (result != FR_OK || written != count) {
            printf("UPLOAD ERROR write (%d, %u/%u)\n", result, written, count);
            goto fail;
        }
        offset += count;
        printf("UPLOAD ACK %lu\n", (unsigned long)offset);
        fflush(stdout);
    }
    result = f_close(&file);
    opened = false;
    if (result != FR_OK) {
        printf("UPLOAD ERROR close (%d)\n", result);
        goto fail;
    }
    result = f_open(&file, partial, FA_READ);
    if (result != FR_OK) {
        printf("UPLOAD ERROR verification open (%d)\n", result);
        goto fail;
    }
    opened = true;
    uint32_t crc = UINT32_MAX;
    for (uint32_t offset = 0; offset < size;) {
        UINT count = size - offset < TRANSFER_BLOCK ? size - offset : TRANSFER_BLOCK;
        UINT got = 0;
        frank_watchdog_feed();
        result = f_read(&file, block, count, &got);
        if (result != FR_OK || got != count) {
            printf("UPLOAD ERROR readback (%d, %u/%u)\n", result, got, count);
            goto fail;
        }
        crc = crc32_update(crc, block, count);
        offset += count;
    }
    result = f_close(&file);
    opened = false;
    if (result != FR_OK || ~crc != expected) {
        printf("UPLOAD ERROR verification (%d, %08lx)\n", result, (unsigned long)~crc);
        goto fail;
    }
    result = f_rename(partial, args);
    if (result != FR_OK) {
        printf("UPLOAD ERROR rename (%d)\n", result);
        goto fail;
    }
    printf("UPLOAD DONE %lu %08lx\n", (unsigned long)size, (unsigned long)expected);
    return;

fail:
    if (opened) {
        result = f_close(&file);
        if (result != FR_OK) printf("UPLOAD ERROR cleanup close (%d)\n", result);
    }
    result = f_unlink(partial);
    if (result != FR_OK) printf("UPLOAD ERROR removing temporary file (%d)\n", result);
}
