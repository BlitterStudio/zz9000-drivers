/*
 * Header-only ZZ9000.CFG value query (firmware ABI >= 2.3, issue #33).
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Self-contained so device drivers (net/ahi/mhi) can consult the
 * SD-card config without linking the full common/zzcfg_amiga.c client
 * or pulling in proto headers. On firmware older than 2.3 the register
 * group reads as zero, so every key reports "absent" and callers fall
 * back to their ENV: variables - no version check needed.
 */
#ifndef ZZCFG_QUERY_H
#define ZZCFG_QUERY_H

#include <exec/types.h>

#ifndef ZZ_REG_CONFIG_KEY
#define ZZ_REG_CONFIG_KEY        0xE8
#define ZZ_REG_CONFIG_PRESENT    0xEA
#define ZZ_REG_CONFIG_FILE       0xEC
#define ZZ_REG_CONFIG_FILE_LEN   0xEE
#endif

/* Key ids (mirror firmware zz_config.h). */
#define ZZ_CFG_KEY_LOADED          0
#define ZZ_CFG_KEY_VIDEOCAP_MODE   1
#define ZZ_CFG_KEY_NS_VSYNC        2
#define ZZ_CFG_KEY_SCANLINE_MODE   3
#define ZZ_CFG_KEY_SCANLINE_PARITY 4
#define ZZ_CFG_KEY_INT2            5
#define ZZ_CFG_KEY_MAC_HI          6
#define ZZ_CFG_KEY_MAC_MID         7
#define ZZ_CFG_KEY_MAC_LO          8
#define ZZ_CFG_KEY_OFFSCREEN_BITMAPS 9
#define ZZ_CFG_KEY_YUV_RECT          10
#define ZZ_CFG_KEY_VIDEO_OVERLAY     11
#define ZZ_CFG_KEY_VIDEOCAP_SAMPLE   12
#define ZZ_CFG_KEY_VIDEOCAP_SHRES    13
#define ZZ_CFG_KEY_VIDEOCAP_CROP_H   14
#define ZZ_CFG_KEY_VIDEOCAP_CROP_V   15
/* 1 when the loaded file exceeded the 4 KiB parse budget, so trailing
 * keys (the audio block serializes last) were ignored. */
#define ZZ_CFG_KEY_AUDIO_TRUNCATED   16
#define ZZ_CFG_KEY_VIDEOCAP_PHASE    17 /* signed E7M phase, -255..255 */
#define ZZ_CFG_KEY_VIDEOCAP_C28_PHASE 18 /* signed C28 phase, -896..895 */
#define ZZ_CFG_KEY_FAST_RAM          19
#define ZZ_CFG_KEY_FAST_RAM_OUTCOME  20
/* Runtime RTG VDMA geometry diagnostics: live video state, not config
 * file values. LINE/STRIDE/PAN are the raw 16-bit values; INFO packs
 * [15:13] hdiv, [12:11] stride_div, [10:0] hsize; MODESEL packs
 * [15:10] colormode, [9:8] scalemode, [7:0] mode id. */
#define ZZ_CFG_KEY_RTG_GEOM_LINE     21
#define ZZ_CFG_KEY_RTG_GEOM_STRIDE   22
#define ZZ_CFG_KEY_RTG_GEOM_PAN      23
#define ZZ_CFG_KEY_RTG_GEOM_INFO     24
#define ZZ_CFG_KEY_RTG_GEOM_MODESEL  25
#define ZZ_CONFIG_KEY_VIDEOCAP_WIDTH  26
#define ZZ_CONFIG_KEY_VIDEOCAP_HEIGHT 27
#define ZZ_CFG_KEY_VIDEOCAP_WIDTH     ZZ_CONFIG_KEY_VIDEOCAP_WIDTH
#define ZZ_CFG_KEY_VIDEOCAP_HEIGHT    ZZ_CONFIG_KEY_VIDEOCAP_HEIGHT
/* Native-capture geometry transaction state. Values are runtime state, not
 * persisted CFG entries; serials identify the request that a vblank applied. */
