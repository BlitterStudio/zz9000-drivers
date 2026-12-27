/*
 * Shared ZZ9000 hardware constants and small user-space helpers.
 *
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZZ9000_HW_H
#define ZZ9000_HW_H

#include "zz9000_aperture.h"
#include "zz_custom_mode.h"

#include <exec/types.h>
#include <libraries/expansion.h>
#include <proto/exec.h>
#include <proto/expansion.h>

#define ZZ9000_MNT_MANUFACTURER  0x6d6e
#define ZZ9000_PRODUCT_Z2        3
#define ZZ9000_PRODUCT_Z3        4
#define ZZ9000_PRODUCT_Z3_FASTRAM 5  /* separate AutoConfig memory device */

#define ZZ_REG_HW_VERSION        0x00
#define ZZ_REG_MODE              0x02
#define ZZ_REG_CONFIG            0x04
#define ZZ_REG_VCAP_MODE         0x0E
#define ZZ_REG_VIDEOCAP_STATS    0x4E

#define ZZ_REG_VIDEOCAP_DIAG_MAGIC      0x60
#define ZZ_REG_VIDEOCAP_DIAG_FLAGS      0x62
#define ZZ_REG_VIDEOCAP_DIAG_Y3MAX      0x64
#define ZZ_REG_VIDEOCAP_DIAG_YSYNC_MAX  0x66
#define ZZ_REG_VIDEOCAP_DIAG_XLEN       0x68
#define ZZ_REG_VIDEOCAP_DIAG_PHASE      0x6A
#define ZZ_REG_VIDEOCAP_DIAG_RISELINES  0x6C
#define ZZ_REG_VIDEOCAP_DIAG_FALLLINES  0x6E

#define ZZ_REG_AUDIO_SWAB        0x70
#define ZZ_REG_AUDIO_SCALE       0x74
#define ZZ_REG_AUDIO_PARAM       0x76
#define ZZ_REG_AUDIO_VAL         0x78
#define ZZ_REG_DECODER_FIFO      0x72
#define ZZ_REG_DECODER_PARAM     0x7A
#define ZZ_REG_DECODER_VAL       0x7C
#define ZZ_REG_DECODE            0x7E

#define ZZ_REG_ETH_TX            0x80
#define ZZ_REG_ETH_RX            0x82
#define ZZ_REG_ETH_MAC_HI        0x84
#define ZZ_REG_ETH_MAC_HI2       0x86
#define ZZ_REG_ETH_MAC_LO        0x88
#define ZZ_REG_ETH_RX_STATUS     0x8C
#define ZZ_REG_ETH_RX_STATS      0x8E

#define ZZ_REG_FW_VERSION        0xC0
/* Release patch number (firmware advertising ZZ_FW_CAP_FW_VERSION_PATCH):
 * the low half of the FW_VERSION longword. 0xC2 is ZZ_REG_SD_BOOT_CMD
 * for writes; older firmware reads 0 here. */
#define ZZ_REG_FW_VERSION_PATCH  0xC2

#define ZZ_REG_SD_BLK_TX_HI      0xB4
#define ZZ_REG_SD_BLK_TX_LO      0xB6
#define ZZ_REG_SD_BLK_RX_HI      0xB8
#define ZZ_REG_SD_BLK_RX_LO      0xBA
#define ZZ_REG_SD_STATUS         0xBC
#define ZZ_REG_SD_BOOT_CMD       0xC2
#define ZZ_REG_SD_BOOT_STATUS    0xC4
#define ZZ_REG_SD_CAPACITY       0xC8

#define ZZ_REG_FWUP_CMD          0xCA
#define ZZ_REG_FWUP_LEN          0xCC
#define ZZ_REG_FWUP_STATUS       0xCE

/* Write-only FWUP CRC-32 pair, advertised through config key 38. Write HI,
 * then LO: the LO write arms the 32-bit value for the next FWUP command
 * only. Reads at these offsets return unrelated data. */
#define ZZ_REG_FWUP_CRC_HI       0xAE
#define ZZ_REG_FWUP_CRC_LO       0xBE

