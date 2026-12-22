/*
 * frank-apple — what a disk image is to an Apple (see appleinfo.h)
 *
 * Every image is read a sector at a time, by track and DOS 3.3 logical
 * sector: a sector image from its place in the file (DOS or ProDOS order),
 * a track image (NIB, WOZ, BDSK) by finding the sector's address field in
 * the track's nibbles and undoing the 6-and-2 coding. The last track read
 * is kept.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "appleinfo.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "ui_hal.h"

#define TRACKS 35
#define TRACK_MAX 6656         /* a NIB's track, and the most a WOZ or a BDSK has */

typedef enum { IMG_SECTORS, IMG_NIB, IMG_WOZ, IMG_BDSK } img_t;

static appleinfo_t *S;

static struct {
    FIL f;
    uint32_t size;
    img_t img;
    bool prodos;               /* IMG_SECTORS: in ProDOS's order */
    int woz;                   /* 1 or 2 */
    int track;                 /* the one in data, -1: none */
    uint32_t have;             /* its sectors that were read (a bit each) */
} D UI_PSRAM_BSS;
static uint8_t raw[TRACK_MAX] UI_PSRAM_BSS;             /* a track's bits */
static uint8_t nib[TRACK_MAX * 2] UI_PSRAM_BSS;         /* its nibbles, twice round */
static uint8_t data[16][256] UI_PSRAM_BSS;              /* by DOS's logical sector */
static uint8_t tmap[160] UI_PSRAM_BSS;

af_kind_t appleinfo_kind(const char *name) {
    static const char *const exts[] = {".dsk", ".do", ".po", ".nib", ".woz", ".bdsk"};
    const char *e = strrchr(name, '.');
    for (unsigned i = 0; e && i < sizeof exts / sizeof exts[0]; i++)
        if (!strcasecmp(e, exts[i])) return AF_DISK;
    return AF_OTHER;
}

static bool read_at(uint32_t off, void *buf, unsigned n) {
    UINT got = 0;
    return f_lseek(&D.f, off) == FR_OK && f_read(&D.f, buf, n, &got) == FR_OK && got == n;
}

static unsigned le16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

/* DOS's logical sector <-> its place in a file in ProDOS's order: the same
 * both ways */
static int swap_order(int s) { return s == 0 || s == 15 ? s : 15 - s; }

/* ---- a track's nibbles ---- */

/* the bits, high first, from bit 0 round to it again: a nibble starts at a 1 */
static int bits_to_nibbles(uint32_t bits) {
    int n = 0;
    uint8_t v = 0;
    uint32_t p = 0;
    for (uint32_t i = 0; i < bits * 2 && n < (int)sizeof nib; i++) {
        v = (uint8_t)(v << 1 | (raw[p >> 3] >> (7 - (p & 7)) & 1));
        if (++p == bits) p = 0;
        if (v & 0x80) nib[n++] = v, v = 0;
    }
    return n;
}

static int track_nibbles(int t) {
    if (D.img == IMG_NIB) {
        if (!read_at((uint32_t)t * TRACK_MAX, nib, TRACK_MAX)) return 0;
        memcpy(nib + TRACK_MAX, nib, TRACK_MAX);
        return TRACK_MAX * 2;
    }
    if (D.img == IMG_BDSK) {
        uint8_t h[4];
        const uint32_t o = 8 + (uint32_t)t * (4 + TRACK_MAX);
        if (!read_at(o, h, 4)) return 0;
        const uint32_t bits = le32(h);
        if (!bits || bits > TRACK_MAX * 8 || !read_at(o + 4, raw, TRACK_MAX)) return 0;
        return bits_to_nibbles(bits);
    }
    /* WOZ: the TMAP chunk at 80, the track's place after it */
    const uint8_t k = tmap[t * 4];
    if (k == 0xFF) return 0;
    uint8_t h[8];
    uint32_t off, bits;
    if (D.woz == 1) {
        off = 256 + (uint32_t)k * 6656;
        if (!read_at(off + 6648, h, 2)) return 0;
        bits = le16(h);
        if (!bits || bits > 6646 * 8) return 0;
    } else {
        if (!read_at(256 + (uint32_t)k * 8, h, 8)) return 0;
        off = le16(h) * 512u;
        bits = le32(h + 4);
        if (!off || !bits || bits > TRACK_MAX * 8) return 0;
    }
    return read_at(off, raw, (bits + 7) / 8) ? bits_to_nibbles(bits) : 0;
}

