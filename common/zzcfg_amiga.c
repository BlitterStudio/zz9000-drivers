/*
 * Amiga-side client for the ZZ9000.CFG SD-card config file.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <exec/types.h>
#include <stdio.h>
#include <string.h>

#include "zz9000_hw.h"
#include "fwup_client.h"
#include "fwup_amiga.h"
#include "zzcfg_amiga.h"
#include "zz9000_gamma.h"

/* Matches the FWUP client's poll budget: a raw read is one small FatFs
 * read, but a slow card under load can still stall for tens of ms. */
#ifndef ZZCFG_POLL_LIMIT
#define ZZCFG_POLL_LIMIT 2000000UL
#endif

#ifdef ZZCFG_TEST_IO
extern UBYTE zzcfg_test_buffer_read(ULONG board, UWORD offset);
#define ZZCFG_BUFFER_READ(board, offset) \
    zzcfg_test_buffer_read((board), (offset))
#else
#define ZZCFG_BUFFER_READ(board, offset) \
    (*(volatile UBYTE *)((board) + ZZ_BUFFER_OFFSET + (offset)))
#endif

UWORD zzcfg_read_raw(ULONG board, char *out, UWORD maxlen, UWORD *outlen)
{
    unsigned long budget = ZZCFG_POLL_LIMIT;
    UWORD status, len, i;

    *outlen = 0;
    if (maxlen == 0) return ZZ_CFG_FILE_IO_ERROR;
    out[0] = '\0';

    /* A previous request may have left a terminal status (usually OK).
     * Wait until firmware has observed RESET and published IDLE before
     * sending READ; otherwise the first status load can accept the
     * previous request and copy its stale shared-buffer snapshot. */
    ZZCFG_REG_WRITE(board, ZZ_REG_CONFIG_FILE, 0);
    do {
        status = ZZCFG_REG_READ(board, ZZ_REG_CONFIG_FILE);
        if (status == ZZ_CFG_FILE_IDLE) break;
    } while (--budget);
    if (status != ZZ_CFG_FILE_IDLE)
        return ZZ_CFG_FILE_IDLE;

    ZZCFG_REG_WRITE(board, ZZ_REG_CONFIG_FILE, 1);
    budget = ZZCFG_POLL_LIMIT;
    do {
        status = ZZCFG_REG_READ(board, ZZ_REG_CONFIG_FILE);
        if (status != ZZ_CFG_FILE_IDLE) break;
    } while (--budget);
    if (status != ZZ_CFG_FILE_OK) return status;

    len = ZZCFG_REG_READ(board, ZZ_REG_CONFIG_FILE_LEN);
    if (len > maxlen - 1) len = maxlen - 1;

    for (i = 0; i < len; i++) {
        out[i] = (char)ZZCFG_BUFFER_READ(board, i);
    }
    out[len] = '\0';
    *outlen = len;
    return ZZ_CFG_FILE_OK;
}

int zzcfg_fast_ram_get(ULONG board, UWORD *enabled)
{
    UWORD present = 0;
    UWORD value = zzcfg_query(board, ZZ_CFG_KEY_FAST_RAM, &present);

    if (enabled) *enabled = value ? 1 : 0;
    return present != 0;
}

enum zzcfg_fast_ram_state zzcfg_fast_ram_effective_state(ULONG board,
    UWORD *outcome)
{
    UWORD present = 0, saved = 0;
    UWORD value = zzcfg_query(board, ZZ_CFG_KEY_FAST_RAM_OUTCOME, &present);

    if (outcome) *outcome = value;
    if (!present) return ZZCFG_FAST_RAM_UNAVAILABLE;
    if (value == ZZ_CFG_FAST_RAM_OUTCOME_ENABLED ||
            value == ZZ_CFG_FAST_RAM_OUTCOME_BAK_ON)
        return ZZCFG_FAST_RAM_ENABLED;
    if (zzcfg_fast_ram_get(board, &saved) && saved)
        return ZZCFG_FAST_RAM_WITHHELD;
    return ZZCFG_FAST_RAM_DISABLED;
}

static char zzcfg_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int zzcfg_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static int zzcfg_is_ident_char(char c)
{
    char lower = zzcfg_lower(c);

    return (lower >= 'a' && lower <= 'z') ||
        (c >= '0' && c <= '9') || c == '_';
}

/* Match the firmware's first_token_is boundary rule: an identifier prefix
 * followed by any non-identifier byte still names this safety-critical key. */
static int zzcfg_first_token_is(const char *line, UWORD len,
    const char *keyword)
{
    UWORD pos = 0;

    while (pos < len && zzcfg_is_space(line[pos])) pos++;
    while (*keyword) {
        if (pos >= len || zzcfg_lower(line[pos]) != *keyword) return 0;
        pos++;
        keyword++;
    }
    return pos == len || !zzcfg_is_ident_char(line[pos]);
}

int zzcfg_hdf_name_valid(const char *name)
{
    UWORD len = 0;

    if (!name || !*name || *name == '.') return 0;
    for (; *name; name++, len++) {
        char c = *name;
        if (c == '/' || c == '\\' || c == ':' || c < 0x21 || c > 0x7e)
            return 0;
        /* '#' and ';' start comments in the config parser, so a name
         * containing them would save fine and then silently truncate
         * at the next cold-boot parse (hdf = disk#1.hdf -> "disk"). */
        if (c == '#' || c == ';')
            return 0;
    }
    return len <= ZZCFG_HDF_CHARS;
}

static int zzcfg_str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (zzcfg_lower(*a) != zzcfg_lower(*b)) return 0;
        a++; b++;
    }
    return *a == *b;
}

const char *zzcfg_hdf_gadget_text(const char *hdf)
{
    if (!hdf[0]) return ZZCFG_HDF_DEFAULT;
    if (zzcfg_str_eq_ci(hdf, ZZCFG_HDF_OFF)) return "";
    return hdf;
}

void zzcfg_hdf_from_gadget(char *hdf, UWORD size, const char *text)
{
    if (!text[0]) {
        snprintf(hdf, size, "%s", ZZCFG_HDF_OFF);
        return;
    }
    /* The default shown for an absent key stays absent, so an
     * untouched field keeps the file's commented example line. */
    if (!hdf[0] && zzcfg_str_eq_ci(text, ZZCFG_HDF_DEFAULT))
        return;
    snprintf(hdf, size, "%s", text);
}

