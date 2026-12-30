/*
 * Amiga-side client for the ZZ9000.CFG SD-card config file.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Reads the firmware's parsed config values (ZZ_REG_CONFIG_KEY query),
 * fetches the raw file (ZZ_REG_CONFIG_FILE + shared buffer), generates
 * a fresh commented config from a value set, and writes it back over
 * the FWUP file-push path. Firmware >= 2.2 (issue #33). Used by ZZTop's
 * Settings window.
 */
#ifndef ZZCFG_AMIGA_H
#define ZZCFG_AMIGA_H

#include <exec/types.h>
#include <stdint.h>
#include "zz9000_hw.h"
#include "zzcfg_query.h"   /* key ids, statuses, inline zzcfg_query() */

/* Matches the firmware's boot-time parse cap (ZZ_CONFIG_MAX_SIZE). */
#define ZZCFG_MAX_SIZE   8192
#define ZZCFG_MAC_CHARS  17          /* aa:bb:cc:dd:ee:ff */
#define ZZCFG_HDF_CHARS  63
#define ZZCFG_HDF_DEFAULT "zz9000.hdf" /* firmware image when hdf is absent */
#define ZZCFG_HDF_OFF     "off"        /* hdf = off disables SD boot */
#define ZZCFG_VIDEOCAP_CROP_H_COMPAT 188
#define ZZCFG_VIDEOCAP_CROP_V_COMPAT 26

enum zzcfg_videocap_profile {
    ZZCFG_VCAP_FULL_60 = 0,
    ZZCFG_VCAP_FULL_EXACT,
    ZZCFG_VCAP_FILTERED_60,
    ZZCFG_VCAP_FILTERED_PAL,
    ZZCFG_VCAP_FILTERED_PAL_EXACT,
    ZZCFG_VCAP_FILTERED_NTSC_EXACT,
    ZZCFG_VCAP_CENTERED_1080P_60,
    ZZCFG_VCAP_CENTERED_1080P_50,
    ZZCFG_VCAP_CENTERED_1080P_MATCH,
    ZZCFG_VCAP_PROFILE_COUNT
};

/* Independent axes behind the profiles: what the capture path produces
 * (output) and the refresh it runs at. Every profile is exactly one
 * output/refresh pair; the UI presents the pair as two dependent
 * selectors rebuilt via zzcfg_profile_for_output_refresh. */
enum zzcfg_vcap_output {
    ZZCFG_VCAP_OUTPUT_FULL,        /* unscaled 1280x1024 detail */
    ZZCFG_VCAP_OUTPUT_CENTERED,    /* 1280x1024 centered in 1920x1080 */
    ZZCFG_VCAP_OUTPUT_FILTERED_VGA,/* 800x600 PAL / 720x480 NTSC */
    ZZCFG_VCAP_OUTPUT_FILTERED_SD, /* 720x576 / 720x480 filtered */
    ZZCFG_VCAP_OUTPUT_COUNT
};

enum zzcfg_vcap_refresh {
    ZZCFG_VCAP_REFRESH_50,
    ZZCFG_VCAP_REFRESH_60,
    ZZCFG_VCAP_REFRESH_MATCH_INPUT,
    ZZCFG_VCAP_REFRESH_AUTO_50_60,
    ZZCFG_VCAP_REFRESH_PAL_CLOCK,
    ZZCFG_VCAP_REFRESH_NTSC_CLOCK,
    ZZCFG_VCAP_REFRESH_COUNT
};

/* Configuration shared by ZZTop's Settings, Scandoubler and Audio windows.
 * mac/hdf are C strings holding the raw config value;
 * an empty string means "not configured" and is emitted as a
 * commented-out example line. hdf "off" (any case) disables SD boot. */
/* cpu_overclock: the firmware rounds a value to the nearest ARM PLL step,
 * 50/3 MHz. Step 0 is 667 MHz, the last step 1100 MHz. */