/* 6-and-2: a disk nibble's six bits, 0xFF: not one */
static uint8_t six(uint8_t n) {
    static uint8_t back[256] UI_PSRAM_BSS;
    static bool made;
    if (!made) {
        /* the 64 bytes with bit 7 set, two 1s side by side in bits 0..6, no
         * two 0s side by side twice; AA and D5 are the marks' */
        memset(back, 0xFF, sizeof back);
        uint8_t v = 0;
        for (int b = 0x80; b < 0x100; b++) {
            const int z = ~b & 0x7F;
            if (!(b & (b << 1) & 0x7E)) continue;
            if (z & (z >> 1) & ((z & (z >> 1)) - 1)) continue;
            if (b == 0xAA || b == 0xD5) continue;
            back[b] = v++;
        }
        made = true;
    }
    return back[n];
}

/* the 256 bytes' lower two bits come first, three to a nibble and back to
 * front, then their upper six; each nibble XORed with the one before it */
static bool decode_sector(const uint8_t *p, uint8_t *out) {
    uint8_t b[343], last = 0;
    for (int i = 0; i < 343; i++) {
        const uint8_t v = six(p[i]);
        if (v == 0xFF) return false;
        last ^= v;
        b[i] = last;
    }
    if (last) return false;   /* the checksum */
    for (int i = 0; i < 256; i++) {
        const uint8_t two = b[85 - i % 86] >> (i / 86 * 2) & 3;
        out[i] = (uint8_t)(b[86 + i] << 2 | (two & 1) << 1 | two >> 1);
    }
    return true;
}

static void decode_track(int t) {
    /* physical sector -> DOS's logical */
    static const uint8_t dos[16] = {0, 7, 14, 6, 13, 5, 12, 4, 11, 3, 10, 2, 9, 1, 8, 15};
    D.track = t;
    D.have = 0;
    const int n = track_nibbles(t);
    for (int i = 0; i + 420 < n && D.have != 0xFFFF; i++) {
        if (nib[i] != 0xD5 || nib[i + 1] != 0xAA || nib[i + 2] != 0x96) continue;
        const uint8_t *a = nib + i + 3;
#define FOUR4(k) (uint8_t)((a[k] << 1 | 1) & a[(k) + 1])
        const uint8_t sec = FOUR4(4);
        if (sec > 15) continue;
        for (int j = i + 11; j < i + 60 && j + 346 < n; j++) {
            if (nib[j] != 0xD5 || nib[j + 1] != 0xAA || nib[j + 2] != 0xAD) continue;
            uint8_t s[256];
            if (decode_sector(nib + j + 3, s)) {
                memcpy(data[dos[sec]], s, 256);
                D.have |= 1u << dos[sec];
            }
            break;
        }
    }
}

/* ---- sectors and blocks ---- */

static const uint8_t *sector(int t, int s) {
    if (t < 0 || t >= TRACKS || s < 0 || s > 15) return NULL;
    if (D.img == IMG_SECTORS) {
        if (D.track != t) {
            D.track = t, D.have = 0;
            if (read_at((uint32_t)t * 4096, raw, 4096)) {
                for (int k = 0; k < 16; k++) memcpy(data[D.prodos ? swap_order(k) : k], raw + k * 256, 256);
                D.have = 0xFFFF;
            }
        }
    } else if (D.track != t) {
        decode_track(t);
    }
    return D.have >> s & 1 ? data[s] : NULL;
}

/* a ProDOS block, into out[512] */
static bool block(int b, uint8_t *out) {
    for (int h = 0; h < 2; h++) {
        const uint8_t *p = sector(b / 8, swap_order(b % 8 * 2 + h));
        if (!p) return false;
        memcpy(out + h * 256, p, 256);
    }
    return true;
}

/* ---- the screen ---- */

