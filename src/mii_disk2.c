/*
 * mii_disk2.c
 *
 * Copyright (C) 2023 Michel Pollet <buserror@gmail.com>
 *
 * SPDX-License-Identifier: MIT
 */

#define _GNU_SOURCE // for asprintf
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include "mii.h"
#include "mii_bank.h"

#include "mii_woz.h"
#include "mii_disk2.h"

#ifdef MII_RP2350
#include "mii_disk2_asm.h"
#endif

uint8_t track_buf[MII_FLOPPY_MAX_TRACK_SIZE]; // avoids malloc

// RP2350
#ifdef MII_RP2350
static mii_card_disk2_t mii_card_disk2 = { 0 };
const uint8_t noize[MII_FLOPPY_MAX_TRACK_SIZE] = {
    /* 256-байтный шумовой блок, повторённый 26 раз */
    /* block 0 */
    0xA7,0x3C,0x91,0x5E,0xD4,0x1F,0x88,0x62,0xB9,0x04,0xE3,0x7A,0x2D,0xC1,0x56,0x9B,
    0x6F,0x18,0xE9,0x43,0xA2,0x7C,0x0F,0xD1,0x95,0x3A,0x68,0xBE,0x24,0xF7,0x50,0x8D,
    0x1A,0xC7,0x72,0xE4,0x39,0x96,0x5D,0xA8,0x0B,0xF1,0x64,0x2E,0xCB,0x87,0x14,0x9F,
    0xD8,0x31,0x7E,0xA5,0x42,0xE0,0x6B,0x1C,0x90,0xF5,0x28,0xBD,0x53,0x86,0xDA,0x0E,
    0x75,0xC4,0x19,0xAF,0x60,0xE8,0x33,0x9C,0xD2,0x47,0x8A,0xF0,0x2B,0x61,0xBE,0x14,
    0x97,0x5A,0xC0,0xED,0x36,0xA1,0x78,0x0D,0xF9,0x24,0x6E,0x93,0xB7,0x48,0xD5,0x1F,
    0x82,0x3D,0xE7,0x59,0xA4,0x6C,0x10,0xCB,0xF3,0x2A,0x95,0x7F,0xD0,0x41,0x8E,0xB6,
    0x0C,0xEA,0x34,0x61,0x9A,0xF8,0x25,0xD9,0x4E,0x87,0xB2,0x1B,0x6F,0xC5,0x30,0xAD,
    0x52,0xE1,0x79,0x08,0x9E,0xF4,0x2F,0x63,0xBC,0x15,0xD7,0x4A,0x80,0xE9,0x36,0xA3,
    0x5C,0x1D,0xF2,0x67,0x98,0x0A,0xC6,0x3B,0xE4,0x71,0xAF,0x24,0x8B,0xD1,0x59,0x90,
    0xF7,0x0F,0x62,0xB8,0x35,0xCE,0x84,0x1A,0xA0,0x6D,0xE2,0x4F,0x93,0x28,0xFD,0x57,
    0xC1,0x78,0x0E,0xA6,0x34,0xED,0x5B,0x92,0xF0,0x19,0x7C,0xC9,0x2D,0xB1,0x48,0xE6,
    0x83,0x14,0x9D,0xF5,0x6A,0x20,0xCF,0x57,0xA9,0x3E,0xD4,0x81,0x0B,0x6F,0xE8,0x95,
    0x42,0xBD,0x28,0xF1,0x5E,0xA7,0x10,0xC3,0x79,0xD8,0x34,0x8F,0xE0,0x1C,0xB5,0x6A,
    0x94,0x2E,0xF9,0x07,0xC0,0x58,0xAD,0x31,0xE5,0x7B,0x82,0x1F,0xD6,0xA1,0x4C,0x90,
    0xF3,0x26,0x68,0xBD,0x53,0x0D,0xC7,0x9A,0xE1,0x34,0x7F,0xA8,0x15,0xD2,0x4B,0x86,

    /* blocks 1..25 — тот же 256-байтный паттерн, повторённый */
#define REPEAT_25_TIMES \
    0xA7,0x3C,0x91,0x5E,0xD4,0x1F,0x88,0x62,0xB9,0x04,0xE3,0x7A,0x2D,0xC1,0x56,0x9B,\
    0x6F,0x18,0xE9,0x43,0xA2,0x7C,0x0F,0xD1,0x95,0x3A,0x68,0xBE,0x24,0xF7,0x50,0x8D,\
    0x1A,0xC7,0x72,0xE4,0x39,0x96,0x5D,0xA8,0x0B,0xF1,0x64,0x2E,0xCB,0x87,0x14,0x9F,\
    0xD8,0x31,0x7E,0xA5,0x42,0xE0,0x6B,0x1C,0x90,0xF5,0x28,0xBD,0x53,0x86,0xDA,0x0E

    REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES,
    REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES,
    REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES,
    REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES,
    REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES,
    REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES, REPEAT_25_TIMES,
    REPEAT_25_TIMES
#undef REPEAT_25_TIMES
};
static mii_card_disk2_t *rp2350_alloc_disk2(void) {
    return &mii_card_disk2;
}
#define DISK2_ALLOC() rp2350_alloc_disk2()
#else
#define DISK2_ALLOC() calloc(1, sizeof(mii_card_disk2_t))
#endif


enum {
	SIG_DR,			// data register
	SIG_WR,			// write register
	SIG_DRIVE,		// selected drive
	SIG_MOTOR,		// motor on/off
	SIG_READ_DR,
	SIG_LSS_CLK,
	SIG_LSS_SEQ,
	SIG_LSS_CMD,
	SIG_LSS_WRITE,
	SIG_LSS_LOAD,
	SIG_LSS_QA,
	SIG_LSS_RP,		// read pulse
	SIG_LSS_WB,		// write bit
	SIG_LSS_RANDOM,
	SIG_WRITE_CYCLE,
	SIG_COUNT
};
const char *sig_names[] = {
	"D2_DR", "D2_WR", "DRIVE", "MOTOR", "READ_DR",
	"LSS_CLK", "LSS_SEQ", "LSS_CMD", "LSS_WRITE", "LSS_LOAD",
	"LSS_QA", "LSS_RP", "LSS_WB", "LSS_RANDOM", "WRITE_CYCLE",
};


static void
_mii_disk2_lss_tick(
	mii_card_disk2_t *c );