#define ZZCFG_CPU_OVERCLOCK_MIN   667U
#define ZZCFG_CPU_OVERCLOCK_MAX   1100U
#define ZZCFG_CPU_OVERCLOCK_STEPS 26U
/* The clock of a step in MHz, and the step the firmware picks for a clock. */
UWORD zzcfg_cpu_overclock_mhz(UWORD step);
UWORD zzcfg_cpu_overclock_step(UWORD mhz);

struct zzcfg_values {
    UWORD videocap_profile;  /* enum zzcfg_videocap_profile */
    UWORD videocap_sample;   /* 0 = average, 1 = even, 2 = odd */
    /* Keep omitted native settings inactive when another window saves.
     * Scandoubler Save explicitly activates its displayed values. */
    UWORD videocap_profile_present;
    UWORD videocap_sample_present;
    UWORD videocap_crop_h;   /* 0-4095, 28 MHz samples */
    UWORD videocap_crop_v;   /* 0-4095, captured lines */
    /* Presence is independent per axis. A missing key means Automatic;
     * an explicit value, including 0, 4095 or the old 188/26 defaults,
     * is a literal Custom override. */
    UWORD videocap_crop_h_present;
    UWORD videocap_crop_v_present;
    /* Preserve calibration for both clock sources across every GUI save.
     * Values belong to different phase domains and are never converted. */
    WORD videocap_phase;       /* legacy E7M MMCM steps, -255..255 */
    WORD videocap_c28_phase;   /* C28 MMCM steps, -896..895 */
    UWORD videocap_phase_present;
    UWORD videocap_c28_phase_present;
    UWORD videocap_width;      /* captured words, 256..1280, 16-aligned */
    UWORD videocap_height;     /* source lines, 100..1024 */
    UBYTE videocap_width_present;
    UBYTE videocap_height_present;
    /* Firmware with the profile capability accepts the atomic key; older
     * firmware gets an equivalent legacy key trio. */
    UWORD use_videocap_profile_key;
    /* Capability snapshot used to hide/sanitize profiles that need a
     * matching FPGA+firmware path. */
    UWORD firmware_capabilities;
    UWORD scanline_mode;     /* 0-3 */
    UWORD scanline_parity;   /* 0-1 */
    UWORD scanline_mode_present;
    UWORD scanline_parity_present;
    /* Output gamma in hundredths, 20..500; carried through exactly
     * when parsed so a Settings save never drops a live filter setup.
     * Absent means identity (1.00) and stays commented out. */
    UWORD gamma;
    UWORD gamma_present;
    UWORD int2;              /* 0-1 */
    /* Feature kill-switches. Both default ON in ZZ9000.card when the key is
     * absent, so these must default to 1 here too: Settings writes these
     * keys on save, and defaulting them to 0 would silently
     * disable accelerated paths for anyone who opens Settings. */
    UWORD offscreen_bitmaps; /* 0-1, default 1 */
    UWORD video_overlay;     /* 0-1, default 1 */
    /* HDMI stereo opt-in: 0 = off, 1 = on. Absent means off and stays
     * omitted; an explicit off or on is kept. It must stay before
     * audio_active: the audio save guard takes every field from there
     * on from the file the firmware just wrote. */
    UWORD hdmi_audio;
    UWORD hdmi_audio_present;
    /* RasterIX renderer clock: 0 = auto, 1 = on (always on). Absent means
     * auto and stays omitted; a card without clock gating keeps the line. */
    UWORD rasterix_clock;
    UWORD rasterix_clock_present;
    /* ARM CPU clock: a ZZ_CPU_CLOCK_* policy. Absent means auto and
     * stays omitted; a card without clock scaling keeps the line. */
    UWORD cpu_clock;
    UWORD cpu_clock_present;
    /* ARM CPU overclock: the working clock in MHz, ZZCFG_CPU_OVERCLOCK_MIN
     * (667, the boot clock: no overclock) to ZZCFG_CPU_OVERCLOCK_MAX. Absent
     * means 667 MHz and stays omitted; firmware without the key ignores the
     * line and a card on it keeps the line. */
    UWORD cpu_overclock;
    UWORD cpu_overclock_present;
    /* Zorro III bus level: a ZZ_Z3_WRITE_* value. Absent means fast and
     * stays omitted; a card without the setting keeps the line. */
    UWORD zorro3_write;
    UWORD zorro3_write_present;
    /* Fast RAM is fail-closed in firmware, so it uses present-keys-only
     * serialization: absent remains absent instead of becoming a default.
     * Invalid input is sticky until a user explicitly stages a valid value. */
    UWORD fast_ram;          /* 0=off, 1=on */
    UWORD fast_ram_present;
    UWORD fast_ram_invalid;
    char  mac[ZZCFG_MAC_CHARS + 3];
    char  hdf[ZZCFG_HDF_CHARS + 5];