#define ZZ_CFG_KEY_VCAP_GEOMETRY_REQUEST_WIDTH  28
#define ZZ_CFG_KEY_VCAP_GEOMETRY_REQUEST_HEIGHT 29
#define ZZ_CFG_KEY_VCAP_GEOMETRY_APPLIED_WIDTH  30
#define ZZ_CFG_KEY_VCAP_GEOMETRY_APPLIED_HEIGHT 31
#define ZZ_CFG_KEY_VCAP_GEOMETRY_REQUEST_SERIAL 32
#define ZZ_CFG_KEY_VCAP_GEOMETRY_APPLIED_SERIAL 33
#define ZZ_CFG_KEY_VCAP_GEOMETRY_STATUS         34
#define ZZ_CFG_VCAP_GEOMETRY_STATUS_APPLIED_VALID 1U
#define ZZ_CFG_VCAP_GEOMETRY_STATUS_PENDING       2U
#define ZZ_CFG_VCAP_GEOMETRY_STATUS_REJECTED      4U
/* Present when the firmware decodes ZZ_REG_VCAP_GEOMETRY_WIDTH/COMMIT
 * (value ZZ_CFG_VCAP_GEOMETRY_REGS_ABI); 2.9.0 reports it absent and only
 * has the ZZ_CARD_FEATURE_VIDEOCAP_GEOMETRY sequence. Key 35 is reserved
 * for the output gamma query. */
#define ZZ_CFG_KEY_VCAP_GEOMETRY_REGS           36
#define ZZ_CFG_VCAP_GEOMETRY_REGS_ABI           1U

/* Applied output gamma in hundredths (firmware issue #130): runtime
 * state, not file content. 0 = old firmware or a bitstream without
 * the LUT stage, 100 = identity (filter off), 20..500 = applied. */
#define ZZ_CONFIG_KEY_GAMMA        35
#define ZZ_CFG_KEY_GAMMA           ZZ_CONFIG_KEY_GAMMA

/* Present with value 1 when the running card accepts a guarded reset. */
#define ZZ_CFG_KEY_HOST_REBOOT     37
#define ZZ_CFG_HOST_REBOOT_ABI     1U

/* Present with value 1 when the firmware verifies FWUP transfers against the
 * CRC-32 pair in ZZ_REG_FWUP_CRC_HI/LO. */
#define ZZ_CFG_KEY_FWUP_CRC        38
#define ZZ_CFG_FWUP_CRC_ABI        1U

/* Firmware build id: the 12 hex digits of the source revision it was built
 * from, as one 48-bit number in three words (bits 47..32, 31..16, 15..0).
 * The three keys are present together, on firmware that knows its
 * revision. */
#define ZZ_CFG_KEY_BUILD_ID_HI     42
#define ZZ_CFG_KEY_BUILD_ID_MID    43
#define ZZ_CFG_KEY_BUILD_ID_LO     44
/* Present with 0 for a build from a clean source tree and with 1 for a
 * build from a tree with local changes. */
#define ZZ_CFG_KEY_BUILD_DIRTY     45
#define ZZ_CFG_KEY_SCROLL_COPY_PROFILE 46
#define ZZ_CFG_SCROLL_COPY_BURST   1U
/* Live RasterIX renderer clock state, runtime only. Present when the
 * loaded bitstream can gate that clock (Zorro III). The value is the low
 * half of the clock CSR: bit 0 Always on, bit 1 asleep, bits 15..2 a
 * wrapping count of wake-ups since the last hard reset. */
#define ZZ_CFG_KEY_RASTERIX_CLOCK  47
#define ZZ_CFG_RASTERIX_CLOCK_ALWAYS_ON 0x0001U
#define ZZ_CFG_RASTERIX_CLOCK_ASLEEP    0x0002U
/* Live ARM CPU clock state, runtime only. Present on firmware and hardware
 * that can scale that clock. Bits 1..0 are the policy (ZZ_CPU_CLOCK_*).
 * Bit 2 is set while the CPU runs below 667 MHz (at 500 or 400 MHz) and
 * bit 3 only at 400 MHz, so both are clear at 667 MHz. The other bits are
 * reserved. The key becomes absent if the firmware loses clock control
 * while running. */
#define ZZ_CFG_KEY_CPU_CLOCK       48
#define ZZ_CFG_CPU_CLOCK_POLICY_MASK    0x0003U
#define ZZ_CFG_CPU_CLOCK_LOW            0x0004U
#define ZZ_CFG_CPU_CLOCK_DEEP           0x0008U
/* CPU clock policies, as reported above and written to
 * ZZ_REG_CPU_CLOCK. */