// debug, used for mish, only supports one card tho (yet)
mii_card_disk2_t *_mish_d2 = NULL;

/*
 * This timer is used to turn off the motor after a second
 */
static uint64_t
_mii_floppy_motor_off_cb(
		mii_t * mii,
		void * param )
{
	mii_card_disk2_t *c = param;
	mii_floppy_t *f 	= &c->floppy[c->selected];
//	printf("%s drive %d off\n", __func__, c->selected);
	if (c->drive[c->selected].file && f->seed_dirty != f->seed_saved)
		mii_floppy_update_tracks(f, c->drive[c->selected].file);
	f->motor = 0;
	mii_raise_signal(c->sig + SIG_MOTOR, 0);
	return 0;
}

/*
 * Forward declaration - LSS callback is implemented after the ROM table
 */
static uint64_t
_mii_floppy_lss_cb(
		mii_t * mii,
		void * param );

// in disk_loader.c :
int disk_reload_track(uint8_t drive, uint8_t track_id, mii_t* mii);
// Write back any modified disk image track to SD card
int disk_write_track(uint8_t drive, uint8_t track_id, mii_t* mii);

static uint8_t
_mii_disk2_switch_track(
		mii_t *mii,
		mii_card_disk2_t *c,
		int delta)
{
	mii_floppy_t *f = &c->floppy[c->selected];
	int qtrack = f->qtrack + delta;
	if (qtrack < 0) qtrack = 0;
	if (qtrack >= MII_FLOPPY_TRACK_COUNT * 4)
			qtrack = (MII_FLOPPY_TRACK_COUNT * 4) -1;
	if (qtrack == f->qtrack)
		return f->qtrack;

	uint8_t track_id = f->track_id[f->qtrack];
	uint8_t track_id_new = f->track_id[qtrack];
	if (track_id != track_id_new && track_id != MII_FLOPPY_NOISE_TRACK) {
		if (track_id == 0 && c->vcd)
			_mii_disk2_vcd_debug(c, 0);
		if (!f->write_protected &&
        	track_id < MII_FLOPPY_TRACK_COUNT &&
        	f->tracks[track_id].dirty
		) {
			if (disk_write_track(c->selected, track_id, mii) < 0)
				return f->qtrack;
		}
	}
	if (track_id_new >= MII_FLOPPY_TRACK_COUNT)
		track_id_new = MII_FLOPPY_NOISE_TRACK;
	if (track_id != track_id_new) {
		if (track_id_new != MII_FLOPPY_NOISE_TRACK) {
			if (disk_reload_track(c->selected, track_id_new, mii) < 0)
				return f->qtrack;
		} else {
			memcpy(f->curr_track_data, noize, sizeof(noize));
		}
	}
	/* adapt the bit position from one track to the others, from WOZ specs */
	if (track_id_new != MII_FLOPPY_NOISE_TRACK) {
		uint32_t track_size = f->tracks[track_id].bit_count;
		uint32_t new_size = f->tracks[track_id_new].bit_count;
		uint32_t new_pos = f->bit_position * new_size / track_size;
		f->bit_position = new_pos;
	}
	f->qtrack = qtrack;
	return f->qtrack;
}


static int
_mii_disk2_init(
		mii_t * mii,
		struct mii_slot_t *slot )
{
	mii_card_disk2_t *c = DISK2_ALLOC();
	if (!c) {
		printf("ERROR: Failed to allocate Disk II card structure\n");
		return -1;
	}
	slot->drv_priv = c;
	c->mii = mii;
	printf("%s loading in slot %d\n", __func__, slot->id + 1);
	uint16_t addr = 0xc100 + (slot->id * 0x100);
	mii_rom_t * rom = mii_rom_get("disk2_p5");
	mii_bank_write(
			&mii->bank[MII_BANK_CARD_ROM],
			addr, rom->rom, 256);
	// Disable boot signature until a disk is mounted
	// The boot signature is $A2 $20 at $Cn00-$Cn01, change first byte to disable
	uint8_t disabled_sig = 0x00;  // Changed from $A2
	mii_bank_write(&mii->bank[MII_BANK_CARD_ROM], addr, &disabled_sig, 1);
	printf("Disk II boot signature disabled until disk is mounted\n");

	c->sig = mii_alloc_signal(&mii->sig_pool, 0, SIG_COUNT, sig_names);
	for (int i = 0; i < SIG_COUNT; i++)
		c->sig[i].flags |= SIG_FLAG_FILTERED;
	for (int i = 0; i < 2; i++) {
		mii_dd_t *dd = &c->drive[i];
		dd->slot_id = slot->id + 1;
		dd->drive = i + 1;
		dd->slot = slot;
		asprintf((char **)&dd->name, "Disk ][ S:%d D:%d",
				dd->slot_id, dd->drive);
		mii_floppy_init(&c->floppy[i]);
		c->floppy[i].id = i;
		dd->floppy = &c->floppy[i];
	}
	mii_dd_register_drives(&mii->dd, c->drive, 2);
	char *n;
	asprintf(&n, "Disk ][ S:%d motor off", slot->id + 1);
	c->timer_off 	= mii_timer_register(mii, _mii_floppy_motor_off_cb, c, 0, n);
	asprintf(&n, "Disk ][ S:%d LSS", slot->id + 1);
	c->timer_lss 	= mii_timer_register(mii, _mii_floppy_lss_cb, c, 0, n);
	_mish_d2 = c;
	return 0;
}

// Debug counters - declared extern so they can be reset
static uint32_t lss_dbg_count = 0;
static uint32_t lss_tick_count = 0;
static uint32_t lss_valid_count = 0;
static int cpu_read_count = 0;

static void
_mii_disk2_reset(
		mii_t * mii,
		struct mii_slot_t *slot )
{
	mii_card_disk2_t *c = slot->drv_priv;
	printf("Disk II reset\n");
	// Reset debug counters
	lss_dbg_count = 0;
	lss_tick_count = 0;
	lss_valid_count = 0;
	cpu_read_count = 0;
	// Reset both drives
	for (int i = 0; i < 2; i++) {
		c->selected = i;
		_mii_floppy_motor_off_cb(mii, c);
		// NO NOT Reset floppy head position to track 0
		// BECAUSE it point to wrong track_id (not related to curr_track_data)
	//	c->floppy[i].qtrack = 0;
	//	memcpy(c->floppy[i].curr_track_data, noize, MII_FLOPPY_MAX_TRACK_SIZE);
		c->floppy[i].bit_position = 0;
		c->floppy[i].stepper = 0;
	}
	c->selected = 0;
	c->data_register = 0;
	c->write_register = 0;
	c->head = 0;
	c->clock = 0;
	c->lss_mode = 0;
	c->lss_skip = 0;
	mii_raise_signal(c->sig + SIG_DRIVE, 0);
}

