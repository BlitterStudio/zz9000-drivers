/*
 * Host tests for ZZTop's ZZ9000.CFG editor model (ZZTop/Core/settings.c):
 * per-field dirty tracking, merge-on-save over a fresh card read, and the
 * guard that undoes the firmware audio Save's rewrite of non-audio keys.
 *
 * The card file is simulated behind the real zzcfg_amiga.c register
 * protocol (ZZCFG_TEST_IO) and the in-memory FWUP transport.
 *
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>

#include "zztop_settings_test_platform.h"
#include "board.h"
#include "fwup_client.h"
#include "settings.h"

extern char fwup_test_saved_text[];
extern uint16_t fwup_test_saved_len;

static int failures;

static void check(int cond, const char *what)
{
	if (!cond) {
		printf("FAIL: %s\n", what);
		failures++;
	}
}

/* ---- simulated card file and boot registers ---- */

static char card[ZZCFG_MAX_SIZE + 1];
static UWORD card_status;
static int reset_pending, read_pending, saves_seen;
static UWORD query_key;
static UWORD query_values[ZZ_CFG_KEY_FAST_RAM_OUTCOME + 1];
static UWORD query_present[ZZ_CFG_KEY_FAST_RAM_OUTCOME + 1];
/* Last-boot Fast RAM decision. Stays put across a save: the firmware
 * does not re-evaluate the outcome register until the next reset. */
static UWORD boot_outcome_present, boot_outcome;
static UWORD boot_pref_present, boot_pref;

static void card_set(const char *text)
{
	snprintf(card, sizeof(card), "%s", text);
	card_status = ZZ_CFG_FILE_OK;
}

/* A completed FWUP CLOSE is the card file changing. */
static void card_sync_saves(void)
{
	static uint16_t last_len;
	static char last[sizeof(card)];

	if (fwup_test_saved_len != last_len ||
			memcmp(last, fwup_test_saved_text, fwup_test_saved_len)) {
		last_len = fwup_test_saved_len;
		memcpy(last, fwup_test_saved_text, last_len);
		memcpy(card, fwup_test_saved_text, last_len);
		card[last_len] = '\0';
		saves_seen++;
	}
}