static void line(const char *s) {
    if (S->rows < AI_ROWS - 1) snprintf(S->scr[S->rows++], AI_COLS + 1, "%s", s);
}

/* n characters with or without their high bit, trailing blanks off; false:
 * not text */
static bool text(char *out, const uint8_t *p, int n) {
    int l = 0;
    for (int i = 0; i < n; i++) {
        const char c = (char)(p[i] & 0x7F);
        if (c >= 0x20 && c != 0x7F) out[l++] = c;   /* a control character hides in a name: not printed */
    }
    while (l && out[l - 1] == ' ') l--;
    out[l] = 0;
    return l > 0;
}

static const char *plural(int n) { return n == 1 ? "" : "s"; }

/* the image's kind, before the facts */
static void facts(const char *kind, const char *rest) { snprintf(S->detail, sizeof S->detail, "%s image, %s", kind, rest); }

/* ---- DOS 3.3 ---- */

static bool vtoc_ok(const uint8_t *v) {
    return v && v[1] && v[1] < TRACKS && v[2] && v[2] < 16 && v[0x27] == 122 && v[0x34] == 35 && v[0x35] == 16;
}

/* the catalog's second sector says which order the file is in */
static bool dos_here(void) {
    const uint8_t *v = sector(17, 0);
    if (!vtoc_ok(v)) return false;
    const int t = v[1], s = v[2];
    const uint8_t *c = sector(t, s);
    if (!c || c[1] >= TRACKS || c[2] > 15) return false;
    if (t != 17 || s != 15 || c[1] != 17 || c[2] != 14) return true;
    c = sector(17, 14);
    return c && ((c[1] == 17 && c[2] == 13) || (!c[1] && !c[2]));
}

static void read_dos(const char *kind) {
    const uint8_t *v = sector(17, 0);
    const int volume = v[6];
    int t = v[1], s = v[2], nfree = 0;
    for (int k = 0; k < TRACKS; k++)
        nfree += __builtin_popcount(v[0x38 + k * 4]) + __builtin_popcount(v[0x39 + k * 4]);
    snprintf(S->what, sizeof S->what, "DOS 3.3 disk, volume %d", volume);

    char ln[64], hello[31] = "";
    line("]CATALOG");
    line("");
    snprintf(ln, sizeof ln, "DISK VOLUME %03d", volume);
    line(ln);
    line("");
    /* DOS on its first tracks: the greeting's name is in it */
    const uint8_t *g = sector(1, 9);
    char greet[31];
    const bool dos = g && (g[0x75] & 0x80) && text(greet, g + 0x75, 30);
    int files = 0;
    for (int guard = 0; guard < 32 && t; guard++) {
        const uint8_t *c = sector(t, s);
        if (!c) break;
        uint8_t sec[256];
        memcpy(sec, c, 256);
        for (int e = 0; e < 7; e++) {
            const uint8_t *d = sec + 0x0B + e * 35;
            if (!d[0]) { guard = 99; break; }
            if (d[0] == 0xFF) continue;   /* deleted */
            char nm[31];
            text(nm, d + 3, 30);
            const int ty = d[2] & 0x7F;
            const char c1 = ty == 0 ? 'T' : ty & 1 ? 'I' : ty & 2 ? 'A' : ty & 4 ? 'B' : ty & 8 ? 'S' : ty & 16 ? 'R' : ty & 32 ? 'A' : 'B';
            snprintf(ln, sizeof ln, "%c%c %03u %s", d[2] & 0x80 ? '*' : ' ', c1, le16(d + 0x21) % 1000, nm);
            line(ln);
            files++;
            if (dos && !strcmp(nm, greet)) snprintf(hello, sizeof hello, "%s", nm);
        }
        t = sec[1], s = sec[2];
    }
    snprintf(S->run, sizeof S->run, "%s", hello);
    snprintf(ln, sizeof ln, "%d file%s, %dK free", files, plural(files), nfree / 4);
    facts(kind, ln);
}

/* ---- ProDOS ---- */