static uint8_t
_mii_disk2_access(
	mii_t * mii, struct mii_slot_t *slot,
	uint16_t addr, uint8_t byte, bool write)
{
	mii_card_disk2_t *c = slot->drv_priv;
	mii_floppy_t * f = &c->floppy[c->selected];
	uint8_t ret = 0;

	int psw = addr & 0x0F;
	int p = psw >> 1, on = psw & 1;
	switch (psw) {
		case 0x00 ... 0x07: {
			static const int8_t delta[4][4] = {
				{0, 1, 2, -1}, {-1, 0, 1, 2}, {-2, -1, 0, 1}, {1, -2, -1, 0},
			};
			if (on) {
				_mii_disk2_switch_track(mii, c, delta[f->stepper][p] * 2);
				f->stepper = p;
			}
		}	break;
		case 0x08:
		case 0x09: {
			// motor on/off
			if (on) {
				mii_timer_set(mii, c->timer_off, 0);
				mii_timer_set(mii, c->timer_lss, 1);
				f->motor = 1;
				mii_raise_signal(c->sig + SIG_MOTOR, 1);
			} else {
				int32_t timer = mii_timer_get(mii, c->timer_off);
				mii_timer_set(mii, c->timer_off,
						timer + (1000000 * mii->speed)); // one second
			}
		}	break;
		case 0x0A:
		case 0x0B: {
			if (on != c->selected) {
				c->selected = on;
			//	printf("SELECTED DRIVE: %d\n", c->selected);
				c->floppy[on].motor = f->motor;
				f->motor = 0;
				mii_raise_signal(c->sig + SIG_MOTOR, 0);
			}
		}	break;
		case 0x0C:
		case 0x0D:
			c->lss_mode = (c->lss_mode & ~(1 << Q6_LOAD_BIT)) | (!!on << Q6_LOAD_BIT);
			if (!(c->lss_mode & (1 << Q7_WRITE_BIT)) && f->heat) {
				uint8_t 	track_id = f->track_id[f->qtrack];
				uint32_t 	byte_index 	= f->bit_position >> 3;
				unsigned int dstb = byte_index / MII_FLOPPY_HM_HIT_SIZE;
				f->heat->read.map[track_id][dstb] = 255;
				f->heat->read.seed++;
				mii_raise_signal(c->sig + SIG_READ_DR, c->data_register);
			}
			break;
		case 0x0E:
		case 0x0F:
			c->lss_mode = (c->lss_mode & ~(1 << Q7_WRITE_BIT)) | (!!on << Q7_WRITE_BIT);
			break;
	}
	switch (c->lss_mode & ((1 << Q6_LOAD_BIT) | (1 << Q7_WRITE_BIT))) {
		// off | off | 	Read data register
		case 0:
			ret = c->data_register;
			// Removed verbose debug - disk reads working
			break;
		// on  | off | 	Read status register
		case (1 << Q6_LOAD_BIT):
			if (write) {
			//	printf("%s: IMW Write something register? %2x\n", __func__,byte);
			}
			ret = c->iwm_mode;
			break;
		// on  | on  | 	Write mode register (if drive is off)
		//				data register       (if drive is on)
		case (1 << Q6_LOAD_BIT) | (1 << Q7_WRITE_BIT):
			if (f->motor) {
				if (write) {
				//	if (!(byte &0x80))
				//		printf("WRITE PC:%04x %4.4x: %2.2x\n",
				//				mii->cpu.PC, addr, byte);
					c->write_register = byte;
					if (c->vcd) {
						mii_raise_signal(c->sig + SIG_WR, byte);
						uint8_t delta = c->vcd->cycle - c->debug_last_write;

						mii_raise_signal_float(
								c->sig + SIG_WRITE_CYCLE, c->debug_last_duration != delta, 0);
						c->debug_last_duration = delta;
						c->debug_last_write = c->vcd->cycle;
					}
				}
				ret = c->data_register;
			} else {
				if (write) {
					c->iwm_mode = byte;
				}
				ret  = c->iwm_mode;
			}
			break;
		// off | on  | Read handshake register
		case (1 << Q7_WRITE_BIT):
		//	printf("%s read handshake register\n", __func__);
			// IWM ready and No Underrun
			ret = (1 << 7) | (1 << 6);
			break;
	}
//	ret = on ? byte : c->data_register;

	return ret;
}

static int
_mii_disk2_command(
		mii_t * mii,
		struct mii_slot_t *slot,
		uint32_t cmd,
		void * param)
{
	mii_card_disk2_t *c = slot->drv_priv;
	int res = -1;
	switch (cmd) {
		case MII_SLOT_DRIVE_COUNT:
			if (param) {
				*(int *)param = 2;
				res = 0;
			}
			break;
		case MII_SLOT_DRIVE_WP ... MII_SLOT_DRIVE_WP + 2 - 1: {
			int drive = cmd - MII_SLOT_DRIVE_WP;
			int *wp = param;
			if (wp) {
				res = 0;
				printf("Drive %d WP: 0x%x set %s\n", drive,
							c->floppy[drive].write_protected,
							*wp ? "ON" : "OFF");
				c->floppy[drive].write_protected =
						(c->floppy[drive].write_protected &
											~(MII_FLOPPY_WP_MANUAL))|
						(*wp ? MII_FLOPPY_WP_MANUAL : 0);
			}
		}	break;
		case MII_SLOT_DRIVE_LOAD ... MII_SLOT_DRIVE_LOAD + 2 - 1: {
			int drive = cmd - MII_SLOT_DRIVE_LOAD;
			const char *pathname = param;
			mii_dd_file_t *file = NULL;
			if (pathname && *pathname) {
				if (c->drive[drive].file &&
						!strcmp(c->drive[drive].file->pathname, pathname)) {
					printf("%s D%d Same file, not reloading\n",
							__func__, drive);
					return 0;
				}
				file = mii_dd_file_load(&mii->dd, pathname, O_RDWR);
				if (!file)
					return -1;
			}
			// reinit all tracks, bits, maps etc
			mii_floppy_init(&c->floppy[drive]);
			mii_dd_drive_load(&c->drive[drive], file);
			mii_floppy_load(&c->floppy[drive], file);
			res = 0;
		}	break;
		case MII_SLOT_D2_GET_FLOPPY: {
			if (param) {
				mii_floppy_t ** fp = param;
				fp[0] = &c->floppy[0];
				fp[1] = &c->floppy[1];
				res = 0;
			}
		}	break;
		case MII_SLOT_D2_SET_BOOT: {
			// Enable or disable the boot signature
			int enable = param ? *(int*)param : 1;
			uint16_t addr = 0xc100 + (slot->id * 0x100);
			if (enable) {
				// Restore the correct boot signature ($A2)
				mii_rom_t * rom = mii_rom_get("disk2_p5");
				if (rom) {
					uint8_t boot_sig = rom->rom[0];  // Should be $A2
					mii_bank_write(&mii->bank[MII_BANK_CARD_ROM], addr, &boot_sig, 1);
					printf("Disk II boot signature enabled ($%02X)\n", boot_sig);
				}
			} else {
				// Disable the boot signature
				uint8_t disabled_sig = 0x00;
				mii_bank_write(&mii->bank[MII_BANK_CARD_ROM], addr, &disabled_sig, 1);
				printf("Disk II boot signature disabled\n");
			}
			res = 0;
		}	break;
	}
	return res;
}