static void apply_boot_query(void)
{
	memset(query_values, 0, sizeof(query_values));
	memset(query_present, 0, sizeof(query_present));
	query_key = 0;
	query_present[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = boot_outcome_present;
	query_values[ZZ_CFG_KEY_FAST_RAM_OUTCOME] = boot_outcome;
	query_present[ZZ_CFG_KEY_FAST_RAM] = boot_pref_present;
	query_values[ZZ_CFG_KEY_FAST_RAM] = boot_pref;
}

UWORD zzcfg_test_reg_read(ULONG b, ULONG offset)
{
	(void)b;
	if (offset == ZZ_REG_CONFIG_KEY)
		return query_key <= ZZ_CFG_KEY_FAST_RAM_OUTCOME ?
			query_values[query_key] : 0;
	if (offset == ZZ_REG_CONFIG_PRESENT)
		return query_key <= ZZ_CFG_KEY_FAST_RAM_OUTCOME ?
			query_present[query_key] : 0;
	if (offset == ZZ_REG_CONFIG_FILE) {
		card_sync_saves();
		if (reset_pending) {
			reset_pending = 0;
			return ZZ_CFG_FILE_IDLE;
		}
		if (read_pending) {
			read_pending = 0;
			return card_status;
		}
		return card_status;
	}
	if (offset == ZZ_REG_CONFIG_FILE_LEN)
		return (UWORD)strlen(card);
	return 0;
}

void zzcfg_test_reg_write(ULONG b, ULONG offset, UWORD value)
{
	(void)b;
	if (offset == ZZ_REG_CONFIG_KEY) {
		query_key = value;
		return;
	}
	if (offset != ZZ_REG_CONFIG_FILE) return;
	if (value == 0) reset_pending = 1;
	else if (value == 1) read_pending = 1;
}

UBYTE zzcfg_test_buffer_read(ULONG b, UWORD offset)
{
	(void)b;
	return (UBYTE)card[offset];
}

/* ---- board doubles ---- */

struct board board;
static UWORD live_scan_mode = 2, live_scan_parity = 1;
/* Applied gamma from config key 35; 0 = no LUT on this card. */
static UWORD live_gamma = 180;
/* RasterIX clock: whether the card can gate it, and its key 47 state. */
static BOOL rasterix_supported;
static UWORD live_rasterix;
/* CPU clock: whether the card can scale it, and its key 48 state. */
static BOOL cpu_clock_supported;
static UWORD live_cpu_clock;
/* Zorro III write path: whether the card has both, and the one in use. */
static BOOL z3_write_supported;
static UWORD live_z3_write;

BOOL board_has_cfg(void) { return TRUE; }
BOOL board_has_cap(UWORD bit) { return (board.fw_caps & bit) != 0; }
UWORD board_scanline_mode(void) { return live_scan_mode; }
UWORD board_scanline_parity(void) { return live_scan_parity; }
UWORD board_gamma(void) { return live_gamma; }
UWORD board_rasterix_clock(void)
{
	return board.has_rasterix_clock ? live_rasterix : 0;
}
UWORD board_cpu_clock(void)
{
	return board.has_cpu_clock ? live_cpu_clock : 0;
}
UWORD board_z3_write(void)
{
	return board.has_z3_write ? live_z3_write : 0;
}

/* ---- dos doubles: no ENV: variables ---- */

BPTR Open(CONST_STRPTR name, LONG mode) { (void)name; (void)mode; return 0; }
LONG Close(BPTR f) { (void)f; return 1; }
LONG Read(BPTR f, void *b, LONG n) { (void)f; (void)b; (void)n; return -1; }
BOOL DeleteFile(CONST_STRPTR name) { (void)name; return FALSE; }

/* ---- helpers ---- */

static int has_line(const char *text, const char *line)
{
	size_t n = strlen(line);
	const char *p = text;

	while ((p = strstr(p, line))) {
		if ((p == text || p[-1] == '\n') && (p[n] == '\n' || !p[n]))
			return 1;
		p += n;
	}
	return 0;
}

static void load(const char *text)
{
	memset(&board, 0, sizeof(board));
	memset(&cfg, 0, sizeof(cfg));
	board.fw_version = 0x0208;
	board.fw_caps = ZZ_FW_CAP_VIDEOCAP_PROFILE;
	board.has_rasterix_clock = rasterix_supported;
	board.has_cpu_clock = cpu_clock_supported;
	board.has_z3_write = z3_write_supported;
	card_set(text);
	card_sync_saves();
	saves_seen = 0;
	apply_boot_query();
	settings_load();
}

static void reset(const char *text)
{
	boot_outcome_present = 0;
	boot_outcome = 0;
	boot_pref_present = 0;
	boot_pref = 0;
	load(text);
}

static void boot_fast_ram(UWORD outcome, int preference_on)
{
	boot_outcome_present = 1;
	boot_outcome = outcome;
	boot_pref_present = preference_on ? 1 : 0;
	boot_pref = preference_on ? 1 : 0;
}

/* ---- tests ---- */

static void test_dirty_tracks_value_not_touch(void)
{
	reset("int2 = off\n");
	check(settings_dirty_count() == 0, "fresh load is clean");
	settings_set(CFG_INT2, 1);
	check(settings_dirty_count() == 1, "changed field is dirty");
	check(settings_restart_fields() == CFG_BIT(CFG_INT2), "INT2 needs a cold start");
	settings_set(CFG_INT2, 0);
	check(settings_dirty_count() == 0,
		"setting the saved value again clears the edit");

	/* Presence is part of the value: an explicit 0 crop is not the
	 * Automatic (absent) crop. */
	settings_set(CFG_CROP_H, 0);
	check(settings_dirty_count() == 1, "explicit crop over absent is dirty");
	settings_clear(CFG_CROP_H);
	check(settings_dirty_count() == 0, "back to Automatic is clean");
}

static void test_capture_restart(void)
{
	reset("int2 = off\n");
	settings_set(CFG_CROP_H, 10);
	check(settings_restart_fields() == CFG_BIT(CFG_CROP_H),
		"framing without live controls needs a cold start");
	cfg.live_capture = TRUE;
	settings_set(CFG_SAMPLE, 1);
	check(settings_restart_fields() ==
		(CFG_BIT(CFG_SAMPLE) | CFG_BIT(CFG_CROP_H)),
		"live support alone applies neither sampling nor framing");
	cfg.crop_live = TRUE;
	cfg.sample_live = TRUE;
	check(settings_restart_fields() == 0,
		"confirmed sampling and live framing need no restart");
	settings_set(CFG_SAMPLE, 2);
	check(settings_restart_fields() == CFG_BIT(CFG_SAMPLE),
		"a different sample cannot inherit acknowledgement");
	card_status = ZZ_CFG_FILE_IO_ERROR;
	check(settings_save() != FWUP_OK, "unreadable card blocks save");
	card_status = ZZ_CFG_FILE_OK;
	settings_load();
	check(settings_restart_fields() == 0, "failed save leaves no reminder");
}

/* A profile path change clears a saved custom crop in the model only, even
 * on a card with live controls; the card keeps it until a cold start. */
static void test_staged_crop_reset_restart(void)
{
	const ULONG crop = CFG_BIT(CFG_CROP_H) | CFG_BIT(CFG_CROP_V);

	reset("videocap_crop_h = 10\nvideocap_crop_v = 20\n");
	cfg.live_capture = TRUE;
	settings_clear(CFG_CROP_H);
	settings_clear(CFG_CROP_V);
	check(settings_restart_fields() == crop,
		"a staged crop reset needs a cold start");
	check(settings_save() == FWUP_OK, "save the staged reset");
	check(settings_restart_fields() == crop &&
		strstr(settings_saved_message(), "off and on") != NULL,
		"the saved reset still needs a cold start");

	cfg.crop_live = TRUE;   /* Reset picture, acknowledged */
	check(settings_restart_fields() == 0,
		"a card running the saved framing owes no restart");
	settings_reset(CFG_CROP_H);
	check(settings_restart_fields() == crop,
		"dropping an edit drops its acknowledgement");

	settings_set(CFG_CROP_H, 30);
	cfg.crop_live = TRUE;   /* acknowledged, V stays Automatic */
	check(settings_save() == FWUP_OK, "save live framing");
	check(settings_restart_fields() == 0,
		"saving live framing ends the reminder on both axes");

	settings_set(CFG_CROP_H, 40);
	check(settings_save() == FWUP_OK, "save staged framing");
	settings_set(CFG_CROP_H, 30);
	check(settings_save() == FWUP_OK, "save the running value again");
	check(settings_restart_fields() == 0,
		"restoring the saved framing cancels its reminder");
}

/* Off is the default, so On then Off over an absent key owes no reboot,
 * although the file now carries the key. */
static void test_fast_ram_default_off_restart(void)
{
	reset("int2 = off\n");
	settings_set(CFG_FAST_RAM, 1);
	check(settings_save() == FWUP_OK, "save Fast RAM on");
	check(settings_restart_fields() == CFG_BIT(CFG_FAST_RAM),
		"enabling Fast RAM needs a reboot");
	settings_set(CFG_FAST_RAM, 0);
	check(settings_save() == FWUP_OK, "save Fast RAM off");
	check(has_line(card, "fast_ram = off"), "Off stays explicit");
	check(settings_restart_fields() == 0,
		"back to the default cancels the reboot reminder");

	reset("int2 = off\n");
	settings_set(CFG_FAST_RAM, 0);
	check(settings_dirty_count() == 1, "explicit Off over absent is dirty");
	check(settings_save() == FWUP_OK, "save explicit Off");
	check(settings_restart_fields() == 0,
		"writing the default needs no reboot");
}

static void test_hdmi_audio_cold_boot(void)
{
	reset("int2 = off\n");
	settings_set(CFG_HDMI_AUDIO, 0);
	check(settings_dirty_count() == 1 && !settings_restart_fields(),
		"explicit HDMI off changes the file but not the output");
	settings_clear(CFG_HDMI_AUDIO);
	check(!settings_dirty_count(), "Default undoes explicit off");

	settings_set(CFG_HDMI_AUDIO, 1);
	check(settings_restart_fields() == CFG_BIT(CFG_HDMI_AUDIO),
		"enabling HDMI audio needs a power cycle");
	check(settings_save() == FWUP_OK && has_line(card, "hdmi_audio = on"),
		"save HDMI audio without a mixer");
	check(cfg.saved.hdmi_audio && !settings_dirty_count() &&
		strstr(settings_saved_message(), "off and on"),
		"saved HDMI audio still needs a power cycle");
	settings_set(CFG_HDMI_AUDIO, 0);
	settings_reset(CFG_HDMI_AUDIO);
	check(cfg.edit.hdmi_audio && !settings_dirty_count(),
		"reset restores the saved HDMI audio choice");
	settings_set(CFG_HDMI_AUDIO, 0);
	check(settings_save() == FWUP_OK && has_line(card, "hdmi_audio = off") &&
		!settings_restart_fields(), "explicit off returns to the boot default");

	reset("hdmi_audio = on\n");
	settings_clear(CFG_HDMI_AUDIO);
	check(settings_save() == FWUP_OK && !cfg.saved.hdmi_audio_present &&
		settings_restart_fields() == CFG_BIT(CFG_HDMI_AUDIO),
		"clearing HDMI on restores DVI after a power cycle");
}

static void test_invalid_system_fields(void)
{
	enum cfg_field bad;
	char msg[64];

	reset("int2 = off\n");
	settings_set_text(CFG_MAC, "bad");
	settings_set_text(CFG_HDF, "DH0:disk.hdf");
	check(!settings_validate(&bad, msg, sizeof(msg)) && bad == CFG_MAC &&
		strstr(msg, "00:11:22:33:44:55"), "show MAC format first");
	settings_set_text(CFG_MAC, "00:11:22:33:44:55");
	check(!settings_validate(&bad, msg, sizeof(msg)) && bad == CFG_HDF &&
		strstr(msg, "path"), "then point out the SD image path");
	settings_set_text(CFG_HDF, "disk.hdf");
	check(settings_validate(&bad, msg, sizeof(msg)), "corrected fields accepted");
}

static void test_save_merges_over_fresh_card(void)
{
	reset("int2 = off\n");
	settings_set(CFG_INT2, 1);

	/* Another writer (the firmware audio Save, a manual edit) changes
	 * the card after ZZTop loaded it. */
	card_set("int2 = off\nhdf = game.hdf\nhdmi_audio = on\n");

	check(settings_save() == FWUP_OK, "save succeeds");
	check(has_line(card, "int2 = on"), "edited key written");
	check(has_line(card, "hdmi_audio = on"),
		"an unrelated save keeps a newer HDMI audio setting");
	check(has_line(card, "hdf = game.hdf"),
		"key changed by another writer survives the save");
	check(settings_dirty_count() == 0, "model reloaded after save");
	check(cfg.saved.int2 == 1, "reloaded model shows the saved value");
}

static void test_untouched_absent_native_key_stays_absent(void)
{
	reset("int2 = off\n");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "save succeeds");
	check(strstr(card, "\nvideocap_profile") == NULL &&
		strncmp(card, "videocap_profile", 16) != 0,
		"absent output profile is not activated by an unrelated save");
	check(!has_line(card, "scanline_mode = 2"),
		"live scanline default is not persisted unless edited");
}

