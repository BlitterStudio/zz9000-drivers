/*
 * Host round-trip checks for the ZZ9000.CFG editor model.
 *
 * ZZTop replaces the file wholesale with the keys it knows, so the generated
 * text must contain every key the firmware parses and every value must
 * survive a generate->parse cycle unchanged. tools/check-cfg-keys.sh keeps
 * the key *set* honest across both repos; this keeps the parse and render
 * behaviour honest.
 *
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "zzcfg_amiga.h"
#include "fwup_client.h"

extern char fwup_test_saved_text[];
extern uint16_t fwup_test_saved_len;

static int failures;

static void check(int cond, const char *what)
{
    if (!cond) { printf("FAIL: %s\n", what); failures++; }
}

/* Register-script seam for zzcfg_read_raw(). Firmware services Zorro
 * writes asynchronously: a reset command is not acknowledged until a
 * later status read. A read command issued before that acknowledgement
 * is deliberately ignored, reproducing the stale-OK hardware race. */
static UWORD raw_status;
static UWORD raw_len;
static int raw_reset_pending;
static int raw_read_pending;
static int raw_started_before_reset;
static char raw_buffer[64];
static const char *raw_next_text;
static UWORD query_key;
#define QUERY_KEYS 64
static UWORD query_values[QUERY_KEYS];
static UWORD query_present[QUERY_KEYS];

static void query_reset(void)
{
    memset(query_values, 0, sizeof(query_values));
    memset(query_present, 0, sizeof(query_present));
    query_key = 0;
}


static void raw_io_reset(const char *old_text, const char *next_text)
{
    size_t n = strlen(old_text);

    memset(raw_buffer, 0, sizeof(raw_buffer));
    memcpy(raw_buffer, old_text, n);
    raw_status = ZZ_CFG_FILE_OK;
    raw_len = (UWORD)n;
    raw_reset_pending = 0;
    raw_read_pending = 0;
    raw_started_before_reset = 0;
    raw_next_text = next_text;
}

UWORD zzcfg_test_reg_read(ULONG board, ULONG offset)
{
    (void)board;
    if (offset == ZZ_REG_CONFIG_KEY)
        return query_key < QUERY_KEYS ? query_values[query_key] : 0;
    if (offset == ZZ_REG_CONFIG_PRESENT)
        return query_key < QUERY_KEYS ? query_present[query_key] : 0;
    if (offset == ZZ_REG_CONFIG_FILE) {
        if (raw_reset_pending) {
            raw_reset_pending = 0;
            raw_status = ZZ_CFG_FILE_IDLE;
        } else if (raw_read_pending) {
            size_t n = strlen(raw_next_text);

            memset(raw_buffer, 0, sizeof(raw_buffer));
            memcpy(raw_buffer, raw_next_text, n);
            raw_len = (UWORD)n;
            raw_status = ZZ_CFG_FILE_OK;
            raw_read_pending = 0;
        }
        return raw_status;
    }
    if (offset == ZZ_REG_CONFIG_FILE_LEN)
        return raw_len;
    return 0;
}

void zzcfg_test_reg_write(ULONG board, ULONG offset, UWORD value)
{
    (void)board;
    if (offset == ZZ_REG_CONFIG_KEY) {
        query_key = value;
        return;
    }
    if (offset != ZZ_REG_CONFIG_FILE)
        return;
    if (value == 0) {
        raw_reset_pending = 1;
    } else if (value == 1) {
        if (raw_reset_pending)
            raw_started_before_reset = 1;
        else
            raw_read_pending = 1;
    }
}

UBYTE zzcfg_test_buffer_read(ULONG board, UWORD offset)
{
    (void)board;
    return (UBYTE)raw_buffer[offset];
}

/* Every canonical key ZZTop writes with the firmware profile capability. */
static const char *firmware_keys[] = {
    "videocap_profile", "videocap_sample", "videocap_crop_h",
    "videocap_crop_v", "videocap_phase", "videocap_c28_phase",
    "videocap_width", "videocap_height",
    "scanline_mode", "scanline_parity", "gamma", "int2", "mac",
    "offscreen_bitmaps", "video_overlay", "hdmi_audio", "rasterix_clock",
    "cpu_clock", "cpu_overclock", "zorro3_write", "hdf", NULL
};

static void test_capture_phase_preservation(void)
{
    static const char *valid[] = { "-896", "895", "0", "-1" };
    static const char *invalid[] = {
        "896", "-897", "65536", "-65536", "99999999999999999999",
        "--8", "+8", "-", "eight", "1.5", "0x20"
    };
    struct zzcfg_values staged, reloaded;
    char input[128], expected[64], text[ZZCFG_MAX_SIZE];
    UWORD len;
    unsigned i;

    check(ZZ_CFG_KEY_VIDEOCAP_PHASE == 17 && ZZ_CFG_KEY_VIDEOCAP_C28_PHASE == 18,
        "clock-specific phase query ABI slots remain stable");
    for (i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        snprintf(input, sizeof(input),
            "videocap_phase = -255\nVIDEOCAP_C28_PHASE = %s # phase\n", valid[i]);
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        /* Both GUI saves retain the loaded model while changing their
         * section. Neither window has a sampling-phase gadget. */
        staged.int2 = 1;
        staged.videocap_profile_present = 1;
        staged.videocap_profile = ZZCFG_VCAP_FILTERED_60;
        check(zzcfg_save(0, &staged) == FWUP_OK, "phase values save");
        snprintf(expected, sizeof(expected), "\nvideocap_c28_phase = %s\n", valid[i]);
        check(strstr(fwup_test_saved_text, expected) != NULL,
            "C28 phase survives general/scandoubler model save");
        check(strstr(fwup_test_saved_text, "\nvideocap_phase = -255\n") != NULL,
            "legacy phase survives alongside C28 phase");
        memset(&reloaded, 0, sizeof(reloaded));
        zzcfg_parse_text(fwup_test_saved_text, fwup_test_saved_len, &reloaded);
        len = zzcfg_generate(&reloaded, text, sizeof(text));
        check(len > 0 && strstr(text, expected) != NULL,
            "C28 phase survives save and reload round trip");
    }
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        snprintf(input, sizeof(input), "videocap_c28_phase = %s\n", invalid[i]);
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        len = zzcfg_generate(&staged, text, sizeof(text));
        check(len > 0 && strstr(text, "\nvideocap_c28_phase = ") == NULL,
            "invalid C28 phase remains inactive");
        staged.videocap_c28_phase = -64;
        staged.videocap_c28_phase_present = 1;
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        check(staged.videocap_c28_phase == -64 && staged.videocap_c28_phase_present,
            "invalid later C28 phase preserves previous valid calibration");
    }
    memset(&staged, 0, sizeof(staged));
    snprintf(input, sizeof(input), "videocap_phase = 255\n");
    zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && strstr(text, "\nvideocap_phase = 255\n") != NULL &&
        strstr(text, "\nvideocap_c28_phase = ") == NULL,
        "legacy phase does not activate a C28 calibration");
    snprintf(input, sizeof(input), "videocap_phase = -256\nvideocap_phase = 256\n");
    zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
    check(staged.videocap_phase == 255 && staged.videocap_phase_present,
        "legacy phase range stays -255..255");
    memset(&staged, 0, sizeof(staged));
    snprintf(input, sizeof(input), "videocap_c28_phase = 0\n");
    zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && strstr(text, "\nvideocap_c28_phase = 0\n") != NULL &&
        strstr(text, "\nvideocap_phase = ") == NULL,
        "explicit C28 zero does not activate a legacy calibration");
}

static void defaults(struct zzcfg_values *v)
{
    memset(v, 0, sizeof(*v));
    v->videocap_profile = ZZCFG_VCAP_FULL_60;
    v->videocap_profile_present = 1;
    v->videocap_sample_present = 1;
    v->scanline_mode_present = 1;
    v->scanline_parity_present = 1;
    v->use_videocap_profile_key = 1;
    v->videocap_crop_h = ZZCFG_VIDEOCAP_CROP_H_COMPAT;
    v->videocap_crop_v = ZZCFG_VIDEOCAP_CROP_V_COMPAT;
    v->offscreen_bitmaps = 1;
    v->video_overlay = 1;
    v->hdmi_audio_present = 1;
    v->rasterix_clock_present = 1;
    v->cpu_clock = ZZ_CPU_CLOCK_PERFORMANCE;
    v->cpu_clock_present = 1;
    v->cpu_overclock = 767;
    v->cpu_overclock_present = 1;
    v->zorro3_write_present = 1;
}

static int has_exact_line(const char *text, const char *line)
{
    const char *p = text;
    size_t len = strlen(line);

    while ((p = strstr(p, line)) != NULL) {
        if ((p == text || p[-1] == '\n') && p[len] == '\n') return 1;
        p += len;
    }
    return 0;
}

static void check_crop_render(const char *text, const char *axis,
    unsigned value, int present, const char *what)
{
    char active[64];
    char inactive[64];

    snprintf(active, sizeof(active), "videocap_crop_%s = %u", axis, value);
    snprintf(inactive, sizeof(inactive), "#videocap_crop_%s = %u", axis, value);
    check(has_exact_line(text, present ? active : inactive), what);
}

static void test_native_key_presence(void)
{
    struct zzcfg_values staged, boot;
    const char *sparse =
        "int2 = on\n"
        "#scanline_mode = 0\n"
        "#scanline_parity = 0\n"
        "videocap_profile = unknown\n"
        "videocap_sample = sideways\n";

    memset(&staged, 0, sizeof(staged));
    staged.use_videocap_profile_key = 1;
    staged.videocap_profile = ZZCFG_VCAP_FULL_60;
    staged.videocap_sample = 2;
    staged.scanline_mode = 2;
    staged.scanline_parity = 1;
    zzcfg_parse_text(sparse, (UWORD)strlen(sparse), &staged);
    check(zzcfg_save(0, &staged) == FWUP_OK,
          "general save accepts a file without native keys");
    memset(&boot, 0, sizeof(boot));
    boot.videocap_profile = ZZCFG_VCAP_FILTERED_60;
    zzcfg_parse_text(fwup_test_saved_text, fwup_test_saved_len, &boot);
    check(boot.videocap_profile == ZZCFG_VCAP_FILTERED_60 &&
          boot.videocap_sample == 0 && boot.scanline_mode == 0 &&
          boot.scanline_parity == 0 && boot.int2 == 1,
          "general save cannot activate absent native defaults or live scanlines");

    sparse = "scanline_mode = 3\n";
    zzcfg_parse_text(sparse, (UWORD)strlen(sparse), &staged);
    check(zzcfg_save(0, &staged) == FWUP_OK,
          "partial native configuration saves");
    memset(&boot, 0, sizeof(boot));
    boot.videocap_profile = ZZCFG_VCAP_FILTERED_60;
    zzcfg_parse_text(fwup_test_saved_text, fwup_test_saved_len, &boot);
    check(boot.scanline_mode == 3 && boot.scanline_parity == 0 &&
          boot.videocap_profile == ZZCFG_VCAP_FILTERED_60 &&
          boot.videocap_sample == 0,
          "one explicit native key does not activate its absent siblings");

    sparse = "videocap_shres = full\nvideocap_sample = average\n"
             "scanline_mode = 0\nscanline_parity = 0\n";
    zzcfg_parse_text(sparse, (UWORD)strlen(sparse), &staged);
    check(zzcfg_save(0, &staged) == FWUP_OK,
          "legacy profile and explicit zero settings save");
    memset(&boot, 0, sizeof(boot));
    boot.videocap_profile = ZZCFG_VCAP_FILTERED_60;
    boot.videocap_sample = 2;
    boot.scanline_mode = 3;
    boot.scanline_parity = 1;
    zzcfg_parse_text(fwup_test_saved_text, fwup_test_saved_len, &boot);
    check(boot.videocap_profile == ZZCFG_VCAP_FULL_60 &&
          boot.videocap_sample == 0 && boot.scanline_mode == 0 &&
          boot.scanline_parity == 0,
          "explicit legacy profile and zero values remain active");
}