#define ZZ_REG_USB_BLK_TX_HI     0xD0
#define ZZ_REG_USB_BLK_TX_LO     0xD2
#define ZZ_REG_USB_BLK_RX_HI     0xD4
#define ZZ_REG_USB_BLK_RX_LO     0xD6
#define ZZ_REG_USB_STATUS        0xD8
#define ZZ_REG_USB_BUFSEL        0xDA
#define ZZ_REG_USB_CAPACITY      0xDC
#define ZZ_REG_USB_PROXY_CMD     0xDE

#define ZZ_REG_TEMPERATURE       0xE0
#define ZZ_REG_VOLTAGE_AUX       0xE2
#define ZZ_REG_VOLTAGE_INT       0xE4
#define ZZ_REG_FW_CAPABILITIES   0xE6
#define ZZ_FW_CAP_VIDEOCAP_PROFILE (1U << 0)
#define ZZ_FW_CAP_VIDEOCAP_LIVE    (1U << 1)
#define ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P (1U << 3)
#define ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50 (1U << 4)
#define ZZ_FW_CAP_VIDEOCAP_SOURCE_SYNC (1U << 5)
#define ZZ_FW_CAP_VIDEOCAP_SCANOUT_ORIGIN (1U << 6)
#define ZZ_FW_CAP_VIDEOCAP_GEOMETRY (1U << 8)
#define ZZ_FW_CAP_VIDEOCAP_GEOMETRY_ACK (1U << 10)
#define ZZ_VCAP_GEOMETRY_STATUS_APPLIED_VALID 1U
#define ZZ_VCAP_GEOMETRY_STATUS_PENDING       2U
#define ZZ_VCAP_GEOMETRY_STATUS_REJECTED      4U
#define ZZ_FW_CAP_VIDEOCAP_STATS (1U << 9)
/* Completed FWUP commands are mirrored as one longword at
 * ZZ_FWUP_STATUS_MIRROR_OFFSET, the last longword of the boot ROM window
 * (see common/fwup_client.h). */
#define ZZ_FW_CAP_FWUP_STATUS_MIRROR (1U << 11)
#define ZZ_FW_CAP_FW_VERSION_PATCH (1U << 12)
/* Bit 13 is reserved for the shared-heap prototype. */
#define ZZ_FW_CAP_FWUP_MODULE_DIR (1U << 14)
#define ZZ_FW_CAP_FIRMWARE_MODULES (1U << 15)
#define ZZ_FWUP_STATUS_MIRROR_OFFSET 0x7FFC
#define ZZ_REG_AUDIO_CONFIG      0xF4
#define ZZ_REG_AUDIO_RX_STATUS   0xF6
#define ZZ_REG_AUDIO_TX_STATUS   0xF8
#define ZZ_REG_DEBUG             0xFC

/* Feature toggles (write ZZ_REG_USER1 = feature id, then the value here).
 * The RTG driver caches USER1/USER2 as blitter operands and skips writes it
 * thinks repeat the card's value, so a tool that writes them leaves later
 * blits with the wrong operands. */
#define ZZ_REG_USER1             0x40
#define ZZ_REG_USER2             0x42
#define ZZ_REG_SET_FEATURE       0x60
#define ZZ_CARD_FEATURE_NONSTANDARD_VSYNC 2
/* Capture-window override, 2.9.0 sequence: width in ZZ_REG_USER2, this
 * feature id in ZZ_REG_USER1, height through ZZ_REG_SET_FEATURE (captured
 * words, 16-aligned 256..1280; source lines 100..1024; 0 = automatic).
 * Gated by ZZ_FW_CAP_VIDEOCAP_GEOMETRY. It leaves the RTG driver's cached
 * USER1/USER2 wrong; use it only when ZZ_CFG_KEY_VCAP_GEOMETRY_REGS is
 * absent. */
