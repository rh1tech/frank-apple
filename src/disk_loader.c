/*
 * disk_loader.c
 * 
 * SD card disk image loader for FRANK Apple
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "disk_loader.h"
#include "ff.h"
#include "pico/stdlib.h"
#include "frank/psram.h"
#include "frank/storage.h"
#include "frank/platform.h"

// MII emulator headers
#include "mii.h"
#include "mii_dd.h"
#include "mii_floppy.h"
#include "mii_slot.h"
#include "mii_dsk.h"
#include "mii_nib.h"
#include "mii_woz.h"
#include "mii_video.h"
#include "debug_log.h"

// Global state
#define MAX_DISK_IMAGES 512
static disk_entry_t disk_entries[MAX_DISK_IMAGES] FRANK_PSRAM_BSS;
disk_entry_t* g_disk_list = disk_entries;

#if PICO_RP2350
#if PSRAM_MAX_FREQ_MHZ
static uint8_t disk_cache[3][BDSK_BYTES] FRANK_PSRAM_BSS;
static uint8_t *drive_cache[2] = {disk_cache[0], disk_cache[1]};
static uint8_t *staging_cache = disk_cache[2];
static mii_floppy_t staging_floppy FRANK_PSRAM_BSS;
#else
uint8_t drive0_cache[BDSK_BYTES];
#endif
#endif

int g_disk_count = 0;
int g_disk2_slot = 6;   // slot of the Disk II card
loaded_disk_t g_loaded_disks[2] = {0};
static loaded_disk_t g_selected_disks[2];
extern const uint8_t noize[MII_FLOPPY_MAX_TRACK_SIZE];

// Static mii_dd_file_t structures for the two drives
static mii_dd_file_t g_dd_files[2] = {0};

// FatFS objects
static bool sd_mounted = false;

// Endian conversion macros for little-endian platforms (ARM is LE)
#ifndef le32toh
#define le32toh(x) (x)
#define htole32(x) (x)
#define le16toh(x) (x)
#define htole16(x) (x)
#endif

// reduce stack usage, by global variables
FIL fp;
char path[256];
char selected_dir[128] __scratch_y("selected_dir") = "/apple";
static bool conversion_active;
static char conversion_path[256];
static char conversion_dest[256];
static char conversion_backup[256];

static bool disk_open_original_image_file(const char *directory, const char *filename, FIL *out_fp, char *out_path, size_t out_path_len) {
    if (!sd_mounted)
        return false;
    if (!filename || !out_fp)
        return false;

    snprintf(path, sizeof(path), "%s/%s", directory, filename);
    FRESULT fr = f_open(out_fp, path, FA_READ);
    if (fr != FR_OK) {
        return false;
    }
    if (out_path && out_path_len) {
        strncpy(out_path, path, out_path_len - 1);
        out_path[out_path_len - 1] = '\0';
    }
    return true;
}

static bool disk_open_bdsk_image_file(FIL *out_fp, const char *directory, const char *filename, char *out_path, size_t out_path_len) {
    if (!sd_mounted)
        return false;
    if (!filename || !out_fp)
        return false;

    const char *dot = strrchr(filename, '.');
    bool is_bdsk = (dot && strcasecmp(dot, ".bdsk") == 0);
    if (conversion_active)
        snprintf(path, sizeof(path), "%s", conversion_path);
    else if (is_bdsk)
        snprintf(path, sizeof(path), "%s/%s", directory, filename);
    else
        snprintf(path, sizeof(path), "%s/%s.bdsk", directory, filename);
    
    FRESULT fr = f_open(out_fp, path, FA_READ | FA_WRITE | FA_OPEN_ALWAYS);
    if (fr != FR_OK) {
        return false;
    }
    if (out_path && out_path != path && out_path_len) {
        strncpy(out_path, path, out_path_len - 1);
        out_path[out_path_len - 1] = '\0';
    }
    return true;
}

static int disk_conversion_begin(const loaded_disk_t *disk)
{
    if (disk->type == DISK_TYPE_BDSK) {
        printf("Cannot recreate a BDSK from itself\n");
        return -1;
    }
    int n = snprintf(conversion_dest, sizeof(conversion_dest), "%s/%s.bdsk",
                     disk->directory, disk->filename);
    if (n < 0 || (size_t)n + 4 >= sizeof(conversion_dest)) {
        printf("Disk conversion path too long\n");
        return -1;
    }
    snprintf(conversion_path, sizeof(conversion_path), "%s.tmp", conversion_dest);
    snprintf(conversion_backup, sizeof(conversion_backup), "%s.bak", conversion_dest);
    FILINFO info;
    FRESULT r = f_stat(conversion_backup, &info);
    if (r != FR_NO_FILE) {
        printf("Disk conversion backup exists or cannot be checked (%d)\n", r);
        return -1;
    }
    FIL temporary;
    r = f_open(&temporary, conversion_path, FA_WRITE | FA_CREATE_NEW);
    if (r != FR_OK) {
        printf("Cannot create disk conversion temporary file (%d)\n", r);
        return -1;
    }
    r = f_close(&temporary);
    if (r != FR_OK) {
        printf("Cannot close disk conversion temporary file (%d)\n", r);
        FRESULT cleanup = f_unlink(conversion_path);
        if (cleanup != FR_OK) printf("Cannot remove temporary file (%d)\n", cleanup);
        return -1;
    }
    conversion_active = true;
    return 0;
}

static int disk_conversion_commit(void)
{
    FILINFO info;
    FRESULT r = f_stat(conversion_dest, &info);
    bool had_old = r == FR_OK;
    if (r != FR_OK && r != FR_NO_FILE) {
        printf("Cannot check disk conversion destination (%d)\n", r);
        return -1;
    }
    if (had_old) {
        r = f_rename(conversion_dest, conversion_backup);
        if (r != FR_OK) {
            printf("Cannot back up existing disk cache (%d)\n", r);
            return -1;
        }
    }
    r = f_rename(conversion_path, conversion_dest);
    if (r != FR_OK) {
        printf("Cannot install disk cache (%d)\n", r);
        if (had_old) {
            FRESULT restore = f_rename(conversion_backup, conversion_dest);
            if (restore != FR_OK)
                printf("Cannot restore disk cache; backup remains at %s (%d)\n",
                       conversion_backup, restore);
        }
        return -1;
    }
    conversion_active = false;
    if (had_old) {
        r = f_unlink(conversion_backup);
        if (r != FR_OK)
            printf("Cannot remove disk cache backup %s (%d)\n", conversion_backup, r);
    }
    return 0;
}

//  DOS 3.3 Physical sector order (index is physical sector, value is DOS sector)
static const uint8_t DO_SECMAP[16] = {
    0x0, 0x7, 0xE, 0x6, 0xD, 0x5, 0xC, 0x4,
    0xB, 0x3, 0xA, 0x2, 0x9, 0x1, 0x8, 0xF
};
// ProDOS Physical sector order (index is physical sector, value is ProDOS sector)
static const uint8_t PO_SECMAP[16] = {
    0x0, 0x8, 0x1, 0x9, 0x2, 0xa, 0x3, 0xb,
    0x4, 0xc, 0x5, 0xd, 0x6, 0xe, 0x7, 0xf
};

#define DSK_SECTOR_SIZE 256
#define DSK_TRACKS 35
#define DSK_SECTORS 16
#define DSK_TRACK_BYTES (DSK_SECTOR_SIZE * DSK_SECTORS)

static inline uint16_t disk_le16(const void *p) {
	const uint8_t *b = (const uint8_t *)p;
	return (uint16_t)b[0] | ((uint16_t)b[1] << 8);
}

static int
disk_dump_current_track(
    int drive,
    int track_id,
    mii_floppy_t *floppy,
    mii_dd_file_t *file,
    FIL *target
) {
    if (track_id < 0 || track_id >= DSK_TRACKS)
        return -1;

    mii_floppy_track_t *src = &floppy->tracks[track_id];

    if (src->bit_count == 0 || src->bit_count > BDSK_MAX_BITS)
        return -1;

    /* --- write header once (track 0 is enough) --- */
    if (track_id == 0) {
        bdsk_header_t hdr;
        memcpy(hdr.magic, BDSK_MAGIC, 4);
        hdr.version = BDSK_VERSION;
        hdr.tracks  = DSK_TRACKS;

        FRESULT fr = f_lseek(target, 0);
        if (fr != FR_OK)
            return -1;

        UINT bw;
        fr = f_write(target, &hdr, sizeof(hdr), &bw);
        if (fr != FR_OK || bw != sizeof(hdr))
            return -1;
    }

    /* --- compute track offset --- */
    const uint32_t track_offset =
        sizeof(bdsk_header_t) +
        track_id * (sizeof(bdsk_track_desc_t) + BDSK_TRACK_DATA_SIZE);

    bdsk_track_desc_t desc;
    desc.bit_count = src->bit_count;

    /* --- write descriptor --- */
    FRESULT fr = f_lseek(target, track_offset);
    if (fr != FR_OK)
        return -1;

    UINT bw = 0;
    fr = f_write(target, &desc, sizeof(desc), &bw);
    if (fr != FR_OK || bw != sizeof(desc))
        return -1;

    /* --- write track data --- */
    fr = f_write(
        target,
        floppy->curr_track_data,
        BDSK_TRACK_DATA_SIZE,
        &bw
    );
    if (fr != FR_OK || bw != BDSK_TRACK_DATA_SIZE)
        return -1;