/* The firmware answers keys 42 to 44 with the build id as three 16-bit
 * words, high word first, and key 45 with the changed-tree flag. */
static void set_build_id(UWORD hi, UWORD mid, UWORD lo)
{
    query_reset();
    query_values[42] = hi;
    query_values[43] = mid;
    query_values[44] = lo;
    query_present[42] = query_present[43] = query_present[44] = 1;
}

static void test_scroll_profile(void)
{
    query_reset();
    check(!zzcfg_burst_scroll(0), "no profile or id uses legacy timing");
    query_present[46] = query_values[46] = 1;
    check(zzcfg_burst_scroll(0), "burst profile works without a build id");
    set_build_id(0xfbe5, 0xde76, 0x300d);
    query_present[45] = 1;
    check(zzcfg_burst_scroll(0), "clean accelerated PR build");
    set_build_id(0xf8e5, 0x9b0a, 0x3a81);
    query_present[45] = 1;
    check(zzcfg_burst_scroll(0), "clean accelerated merge build");
    query_values[45] = 1;
    check(!zzcfg_burst_scroll(0), "modified build without profile");
    query_values[45] = 0;
    query_present[43] = 0;
    check(!zzcfg_burst_scroll(0), "incomplete build id");
    query_present[43] = query_present[46] = 1;
    query_values[46] = 2;
    check(!zzcfg_burst_scroll(0), "explicit unknown profile overrides build id");
    query_present[46] = 0;
    query_values[44]++;
    check(!zzcfg_burst_scroll(0), "build ids are not ordered versions");
}

static void test_build_id(void)
{
    char text[ZZ_CFG_BUILD_ID_TEXT_SIZE + 4];
    int key;

    set_build_id(0xe584, 0x154b, 0xa767);
    memset(text, '#', sizeof(text));
    check(zzcfg_build_id_text(0, text) == 1 &&
          strcmp(text, "e584154ba767") == 0,
          "three present words give the 12-digit build id");

    set_build_id(0x0012, 0x0a00, 0x000f);
    check(zzcfg_build_id_text(0, text) == 1 &&
          strcmp(text, "00120a00000f") == 0,
          "build id words keep their leading zeros, in lowercase");

    for (key = 42; key <= 44; key++) {
        set_build_id(0xe584, 0x154b, 0xa767);
        query_present[key] = 0;
        memset(text, '#', sizeof(text));
        check(zzcfg_build_id_text(0, text) == 0 && text[0] == '\0',
              "one absent word means no build id");
    }

    set_build_id(0xe584, 0x154b, 0xa767);
    query_values[45] = 1;
    query_present[45] = 1;
    memset(text, '#', sizeof(text));
    check(zzcfg_build_id_text(0, text) == 1 &&
          strcmp(text, "e584154ba767 (modified)") == 0,
          "a changed-tree build carries the (modified) suffix");
    check(text[ZZ_CFG_BUILD_ID_TEXT_SIZE] == '#',
          "the longest build id text fits the documented buffer");

    query_values[45] = 0;
    check(zzcfg_build_id_text(0, text) == 1 &&
          strcmp(text, "e584154ba767") == 0,
          "a clean-tree build has no suffix");
    query_values[45] = 1;
    query_present[45] = 0;
    check(zzcfg_build_id_text(0, text) == 1 &&
          strcmp(text, "e584154ba767") == 0,
          "an absent changed-tree flag adds no suffix");

    /* Firmware without the keys answers value 0, present 0 for each. */
    query_reset();
    memset(text, '#', sizeof(text));
    check(zzcfg_build_id_text(0, text) == 0 && text[0] == '\0',
          "firmware without the keys reports no build id");
    query_values[45] = 1;
    query_present[45] = 1;
    check(zzcfg_build_id_text(0, text) == 0 && text[0] == '\0',
          "the changed-tree flag alone is no build id");
}

static void test_gamma(void)
{
    static const char *bad[] = {
        "0.10", "5.01", "6", "1.805", "1.", "1..8", "high", "1.8x"
    };
    struct zzcfg_values staged, reloaded;
    char text[ZZCFG_MAX_SIZE], input[64];
    UWORD len;
    unsigned i;

    /* gamma = 1.8 parses to 180 and renders with two decimals */
    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("gamma = 1.8\n",
        (UWORD)strlen("gamma = 1.8\n"), &staged);
    check(staged.gamma_present && staged.gamma == 180,
          "gamma 1.8 parses to 180 hundredths");
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && has_exact_line(text, "gamma = 1.80"),
          "gamma renders with two decimals");
    memset(&reloaded, 0, sizeof(reloaded));
    zzcfg_parse_text(text, len, &reloaded);
    check(reloaded.gamma_present && reloaded.gamma == 180,
          "gamma survives a generate->parse round trip");

    /* absent stays commented out as the identity, never activated */
    memset(&staged, 0, sizeof(staged));
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && has_exact_line(text, "#gamma = 1.00"),
          "absent gamma saves as the commented identity");
    memset(&reloaded, 0, sizeof(reloaded));
    zzcfg_parse_text(text, len, &reloaded);
    check(!reloaded.gamma_present,
          "a commented gamma line does not activate the key");

    /* malformed or out-of-range values leave the key absent, so a
     * later save drops the bad line instead of inventing a value */
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        snprintf(input, sizeof(input), "gamma = %s\n", bad[i]);
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        check(!staged.gamma_present,
              "invalid gamma value leaves the key absent");
    }
}

static void test_rasterix_clock(void)
{
    static const char *bad[] = { "off", "auto2", "1", "always" };
    struct zzcfg_values staged;
    char text[ZZCFG_MAX_SIZE], input[64];
    UWORD len;
    unsigned i;

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("RasterIX_Clock = ON\n",
        (UWORD)strlen("RasterIX_Clock = ON\n"), &staged);
    check(staged.rasterix_clock_present && staged.rasterix_clock == 1,
          "rasterix_clock = on is read case-insensitively");
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && has_exact_line(text, "rasterix_clock = on"),
          "always on survives a rewrite");

    staged.rasterix_clock = 0;
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && has_exact_line(text, "rasterix_clock = auto"),
          "an explicit auto is written");

    memset(&staged, 0, sizeof(staged));
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && strstr(text, "rasterix_clock") == NULL,
          "an absent rasterix_clock stays absent");

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        snprintf(input, sizeof(input), "rasterix_clock = %s\n", bad[i]);
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        check(!staged.rasterix_clock_present,
              "an unknown rasterix_clock value leaves the key absent");
    }

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("rasterix_clock = on\nrasterix_clock = sometimes\n",
        (UWORD)strlen("rasterix_clock = on\nrasterix_clock = sometimes\n"),
        &staged);
    check(staged.rasterix_clock_present && staged.rasterix_clock == 1,
          "a later bad line does not undo a valid one");
}

static void test_hdmi_audio(void)
{
    static const struct {
        const char *input;
        UWORD value;
        const char *line;
    } good[] = {
        { "hdmi_audio = on\n", 1, "hdmi_audio = on" },
        { "HDMI_Audio = ON # comment\r\n", 1, "hdmi_audio = on" },
        { "hdmi_audio = 1\n", 1, "hdmi_audio = on" },
        { "hdmi_audio = Off\n", 0, "hdmi_audio = off" },
        { "hdmi_audio = 0\n", 0, "hdmi_audio = off" }
    };
    static const char *bad[] = {
        "hdmi_audio = yes\n", "hdmi_audio = 2\n", "hdmi_audio = onx\n",
        "hdmi_audio = on off\n", "hdmi_audio =\n", "hdmi_audio on\n",
        "hdmi_audiox = on\n"
    };
    const char *last_valid =
        "hdmi_audio = on\nhdmi_audio = off\nhdmi_audio = maybe\n";
    struct zzcfg_values staged, reloaded;
    char text[ZZCFG_MAX_SIZE];
    UWORD len;
    unsigned i;

    check(ZZ_CFG_KEY_HDMI_AUDIO == 51, "hdmi_audio query key is stable");
    for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        staged.hdmi_audio = (UWORD)!good[i].value;
        zzcfg_parse_text(good[i].input, (UWORD)strlen(good[i].input),
            &staged);
        check(staged.hdmi_audio_present &&
              staged.hdmi_audio == good[i].value,
              "hdmi_audio value is read");
        /* An unrelated save keeps the explicit choice. */
        staged.int2 = 1;
        check(zzcfg_save(0, &staged) == FWUP_OK, "hdmi_audio save");
        check(has_exact_line(fwup_test_saved_text, good[i].line),
              "hdmi_audio is written in canonical form");
        memset(&reloaded, 0, sizeof(reloaded));
        zzcfg_parse_text(fwup_test_saved_text, fwup_test_saved_len,
            &reloaded);
        check(reloaded.hdmi_audio_present &&
              reloaded.hdmi_audio == good[i].value,
              "hdmi_audio survives a round trip");
    }

    memset(&staged, 0, sizeof(staged));
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && strstr(text, "hdmi_audio") == NULL,
          "an absent hdmi_audio stays absent");

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        zzcfg_parse_text(bad[i], (UWORD)strlen(bad[i]), &staged);
        check(!staged.hdmi_audio_present && !staged.hdmi_audio,
              "an invalid hdmi_audio line leaves the key absent");
    }

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text(last_valid, (UWORD)strlen(last_valid), &staged);
    check(staged.hdmi_audio_present && staged.hdmi_audio == 0,
          "the last valid hdmi_audio line wins");
}

