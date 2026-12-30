/*
 * ZZTop ZZ9000.CFG editor model.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifdef ZZTOP_SETTINGS_TEST
/* Host tests: AmigaOS types plus in-memory ENV:/ENVARC: files. */
#include "zztop_settings_test_platform.h"
#else
#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#endif

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "fwup_client.h"
#include "settings.h"
#include "zz9000_gamma.h"

struct settings_state cfg;

/* One raw-text buffer for every read; reads and saves never overlap. */
static char raw_text[ZZCFG_MAX_SIZE + 1];

/* ------------------------------------------------------------------ */
/* Reading                                                             */

/* Editor defaults under the card file: what the hardware does when a
 * key is absent. Scanlines, gamma and the clock policies follow the live
 * hardware (the config applied them at boot; ZZScanlines, ZZGamma or a
 * previous session may have changed them). The Zorro III bus level is
 * what a file without the key boots on; settings_z3_write_follow_live
 * brings in the level the card is on. */
static void values_defaults(struct zzcfg_values *v)
{
	memset(v, 0, sizeof(*v));
	v->videocap_profile = ZZCFG_VCAP_FULL_60;
	v->use_videocap_profile_key =
		board_has_cap(ZZ_FW_CAP_VIDEOCAP_PROFILE) ? 1 : 0;
	v->firmware_capabilities = board.fw_caps;
	v->videocap_crop_h = ZZCFG_VIDEOCAP_CROP_H_COMPAT;
	v->videocap_crop_v = ZZCFG_VIDEOCAP_CROP_V_COMPAT;
	v->scanline_mode = board_scanline_mode();
	v->scanline_parity = board_scanline_parity();
	v->gamma = board_gamma();
	if (!v->gamma)
		v->gamma = ZZGAMMA_HUNDREDTHS_IDENTITY;
	/* ZZ9000.card enables both when the key is absent, and the
	 * generator writes every supported key. */
	v->offscreen_bitmaps = 1;
	v->video_overlay = 1;
	v->rasterix_clock =
		(board_rasterix_clock() & ZZ_CFG_RASTERIX_CLOCK_ALWAYS_ON) ? 1 : 0;
	v->cpu_clock = board_cpu_clock() & ZZ_CFG_CPU_CLOCK_POLICY_MASK;
	v->cpu_overclock = ZZCFG_CPU_OVERCLOCK_MIN;
	v->zorro3_write = ZZ_Z3_WRITE_FAST;
}

/* Fresh read of the card file into v. Returns the ZZ_CFG_FILE_* status;
 * v holds defaults for anything the file does not set. */
static UWORD read_card(struct zzcfg_values *v, UWORD *bytes,
	BOOL apply_boot_outcome)
{
	UWORD st = ZZ_CFG_FILE_IDLE, len = 0;

	values_defaults(v);
	if (cfg.supported) {
		st = zzcfg_read_raw((ULONG)board.regs, raw_text,
			sizeof(raw_text), &len);
		if (st == ZZ_CFG_FILE_OK)
			zzcfg_parse_text(raw_text, len, v);
		/* A configured-on Fast RAM that the boot gate rejected as
		 * malformed must not be rewritten as a clean preference by an
		 * unrelated save. */
		if (apply_boot_outcome)
			zzcfg_fast_ram_invalidate_withheld(v, cfg.fast_ram_outcome);
	}
	if (bytes) *bytes = len;
	return st;
}

static void fast_ram_scan(void)
{
	cfg.fast_ram_outcome = ZZ_CFG_FAST_RAM_OUTCOME_PENDING;
	cfg.fast_ram_state = ZZCFG_FAST_RAM_UNAVAILABLE;
	if (cfg.supported)
		cfg.fast_ram_state = zzcfg_fast_ram_effective_state(
			(ULONG)board.regs, &cfg.fast_ram_outcome);
}

void settings_load(void)
{
	cfg.supported = board_has_cfg();
	fast_ram_scan();
	cfg.read_status = read_card(&cfg.saved, &cfg.file_bytes, TRUE);
	cfg.edit = cfg.saved;
	cfg.dirty = 0;
	cfg.sample_live = FALSE;
	cfg.crop_live = FALSE;
	settings_z3_write_follow_live();
	settings_env_scan();
}