static mii_slot_drv_t _driver = {
	.name = "disk2",
	.desc = "Apple Disk ][",
	.init = _mii_disk2_init,
	.reset = _mii_disk2_reset,
	.access = _mii_disk2_access,
	.command = _mii_disk2_command,
};
MI_DRIVER_REGISTER(_driver);

void
_mii_disk2_vcd_debug(
	mii_card_disk2_t *c,
	int on)
{
	if (c->vcd) {
		mii_vcd_close(c->vcd);
		c->vcd = NULL;
		printf("VCD OFF\n");
	} else {
		c->vcd = calloc(1, sizeof(*c->vcd));
		// 2Mhz clock
		mii_vcd_init(c->mii, "/tmp/disk2.vcd", c->vcd, 500);
		printf("VCD ON\n");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_DR, 8, "DR");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_WR, 8, "WR");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_DRIVE, 1, "DRIVE");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_MOTOR, 1, "MOTOR");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_READ_DR, 8, "READ");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_CLK, 1, "LSS_CLK");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_SEQ, 4, "LSS_SEQ");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_CMD, 4, "LSS_CMD");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_WRITE, 1, "LSS_W/R");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_LOAD, 1, "LSS_L/S");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_QA, 1, "LSS_QA");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_RP, 1, "LSS_RP");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_WB, 1, "LSS_WB");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_LSS_RANDOM, 1, "LSS_RANDOM");
		mii_vcd_add_signal(c->vcd, c->sig + SIG_WRITE_CYCLE, 1, "WRITE_CYCLE");
		mii_vcd_start(c->vcd);
		// put the LSS state in the VCD to start with
		mii_raise_signal(c->sig + SIG_LSS_QA,
					!!(c->lss_mode & (1 << QA_BIT)));
		mii_raise_signal(c->sig + SIG_LSS_WRITE,
					!!(c->lss_mode & (1 << Q7_WRITE_BIT)));
		mii_raise_signal(c->sig + SIG_LSS_LOAD,
					!!(c->lss_mode & (1 << Q6_LOAD_BIT)));
	}
}