#if PICO_RP2350
    if (!drive) { // drive #0
        memcpy(drive_cache[0] + track_offset, &desc, sizeof(desc));
        memcpy(drive_cache[0] + track_offset + sizeof(desc), floppy->curr_track_data, BDSK_TRACK_DATA_SIZE);
    } else if (frank_psram_size()) { // drive #1
        memcpy(drive_cache[1] + track_offset, &desc, sizeof(desc));
        memcpy(drive_cache[1] + track_offset + sizeof(desc), floppy->curr_track_data, BDSK_TRACK_DATA_SIZE);
    }
#endif

    return 0;
}

static int disk_load_floppy_dsk_from_fatfs(int drive, mii_floppy_t *floppy, mii_dd_file_t *file, FIL *fp) {
    FIL target;
    if (!disk_open_bdsk_image_file(&target, g_selected_disks[drive].directory, file->pathname, path, sizeof(path))) {
        return -1;
    }

    const char *dot = strrchr(file->pathname, '.');
    const uint8_t *secmap = DO_SECMAP;
    if (dot && (!strcasecmp(dot, ".po") || !strcasecmp(dot, ".PO"))) {
        secmap = PO_SECMAP;
    }

    for (int track = 0; track < DSK_TRACKS; ++track) {
        mii_floppy_track_t *dst = &floppy->tracks[track];
        uint8_t *track_data = floppy->curr_track_data;
        dst->bit_count = 0;
        dst->virgin = 0;

        for (int phys_sector = 0; phys_sector < DSK_SECTORS; phys_sector++) {
            uint8_t sector_buf[DSK_SECTOR_SIZE];
            const uint8_t dos_sector = secmap[phys_sector];
            const uint32_t off = (uint32_t)((DSK_SECTORS * track + dos_sector) * DSK_SECTOR_SIZE);

            FRESULT fr = f_lseek(fp, off);
            if (fr != FR_OK) {
                printf("%s: f_lseek(%lu) failed: %d\n", __func__, (unsigned long)off, fr);
                goto fail;
            }
            UINT br = 0;
            fr = f_read(fp, sector_buf, sizeof(sector_buf), &br);
            if (fr != FR_OK || br != sizeof(sector_buf)) {
                printf("%s: f_read sector failed: fr=%d br=%u\n", __func__, fr, br);
                goto fail;
            }

            // Volume number is 254, as in mii_dsk.c
            mii_floppy_dsk_render_sector(254, (uint8_t)track, (uint8_t)phys_sector, sector_buf, dst, track_data);
        }
        if (disk_dump_current_track(drive, track, floppy, file, &target) < 0)
            goto fail;
    }
    return f_close(&target) == FR_OK ? 0 : -1;
fail:
    f_close(&target);
    return -1;
}