    /* Audio control-plane keys: active scene, baseline, per-card clean
     * ceilings and one key group per scene. Packed scene values remain
     * byte-for-byte compatible with firmware; presence is tracked so
     * a Settings save preserves partial hand-edited files. */
#define ZZCFG_AUDIO_SCENES 8
    /* Name chunks per scene: nm1..nm8, each packing two ASCII label
     * characters as c1*256+c2 (0 = terminator). Bits 8..15 of
     * audio_scene_mask are the per-chunk presence, so a partial name
     * group round-trips exactly as parsed. Defined beside the field
     * so callers can feature-test with #ifdef. */
#define ZZCFG_AUDIO_SCENE_NM_CHUNKS 8
    UWORD audio_active;
    UWORD audio_active_present;
    UWORD audio_baseline;
    UWORD audio_baseline_present;
    UWORD audio_separation;         /* stereo separation percent, 0..100 */
    UWORD audio_separation_present;
    UWORD audio_limiter;            /* hundredths of full scale, 1..100 */
    UWORD audio_limiter_present;
    UWORD audio_ceiling_paula;
    UWORD audio_ceiling_paula_present;
    UWORD audio_ceiling_ax;
    UWORD audio_ceiling_ax_present;
    UWORD audio_scene_lpf[ZZCFG_AUDIO_SCENES];
    UWORD audio_scene_eq[ZZCFG_AUDIO_SCENES][5];
    UWORD audio_scene_out[ZZCFG_AUDIO_SCENES];
    UWORD audio_scene_pan[ZZCFG_AUDIO_SCENES];
    UWORD audio_scene_nm[ZZCFG_AUDIO_SCENES][ZZCFG_AUDIO_SCENE_NM_CHUNKS];
    UWORD audio_scene_mask[ZZCFG_AUDIO_SCENES]; /* bit per key */
 };

/* Convert old three-key files and ENV overrides to/from the atomic profile. */
UWORD zzcfg_profile_from_legacy(UWORD pal_mode, UWORD full, UWORD vsync);
void zzcfg_profile_to_legacy(UWORD profile, UWORD *pal_mode, UWORD *full,
    UWORD *vsync);
int zzcfg_profile_supported(UWORD profile, UWORD firmware_capabilities);
UWORD zzcfg_profile_sanitize(UWORD profile, UWORD firmware_capabilities);

/* Decompose a profile into its independent output/refresh axes. An
 * out-of-range profile yields the respective *_COUNT so callers can
 * reject it instead of rendering a bogus selector position. */
UWORD zzcfg_profile_output(UWORD profile);
UWORD zzcfg_profile_refresh(UWORD profile);

/* Inverse mapping for the dependent selectors: the profile realizing
 * this output/refresh pair under these capabilities, or
 * ZZCFG_VCAP_PROFILE_COUNT when no supported profile does -- NOT a
 * fallback. The caller picks a valid visible selection (e.g. keep the
 * refresh when the new output supports it, else a shown default). */
UWORD zzcfg_profile_for_output_refresh(UWORD output, UWORD refresh,
    UWORD capabilities);