#define ZZ_CPU_CLOCK_AUTO          0   /* default: working clock busy, 500 or 400 MHz idle */
#define ZZ_CPU_CLOCK_PERFORMANCE   1   /* working clock */
#define ZZ_CPU_CLOCK_POWERSAVE     2   /* 500 MHz */
/* ARM CPU overclock, runtime only. Present on firmware that reads the
 * cpu_overclock key of ZZ9000.CFG. The value is the working clock in MHz
 * while the card runs that plan (683..1100), and 0 while it works at
 * 667 MHz. Without key 53, a clear ZZ_CFG_CPU_CLOCK_LOW bit in key 48 means
 * this clock. Only the file changes it, at the next cold boot. */
#define ZZ_CFG_KEY_CPU_OVERCLOCK   52
/* Actual ARM CPU clock, query only, runtime only. Present on firmware with
 * the CPU temperature limit while it has clock control. Bits 10..0 are the
 * MHz the CPU runs at now, idle steps and a clock change in progress
 * included. Bits 15..14 name the thermal limit while it lowers the user's
 * working clock: 0 none, 1 900 MHz, 2 667 MHz, 3 500 MHz. Auto can idle
 * below the limit with the code set; Power saving reports 0. Bits 13..11 are
 * reserved. */
#define ZZ_CFG_KEY_CPU_THERMAL     53
#define ZZ_CFG_CPU_THERMAL_MHZ_MASK     0x07ffU
#define ZZ_CFG_CPU_THERMAL_CODE_SHIFT   14
/* Live Zorro III bus level, runtime only. Present on a Zorro III bitstream
 * that carries more than the safe write path. The value is one of the levels
 * below. */
#define ZZ_CFG_KEY_Z3_WRITE        50
/* Bus levels, as reported above and written to ZZ_REG_Z3_WRITE. */
#define ZZ_Z3_WRITE_SAFE           0   /* the timing of earlier releases */
#define ZZ_Z3_WRITE_FAST           1   /* default */
/* Fast, plus the write acknowledged before the data strobes and the read-ahead
 * line for card memory. A bitstream without them selects Fast instead. */
#define ZZ_Z3_WRITE_FASTEST        3
/* The file's hdmi_audio request as parsed at boot: 0 off, 1 on. Absent when
 * the file does not set it, and on firmware without the key. It does not
 * report whether the card is sending HDMI audio. */
#define ZZ_CFG_KEY_HDMI_AUDIO      51
/* Room for the longest build id text, "e584154ba767 (modified)". */
#define ZZ_CFG_BUILD_ID_TEXT_SIZE  24

/* ZZ_CFG_KEY_FAST_RAM_OUTCOME values (mirror firmware zz_fastram_outcome). */
#define ZZ_CFG_FAST_RAM_OUTCOME_PENDING   0
#define ZZ_CFG_FAST_RAM_OUTCOME_ENABLED   1
#define ZZ_CFG_FAST_RAM_OUTCOME_OFF       2
#define ZZ_CFG_FAST_RAM_OUTCOME_ABSENT    3
#define ZZ_CFG_FAST_RAM_OUTCOME_INVALID   4
#define ZZ_CFG_FAST_RAM_OUTCOME_TRUNCATED 5
#define ZZ_CFG_FAST_RAM_OUTCOME_MEDIA_ERR 6
#define ZZ_CFG_FAST_RAM_OUTCOME_TIMEOUT   7
#define ZZ_CFG_FAST_RAM_OUTCOME_BAK_ON    8

/* ZZ_REG_CONFIG_FILE statuses (mirror firmware zz_config_file_status). */
#define ZZ_CFG_FILE_OK           0
#define ZZ_CFG_FILE_NO_FILE      1
#define ZZ_CFG_FILE_IO_ERROR     2
#define ZZ_CFG_FILE_IDLE         0xFFFF

/* enum zz_video_modes values the config interface deals in. */
#define ZZ_VMODE_800x600         1
#define ZZ_VMODE_CENTERED_1080P_60 5
#define ZZ_VMODE_CENTERED_1080P_50 7
#define ZZ_VMODE_720x576         6
/* Virtual id for the centered source-sync capture profile: never a
 * preset_video_modes row. Only firmware advertising all three
 * ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P/_50/_SOURCE_SYNC bits understands
 * it; older firmware never reports it, and the driver-side sanitize
 * maps it away on mixed stacks. */