/* Sather Infamous Table, pretty much verbatim
									WRITE
	-----------READ PULSE---------		-—------NO READ PULSE--------
	----SHIFT-----	-----LOAD-----		----SHIFT-----	-----LOAD-----
SEQ --QA'-	--QA--	--QA'-	--QA--		 --QA'-	--QA--	--QA'-	--QA--
0-	18-NOP	18-NOP	18-NOP	18-NOP		18-NOP	18-NOP	18-NOP	18-NOP
1-	28-NOP	28-NOP	28-NOP	28-NOP		28-NOP	28-NOP	28-NOP	28-NOP
2-	39-SL0	39-SL0	3B-LD	3B-LD		39-SL0	39-SL0	3B-LD	3B-LD
3-	48-NOP	48-NOP	48-NOP	48-NOP		48-NOP	48-NOP	48-NOP	48-NOP
4-	58-NOP	58-NOP	58-NOP	58-NOP		58-NOP	58-NOP	58-NOP	58-NOP
5-	68-NOP	68-NOP	68-NOP	68-NOP		68-NOP	68-NOP	68-NOP	68-NOP
6-	78-NOP	78-NOP	78-NOP	78-NOP		78-NOP	78-NOP	78-NOP	78-NOP
7-	08-NOP	88-NOP	08-NOP	88-NOP		08-NOP	88-NOP	08-NOP	88-NOP
8-	98-NOP	98-NOP	98-NOP	98-NOP		98-NOP	98-NOP	98-NOP	98-NOP
9-	A8-NOP	A8-NOP	A8-NOP	A8-NOP		A8-NOP	A8-NOP	A8-NOP	A8-NOP
A-	B9-SL0	B9-SL0	BB-LD	BB-LD		B9-SL0	B9-SL0	BB-LD	BB-LD
B-	C8-NOP	C8-NOP	C8-NOP	C8-NOP		C8-NOP	C8-NOP	C8-NOP	C8-NOP
C-	D8-NOP	D8-NOP	D8-NOP	D8-NOP		D8-NOP	D8-NOP	D8-NOP	D8-NOP
D-	E8-NOP	E8-NOP	E8-NOP	E8-NOP		E8-NOP	E8-NOP	E8-NOP	E8-NOP
E-	F8-NOP	F8-NOP	F8-NOP	F8-NOP		F8-NOP	F8-NOP	F8-NOP	F8-NOP
F-	88-NOP	08-NOP	88-NOP	08-NOP		88-NOP	08-NOP	88-NOP	08-NOP
									READ
	------------SHIFT------------		-------------LOAD------------
	-----QA'------	------QA------		-----QA'------	-----QA------
	--RP--	-NORP-	--RP--	-NORP-		--RP--	-NORP-	--RP--	-NORP-
0-	18-NOP	18-NOP	18-NOP	18-NOP		0A-SR	0A-SR	0A-SR	0A-SR
1-	2D-SL1	2D-SL1	38-NOP	38-NOP		0A-SR	0A-SR	0A-SR	0A-SR
2-	D8-NOP	38-NOP	08-NOP	28-NOP		0A-SR	0A-SR	0A-SR	0A-SR
3-	D8-NOP	48-NOP	48-NOP	48-NOP		0A-SR	0A-SR	0A-SR	0A-SR
4-	D8-NOP	58-NOP	D8-NOP	58-NOP		0A-SR	0A-SR	0A-SR	0A-SR
5-	D8-NOP	68-NOP	D8-NOP	68-NOP		0A-SR	0A-SR	0A-SR	0A-SR
6-	D8-NOP	78-NOP	D8-NOP	78-NOP		0A-SR	0A-SR	0A-SR	0A-SR
7-	D8-NOP	88-NOP	D8-NOP	88-NOP		0A-SR	0A-SR	0A-SR	0A-SR
8-	D8-NOP	98-NOP	D8-NOP	98-NOP		0A-SR	0A-SR	0A-SR	0A-SR
9-	D8-NOP	29-SL0	D8-NOP	A8-NOP		0A-SR	0A-SR	0A-SR	0A-SR
A-	CD-SL1	BD-SL1	D8-NOP	B8-NOP		0A-SR	0A-SR	0A-SR	0A-SR
B-	D9-SL0	59-SL0	D8-NOP	C8-NOP		0A-SR	0A-SR	0A-SR	0A-SR
C-	D9-SL0	D9-SL0	D8-NOP	A0-CLR		0A-SR	0A-SR	0A-SR	0A-SR
D-	D8-NOP	08-NOP	E8-NOP	E8-NOP		0A-SR	0A-SR	0A-SR	0A-SR
E-	FD-SL1	FD-SL1	F8-NOP	F8-NOP		0A-SR	0A-SR	0A-SR	0A-SR
F-	DD-SL1	4D-SL1	E0-CLR	E0-CLR		0A-SR	0A-SR	0A-SR	0A-SR
*/
enum {
	WRITE 	= (1 << Q7_WRITE_BIT),
	LOAD 	= (1 << Q6_LOAD_BIT),
	QA1 	= (1 << QA_BIT),
	RP1 	= (1 << RP_BIT),
	/* This keeps the transposed table more readable, as it looks like the book */
	READ = 0, SHIFT = 0, QA0 = 0, RP0 = 0,
};
// And this is the same Sather table (Figure 9.11, page 9-20) but transposed
static const uint8_t lss_rom16s[16][16] = {
[WRITE|RP0|SHIFT|QA0]={	0x18,0x28,0x39,0x48,0x58,0x68,0x78,0x08,0x98,0xA8,0xB9,0xC8,0xD8,0xE8,0xF8,0x88 },
[WRITE|RP0|SHIFT|QA1]={	0x18,0x28,0x39,0x48,0x58,0x68,0x78,0x88,0x98,0xA8,0xB9,0xC8,0xD8,0xE8,0xF8,0x08 },
[WRITE|RP0|LOAD|QA0]={	0x18,0x28,0x3B,0x48,0x58,0x68,0x78,0x08,0x98,0xA8,0xBB,0xC8,0xD8,0xE8,0xF8,0x88 },
[WRITE|RP0|LOAD|QA1]={	0x18,0x28,0x3B,0x48,0x58,0x68,0x78,0x88,0x98,0xA8,0xBB,0xC8,0xD8,0xE8,0xF8,0x08 },
[WRITE|RP1|SHIFT|QA0]={	0x18,0x28,0x39,0x48,0x58,0x68,0x78,0x08,0x98,0xA8,0xB9,0xC8,0xD8,0xE8,0xF8,0x88 },
[WRITE|RP1|SHIFT|QA1]={	0x18,0x28,0x39,0x48,0x58,0x68,0x78,0x88,0x98,0xA8,0xB9,0xC8,0xD8,0xE8,0xF8,0x08 },
[WRITE|RP1|LOAD|QA0]={	0x18,0x28,0x3B,0x48,0x58,0x68,0x78,0x08,0x98,0xA8,0xBB,0xC8,0xD8,0xE8,0xF8,0x88 },
[WRITE|RP1|LOAD|QA1]={	0x18,0x28,0x3B,0x48,0x58,0x68,0x78,0x88,0x98,0xA8,0xBB,0xC8,0xD8,0xE8,0xF8,0x08 },
[READ|SHIFT|QA0|RP1]={	0x18,0x2D,0xD8,0xD8,0xD8,0xD8,0xD8,0xD8,0xD8,0xD8,0xCD,0xD9,0xD9,0xD8,0xFD,0xDD },
[READ|SHIFT|QA0|RP0]={	0x18,0x2D,0x38,0x48,0x58,0x68,0x78,0x88,0x98,0x29,0xBD,0x59,0xD9,0x08,0xFD,0x4D },
[READ|SHIFT|QA1|RP1]={	0x18,0x38,0x08,0x48,0xD8,0xD8,0xD8,0xD8,0xD8,0xD8,0xD8,0xD8,0xD8,0xE8,0xF8,0xE0 },
[READ|SHIFT|QA1|RP0]={	0x18,0x38,0x28,0x48,0x58,0x68,0x78,0x88,0x98,0xA8,0xB8,0xC8,0xA0,0xE8,0xF8,0xE0 },
[READ|LOAD|QA0|RP1]={	0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A },
[READ|LOAD|QA0|RP0]={	0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A },
[READ|LOAD|QA1|RP1]={	0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A },
[READ|LOAD|QA1|RP0]={	0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A },
};