static bool prodos_here(uint8_t *b) {
    return block(2, b) && !b[0] && !b[1] && b[4] >> 4 == 0xF && (b[4] & 15) && b[0x23] == 0x27 && b[0x24] == 13;
}

static const char *prodos_type(uint8_t t, char *buf) {
    static const struct {
        uint8_t t;
        char n[4];
    } names[] = {{0x01, "BAD"}, {0x04, "TXT"}, {0x06, "BIN"}, {0x0F, "DIR"}, {0x19, "ADB"}, {0x1A, "AWP"}, {0x1B, "ASP"},
                 {0xB0, "SRC"}, {0xB3, "S16"}, {0xEF, "PAS"}, {0xF0, "CMD"}, {0xFA, "INT"}, {0xFB, "IVR"}, {0xFC, "BAS"},
                 {0xFD, "VAR"}, {0xFE, "REL"}, {0xFF, "SYS"}};
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
        if (names[i].t == t) return names[i].n;
    snprintf(buf, 4, "$%02X", t);
    return buf;
}

static void read_prodos(const char *kind, uint8_t *b) {
    static const char mon[12][4] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    char vol[17], ln[64], sys[17] = "";
    snprintf(vol, sizeof vol, "%.*s", b[4] & 15, (const char *)b + 5);
    const unsigned total = le16(b + 0x29), bitmap = le16(b + 0x27);
    snprintf(S->what, sizeof S->what, "ProDOS disk /%s", vol);
    line("]CATALOG");
    line("");
    snprintf(ln, sizeof ln, "/%s", vol);
    line(ln);
    line("");
    line(" NAME           TYPE  BLOCKS  MODIFIED");
    line("");
    int files = 0;
    bool startup = false;
    unsigned next = 2;
    for (int guard = 0; guard < 8 && next; guard++) {
        if (guard && (next >= 280 || !block((int)next, b))) break;
        for (int e = guard ? 0 : 1; e < 13; e++) {
            const uint8_t *d = b + 4 + e * 0x27;
            if (!(d[0] >> 4)) continue;
            char nm[17], ty[4], date[12] = "<NO DATE>";
            snprintf(nm, sizeof nm, "%.*s", d[0] & 15, (const char *)d + 1);
            const unsigned m = le16(d + 0x21);
            if (m && (m >> 5 & 15) >= 1 && (m >> 5 & 15) <= 12)
                snprintf(date, sizeof date, "%2u-%s-%02u", m & 31, mon[(m >> 5 & 15) - 1], (m >> 9) % 100);
            const char *type = prodos_type(d[0x10], ty);
            snprintf(ln, sizeof ln, "%c%-15s %-3s %7u  %s", d[0x1E] & 2 ? ' ' : '*', nm, type, le16(d + 0x13), date);
            if (S->rows < AI_ROWS - 3) line(ln);
            files++;
            const size_t l = strlen(nm);
            if (!sys[0] && d[0x10] == 0xFF && l > 7 && !strcmp(nm + l - 7, ".SYSTEM")) snprintf(sys, sizeof sys, "%s", nm);
            startup |= !strcmp(nm, "STARTUP");
        }
        next = le16(b + 2);
    }
    /* the free blocks: a bit each */
    unsigned nfree = 0;
    if (total <= 4096 && bitmap < 280 && block((int)bitmap, b))
        for (unsigned i = 0; i < total; i++) nfree += b[i >> 3] >> (7 - (i & 7)) & 1;
    line("");
    snprintf(ln, sizeof ln, "BLOCKS FREE:%5u     BLOCKS USED:%5u", nfree, total - nfree);
    line(ln);
    if (!strcmp(sys, "BASIC.SYSTEM") && startup) snprintf(S->run, sizeof S->run, "STARTUP");
    else snprintf(S->run, sizeof S->run, "%s", sys);
    snprintf(ln, sizeof ln, "%d file%s, %uK free", files, plural(files), nfree / 2);
    facts(kind, ln);
}

/* ---- Apple Pascal ---- */

static bool pascal_here(uint8_t *b) {
    return block(2, b) && !b[0] && !b[1] && le16(b + 2) == 6 && !b[4] && !b[5] && b[6] >= 1 && b[6] <= 7 && le16(b + 16) <= 77;
}

