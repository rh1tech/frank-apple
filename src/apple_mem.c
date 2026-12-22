/*
 * apple_mem.c - the emulator's SRAM lent to the menus' screen (apple_mem.h)
 *
 * SPDX-License-Identifier: MIT
 */
#include "apple_mem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frank/platform.h"
#include "hardware/sync.h"
#include "mii.h"
#include "pico.h"

#define ROW 640
#define ROWS 480
#define MAX_REG 4

/* frank_video_adapter.c: the frames and the 80-column text */
extern uint8_t *apple_video_memory(size_t *n);
/* mii.c: the pages of the Apple's RAM in SRAM */
extern uint8_t *mii_ram_cache(size_t *n);
extern void *frank_sram_malloc(size_t n);

static struct {
    uint8_t *p;
    size_t n;
} reg[MAX_REG];
static int nreg;
static uint8_t *rows[ROWS];   /* read by the line interrupt */
static uint8_t *aside, *temp;
static bool is_out;

static void add(uint8_t *p, size_t n)
{
    if (!p || n < ROW || nreg >= MAX_REG) return;
    reg[nreg].p = p;
    reg[nreg++].n = n;
}

void apple_mem_init(void)
{
    if (nreg) return;
    size_t n;
    uint8_t *p = apple_video_memory(&n);
    add(p, n);
    p = mii_ram_cache(&n);
    add(p, n);
}

uint8_t *__not_in_flash_func(apple_mem_row)(int y) { return rows[y]; }

/* the rows over the stretches in turn; the rest from a block of the
 * heap */
static bool build_rows(void)
{
    int y = 0;
    for (int i = 0; i < nreg && y < ROWS; i++)
        for (size_t o = 0; o + ROW <= reg[i].n && y < ROWS; o += ROW) rows[y++] = reg[i].p + o;
    if (y < ROWS) {
        temp = frank_sram_malloc((size_t)(ROWS - y) * ROW);
        if (!temp) {
            printf("menus: %d rows of the screen, no SRAM for the other %d\n", y, ROWS - y);
            return false;
        }
        for (int k = 0; y < ROWS; k++) rows[y++] = temp + k * ROW;
    }
    return true;
}

bool apple_mem_out(void)
{
    if (is_out) return true;
    if (!aside) {
        size_t need = 0;
        for (int i = 0; i < nreg; i++) need += reg[i].n;
        aside = frank_psram_malloc(need);
    }
    if (!aside) {
        printf("menus: no PSRAM to put the emulator aside\n");
        return false;
    }
    if (!build_rows()) return false;
    size_t o = 0;
    for (int i = 0; i < nreg; o += reg[i].n, i++) memcpy(aside + o, reg[i].p, reg[i].n);
    is_out = true;
    return true;
}

void apple_mem_in(void)
{
    if (!is_out) return;
    size_t o = 0;
    for (int i = 0; i < nreg; o += reg[i].n, i++) memcpy(reg[i].p, aside + o, reg[i].n);
    free(temp);
    temp = NULL;
    __dmb();
    is_out = false;
}

bool apple_mem_is_out(void) { return is_out; }

const void *apple_mem_aside(const void *p)
{
    const uint8_t *b = p;
    if (!is_out) return p;
    size_t o = 0;
    for (int i = 0; i < nreg; o += reg[i].n, i++)
        if (b >= reg[i].p && b < reg[i].p + reg[i].n) return aside + o + (b - reg[i].p);
    return p;
}