#define ZZ_CARD_FEATURE_VIDEOCAP_GEOMETRY 5
/* Capture-window override on its own write-only registers (firmware that
 * reports ZZ_CFG_KEY_VCAP_GEOMETRY_REGS): stage the width, then write the
 * height to COMMIT, which applies the pair. A commit with no staged width
 * is rejected. Reads at these offsets return unrelated data. */
#define ZZ_REG_VCAP_GEOMETRY_WIDTH  0xA8
#define ZZ_REG_VCAP_GEOMETRY_COMMIT 0xAA

/* Write-only guarded card reset, advertised through config key 37. */
#define ZZ_REG_HOST_REBOOT       0xAC
#define ZZ_HOST_REBOOT_ARM_WORD  0xC0DE
#define ZZ_HOST_REBOOT_GO_WORD   0xB007

/* Output gamma (firmware issue #130): write-only, gamma in hundredths
 * 20..500; 0 or 100 switch the filter off, out-of-range writes are
 * ignored. A dedicated register, not a feature toggle, so it never
 * touches the USER1 selector the RTG driver caches for its blits. Reads
 * at this offset return ZZ_REG_VIDEOCAP_DIAG_Y3MAX; the applied gamma
 * reads back through config key 35 (ZZ_CFG_KEY_GAMMA), which is 0 when
 * the firmware or the bitstream has no gamma LUT. */
#define ZZ_REG_GAMMA             0x64

/* RasterIX renderer clock policy: 0 = Auto (the clock stops while the
 * renderer is idle), 1 = Always on. Write it only when config key 47
 * (ZZ_CFG_KEY_RASTERIX_CLOCK) is present; the state reads back there. */
#define ZZ_REG_RASTERIX_CLOCK    0x138

/* ARM CPU clock policy, a ZZ_CPU_CLOCK_* value (zzcfg_query.h). Write it
 * only when config key 48 (ZZ_CFG_KEY_CPU_CLOCK) is present; the state
 * reads back there. */
#define ZZ_REG_CPU_CLOCK         0x13C

/* Zorro III bus level, a ZZ_Z3_WRITE_* value (zzcfg_query.h); other values
 * are ignored, apart from the firmware's bus probe form. It takes effect from
 * the next bus cycle and is not stored. Write it only when config key 50
 * (ZZ_CFG_KEY_Z3_WRITE) is present; the level in use reads back there, which
 * is how a client learns that a request was not taken. */
#define ZZ_REG_Z3_WRITE          0x140

/* ZZ9000.CFG interface (firmware >= 2.3, issue #33). Key ids, file
 * statuses and the client API live in common/zzcfg_amiga.h. */
#define ZZ_REG_CONFIG_KEY        0xE8
#define ZZ_REG_CONFIG_PRESENT    0xEA
#define ZZ_REG_CONFIG_FILE       0xEC
#define ZZ_REG_CONFIG_FILE_LEN   0xEE

#define ZZ_SCANLINE_MODE_REG     0x100C
#define ZZ_SCANLINE_PARITY_REG   0x100E

/* Native-video live calibration ABI (firmware 2.8 live-control capability
 * plus protocol 1 RTL). All host accesses are ordered 16-bit Zorro
 * reads/writes. */
#define ZZ_VCAP_LIVE_CAPABILITY       0x1400
#define ZZ_VCAP_LIVE_STATUS           0x1404
#define ZZ_VCAP_LIVE_APPLIED_RAW      0x1408
#define ZZ_VCAP_LIVE_EFFECTIVE_CROP   0x140c
#define ZZ_VCAP_LIVE_STAGED_RAW_HI    0x1410
#define ZZ_VCAP_LIVE_STAGED_RAW_LO    0x1412
#define ZZ_VCAP_LIVE_COMMIT           0x1414
#define ZZ_VCAP_LIVE_CAPABILITY_VALUE 0x564c010fUL
#define ZZ_VCAP_LIVE_COMMIT_TOKEN     0xca1b