static void read_pascal(const char *kind, uint8_t *b) {
    static const char *const types[8] = {"DATA", "BAD", "CODE", "TEXT", "INFO", "DATA", "GRAF", "FOTO"};
    static uint8_t dir[2048] UI_PSRAM_BSS;
    char vol[8], ln[64];
    snprintf(vol, sizeof vol, "%.*s", b[6], (const char *)b + 7);
    const unsigned n = le16(b + 16);
    memcpy(dir, b, 512);
    for (int k = 1; k < 4; k++)
        if (!block(2 + k, dir + k * 512)) memset(dir + k * 512, 0, 512);
    snprintf(S->what, sizeof S->what, "Apple Pascal disk %s:", vol);
    snprintf(ln, sizeof ln, "%s:", vol);
    line(ln);
    for (unsigned i = 1; i <= n && i < 78; i++) {
        const uint8_t *d = dir + i * 26;
        if (d[6] < 1 || d[6] > 15) continue;
        snprintf(ln, sizeof ln, "%-15.*s %4u  %s", d[6], (const char *)d + 7, le16(d + 2) - le16(d), types[le16(d + 4) & 7]);
        line(ln);
    }
    snprintf(ln, sizeof ln, "%u file%s", n, plural((int)n));
    facts(kind, ln);
}

/* ---- */

static bool any(const char *kind) {
    uint8_t b[512];
    if (dos_here()) read_dos(kind);
    else if (prodos_here(b)) read_prodos(kind, b);
    else if (pascal_here(b)) read_pascal(kind, b);
    else return false;
    return true;
}

static bool open_image(const char *path) {
    uint8_t h[88];
    const char *e = strrchr(path, '.');
    if (f_open(&D.f, path, FA_READ) != FR_OK) return false;
    D.size = (uint32_t)f_size(&D.f);
    D.track = -1;
    D.prodos = e && !strcasecmp(e, ".po");
    D.img = !e ? IMG_SECTORS : !strcasecmp(e, ".nib") ? IMG_NIB : !strcasecmp(e, ".woz") ? IMG_WOZ
            : !strcasecmp(e, ".bdsk") ? IMG_BDSK : IMG_SECTORS;
    if (D.img == IMG_WOZ) {
        D.woz = 0;
        if (read_at(0, h, sizeof h) && !memcmp(h, "WOZ", 3) && !memcmp(h + 80, "TMAP", 4)) D.woz = h[3] - '0';
        if ((D.woz != 1 && D.woz != 2) || !read_at(88, tmap, sizeof tmap)) memset(tmap, 0xFF, sizeof tmap);
    }
    return true;
}

void appleinfo_read(const char *path, const char *name, appleinfo_t *out) {
    memset(out, 0, sizeof *out);
    S = out;
    const char *e = strrchr(name, '.');
    char kind[8] = "", cache[312];
    for (int i = 0; e && e[i + 1] && i < 4; i++) kind[i] = (char)(e[i + 1] & ~0x20), kind[i + 1] = 0;
    FILINFO fi;
    snprintf(cache, sizeof cache, "%s.bdsk", path);
    out->cached = strcasecmp(kind, "BDSK") && f_stat(cache, &fi) == FR_OK && fi.fsize >= 8 + TRACKS * (4 + TRACK_MAX);
    if (!open_image(out->cached ? cache : path)) {
        line("]CATALOG");
        line("");
        line("I/O ERROR");
        snprintf(out->what, sizeof out->what, "It can't be read");
        return;
    }
    bool ok = any(kind);
    if (!ok && D.img == IMG_SECTORS) {   /* a .dsk or a .po in the other order */
        D.prodos = !D.prodos;
        D.track = -1;
        ok = any(kind);
    }
    if (!ok) {
        /* a format of its own, as most games have: its boot sector starts it */
        line("]CATALOG");
        line("");
        line("I/O ERROR");
        line("");
        line("]PR#6");
        snprintf(out->what, sizeof out->what, "Starts by itself");
        facts(kind, "a format of its own, no catalog");
    } else {
        line("");
    }
    f_close(&D.f);
}