static int disk_load_floppy_nib_from_fatfs(int drive, mii_floppy_t *floppy, mii_dd_file_t *file, FIL *fp) {
    FIL target;
    if (!disk_open_bdsk_image_file(&target, g_selected_disks[drive].directory, file->pathname, path, sizeof(path))) {
        return -1;
    }

    for (int track = 0; track < 35; track++) {
        const uint32_t off = (uint32_t)(track * MII_FLOPPY_MAX_TRACK_SIZE);
        FRESULT fr = f_lseek(fp, off);
        if (fr != FR_OK) {
            printf("%s: f_lseek(%lu) failed: %d\n", __func__, (unsigned long)off, fr);
            goto fail;
        }
        UINT br = 0;
        fr = f_read(fp, track_buf, MII_FLOPPY_MAX_TRACK_SIZE, &br);
        if (fr != FR_OK || br != MII_FLOPPY_MAX_TRACK_SIZE) {
            printf("%s: f_read track failed: fr=%d br=%u\n", __func__, fr, br);
            goto fail;
        }
        uint8_t* track_data = floppy->curr_track_data;
        mii_floppy_nib_render_track(track_buf, &floppy->tracks[track], track_data);
        if (floppy->tracks[track].bit_count < 100) {
            printf("%s: invalid NIB track %d\n", __func__, track);
            goto fail;
        }
        floppy->tracks[track].dirty = 0;
        if (disk_dump_current_track(drive, track, floppy, file, &target) < 0)
            goto fail;
    }
    return f_close(&target) == FR_OK ? 0 : -1;
fail:
    f_close(&target);
    return -1;
}

static bool disk_woz_chunk_id_is(const mii_woz_chunk_t *chunk, const char id[4]) {
    return chunk && memcmp((const void *)&chunk->id_le, id, 4) == 0;
}

static int disk_restore_woz_map(FIL *source, mii_floppy_t *floppy)
{
    uint32_t size = (uint32_t)f_size(source);
    uint32_t offset = sizeof(mii_woz_header_t);
    while (offset <= size && size - offset >= sizeof(mii_woz_chunk_t)) {
        mii_woz_chunk_t chunk;
        UINT got = 0;
        if (f_lseek(source, offset) != FR_OK ||
            f_read(source, &chunk, sizeof(chunk), &got) != FR_OK || got != sizeof(chunk))
            return -1;
        uint32_t length = le32toh(chunk.size_le);
        offset += sizeof(chunk);
        if (length > size - offset)
            return -1;
        if (disk_woz_chunk_id_is(&chunk, "TMAP")) {
            uint8_t map[160];
            if (length < sizeof(map) ||
                f_read(source, map, sizeof(map), &got) != FR_OK || got != sizeof(map))
                return -1;
            for (unsigned i = 0; i < sizeof(floppy->track_id); i++) {
                if (map[i] != 0xff && map[i] >= MII_FLOPPY_TRACK_COUNT) {
                    printf("WOZ quarter track %u refers to unsupported track %u\n", i, map[i]);
                    return -1;
                }
                floppy->track_id[i] = map[i] == 0xff ? MII_FLOPPY_NOISE_TRACK : map[i];
            }
            return 0;
        }
        offset += length;
    }
    printf("WOZ TMAP missing or invalid\n");
    return -1;
}