#define ZZ_VCAP_STATUS_REQUEST_SHIFT  24
#define ZZ_VCAP_STATUS_APPLIED_SHIFT  16
#define ZZ_VCAP_STATUS_STANDARD_VALID (1UL << 15)
#define ZZ_VCAP_STATUS_NTSC           (1UL << 14)
#define ZZ_VCAP_STATUS_REJECTED       (1UL << 13)
#define ZZ_VCAP_STATUS_APPLIED_VALID  (1UL << 1)
#define ZZ_VCAP_STATUS_BUSY           (1UL << 0)

#define ZZ_VCAP_CROP_H_COMPAT         188UL
#define ZZ_VCAP_CROP_V_COMPAT         26UL
#define ZZ_VCAP_CROP_H_AUTO_FLAG      (1UL << 28)
#define ZZ_VCAP_CROP_V_AUTO_FLAG      (1UL << 29)

/* Diagnostic FPGA registers: one explicitly armed snapshot of the accepted
 * AXI WDATA burst for native-capture row 120, destination x=1248..1263. */
#define ZZ_REG_VCAP_PROBE_DATA_BASE  0x1120
#define ZZ_REG_VCAP_PROBE_META       0x1160
#define ZZ_REG_VCAP_PROBE_TARGET     0x1164
#define ZZ_REG_VCAP_PROBE_AWADDR     0x1168
#define ZZ_REG_VCAP_PROBE_CONTROL    0x116C
#define ZZ_REG_VCAP_PROBE_SAMPLER_DATA_BASE 0x1170
#define ZZ_REG_VCAP_PROBE_SAMPLER_TARGET    0x11B0
#define ZZ_REG_VCAP_PROBE_SAMPLER_CONTEXT   0x11B4
#define ZZ_REG_VCAP_PROBE_SAMPLER_CONFIG    0x11B8
#define ZZ_REG_VCAP_PROBE_OWNER_BASE        0x11C0
#define ZZ_VCAP_PROBE_MAGIC          0x5650
#define ZZ_VCAP_PROBE_VALID          0x8000
#define ZZ_VCAP_PROBE_ACTIVE         0x4000
#define ZZ_VCAP_PROBE_SAMPLER_VALID  0x2000
#define ZZ_VCAP_PROBE_SAMPLER_ARMED  0x1000
#define ZZ_VCAP_PROBE_WORDS          16U

/* Sampler-only snapshot of the 64 raw words immediately preceding the
 * configured horizontal crop. It shares the probe arm control. */
#define ZZ_REG_VCAP_PRE_CROP_PROBE_META       0x12E0
#define ZZ_REG_VCAP_PRE_CROP_PROBE_TARGET     0x12E4
#define ZZ_REG_VCAP_PRE_CROP_PROBE_CONTEXT    0x12E8
#define ZZ_REG_VCAP_PRE_CROP_PROBE_CONFIG     0x12EC
#define ZZ_REG_VCAP_PRE_CROP_PROBE_DATA_BASE  0x1300
#define ZZ_VCAP_PRE_CROP_PROBE_MAGIC          0x5652
#define ZZ_VCAP_PRE_CROP_PROBE_VALID          0x8000
#define ZZ_VCAP_PRE_CROP_PROBE_ARMED          0x4000
#define ZZ_VCAP_PRE_CROP_PROBE_WORDS          64U

#define ZZ_BUFFER_OFFSET         0xA000

/* Host-visible graphics aperture. P96's MemoryBase begins 64 KiB into the
 * board window and maps firmware FRAMEBUFFER_ADDRESS. Native video capture
 * is written 14 MiB beyond that base. */
#define ZZ_FRAMEBUFFER_BOARD_OFFSET      0x00010000UL
#define ZZ_VIDEOCAP_FRAMEBUFFER_OFFSET   0x00E00000UL
#define ZZ_VIDEOCAP_BOARD_OFFSET \
    (ZZ_FRAMEBUFFER_BOARD_OFFSET + ZZ_VIDEOCAP_FRAMEBUFFER_OFFSET)
#define ZZ_VIDEOCAP_FULL_WIDTH           1280U
#define ZZ_VCAP_PROBE_TARGET_LINE         120U
#define ZZ_VCAP_PROBE_TARGET_X             928U
#define ZZ_VCAP_PROBE_SOURCE_X              928U