/* The bus level gadget shows the level the card is on. The file can ask
 * for another one: the user kept an unsaved choice, a tool changed the
 * level, the bitstream cannot run Fastest, or the firmware stayed on Safe
 * because it could not read the file or its line. Then the level in use is
 * an unsaved edit, so that Save offers it and writes it; without that a
 * save made on Safe could leave a file that boots on Fast. */
void settings_z3_write_follow_live(void)
{
	UWORD live;

	if (!board.has_z3_write)
		return;
	live = board_z3_write();
	if (live == cfg.saved.zorro3_write)
		settings_reset(CFG_Z3_WRITE);
	else
		settings_set(CFG_Z3_WRITE, live);
}

/* ------------------------------------------------------------------ */
/* Field access                                                        */

BOOL settings_present(const struct zzcfg_values *v, enum cfg_field f)
{
	switch (f) {
	case CFG_PROFILE:     return v->videocap_profile_present != 0;
	case CFG_SAMPLE:      return v->videocap_sample_present != 0;
	case CFG_SCAN_MODE:   return v->scanline_mode_present != 0;
	case CFG_SCAN_PARITY: return v->scanline_parity_present != 0;
	case CFG_GAMMA:       return v->gamma_present != 0;
	case CFG_RASTERIX_CLOCK: return v->rasterix_clock_present != 0;
	case CFG_CPU_CLOCK:   return v->cpu_clock_present != 0;
	case CFG_Z3_WRITE:    return v->zorro3_write_present != 0;
	case CFG_CPU_OVERCLOCK: return v->cpu_overclock_present != 0;
	case CFG_CROP_H:      return v->videocap_crop_h_present != 0;
	case CFG_CROP_V:      return v->videocap_crop_v_present != 0;
	case CFG_PHASE_E7M:   return v->videocap_phase_present != 0;
	case CFG_PHASE_C28:   return v->videocap_c28_phase_present != 0;
	case CFG_WIDTH:       return v->videocap_width_present != 0;
	case CFG_HEIGHT:      return v->videocap_height_present != 0;
	case CFG_MAC:         return v->mac[0] != '\0';
	case CFG_HDF:         return v->hdf[0] != '\0';
	case CFG_HDMI_AUDIO:  return v->hdmi_audio_present != 0;
	case CFG_FAST_RAM:    return v->fast_ram_present && !v->fast_ram_invalid;
	default:              return TRUE;    /* always written */
	}
}

LONG settings_value(const struct zzcfg_values *v, enum cfg_field f)
{
	switch (f) {
	case CFG_PROFILE:     return v->videocap_profile;
	case CFG_SAMPLE:      return v->videocap_sample;
	case CFG_SCAN_MODE:   return v->scanline_mode;
	case CFG_SCAN_PARITY: return v->scanline_parity;
	case CFG_GAMMA:       return v->gamma;
	case CFG_RASTERIX_CLOCK: return v->rasterix_clock;
	case CFG_CPU_CLOCK:   return v->cpu_clock;
	case CFG_Z3_WRITE:    return v->zorro3_write;
	case CFG_CPU_OVERCLOCK: return v->cpu_overclock;
	case CFG_CROP_H:      return v->videocap_crop_h;
	case CFG_CROP_V:      return v->videocap_crop_v;
	case CFG_PHASE_E7M:   return v->videocap_phase;
	case CFG_PHASE_C28:   return v->videocap_c28_phase;
	case CFG_WIDTH:       return v->videocap_width;
	case CFG_HEIGHT:      return v->videocap_height;
	case CFG_INT2:        return v->int2;
	case CFG_OFFSCREEN:   return v->offscreen_bitmaps;
	case CFG_OVERLAY:     return v->video_overlay;
	case CFG_HDMI_AUDIO:  return v->hdmi_audio;
	case CFG_FAST_RAM:    return v->fast_ram;
	default:              return 0;
	}
}

static BOOL field_equal(const struct zzcfg_values *a,
	const struct zzcfg_values *b, enum cfg_field f)
{
	switch (f) {
	case CFG_MAC:
		return strcmp(a->mac, b->mac) == 0;
	case CFG_HDF:
		return strcmp(a->hdf, b->hdf) == 0;
	case CFG_FAST_RAM:
		return a->fast_ram_present == b->fast_ram_present &&
			a->fast_ram_invalid == b->fast_ram_invalid &&
			(!a->fast_ram_present || a->fast_ram == b->fast_ram);
	default:
		if (settings_present(a, f) != settings_present(b, f))
			return FALSE;
		/* Two absent keys are the same setting whatever value the
		 * editor holds behind them. */
		if (!settings_present(a, f)) return TRUE;
		return settings_value(a, f) == settings_value(b, f);
	}
}