static void test_guard_restores_keys_reverted_by_audio_save(void)
{
	int before;

	/* ZZTop saved INT2 earlier in this boot... */
	reset("int2 = on\nhdf = game.hdf\nhdmi_audio = off\n");
	{
		struct settings_guard guard;

		check(settings_guard_begin(&guard), "snapshot taken");
		/* ...then the firmware audio Save rewrote the file from its
		 * cold-boot parse (INT2 off, no hdf) plus new audio keys. */
		card_set("int2 = off\nhdmi_audio = on\naudio_baseline = 9248\n");
		before = saves_seen;
		check(settings_guard_end(&guard) == FWUP_OK, "guard repair saved");
		card_sync_saves();
		check(saves_seen == before + 1, "guard wrote the card once");
	}
	check(has_line(card, "int2 = on"), "reverted key restored");
	check(has_line(card, "hdf = game.hdf"), "dropped key restored");
	check(has_line(card, "hdmi_audio = off"),
		"mixer save cannot restore the boot-time HDMI audio choice");
	check(strstr(card, "audio_baseline = 9248") != NULL,
		"new audio keys from the firmware kept");
}

static void test_guard_leaves_untouched_file_alone(void)
{
	int before;
	struct settings_guard guard;

	reset("int2 = on\n");
	check(settings_guard_begin(&guard), "snapshot taken");
	/* Audio save only changed audio keys. Render through the generator
	 * so formatting matches what the firmware would emit. */
	{
		struct zzcfg_values v = cfg.saved;
		static char text[ZZCFG_MAX_SIZE];

		v.audio_baseline = 9248;
		v.audio_baseline_present = 1;
		zzcfg_generate(&v, text, sizeof(text));
		card_set(text);
	}
	before = saves_seen;
	check(settings_guard_end(&guard) == FWUP_OK, "guard succeeds");
	card_sync_saves();
	check(saves_seen == before, "no rewrite when non-audio keys match");
}