static int zzcfg_parse_u12(const char *s, UWORD *out)
{
    ULONG value = 0;

    if (!*s) return 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        value = value * 10 + (ULONG)(*s - '0');
        if (value > 4095) return 0;
        s++;
    }
    *out = (UWORD)value;
    return 1;
}

/* ARM PLL multiplier 40 + step, half of it times the 33.33 MHz reference:
 * the same rounding as the firmware (cpu_clock.c). */
UWORD zzcfg_cpu_overclock_mhz(UWORD step)
{
    if (step > ZZCFG_CPU_OVERCLOCK_STEPS)
        step = ZZCFG_CPU_OVERCLOCK_STEPS;
    return (UWORD)(((40U + step) * 50U + 1U) / 3U);
}

UWORD zzcfg_cpu_overclock_step(UWORD mhz)
{
    UWORD multiplier = (UWORD)((mhz * 3UL + 25UL) / 50UL);

    if (multiplier <= 40U)
        return 0;
    if (multiplier > 40U + ZZCFG_CPU_OVERCLOCK_STEPS)
        return ZZCFG_CPU_OVERCLOCK_STEPS;
    return (UWORD)(multiplier - 40U);
}

static int zzcfg_parse_u16(const char *s, UWORD *out)
{
    ULONG value = 0;

    if (!*s) return 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        value = value * 10 + (ULONG)(*s - '0');
        if (value > 65535) return 0;
        s++;
    }
    *out = (UWORD)value;
    return 1;
}

/* Same signed decimal grammar as firmware: optional '-', no '+' or
 * radix prefixes, bounded before accumulation can overflow. */
static int zzcfg_parse_phase(const char *s, WORD min, WORD max, WORD *out)
{
    UWORD magnitude;
    LONG value;
    int negative = *s == '-';

    if (negative) s++;
    if (!zzcfg_parse_u16(s, &magnitude)) return 0;
    value = negative ? -(LONG)magnitude : (LONG)magnitude;
    if (value < min || value > max) return 0;
    *out = (WORD)value;
    return 1;
}

/* One audio_scene<N>_<field> key (firmware U5 layout): fields are
 * 0 = lpf, 1..5 = eq01..eq89 pairs, 6 = out, 7 = pan and
 * 8..15 = nm1..nm8 name chunks. The editor round-trips the packed
 * decimal untouched; range validation is the firmware's at cold
 * boot. */
static int zzcfg_audio_scene_key(struct zzcfg_values *v, int scene,
    int field, const char *value)
{
    UWORD packed;

    if (scene < 0 || scene >= ZZCFG_AUDIO_SCENES) return 0;
    if (!zzcfg_parse_u16(value, &packed)) return 0;

    switch (field) {
    case 0: v->audio_scene_lpf[scene] = packed; break;
    case 1: case 2: case 3: case 4: case 5:
        v->audio_scene_eq[scene][field - 1] = packed; break;
    case 6: v->audio_scene_out[scene] = packed; break;
    case 7: v->audio_scene_pan[scene] = packed; break;
    case 8: case 9: case 10: case 11:
    case 12: case 13: case 14: case 15:
        v->audio_scene_nm[scene][field - 8] = packed; break;
    default: return 0;
    }
    v->audio_scene_mask[scene] |= (UWORD)(1u << field);
    return 1;
}

struct zzcfg_profile_desc {
    const char *name;
    UWORD pal_mode;         /* legacy-key translation for old firmware */
    UWORD full;
    UWORD vsync;
    UWORD output;           /* enum zzcfg_vcap_output */
    UWORD refresh;          /* enum zzcfg_vcap_refresh */
    UWORD required_capability;
    UWORD fallback_profile;
};

/* One schema drives parsing, rendering and legacy-firmware translation.
 * Order matches the firmware parser's videocap_profile branch and
 * tools/check-cfg-keys.sh; append-only so saved numeric identities and
 * tokens stay stable. Each row is a distinct output/refresh pair:
 * zzcfg_profile_for_output_refresh is its inverse. */
static const struct zzcfg_profile_desc zzcfg_profiles[] = {
    { "full_60",             0, 1, 0,
      ZZCFG_VCAP_OUTPUT_FULL,        ZZCFG_VCAP_REFRESH_60,
      0, ZZCFG_VCAP_FULL_60 },
    { "full_exact",          0, 1, 1,
      ZZCFG_VCAP_OUTPUT_FULL,        ZZCFG_VCAP_REFRESH_MATCH_INPUT,
      0, ZZCFG_VCAP_FULL_EXACT },
    { "filtered_60",         0, 0, 0,
      ZZCFG_VCAP_OUTPUT_FILTERED_VGA, ZZCFG_VCAP_REFRESH_60,
      0, ZZCFG_VCAP_FILTERED_60 },
    { "filtered_pal",        1, 0, 0,
      ZZCFG_VCAP_OUTPUT_FILTERED_SD, ZZCFG_VCAP_REFRESH_AUTO_50_60,
      0, ZZCFG_VCAP_FILTERED_PAL },
    { "filtered_pal_exact",  1, 0, 1,
      ZZCFG_VCAP_OUTPUT_FILTERED_SD, ZZCFG_VCAP_REFRESH_PAL_CLOCK,
      0, ZZCFG_VCAP_FILTERED_PAL_EXACT },
    { "filtered_ntsc_exact", 1, 0, 2,
      ZZCFG_VCAP_OUTPUT_FILTERED_SD, ZZCFG_VCAP_REFRESH_NTSC_CLOCK,
      0, ZZCFG_VCAP_FILTERED_NTSC_EXACT },
    { "centered_1080p_60",   0, 1, 0,
      ZZCFG_VCAP_OUTPUT_CENTERED,    ZZCFG_VCAP_REFRESH_60,
      ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P, ZZCFG_VCAP_FULL_60 },
    { "centered_1080p_50",   0, 1, 0,
      ZZCFG_VCAP_OUTPUT_CENTERED,    ZZCFG_VCAP_REFRESH_50,
      ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
      ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50, ZZCFG_VCAP_FULL_60 },
    { "centered_1080p_match", 0, 1, 0,
      ZZCFG_VCAP_OUTPUT_CENTERED,    ZZCFG_VCAP_REFRESH_MATCH_INPUT,
      ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
      ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50 |
      ZZ_FW_CAP_VIDEOCAP_SOURCE_SYNC, ZZCFG_VCAP_FULL_60 }
};