/* Copy one field (value and presence) from src to dst. */
static void field_copy(struct zzcfg_values *dst,
	const struct zzcfg_values *src, enum cfg_field f)
{
	switch (f) {
	case CFG_PROFILE:
		dst->videocap_profile = src->videocap_profile;
		dst->videocap_profile_present = src->videocap_profile_present;
		break;
	case CFG_SAMPLE:
		dst->videocap_sample = src->videocap_sample;
		dst->videocap_sample_present = src->videocap_sample_present;
		break;
	case CFG_SCAN_MODE:
		dst->scanline_mode = src->scanline_mode;
		dst->scanline_mode_present = src->scanline_mode_present;
		break;
	case CFG_SCAN_PARITY:
		dst->scanline_parity = src->scanline_parity;
		dst->scanline_parity_present = src->scanline_parity_present;
		break;
	case CFG_GAMMA:
		dst->gamma = src->gamma;
		dst->gamma_present = src->gamma_present;
		break;
	case CFG_RASTERIX_CLOCK:
		dst->rasterix_clock = src->rasterix_clock;
		dst->rasterix_clock_present = src->rasterix_clock_present;
		break;
	case CFG_CPU_CLOCK:
		dst->cpu_clock = src->cpu_clock;
		dst->cpu_clock_present = src->cpu_clock_present;
		break;
	case CFG_Z3_WRITE:
		dst->zorro3_write = src->zorro3_write;
		dst->zorro3_write_present = src->zorro3_write_present;
		break;
	case CFG_CPU_OVERCLOCK:
		dst->cpu_overclock = src->cpu_overclock;
		dst->cpu_overclock_present = src->cpu_overclock_present;
		break;
	case CFG_HDMI_AUDIO:
		dst->hdmi_audio = src->hdmi_audio;
		dst->hdmi_audio_present = src->hdmi_audio_present;
		break;
	case CFG_CROP_H:
		dst->videocap_crop_h = src->videocap_crop_h;
		dst->videocap_crop_h_present = src->videocap_crop_h_present;
		break;
	case CFG_CROP_V:
		dst->videocap_crop_v = src->videocap_crop_v;
		dst->videocap_crop_v_present = src->videocap_crop_v_present;
		break;
	case CFG_PHASE_E7M:
		dst->videocap_phase = src->videocap_phase;
		dst->videocap_phase_present = src->videocap_phase_present;
		break;
	case CFG_PHASE_C28:
		dst->videocap_c28_phase = src->videocap_c28_phase;
		dst->videocap_c28_phase_present =
			src->videocap_c28_phase_present;
		break;
	case CFG_WIDTH:
		dst->videocap_width = src->videocap_width;
		dst->videocap_width_present = src->videocap_width_present;
		break;
	case CFG_HEIGHT:
		dst->videocap_height = src->videocap_height;
		dst->videocap_height_present = src->videocap_height_present;
		break;
	case CFG_INT2:
		dst->int2 = src->int2;
		break;
	case CFG_MAC:
		memcpy(dst->mac, src->mac, sizeof(dst->mac));
		break;
	case CFG_HDF:
		memcpy(dst->hdf, src->hdf, sizeof(dst->hdf));
		break;
	case CFG_OFFSCREEN:
		dst->offscreen_bitmaps = src->offscreen_bitmaps;
		break;
	case CFG_OVERLAY:
		dst->video_overlay = src->video_overlay;
		break;
	case CFG_FAST_RAM:
		dst->fast_ram = src->fast_ram;
		dst->fast_ram_present = src->fast_ram_present;
		dst->fast_ram_invalid = src->fast_ram_invalid;
		break;
	default:
		break;
	}
}

/* A changed edit is not on the card until video.c says so. */
static void drop_live_ack(enum cfg_field f)
{
	if (f == CFG_SAMPLE)
		cfg.sample_live = FALSE;
	if (f == CFG_CROP_H || f == CFG_CROP_V)
		cfg.crop_live = FALSE;
}