static void test_guard_refuses_unreadable_card(void)
{
	struct settings_guard guard;

	reset("int2 = on\n");
	card_status = ZZ_CFG_FILE_IO_ERROR;
	check(!settings_guard_begin(&guard),
		"no unprotected audio save when the card cannot be read");
	card_status = ZZ_CFG_FILE_OK;
}

static void test_guard_survives_failed_post_save_read(void)
{
	struct settings_guard guard;

	reset("int2 = on\n");
	check(settings_guard_begin(&guard), "snapshot taken");
	card_set("int2 = off\naudio_baseline = 9248\n");
	card_status = ZZ_CFG_FILE_IO_ERROR;
	check(settings_guard_end(&guard) != FWUP_OK,
		"unreadable card after the audio save is an error");
	check(guard.valid, "snapshot kept for a retry");
	card_status = ZZ_CFG_FILE_OK;
	check(settings_guard_end(&guard) == FWUP_OK, "retry repairs");
	card_sync_saves();
	check(has_line(card, "int2 = on"), "retry restored the reverted key");
	check(!guard.valid, "guard cleared once repaired");
}

static void status_of(char *status, char *note)
{
	settings_fast_ram_status(status, 64, note, 96);
}

static void test_fast_ram_status_shows_pending_after_save(void)
{
	char status[64], note[96];

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_OFF, 0);
	load("fast_ram = off\n");
	status_of(status, note);
	check(strcmp(status, "Off") == 0, "clean off reads Off");
	check(strstr(note, "reboot") != NULL, "Fast RAM note says reboot");
	check(strstr(note, "power-cycle") == NULL,
		"Fast RAM note does not say power-cycle");

	settings_set(CFG_FAST_RAM, 1);
	status_of(status, note);
	check(strcmp(status, "Off") == 0,
		"unsaved checkbox does not pretend the file changed");
	check(settings_restart_fields() == CFG_BIT(CFG_FAST_RAM),
		"Fast RAM alone needs a warm reboot");
	check(settings_save() == FWUP_OK, "Fast RAM save succeeds");
	check(strstr(settings_saved_message(), "Reboot") != NULL,
		"Fast RAM save says reboot");
	status_of(status, note);
	check(strcmp(status, "Off now; on after reboot") == 0,
		"saved on while the boot gate is off is pending");
	check(strstr(status, "Disabled") == NULL,
		"pending on is not left as Disabled");

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_ENABLED, 1);
	load("fast_ram = on\n");
	status_of(status, note);
	check(strcmp(status, "On") == 0, "enabled and saved on reads On");

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_BAK_ON, 1);
	load("fast_ram = on\n");
	status_of(status, note);
	check(strcmp(status, "On (backup)") == 0,
		"backup recovery still reads as on");

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_ENABLED, 1);
	load("fast_ram = off\n");
	status_of(status, note);
	check(strcmp(status, "On now; off after reboot") == 0,
		"saved off while Fast RAM is on is pending");

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_ABSENT, 0);
	load("int2 = off\nhdf = game.hdf\n");
	status_of(status, note);
	check(strcmp(status, "Disabled (not configured)") == 0,
		"absent key keeps the not-configured result");
	settings_set(CFG_FAST_RAM, 1);
	check(settings_save() == FWUP_OK, "save over an absent key succeeds");
	status_of(status, note);
	check(strcmp(status, "Off now; on after reboot") == 0,
		"saved on over an absent key is pending");

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_INVALID, 1);
	load("fast_ram = on\n");
	status_of(status, note);
	check(strcmp(status, "Withheld (invalid config)") == 0,
		"invalid boot outcome stays withheld");
	check(strstr(status, "after reboot") == NULL,
		"invalid outcome is not reported as pending on");

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_MEDIA_ERR, 0);
	load("fast_ram = on\n");
	status_of(status, note);
	check(strcmp(status, "Disabled (SD error)") == 0,
		"SD error stays visible after a later on in the file");

	boot_fast_ram(ZZ_CFG_FAST_RAM_OUTCOME_TIMEOUT, 1);
	load("fast_ram = on\n");
	status_of(status, note);
	check(strcmp(status, "Withheld (boot timeout)") == 0,
		"boot timeout stays withheld");

	reset("int2 = off\nfast_ram = off\n");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "save INT2");
	check(strstr(settings_saved_message(), "off and on") != NULL,
		"INT2 needs a power cycle");
	settings_set(CFG_FAST_RAM, 1);
	check(settings_save() == FWUP_OK, "save Fast RAM after INT2");
	check(strstr(settings_saved_message(), "off and on") != NULL,
		"a later Fast RAM save keeps the earlier cold-start reminder");
	settings_set(CFG_INT2, 0);
	check(settings_save() == FWUP_OK, "restore INT6");
	check(settings_restart_fields() == CFG_BIT(CFG_FAST_RAM),
		"restoring INT6 leaves only the Fast RAM reminder");
	check(strstr(settings_system_note(), "Fast RAM: reboot.") != NULL,
		"system note says Fast RAM needs a reboot");
	check(strstr(settings_system_note(), "power-cycle") != NULL,
		"system note still says power-cycle for the other settings");
}