#define ZZ_VMODE_CENTERED_1080P_MATCH 0x100
/* Query one parsed ZZ9000.CFG value. *present is set to 1 if the key
 * was given in the config file (for ZZ_CFG_KEY_LOADED: whether the
 * file was found at cold boot); the value reads as 0 when absent. */
#ifdef ZZCFG_TEST_IO
extern UWORD zzcfg_test_reg_read(ULONG board, ULONG offset);
extern void zzcfg_test_reg_write(ULONG board, ULONG offset, UWORD value);
#define ZZCFG_REG_READ(board, offset) \
    zzcfg_test_reg_read((board), (offset))
#define ZZCFG_REG_WRITE(board, offset, value) \
    zzcfg_test_reg_write((board), (offset), (value))
#else
#define ZZCFG_REG_READ(board, offset) \
    (*(volatile UWORD *)((board) + (offset)))
#define ZZCFG_REG_WRITE(board, offset, value) \
    (*(volatile UWORD *)((board) + (offset)) = (value))
#endif

static inline UWORD zzcfg_query(ULONG board, UWORD key, UWORD *present)
{
    UWORD value, p;

    ZZCFG_REG_WRITE(board, ZZ_REG_CONFIG_KEY, key);
    value = ZZCFG_REG_READ(board, ZZ_REG_CONFIG_KEY);
    p = ZZCFG_REG_READ(board, ZZ_REG_CONFIG_PRESENT);

    if (present) *present = p;
    return value;
}

/* Call under Forbid(), like the build id query. The two clean #511
 * images (PR head and merge) predate the profile key. Never order hashes. */
static inline int zzcfg_burst_scroll(ULONG board)
{
    UWORD present, hi, mid, lo;
    UWORD profile = zzcfg_query(board, ZZ_CFG_KEY_SCROLL_COPY_PROFILE, &present);
    if (present)
        return present == 1 && profile == ZZ_CFG_SCROLL_COPY_BURST;

    if (zzcfg_query(board, ZZ_CFG_KEY_BUILD_DIRTY, &present) || present != 1)
        return 0;
    hi = zzcfg_query(board, ZZ_CFG_KEY_BUILD_ID_HI, &present);
    if (present != 1) return 0;
    mid = zzcfg_query(board, ZZ_CFG_KEY_BUILD_ID_MID, &present);
    if (present != 1) return 0;
    lo = zzcfg_query(board, ZZ_CFG_KEY_BUILD_ID_LO, &present);
    return present == 1 &&
           ((hi == 0xfbe5 && mid == 0xde76 && lo == 0x300d) ||
            (hi == 0xf8e5 && mid == 0x9b0a && lo == 0x3a81));
}

/* Write the firmware build id to `text` (ZZ_CFG_BUILD_ID_TEXT_SIZE bytes)
 * as 12 lowercase hex digits, followed by " (modified)" for a build from a
 * source tree with local changes. Returns 1, or 0 with an empty `text`
 * when the firmware reports no build id (any of the three words absent).
 * The selected key is shared with other tasks: call this under Forbid(). */
static inline int zzcfg_build_id_text(ULONG board, char *text)
{
    static const char digits[] = "0123456789abcdef";
    static const char modified[] = " (modified)";
    const char *suffix = modified;
    char *p = text;
    UWORD word, present;
    int i, shift;

    for (i = 0; i < 3; i++) {
        word = zzcfg_query(board, (UWORD)(ZZ_CFG_KEY_BUILD_ID_HI + i),
                           &present);
        if (present != 1) {
            text[0] = '\0';
            return 0;
        }
        for (shift = 12; shift >= 0; shift -= 4)
            *p++ = digits[(word >> shift) & 0xf];
    }
    if (zzcfg_query(board, ZZ_CFG_KEY_BUILD_DIRTY, &present) == 1 &&
        present == 1) {
        while (*suffix)
            *p++ = *suffix++;
    }
    *p = '\0';
    return 1;
}

#endif /* ZZCFG_QUERY_H */