static void update_dirty(enum cfg_field f)
{
	drop_live_ack(f);
	if (field_equal(&cfg.edit, &cfg.saved, f))
		cfg.dirty &= ~CFG_BIT(f);
	else
		cfg.dirty |= CFG_BIT(f);
}

void settings_set(enum cfg_field f, LONG value)
{
	struct zzcfg_values *v = &cfg.edit;

	switch (f) {
	case CFG_PROFILE:
		v->videocap_profile = (UWORD)value;
		v->videocap_profile_present = 1;
		break;
	case CFG_SAMPLE:
		v->videocap_sample = (UWORD)value;
		v->videocap_sample_present = 1;
		break;
	case CFG_SCAN_MODE:
		v->scanline_mode = (UWORD)value;
		v->scanline_mode_present = 1;
		break;
	case CFG_SCAN_PARITY:
		v->scanline_parity = (UWORD)value;
		v->scanline_parity_present = 1;
		break;
	case CFG_GAMMA:
		v->gamma = (UWORD)value;
		v->gamma_present = 1;
		break;
	case CFG_RASTERIX_CLOCK:
		v->rasterix_clock = value ? 1 : 0;
		v->rasterix_clock_present = 1;
		break;
	case CFG_CPU_CLOCK:
		v->cpu_clock = (UWORD)value;
		v->cpu_clock_present = 1;
		break;
	case CFG_Z3_WRITE:
		v->zorro3_write = (UWORD)value;
		v->zorro3_write_present = 1;
		break;
	case CFG_CPU_OVERCLOCK:
		v->cpu_overclock = (UWORD)value;
		v->cpu_overclock_present = 1;
		break;
	case CFG_HDMI_AUDIO:
		v->hdmi_audio = value ? 1 : 0;
		v->hdmi_audio_present = 1;
		break;
	case CFG_CROP_H:
		v->videocap_crop_h = (UWORD)value;
		v->videocap_crop_h_present = 1;
		break;
	case CFG_CROP_V:
		v->videocap_crop_v = (UWORD)value;
		v->videocap_crop_v_present = 1;
		break;
	case CFG_PHASE_E7M:
		v->videocap_phase = (WORD)value;
		v->videocap_phase_present = 1;
		break;
	case CFG_PHASE_C28:
		v->videocap_c28_phase = (WORD)value;
		v->videocap_c28_phase_present = 1;
		break;
	case CFG_WIDTH:
		v->videocap_width = (UWORD)value;
		v->videocap_width_present = 1;
		break;
	case CFG_HEIGHT:
		v->videocap_height = (UWORD)value;
		v->videocap_height_present = 1;
		break;
	case CFG_INT2:
		v->int2 = value ? 1 : 0;
		break;
	case CFG_OFFSCREEN:
		v->offscreen_bitmaps = value ? 1 : 0;
		break;
	case CFG_OVERLAY:
		v->video_overlay = value ? 1 : 0;
		break;
	case CFG_FAST_RAM:
		v->fast_ram = value ? 1 : 0;
		v->fast_ram_present = 1;
		v->fast_ram_invalid = 0;
		break;
	default:
		return;
	}
	update_dirty(f);
}

void settings_set_text(enum cfg_field f, const char *text)
{
	switch (f) {
	case CFG_MAC:
		snprintf(cfg.edit.mac, sizeof(cfg.edit.mac), "%s", text);
		break;
	case CFG_HDF:
		snprintf(cfg.edit.hdf, sizeof(cfg.edit.hdf), "%s", text);
		break;
	default:
		return;
	}
	update_dirty(f);
}