static int disk_load_floppy_woz_from_fatfs(int drive, mii_floppy_t *floppy, mii_dd_file_t *file, FIL *fp) {
    FIL target;
    if (!disk_open_bdsk_image_file(&target, g_selected_disks[drive].directory, file->pathname, path, sizeof(path))) {
        return -1;
    }

	// Read header magic
	uint8_t magic[4];
	FRESULT fr = f_lseek(fp, 0);
	if (fr != FR_OK)
		goto fail;
	UINT br = 0;
	fr = f_read(fp, magic, sizeof(magic), &br);
	if (fr != FR_OK || br != sizeof(magic))
		goto fail;

	bool is_woz2 = (memcmp(magic, "WOZ2", 4) == 0);
	bool is_woz1 = (memcmp(magic, "WOZ", 3) == 0 && !is_woz2);
	if (!is_woz2 && !is_woz1) {
		printf("%s: not a WOZ file\n", __func__);
		goto fail;
	}

	// Scan chunks (WOZ chunk ordering is not guaranteed)
	const uint32_t file_size = (uint32_t)f_size(fp);
	uint32_t tmap_payload_off = 0, tmap_payload_size = 0;
	uint32_t trks_payload_off = 0, trks_payload_size = 0;

	uint32_t off = (uint32_t)sizeof(mii_woz_header_t);
	mii_woz_chunk_t chunk;
	while (off + sizeof(chunk) <= file_size) {
		fr = f_lseek(fp, off);
		if (fr != FR_OK)
			goto fail;
		br = 0;
		fr = f_read(fp, &chunk, sizeof(chunk), &br);
		if (fr != FR_OK || br != sizeof(chunk))
			goto fail;
		const uint32_t size = le32toh(chunk.size_le);
		const uint32_t payload_off = off + (uint32_t)sizeof(chunk);
		if (size > file_size - payload_off)
			break;
		if (disk_woz_chunk_id_is(&chunk, "TMAP")) {
			tmap_payload_off = payload_off;
			tmap_payload_size = size;
		} else if (disk_woz_chunk_id_is(&chunk, "TRKS")) {
			trks_payload_off = payload_off;
			trks_payload_size = size;
		}
		off = payload_off + size;
	}

	if (!tmap_payload_off || !trks_payload_off) {
		printf("%s: missing required chunks (TMAP/TRKS)\n", __func__);
    	goto fail;
	}

	// Read TMAP
	uint8_t tmap_track_id[160];
	if (tmap_payload_size < sizeof(tmap_track_id)) {
        printf("%s: TMAP too small (%lu)\n", __func__, (unsigned long)tmap_payload_size);
    	goto fail;
	}
	fr = f_lseek(fp, tmap_payload_off);
	if (fr != FR_OK)
    	goto fail;
	br = 0;
	fr = f_read(fp, tmap_track_id, sizeof(tmap_track_id), &br);
	if (fr != FR_OK || br != sizeof(tmap_track_id))
    	goto fail;

	uint64_t used_tracks = 0;
	for (int ti = 0; ti < (int)sizeof(floppy->track_id) && ti < (int)sizeof(tmap_track_id); ti++) {
		uint8_t tid = tmap_track_id[ti];
		if (tid != 0xff && tid >= MII_FLOPPY_TRACK_COUNT) {
			printf("%s: unsupported WOZ track %u\n", __func__, tid);
			goto fail;
		}
		floppy->track_id[ti] = (tid == 0xff) ? MII_FLOPPY_NOISE_TRACK : tid;
		if (tid != 0xff && tid < 64)
			used_tracks |= (1ULL << tid);
	}

	/* BDSK requires a valid record for every track, including unmapped ones. */
	memcpy(floppy->curr_track_data, noize, sizeof(floppy->curr_track_data));
	for (int i = 0; i < MII_FLOPPY_TRACK_COUNT; i++) {
		if (!(used_tracks & (1ULL << i))) {
			floppy->tracks[i].bit_count = 6400 * 8;
			if (disk_dump_current_track(drive, i, floppy, file, &target) < 0)
				goto fail;
		}
	}

	// Load tracks from TRKS
	fr = f_lseek(fp, trks_payload_off);
	if (fr != FR_OK)
    	goto fail;

	if (is_woz2) {
		// Track entries (160)
		struct {
			uint16_t start_block_le;
			uint16_t block_count_le;
			uint32_t bit_count_le;
		} track[160];
		br = 0;
		if (trks_payload_size < sizeof(track))
			goto fail;
		fr = f_read(fp, track, sizeof(track), &br);
		if (fr != FR_OK || br != sizeof(track))
        	goto fail;
		for (int i = 0; i < MII_FLOPPY_TRACK_COUNT; i++) {
			if (!(used_tracks & (1ULL << i)))
				continue;
			const uint32_t bit_count = le32toh(track[i].bit_count_le);
			if (bit_count == 0 || bit_count > BDSK_MAX_BITS)
				goto fail;
			const uint32_t byte_count = (bit_count + 7) >> 3;
			const uint32_t start_byte = (uint32_t)(le16toh(track[i].start_block_le) << 9);
			const uint32_t block_bytes = (uint32_t)le16toh(track[i].block_count_le) << 9;
			if (byte_count > MII_FLOPPY_MAX_TRACK_SIZE || byte_count > block_bytes ||
				start_byte > file_size || block_bytes > file_size - start_byte) {
                printf("%s: WOZ2 track %d too large (%lu bytes)\n", __func__, i, (unsigned long)byte_count);
				goto fail;
			}
			fr = f_lseek(fp, start_byte);
			if (fr != FR_OK)
				goto fail;
			br = 0;
		    fr = f_read(fp, floppy->curr_track_data, byte_count, &br);
			if (fr != FR_OK || br != byte_count)
				goto fail;
			floppy->tracks[i].virgin = 0;
			floppy->tracks[i].bit_count = bit_count;
            if (disk_dump_current_track(drive, i, floppy, file, &target) < 0)
                goto fail;
		}
        return f_close(&target) == FR_OK ? 2 : -1;
	}
    // WOZ1 TRKS payload is 35 fixed-size track entries (6656 bytes)
    if (trks_payload_size < 35 * 6656)
        goto fail;
    for (int i = 0; i < 35 && i < MII_FLOPPY_TRACK_COUNT; i++) {
        uint8_t entry[6656];
        br = 0;
        fr = f_read(fp, entry, sizeof(entry), &br);
        if (fr != FR_OK || br != sizeof(entry))
            goto fail;
        if (!(used_tracks & (1ULL << i)))
            continue;
        // Layout: bits[6646] then byte_count_le at offset 6646
        const uint16_t byte_count = disk_le16(entry + 6646);
        const uint16_t bit_count = disk_le16(entry + 6648);
        if (byte_count > 6646 || bit_count == 0 || bit_count > (uint32_t)byte_count * 8) {
            printf("%s: WOZ1 track %d too large (%u bytes)\n", __func__, i, byte_count);
            goto fail;
        }
        floppy->tracks[i].virgin = 0;
        memcpy(floppy->curr_track_data, entry, byte_count);
        floppy->tracks[i].bit_count = bit_count;
        if (disk_dump_current_track(drive, i, floppy, file, &target) < 0)
            goto fail;
    }
    return f_close(&target) == FR_OK ? 1 : -1;
fail:
    f_close(&target);
    return -1;
}

static int
disk_load_floppy_bdsk_track_from_fatfs(
    int drive,
    mii_floppy_t   *floppy,
    mii_dd_file_t  *file,
    FIL            *fp,
    uint8_t         track_id
) {
    if (track_id >= DSK_TRACKS)
        return -1;
    
    /* --- compute track offset --- */
    uint32_t track_offset =
        sizeof(bdsk_header_t) +
        track_id * (sizeof(bdsk_track_desc_t) + BDSK_TRACK_DATA_SIZE);

    /* --- read descriptor --- */
    bdsk_track_desc_t desc;
#if PICO_RP2350
    if (!drive) { // drive #0
        memcpy(&desc, drive_cache[0] + track_offset, sizeof(bdsk_track_desc_t));
        if (desc.bit_count == 0 || desc.bit_count > BDSK_MAX_BITS) return -1;
        memcpy(floppy->curr_track_data, drive_cache[0] + track_offset + sizeof(bdsk_track_desc_t), BDSK_TRACK_DATA_SIZE);
        goto ok;
    }
    if (frank_psram_size()) { // drive #1
        memcpy(&desc, drive_cache[1] + track_offset, sizeof(bdsk_track_desc_t));
        if (desc.bit_count == 0 || desc.bit_count > BDSK_MAX_BITS) return -1;
        memcpy(floppy->curr_track_data, drive_cache[1] + track_offset + sizeof(bdsk_track_desc_t), BDSK_TRACK_DATA_SIZE);
        goto ok;
    }
#endif
    FRESULT fr = f_lseek(fp, track_offset);
    if (fr != FR_OK)
        return -1;

    UINT br;
    fr = f_read(fp, &desc, sizeof(desc), &br);
    if (fr != FR_OK || br != sizeof(desc))
        return -1;

    /* --- read track data --- */
    fr = f_read(
        fp,
        floppy->curr_track_data,
        BDSK_TRACK_DATA_SIZE,
        &br
    );
    if (fr != FR_OK || br != BDSK_TRACK_DATA_SIZE)
        return -1;
ok:
    if (desc.bit_count == 0 || desc.bit_count > BDSK_MAX_BITS)
        return -1;
    /* --- update floppy state --- */
    mii_floppy_track_t *dst = &floppy->tracks[track_id];
    dst->bit_count = desc.bit_count;
    dst->virgin    = 0;
    dst->dirty     = 0;

    return 0;
}