typedef char zzcfg_profile_count_matches_enum[
    sizeof(zzcfg_profiles) / sizeof(zzcfg_profiles[0]) ==
        ZZCFG_VCAP_PROFILE_COUNT ? 1 : -1];

/* Mirrors the firmware parser's line rules: `key = value`, `#`/`;`
 * comments, case-insensitive keys and keyword values, last value
 * wins. Only the keys ZZTop edits are decoded; anything else is
 * skipped (the firmware is the validator of record at cold boot). */
UWORD zzcfg_profile_from_legacy(UWORD pal_mode, UWORD full, UWORD vsync)
{
    UWORD i;

    for (i = 0; i < ZZCFG_VCAP_PROFILE_COUNT; i++) {
        const struct zzcfg_profile_desc *p = &zzcfg_profiles[i];
        if (p->full != (full != 0)) continue;
        if (full) {
            if ((p->vsync != 0) == (vsync != 0)) return i;
        } else if (p->pal_mode == (pal_mode != 0) && p->vsync == vsync) {
            return i;
        }
    }
    return ZZCFG_VCAP_FILTERED_60;
}

void zzcfg_profile_to_legacy(UWORD profile, UWORD *pal_mode, UWORD *full,
    UWORD *vsync)
{
    const struct zzcfg_profile_desc *p;

    if (profile >= ZZCFG_VCAP_PROFILE_COUNT)
        profile = ZZCFG_VCAP_FILTERED_60;
    p = &zzcfg_profiles[profile];
    *pal_mode = p->pal_mode;
    *full = p->full;
    *vsync = p->vsync;
}

int zzcfg_profile_supported(UWORD profile, UWORD firmware_capabilities)
{
    const struct zzcfg_profile_desc *p;

    if (profile >= ZZCFG_VCAP_PROFILE_COUNT) return 0;
    p = &zzcfg_profiles[profile];
    return p->required_capability == 0 ||
        (firmware_capabilities & p->required_capability) ==
            p->required_capability;
}

UWORD zzcfg_profile_sanitize(UWORD profile, UWORD firmware_capabilities)
{
    if (profile >= ZZCFG_VCAP_PROFILE_COUNT) return ZZCFG_VCAP_FULL_60;
    if (!zzcfg_profile_supported(profile, firmware_capabilities))
        return zzcfg_profiles[profile].fallback_profile;
    return profile;
}

UWORD zzcfg_profile_output(UWORD profile)
{
    if (profile >= ZZCFG_VCAP_PROFILE_COUNT)
        return ZZCFG_VCAP_OUTPUT_COUNT;
    return zzcfg_profiles[profile].output;
}

UWORD zzcfg_profile_refresh(UWORD profile)
{
    if (profile >= ZZCFG_VCAP_PROFILE_COUNT)
        return ZZCFG_VCAP_REFRESH_COUNT;
    return zzcfg_profiles[profile].refresh;
}

UWORD zzcfg_profile_for_output_refresh(UWORD output, UWORD refresh,
    UWORD capabilities)
{
    UWORD i;

    if (output >= ZZCFG_VCAP_OUTPUT_COUNT ||
            refresh >= ZZCFG_VCAP_REFRESH_COUNT)
        return ZZCFG_VCAP_PROFILE_COUNT;
    for (i = 0; i < ZZCFG_VCAP_PROFILE_COUNT; i++) {
        if (zzcfg_profiles[i].output != output) continue;
        if (zzcfg_profiles[i].refresh != refresh) continue;
        /* Each pair maps to exactly one profile, so an unsupported
         * match is a dead end, not something a later row could fix. */
        if (!zzcfg_profile_supported(i, capabilities))
            return ZZCFG_VCAP_PROFILE_COUNT;
        return i;
    }
    return ZZCFG_VCAP_PROFILE_COUNT;
}

static int zzcfg_parse_profile(const char *value, UWORD *profile)
{
    UWORD i;

    for (i = 0; i < ZZCFG_VCAP_PROFILE_COUNT; i++) {
        if (zzcfg_str_eq_ci(value, zzcfg_profiles[i].name)) {
            *profile = i;
            return 1;
        }
    }
    return 0;
}

static void zzcfg_fast_ram_invalidate(struct zzcfg_values *v)
{
    v->fast_ram = 0;
    v->fast_ram_present = 0;
    v->fast_ram_invalid = 1;
}

void zzcfg_fast_ram_invalidate_withheld(struct zzcfg_values *v, UWORD outcome)
{
    if (outcome == ZZ_CFG_FAST_RAM_OUTCOME_INVALID ||
            outcome == ZZ_CFG_FAST_RAM_OUTCOME_TRUNCATED)
        zzcfg_fast_ram_invalidate(v);
}