/* Gamma is a live field like the scanlines: the live value sits behind an
 * absent key, a slider move writes it explicitly, and it never asks for a
 * reboot. */
static void test_gamma_live_field(void)
{
	live_gamma = 180;
	reset("int2 = off\n");
	check(!cfg.edit.gamma_present && cfg.edit.gamma == 180,
		"absent gamma shows the live value");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "unrelated save succeeds");
	check(!has_line(card, "gamma = 1.80"),
		"live gamma default is not persisted unless edited");

	reset("int2 = off\n");
	settings_set(CFG_GAMMA, 180);
	check(settings_dirty_count() == 1, "explicit gamma over absent is dirty");
	check(settings_restart_fields() == 0, "gamma applies live, no reboot");
	check(settings_save() == FWUP_OK, "gamma save succeeds");
	check(has_line(card, "gamma = 1.80"), "edited gamma written");

	reset("gamma = 1.50\n");
	check(cfg.edit.gamma_present && cfg.edit.gamma == 150,
		"file gamma is loaded");
	settings_set(CFG_GAMMA, 180);
	settings_set(CFG_GAMMA, 150);
	check(settings_dirty_count() == 0,
		"moving gamma back to the saved value clears the edit");
	settings_set(CFG_GAMMA, 100);
	check(settings_save() == FWUP_OK, "identity gamma save succeeds");
	check(has_line(card, "gamma = 1.00"),
		"a chosen 1.00 is written explicitly");

	live_gamma = 0;
	reset("int2 = off\n");
	check(cfg.edit.gamma == 100,
		"a card without the gamma LUT defaults to identity");
	live_gamma = 180;
}