static const uint8_t SEQUENCER_ROM_16[256] __attribute__((unused)) = {
    // See Understanding the Apple IIe, Figure 9.11 The DOS 3.3 Logic State Sequencer
    // Note that the column order here is NOT the same as in Figure 9.11 for Q7 H (Write).
    //
    //                Q7 L (Read)                                     Q7 H (Write)
    //    Q6 L (Shift)            Q6 H (Load)             Q6 L (Shift)             Q6 H (Load)
    //  QA L        QA H        QA L        QA H        QA L        QA H        QA L        QA H
    // 1     0     1     0     1     0     1     0     1     0     1     0     1     0     1     0
    0x18, 0x18, 0x18, 0x18, 0x0A, 0x0A, 0x0A, 0x0A, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, // 0
    0x2D, 0x2D, 0x38, 0x38, 0x0A, 0x0A, 0x0A, 0x0A, 0x28, 0x28, 0x28, 0x28, 0x28, 0x28, 0x28, 0x28, // 1
    0xD8, 0x38, 0x08, 0x28, 0x0A, 0x0A, 0x0A, 0x0A, 0x39, 0x39, 0x39, 0x39, 0x3B, 0x3B, 0x3B, 0x3B, // 2
    0xD8, 0x48, 0x48, 0x48, 0x0A, 0x0A, 0x0A, 0x0A, 0x48, 0x48, 0x48, 0x48, 0x48, 0x48, 0x48, 0x48, // 3
    0xD8, 0x58, 0xD8, 0x58, 0x0A, 0x0A, 0x0A, 0x0A, 0x58, 0x58, 0x58, 0x58, 0x58, 0x58, 0x58, 0x58, // 4
    0xD8, 0x68, 0xD8, 0x68, 0x0A, 0x0A, 0x0A, 0x0A, 0x68, 0x68, 0x68, 0x68, 0x68, 0x68, 0x68, 0x68, // 5
    0xD8, 0x78, 0xD8, 0x78, 0x0A, 0x0A, 0x0A, 0x0A, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, // 6
    0xD8, 0x88, 0xD8, 0x88, 0x0A, 0x0A, 0x0A, 0x0A, 0x08, 0x08, 0x88, 0x88, 0x08, 0x08, 0x88, 0x88, // 7
    0xD8, 0x98, 0xD8, 0x98, 0x0A, 0x0A, 0x0A, 0x0A, 0x98, 0x98, 0x98, 0x98, 0x98, 0x98, 0x98, 0x98, // 8
    0xD8, 0x29, 0xD8, 0xA8, 0x0A, 0x0A, 0x0A, 0x0A, 0xA8, 0xA8, 0xA8, 0xA8, 0xA8, 0xA8, 0xA8, 0xA8, // 9
    0xCD, 0xBD, 0xD8, 0xB8, 0x0A, 0x0A, 0x0A, 0x0A, 0xB9, 0xB9, 0xB9, 0xB9, 0xBB, 0xBB, 0xBB, 0xBB, // A
    0xD9, 0x59, 0xD8, 0xC8, 0x0A, 0x0A, 0x0A, 0x0A, 0xC8, 0xC8, 0xC8, 0xC8, 0xC8, 0xC8, 0xC8, 0xC8, // B
    0xD9, 0xD9, 0xD8, 0xA0, 0x0A, 0x0A, 0x0A, 0x0A, 0xD8, 0xD8, 0xD8, 0xD8, 0xD8, 0xD8, 0xD8, 0xD8, // C
    0xD8, 0x08, 0xE8, 0xE8, 0x0A, 0x0A, 0x0A, 0x0A, 0xE8, 0xE8, 0xE8, 0xE8, 0xE8, 0xE8, 0xE8, 0xE8, // D
    0xFD, 0xFD, 0xF8, 0xF8, 0x0A, 0x0A, 0x0A, 0x0A, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, // E
    0xDD, 0x4D, 0xE0, 0xE0, 0x0A, 0x0A, 0x0A, 0x0A, 0x88, 0x88, 0x08, 0x08, 0x88, 0x88, 0x08, 0x08  // F
	// 0     1     1     3     4	 5     6     7     8     9     A     B     C     D     E     F
};

/*
 * RP2350 optimized LSS callback - avoids modulo operations and signal tracing
 */
#ifdef MII_RP2350
/*
 * Ultra-optimized LSS tick for RP2350 - minimizes branches and memory access
 * This is the hottest code path during disk access (~34k calls/frame)
 */
static inline void __attribute__((always_inline, hot))
_mii_disk2_lss_tick_fast(
	mii_card_disk2_t * __restrict__ c,
	mii_floppy_t * __restrict__ f,
	const uint8_t track_id,
	const uint8_t * __restrict__ track,
	const uint32_t bit_count)
{
	c->clock += 4;

	uint8_t rp = 0;
	const uint8_t clock_tick = (c->clock >= f->bit_timing);
	
	if (clock_tick) {
		const uint32_t bp = f->bit_position;
		const uint8_t bit = (track[bp >> 3] >> (7 - (bp & 7))) & 1;
		c->head = (c->head << 1) | bit;
		
		if ((c->head & 0xf) != 0) {
			f->random = 0;
			rp = (c->head >> 1) & 1;
		} else if (!f->random) {
			// Random bit needed - use LFSR (rare path)
			f->random = 1;
			static uint32_t lfsr = 0xACE1u;
			lfsr = (lfsr >> 1) ^ (-(lfsr & 1u) & 0xB400u);
			f->random_position = lfsr & 0xFFFF;
			if (f->random_position >= bit_count)
				f->random_position = 0;
			rp = (noize[f->random_position >> 3] >> (f->random_position & 7)) & 1;
			f->random_position++;
		} else {
			rp = (noize[f->random_position >> 3] >> (f->random_position & 7)) & 1;
			f->random_position++;
			if (f->random_position >= bit_count)
				f->random_position = 0;
		}
	}
	
	// Compute new mode - combine RP and QA bits
	const uint8_t qa = (c->data_register >> 7) & 1;
	c->lss_mode = (c->lss_mode & 0x0C) | (rp << RP_BIT) | (qa << QA_BIT);

	// ROM lookup and action
	const uint8_t cmd = lss_rom16s[c->lss_mode][c->lss_state];
	c->lss_state = cmd >> 4;
	
	const uint8_t action = cmd & 0xF;
	if (action & 0b1000) {
		const uint8_t op = action & 0b0011;
		if (op == 1) {
			c->data_register = (c->data_register << 1) | ((action >> 2) & 1);
		} else if (op == 2) {
			c->data_register = (c->data_register >> 1) | (f->write_protected ? 0x80 : 0);
		} else if (op == 3) {
			c->data_register = c->write_register;
			f->seed_dirty++;
		}
	} else if (action == 0) {
		c->data_register = 0;
	}

	// Advance bit position on clock tick
	if (clock_tick) {
		c->clock -= f->bit_timing;
		f->bit_position++;
		if (f->bit_position >= bit_count)
			f->bit_position = 0;
	}
}