void settings_clear(enum cfg_field f)
{
	struct zzcfg_values *v = &cfg.edit;

	switch (f) {
	case CFG_PROFILE:     v->videocap_profile_present = 0; break;
	case CFG_SAMPLE:      v->videocap_sample_present = 0; break;
	case CFG_SCAN_MODE:   v->scanline_mode_present = 0; break;
	case CFG_SCAN_PARITY: v->scanline_parity_present = 0; break;
	case CFG_GAMMA:       v->gamma_present = 0; break;
	case CFG_RASTERIX_CLOCK: v->rasterix_clock_present = 0; break;
	case CFG_CPU_CLOCK:   v->cpu_clock_present = 0; break;
	case CFG_Z3_WRITE:    v->zorro3_write_present = 0; break;
	case CFG_CPU_OVERCLOCK:
		v->cpu_overclock = ZZCFG_CPU_OVERCLOCK_MIN;
		v->cpu_overclock_present = 0;
		break;
	case CFG_HDMI_AUDIO:
		v->hdmi_audio = 0;
		v->hdmi_audio_present = 0;
		break;
	case CFG_CROP_H:      v->videocap_crop_h_present = 0; break;
	case CFG_CROP_V:      v->videocap_crop_v_present = 0; break;
	case CFG_PHASE_E7M:   v->videocap_phase_present = 0; break;
	case CFG_PHASE_C28:   v->videocap_c28_phase_present = 0; break;
	case CFG_WIDTH:       v->videocap_width_present = 0; break;
	case CFG_HEIGHT:      v->videocap_height_present = 0; break;
	case CFG_MAC:         v->mac[0] = '\0'; break;
	case CFG_HDF:         v->hdf[0] = '\0'; break;
	case CFG_FAST_RAM:
		v->fast_ram_present = 0;
		v->fast_ram_invalid = 0;
		break;
	default:
		return;
	}
	update_dirty(f);
}

void settings_reset(enum cfg_field f)
{
	drop_live_ack(f);
	field_copy(&cfg.edit, &cfg.saved, f);
	cfg.dirty &= ~CFG_BIT(f);
}

static UWORD count_bits(ULONG bits)
{
	UWORD n = 0;

	while (bits) {
		n += (UWORD)(bits & 1);
		bits >>= 1;
	}
	return n;
}

UWORD settings_dirty_count(void)
{
	return count_bits(cfg.dirty);
}

/* Crop axes the card already runs, which no restart can be owed for. */
static ULONG live_crop_fields(void)
{
	return cfg.crop_live ? CFG_BIT(CFG_CROP_H) | CFG_BIT(CFG_CROP_V) : 0;
}

static ULONG staged_restart_fields(void)
{
	ULONG fields = CFG_POWER_CYCLE_FIELDS | CFG_BIT(CFG_FAST_RAM) |
		CFG_BIT(CFG_CROP_H) | CFG_BIT(CFG_CROP_V);

	if (!cfg.sample_live)
		fields |= CFG_BIT(CFG_SAMPLE);
	if (!cfg.live_capture)
		fields |= CFG_BIT(CFG_WIDTH) | CFG_BIT(CFG_HEIGHT) |
			CFG_BIT(CFG_PHASE_E7M) | CFG_BIT(CFG_PHASE_C28);
	return cfg.dirty & fields & ~live_crop_fields();
}

ULONG settings_restart_fields(void)
{
	ULONG staged = staged_restart_fields();

	/* Default and explicit Off differ on disk but both select DVI. */
	if (cfg.edit.hdmi_audio == cfg.saved.hdmi_audio)
		staged &= ~CFG_BIT(CFG_HDMI_AUDIO);
	return (cfg.restart & ~live_crop_fields()) | staged;
}

const char *settings_system_note(void)
{
	if (!cfg.supported)
		return "These settings need firmware 2.3+.";
	if (board.has_z3_write)
		return "Z3: live. Fast RAM: reboot. Others: power-cycle.";
	return "Other settings: power-cycle. Fast RAM: reboot.";
}

static const char *fast_ram_outcome_text(UWORD outcome)
{
	switch (outcome) {
	case ZZ_CFG_FAST_RAM_OUTCOME_OFF:       return "off";
	case ZZ_CFG_FAST_RAM_OUTCOME_ABSENT:    return "not configured";
	case ZZ_CFG_FAST_RAM_OUTCOME_INVALID:   return "invalid config";
	case ZZ_CFG_FAST_RAM_OUTCOME_TRUNCATED: return "truncated config";
	case ZZ_CFG_FAST_RAM_OUTCOME_MEDIA_ERR: return "SD error";
	case ZZ_CFG_FAST_RAM_OUTCOME_TIMEOUT:   return "boot timeout";
	default:                                return "boot gate";
	}
}

static int fast_ram_saved_on(void)
{
	return cfg.saved.fast_ram_present && !cfg.saved.fast_ram_invalid &&
		cfg.saved.fast_ram;
}