#define ZZ_VCAP_LINES_MASK        0x03ff
#define ZZ_VCAP_PW_MAX_TIER_SHIFT 10
#define ZZ_VCAP_PW_MIN_TIER_SHIFT 12
#define ZZ_VCAP_EDGE_SHIFT        14
#define ZZ_VCAP_INTERLACE_SHIFT   15

#define ZZ_VCAP_DIAG_MAGIC         0x5643
#define ZZ_VCAP_DIAG_VERSION_SHIFT 10
#define ZZ_VCAP_DIAG_VERSION_MASK  0x000f

struct ZZ9000Board {
    ULONG address;
    ULONG board_size;
    UWORD product;
    UWORD zorro_version;
};

static inline UWORD zz9000_read_reg16(ULONG board_addr, ULONG offset)
{
    return *((volatile UWORD *)(board_addr + offset));
}

static inline ULONG zz9000_read_reg32(ULONG board_addr, ULONG offset)
{
    ULONG high = zz9000_read_reg16(board_addr, offset);
    ULONG low = zz9000_read_reg16(board_addr, offset + 2UL);

    return (high << 16) | low;
}

/* Read the Z2 aperture descriptor with glitch recovery.
 *
 * The Z2 register bank historically served reads without a dedicated
 * data-out setup window before DTACK (firmware Z2_REGREAD FIXME, fixed
 * alongside v2.8.1), so a marginal bus can corrupt one halfword of a
 * back-to-back pair: observed in the field as descriptor HI 0x5a02 with
 * a zero LO, intermittently, re-rolled per power-up; a glitched HIGH
 * halfword instead breaks the magic and reads as legacy. A descriptor
 * is trusted only when two consecutive samples agree -- whether the
 * stable value negotiates as VALID or as LEGACY (a layout-capable
 * firmware on an older FPGA legitimately reads a stable non-magic
 * value; that mixed stack is supported). Retries interleave a benign
 * register access so they do not repeat the exact failing bus
 * pattern. Without the layout capability there is no descriptor to
 * recover: the single read is authoritative. Sets *verified to 1 when
 * the returned descriptor was confirmed by two agreeing samples (or
 * no contract exists); 0 means the retry budget exhausted with
 * unstable samples and callers must fail closed. *resamples (optional)
 * counts samples that differed from their predecessor, including a
 * differing final sample after exhaustion -- diagnostics use it to
 * report observed instability even when the endpoints agree. */