/* The RasterIX clock is live like gamma: the live policy sits behind an
 * absent key, a choice is written explicitly and needs no reboot. */
static void test_rasterix_clock_live_field(void)
{
	rasterix_supported = TRUE;
	live_rasterix = ZZ_CFG_RASTERIX_CLOCK_ALWAYS_ON |
		ZZ_CFG_RASTERIX_CLOCK_ASLEEP;
	reset("int2 = off\n");
	check(!cfg.edit.rasterix_clock_present && cfg.edit.rasterix_clock == 1,
		"absent key shows the live policy, not the sleep bit");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "unrelated save succeeds");
	check(strstr(card, "rasterix_clock") == NULL,
		"live policy is not persisted unless chosen");

	reset("rasterix_clock = on\n");
	settings_set(CFG_RASTERIX_CLOCK, 0);
	check(settings_dirty_count() == 1, "switching to Auto is dirty");
	check(settings_restart_fields() == 0, "RasterIX clock needs no reboot");
	settings_set(CFG_RASTERIX_CLOCK, 1);
	check(settings_dirty_count() == 0,
		"switching back to the saved choice clears the edit");
	settings_set(CFG_RASTERIX_CLOCK, 0);
	check(settings_save() == FWUP_OK, "Auto save succeeds");
	check(has_line(card, "rasterix_clock = auto"), "Auto written");
}

/* The CPU clock is live like the RasterIX clock: only the policy bits of
 * the live state show behind an absent key, and a choice needs no reboot.
 * The live state here is the one at 400 MHz, with a reserved bit set. */
static void test_cpu_clock_live_field(void)
{
	cpu_clock_supported = TRUE;
	live_cpu_clock = ZZ_CPU_CLOCK_AUTO | ZZ_CFG_CPU_CLOCK_LOW |
		ZZ_CFG_CPU_CLOCK_DEEP | 0x0100;
	reset("int2 = off\n");
	check(!cfg.edit.cpu_clock_present &&
		cfg.edit.cpu_clock == ZZ_CPU_CLOCK_AUTO,
		"absent key shows the live policy without the frequency bits");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "unrelated save succeeds");
	check(strstr(card, "cpu_clock") == NULL,
		"live CPU policy is not persisted unless chosen");

	reset("cpu_clock = performance\n");
	settings_set(CFG_CPU_CLOCK, ZZ_CPU_CLOCK_POWERSAVE);
	check(settings_dirty_count() == 1, "switching policy is dirty");
	check(settings_restart_fields() == 0, "CPU clock needs no reboot");
	settings_set(CFG_CPU_CLOCK, ZZ_CPU_CLOCK_PERFORMANCE);
	check(settings_dirty_count() == 0,
		"switching back to the saved policy clears the edit");
	settings_set(CFG_CPU_CLOCK, ZZ_CPU_CLOCK_POWERSAVE);
	check(settings_save() == FWUP_OK, "Power saving save succeeds");
	check(has_line(card, "cpu_clock = powersave"), "Power saving written");
	check(cfg.saved.cpu_clock_present &&
		cfg.saved.cpu_clock == ZZ_CPU_CLOCK_POWERSAVE,
		"reloaded model shows the saved policy");
}

/* The overclock is a boot-time key: absent means 667 MHz, a choice needs a
 * power cycle, going back to 667 removes the line, and an unrelated save
 * keeps a line that is there. */
static void test_cpu_overclock_field(void)
{
	reset("int2 = off\n");
	check(!cfg.edit.cpu_overclock_present &&
		cfg.edit.cpu_overclock == ZZCFG_CPU_OVERCLOCK_MIN,
		"absent key shows the boot clock");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "unrelated save succeeds");
	check(strstr(card, "cpu_overclock") == NULL,
		"the boot clock is not persisted unless chosen");

	settings_set(CFG_CPU_OVERCLOCK, 800);
	check(settings_dirty_count() == 1, "choosing a clock is dirty");
	check((settings_restart_fields() & CFG_POWER_CYCLE_FIELDS &
			CFG_BIT(CFG_CPU_OVERCLOCK)) != 0,
		"the overclock waits for a power cycle");
	settings_clear(CFG_CPU_OVERCLOCK);
	check(settings_dirty_count() == 0,
		"going back to the boot clock clears the edit");
	settings_set(CFG_CPU_OVERCLOCK, 800);
	check(settings_save() == FWUP_OK, "overclock save succeeds");
	check(has_line(card, "cpu_overclock = 800"), "overclock written");
	check(cfg.saved.cpu_overclock_present && cfg.saved.cpu_overclock == 800,
		"reloaded model shows the saved clock");
	check((settings_restart_fields() & CFG_BIT(CFG_CPU_OVERCLOCK)) != 0,
		"the saved overclock keeps the power cycle reminder");

	settings_set(CFG_INT2, 0);
	check(settings_save() == FWUP_OK, "a later unrelated save succeeds");
	check(has_line(card, "cpu_overclock = 800"),
		"an unrelated save keeps the overclock line");

	settings_clear(CFG_CPU_OVERCLOCK);
	check(settings_dirty_count() == 1, "removing the overclock is dirty");
	check(settings_save() == FWUP_OK, "removal save succeeds");
	check(strstr(card, "cpu_overclock") == NULL, "overclock line removed");
	check(!cfg.saved.cpu_overclock_present &&
		cfg.saved.cpu_overclock == ZZCFG_CPU_OVERCLOCK_MIN,
		"reloaded model is back at the boot clock");
}