/* Fetch the raw file contents into out (NUL-terminated, maxlen must be
 * >= 1). Returns a ZZ_CFG_FILE_* status; *outlen is the byte count.
 * ZZ_CFG_FILE_IDLE means the firmware never answered (no support). */
UWORD zzcfg_read_raw(ULONG board, char *out, UWORD maxlen, UWORD *outlen);

/* Read the boot-time saved Fast RAM preference. Returns nonzero only when
 * key 19 is supported and the preference was present in ZZ9000.CFG. */
int zzcfg_fast_ram_get(ULONG board, UWORD *enabled);

enum zzcfg_fast_ram_state {
    ZZCFG_FAST_RAM_UNAVAILABLE,
    ZZCFG_FAST_RAM_ENABLED,
    ZZCFG_FAST_RAM_WITHHELD,
    ZZCFG_FAST_RAM_DISABLED
};

/* Classify the effective boot decision from key 20. An absent outcome means
 * old firmware, so callers must disable the setting instead of implying it
 * applied. `outcome` receives the raw firmware value when available. */
enum zzcfg_fast_ram_state zzcfg_fast_ram_effective_state(ULONG board,
    UWORD *outcome);

/* A malformed or boot-truncated configuration must not be rewritten as a
 * clean Fast RAM preference by an unrelated whole-file save. */
void zzcfg_fast_ram_invalidate_withheld(struct zzcfg_values *v, UWORD outcome);

/* Is `name` a valid `hdf = ...` value? Mirrors the firmware's
 * hdf_name_valid rules (zz_config.c): printable ASCII except '/',
 * '\' and ':', no leading '.', 1..ZZCFG_HDF_CHARS characters —
 * additionally rejecting '#' and ';', which the config parsers treat
 * as comment starts and would silently truncate the name at the next
 * cold-boot parse. Validate with this before saving; these rules
 * differ from the FWUP destination-name rules. */
int zzcfg_hdf_name_valid(const char *name);

/* Settings gadget text for a stored hdf value: the default image name
 * when the key is absent (that is what firmware boots), empty when SD
 * boot is off, otherwise the configured name. */
const char *zzcfg_hdf_gadget_text(const char *hdf);

/* Store edited gadget text into hdf (size bytes): an empty field saves
 * `hdf = off`; the default name over an absent key stays absent. */
void zzcfg_hdf_from_gadget(char *hdf, UWORD size, const char *text);

/* Decode the ZZTop-editable keys from raw config text into v, using
 * the firmware parser's line rules (comments, case-insensitive keys,
 * last value wins). Keys absent from the text leave v untouched; valid
 * native keys additionally set their *_present flag. Pre-fill v with
 * desired defaults and clear presence flags before parsing a new file.
 * This is what makes the raw
 * SD file — not the firmware's boot-time parse — the editor's source
 * of truth: values saved or externally edited after boot survive a
 * Reload instead of being reverted to the cold-boot state. */
void zzcfg_parse_text(const char *text, UWORD len, struct zzcfg_values *v);

/* Render a compact ZZ9000.CFG from v, leaving room for all eight audio
 * scenes within ZZCFG_MAX_SIZE. Native fields with a clear *_present
 * flag remain commented out; an editor must set the flags for values it
 * explicitly saves. Returns the byte count, or 0 when the rendered file
 * does not fit. zzcfg_save refuses 0 rather than writing a partial file. */
UWORD zzcfg_generate(const struct zzcfg_values *v, char *out, UWORD outsz);

/* Generate and push the file to the SD card as ZZ9000.CFG via FWUP.
 * Returns an FWUP status (FWUP_OK on success; FWUP_ERR_CONFIG_SIZE with
 * nothing written when the rendered file overflows the buffer). The
 * previous file is kept as ZZ9000.bak by the firmware. */
UWORD zzcfg_save(ULONG board, const struct zzcfg_values *v);

#endif /* ZZCFG_AMIGA_H */
