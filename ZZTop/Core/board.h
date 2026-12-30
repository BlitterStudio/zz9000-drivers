/*
 * ZZTop board access: discovery, register I/O and health readout.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZZTOP_BOARD_H
#define ZZTOP_BOARD_H

#include <exec/types.h>
#include "fw_release.h"
#include "zz9000_hw.h"
#include "zzcfg_query.h"

/* The ZZ9000 found at startup. `regs` is the Zorro register window
 * (ConfigDev cd_BoardAddr); every other module goes through it. */
struct board {
	volatile UBYTE *regs;
	UBYTE zorro;            /* 2 or 3 */
	UWORD hw_version;
	UWORD fw_version;       /* major << 8 | minor */
	UWORD fw_patch;         /* release patch, valid when fw_patch_known */
	BOOL fw_patch_known;    /* ZZ_FW_CAP_FW_VERSION_PATCH advertised */
	UWORD fw_rc;            /* recognised running candidate, 0 otherwise */
	UWORD fw_caps;          /* ZZ_REG_FW_CAPABILITIES */
	ULONG zz9k_caps;        /* zz9k.library ZZ9KQueryCaps bits, 0 without */
	BOOL zz9k_library;      /* zz9k.library opened and answered */
	/* The card can gate the RasterIX clock (config key 47 present);
	 * fixed per boot and read once at startup. */
	BOOL has_rasterix_clock;
	/* The card can scale the ARM CPU clock (config key 48 present);
	 * fixed per boot and read once at startup. */
	BOOL has_cpu_clock;
	/* The card has the Zorro III bus level setting (config key 50
	 * present); fixed per boot and read once at startup. */
	BOOL has_z3_write;
	/* The firmware reads the cpu_overclock key (config key 52 present);
	 * fixed per boot and read once at startup. */
	BOOL has_cpu_overclock;
	/* Build id text from zzcfg_build_id_text, read once at startup; empty
	 * when the firmware reports none. */
	char fw_build[ZZ_CFG_BUILD_ID_TEXT_SIZE];
};

extern struct board board;

/* Find the card; FALSE when no ZZ9000 is configured. */
BOOL board_find(void);

/* Re-read the firmware version and capability registers (they are
 * fixed per boot, but cheap and the source of truth). */
void board_refresh_identity(void);

/* Version of the running image, including a recognised release candidate. */
struct fwrel_version board_fw_version(void);

/* Remember a verified online candidate by its BOOT.bin build ID. */
void board_record_candidate(const char *build, const char *tag);

/* "3.0.0-rc3", "2.8.1", or "2.8" without a reported patch level.
 * ", build e584154ba767" follows when the firmware reports a build id. */
void board_fw_version_text(char *buf, ULONG size);

/* The running bitstream's release variant (enum fwrel_variant), or
 * FWREL_VARIANT_UNKNOWN before firmware 2.8 or when unidentified. */
int board_variant(void);

UWORD board_read16(ULONG offset);
void board_write16(ULONG offset, UWORD value);

/* Firmware generations that gate whole features. */
#define BOARD_FW_AT_LEAST(maj, min) \
	(board.fw_version >= (UWORD)(((maj) << 8) | (min)))
BOOL board_has_cfg(void);          /* ZZ9000.CFG mailbox: firmware 2.3+ */
BOOL board_has_cap(UWORD bit);     /* ZZ_FW_CAP_* */

/* Health and peripherals. Temperatures are tenths of a degree C and
 * voltages hundredths of a volt, both straight from the XADC registers. */
#define BOARD_TEMP_UNAVAILABLE (-32768)
struct board_health {
	WORD temp_tenths;           /* smoothed, or BOARD_TEMP_UNAVAILABLE */
	WORD temp_min_tenths;       /* since start or last reset (raw) */
	WORD temp_max_tenths;
	UWORD vccaux_centi;
	UWORD vccint_centi;
	BOOL ax_present;            /* ZZ9000AX audio daughterboard */
	UWORD usb_status;           /* raw ZZ_REG_USB_STATUS */
	UWORD sd_status;            /* raw ZZ_REG_SD_STATUS */
	UWORD sd_boot_status;       /* raw ZZ_REG_SD_BOOT_STATUS */
	BOOL vcap_stats_valid;      /* ZZ_FW_CAP_VIDEOCAP_STATS advertised */
	UWORD vcap_stats;           /* raw ZZ_REG_VIDEOCAP_STATS when valid */
};

/* Sample every health register once; the smoothing and min/max state
 * persist across calls. */
void board_sample_health(struct board_health *out);
void board_reset_temp_range(void);

BOOL board_ax_present(void);

/* Scanline generator (live registers, V2 layout). */
#define BOARD_SCANLINE_MODES 4
UWORD board_scanline_mode(void);
UWORD board_scanline_parity(void);
void board_set_scanline_mode(UWORD mode);
void board_set_scanline_parity(UWORD parity);

/* Output gamma LUT (live, firmware issue #130). board_gamma reads config
 * key 35: the applied gamma in hundredths, 0 when the firmware or the
 * loaded bitstream has no LUT (or before firmware 2.3). board_set_gamma
 * writes the dedicated ZZ_REG_GAMMA register like the ZZGamma CLI; call
 * it only when board_gamma() is nonzero. */
UWORD board_gamma(void);
void board_set_gamma(UWORD hundredths);

/* RasterIX renderer clock. board_rasterix_clock returns the live
 * ZZ_CFG_RASTERIX_CLOCK_* bits, and 0 without board.has_rasterix_clock;
 * board_set_rasterix_clock then does nothing. */
UWORD board_rasterix_clock(void);
void board_set_rasterix_clock(BOOL always_on);

/* Set in board_cpu_clock's result when the firmware no longer reports the
 * clock. The policy bits then hold the last one read. */
#define BOARD_CPU_CLOCK_LOST 0x8000U

/* ARM CPU clock. board_cpu_clock returns the live ZZ_CFG_CPU_CLOCK_*
 * state, and 0 without board.has_cpu_clock. The setter checks the policy
 * readback, not the instantaneous frequency. */
UWORD board_cpu_clock(void);
BOOL board_set_cpu_clock(UWORD policy);

/* ARM CPU overclock. The working clock in MHz while the card runs the
 * cpu_overclock plan, 0 while it works at 667 MHz and without
 * board.has_cpu_overclock. Only ZZ9000.CFG changes it, at a cold boot. */
UWORD board_cpu_overclock(void);

/* Actual ARM CPU clock and thermal limit, config key 53 (ZZ_CFG_CPU_THERMAL_*).
 * 0 on firmware that does not report it and without board.has_cpu_clock. */
UWORD board_cpu_thermal(void);

/* Zorro III bus level. board_z3_write returns the level in use, a
 * ZZ_Z3_WRITE_* value, and 0 without board.has_z3_write. The setter
 * writes the register, which does not go through card memory, and returns
 * FALSE when the card reads back another level. */
UWORD board_z3_write(void);
BOOL board_set_z3_write(UWORD level);

/* Re-read the identity registers `reads` times and count mismatches
 * plus impossible values: a read-only Zorro bus integrity probe. */
ULONG board_register_probe(UWORD reads);

#endif /* ZZTOP_BOARD_H */