/* A read failure or a poisoned line. OFF and ABSENT are clean decisions. */
static int fast_ram_outcome_failed(UWORD outcome)
{
	return outcome == ZZ_CFG_FAST_RAM_OUTCOME_INVALID ||
		outcome == ZZ_CFG_FAST_RAM_OUTCOME_TRUNCATED ||
		outcome == ZZ_CFG_FAST_RAM_OUTCOME_MEDIA_ERR ||
		outcome == ZZ_CFG_FAST_RAM_OUTCOME_TIMEOUT;
}

void settings_fast_ram_status(char *status, UWORD status_size,
	char *note, UWORD note_size)
{
	if (note && note_size)
		note[0] = '\0';
	if (!status || status_size == 0)
		return;
	status[0] = '\0';

	if (!cfg.supported) {
		snprintf(status, status_size, "%s",
			"Unavailable (no config support)");
		return;
	}
	if (cfg.fast_ram_state == ZZCFG_FAST_RAM_UNAVAILABLE) {
		snprintf(status, status_size, "%s",
			"Unavailable on this firmware");
		if (note && note_size)
			snprintf(note, note_size, "%s",
				"Fast RAM needs FW boot gate support.");
		return;
	}
	/* The outcome register is the last boot. Fail-closed results stay
	 * visible even if the file has since been rewritten. */
	if (cfg.fast_ram_state == ZZCFG_FAST_RAM_WITHHELD ||
			fast_ram_outcome_failed(cfg.fast_ram_outcome)) {
		if (cfg.fast_ram_state == ZZCFG_FAST_RAM_WITHHELD) {
			snprintf(status, status_size, "Withheld (%s)",
				fast_ram_outcome_text(cfg.fast_ram_outcome));
			if (note && note_size)
				snprintf(note, note_size, "%s",
					"Boot gate withheld memory for safety.");
		} else {
			snprintf(status, status_size, "Disabled (%s)",
				fast_ram_outcome_text(cfg.fast_ram_outcome));
		}
		return;
	}
	if (note && note_size)
		snprintf(note, note_size, "%s", "Takes effect after reboot.");
	if (cfg.fast_ram_state == ZZCFG_FAST_RAM_ENABLED) {
		if (fast_ram_saved_on())
			snprintf(status, status_size, "On%s",
				cfg.fast_ram_outcome == ZZ_CFG_FAST_RAM_OUTCOME_BAK_ON ?
				" (backup)" : "");
		else
			snprintf(status, status_size, "%s",
				"On now; off after reboot");
		return;
	}
	if (cfg.fast_ram_outcome != ZZ_CFG_FAST_RAM_OUTCOME_OFF &&
			cfg.fast_ram_outcome != ZZ_CFG_FAST_RAM_OUTCOME_ABSENT) {
		snprintf(status, status_size, "Disabled (%s)",
			fast_ram_outcome_text(cfg.fast_ram_outcome));
		return;
	}
	if (fast_ram_saved_on()) {
		snprintf(status, status_size, "%s", "Off now; on after reboot");
		return;
	}
	if (cfg.fast_ram_outcome == ZZ_CFG_FAST_RAM_OUTCOME_OFF) {
		snprintf(status, status_size, "%s", "Off");
		return;
	}
	snprintf(status, status_size, "Disabled (%s)",
		fast_ram_outcome_text(cfg.fast_ram_outcome));
}

const char *settings_saved_message(void)
{
	if (cfg.restart & ~CFG_BIT(CFG_FAST_RAM))
		return "Saved. Switch the Amiga off and on to apply.";
	if (cfg.restart)
		return "Saved. Reboot to apply Fast RAM.";
	return "Saved.";
}

/* ------------------------------------------------------------------ */
/* Validation and save                                                 */

BOOL settings_mac_valid(const char *s)
{
	int i, j;

	for (i = 0; i < 6; i++) {
		for (j = 0; j < 2; j++) {
			char c = s[i * 3 + j];
			if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
					(c >= 'A' && c <= 'F')))
				return FALSE;
		}
		if (i < 5 && s[i * 3 + 2] != ':' && s[i * 3 + 2] != '-')
			return FALSE;
	}
	return s[ZZCFG_MAC_CHARS] == '\0';
}