static int disk_load_floppy_bdsk_from_fatfs(int drive, mii_floppy_t *floppy, mii_dd_file_t *file, FIL *fp) {
    /* --- read and validate header --- */
    bdsk_header_t hdr;

    FRESULT fr = f_lseek(fp, 0);
    if (fr != FR_OK)
        return -1;

    UINT br;
#if PICO_RP2350
    if (!drive) { // drive #0
        fr = f_read(fp, drive_cache[0], BDSK_BYTES, &br);
        if (fr != FR_OK || br != BDSK_BYTES)
            return -1;
        memcpy(&hdr, drive_cache[0], sizeof hdr);
        goto ok;
    }
    if (frank_psram_size()) { // drive #1
        fr = f_read(fp, drive_cache[1], BDSK_BYTES, &br);
        if (fr != FR_OK || br != BDSK_BYTES)
            return -1;
        memcpy(&hdr, drive_cache[1], sizeof hdr);
        goto ok;
    }
#endif

    fr = f_read(fp, &hdr, sizeof(hdr), &br);
    if (fr != FR_OK || br != sizeof(hdr))
        return -1;
ok:
    if (memcmp(hdr.magic, BDSK_MAGIC, 4) != 0)
        return -1;

    if (hdr.version != BDSK_VERSION || hdr.tracks != BDSK_TRACKS)
        return -1;

    // all tracks validation loading
    for (int track = 0; track < hdr.tracks; track++) {
        if (disk_load_floppy_bdsk_track_from_fatfs(drive, floppy, file, fp, track) < 0) {
            return -1;
        }
    }
    return 0;
}

static bool disk_bdsk_exists(const char *directory, const char *filename) {
    FILINFO fno;
    const char *dot = strrchr(filename, '.');
    bool is_bdsk = (dot && strcasecmp(dot, ".bdsk") == 0);

    if (is_bdsk) {
        snprintf(path, sizeof(path), "%s/%s", directory, filename);
    } else {
        snprintf(path, sizeof(path), "%s/%s.bdsk", directory, filename);
    }

    return f_stat(path, &fno) == FR_OK;
}

#if HACK_DEBUG
void logMsg(char* msg) {
    static FIL fileD;
    f_open(&fileD, "/apple.log", FA_WRITE | FA_OPEN_APPEND);
    UINT bw;
    f_write(&fileD, msg, strlen(msg), &bw);
    f_close(&fileD);
}
#endif

// Get disk type from filename extension
disk_type_t disk_get_type(const char *filename) {
    const char *dot = strrchr(filename, '.');
    if (!dot) return DISK_TYPE_UNKNOWN;
    
    // Convert extension to lowercase for comparison
    char ext[8];
    int i;
    for (i = 0; i < 7 && dot[i+1]; i++) {
        ext[i] = tolower((unsigned char)dot[i+1]);
    }
    ext[i] = '\0';
    
    if (strcmp(ext, "dsk") == 0 || strcmp(ext, "do") == 0 || strcmp(ext, "po") == 0) {
        return DISK_TYPE_DSK;
    } else if (strcmp(ext, "nib") == 0) {
        return DISK_TYPE_NIB;
    } else if (strcmp(ext, "woz") == 0) {
        return DISK_TYPE_WOZ;
    } else if (strcmp(ext, "bdsk") == 0) {
        return DISK_TYPE_BDSK;
    }
    
    return DISK_TYPE_UNKNOWN;
}

// Initialize SD card
int disk_loader_init(void) {
    printf("Initializing SD card...\n");
    
    FRESULT fr = frank_sd_mount();
    if (fr != FR_OK) {
        printf("SD card mount failed: %d\n", fr);
        return -1;
    }
    fr = f_mkdir("/apple");
    if (fr != FR_OK && fr != FR_EXIST)
        printf("Cannot create /apple directory (%d)\n", fr);
    f_mkdir("/apple/roms");
    
    sd_mounted = true;
    printf("SD card mounted successfully\n");
    return 0;
}

static int disk_entry_cmp_name(const void *a, const void *b) {
    const disk_entry_t *da = (const disk_entry_t *)a;
    const disk_entry_t *db = (const disk_entry_t *)b;

    // 1. Directories first
    if (da->type == DIR_TYPE && db->type != DIR_TYPE) return -1;
    if (da->type != DIR_TYPE && db->type == DIR_TYPE) return  1;

    // 2. Same type -> sort by name
    return strcmp(da->filename, db->filename);
}

static const char *
disk_select_name(const FILINFO *fno)
{
    size_t fname_len = strlen(fno->fname);
#if FF_USE_LFN
    if (fname_len < (MAX_FILENAME_LEN - 5)) {
        return fno->fname;
    }
    return fno->altname[0] ? fno->altname : NULL;
#else
    /* No LFN at all */
    return fno->fname;
#endif
}

// Scan directory for disk images and directories
int disk_scan_directory(const char* __restrict path) {
    if (!sd_mounted) {
        printf("SD card not mounted\n");
        return -1;
    }
    
    FFDIR dir;
    FILINFO fno;
    
    g_disk_count = 0;

    FRESULT fr = f_opendir(&dir, path);
    if (fr != FR_OK) {
        printf("Cannot open directory %s (%d)\n", path, fr);
        return -1;
    }
    printf("Scanning %s directory...\n", path);
    
    while (g_disk_count < MAX_DISK_IMAGES) {
        fr = f_readdir(&dir, &fno);
        if (fr != FR_OK || fno.fname[0] == 0) break;

        disk_type_t type;
        if (fno.fattrib & AM_DIR) type = DIR_TYPE;
        else type = disk_get_type(fno.fname);

        const char *name = disk_select_name(&fno);
        if (!name) {
            printf("Skipping entry without a usable short name: %s\n", fno.fname);
            continue;
        }
        strncpy(g_disk_list[g_disk_count].filename, name, MAX_FILENAME_LEN - 1);
        g_disk_list[g_disk_count].filename[MAX_FILENAME_LEN - 1] = '\0';
        g_disk_list[g_disk_count].size = fno.fsize;
        g_disk_list[g_disk_count].type = type;
        g_disk_count++;
    }
    
    FRESULT close_result = f_closedir(&dir);
    if (fr != FR_OK || close_result != FR_OK) {
        printf("Directory scan failed (%d, close %d)\n", fr, close_result);
        g_disk_count = 0;
        return -1;
    }
    if (g_disk_count == MAX_DISK_IMAGES)
        printf("Directory list limited to %d entries\n", MAX_DISK_IMAGES);


    if (g_disk_count > 1) {
        qsort(
            g_disk_list,
            g_disk_count,
            sizeof(disk_entry_t),
            disk_entry_cmp_name
        );
    }    
    return g_disk_count;
}