/* The Zorro III write path is live like the clocks: the path in use shows
 * whatever the file says, a choice is written and needs no reboot, and a
 * save made on Safe keeps Safe. */
static void test_z3_write_live_field(void)
{
	z3_write_supported = TRUE;
	live_z3_write = ZZ_Z3_WRITE_FAST;
	reset("int2 = off\n");
	check(!cfg.edit.zorro3_write_present &&
		cfg.edit.zorro3_write == ZZ_Z3_WRITE_FAST,
		"absent key shows the write path in use");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "unrelated save succeeds");
	check(strstr(card, "zorro3_write") == NULL,
		"the default write path is not persisted unless chosen");

	/* On Safe without a line (an unsaved choice, a tool, or the firmware's
	 * fallback): the file boots on Fast, so Safe is an unsaved edit and a
	 * save made with nothing else to write still writes it. */
	live_z3_write = ZZ_Z3_WRITE_SAFE;
	reset("int2 = off\n");
	check(!cfg.saved.zorro3_write_present &&
		cfg.saved.zorro3_write == ZZ_Z3_WRITE_FAST,
		"the saved model is the file's, which boots on Fast");
	check(cfg.edit.zorro3_write == ZZ_Z3_WRITE_SAFE,
		"absent key shows Safe when the card is on it");
	check(settings_dirty_count() == 1,
		"a path the file does not boot on is an unsaved edit");
	check(settings_restart_fields() == 0, "write path needs no reboot");
	check(settings_save() == FWUP_OK, "save on Safe succeeds");
	check(has_line(card, "zorro3_write = safe"),
		"a save made on Safe writes the key");
	check(settings_dirty_count() == 0, "and leaves nothing unsaved");

	/* The file says Fast, the card is on Safe. */
	reset("zorro3_write = fast\n");
	check(cfg.edit.zorro3_write == ZZ_Z3_WRITE_SAFE,
		"the path in use shows over the file's");
	check(settings_dirty_count() == 1, "and is offered for saving");
	/* choosing Fast and Safe again in the gadget keeps it unsaved */
	live_z3_write = ZZ_Z3_WRITE_FAST;
	settings_z3_write_follow_live();
	check(settings_dirty_count() == 0, "Fast is what the file says");
	live_z3_write = ZZ_Z3_WRITE_SAFE;
	settings_z3_write_follow_live();
	check(settings_dirty_count() == 1, "Safe is still unsaved");

	/* The file says Safe, a tool switched the card to Fast while ZZTop
	 * was open: the model follows and Save would write what is shown. */
	reset("zorro3_write = safe\n");
	check(settings_dirty_count() == 0, "file and card agree on Safe");
	live_z3_write = ZZ_Z3_WRITE_FAST;
	settings_z3_write_follow_live();
	check(cfg.edit.zorro3_write == ZZ_Z3_WRITE_FAST &&
		settings_dirty_count() == 1,
		"an outside change shows and is unsaved");
	check(settings_save() == FWUP_OK, "save after an outside change");
	check(has_line(card, "zorro3_write = fast"), "writes the path shown");

	/* An explicit Fast replaces a Safe line; on a file without the key
	 * Fast needs no line. */
	live_z3_write = ZZ_Z3_WRITE_FAST;
	reset("int2 = off\n");
	check(settings_dirty_count() == 0, "Fast on a file without the key");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "unrelated save on Fast succeeds");
	check(strstr(card, "zorro3_write") == NULL,
		"Fast is not written to a file without the key");

	/* A line the firmware cannot use boots on Safe and is kept as Safe. */
	live_z3_write = ZZ_Z3_WRITE_SAFE;
	reset("zorro3_write = slow\n");
	check(settings_dirty_count() == 0, "an unusable line reads as Safe");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "save over an unusable line");
	check(has_line(card, "zorro3_write = safe"), "writes Safe");

	live_z3_write = ZZ_Z3_WRITE_FAST;
	reset("zorro3_write = fast\n");
	live_z3_write = ZZ_Z3_WRITE_SAFE;   /* the gadget writes the register */
	settings_z3_write_follow_live();
	check(settings_dirty_count() == 1, "switching to Safe is dirty");
	live_z3_write = ZZ_Z3_WRITE_FAST;
	settings_z3_write_follow_live();
	check(settings_dirty_count() == 0,
		"switching back to the saved path clears the edit");
	live_z3_write = ZZ_Z3_WRITE_SAFE;
	settings_z3_write_follow_live();
	check(settings_save() == FWUP_OK, "Safe save succeeds");
	check(has_line(card, "zorro3_write = safe"), "Safe written");
	check(cfg.saved.zorro3_write_present &&
		cfg.saved.zorro3_write == ZZ_Z3_WRITE_SAFE,
		"reloaded model shows the saved path");
	live_z3_write = ZZ_Z3_WRITE_FAST;
}