// Set to 1 to use assembly LSS tick, 0 for C version
// NOTE: Assembly disabled until offsets are verified at runtime
#define USE_LSS_ASM 0

/*
 * Ultra-optimized batch LSS processing.
 * Key insight: most ticks don't trigger bit read (clock < bit_timing).
 * We process multiple ticks with minimal overhead.
 */
static void __attribute__((hot, flatten))
_mii_disk2_lss_batch(
	mii_card_disk2_t * __restrict__ c,
	mii_floppy_t * __restrict__ f,
	const uint8_t * __restrict__ track,
	const uint32_t bit_count,
	int ticks)
{
	// Local copies for register allocation
	uint16_t clock = c->clock;
	uint8_t head = c->head;
	uint8_t lss_mode = c->lss_mode;
	uint8_t lss_state = c->lss_state;
	uint8_t data_reg = c->data_register;
	uint32_t bp = f->bit_position;
	const uint8_t bit_timing = f->bit_timing;
	const uint8_t write_protected = f->write_protected;
	
	// Keep pointers to the ROM table in register
	const uint8_t (*lss_rom)[16] = lss_rom16s;
	
	// Prefetch the first track byte
	uint8_t current_byte = track[bp >> 3];
	uint32_t current_byte_idx = bp >> 3;
	
	while (ticks > 0) {
		clock += 4;
		uint8_t rp = 0;
		
		if (__builtin_expect(clock >= bit_timing, 0)) {
			// Clock tick - read bit from track
			const uint32_t byte_idx = bp >> 3;
			
			// Only reload byte if we moved to a new byte
			if (__builtin_expect(byte_idx != current_byte_idx, 0)) {
				current_byte_idx = byte_idx;
				current_byte = track[byte_idx];
				// Prefetch next byte
				__builtin_prefetch(&track[byte_idx + 1], 0, 3);
			}
			
			const uint8_t bit = (current_byte >> (7 - (bp & 7))) & 1;
			head = ((head << 1) | bit) & 0x0F;
			
			if ((head & 0x0F) != 0) {
				rp = (head >> 1) & 1;
			}
			
			clock -= bit_timing;
			bp++;
			if (__builtin_expect(bp >= bit_count, 0))
				bp = 0;
		}
		
		// Compute mode and do ROM lookup
		const uint8_t qa = data_reg >> 7;
		lss_mode = (lss_mode & 0x0C) | rp | (qa << 1);
		
		const uint8_t cmd = lss_rom[lss_mode][lss_state];
		lss_state = cmd >> 4;
		
		const uint8_t action = cmd & 0x0F;
		if (__builtin_expect(action & 0x08, 1)) {
			const uint8_t op = action & 0x03;
			if (op == 1) {
				data_reg = (data_reg << 1) | ((action >> 2) & 1);
			} else if (op == 2) {
				data_reg = (data_reg >> 1) | (write_protected ? 0x80 : 0);
			} else if (op == 3) {
				data_reg = c->write_register;
				f->seed_dirty++;
			}
		} else if (action == 0) {
			data_reg = 0;
		}
		
		ticks--;
	}
	
	// Write back
	c->clock = clock;
	c->head = head;
	c->lss_mode = lss_mode;
	c->lss_state = lss_state;
	c->data_register = data_reg;
	f->bit_position = bp;
}

static uint64_t
_mii_floppy_lss_cb(
		mii_t * mii,
		void * param )
{
	mii_card_disk2_t *c = param;
	mii_floppy_t *f = &c->floppy[c->selected];
	
	if (!f->motor)
		return 0;
	
	int32_t delta = mii_timer_get(mii, c->timer_lss);
	uint64_t ret = -delta + 1;
	int ticks = (-delta + 1) * 2;
	
	// CRITICAL: Cap ticks to prevent hang when timer falls behind!
	// One frame = 17030 cycles = ~2000 ticks. Cap at 4000 to allow catch-up.
	if (ticks > 4000) {
		ticks = 4000;
		ret = 2000;  // Return a reasonable period
	}
	
	const uint8_t track_id = f->track_id[f->qtrack];
	uint8_t *track = f->curr_track_data;
	
	if (track == NULL)
		return ret;
	
	const uint32_t bit_count = f->tracks[track_id].bit_count;
	
#if USE_LSS_ASM
	// Use assembly version - 8x unroll for maximum throughput
	const uint8_t *lss_rom = &lss_rom16s[0][0];
	while (ticks >= 8) {
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		ticks -= 8;
	}
	while (ticks > 0) {
		mii_disk2_lss_tick_asm(c, f, track, bit_count, lss_rom);
		ticks--;
	}
#else
	// если пишем (Q7=1) — используем точный tick, иначе быстрый batch
	if (c->lss_mode & (1 << Q7_WRITE_BIT)) {
		while (ticks-- > 0) {
			_mii_disk2_lss_tick(c);
		}
	} else {
		// Use optimized batch processing
		_mii_disk2_lss_batch(c, f, track, bit_count, ticks);
	}
#endif
	return ret;
}
#else
// Non-RP2350 version uses the full _mii_disk2_lss_tick with VCD support
static uint64_t
_mii_floppy_lss_cb(
		mii_t * mii,
		void * param )
{
	mii_card_disk2_t *c = param;
	mii_floppy_t *f 	= &c->floppy[c->selected];
	
	if (!f->motor)
		return 0;
	int32_t delta = mii_timer_get(mii, c->timer_lss);
	uint64_t ret = -delta + 1;
	int ticks = (-delta + 1) * 2;
	
	// CRITICAL: Cap ticks to prevent hang when timer falls behind!
	if (ticks > 4000) {
		ticks = 4000;
		ret = 2000;
	}
	
	while (ticks > 0) {
		_mii_disk2_lss_tick(c);
		ticks--;
	}
	return ret;
}
#endif