bool disk_image_in_use(const char *directory, const char *filename, int except_drive)
{
    for (int i = 0; i < 2; i++) {
        loaded_disk_t *mounted = &g_loaded_disks[i];
        if (i == except_drive || !mounted->loaded || strcasecmp(directory, mounted->directory))
            continue;
        if (!strcasecmp(filename, mounted->filename))
            return true;
        char cache[MAX_FILENAME_LEN + 6];
        snprintf(cache, sizeof(cache), "%s.bdsk", mounted->filename);
        if (!strcasecmp(filename, cache))
            return true;
        snprintf(cache, sizeof(cache), "%s.bdsk", filename);
        if (!strcasecmp(cache, mounted->filename))
            return true;
    }
    return false;
}

// Select a disk image for a drive (image is read from SD on mount)
int disk_load_image(int drive, int index, bool write) {
    if (drive < 0 || drive > 1) {
        printf("Invalid drive: %d\n", drive);
        return -1;
    }
    if (index < 0 || index >= g_disk_count) {
        printf("Invalid disk index: %d\n", index);
        return -1;
    }
    
    disk_entry_t *entry = &g_disk_list[index];
    loaded_disk_t *disk = &g_selected_disks[drive];

    // Clear previous selection
    memset(disk, 0, sizeof(*disk));

    // Validate the file exists by opening it, then close immediately.
    if (entry->type == DISK_TYPE_UNKNOWN || entry->type == DIR_TYPE ||
        !disk_open_original_image_file(selected_dir, entry->filename, &fp, path, sizeof(path))) {
        printf("Failed to open image for %s\n", entry->filename);
        return -1;
    }
    if (f_close(&fp) != FR_OK) {
        printf("Failed to close image %s\n", entry->filename);
        return -1;
    }

    // Update selected disk info
    disk->size = entry->size;
    disk->type = entry->type;
    strncpy(disk->filename, entry->filename, MAX_FILENAME_LEN - 1);
    disk->filename[MAX_FILENAME_LEN - 1] = '\0';
    snprintf(disk->directory, sizeof(disk->directory), "%s", selected_dir);
    disk->loaded = true;
    disk->write_back = write;

    printf("Selected %s for drive %d (%lu bytes)\n", entry->filename, drive + 1, (unsigned long)entry->size);
    
    return 0;
}

// Select a disk image by its path, as the menus have it
int disk_select_path(int drive, const char *file, bool write) {
    const char *slash = strrchr(file, '/');
    if (drive < 0 || drive > 1 || !slash || !slash[1] || (size_t)(slash - file) >= sizeof(selected_dir))
        return -1;

    FILINFO fno;
    if (f_stat(file, &fno) != FR_OK || (fno.fattrib & AM_DIR))
        return -1;
    const char *name = disk_select_name(&fno);
    disk_type_t type = disk_get_type(fno.fname);
    if (!name || type == DISK_TYPE_UNKNOWN)
        return -1;

    loaded_disk_t *disk = &g_selected_disks[drive];
    memset(disk, 0, sizeof(*disk));
    disk->size = fno.fsize;
    disk->type = type;
    snprintf(disk->filename, sizeof(disk->filename), "%s", name);
    snprintf(disk->directory, sizeof(disk->directory), "%.*s",
             slash == file ? 1 : (int)(slash - file), file);
    disk->loaded = true;
    disk->write_back = write;
    printf("Selected %s for drive %d (%lu bytes)\n", disk->filename, drive + 1, (unsigned long)disk->size);
    return 0;
}

// The menus' file, by the name a drive knows it by
bool disk_path_in_use(const char *directory, const char *filename)
{
    if (disk_image_in_use(directory, filename, -1))
        return true;
    char file[300];
    FILINFO fno;
    snprintf(file, sizeof(file), "%s/%s", strcmp(directory, "/") ? directory : "", filename);
    if (f_stat(file, &fno) != FR_OK)
        return false;
    const char *name = disk_select_name(&fno);
    return name && disk_image_in_use(directory, name, -1);
}

// Unload a disk image
void disk_unload_image(int drive) {
    if (drive < 0 || drive > 1) return;
    
    loaded_disk_t *disk = &g_loaded_disks[drive];
    
    if (!disk->loaded) return;

    memset(disk, 0, sizeof(*disk));
    
    printf("Unloaded drive %d\n", drive + 1);
}

// Convert our disk_type_t to mii_dd format enum
static uint8_t disk_type_to_mii_format(disk_type_t type, const char *filename) {
    switch (type) {
        case DISK_TYPE_DSK: {
            // Check if it's a .do or .po file
            const char *dot = strrchr(filename, '.');
            if (dot) {
                if (strcasecmp(dot, ".po") == 0) return MII_DD_FILE_PO;
                if (strcasecmp(dot, ".do") == 0) return MII_DD_FILE_DO;
            }
            return MII_DD_FILE_DSK;
        }
        case DISK_TYPE_NIB:
            return MII_DD_FILE_NIB;
        case DISK_TYPE_WOZ:
            return MII_DD_FILE_WOZ;
        case DISK_TYPE_BDSK:
            return MII_DD_FILE_BDSK;
        default:
            return MII_DD_FILE_DSK;
    }
}

int disk_write_track(uint8_t drive, uint8_t track_id, mii_t* mii);