void zzcfg_parse_text(const char *text, UWORD len, struct zzcfg_values *v)
{
    UWORD pos = 0;
    UWORD legacy_pal, legacy_full, legacy_vsync;
    int z3_write_unusable = 0;

    zzcfg_profile_to_legacy(v->videocap_profile, &legacy_pal, &legacy_full,
        &legacy_vsync);

    while (pos < len) {
        char key[24];
        char value[ZZCFG_HDF_CHARS + 2];
        UWORD line_start = pos;
        UWORD line_end = pos;
        UWORD content_end;
        UWORD n;
        int extra_value = 0;
        int fast_ram_line;

        while (line_end < len && text[line_end] != '\n') line_end++;
        content_end = line_start;
        while (content_end < line_end && text[content_end] != '#' &&
                text[content_end] != ';')
            content_end++;
        fast_ram_line = zzcfg_first_token_is(text + line_start,
            content_end - line_start, "fast_ram");
        if (content_end - line_start > 127 && fast_ram_line)
            zzcfg_fast_ram_invalidate(v);

        /* trim leading whitespace, copy the key up to '=' or space */
        while (pos < line_end && zzcfg_is_space(text[pos])) pos++;
        n = 0;
        while (pos < line_end && n < sizeof(key) - 1 &&
                text[pos] != '=' && text[pos] != '#' && text[pos] != ';' &&
                !zzcfg_is_space(text[pos])) {
            key[n++] = text[pos];
            pos++;
        }
        key[n] = '\0';

        while (pos < line_end && zzcfg_is_space(text[pos])) pos++;
        if (n == 0 || pos >= line_end || text[pos] != '=') {
            if (fast_ram_line)
                zzcfg_fast_ram_invalidate(v);
            pos = line_end + 1;
            continue;
        }
        pos++; /* skip '=' */
        while (pos < line_end && zzcfg_is_space(text[pos])) pos++;

        n = 0;
        while (pos < line_end && n < sizeof(value) - 1 &&
                text[pos] != '#' && text[pos] != ';' &&
                !zzcfg_is_space(text[pos])) {
            value[n++] = text[pos];
            pos++;
        }
        value[n] = '\0';
        while (pos < line_end && zzcfg_is_space(text[pos])) pos++;
        if (pos < line_end && text[pos] != '#' && text[pos] != ';')
            extra_value = 1;
        pos = line_end + 1;
        if (n == 0 || (extra_value && fast_ram_line)) {
            if (fast_ram_line)
                zzcfg_fast_ram_invalidate(v);
            continue;
        }

        if (fast_ram_line && !zzcfg_str_eq_ci(key, "fast_ram")) {
            zzcfg_fast_ram_invalidate(v);
            continue;
        }

        if (zzcfg_str_eq_ci(key, "videocap_profile")) {
            UWORD profile;
            if (zzcfg_parse_profile(value, &profile)) {
                v->videocap_profile = profile;
                v->videocap_profile_present = 1;
                zzcfg_profile_to_legacy(profile, &legacy_pal, &legacy_full,
                    &legacy_vsync);
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_mode")) {
            if (zzcfg_str_eq_ci(value, "pal") ||
                    zzcfg_str_eq_ci(value, "720x576")) {
                legacy_pal = 1;
                legacy_full = 0;
                v->videocap_profile = zzcfg_profile_from_legacy(legacy_pal,
                    legacy_full, legacy_vsync);
                v->videocap_profile_present = 1;
            } else if (zzcfg_str_eq_ci(value, "800x600")) {
                legacy_pal = 0;
                legacy_full = 0;
                v->videocap_profile = zzcfg_profile_from_legacy(legacy_pal,
                    legacy_full, legacy_vsync);
                v->videocap_profile_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_sample")) {
            if (zzcfg_str_eq_ci(value, "average"))
                v->videocap_sample = 0;
            else if (zzcfg_str_eq_ci(value, "even"))
                v->videocap_sample = 1;
            else if (zzcfg_str_eq_ci(value, "odd"))
                v->videocap_sample = 2;
            else continue;
            v->videocap_sample_present = 1;
        } else if (zzcfg_str_eq_ci(key, "videocap_shres")) {
            if (zzcfg_str_eq_ci(value, "filter")) {
                legacy_full = 0;
                v->videocap_profile = zzcfg_profile_from_legacy(legacy_pal,
                    legacy_full, legacy_vsync);
                v->videocap_profile_present = 1;
            } else if (zzcfg_str_eq_ci(value, "full")) {
                legacy_full = 1;
                v->videocap_profile = zzcfg_profile_from_legacy(legacy_pal,
                    legacy_full, legacy_vsync);
                v->videocap_profile_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_crop_h")) {
            UWORD crop;
            if (zzcfg_parse_u12(value, &crop)) {
                v->videocap_crop_h = crop;
                v->videocap_crop_h_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_crop_v")) {
            UWORD crop;
            if (zzcfg_parse_u12(value, &crop)) {
                v->videocap_crop_v = crop;
                v->videocap_crop_v_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_phase")) {
            WORD phase;
            if (zzcfg_parse_phase(value, -255, 255, &phase)) {
                v->videocap_phase = phase;
                v->videocap_phase_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_c28_phase")) {
            WORD phase;
            if (zzcfg_parse_phase(value, -896, 895, &phase)) {
                v->videocap_c28_phase = phase;
                v->videocap_c28_phase_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_width")) {
            UWORD width;
            if (zzcfg_parse_u16(value, &width) &&
                width >= 256 && width <= 1280 && (width & 15) == 0) {
                v->videocap_width = width;
                v->videocap_width_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "videocap_height")) {
            UWORD height;
            if (zzcfg_parse_u16(value, &height) &&
                height >= 100 && height <= 1024) {
                v->videocap_height = height;
                v->videocap_height_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "nonstandard_vsync")) {
            if (zzcfg_str_eq_ci(value, "off")) legacy_vsync = 0;
            else if (zzcfg_str_eq_ci(value, "pal") ||
                     zzcfg_str_eq_ci(value, "on")) legacy_vsync = 1;
            else if (zzcfg_str_eq_ci(value, "ntsc")) legacy_vsync = 2;
            else continue;
            v->videocap_profile = zzcfg_profile_from_legacy(legacy_pal,
                legacy_full, legacy_vsync);
            v->videocap_profile_present = 1;
        } else if (zzcfg_str_eq_ci(key, "scanline_mode")) {
            if (value[1] == '\0' && value[0] >= '0' && value[0] <= '3') {
                v->scanline_mode = (UWORD)(value[0] - '0');
                v->scanline_mode_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "scanline_parity")) {
            if (value[1] == '\0' && (value[0] == '0' || value[0] == '1')) {
                v->scanline_parity = (UWORD)(value[0] - '0');
                v->scanline_parity_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "gamma")) {
            /* Same rules as the firmware's parse_gamma. */
            int hundredths;

            if (zzgamma_parse_value(value, &hundredths)) {
                v->gamma = (UWORD)hundredths;
                v->gamma_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "rasterix_clock")) {
            if (zzcfg_str_eq_ci(value, "auto")) {
                v->rasterix_clock = 0;
                v->rasterix_clock_present = 1;
            } else if (zzcfg_str_eq_ci(value, "on")) {
                v->rasterix_clock = 1;
                v->rasterix_clock_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "cpu_clock")) {
            if (zzcfg_str_eq_ci(value, "auto")) {
                v->cpu_clock = ZZ_CPU_CLOCK_AUTO;
                v->cpu_clock_present = 1;
            } else if (zzcfg_str_eq_ci(value, "performance")) {
                v->cpu_clock = ZZ_CPU_CLOCK_PERFORMANCE;
                v->cpu_clock_present = 1;
            } else if (zzcfg_str_eq_ci(value, "powersave")) {
                v->cpu_clock = ZZ_CPU_CLOCK_POWERSAVE;
                v->cpu_clock_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "cpu_overclock")) {
            UWORD mhz;

            if (zzcfg_parse_u16(value, &mhz) &&
                mhz >= ZZCFG_CPU_OVERCLOCK_MIN &&
                mhz <= ZZCFG_CPU_OVERCLOCK_MAX) {
                v->cpu_overclock = mhz;
                v->cpu_overclock_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "zorro3_write")) {
            /* The firmware boots on Safe when any zorro3_write line holds
             * something other than exactly fast, fastest or safe, whatever
             * the lines after it say. Read the file as it will. */
            UWORD level = ZZ_Z3_WRITE_SAFE;

            if (zzcfg_str_eq_ci(value, "fast"))
                level = ZZ_Z3_WRITE_FAST;
            else if (zzcfg_str_eq_ci(value, "fastest"))
                level = ZZ_Z3_WRITE_FASTEST;
            else if (!zzcfg_str_eq_ci(value, "safe"))
                z3_write_unusable = 1;
            if (extra_value)
                z3_write_unusable = 1;
            v->zorro3_write = z3_write_unusable ? ZZ_Z3_WRITE_SAFE : level;
            v->zorro3_write_present = 1;
        } else if (zzcfg_str_eq_ci(key, "int2")) {
            if (zzcfg_str_eq_ci(value, "on") || zzcfg_str_eq_ci(value, "1"))
                v->int2 = 1;
            else if (zzcfg_str_eq_ci(value, "off") ||
                     zzcfg_str_eq_ci(value, "0"))
                v->int2 = 0;
        } else if (zzcfg_str_eq_ci(key, "fast_ram")) {
            if (zzcfg_str_eq_ci(value, "on") || zzcfg_str_eq_ci(value, "1")) {
                if (!v->fast_ram_invalid) {
                    v->fast_ram = 1;
                    v->fast_ram_present = 1;
                }
            } else if (zzcfg_str_eq_ci(value, "off") ||
                     zzcfg_str_eq_ci(value, "0")) {
                if (!v->fast_ram_invalid) {
                    v->fast_ram = 0;
                    v->fast_ram_present = 1;
                }
            } else {
                /* Match firmware's poison: no later valid line may turn
                 * malformed Fast RAM input into an enabled save. */
                zzcfg_fast_ram_invalidate(v);
            }
        } else if (zzcfg_str_eq_ci(key, "offscreen_bitmaps")) {
            if (zzcfg_str_eq_ci(value, "on") || zzcfg_str_eq_ci(value, "1"))
                v->offscreen_bitmaps = 1;
            else if (zzcfg_str_eq_ci(value, "off") ||
                     zzcfg_str_eq_ci(value, "0"))
                v->offscreen_bitmaps = 0;
        } else if (zzcfg_str_eq_ci(key, "video_overlay")) {
            if (zzcfg_str_eq_ci(value, "on") || zzcfg_str_eq_ci(value, "1"))
                v->video_overlay = 1;
            else if (zzcfg_str_eq_ci(value, "off") ||
                     zzcfg_str_eq_ci(value, "0"))
                v->video_overlay = 0;
        } else if (zzcfg_str_eq_ci(key, "hdmi_audio")) {
            /* The firmware takes the whole value, so trailing text
             * makes the line invalid. */
            if (extra_value) continue;
            if (zzcfg_str_eq_ci(value, "on") || zzcfg_str_eq_ci(value, "1"))
                v->hdmi_audio = 1;
            else if (zzcfg_str_eq_ci(value, "off") ||
                     zzcfg_str_eq_ci(value, "0"))
                v->hdmi_audio = 0;
            else continue;
            v->hdmi_audio_present = 1;
        } else if (zzcfg_str_eq_ci(key, "mac")) {
            if (strlen(value) < sizeof(v->mac))
                strcpy(v->mac, value);
        } else if (zzcfg_str_eq_ci(key, "hdf")) {
            if (strlen(value) < sizeof(v->hdf))
                strcpy(v->hdf, value);
        } else if (zzcfg_str_eq_ci(key, "audio_active")) {
            UWORD active;
            if (zzcfg_parse_u16(value, &active)) {
                v->audio_active = active;
                v->audio_active_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "audio_baseline")) {
            UWORD baseline;
            if (zzcfg_parse_u16(value, &baseline)) {
                v->audio_baseline = baseline;
                v->audio_baseline_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "audio_separation")) {
            UWORD separation;
            if (zzcfg_parse_u16(value, &separation) && separation <= 100) {
                v->audio_separation = separation;
                v->audio_separation_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "audio_limiter")) {
            UWORD limiter;
            if (zzcfg_parse_u16(value, &limiter) &&
                    limiter >= 1 && limiter <= 100) {
                v->audio_limiter = limiter;
                v->audio_limiter_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "audio_ceiling_paula")) {
            UWORD ceiling;
            if (zzcfg_parse_u16(value, &ceiling) &&
                    ceiling >= 1 && ceiling <= 4095) {
                v->audio_ceiling_paula = ceiling;
                v->audio_ceiling_paula_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "audio_ceiling_ax")) {
            UWORD ceiling;
            if (zzcfg_parse_u16(value, &ceiling) &&
                    ceiling >= 1 && ceiling <= 4095) {
                v->audio_ceiling_ax = ceiling;
                v->audio_ceiling_ax_present = 1;
            }
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_lpf")) {
            zzcfg_audio_scene_key(v, 0, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_eq01")) {
            zzcfg_audio_scene_key(v, 0, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_eq23")) {
            zzcfg_audio_scene_key(v, 0, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_eq45")) {
            zzcfg_audio_scene_key(v, 0, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_eq67")) {
            zzcfg_audio_scene_key(v, 0, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_eq89")) {
            zzcfg_audio_scene_key(v, 0, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_out")) {
            zzcfg_audio_scene_key(v, 0, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_pan")) {
            zzcfg_audio_scene_key(v, 0, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm1")) {
            zzcfg_audio_scene_key(v, 0, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm2")) {
            zzcfg_audio_scene_key(v, 0, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm3")) {
            zzcfg_audio_scene_key(v, 0, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm4")) {
            zzcfg_audio_scene_key(v, 0, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm5")) {
            zzcfg_audio_scene_key(v, 0, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm6")) {
            zzcfg_audio_scene_key(v, 0, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm7")) {
            zzcfg_audio_scene_key(v, 0, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene0_nm8")) {
            zzcfg_audio_scene_key(v, 0, 15, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_lpf")) {
            zzcfg_audio_scene_key(v, 1, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_eq01")) {
            zzcfg_audio_scene_key(v, 1, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_eq23")) {
            zzcfg_audio_scene_key(v, 1, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_eq45")) {
            zzcfg_audio_scene_key(v, 1, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_eq67")) {
            zzcfg_audio_scene_key(v, 1, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_eq89")) {
            zzcfg_audio_scene_key(v, 1, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_out")) {
            zzcfg_audio_scene_key(v, 1, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_pan")) {
            zzcfg_audio_scene_key(v, 1, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm1")) {
            zzcfg_audio_scene_key(v, 1, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm2")) {
            zzcfg_audio_scene_key(v, 1, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm3")) {
            zzcfg_audio_scene_key(v, 1, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm4")) {
            zzcfg_audio_scene_key(v, 1, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm5")) {
            zzcfg_audio_scene_key(v, 1, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm6")) {
            zzcfg_audio_scene_key(v, 1, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm7")) {
            zzcfg_audio_scene_key(v, 1, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene1_nm8")) {
            zzcfg_audio_scene_key(v, 1, 15, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_lpf")) {
            zzcfg_audio_scene_key(v, 2, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_eq01")) {
            zzcfg_audio_scene_key(v, 2, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_eq23")) {
            zzcfg_audio_scene_key(v, 2, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_eq45")) {
            zzcfg_audio_scene_key(v, 2, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_eq67")) {
            zzcfg_audio_scene_key(v, 2, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_eq89")) {
            zzcfg_audio_scene_key(v, 2, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_out")) {
            zzcfg_audio_scene_key(v, 2, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_pan")) {
            zzcfg_audio_scene_key(v, 2, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm1")) {
            zzcfg_audio_scene_key(v, 2, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm2")) {
            zzcfg_audio_scene_key(v, 2, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm3")) {
            zzcfg_audio_scene_key(v, 2, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm4")) {
            zzcfg_audio_scene_key(v, 2, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm5")) {
            zzcfg_audio_scene_key(v, 2, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm6")) {
            zzcfg_audio_scene_key(v, 2, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm7")) {
            zzcfg_audio_scene_key(v, 2, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene2_nm8")) {
            zzcfg_audio_scene_key(v, 2, 15, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_lpf")) {
            zzcfg_audio_scene_key(v, 3, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_eq01")) {
            zzcfg_audio_scene_key(v, 3, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_eq23")) {
            zzcfg_audio_scene_key(v, 3, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_eq45")) {
            zzcfg_audio_scene_key(v, 3, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_eq67")) {
            zzcfg_audio_scene_key(v, 3, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_eq89")) {
            zzcfg_audio_scene_key(v, 3, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_out")) {
            zzcfg_audio_scene_key(v, 3, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_pan")) {
            zzcfg_audio_scene_key(v, 3, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm1")) {
            zzcfg_audio_scene_key(v, 3, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm2")) {
            zzcfg_audio_scene_key(v, 3, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm3")) {
            zzcfg_audio_scene_key(v, 3, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm4")) {
            zzcfg_audio_scene_key(v, 3, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm5")) {
            zzcfg_audio_scene_key(v, 3, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm6")) {
            zzcfg_audio_scene_key(v, 3, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm7")) {
            zzcfg_audio_scene_key(v, 3, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene3_nm8")) {
            zzcfg_audio_scene_key(v, 3, 15, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_lpf")) {
            zzcfg_audio_scene_key(v, 4, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_eq01")) {
            zzcfg_audio_scene_key(v, 4, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_eq23")) {
            zzcfg_audio_scene_key(v, 4, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_eq45")) {
            zzcfg_audio_scene_key(v, 4, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_eq67")) {
            zzcfg_audio_scene_key(v, 4, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_eq89")) {
            zzcfg_audio_scene_key(v, 4, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_out")) {
            zzcfg_audio_scene_key(v, 4, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_pan")) {
            zzcfg_audio_scene_key(v, 4, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm1")) {
            zzcfg_audio_scene_key(v, 4, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm2")) {
            zzcfg_audio_scene_key(v, 4, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm3")) {
            zzcfg_audio_scene_key(v, 4, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm4")) {
            zzcfg_audio_scene_key(v, 4, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm5")) {
            zzcfg_audio_scene_key(v, 4, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm6")) {
            zzcfg_audio_scene_key(v, 4, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm7")) {
            zzcfg_audio_scene_key(v, 4, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene4_nm8")) {
            zzcfg_audio_scene_key(v, 4, 15, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_lpf")) {
            zzcfg_audio_scene_key(v, 5, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_eq01")) {
            zzcfg_audio_scene_key(v, 5, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_eq23")) {
            zzcfg_audio_scene_key(v, 5, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_eq45")) {
            zzcfg_audio_scene_key(v, 5, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_eq67")) {
            zzcfg_audio_scene_key(v, 5, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_eq89")) {
            zzcfg_audio_scene_key(v, 5, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_out")) {
            zzcfg_audio_scene_key(v, 5, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_pan")) {
            zzcfg_audio_scene_key(v, 5, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm1")) {
            zzcfg_audio_scene_key(v, 5, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm2")) {
            zzcfg_audio_scene_key(v, 5, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm3")) {
            zzcfg_audio_scene_key(v, 5, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm4")) {
            zzcfg_audio_scene_key(v, 5, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm5")) {
            zzcfg_audio_scene_key(v, 5, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm6")) {
            zzcfg_audio_scene_key(v, 5, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm7")) {
            zzcfg_audio_scene_key(v, 5, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene5_nm8")) {
            zzcfg_audio_scene_key(v, 5, 15, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_lpf")) {
            zzcfg_audio_scene_key(v, 6, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_eq01")) {
            zzcfg_audio_scene_key(v, 6, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_eq23")) {
            zzcfg_audio_scene_key(v, 6, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_eq45")) {
            zzcfg_audio_scene_key(v, 6, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_eq67")) {
            zzcfg_audio_scene_key(v, 6, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_eq89")) {
            zzcfg_audio_scene_key(v, 6, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_out")) {
            zzcfg_audio_scene_key(v, 6, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_pan")) {
            zzcfg_audio_scene_key(v, 6, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm1")) {
            zzcfg_audio_scene_key(v, 6, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm2")) {
            zzcfg_audio_scene_key(v, 6, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm3")) {
            zzcfg_audio_scene_key(v, 6, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm4")) {
            zzcfg_audio_scene_key(v, 6, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm5")) {
            zzcfg_audio_scene_key(v, 6, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm6")) {
            zzcfg_audio_scene_key(v, 6, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm7")) {
            zzcfg_audio_scene_key(v, 6, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene6_nm8")) {
            zzcfg_audio_scene_key(v, 6, 15, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_lpf")) {
            zzcfg_audio_scene_key(v, 7, 0, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_eq01")) {
            zzcfg_audio_scene_key(v, 7, 1, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_eq23")) {
            zzcfg_audio_scene_key(v, 7, 2, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_eq45")) {
            zzcfg_audio_scene_key(v, 7, 3, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_eq67")) {
            zzcfg_audio_scene_key(v, 7, 4, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_eq89")) {
            zzcfg_audio_scene_key(v, 7, 5, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_out")) {
            zzcfg_audio_scene_key(v, 7, 6, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_pan")) {
            zzcfg_audio_scene_key(v, 7, 7, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm1")) {
            zzcfg_audio_scene_key(v, 7, 8, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm2")) {
            zzcfg_audio_scene_key(v, 7, 9, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm3")) {
            zzcfg_audio_scene_key(v, 7, 10, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm4")) {
            zzcfg_audio_scene_key(v, 7, 11, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm5")) {
            zzcfg_audio_scene_key(v, 7, 12, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm6")) {
            zzcfg_audio_scene_key(v, 7, 13, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm7")) {
            zzcfg_audio_scene_key(v, 7, 14, value);
        } else if (zzcfg_str_eq_ci(key, "audio_scene7_nm8")) {
            zzcfg_audio_scene_key(v, 7, 15, value);
        }
    }
}

static int zzcfg_audio_present(const struct zzcfg_values *v)
{
    int i;

    if (v->audio_active_present || v->audio_baseline_present ||
            v->audio_limiter_present || v->audio_separation_present ||
            v->audio_ceiling_paula_present ||
            v->audio_ceiling_ax_present)
        return 1;
    for (i = 0; i < ZZCFG_AUDIO_SCENES; i++)
        if (v->audio_scene_mask[i])
            return 1;
    return 0;
}

static int zzcfg_append_audio(const struct zzcfg_values *v, char *out,
    UWORD outsz, int off)
{
    int i, n;

    if (off < 0 || (UWORD)off >= outsz) return -1;
    n = snprintf(out + off, outsz - (UWORD)off,
        "\n"
        "%saudio_active = %u\n"
        "%saudio_baseline = %u\n"
        "%saudio_separation = %u\n"
        "%saudio_limiter = %u\n"
        "%saudio_ceiling_paula = %u\n"
        "%saudio_ceiling_ax = %u\n",
        v->audio_active_present ? "" : "#", (unsigned)v->audio_active,
        v->audio_baseline_present ? "" : "#",
        (unsigned)v->audio_baseline,
        /* Absent: show the firmware's full-stereo boot default. */
        v->audio_separation_present ? "" : "#",
        v->audio_separation_present ? (unsigned)v->audio_separation : 100U,
        /* Absent: show the firmware's 0.47 FS boot default. */
        v->audio_limiter_present ? "" : "#",
        v->audio_limiter_present ? (unsigned)v->audio_limiter : 47U,
        v->audio_ceiling_paula_present ? "" : "#",
        (unsigned)v->audio_ceiling_paula,
        v->audio_ceiling_ax_present ? "" : "#",
        (unsigned)v->audio_ceiling_ax);
    if (n < 0 || (UWORD)(off + n) >= outsz) return -1;
    off += n;

    for (i = 0; i < ZZCFG_AUDIO_SCENES; i++) {
        /* Mirror the parse side (zzcfg_audio_scene_key): a key is
         * emitted only when its mask bit is set, so a hand-edited
         * partial scene never grows zero-filled siblings on save. */
        const struct { const char *name; unsigned value; } fields[] = {
            { "lpf",  (unsigned)v->audio_scene_lpf[i] },
            { "eq01", (unsigned)v->audio_scene_eq[i][0] },
            { "eq23", (unsigned)v->audio_scene_eq[i][1] },
            { "eq45", (unsigned)v->audio_scene_eq[i][2] },
            { "eq67", (unsigned)v->audio_scene_eq[i][3] },
            { "eq89", (unsigned)v->audio_scene_eq[i][4] },
            { "out",  (unsigned)v->audio_scene_out[i] },
            { "pan",  (unsigned)v->audio_scene_pan[i] },
            { "nm1",  (unsigned)v->audio_scene_nm[i][0] },
            { "nm2",  (unsigned)v->audio_scene_nm[i][1] },
            { "nm3",  (unsigned)v->audio_scene_nm[i][2] },
            { "nm4",  (unsigned)v->audio_scene_nm[i][3] },
            { "nm5",  (unsigned)v->audio_scene_nm[i][4] },
            { "nm6",  (unsigned)v->audio_scene_nm[i][5] },
            { "nm7",  (unsigned)v->audio_scene_nm[i][6] },
            { "nm8",  (unsigned)v->audio_scene_nm[i][7] }
        };
        int f;

        for (f = 0; f < 16; f++) {
            if (!(v->audio_scene_mask[i] & (UWORD)(1u << f))) continue;
            n = snprintf(out + off, outsz - (UWORD)off,
                "audio_scene%d_%s = %u\n",
                i, fields[f].name, fields[f].value);
            if (n < 0 || (UWORD)(off + n) >= outsz) return -1;
            off += n;
        }
    }
    return off;
}

UWORD zzcfg_generate(const struct zzcfg_values *v, char *out, UWORD outsz)
{
    static const char *sample_names[] = { "average", "even", "odd" };
    static const char *vsync_names[] = { "off", "pal", "ntsc" };
    /* Indexed by ZZ_CPU_CLOCK_*. */
    static const char *cpu_clock_names[] = {
        "auto", "performance", "powersave"
    };
    UWORD sample = (v->videocap_sample <= 2) ? v->videocap_sample : 0;
    UWORD profile = zzcfg_profile_sanitize(v->videocap_profile,
        v->firmware_capabilities);
    UWORD legacy_pal, legacy_full, legacy_vsync;
    const char *profile_prefix = v->videocap_profile_present ? "" : "#";
    char video_config[128];
    char fast_ram_config[24];
    char hdmi_audio_config[24];
    char rasterix_config[24];
    char cpu_clock_config[32];
    char cpu_overclock_config[28];
    char z3_write_config[24];
    int n;

    zzcfg_profile_to_legacy(profile, &legacy_pal, &legacy_full, &legacy_vsync);
    if (v->use_videocap_profile_key) {
        snprintf(video_config, sizeof(video_config),
            "%svideocap_profile = %s\n", profile_prefix,
            zzcfg_profiles[profile].name);
    } else {
        snprintf(video_config, sizeof(video_config),
            "%svideocap_mode = %s\n"
            "%svideocap_shres = %s\n"
            "%snonstandard_vsync = %s\n",
            profile_prefix, legacy_pal ? "pal" : "800x600",
            profile_prefix, legacy_full ? "full" : "filter",
            profile_prefix, vsync_names[legacy_vsync]);
    }

    if (v->fast_ram_present && !v->fast_ram_invalid) {
        snprintf(fast_ram_config, sizeof(fast_ram_config),
            "fast_ram = %s\n", v->fast_ram ? "on" : "off");
    } else {
        fast_ram_config[0] = '\0';
    }

    if (v->hdmi_audio_present) {
        snprintf(hdmi_audio_config, sizeof(hdmi_audio_config),
            "hdmi_audio = %s\n", v->hdmi_audio ? "on" : "off");
    } else {
        hdmi_audio_config[0] = '\0';
    }

    if (v->rasterix_clock_present) {
        snprintf(rasterix_config, sizeof(rasterix_config),
            "rasterix_clock = %s\n", v->rasterix_clock ? "on" : "auto");
    } else {
        rasterix_config[0] = '\0';
    }

    if (v->cpu_clock_present) {
        snprintf(cpu_clock_config, sizeof(cpu_clock_config),
            "cpu_clock = %s\n", cpu_clock_names[v->cpu_clock]);
    } else {
        cpu_clock_config[0] = '\0';
    }

    if (v->cpu_overclock_present) {
        snprintf(cpu_overclock_config, sizeof(cpu_overclock_config),
            "cpu_overclock = %u\n", (unsigned)v->cpu_overclock);
    } else {
        cpu_overclock_config[0] = '\0';
    }

    if (v->zorro3_write_present) {
        snprintf(z3_write_config, sizeof(z3_write_config),
            "zorro3_write = %s\n",
            v->zorro3_write == ZZ_Z3_WRITE_FASTEST ? "fastest" :
            v->zorro3_write == ZZ_Z3_WRITE_FAST ? "fast" : "safe");
    } else {
        z3_write_config[0] = '\0';
    }

    /* Share the firmware's 8 KiB budget with all eight audio scenes.
     * Keep help in the manual rather than expanding a valid audio-save
     * file past the boot parser's limit with per-setting comments. */
    n = snprintf(out, outsz,
        "# ZZ9000.CFG written by ZZTop; power-cycle to apply\n"
        "%s"
        "%svideocap_sample = %s\n"
        "%svideocap_crop_h = %u\n"
        "%svideocap_crop_v = %u\n"
        "%svideocap_phase = %d\n"
        "%svideocap_c28_phase = %d\n"
        "%svideocap_width = %u\n"
        "%svideocap_height = %u\n"
        "%sscanline_mode = %u\n"
        "%sscanline_parity = %u\n"
        "%sgamma = %u.%02u\n"
        "int2 = %s\n"
        "%s"
        "offscreen_bitmaps = %s\n"
        "video_overlay = %s\n"
        "%s" /* hdmi_audio */
        "%s" /* rasterix_clock */
        "%s" /* cpu_clock */
        "%s" /* cpu_overclock */
        "%s" /* zorro3_write */
        "%smac = %s\n"
        "%shdf = %s\n",
        video_config,
        v->videocap_sample_present ? "" : "#", sample_names[sample],
        v->videocap_crop_h_present ? "" : "#",
        (unsigned)(v->videocap_crop_h & 4095),
        v->videocap_crop_v_present ? "" : "#",
        (unsigned)(v->videocap_crop_v & 4095),
        v->videocap_phase_present ? "" : "#", (int)v->videocap_phase,
        v->videocap_c28_phase_present ? "" : "#", (int)v->videocap_c28_phase,
        v->videocap_width_present ? "" : "#", (unsigned)v->videocap_width,
        v->videocap_height_present ? "" : "#", (unsigned)v->videocap_height,
        v->scanline_mode_present ? "" : "#",
        (unsigned)(v->scanline_mode & 3),
        v->scanline_parity_present ? "" : "#",
        (unsigned)(v->scanline_parity & 1),
        v->gamma_present ? "" : "#",
        (unsigned)((v->gamma_present ? v->gamma :
            ZZGAMMA_HUNDREDTHS_IDENTITY) / 100U),
        (unsigned)((v->gamma_present ? v->gamma :
            ZZGAMMA_HUNDREDTHS_IDENTITY) % 100U),
        v->int2 ? "on" : "off",
        fast_ram_config,
        v->offscreen_bitmaps ? "on" : "off",
        v->video_overlay ? "on" : "off",
        hdmi_audio_config,
        rasterix_config,
        cpu_clock_config,
        cpu_overclock_config,
        z3_write_config,
        v->mac[0] ? "" : "#", v->mac[0] ? v->mac : "68:82:F2:00:00:01",
        v->hdf[0] ? "" : "#", v->hdf[0] ? v->hdf : ZZCFG_HDF_DEFAULT);

    if (n < 0 || (UWORD)n >= outsz) return 0;

    /* Audio control-plane keys (firmware U5): carried through exactly
     * when the parsed file had them, so a Settings save never deletes
     * an operator's saved scenes. */
    if (zzcfg_audio_present(v)) {
        int off = zzcfg_append_audio(v, out, outsz, n);
        /* 0 is the failure value zzcfg_save refuses: an oversized
         * preserved audio block must fail the save outright, never
         * be written back as a truncated file over the operator's
         * saved scenes. */
        if (off < 0) return 0;
        n = off;
    }
    return (UWORD)n;
}

UWORD zzcfg_save(ULONG board, const struct zzcfg_values *v)
{
    static char text[ZZCFG_MAX_SIZE];
    struct fwup_io io;
    UWORD len, st;

    len = zzcfg_generate(v, text, sizeof(text));
    if (len == 0) return FWUP_ERR_CONFIG_SIZE;

    fwup_io_init_board(&io, board);
    io.verify_crc = fwup_board_checks_crc(board);

    st = (UWORD)fwup_open(&io, "ZZ9000.CFG");
    if (st != FWUP_OK) return st;

    st = (UWORD)fwup_write_chunk(&io, text, len);
    if (st != FWUP_OK) {
        fwup_abort(&io);
        return st;
    }

    st = (UWORD)fwup_close(&io);
    if (st != FWUP_OK) fwup_abort(&io);
    return st;
}