static void
_mii_disk2_lss_tick(
	mii_card_disk2_t *c )
{
	if (c->lss_skip) {
		c->lss_skip--;
		return;
	}
	mii_floppy_t *f = &c->floppy[c->selected];

	if (c->vcd)
		c->vcd->cycle += 1;
	c->clock += 4;	// 4 is 0.5us.. we run at 2MHz

	uint8_t 	track_id 	= f->track_id[f->qtrack];
	uint8_t * 	track 		= f->curr_track_data;
	
	// Debug: Check if track data is valid (limited)
	lss_tick_count++;
	if (track == NULL) {
		if (lss_dbg_count < 3) {
			printf("LSS: track_data[%d] is NULL!\n", track_id);
			lss_dbg_count++;
		}
		return;
	}
	
	uint32_t 	byte_index 	= f->bit_position >> 3;
	uint8_t 	bit_index 	= 7 - (f->bit_position & 7);
	uint8_t 	rp 			= 0;

	mii_raise_signal(c->sig + SIG_LSS_CLK, c->clock >= f->bit_timing);
	if (c->clock >= f->bit_timing) {
		uint8_t 	bit 	= track[byte_index];
		bit = (bit >> bit_index) & 1;
		c->head = (c->head << 1) | bit;
		// see WOZ spec for how we do this here
		if ((c->head & 0xf) == 0) {
			/* pick a random bit position for the random data */
			if (!f->random) {
				f->random = 1;
#ifdef MII_RP2350
				// Fast LFSR-based random for RP2350 instead of slow random()
				static uint32_t lfsr = 0xACE1u;
				lfsr = (lfsr >> 1) ^ (-(lfsr & 1u) & 0xB400u);
				f->random_position = lfsr % f->tracks[track_id].bit_count;
#else
				f->random_position = random() % f->tracks[track_id].bit_count;
#endif
			}
			bit = noize[f->random_position / 8];
			rp = (bit >> (f->random_position % 8)) & 1;
			f->random_position = (f->random_position + 1) % \
						f->tracks[track_id].bit_count;
		//		printf("RANDOM TRACK %2d %2d %2d : %d\n",
		//				track_id, byte_index, bit_index, rp);
			mii_raise_signal_float(c->sig + SIG_LSS_RANDOM, rp, 0);
		} else {
			f->random = 0;
			rp = (c->head >> 1) & 1;
			mii_raise_signal_float(c->sig + SIG_LSS_RANDOM, rp, 1);
		}
	}
	c->lss_mode = (c->lss_mode & ~(1 << RP_BIT)) | (rp << RP_BIT);
	c->lss_mode = (c->lss_mode & ~(1 << QA_BIT)) |
						(!!(c->data_register & 0x80) << QA_BIT);

	mii_raise_signal(c->sig + SIG_LSS_RP, rp);
	mii_raise_signal(c->sig + SIG_LSS_QA,
				!!(c->lss_mode & (1 << QA_BIT)));
	mii_raise_signal(c->sig + SIG_LSS_WRITE,
				!!(c->lss_mode & (1 << Q7_WRITE_BIT)));
	mii_raise_signal(c->sig + SIG_LSS_LOAD,
				!!(c->lss_mode & (1 << Q6_LOAD_BIT)));

	const uint8_t *rom 	= lss_rom16s[c->lss_mode];
	uint8_t cmd 	= rom[c->lss_state];
	uint8_t next 	= cmd >> 4;
	uint8_t action 	= cmd & 0xF;

	mii_raise_signal(c->sig + SIG_LSS_SEQ, c->lss_state);
	mii_raise_signal(c->sig + SIG_LSS_CMD, action);

	if (action & 0b1000) {	// Table 9.3 in Sather's book
		switch (action & 0b0011) {
			case 1:	// SL0/1
				c->data_register <<= 1;
				c->data_register |= !!(action & 0b0100);
				mii_raise_signal(c->sig + SIG_DR, c->data_register);
				// Debug: only count valid bytes, reduce noise
				if (c->data_register & 0x80) {
					lss_valid_count++;
				}
				break;
			case 2:	// SR
				c->data_register = (c->data_register >> 1) |
									(!!f->write_protected << 7);
				mii_raise_signal(c->sig + SIG_DR, c->data_register);
				break;
			case 3:	{// LD
				uint8_t 	track_id = f->track_id[f->qtrack];
				c->data_register = c->write_register;
				mii_raise_signal(c->sig + SIG_DR, c->data_register);
				f->seed_dirty++;
				if (f->heat && track_id < MII_FLOPPY_TRACK_COUNT) {
					uint32_t 	byte_index 	= f->bit_position >> 3;
					unsigned int dstb = byte_index/MII_FLOPPY_HM_HIT_SIZE;
					f->heat->write.map[track_id][dstb] = 255;
					f->heat->write.seed++;
				}
			}	break;
		}
	} else {	// CLR
		c->data_register = 0;
		mii_raise_signal(c->sig + SIG_DR, c->data_register);
	}
	if ((c->lss_mode & (1 << Q7_WRITE_BIT)) &&
					track_id < MII_FLOPPY_TRACK_COUNT) {
		// on state 0 and 8 we write a bit...
		if ((c->lss_state & 0b0111) == 0) {
			uint8_t bit = c->data_register >> 7;
//			uint8_t bit = !!(c->lss_state & 0x8);
			mii_raise_signal_float(c->sig + SIG_LSS_WB, 1, 0);
			if (!f->tracks[track_id].dirty) {
			//	printf("DIRTY TRACK %2d \n", track_id);
				f->tracks[track_id].dirty = 1;
				/*
				* This little trick allows to have all the track neatly aligned
				* on bit zero when formatting a floppy or doing a copy, this helps
				* debug quite a bit.
				*/
				if (f->tracks[track_id].virgin) {
					f->tracks[track_id].virgin = 0;
					f->bit_position = 0;
				//	if (track_id == 0)
				//		_mii_disk2_vcd_debug(c, 1);
				}
				f->seed_dirty++;
			}
			f->curr_track_data[byte_index] &= ~(1 << bit_index);
			f->curr_track_data[byte_index] |= (bit << bit_index);
		} else {
			mii_raise_signal_float(c->sig + SIG_LSS_WB, 0, 0);
		}
	}

	c->lss_state = next;
	if (c->clock >= f->bit_timing) {
		c->clock -= f->bit_timing;
		f->bit_position = (f->bit_position + 1) % f->tracks[track_id].bit_count;
	}
}

/*
 * Get the current disk motor state for UI display.
 * Returns: 0 = both motors off, 1 = drive 1 motor on, 2 = drive 2 motor on
 */
int
mii_disk2_get_motor_state(void)
{
	if (!_mish_d2)
		return 0;
	
	mii_card_disk2_t *c = _mish_d2;
	if (c->floppy[0].motor)
		return 1;
	if (c->floppy[1].motor)
		return 2;
	return 0;
}