BOOL settings_validate(enum cfg_field *bad, char *msg, UWORD size)
{
	if ((cfg.dirty & CFG_BIT(CFG_MAC)) && cfg.edit.mac[0] &&
			!settings_mac_valid(cfg.edit.mac)) {
		*bad = CFG_MAC;
		snprintf(msg, size, "MAC: use the format 00:11:22:33:44:55");
		return FALSE;
	}
	/* Firmware hdf rules (not the FWUP name rules): a name the firmware
	 * rejects is silently ignored at the next cold boot. */
	if ((cfg.dirty & CFG_BIT(CFG_HDF)) && cfg.edit.hdf[0] &&
			!zzcfg_hdf_name_valid(cfg.edit.hdf)) {
		*bad = CFG_HDF;
		snprintf(msg, size, "SD image: enter a file name without a path.");
		return FALSE;
	}
	return TRUE;
}

static struct zzcfg_values save_values;

/* Fast RAM and HDMI audio default to off. A poisoned Fast RAM line
 * stays different from a clean one. */
static BOOL restart_equal(const struct zzcfg_values *a,
	const struct zzcfg_values *b, enum cfg_field f)
{
	if (f == CFG_HDMI_AUDIO)
		return a->hdmi_audio == b->hdmi_audio;
	if (f == CFG_FAST_RAM && !a->fast_ram_invalid && !b->fast_ram_invalid)
		return (a->fast_ram_present && a->fast_ram) ==
			(b->fast_ram_present && b->fast_ram);
	return field_equal(a, b, f);
}

/* Only track fields ZZTop actually wrote. Saving the old value again
 * cancels that reminder, without clearing other pending restarts. */
static void remember_restart(void)
{
	static struct zzcfg_values before;
	ULONG staged = staged_restart_fields();
	enum cfg_field f;

	cfg.restart &= ~(cfg.dirty | live_crop_fields()) | staged;
	for (f = 0; f < CFG_FIELD_COUNT; f++) {
		if (!(staged & CFG_BIT(f)))
			continue;
		if (!(cfg.restart & CFG_BIT(f)))
			field_copy(&before, &cfg.saved, f);
		if (restart_equal(&before, &cfg.edit, f))
			cfg.restart &= ~CFG_BIT(f);
		else
			cfg.restart |= CFG_BIT(f);
	}
}

UWORD settings_save(void)
{
	UWORD st, f;

	if (!cfg.supported) return FWUP_ERR_UNKNOWN;
	st = read_card(&save_values, NULL, TRUE);
	if (st != ZZ_CFG_FILE_OK && st != ZZ_CFG_FILE_NO_FILE)
		return FWUP_ERR_OPEN;
	for (f = 0; f < CFG_FIELD_COUNT; f++)
		if (cfg.dirty & CFG_BIT(f))
			field_copy(&save_values, &cfg.edit, (enum cfg_field)f);
	st = zzcfg_save((ULONG)board.regs, &save_values);
	if (st == FWUP_OK) {
		remember_restart();
		settings_load();
	}
	return st;
}

/* ------------------------------------------------------------------ */
/* ENV overrides                                                       */

static BOOL env_exists(const char *path)
{
	BPTR f = Open((CONST_STRPTR)path, MODE_OLDFILE);

	if (!f) return FALSE;
	Close(f);
	return TRUE;
}

static BOOL env_read_mac(char *out, UWORD size)
{
	BPTR f = Open((CONST_STRPTR)"ENV:ZZ9K_MAC", MODE_OLDFILE);
	LONG n;

	if (!f) return FALSE;
	n = Read(f, out, size - 1);
	Close(f);
	if (n < ZZCFG_MAC_CHARS) return FALSE;
	out[ZZCFG_MAC_CHARS] = '\0';
	return settings_mac_valid(out);
}

void settings_env_scan(void)
{
	UWORD pal_mode, full, vsync;
	BOOL native = FALSE;

	cfg.env = 0;
	if (env_exists("ENV:ZZ9K_INT2")) cfg.env |= CFG_ENV_INT2;
	if (env_read_mac(cfg.env_mac, sizeof(cfg.env_mac)))
		cfg.env |= CFG_ENV_MAC;

	/* Legacy native-video switches select a capture path through the
	 * lossy legacy tuple. */
	zzcfg_profile_to_legacy(cfg.saved.videocap_profile, &pal_mode, &full,
		&vsync);
	if (env_exists("ENV:ZZ9000-VCAP-800x600")) {
		pal_mode = 0;
		full = 0;
		native = TRUE;
	}
	if (env_exists("ENV:ZZ9000-NS-VSYNC")) {
		vsync = 1;
		native = TRUE;
	} else if (env_exists("ENV:ZZ9000-NS-VSYNC-NTSC")) {
		vsync = 2;
		native = TRUE;
	}
	if (native) {
		cfg.env |= CFG_ENV_NATIVE;
		cfg.env_profile = zzcfg_profile_from_legacy(pal_mode, full, vsync);
	}
}