static void test_cpu_clock(void)
{
    static const struct {
        const char *input;
        UWORD policy;
        const char *line;
    } good[] = {
        { "cpu_clock = auto\n", ZZ_CPU_CLOCK_AUTO, "cpu_clock = auto" },
        { "CPU_Clock = Performance\n", ZZ_CPU_CLOCK_PERFORMANCE,
          "cpu_clock = performance" },
        { "cpu_clock = powersave\n", ZZ_CPU_CLOCK_POWERSAVE,
          "cpu_clock = powersave" }
    };
    static const char *bad[] = { "on", "1", "power_save", "performance2" };
    const char *later_bad = "cpu_clock = powersave\ncpu_clock = turbo\n";
    struct zzcfg_values staged, reloaded;
    char text[ZZCFG_MAX_SIZE], input[64];
    UWORD len;
    unsigned i;

    for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        zzcfg_parse_text(good[i].input, (UWORD)strlen(good[i].input), &staged);
        check(staged.cpu_clock_present && staged.cpu_clock == good[i].policy,
              "cpu_clock policy is read");
        len = zzcfg_generate(&staged, text, sizeof(text));
        check(len > 0 && has_exact_line(text, good[i].line),
              "cpu_clock is written in canonical form");
        memset(&reloaded, 0, sizeof(reloaded));
        zzcfg_parse_text(text, len, &reloaded);
        check(reloaded.cpu_clock_present &&
              reloaded.cpu_clock == good[i].policy,
              "cpu_clock survives a round trip");
    }

    memset(&staged, 0, sizeof(staged));
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && strstr(text, "cpu_clock") == NULL,
          "an absent cpu_clock stays absent");

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        snprintf(input, sizeof(input), "cpu_clock = %s\n", bad[i]);
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        check(!staged.cpu_clock_present,
              "an unknown cpu_clock value leaves the key absent");
    }

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text(later_bad, (UWORD)strlen(later_bad), &staged);
    check(staged.cpu_clock_present &&
          staged.cpu_clock == ZZ_CPU_CLOCK_POWERSAVE,
          "a later bad cpu_clock line does not undo a valid one");
}

/* cpu_overclock: a clock in MHz, kept as written; the firmware rounds it
 * to its PLL steps, and the step helpers here use the same rounding. */
static void test_cpu_overclock(void)
{
    static const struct {
        const char *input;
        UWORD mhz;
        const char *line;
    } good[] = {
        { "cpu_overclock = 667\n", 667, "cpu_overclock = 667" },
        { "CPU_Overclock = 767\n", 767, "cpu_overclock = 767" },
        { "cpu_overclock = 790\n", 790, "cpu_overclock = 790" },
        { "cpu_overclock = 1100\n", 1100, "cpu_overclock = 1100" }
    };
    static const char *bad[] = { "666", "1101", "fast", "-800", "800MHz", "70000" };
    static const struct { UWORD mhz, step; } steps[] = {
        { 0, 0 }, { 667, 0 }, { 674, 0 }, { 675, 1 }, { 683, 1 }, { 691, 1 }, { 692, 2 },
        { 700, 2 }, { 767, 6 }, { 790, 7 }, { 800, 8 }, { 1000, 20 },
        { 1100, 26 }, { 1108, 26 }, { 2000, 26 }, { 65535, 26 }
    };
    const char *later_bad = "cpu_overclock = 900\ncpu_overclock = 5000\n";
    struct zzcfg_values staged, reloaded;
    char text[ZZCFG_MAX_SIZE], input[64];
    UWORD len;
    unsigned i;

    for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        zzcfg_parse_text(good[i].input, (UWORD)strlen(good[i].input), &staged);
        check(staged.cpu_overclock_present &&
              staged.cpu_overclock == good[i].mhz,
              "cpu_overclock is read");
        len = zzcfg_generate(&staged, text, sizeof(text));
        check(len > 0 && has_exact_line(text, good[i].line),
              "cpu_overclock is written in canonical form");
        memset(&reloaded, 0, sizeof(reloaded));
        zzcfg_parse_text(text, len, &reloaded);
        check(reloaded.cpu_overclock_present &&
              reloaded.cpu_overclock == good[i].mhz,
              "cpu_overclock survives a round trip");
    }

    memset(&staged, 0, sizeof(staged));
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && strstr(text, "cpu_overclock") == NULL,
          "an absent cpu_overclock stays absent");

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        snprintf(input, sizeof(input), "cpu_overclock = %s\n", bad[i]);
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        check(!staged.cpu_overclock_present,
              "a cpu_overclock value out of range leaves the key absent");
    }

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text(later_bad, (UWORD)strlen(later_bad), &staged);
    check(staged.cpu_overclock_present && staged.cpu_overclock == 900,
          "a later bad cpu_overclock line does not undo a valid one");

    /* 27 steps of 50/3 MHz from 667 to 1100. */
    check(zzcfg_cpu_overclock_mhz(0) == 667 &&
          zzcfg_cpu_overclock_mhz(1) == 683 &&
          zzcfg_cpu_overclock_mhz(6) == 767 &&
          zzcfg_cpu_overclock_mhz(8) == 800 &&
          zzcfg_cpu_overclock_mhz(20) == 1000 &&
          zzcfg_cpu_overclock_mhz(26) == 1100 &&
          zzcfg_cpu_overclock_mhz(200) == 1100,
          "cpu_overclock steps are the firmware's PLL clocks");
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
        check(zzcfg_cpu_overclock_step(steps[i].mhz) == steps[i].step,
              "a clock maps to the step the firmware rounds it to");
    for (i = 0; i <= ZZCFG_CPU_OVERCLOCK_STEPS; i++)
        check(zzcfg_cpu_overclock_step(zzcfg_cpu_overclock_mhz((UWORD)i)) == i,
              "every step maps back to itself");
}

static void test_zorro3_write(void)
{
    static const struct {
        const char *input;
        UWORD path;
        const char *line;
    } good[] = {
        { "zorro3_write = fast\n", ZZ_Z3_WRITE_FAST, "zorro3_write = fast" },
        { "Zorro3_Write = SAFE\n", ZZ_Z3_WRITE_SAFE, "zorro3_write = safe" },
        { "zorro3_write = Fastest\n", ZZ_Z3_WRITE_FASTEST,
          "zorro3_write = fastest" }
    };
    static const char *bad[] = { "on", "1", "0", "3", "safer", "faster",
        "fast now", "fastest now" };
    const char *later_bad = "zorro3_write = fast\nzorro3_write = slow\n";
    const char *earlier_bad = "zorro3_write = slow\nzorro3_write = fast\n";
    struct zzcfg_values staged, reloaded;
    char text[ZZCFG_MAX_SIZE], input[64];
    UWORD len;
    unsigned i;

    for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        zzcfg_parse_text(good[i].input, (UWORD)strlen(good[i].input), &staged);
        check(staged.zorro3_write_present &&
              staged.zorro3_write == good[i].path,
              "zorro3_write path is read");
        len = zzcfg_generate(&staged, text, sizeof(text));
        check(len > 0 && has_exact_line(text, good[i].line),
              "zorro3_write is written in canonical form");
        memset(&reloaded, 0, sizeof(reloaded));
        zzcfg_parse_text(text, len, &reloaded);
        check(reloaded.zorro3_write_present &&
              reloaded.zorro3_write == good[i].path,
              "zorro3_write survives a round trip");
    }

    memset(&staged, 0, sizeof(staged));
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0 && strstr(text, "zorro3_write") == NULL,
          "an absent zorro3_write stays absent");

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(&staged, 0, sizeof(staged));
        snprintf(input, sizeof(input), "zorro3_write = %s\n", bad[i]);
        zzcfg_parse_text(input, (UWORD)strlen(input), &staged);
        check(staged.zorro3_write_present &&
              staged.zorro3_write == ZZ_Z3_WRITE_SAFE,
              "a zorro3_write value the firmware cannot use reads as Safe");
        len = zzcfg_generate(&staged, text, sizeof(text));
        check(len > 0 && has_exact_line(text, "zorro3_write = safe"),
              "and is written back as Safe");
    }

    /* the firmware stays on Safe wherever the bad line stands */
    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text(later_bad, (UWORD)strlen(later_bad), &staged);
    check(staged.zorro3_write_present &&
          staged.zorro3_write == ZZ_Z3_WRITE_SAFE,
          "a bad zorro3_write line after fast reads as Safe");
    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text(earlier_bad, (UWORD)strlen(earlier_bad), &staged);
    check(staged.zorro3_write_present &&
          staged.zorro3_write == ZZ_Z3_WRITE_SAFE,
          "a bad zorro3_write line before fast reads as Safe");
}

/* Issue #131: the Settings HDF field shows what firmware boots, and
 * clearing it must save an explicit disable, not the commented default
 * that firmware still boots from. */
static void test_hdf_gadget_off(void)
{
    struct zzcfg_values v;
    char text[ZZCFG_MAX_SIZE];
    const char *absent = "#hdf = zz9000.hdf\n";

    defaults(&v);
    zzcfg_parse_text(absent, (UWORD)strlen(absent), &v);
    check(strcmp(zzcfg_hdf_gadget_text(v.hdf), "zz9000.hdf") == 0,
          "absent hdf shows the default image firmware boots");
    zzcfg_hdf_from_gadget(v.hdf, sizeof(v.hdf), "ZZ9000.HDF");
    check(zzcfg_generate(&v, text, sizeof(text)) > 0 &&
          strstr(text, "\n#hdf = zz9000.hdf\n") != NULL,
          "untouched default keeps hdf absent");

    zzcfg_hdf_from_gadget(v.hdf, sizeof(v.hdf), "");
    check(zzcfg_generate(&v, text, sizeof(text)) > 0 &&
          strstr(text, "\nhdf = off\n") != NULL,
          "cleared hdf field saves hdf = off");
    defaults(&v);
    zzcfg_parse_text(text, (UWORD)strlen(text), &v);
    check(zzcfg_hdf_gadget_text(v.hdf)[0] == '\0',
          "hdf = off reloads as an empty field");

    zzcfg_hdf_from_gadget(v.hdf, sizeof(v.hdf), "zz9000.hdf");
    check(zzcfg_generate(&v, text, sizeof(text)) > 0 &&
          strstr(text, "\nhdf = zz9000.hdf\n") != NULL,
          "re-enabling the default after off writes it explicitly");

    defaults(&v);
    zzcfg_parse_text("HDF = OFF\n", 10, &v);
    check(zzcfg_hdf_gadget_text(v.hdf)[0] == '\0',
          "hdf off is case-insensitive like the firmware");
}