// Mount a loaded disk image to the emulator
// preserve_state: if true, keeps motor/head position for disk swap during game
int disk_mount_to_emulator(int drive, mii_t *mii, int slot, int preserve_state, bool read_only, bool bdsk_recreate) {
    if (drive < 0 || drive > 1) {
        printf("Invalid drive: %d\n", drive);
        return -1;
    }
    
    loaded_disk_t *disk = &g_selected_disks[drive];
    if (!disk->loaded || !disk->filename[0]) {
        printf("No disk loaded in drive %d\n", drive + 1);
        return -1;
    }
    if (disk_image_in_use(disk->directory, disk->filename, drive)) {
        printf("Disk or its cache is already mounted in the other drive\n");
        return -1;
    }
    
    // Get the floppy structures from the disk2 card
    mii_floppy_t *floppies[2] = {NULL, NULL};
    int res = mii_slot_command(mii, slot, MII_SLOT_D2_GET_FLOPPY, floppies);
    if (res < 0 || !floppies[drive]) {
        printf("Failed to get floppy structure for drive %d (slot %d)\n", drive + 1, slot);
        return -1;
    }
    
    mii_floppy_t *mounted_floppy = floppies[drive];

    /* flush previous disk track before replacing it */
    uint8_t old_track = mounted_floppy->track_id[mounted_floppy->qtrack];
    if (!mounted_floppy->write_protected &&
        old_track < MII_FLOPPY_TRACK_COUNT &&
        mounted_floppy->tracks[old_track].dirty)
    {
        if (disk_write_track(drive, old_track, mii) < 0) {
            printf("Cannot replace drive %d: track write failed\n", drive + 1);
            return -1;
        }
    }
    uint8_t *old_cache = drive_cache[drive];
    drive_cache[drive] = staging_cache;
    mii_floppy_t *floppy = &staging_floppy;
    memcpy(floppy, mounted_floppy, sizeof(*floppy));
    mii_dd_file_t candidate_file;
    mii_dd_file_t *file = &candidate_file;
    
    // Set up the mii_dd_file_t structure (no file->map backing on RP2350)
    memset(file, 0, sizeof(*file));
    strncpy(file->pathname, disk->filename, sizeof(file->pathname));  // Just point to our filename
    file->format = disk_type_to_mii_format(disk->type, disk->filename);
    file->read_only = read_only;  // Read-only: no in-memory backing for writes
    file->size = disk->size;
    
    printf("Mounting %s to drive %d (format=%d, size=%lu, preserve=%d)\n",
           disk->filename, drive + 1, file->format, (unsigned long)file->size, preserve_state);

    // Save drive state if we need to preserve it (for INSERT mode)
    uint8_t saved_motor = floppy->motor;
    uint8_t saved_stepper = floppy->stepper;
    uint8_t saved_qtrack = floppy->qtrack;
    uint32_t saved_bit_position = floppy->bit_position;
    
    // Initialize the floppy (clears all tracks)
    mii_floppy_init(floppy);
    if (read_only)
        floppy->write_protected |= MII_FLOPPY_WP_RO_FILE;
    else
        floppy->write_protected &= ~MII_FLOPPY_WP_RO_FILE;
    
    // Restore drive state if preserving (INSERT mode)
    if (preserve_state) {
        floppy->motor = saved_motor;
        floppy->stepper = saved_stepper;
        floppy->qtrack = saved_qtrack;
        floppy->bit_position = saved_bit_position;
        printf("Preserved drive state: motor=%d qtrack=%d bit_pos=%lu\n",
               saved_motor, saved_qtrack, (unsigned long)saved_bit_position);
    }
    // we shoul load selected track as last operation, to make floppy->curr_track_data persistent
    // Load the disk image into the floppy structure
    res = -1;
    bool convert = bdsk_recreate || !disk_bdsk_exists(disk->directory, file->pathname);
    if (convert) {
        if (disk_conversion_begin(disk) < 0)
            goto fail;
        // Open the image on SD
        if (!disk_open_original_image_file(disk->directory, disk->filename, &fp, path, sizeof(path))) {
            printf("Failed to open disk image %s\n", disk->filename);
            goto fail;
        }
        switch (file->format) {
            case MII_DD_FILE_DSK:
            case MII_DD_FILE_DO:
            case MII_DD_FILE_PO:
                res = disk_load_floppy_dsk_from_fatfs(drive,floppy, file, &fp);
                break;
            case MII_DD_FILE_NIB:
                res = disk_load_floppy_nib_from_fatfs(drive, floppy, file, &fp);
                break;
            case MII_DD_FILE_WOZ:
                res = disk_load_floppy_woz_from_fatfs(drive, floppy, file, &fp);
                break;
            case MII_DD_FILE_BDSK:
                res = disk_load_floppy_bdsk_from_fatfs(drive, floppy, file, &fp);
                break;
            default:
                printf("%s: unsupported format %d\n", __func__, file->format);
                res = -1;
                break;
        }
    } else {
        // bdsk есть → НЕ КОНВЕРТИРУЕМ
        if (!disk_open_bdsk_image_file(&fp, disk->directory, file->pathname, path, sizeof(path)))
            goto fail;
        res = disk_load_floppy_bdsk_from_fatfs(drive, floppy, file, &fp);
    }
    if (f_close(&fp) != FR_OK)
        res = -1;
    if (res >= 0 && disk->type == DISK_TYPE_WOZ) {
        if (!disk_open_original_image_file(disk->directory, disk->filename, &fp, path, sizeof(path)))
            res = -1;
        else {
            res = disk_restore_woz_map(&fp, floppy);
            if (f_close(&fp) != FR_OK)
                res = -1;
        }
    }
    if (res >= 0) {
        uint8_t track_id = floppy->track_id[floppy->qtrack];
        if (track_id >= MII_FLOPPY_TRACK_COUNT) {
            memcpy(floppy->curr_track_data, noize, sizeof(floppy->curr_track_data));
        } else {
            if (!disk_open_bdsk_image_file(&fp, disk->directory, file->pathname, path, sizeof(path))) {
                goto fail;
            }
            res = disk_load_floppy_bdsk_track_from_fatfs(drive, floppy, file, &fp, track_id);
            if (f_close(&fp) != FR_OK)
                res = -1;
        }
    }

    if (res < 0) {
        printf("Failed to load disk image to floppy: %d\n", res);
        goto fail;
    }
    if (conversion_active && disk_conversion_commit() < 0)
        goto fail;

    memcpy(mounted_floppy, floppy, sizeof(*floppy));
    g_dd_files[drive] = *file;
    g_loaded_disks[drive] = *disk;
    staging_cache = old_cache;

    // Enable the boot signature so the slot is now bootable
    int enable = 1;
    mii_slot_command(mii, slot, MII_SLOT_D2_SET_BOOT, &enable);
    
    // Reset VBL timer after disk loading - the long SD card read
    // may have caused the timer to accumulate negative cycles
    mii_video_reset_vbl_timer(mii);
    
    printf("Disk %s mounted successfully to drive %d\n", disk->filename, drive + 1);
    return 0;

fail:
    if (conversion_active) {
        conversion_active = false;
        FRESULT cleanup = f_unlink(conversion_path);
        if (cleanup != FR_OK)
            printf("Cannot remove disk conversion temporary file %s (%d)\n",
                   conversion_path, cleanup);
    }
    drive_cache[drive] = old_cache;
    return -1;
}