/* Native-video overrides are adopted through video_set_profile(), which
 * also clears crop measured on the old capture grid. */
void settings_env_adopt(UWORD which)
{
	settings_env_scan();
	if ((which & CFG_ENV_INT2) && (cfg.env & CFG_ENV_INT2))
		settings_set(CFG_INT2, 1);
	if ((which & CFG_ENV_MAC) && (cfg.env & CFG_ENV_MAC))
		settings_set_text(CFG_MAC, cfg.env_mac);
}

static const char *const env_names_int2[] = { "ZZ9K_INT2", NULL };
static const char *const env_names_mac[] = { "ZZ9K_MAC", NULL };
static const char *const env_names_native[] = {
	"ZZ9000-VCAP-800x600", "ZZ9000-NS-VSYNC", "ZZ9000-NS-VSYNC-NTSC", NULL
};

static BOOL env_delete(const char *const *names)
{
	char path[40];
	BOOL ok = TRUE;
	int i;

	for (i = 0; names[i]; i++) {
		snprintf(path, sizeof(path), "ENVARC:%s", names[i]);
		if (env_exists(path) && !DeleteFile((STRPTR)path)) ok = FALSE;
		snprintf(path, sizeof(path), "ENV:%s", names[i]);
		if (env_exists(path) && !DeleteFile((STRPTR)path)) ok = FALSE;
	}
	return ok;
}

BOOL settings_env_remove(UWORD which)
{
	BOOL ok = TRUE;

	if (which & CFG_ENV_INT2) ok &= env_delete(env_names_int2);
	if (which & CFG_ENV_MAC) ok &= env_delete(env_names_mac);
	if (which & CFG_ENV_NATIVE) ok &= env_delete(env_names_native);
	settings_env_scan();
	return ok;
}

/* ------------------------------------------------------------------ */
/* Firmware audio Save guard                                           */

static char guard_text_a[ZZCFG_MAX_SIZE];
static char guard_text_b[ZZCFG_MAX_SIZE];
static struct zzcfg_values guard_after;

BOOL settings_guard_begin(struct settings_guard *guard)
{
	UWORD st;

	guard->valid = FALSE;
	if (!cfg.supported) return TRUE;   /* no card file to protect */
	/* The boot-outcome Fast RAM rule applies here as in every other
	 * save: a repair must never write a withheld preference back clean. */
	st = read_card(&guard->before, NULL, TRUE);
	if (st == ZZ_CFG_FILE_NO_FILE) return TRUE;
	if (st != ZZ_CFG_FILE_OK) return FALSE;
	guard->valid = TRUE;
	return TRUE;
}

UWORD settings_guard_end(struct settings_guard *guard)
{
	const size_t audio = offsetof(struct zzcfg_values, audio_active);
	UWORD len_a, len_b, st;

	if (!guard->valid) return FWUP_OK;
	/* A failed read keeps the snapshot: the caller retries later. */
	if (read_card(&guard_after, NULL, TRUE) != ZZ_CFG_FILE_OK)
		return FWUP_ERR_OPEN;
	/* Keep everything before the audio block from the snapshot, take
	 * the audio block the firmware just wrote. */
	memcpy((UBYTE *)&guard->before + audio, (UBYTE *)&guard_after + audio,
		sizeof(struct zzcfg_values) - audio);
	len_a = zzcfg_generate(&guard->before, guard_text_a,
		sizeof(guard_text_a));
	len_b = zzcfg_generate(&guard_after, guard_text_b,
		sizeof(guard_text_b));
	st = FWUP_OK;
	if (len_a != len_b || memcmp(guard_text_a, guard_text_b, len_a) != 0)
		st = zzcfg_save((ULONG)board.regs, &guard->before);
	if (st == FWUP_OK) guard->valid = FALSE;
	return st;
}