static void test_fast_ram_status(void)
{
    UWORD value = 0, outcome = 0;

    check(ZZ_CFG_KEY_FAST_RAM == 19 &&
          ZZ_CFG_KEY_FAST_RAM_OUTCOME == 20,
          "Fast RAM query ABI slots remain stable");

    query_reset();
    query_values[ZZ_CFG_KEY_FAST_RAM] = 1;
    query_present[ZZ_CFG_KEY_FAST_RAM] = 1;
    query_values[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = ZZ_CFG_FAST_RAM_OUTCOME_ENABLED;
    query_present[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = 1;
    check(zzcfg_fast_ram_get(0, &value) && value == 1,
          "Fast RAM saved preference is queried from key 19");
    check(zzcfg_fast_ram_effective_state(0, &outcome) ==
          ZZCFG_FAST_RAM_ENABLED &&
          outcome == ZZ_CFG_FAST_RAM_OUTCOME_ENABLED,
          "Fast RAM enabled state is distinct");

    query_values[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = ZZ_CFG_FAST_RAM_OUTCOME_BAK_ON;
    check(zzcfg_fast_ram_effective_state(0, &outcome) ==
          ZZCFG_FAST_RAM_ENABLED &&
          outcome == ZZ_CFG_FAST_RAM_OUTCOME_BAK_ON,
          "Fast RAM backup recovery remains enabled");

    query_values[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = ZZ_CFG_FAST_RAM_OUTCOME_TIMEOUT;
    check(zzcfg_fast_ram_effective_state(0, &outcome) ==
          ZZCFG_FAST_RAM_WITHHELD &&
          outcome == ZZ_CFG_FAST_RAM_OUTCOME_TIMEOUT,
          "configured Fast RAM withheld by boot gate is distinct");

    query_present[ZZ_CFG_KEY_FAST_RAM] = 0;
    query_values[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = ZZ_CFG_FAST_RAM_OUTCOME_OFF;
    check(zzcfg_fast_ram_effective_state(0, &outcome) ==
          ZZCFG_FAST_RAM_DISABLED &&
          outcome == ZZ_CFG_FAST_RAM_OUTCOME_OFF,
          "Fast RAM off outcome is disabled without a saved key");

    query_present[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = 0;
    check(zzcfg_fast_ram_effective_state(0, &outcome) ==
          ZZCFG_FAST_RAM_UNAVAILABLE,
          "old firmware without Fast RAM outcome disables the setting");

    {
        struct zzcfg_values staged;

        defaults(&staged);
        staged.fast_ram = 1;
        staged.fast_ram_present = 1;
        zzcfg_fast_ram_invalidate_withheld(&staged,
            ZZ_CFG_FAST_RAM_OUTCOME_INVALID);
        check(staged.fast_ram_invalid && !staged.fast_ram_present &&
              !staged.fast_ram,
              "invalid Fast RAM outcome remains fail-closed on shared save");

        defaults(&staged);
        staged.fast_ram = 1;
        staged.fast_ram_present = 1;
        zzcfg_fast_ram_invalidate_withheld(&staged,
            ZZ_CFG_FAST_RAM_OUTCOME_TRUNCATED);
        check(staged.fast_ram_invalid && !staged.fast_ram_present &&
              !staged.fast_ram,
              "truncated Fast RAM outcome remains fail-closed on shared save");

        defaults(&staged);
        staged.fast_ram = 1;
        staged.fast_ram_present = 1;
        zzcfg_fast_ram_invalidate_withheld(&staged,
            ZZ_CFG_FAST_RAM_OUTCOME_TIMEOUT);
        check(!staged.fast_ram_invalid && staged.fast_ram_present &&
              staged.fast_ram,
              "non-corrupt Fast RAM outcome keeps staged preference");
    }
}

static void test_videocap_geometry(void)
{
    struct zzcfg_values staged, reloaded, a, b;
    char text[ZZCFG_MAX_SIZE];
    UWORD len, n;
    int i;

    check(ZZ_CONFIG_KEY_VIDEOCAP_WIDTH == 26 &&
          ZZ_CONFIG_KEY_VIDEOCAP_HEIGHT == 27,
          "videocap geometry query ABI slots remain stable");
    check(ZZ_CFG_KEY_VIDEOCAP_WIDTH == 26 &&
          ZZ_CFG_KEY_VIDEOCAP_HEIGHT == 27,
          "videocap geometry CFG query aliases match firmware");

    /* Valid parse of both keys */
    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_width = 640\nvideocap_height = 480\n", 44, &staged);
    check(staged.videocap_width_present && staged.videocap_width == 640,
          "videocap_width parses valid 16-aligned value");
    check(staged.videocap_height_present && staged.videocap_height == 480,
          "videocap_height parses valid height value");

    /* Boundary valid values: 256..1280 (16-aligned) and 100..1024 */
    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_width = 256\nvideocap_height = 100\n", 44, &staged);
    check(staged.videocap_width_present && staged.videocap_width == 256,
          "videocap_width parses minimum valid value (256)");
    check(staged.videocap_height_present && staged.videocap_height == 100,
          "videocap_height parses minimum valid value (100)");

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_width = 1280\nvideocap_height = 1024\n", 46, &staged);
    check(staged.videocap_width_present && staged.videocap_width == 1280,
          "videocap_width parses maximum valid value (1280)");
    check(staged.videocap_height_present && staged.videocap_height == 1024,
          "videocap_height parses maximum valid value (1024)");

    /* Rejection of videocap_width = 648 (unaligned), = 240, = 1296 */
    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_width = 648\n", 21, &staged);
    check(!staged.videocap_width_present,
          "videocap_width rejects unaligned value (648)");

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_width = 240\n", 21, &staged);
    check(!staged.videocap_width_present,
          "videocap_width rejects below-minimum value (240)");

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_width = 1296\n", 22, &staged);
    check(!staged.videocap_width_present,
          "videocap_width rejects above-maximum value (1296)");

    /* Rejection of videocap_height = 99, = 1025 */
    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_height = 99\n", 21, &staged);
    check(!staged.videocap_height_present,
          "videocap_height rejects below-minimum value (99)");

    memset(&staged, 0, sizeof(staged));
    zzcfg_parse_text("videocap_height = 1025\n", 23, &staged);
    check(!staged.videocap_height_present,
          "videocap_height rejects above-maximum value (1025)");

    /* Invalid later key preserves previous valid calibration */
    memset(&staged, 0, sizeof(staged));
    staged.videocap_width = 640;
    staged.videocap_width_present = 1;
    staged.videocap_height = 480;
    staged.videocap_height_present = 1;
    zzcfg_parse_text("videocap_width = 648\nvideocap_height = 99\n", 42, &staged);
    check(staged.videocap_width_present && staged.videocap_width == 640,
          "invalid width preserves previous valid value");
    check(staged.videocap_height_present && staged.videocap_height == 480,
          "invalid height preserves previous valid value");

    /* Generate round-trip preserves both values */
    defaults(&staged);
    staged.videocap_width = 800;
    staged.videocap_width_present = 1;
    staged.videocap_height = 600;
    staged.videocap_height_present = 1;
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0, "generate with geometry keys produced output");
    check(has_exact_line(text, "videocap_width = 800"),
          "videocap_width emitted as active line");
    check(has_exact_line(text, "videocap_height = 600"),
          "videocap_height emitted as active line");

    /* Order check: after videocap_c28_phase, before scanline_mode */
    {
        const char *pos_c28 = strstr(text, "videocap_c28_phase");
        const char *pos_w = strstr(text, "videocap_width = 800");
        const char *pos_h = strstr(text, "videocap_height = 600");
        const char *pos_scan = strstr(text, "scanline_mode");
        check(pos_c28 != NULL && pos_w != NULL && pos_h != NULL && pos_scan != NULL &&
              pos_c28 < pos_w && pos_w < pos_h && pos_h < pos_scan,
              "geometry keys emit after videocap_c28_phase and before scanline_mode");
    }

    memset(&reloaded, 0, sizeof(reloaded));
    zzcfg_parse_text(text, len, &reloaded);
    check(reloaded.videocap_width_present && reloaded.videocap_width == 800,
          "videocap_width round-trip preserved");
    check(reloaded.videocap_height_present && reloaded.videocap_height == 600,
          "videocap_height round-trip preserved");

    /* Absent keys emit commented out */
    defaults(&staged);
    staged.videocap_width = 0;
    staged.videocap_width_present = 0;
    staged.videocap_height = 0;
    staged.videocap_height_present = 0;
    len = zzcfg_generate(&staged, text, sizeof(text));
    check(len > 0, "generate with absent geometry produced output");
    check(has_exact_line(text, "#videocap_width = 0"),
          "absent videocap_width emitted commented out");
    check(has_exact_line(text, "#videocap_height = 0"),
          "absent videocap_height emitted commented out");

    /* A full generate with all eight audio scenes plus both geometry keys
     * still fits ZZCFG_MAX_SIZE */
    defaults(&b);
    b.use_videocap_profile_key = 0;
    b.videocap_crop_h = b.videocap_crop_v = 4095;
    b.videocap_crop_h_present = b.videocap_crop_v_present = 1;
    b.videocap_phase = -255;
    b.videocap_c28_phase = -896;
    b.videocap_phase_present = b.videocap_c28_phase_present = 1;
    b.videocap_width = 1280;
    b.videocap_width_present = 1;
    b.videocap_height = 1024;
    b.videocap_height_present = 1;
    strcpy(b.mac, "AA:BB:CC:DD:EE:FF");
    memset(b.hdf, 'h', ZZCFG_HDF_CHARS);
    b.hdf[ZZCFG_HDF_CHARS] = '\0';
    b.audio_active_present = 1;
    b.audio_baseline_present = 1;
    b.audio_ceiling_paula_present = 1;
    b.audio_ceiling_ax_present = 1;
    b.audio_active = 7u;
    b.audio_baseline = 65535u;
    b.audio_ceiling_paula = 4095u;
    b.audio_ceiling_ax = 4095u;
    for (i = 0; i < ZZCFG_AUDIO_SCENES; i++) {
        int f;

        b.audio_scene_mask[i] = 0xffffu;
        b.audio_scene_lpf[i] = 23900u - i;
        b.audio_scene_out[i] = 12900u - i;
        b.audio_scene_pan[i] = 100u - i;
        for (f = 0; f < 5; f++) b.audio_scene_eq[i][f] = 12900u - i - f;
        for (f = 0; f < ZZCFG_AUDIO_SCENE_NM_CHUNKS; f++)
            b.audio_scene_nm[i][f] = 0x7e7eu - i - f;
    }
    n = zzcfg_generate(&b, text, sizeof(text));
    check(n != 0 && n < ZZCFG_MAX_SIZE - 1 &&
          has_exact_line(text, "hdmi_audio = off"),
          "all settings, eight complete scenes and geometry keys fit ZZCFG_MAX_SIZE");
    check(zzcfg_save(0, &b) == FWUP_OK,
          "Settings save accepts eight populated audio scenes and geometry keys");
    defaults(&a);
    zzcfg_parse_text(fwup_test_saved_text, fwup_test_saved_len, &a);
    check(a.videocap_width_present && a.videocap_width == 1280,
          "full save preserves videocap_width");
    check(a.videocap_height_present && a.videocap_height == 1024,
          "full save preserves videocap_height");
}

int main(void)
{
    struct zzcfg_values a, b;
    char text[ZZCFG_MAX_SIZE];
    const char *mixed;
    UWORD n;
    int i;

    test_native_key_presence();
    test_build_id();
    test_scroll_profile();
    test_gamma();
    test_hdmi_audio();
    test_rasterix_clock();
    test_cpu_clock();
    test_cpu_overclock();
    test_zorro3_write();
    test_fast_ram_status();
    test_hdf_gadget_off();
    test_capture_phase_preservation();
    test_videocap_geometry();

    /* 1. every firmware key appears in generated output */
    defaults(&a);
    n = zzcfg_generate(&a, text, sizeof(text));
    check(n > 0, "generate produced output");
    for (i = 0; firmware_keys[i]; i++) {
        char needle[64];
        snprintf(needle, sizeof(needle), "%s = ", firmware_keys[i]);
        if (!strstr(text, needle)) {
            printf("FAIL: generated file is missing key '%s'\n",
                   firmware_keys[i]);
            failures++;
        }
    }

    /* 2. the removed key must NOT be written any more */
    check(strstr(text, "yuv_rect") == NULL, "yuv_rect is no longer emitted");

    /* Fast RAM is intentionally present-only: opening Settings must not
     * create a default-on key, because firmware fails closed when absent. */
    check(strstr(text, "fast_ram = ") == NULL,
          "unset Fast RAM is omitted from generated config");
    for (i = 0; i <= 1; i++) {
        defaults(&a);
        a.fast_ram = (UWORD)i;
        a.fast_ram_present = 1;
        n = zzcfg_generate(&a, text, sizeof(text));
        memset(&b, 0, sizeof(b));
        zzcfg_parse_text(text, n, &b);
        check(b.fast_ram_present && b.fast_ram == (UWORD)i,
              i ? "fast_ram=on round-trips" : "fast_ram=off round-trips");
    }

    /* Firmware poisons Fast RAM permanently for the boot when any spelling
     * is malformed. A Settings save must preserve that fail-closed result,
     * not clean a hand-edited bad line into an enabled preference. */
    defaults(&a);
    zzcfg_parse_text("fast_ram = on\nfast_ram = maybe\nfast_ram = off\n",
                     (UWORD)strlen("fast_ram = on\nfast_ram = maybe\n"
                                   "fast_ram = off\n"), &a);
    n = zzcfg_generate(&a, text, sizeof(text));
    check(a.fast_ram_invalid && !a.fast_ram_present &&
          strstr(text, "fast_ram = ") == NULL,
          "malformed Fast RAM remains fail-closed on unrelated saves");

    defaults(&a);
    zzcfg_parse_text("fast_ram on\n", (UWORD)strlen("fast_ram on\n"), &a);
    check(a.fast_ram_invalid && !a.fast_ram_present,
          "missing equals Fast RAM text is fail-closed");

    defaults(&a);
    zzcfg_parse_text("fast_ram = on trailing\n",
                     (UWORD)strlen("fast_ram = on trailing\n"), &a);
    check(a.fast_ram_invalid && !a.fast_ram_present,
          "trailing Fast RAM text is fail-closed");

    defaults(&a);
    zzcfg_parse_text("fast_ram = 1\n", (UWORD)strlen("fast_ram = 1\n"), &a);
    check(a.fast_ram_present && a.fast_ram == 1,
          "numeric fast_ram=1 parses as on");
    defaults(&a);
    zzcfg_parse_text("fast_ram = 0\n", (UWORD)strlen("fast_ram = 0\n"), &a);
    check(a.fast_ram_present && a.fast_ram == 0,
          "numeric fast_ram=0 parses as off");

    defaults(&a);
    zzcfg_parse_text("fast_ram = on\nfast_ram:on\n",
                     (UWORD)strlen("fast_ram = on\nfast_ram:on\n"), &a);
    check(a.fast_ram_invalid && !a.fast_ram_present,
          "stray delimiter after Fast RAM key is fail-closed");

    defaults(&a);
    zzcfg_parse_text("fast_ram = on\nfast_ramx = invalid\n",
                     (UWORD)strlen("fast_ram = on\nfast_ramx = invalid\n"), &a);
    check(!a.fast_ram_invalid && a.fast_ram_present && a.fast_ram == 1,
          "Fast RAM prefix key does not poison Fast RAM");

    {
        char overlong[160];

        memset(overlong, ' ', sizeof(overlong));
        memcpy(overlong, "fast_ram = on", strlen("fast_ram = on"));
        overlong[151] = '\n';
        defaults(&a);
        zzcfg_parse_text(overlong, 152, &a);
        check(a.fast_ram_invalid && !a.fast_ram_present,
              "overlong Fast RAM line is fail-closed");
    }

    /* 3. non-default values survive generate -> parse */
    defaults(&a);
    a.videocap_profile = ZZCFG_VCAP_FILTERED_NTSC_EXACT;
    a.videocap_sample = 2; a.videocap_crop_h = 200;
    a.videocap_crop_v = 30;
    a.videocap_crop_h_present = 1;
    a.videocap_crop_v_present = 1;
    a.scanline_mode = 3;
    a.scanline_parity = 1; a.int2 = 1;
    a.offscreen_bitmaps = 0; a.video_overlay = 0;
    strcpy(a.mac, "68:82:F2:12:34:56");
    strcpy(a.hdf, "games.hdf");

    n = zzcfg_generate(&a, text, sizeof(text));
    defaults(&b);
    zzcfg_parse_text(text, n, &b);

    check(b.videocap_profile == ZZCFG_VCAP_FILTERED_NTSC_EXACT,
          "videocap_profile round-trips");
    check(b.videocap_sample == 2, "videocap_sample=odd round-trips");
    check(b.videocap_crop_h == 200, "videocap_crop_h round-trips");
    check(b.videocap_crop_v == 30, "videocap_crop_v round-trips");
    check(b.videocap_crop_h_present == 1,
          "videocap_crop_h presence round-trips");
    check(b.videocap_crop_v_present == 1,
          "videocap_crop_v presence round-trips");
    check(b.scanline_mode == 3, "scanline_mode round-trips");
    check(b.scanline_parity == 1, "scanline_parity round-trips");
    check(b.int2 == 1, "int2 round-trips");
    check(b.offscreen_bitmaps == 0, "offscreen_bitmaps=off round-trips");
    check(b.video_overlay == 0, "video_overlay=off round-trips");
    check(strcmp(b.mac, "68:82:F2:12:34:56") == 0, "mac round-trips");
    check(strcmp(b.hdf, "games.hdf") == 0, "hdf round-trips");

    /* 4. the on state round-trips too - the dangerous direction is a saved
     * "on" coming back as off and silently disabling an accelerated path. */
    defaults(&a);
    n = zzcfg_generate(&a, text, sizeof(text));
    memset(&b, 0, sizeof(b));   /* deliberately zeroed, not pre-defaulted */
    zzcfg_parse_text(text, n, &b);
    check(b.offscreen_bitmaps == 1, "offscreen_bitmaps=on round-trips");
    check(b.video_overlay == 1, "video_overlay=on round-trips");

    /* 5. all capture sample spellings parse, case-insensitively, and an
     * invalid value leaves the previous selection untouched. */
    defaults(&b);
    b.videocap_sample = 2;
    {
        const char *samples =
            "videocap_sample = average\n"
            "videocap_sample = ODD\n"
            "videocap_sample = EvEn\n"
            "videocap_sample = sideways\n";
        zzcfg_parse_text(samples, (UWORD)strlen(samples), &b);
    }
    check(b.videocap_sample == 1, "videocap_sample values parse safely");

    /* 6. New profiles, legacy profile components, and 12-bit crop values
     * parse strictly. Invalid values leave the previous selection alone. */
    defaults(&b);
    {
        const char *capture =
            "videocap_profile = FILTERED_PAL_EXACT\n"
            "videocap_profile = unclear\n"
            "videocap_shres = FILTER\n"
            "videocap_shres = full\n"
            "videocap_shres = maybe\n"
            "videocap_crop_h = 4095\n"
            "videocap_crop_h = 4096\n"
            "videocap_crop_v = 0\n"
            "videocap_crop_v = -1\n";
        zzcfg_parse_text(capture, (UWORD)strlen(capture), &b);
    }
    check(b.videocap_profile == ZZCFG_VCAP_FULL_EXACT,
          "new and legacy videocap values parse safely");
    check(b.videocap_crop_h == 4095, "videocap_crop_h rejects overflow");
    check(b.videocap_crop_v == 0, "videocap_crop_v rejects negative values");
    check(b.videocap_crop_h_present == 1,
          "valid videocap_crop_h marks the axis present");
    check(b.videocap_crop_v_present == 1,
          "valid videocap_crop_v marks the axis present");

    /* 7. a file that still contains the retired key parses without
     * disturbing anything else */
    defaults(&b);
    {
        const char *legacy =
            "yuv_rect = off\n"
            "video_overlay = off\n";
        zzcfg_parse_text(legacy, (UWORD)strlen(legacy), &b);
    }
    check(b.video_overlay == 0, "retired key does not block later keys");

    /* 8. ZZTop can still save coherently without the profile capability. */
    defaults(&a);
    a.use_videocap_profile_key = 0;
    a.videocap_profile = ZZCFG_VCAP_FILTERED_PAL_EXACT;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(strstr(text, "videocap_profile = ") == NULL,
          "legacy firmware does not receive the new key");
    check(strstr(text, "videocap_mode = pal") != NULL,
          "legacy mode is emitted");
    check(strstr(text, "videocap_shres = filter") != NULL,
          "legacy width is emitted");
    check(strstr(text, "nonstandard_vsync = pal") != NULL,
          "legacy refresh is emitted");

    /* 9. Crop-key presence is independent. Missing axes remain Automatic,
     * render as inactive examples, and survive a generate -> parse cycle. */
    defaults(&a);
    n = zzcfg_generate(&a, text, sizeof(text));
    check_crop_render(text, "h", 188, 0,
          "absent Crop H renders inactive");
    check_crop_render(text, "v", 26, 0,
          "absent Crop V renders inactive");
    defaults(&b);
    zzcfg_parse_text(text, n, &b);
    check(b.videocap_crop_h_present == 0 &&
          b.videocap_crop_v_present == 0,
          "both absent crop axes round-trip as Automatic");

    defaults(&b);
    {
        const char *h_only = "videocap_crop_h = 279\n";
        zzcfg_parse_text(h_only, (UWORD)strlen(h_only), &b);
    }
    check(b.videocap_crop_h == 279 && b.videocap_crop_h_present == 1,
          "H-only crop parses as present");
    check(b.videocap_crop_v == 26 && b.videocap_crop_v_present == 0,
          "H-only crop leaves V absent");
    n = zzcfg_generate(&b, text, sizeof(text));
    check_crop_render(text, "h", 279, 1,
          "H-only crop renders H active");
    check_crop_render(text, "v", 26, 0,
          "H-only crop renders V inactive");

    defaults(&b);
    {
        const char *v_only = "videocap_crop_v = 41\n";
        zzcfg_parse_text(v_only, (UWORD)strlen(v_only), &b);
    }
    check(b.videocap_crop_h == 188 && b.videocap_crop_h_present == 0,
          "V-only crop leaves H absent");
    check(b.videocap_crop_v == 41 && b.videocap_crop_v_present == 1,
          "V-only crop parses as present");
    n = zzcfg_generate(&b, text, sizeof(text));
    check_crop_render(text, "h", 188, 0,
          "V-only crop renders H inactive");
    check_crop_render(text, "v", 41, 1,
          "V-only crop renders V active");

    defaults(&b);
    {
        const char *both_custom =
            "videocap_crop_h = 279\n"
            "videocap_crop_v = 40\n";
        zzcfg_parse_text(both_custom, (UWORD)strlen(both_custom), &b);
    }
    check(b.videocap_crop_h_present == 1 &&
          b.videocap_crop_v_present == 1,
          "both custom crop axes parse as present");
    n = zzcfg_generate(&b, text, sizeof(text));
    check_crop_render(text, "h", 279, 1,
          "both-custom Crop H renders active");
    check_crop_render(text, "v", 40, 1,
          "both-custom Crop V renders active");

    /* Explicit historical defaults are still Custom, never Automatic. */
    defaults(&b);
    {
        const char *legacy_crop =
            "videocap_crop_h = 188\n"
            "videocap_crop_v = 26\n";
        zzcfg_parse_text(legacy_crop, (UWORD)strlen(legacy_crop), &b);
    }
    check(b.videocap_crop_h_present == 1 &&
          b.videocap_crop_v_present == 1,
          "explicit legacy 188/26 remains Custom");
    n = zzcfg_generate(&b, text, sizeof(text));
    check_crop_render(text, "h", 188, 1,
          "legacy Crop H remains active");
    check_crop_render(text, "v", 26, 1,
          "legacy Crop V remains active");

    /* 0 and 4095 are literal boundary values, not Automatic sentinels. */
    defaults(&b);
    {
        const char *boundaries =
            "videocap_crop_h = 0\n"
            "videocap_crop_v = 4095\n";
        zzcfg_parse_text(boundaries, (UWORD)strlen(boundaries), &b);
    }
    check(b.videocap_crop_h == 0 && b.videocap_crop_h_present == 1,
          "Crop H zero remains explicit");
    check(b.videocap_crop_v == 4095 && b.videocap_crop_v_present == 1,
          "Crop V 4095 remains explicit");
    n = zzcfg_generate(&b, text, sizeof(text));
    check_crop_render(text, "h", 0, 1,
          "Crop H zero renders active");
    check_crop_render(text, "v", 4095, 1,
          "Crop V 4095 renders active");

    /* Invalid-only axes leave both their values and presence untouched. */
    defaults(&b);
    {
        const char *invalid_crops =
            "videocap_crop_h = 4096\n"
            "videocap_crop_v = -1\n";
        zzcfg_parse_text(invalid_crops, (UWORD)strlen(invalid_crops), &b);
    }
    check(b.videocap_crop_h == 188 && b.videocap_crop_h_present == 0,
          "invalid Crop H remains absent");
    check(b.videocap_crop_v == 26 && b.videocap_crop_v_present == 0,
          "invalid Crop V remains absent");

    /* Centered output is an appended, capability-gated profile.  A new
     * stack preserves it exactly; mixed/old stacks render the documented
     * full_60 fallback and never emit an unsupported profile value. */
    defaults(&a);
    a.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P;
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_60;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(strstr(text, "videocap_profile = centered_1080p_60") != NULL,
          "supported centered profile is generated");
    defaults(&b);
    b.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P;
    zzcfg_parse_text(text, n, &b);
    check(b.videocap_profile == ZZCFG_VCAP_CENTERED_1080P_60,
          "supported centered profile round-trips");

    defaults(&a);
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_60;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(strstr(text, "videocap_profile = full_60") != NULL,
          "unsupported centered profile falls back on save");
    check(zzcfg_profile_sanitize(ZZCFG_VCAP_CENTERED_1080P_60, 0) ==
          ZZCFG_VCAP_FULL_60, "unsupported centered profile sanitizes");
    check(zzcfg_profile_sanitize(ZZCFG_VCAP_CENTERED_1080P_60,
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P) ==
          ZZCFG_VCAP_CENTERED_1080P_60,
          "dynamic profile capability preserves centered output");

    defaults(&b);
    b.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P;
    mixed = "videocap_profile = centered_1080p_60\n"
            "videocap_mode = 800x600\n";
    zzcfg_parse_text(mixed, (UWORD)strlen(mixed), &b);
    check(b.videocap_profile == ZZCFG_VCAP_FILTERED_60,
          "legacy mode after centered resets full-width component");

    defaults(&b);
    b.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P;
    mixed = "videocap_profile = centered_1080p_60\n"
            "videocap_mode = 800x600\n"
            "videocap_shres = full\n";
    zzcfg_parse_text(mixed, (UWORD)strlen(mixed), &b);
    check(b.videocap_profile == ZZCFG_VCAP_FULL_60,
          "later legacy full-width key still wins");

    /* Centered 50 Hz output: appended profile 7, serialized only when
     * the firmware advertises BOTH centered capability bits. A 60-only
     * stack keeps centered 60 working and visibly falls back to
     * full_60 for 50 -- never a silent save of an unsupported value. */
    check(zzcfg_profile_sanitize(ZZCFG_VCAP_CENTERED_1080P_50,
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P) == ZZCFG_VCAP_FULL_60,
          "60-only stack sanitizes centered 50 to full_60");
    check(zzcfg_profile_sanitize(ZZCFG_VCAP_CENTERED_1080P_50,
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50) ==
          ZZCFG_VCAP_CENTERED_1080P_50,
          "dual-bit stack preserves centered 50");

    defaults(&a);
    a.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P;
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_50;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(strstr(text, "videocap_profile = full_60") != NULL,
          "60-only stack saves centered 50 as the full_60 fallback");
    check(strstr(text, "centered_1080p_50") == NULL,
          "unsupported centered 50 is never serialized");

    defaults(&a);
    a.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
        ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50;
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_50;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(n > 0 && n < ZZCFG_MAX_SIZE - 1,
          "centered 50 save stays inside the 4 KiB parse budget");
    check(strstr(text, "videocap_profile = centered_1080p_50") != NULL,
          "supported centered 50 is generated");
    defaults(&b);
    b.firmware_capabilities = a.firmware_capabilities;
    zzcfg_parse_text(text, n, &b);
    check(b.videocap_profile == ZZCFG_VCAP_CENTERED_1080P_50,
          "centered 50 round-trips");

    /* A stack without the atomic profile key still gets a coherent
     * legacy trio; centered 50 degrades to the same full-detail 60 Hz
     * identity centered 60 always used. */
    defaults(&a);
    a.use_videocap_profile_key = 0;
    a.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
        ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50;
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_50;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(strstr(text, "videocap_mode = 800x600") != NULL &&
          strstr(text, "videocap_shres = full") != NULL &&
          strstr(text, "nonstandard_vsync = off") != NULL,
          "legacy firmware receives the centered 50 fallback trio");

    /* Centered Match Amiga (experimental source sync): appended profile
     * 8, serialized only when the firmware advertises the whole
     * experimental stack (bits 3|4|5). Anything less keeps the
     * documented full_60 fallback; the lossy legacy tuple still
     * resolves to full_exact, never to the new row. */
    check(zzcfg_profile_sanitize(ZZCFG_VCAP_CENTERED_1080P_MATCH,
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50) == ZZCFG_VCAP_FULL_60,
          "stack without source sync sanitizes centered match");
    check(zzcfg_profile_sanitize(ZZCFG_VCAP_CENTERED_1080P_MATCH,
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50 |
          ZZ_FW_CAP_VIDEOCAP_SOURCE_SYNC) ==
          ZZCFG_VCAP_CENTERED_1080P_MATCH,
          "experimental stack preserves centered match");
    check(zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_CENTERED,
          ZZCFG_VCAP_REFRESH_MATCH_INPUT,
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
          ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50) ==
          ZZCFG_VCAP_PROFILE_COUNT,
          "centered match pair is hidden without the sync capability");

    defaults(&a);
    a.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
        ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50 |
        ZZ_FW_CAP_VIDEOCAP_SOURCE_SYNC;
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_MATCH;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(n > 0 && n < ZZCFG_MAX_SIZE - 1,
          "centered match save stays inside the 4 KiB parse budget");
    defaults(&b);
    b.firmware_capabilities = a.firmware_capabilities;
    zzcfg_parse_text(text, n, &b);
    check(b.videocap_profile == ZZCFG_VCAP_CENTERED_1080P_MATCH,
          "centered match round-trips");

    defaults(&a);
    a.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P;
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_MATCH;
    n = zzcfg_generate(&a, text, sizeof(text));
    defaults(&b);
    b.firmware_capabilities = a.firmware_capabilities;
    zzcfg_parse_text(text, n, &b);
    check(b.videocap_profile == ZZCFG_VCAP_FULL_60,
          "mixed stack saves centered match as the full_60 fallback");

    /* Adding the centered match profile must not alter legacy full_exact. */
    check(zzcfg_profile_from_legacy(0, 1, 1) == ZZCFG_VCAP_FULL_EXACT,
          "legacy full_exact mapping is unchanged by the new row");

    defaults(&a);
    a.use_videocap_profile_key = 0;
    a.firmware_capabilities = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
        ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50 |
        ZZ_FW_CAP_VIDEOCAP_SOURCE_SYNC;
    a.videocap_profile = ZZCFG_VCAP_CENTERED_1080P_MATCH;
    n = zzcfg_generate(&a, text, sizeof(text));
    check(strstr(text, "videocap_mode = 800x600") != NULL &&
          strstr(text, "videocap_shres = full") != NULL &&
          strstr(text, "nonstandard_vsync = off") != NULL,
          "legacy firmware receives the safe full_60 fallback trio");

    /* Output/refresh decomposition and its inverse drive the dependent
     * selectors: every supported pair is reversible, unsupported pairs
     * report PROFILE_COUNT instead of a hidden fallback. */
    {
        static const struct { UWORD output, refresh, profile; } pairs[] = {
            { ZZCFG_VCAP_OUTPUT_FULL, ZZCFG_VCAP_REFRESH_60,
              ZZCFG_VCAP_FULL_60 },
            { ZZCFG_VCAP_OUTPUT_FULL, ZZCFG_VCAP_REFRESH_MATCH_INPUT,
              ZZCFG_VCAP_FULL_EXACT },
            { ZZCFG_VCAP_OUTPUT_FILTERED_VGA, ZZCFG_VCAP_REFRESH_60,
              ZZCFG_VCAP_FILTERED_60 },
            { ZZCFG_VCAP_OUTPUT_FILTERED_SD, ZZCFG_VCAP_REFRESH_AUTO_50_60,
              ZZCFG_VCAP_FILTERED_PAL },
            { ZZCFG_VCAP_OUTPUT_FILTERED_SD, ZZCFG_VCAP_REFRESH_PAL_CLOCK,
              ZZCFG_VCAP_FILTERED_PAL_EXACT },
            { ZZCFG_VCAP_OUTPUT_FILTERED_SD, ZZCFG_VCAP_REFRESH_NTSC_CLOCK,
              ZZCFG_VCAP_FILTERED_NTSC_EXACT },
            { ZZCFG_VCAP_OUTPUT_CENTERED, ZZCFG_VCAP_REFRESH_60,
              ZZCFG_VCAP_CENTERED_1080P_60 },
            { ZZCFG_VCAP_OUTPUT_CENTERED, ZZCFG_VCAP_REFRESH_50,
              ZZCFG_VCAP_CENTERED_1080P_50 },
            { ZZCFG_VCAP_OUTPUT_CENTERED, ZZCFG_VCAP_REFRESH_MATCH_INPUT,
              ZZCFG_VCAP_CENTERED_1080P_MATCH }
        };
        UWORD all_caps = ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P |
            ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50 |
            ZZ_FW_CAP_VIDEOCAP_SOURCE_SYNC;
        int pairs_ok = 1;
        UWORD p;

        for (p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
            if (zzcfg_profile_output(pairs[p].profile) != pairs[p].output ||
                zzcfg_profile_refresh(pairs[p].profile) != pairs[p].refresh ||
                zzcfg_profile_for_output_refresh(pairs[p].output,
                    pairs[p].refresh, all_caps) != pairs[p].profile)
                pairs_ok = 0;
        }
        check(pairs_ok,
              "every profile is a reversible output/refresh pair");

        check(zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_FULL,
              ZZCFG_VCAP_REFRESH_50, all_caps) ==
              ZZCFG_VCAP_PROFILE_COUNT,
              "pair with no profile reports COUNT, not a fallback");
        check(zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_FULL,
              ZZCFG_VCAP_REFRESH_PAL_CLOCK, all_caps) ==
              ZZCFG_VCAP_PROFILE_COUNT,
              "clock refresh exists only on filtered SD output");
        check(zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_FILTERED_VGA,
              ZZCFG_VCAP_REFRESH_AUTO_50_60, all_caps) ==
              ZZCFG_VCAP_PROFILE_COUNT,
              "auto refresh exists only on filtered SD output");
        check(zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_CENTERED,
              ZZCFG_VCAP_REFRESH_50,
              ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P) ==
              ZZCFG_VCAP_PROFILE_COUNT,
              "centered 50 pair is hidden without both capability bits");
        check(zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_CENTERED,
              ZZCFG_VCAP_REFRESH_60,
              ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P) ==
              ZZCFG_VCAP_CENTERED_1080P_60,
              "centered 60 pair stays valid with only bit 3");
        check(zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_COUNT,
              ZZCFG_VCAP_REFRESH_60, all_caps) ==
              ZZCFG_VCAP_PROFILE_COUNT &&
              zzcfg_profile_for_output_refresh(ZZCFG_VCAP_OUTPUT_FULL,
              ZZCFG_VCAP_REFRESH_COUNT, all_caps) ==
              ZZCFG_VCAP_PROFILE_COUNT,
              "out-of-range selector values report COUNT");
        check(zzcfg_profile_output(ZZCFG_VCAP_PROFILE_COUNT) ==
              ZZCFG_VCAP_OUTPUT_COUNT &&
              zzcfg_profile_refresh(ZZCFG_VCAP_PROFILE_COUNT) ==
              ZZCFG_VCAP_REFRESH_COUNT,
              "out-of-range profile decomposes to COUNT axes");
    }

    /* Saved identities never renumber: tokens parse back to the exact
     * positions shared with the firmware parser and check-cfg-keys.sh. */
    {
        static const char *tokens[] = {
            "full_60", "full_exact", "filtered_60", "filtered_pal",
            "filtered_pal_exact", "filtered_ntsc_exact",
            "centered_1080p_60", "centered_1080p_50",
            "centered_1080p_match"
        };
        int ids_ok = 1;
        UWORD p;

        for (p = 0; p < sizeof(tokens) / sizeof(tokens[0]); p++) {
            char line[48];
            snprintf(line, sizeof(line), "videocap_profile = %s\n",
                     tokens[p]);
            defaults(&b);
            zzcfg_parse_text(line, (UWORD)strlen(line), &b);
            if (b.videocap_profile != p) ids_ok = 0;
        }
        check(ids_ok, "profile tokens parse to their stable identities");
    }

    /* Audio control-plane keys (firmware U5): absent from pre-audio
     * files' output, parsed and regenerated exactly when present. */
    defaults(&a);
    n = zzcfg_generate(&a, text, sizeof(text));
    check(strstr(text, "audio_") == NULL,
          "no audio keys generated without presence");

    defaults(&b);
    {
        const char *audio_file =
            "audio_active = 3\n"
            "audio_baseline = 35910\n"
            "audio_ceiling_paula = 48\n"
            "audio_ceiling_ax = 80\n"
            "audio_scene2_lpf = 16000\n"
            "audio_scene2_eq01 = 12800\n"
            "audio_scene2_eq23 = 6450\n"
            "audio_scene2_eq45 = 12900\n"
            "audio_scene2_eq67 = 100\n"
            "audio_scene2_eq89 = 51\n"
            "audio_scene2_out = 6500\n"
            "audio_scene2_pan = 75\n"
            "audio_scene2_out = 6999\n";   /* last value wins */
        zzcfg_parse_text(audio_file, (UWORD)strlen(audio_file), &b);
    }
    check(b.audio_active == 3 && b.audio_active_present,
          "audio_active parses with presence");
    check(b.audio_baseline == 35910 && b.audio_baseline_present,
          "audio_baseline parses with presence");
    check(b.audio_ceiling_paula == 48 &&
          b.audio_ceiling_paula_present &&
          b.audio_ceiling_ax == 80 && b.audio_ceiling_ax_present,
          "audio calibration parses with presence");
    check(b.audio_scene_mask[2] == 0xff && b.audio_scene_mask[0] == 0,
          "scene key group masks complete");
    check(b.audio_scene_lpf[2] == 16000 && b.audio_scene_out[2] == 6999,
          "scene values round-trip packed");

    n = zzcfg_generate(&b, text, sizeof(text));
    check(has_exact_line(text, "audio_active = 3") &&
          has_exact_line(text, "audio_baseline = 35910") &&
          has_exact_line(text, "audio_ceiling_paula = 48") &&
          has_exact_line(text, "audio_ceiling_ax = 80") &&
          has_exact_line(text, "audio_scene2_lpf = 16000") &&
          has_exact_line(text, "audio_scene2_eq01 = 12800") &&
          has_exact_line(text, "audio_scene2_out = 6999") &&
          has_exact_line(text, "audio_scene2_pan = 75"),
          "audio keys regenerate exactly");
    check(strstr(text, "audio_scene0_") == NULL,
          "absent scenes stay absent");

    defaults(&a);
    zzcfg_parse_text(text, n, &a);
    check(a.audio_active == 3 && a.audio_baseline == 35910 &&
          a.audio_ceiling_paula == 48 && a.audio_ceiling_ax == 80 &&
          a.audio_scene_mask[2] == 0xff && a.audio_scene_out[2] == 6999,
          "generated audio block reparses identically");

    defaults(&a);
    zzcfg_parse_text("audio_ceiling_paula = 0\n"
                     "audio_ceiling_ax = 4096\n",
                     (UWORD)strlen("audio_ceiling_paula = 0\n"
                                   "audio_ceiling_ax = 4096\n"), &a);
    check(!a.audio_ceiling_paula_present &&
          !a.audio_ceiling_ax_present,
          "out-of-range audio calibration stays absent");

    /* The firmware's audio Save keeps audio_limiter only when present;
     * a ZZTop Save must do the same, or the new Audio card silently
     * drops back to the 0.47 FS boot limit. */
    defaults(&a);
    zzcfg_parse_text(text, (UWORD)strlen(text), &a);
    check(has_exact_line(text, "#audio_limiter = 47") &&
          !a.audio_limiter_present,
          "absent audio_limiter stays a commented default");
    defaults(&b);
    zzcfg_parse_text("audio_active = 1\naudio_limiter = 95\n",
                     (UWORD)strlen("audio_active = 1\naudio_limiter = 95\n"),
                     &b);
    check(b.audio_limiter == 95 && b.audio_limiter_present,
          "audio_limiter parses with presence");
    n = zzcfg_generate(&b, text, sizeof(text));
    defaults(&a);
    zzcfg_parse_text(text, n, &a);
    check(has_exact_line(text, "audio_limiter = 95") &&
          a.audio_limiter == 95 && a.audio_limiter_present,
          "audio_limiter survives a save");
    defaults(&a);
    zzcfg_parse_text("audio_limiter = 0\naudio_limiter = 101\n",
                     (UWORD)strlen("audio_limiter = 0\naudio_limiter = 101\n"),
                     &a);
    check(!a.audio_limiter_present,
          "out-of-range audio_limiter stays absent");

    /* Stereo separation: kept only when present, 0..100 percent. */
    defaults(&b);
    zzcfg_parse_text("audio_active = 1\naudio_separation = 70\n",
                     (UWORD)strlen("audio_active = 1\naudio_separation = 70\n"),
                     &b);
    check(b.audio_separation == 70 && b.audio_separation_present,
          "audio_separation parses with presence");
    n = zzcfg_generate(&b, text, sizeof(text));
    defaults(&a);
    zzcfg_parse_text(text, n, &a);
    check(has_exact_line(text, "audio_separation = 70") &&
          a.audio_separation == 70 && a.audio_separation_present,
          "audio_separation survives a save");
    defaults(&a);
    zzcfg_parse_text("audio_separation = 101\n",
                     (UWORD)strlen("audio_separation = 101\n"), &a);
    check(!a.audio_separation_present,
          "out-of-range audio_separation stays absent");
    defaults(&b);
    b.audio_active_present = 1;
    n = zzcfg_generate(&b, text, sizeof(text));
    check(has_exact_line(text, "#audio_separation = 100"),
          "absent audio_separation stays a commented default");

    /* A hand-edited partial scene stays partial: only present keys are
     * regenerated, so one Settings save never zero-fills the absent
     * fields (the firmware would fold them into a silent scene). */
    defaults(&b);
    {
        const char *partial = "audio_scene2_lpf = 16000\n";
        zzcfg_parse_text(partial, (UWORD)strlen(partial), &b);
    }
    check(b.audio_scene_mask[2] == 0x01 && b.audio_scene_lpf[2] == 16000,
          "partial scene parses as lpf-only");
    n = zzcfg_generate(&b, text, sizeof(text));
    check(has_exact_line(text, "audio_scene2_lpf = 16000"),
          "partial scene regenerates its one key");
    check(strstr(text, "audio_scene2_eq") == NULL &&
          strstr(text, "audio_scene2_out") == NULL &&
          strstr(text, "audio_scene2_pan") == NULL,
          "partial scene grows no sibling keys on save");

    /* Scene names (firmware nm keys): per-chunk presence like every
     * other audio key, so a partial name group round-trips exactly as
     * parsed -- one Settings save never zero-pads or drops chunks. */
    defaults(&b);
    {
        const char *partial_name = "audio_scene2_nm1 = 21347\n";
        zzcfg_parse_text(partial_name, (UWORD)strlen(partial_name), &b);
    }
    check(b.audio_scene_mask[2] == 0x0100 && b.audio_scene_nm[2][0] == 21347,
          "single nm1 key parses with its own mask bit");
    n = zzcfg_generate(&b, text, sizeof(text));
    check(has_exact_line(text, "audio_scene2_nm1 = 21347"),
          "single nm1 key regenerates exactly");
    check(strstr(text, "audio_scene2_nm2") == NULL &&
          strstr(text, "audio_scene2_lpf") == NULL &&
          strstr(text, "audio_scene0_") == NULL,
          "partial name grows no sibling keys on save");

    defaults(&b);
    {
        /* "Tag 9" as chunks: 'T''a' 'g'' ' '9'0 terminator. */
        const char *full_name =
            "audio_scene5_nm1 = 21601\n"
            "audio_scene5_nm2 = 26400\n"
            "audio_scene5_nm3 = 14592\n"
            "audio_scene5_nm4 = 0\n";
        zzcfg_parse_text(full_name, (UWORD)strlen(full_name), &b);
    }
    check(b.audio_scene_mask[5] == 0x0f00 &&
          b.audio_scene_nm[5][0] == 21601 &&
          b.audio_scene_nm[5][1] == 26400 &&
          b.audio_scene_nm[5][2] == 14592,
          "name chunk group parses packed");
    n = zzcfg_generate(&b, text, sizeof(text));
    check(has_exact_line(text, "audio_scene5_nm1 = 21601") &&
          has_exact_line(text, "audio_scene5_nm2 = 26400") &&
          has_exact_line(text, "audio_scene5_nm3 = 14592") &&
          has_exact_line(text, "audio_scene5_nm4 = 0"),
          "name chunk group regenerates exactly");
    check(strstr(text, "audio_scene5_nm5") == NULL,
          "absent trailing name chunks stay absent");

    defaults(&b);
    {
        const char *junk = "audio_active = 8\naudio_scene5_eq01 = x\n";
        zzcfg_parse_text(junk, (UWORD)strlen(junk), &b);
    }
    check(b.audio_active == 8 && b.audio_scene_mask[5] == 0,
          "invalid values parse permissively without presence");

    /* A complete audio file from firmware must survive a Settings save.
     * Exercise all scene/name keys, long user strings and the larger
     * legacy-video representation within the firmware's 4 KiB limit. */
    defaults(&b);
    b.use_videocap_profile_key = 0;
    b.videocap_crop_h = b.videocap_crop_v = 4095;
    b.videocap_crop_h_present = b.videocap_crop_v_present = 1;
    b.videocap_phase = -255;
    b.videocap_c28_phase = -896;
    b.videocap_phase_present = b.videocap_c28_phase_present = 1;
    strcpy(b.mac, "AA:BB:CC:DD:EE:FF");
    memset(b.hdf, 'h', ZZCFG_HDF_CHARS);
    b.hdf[ZZCFG_HDF_CHARS] = '\0';
    b.audio_active_present = 1;
    b.audio_baseline_present = 1;
    b.audio_ceiling_paula_present = 1;
    b.audio_ceiling_ax_present = 1;
    b.audio_active = 7u;
    b.audio_baseline = 65535u;
    b.audio_ceiling_paula = 4095u;
    b.audio_ceiling_ax = 4095u;
    for (i = 0; i < ZZCFG_AUDIO_SCENES; i++) {
        int f;

        b.audio_scene_mask[i] = 0xffffu;
        b.audio_scene_lpf[i] = 23900u - i;
        b.audio_scene_out[i] = 12900u - i;
        b.audio_scene_pan[i] = 100u - i;
        for (f = 0; f < 5; f++) b.audio_scene_eq[i][f] = 12900u - i - f;
        for (f = 0; f < ZZCFG_AUDIO_SCENE_NM_CHUNKS; f++)
            b.audio_scene_nm[i][f] = 0x7e7eu - i - f;
    }
    n = zzcfg_generate(&b, text, sizeof(text));
    check(n != 0 && n < ZZCFG_MAX_SIZE - 1,
          "all settings and eight complete scenes fit the firmware parser");
    check(zzcfg_save(0, &b) == FWUP_OK,
          "Settings save accepts all eight populated audio scenes");
    defaults(&a);
    zzcfg_parse_text(fwup_test_saved_text, fwup_test_saved_len, &a);
    check(a.audio_active == b.audio_active &&
          a.audio_baseline == b.audio_baseline &&
          a.audio_ceiling_paula == b.audio_ceiling_paula &&
          a.audio_ceiling_ax == b.audio_ceiling_ax,
          "saved file preserves audio selection, baseline and ceilings");
    check(memcmp(a.audio_scene_mask, b.audio_scene_mask,
                 sizeof(a.audio_scene_mask)) == 0 &&
          memcmp(a.audio_scene_lpf, b.audio_scene_lpf,
                 sizeof(a.audio_scene_lpf)) == 0 &&
          memcmp(a.audio_scene_eq, b.audio_scene_eq,
                 sizeof(a.audio_scene_eq)) == 0 &&
          memcmp(a.audio_scene_out, b.audio_scene_out,
                 sizeof(a.audio_scene_out)) == 0 &&
          memcmp(a.audio_scene_pan, b.audio_scene_pan,
                 sizeof(a.audio_scene_pan)) == 0 &&
          memcmp(a.audio_scene_nm, b.audio_scene_nm,
                 sizeof(a.audio_scene_nm)) == 0,
          "saved file preserves every scene field and complete name");
    check(strcmp(a.mac, b.mac) == 0 && strcmp(a.hdf, b.hdf) == 0 &&
          a.videocap_profile == b.videocap_profile &&
          a.videocap_crop_h == b.videocap_crop_h &&
          a.videocap_crop_v == b.videocap_crop_v,
          "saved audio file preserves network, storage and video settings");
    check(a.videocap_phase == -255 && a.videocap_phase_present &&
          a.videocap_c28_phase == -896 && a.videocap_c28_phase_present,
          "full audio file also preserves both capture calibrations");
    check(n != 0 && zzcfg_generate(&b, text, n) == 0,
          "undersized audio output is refused rather than truncated");

    /* A partial file containing one complete scene stays partial. */
    defaults(&b);
    b.audio_active_present = 1;
    b.audio_active = 3;
    b.audio_scene_mask[2] = 0xffffu;
    b.audio_scene_lpf[2] = 16000;
    for (i = 0; i < 5; i++) b.audio_scene_eq[2][i] = 65535u;
    b.audio_scene_out[2] = 6999;
    b.audio_scene_pan[2] = 75;
    for (i = 0; i < ZZCFG_AUDIO_SCENE_NM_CHUNKS; i++)
        b.audio_scene_nm[2][i] = 65535u;
    n = zzcfg_generate(&b, text, sizeof(text));
    check(n > 0 && n < (UWORD)sizeof(text),
          "full single scene still renders complete");
    check(has_exact_line(text, "audio_scene2_nm8 = 65535"),
          "last scene key survives in the rendered file");

    /* The fixed preamble must fail exactly like the audio block: a
     * buffer too small for it returns 0 -- never a plausible
     * truncated length such as outsz - 1 that a caller could
     * mistake for a complete file and save over the operator's. */
    defaults(&b);
    n = zzcfg_generate(&b, text, sizeof(text));
    check(n > 0, "defaults model generates for the overflow checks");
    {
        char tiny[64];

        check(zzcfg_generate(&b, tiny, sizeof(tiny)) == 0,
              "small buffer fails the preamble with 0, not outsz-1");
    }
    check(zzcfg_generate(&b, text, n) == 0,
          "one-byte-short buffer fails the preamble with 0, not outsz-1");


    /* A second raw read starts with the previous request's OK status.
     * It must observe the reset acknowledgement before issuing READ,
     * otherwise it returns the previous shared-buffer snapshot. */
    {
        char raw[32];
        UWORD raw_bytes = 0;
        UWORD st;

        raw_io_reset("audio_baseline = 32832\n",
                     "audio_baseline = 32896\n");
        st = zzcfg_read_raw(0, raw, sizeof(raw), &raw_bytes);
        check(raw_started_before_reset == 0,
              "raw read waits for reset acknowledgement");
        check(st == ZZ_CFG_FILE_OK,
              "raw read reaches the new terminal status");
        check(raw_bytes == strlen("audio_baseline = 32896\n") &&
              strcmp(raw, "audio_baseline = 32896\n") == 0,
              "raw read returns the newly staged config");
    }
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("zzcfg round-trip: all checks passed\n");
    return 0;
}