/* Fastest is a level of its own: it must reach the file and come back as
 * Fastest, and a card that runs Fast instead shows Fast. */
static void test_z3_write_fastest(void)
{
	z3_write_supported = TRUE;
	live_z3_write = ZZ_Z3_WRITE_FAST;
	reset("zorro3_write = fast\n");
	live_z3_write = ZZ_Z3_WRITE_FASTEST;  /* the gadget writes the register */
	settings_z3_write_follow_live();
	check(cfg.edit.zorro3_write == ZZ_Z3_WRITE_FASTEST &&
		settings_dirty_count() == 1,
		"choosing Fastest is an unsaved edit");
	check(settings_save() == FWUP_OK, "Fastest save succeeds");
	check(has_line(card, "zorro3_write = fastest"), "Fastest written");
	check(cfg.saved.zorro3_write == ZZ_Z3_WRITE_FASTEST &&
		cfg.edit.zorro3_write == ZZ_Z3_WRITE_FASTEST &&
		settings_dirty_count() == 0,
		"reloaded model shows Fastest");

	reset("zorro3_write = fastest\n");
	check(cfg.edit.zorro3_write == ZZ_Z3_WRITE_FASTEST &&
		settings_dirty_count() == 0,
		"a file and card on Fastest agree");

	/* A bitstream without the early write selects Fast for the file. */
	live_z3_write = ZZ_Z3_WRITE_FAST;
	reset("zorro3_write = fastest\n");
	check(cfg.edit.zorro3_write == ZZ_Z3_WRITE_FAST &&
		settings_dirty_count() == 1,
		"the level the card reports shows over the file's");
}

/* A card without these controls hides them but must keep the lines
 * through ordinary saves and the audio-save repair. */
static void test_live_keys_unsupported_preserved(void)
{
	struct settings_guard guard;

	rasterix_supported = FALSE;
	cpu_clock_supported = FALSE;
	z3_write_supported = FALSE;
	reset("int2 = off\nrasterix_clock = on\ncpu_clock = auto\n"
		"zorro3_write = safe\n");
	settings_set(CFG_INT2, 1);
	check(settings_save() == FWUP_OK, "save succeeds");
	check(has_line(card, "rasterix_clock = on"),
		"unsupported card keeps the RasterIX choice");
	check(has_line(card, "cpu_clock = auto"),
		"unsupported card keeps the CPU clock choice");
	check(has_line(card, "zorro3_write = safe"),
		"unsupported card keeps the write path choice");

	check(settings_guard_begin(&guard), "snapshot taken");
	card_set("int2 = on\naudio_baseline = 9248\n");
	check(settings_guard_end(&guard) == FWUP_OK, "guard repair saved");
	card_sync_saves();
	check(has_line(card, "rasterix_clock = on"),
		"audio Save rewrite does not drop the RasterIX choice");
	check(has_line(card, "cpu_clock = auto"),
		"audio Save rewrite does not drop the CPU clock choice");
	check(has_line(card, "zorro3_write = safe"),
		"audio Save rewrite does not drop the write path choice");
}

int main(void)
{
	test_dirty_tracks_value_not_touch();
	test_capture_restart();
	test_staged_crop_reset_restart();
	test_fast_ram_default_off_restart();
	test_hdmi_audio_cold_boot();
	test_invalid_system_fields();
	test_save_merges_over_fresh_card();
	test_untouched_absent_native_key_stays_absent();
	test_guard_restores_keys_reverted_by_audio_save();
	test_guard_leaves_untouched_file_alone();
	test_guard_refuses_unreadable_card();
	test_guard_survives_failed_post_save_read();
	test_fast_ram_status_shows_pending_after_save();
	test_gamma_live_field();
	test_rasterix_clock_live_field();
	test_cpu_clock_live_field();
	test_cpu_overclock_field();
	test_z3_write_live_field();
	test_z3_write_fastest();
	test_live_keys_unsupported_preserved();
	if (failures) {
		printf("zztop_settings_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("zztop_settings_test: PASS\n");
	return 0;
}