int disk_reload_track(uint8_t drive, uint8_t track_id, mii_t* mii) {
    if (drive >= 2 || track_id >= DSK_TRACKS)
        return -1;
    loaded_disk_t *disk = &g_loaded_disks[drive];
    if (!disk->loaded || !disk->filename[0]) {
        printf("No disk loaded in drive %d\n", drive + 1);
        return -1;
    }
    // Get the floppy structures from the disk2 card
    mii_floppy_t *floppies[2] = {NULL, NULL};
    int res = mii_slot_command(mii, g_disk2_slot, MII_SLOT_D2_GET_FLOPPY, floppies);
    if (res < 0 || !floppies[drive]) {
        printf("Failed to get floppy structure for drive %d (slot %d)\n", drive + 1, g_disk2_slot);
        return -1;
    }
    if (!disk_open_bdsk_image_file(&fp, disk->directory, disk->filename, path, sizeof(path))) {
        printf("Failed to open disk image %s\n", disk->filename);
        return -1;
    }
    mii_floppy_t *floppy = floppies[drive];
    mii_dd_file_t *file = &g_dd_files[drive];
    staging_floppy.tracks[track_id] = floppy->tracks[track_id];
    res = disk_load_floppy_bdsk_track_from_fatfs(drive, &staging_floppy, file, &fp, track_id);
    FRESULT close_result = f_close(&fp);

    if (res < 0 || close_result != FR_OK) {
        printf("Failed to load disk image track %d: %d (close %d)\n", track_id, res, close_result);
        return -1;
    }
    memcpy(floppy->curr_track_data, staging_floppy.curr_track_data, sizeof(floppy->curr_track_data));
    floppy->tracks[track_id] = staging_floppy.tracks[track_id];
    return 0;
}

static int
disk_write_floppy_bdsk_track_to_fatfs(
    int drive,
    mii_floppy_t   *floppy,
    mii_dd_file_t  *file,
    FIL            *fp,
    uint8_t         track_id
) {
    if (track_id >= DSK_TRACKS)
        return 0;

    mii_floppy_track_t *src = &floppy->tracks[track_id];

    if (!src->dirty)
        return 0;

    if (disk_dump_current_track(drive, track_id, floppy, file, fp) < 0)
        return -1;

    if (f_sync(fp) != FR_OK)
        return -1;

    return 0;
}

static int
disk_write_floppy_nib_track_to_fatfs(
    mii_floppy_t *floppy,
    FIL *fp,
    uint8_t track_id
) {
    /// unsupported for now
    return 0;
}

static int
disk_write_floppy_woz_track_to_fatfs(
    mii_floppy_t *floppy,
    FIL *fp,
    uint8_t track_id
) {
    /// unsupported for now
    return 0;
}

int disk_write_track(uint8_t drive, uint8_t track_id, mii_t* mii) {
    loaded_disk_t *disk = &g_loaded_disks[drive];
    if (!disk->loaded || !disk->filename[0]) {
        printf("No disk loaded in drive %d\n", drive + 1);
        return -1;
    }
    if (!disk->write_back) {
        printf("RO disk in drive %d\n", drive + 1);
        return -1;
    }
    // Get the floppy structures from the disk2 card
    mii_floppy_t *floppies[2] = {NULL, NULL};
    int res = mii_slot_command(mii, g_disk2_slot, MII_SLOT_D2_GET_FLOPPY, floppies);
    if (res < 0 || !floppies[drive]) {
        printf("Failed to get floppy structure for drive %d (slot %d)\n", drive + 1, g_disk2_slot);
        return -1;
    }
    if (!disk_open_bdsk_image_file(&fp, disk->directory, disk->filename, path, sizeof(path))) {
        printf("Failed to open disk image %s\n", disk->filename);
        return -1;
    }
    mii_floppy_t *floppy = floppies[drive];
    mii_dd_file_t *file = &g_dd_files[drive];
    res = disk_write_floppy_bdsk_track_to_fatfs(drive, floppy, file, &fp, track_id);
    FRESULT close_result = f_close(&fp);

    if (res < 0 || close_result != FR_OK) {
        printf("Failed to write disk image track %d: %d (close %d)\n",
               track_id, res, close_result);
        return -1;
    }
    floppy->tracks[track_id].dirty = 0;
    floppy->seed_saved = floppy->seed_dirty;
    return 0;
}

// Eject a disk from the emulator
int disk_eject_from_emulator(int drive, mii_t *mii, int slot) {
    if (drive < 0 || drive > 1) return -1;
    
    // Get the floppy structures from the disk2 card
    mii_floppy_t *floppies[2] = {NULL, NULL};
    int res = mii_slot_command(mii, slot, MII_SLOT_D2_GET_FLOPPY, floppies);
    if (res < 0 || !floppies[drive]) {
        printf("Failed to get floppy structure for drive %d\n", drive + 1);
        return -1;
    }
    
    /* 🔴 flush current track before eject */
    uint8_t track_id = floppies[drive]->track_id[floppies[drive]->qtrack];
    if (!floppies[drive]->write_protected &&
        track_id < MII_FLOPPY_TRACK_COUNT &&
        floppies[drive]->tracks[track_id].dirty)
    {
        if (disk_write_track(drive, track_id, mii) < 0) {
            printf("Cannot eject drive %d: track write failed\n", drive + 1);
            return -1;
        }
    }
    
    // Re-initialize the floppy (clears all data, makes it "empty")
    mii_floppy_init(floppies[drive]);
    
    // Clear the static file structure
    memset(&g_dd_files[drive], 0, sizeof(g_dd_files[drive]));
    
    printf("Drive %d ejected\n", drive + 1);
    return 0;
}

// What was written to the disks and is not on the card yet (before a restart)
void disk_flush(mii_t *mii) {
    mii_floppy_t *floppies[2] = {NULL, NULL};
    if (mii_slot_command(mii, g_disk2_slot, MII_SLOT_D2_GET_FLOPPY, floppies) < 0)
        return;
    for (int d = 0; d < 2; d++) {
        if (!floppies[d] || !g_loaded_disks[d].loaded || floppies[d]->write_protected)
            continue;
        uint8_t track = floppies[d]->track_id[floppies[d]->qtrack];
        if (track < MII_FLOPPY_TRACK_COUNT && floppies[d]->tracks[track].dirty)
            disk_write_track(d, track, mii);
    }
}