static inline uint32_t zz9000_read_z2_aperture_verified(
    ULONG board_addr, uint32_t board_size, uint16_t *fw_caps_io,
    int *verified, int *resamples)
{
    uint32_t descriptor;
    int attempts = 5;
    int unstable = 0;
    int caps_unstable = 0;

    (void)board_size;
    descriptor = zz9000_read_reg32(
        board_addr, ZZ_REG_Z2_APERTURE_INFO_HI);
    if (verified) {
        *verified = 0;
    }
    if (resamples) {
        *resamples = 0;
    }
    /* The capability gate needs the same evidence standard as the
     * descriptor: two agreeing samples, in BOTH directions. A single
     * corrupted read must neither disable verification (FindCard
     * silently going legacy while another consumer carves the gen-2
     * direct ring) nor enable it on a machine with no descriptor
     * (stable valid-looking garbage could then be acknowledged as a
     * layout the firmware does not support). Resample on disagreement
     * and fail closed when the value never stabilizes; the agreed
     * value is written back so every caller negotiates with the same
     * view. */
    {
        uint16_t caps_confirm = zz9000_read_reg16(
            board_addr, ZZ_REG_FW_CAPABILITIES);
        int caps_attempts = 4;

        while (*fw_caps_io != caps_confirm && caps_attempts-- > 0) {
            *fw_caps_io = caps_confirm;
            caps_unstable++;
            (void)zz9000_read_reg16(board_addr,
                ZZ_REG_Z2_APERTURE_INFO_HI);
            caps_confirm = zz9000_read_reg16(board_addr,
                ZZ_REG_FW_CAPABILITIES);
        }
        if (*fw_caps_io != caps_confirm) {
            if (resamples) {
                *resamples = caps_unstable + 1;
            }
            return descriptor;   /* unstable: verified stays 0 */
        }
        if (!(*fw_caps_io & ZZ_FW_CAP_Z2_APERTURE_LAYOUT)) {
            /* No layout contract: there is no descriptor to recover
             * and the agreed read is authoritative. */
            if (verified) {
                *verified = 1;
            }
            if (resamples) {
                *resamples = caps_unstable;
            }
            return descriptor;
        }
    }
    /* Confirmation is value-agnostic: two consecutive agreeing samples
     * are trusted whether they negotiate as VALID or as LEGACY.
     * A valid-looking glitch can land on the OTHER profile (the
     * generation byte is one bit apart), so a valid sample needs an
     * agreeing re-read before it may be acknowledged. Conversely, a
     * layout-capable firmware paired with an older FPGA consistently
     * reads a non-magic value -- that stable LEGACY outcome is a
     * supported mixed stack and must be honored, not rejected. Only
     * never-stable reads stay unverified. */
    while (attempts-- > 0) {
        uint32_t confirm = zz9000_read_reg16(
            board_addr, ZZ_REG_Z2_APERTURE_INFO_HI);
        (void)zz9000_read_reg16(board_addr, ZZ_REG_FW_CAPABILITIES);
        confirm = (uint32_t)((confirm << 16) |
            zz9000_read_reg16(board_addr,
                ZZ_REG_Z2_APERTURE_INFO_LO));
        if (confirm == descriptor) {
            if (verified) {
                *verified = 1;
            }
            if (resamples) {
                *resamples = caps_unstable + unstable;
            }
            return descriptor;
        }
        descriptor = confirm;   /* unstable: keep sampling */
        unstable++;
    }
    /* Budget exhausted without two agreeing samples: the returned
     * descriptor is UNCONFIRMED. Callers must fail closed when
     * *verified is 0 -- a valid-looking but wrong generation must
     * never be acknowledged or used to reserve window regions. */
    if (resamples) {
        *resamples = caps_unstable + unstable + 1;
    }
    return descriptor;
}

static inline void zz9000_write_reg16(ULONG board_addr, ULONG offset, UWORD value)
{
    *((volatile UWORD *)(board_addr + offset)) = value;
}

static inline ULONG zz9000_find_board(struct ZZ9000Board *board)
{
    struct Library *ExpansionBase;
    struct ConfigDev *cd;

    if (board) {
        board->address = 0;
        board->board_size = 0;
        board->product = 0;
        board->zorro_version = 0;
    }

    ExpansionBase = OpenLibrary((CONST_STRPTR)"expansion.library", 0);
    if (!ExpansionBase) return 0;

    cd = FindConfigDev(NULL, ZZ9000_MNT_MANUFACTURER, ZZ9000_PRODUCT_Z3);
    if (cd) {
        if (board) {
            board->address = (ULONG)cd->cd_BoardAddr;
            board->board_size = (ULONG)cd->cd_BoardSize;
            board->product = ZZ9000_PRODUCT_Z3;
            board->zorro_version = 3;
        }
        CloseLibrary(ExpansionBase);
        return (ULONG)cd->cd_BoardAddr;
    }

    cd = FindConfigDev(NULL, ZZ9000_MNT_MANUFACTURER, ZZ9000_PRODUCT_Z2);
    if (cd) {
        if (board) {
            board->address = (ULONG)cd->cd_BoardAddr;
            board->board_size = (ULONG)cd->cd_BoardSize;
            board->product = ZZ9000_PRODUCT_Z2;
            board->zorro_version = 2;
        }
        CloseLibrary(ExpansionBase);
        return (ULONG)cd->cd_BoardAddr;
    }

    CloseLibrary(ExpansionBase);
    return 0;
}

#endif /* ZZ9000_HW_H */
