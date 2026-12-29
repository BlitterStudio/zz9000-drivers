/*
 * ZZTop GadTools Display page: output, scanlines, gamma and picture controls.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <exec/types.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <proto/gadtools.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "settings.h"
#include "video.h"
#include "gt.h"
#include "zz9000_gamma.h"

#define P GT_PAGE_DISPLAY

enum {
	G_OUTPUT = 1,
	G_REFRESH,
	G_MODE_NOTE,
	G_STATE_NOTE,
	G_ENV_USE,
	G_ENV_REMOVE,
	G_SCANLINES,
	G_PARITY,
	G_FRAMING,
	G_SAMPLING,
	G_ALIGN,
	G_FIND,
	G_AUTO,
	G_PICTURE_NOTE,
	G_PICTURE_NOTE2,
	G_GAMMA,
	G_GAMMA_VALUE
};

static const char *const output_names[] = {
	"1280x1024 - full detail",
	"1920x1080 - centered",
	"800x600 / 720x480 - filtered",
	"720x576 / 720x480 - filtered",
	NULL
};
static const char *const refresh_names[] = {
	"50 Hz",
	"60 Hz",
	"Match Amiga",
	"50 Hz PAL, 60 Hz NTSC",
	"PAL Amiga clock",
	"NTSC Amiga clock",
	NULL
};
/* The output names, short enough to name the mode an ENV: override sets. */
static const char *const env_output_names[] = {
	"1280x1024",
	"1920x1080",
	"800x600/480p",
	"720x576/480p"
};
static const char *const scan_names[] = {
	"Off",
	"Classic",
	"Soft",
	"Gradient",
	NULL
};
static const char *const parity_names[] = {
	"Darken odd lines",
	"Darken even lines",
	NULL
};

static struct Gadget *output_gadget;
static struct Gadget *refresh_gadget;
static struct Gadget *scan_gadget;
static struct Gadget *parity_gadget;
static struct Gadget *align_gadget;
static struct Gadget *find_gadget;
static struct Gadget *auto_gadget;
static struct Gadget *env_use_gadget;
static struct Gadget *env_remove_gadget;
static struct Gadget *mode_note_gadget;
static struct Gadget *state_note_gadget;
static struct Gadget *framing_gadget;
static struct Gadget *sampling_gadget;
static struct Gadget *picture_note_gadget;
static struct Gadget *picture_note2_gadget;
static struct Gadget *gamma_gadget;
static struct Gadget *gamma_value_gadget;

static UWORD output_map[ZZCFG_VCAP_OUTPUT_COUNT];
static UWORD refresh_map[ZZCFG_VCAP_REFRESH_COUNT];
static const char *output_choices[ZZCFG_VCAP_OUTPUT_COUNT + 1];
static const char *refresh_choices[ZZCFG_VCAP_REFRESH_COUNT + 1];
static UWORD output_count;
static UWORD refresh_count;

static char mode_note_text[128];
static char state_note_text[128];
/* The output and refresh the selectors show. They differ from the stored
 * profile when this firmware cannot produce it; changes start from what
 * the user sees, not from the unsupported stored value. */
static UWORD shown_output;
static UWORD shown_refresh;
static BOOL stored_unsupported;
static char framing_text[64];
static char sampling_text[64];
static char picture_note_text[128];
static char picture_note2_text[128];
static char action_text[128];
/* Gamma readout ("1.80", "Off", or why the slider is disabled). */
static char gamma_text[16];
/* Slider level last applied or shown; -1 forces the next sync to set it. */
static WORD gamma_level = -1;
static BOOL gamma_available;

/* Return the first supported refresh setting for one output mode. */
static UWORD first_refresh(UWORD output)
{
	UWORD refresh;

	for (refresh = 0; refresh < ZZCFG_VCAP_REFRESH_COUNT; refresh++) {
		if (zzcfg_profile_for_output_refresh(output, refresh, board.fw_caps) !=
			ZZCFG_VCAP_PROFILE_COUNT)
			return refresh;
	}
	return ZZCFG_VCAP_REFRESH_COUNT;
}

/* Find a model value in a compact cycle index map. */
static WORD map_index(const UWORD *map, UWORD count, UWORD value)
{
	UWORD index;

	for (index = 0; index < count; index++) {
		if (map[index] == value)
			return (WORD)index;
	}
	return -1;
}

/* Build the output cycle from firmware-supported output and refresh pairs. */
static void build_outputs(void)
{
	UWORD output;

	output_count = 0;
	for (output = 0; output < ZZCFG_VCAP_OUTPUT_COUNT; output++) {
		if (first_refresh(output) != ZZCFG_VCAP_REFRESH_COUNT) {
			output_map[output_count] = output;
			output_choices[output_count] = output_names[output];
			output_count++;
		}
	}
	output_choices[output_count] = NULL;
}

/* Build the refresh cycle for the selected output. */
static void build_refreshes(UWORD output)
{
	UWORD refresh;

	refresh_count = 0;
	for (refresh = 0; refresh < ZZCFG_VCAP_REFRESH_COUNT; refresh++) {
		if (zzcfg_profile_for_output_refresh(output, refresh, board.fw_caps) !=
			ZZCFG_VCAP_PROFILE_COUNT) {
			refresh_map[refresh_count] = refresh;
			refresh_choices[refresh_count] = refresh_names[refresh];
			refresh_count++;
		}
	}
	refresh_choices[refresh_count] = NULL;
}

/* Say what the cycles do not: the mode's detail and how its rate is set. */
static void mode_description(UWORD output, UWORD refresh)
{
	static const char *const detail[] = {
		"SuperHires detail.",
		"Centered native picture.",
		"PAL 800x600, NTSC 720x480.",
		"PAL 720x576, NTSC 720x480."
	};
	const char *rate = "Rate not measured.";

	if (refresh == ZZCFG_VCAP_REFRESH_MATCH_INPUT)
		rate = output == ZZCFG_VCAP_OUTPUT_FULL ?
			"Fixed rate near the Amiga's." : "Follows the Amiga raster.";
	snprintf(mode_note_text, sizeof(mode_note_text), "%s %s",
		output < ZZCFG_VCAP_OUTPUT_COUNT ? detail[output] : "", rate);
}

/* Rebuild dependent output controls and show their profile descriptions. */
static void sync_choices(void)
{
	UWORD profile = cfg.edit.videocap_profile;
	UWORD output = zzcfg_profile_output(profile);
	UWORD refresh = zzcfg_profile_refresh(profile);
	WORD output_index;
	WORD refresh_index;

	build_outputs();
	if (!output_count)
		return;
	output_index = map_index(output_map, output_count, output);
	stored_unsupported = output_index < 0;
	if (output_index < 0) {
		output = output_map[0];
		output_index = 0;
	}
	build_refreshes(output);
	GT_SetGadgetAttrs(output_gadget, gt_render_window(output_gadget), NULL,
		GTCY_Labels, (ULONG)output_choices,
		GTCY_Active, (ULONG)output_index,
		TAG_END);
	GT_SetGadgetAttrs(refresh_gadget, gt_render_window(refresh_gadget), NULL,
		GTCY_Labels, (ULONG)refresh_choices,
		TAG_END);
	refresh_index = map_index(refresh_map, refresh_count, refresh);
	if (refresh_index < 0) {
		stored_unsupported = TRUE;
		refresh = refresh_map[0];
		refresh_index = 0;
	}
	GT_SetGadgetAttrs(refresh_gadget, gt_render_window(refresh_gadget), NULL,
		GTCY_Active, (ULONG)refresh_index,
		TAG_END);
	shown_output = output;
	shown_refresh = refresh;
	mode_description(output, refresh);
}

/* Show when the output takes effect, or which ENV: override wins over it.
 * The override buttons are only on the page while there is one. */
static void sync_state(void)
{
	BOOL native = (cfg.env & CFG_ENV_NATIVE) != 0;
	BOOL pending = (cfg.dirty & CFG_BIT(CFG_PROFILE)) != 0;
	const char *mode = mode_note_text;
	const char *state = "";

	gt_page_set_shown(env_use_gadget, native);
	gt_page_set_shown(env_remove_gadget, native);
	gt_page_set_disabled(env_use_gadget, !cfg.supported);
	if (native) {
		UWORD output = zzcfg_profile_output(cfg.env_profile);
		UWORD refresh = zzcfg_profile_refresh(cfg.env_profile);

		if (output < ZZCFG_VCAP_OUTPUT_COUNT &&
			refresh < ZZCFG_VCAP_REFRESH_COUNT) {
			snprintf(state_note_text, sizeof(state_note_text),
				"ENV wins: %s, %s.", env_output_names[output],
				refresh_names[refresh]);
			mode = state_note_text;
		}
		if (!cfg.supported)
			state = "Copy needs firmware 2.3+.";
		else if (stored_unsupported)
			state = "Card output unsupported.";
		else if (pending)
			state = "Save to write to card.";
		else if (cfg.saved.videocap_profile == cfg.env_profile)
			state = "Card already has this.";
		else
			state = "Card file is overridden.";
	} else if (!cfg.supported) {
		state = "Output needs firmware 2.3+.";
	} else if (stored_unsupported) {
		state = "Choose a supported output.";
	} else if (pending) {
		state = "Save, then power off and on.";
	} else if (cfg.restart & CFG_BIT(CFG_PROFILE)) {
		state = "Saved. Power off and on.";
	}
	gt_page_set_text(mode_note_gadget, mode);
	gt_page_set_text(state_note_gadget, state);
}

/* Report a live change to a setting that Save can keep. */
static void live_status(enum cfg_field field)
{
	gt_status("%s", !cfg.supported ? "Live only. Saving needs firmware 2.3+." :
		(cfg.dirty & CFG_BIT(field)) ? "Live. Save to keep." :
		"Live. Matches saved.");
}

/* Refresh live framing, phase, and picture-action availability readouts. */
static void refresh_picture(void)
{
	struct zz_vcap_snapshot snapshot;
	int phase;
	BOOL ready;
	BOOL window_ready;
	BOOL find_ready;

	if (settings_present(&cfg.edit, CFG_CROP_H) ||
		settings_present(&cfg.edit, CFG_CROP_V)) {
		snprintf(framing_text, sizeof(framing_text), "Custom %ux%u (%ux%u)",
			(unsigned)cfg.edit.videocap_crop_h,
			(unsigned)cfg.edit.videocap_crop_v,
			video_snapshot(&snapshot) ? (unsigned)snapshot.effective_h : 0,
			video_snapshot(&snapshot) ? (unsigned)snapshot.effective_v : 0);
	} else {
		snprintf(framing_text, sizeof(framing_text), "%s", "Automatic");
	}
	if (video_phase_state(&phase, NULL, 0)) {
		snprintf(sampling_text, sizeof(sampling_text), "%s, phase %d",
			video_phase_domain() == ZZ_VCAP_PHASE_C28 ? "C28" : "E7M",
			phase);
	} else {
		snprintf(sampling_text, sizeof(sampling_text), "%s", "Automatic");
	}
	/* The first note explains the blocker of the most buttons, the second
	 * a further one; neither check may replace the other's reason. */
	ready = video_align_ready(picture_note_text, sizeof(picture_note_text));
	window_ready = ready && video_geometry_supported();
	picture_note2_text[0] = '\0';
	find_ready = ready && video_find_phase_ready(picture_note2_text,
		sizeof(picture_note2_text));
	gt_page_set_disabled(align_gadget, !ready);
	gt_page_set_disabled(find_gadget, !find_ready);
	gt_page_set_disabled(auto_gadget, !window_ready);
	if (ready && !window_ready) {
		snprintf(picture_note_text, sizeof(picture_note_text), "%s",
			"Reset picture needs capture window support.");
	} else if (ready) {
		if (find_ready)
			picture_note_text[0] = '\0';
		else
			snprintf(picture_note_text, sizeof(picture_note_text), "%s",
				picture_note2_text);
		snprintf(picture_note2_text, sizeof(picture_note2_text), "%s",
			"Reset picture: framing, size and phase.");
	}
	gt_page_set_text(framing_gadget, framing_text);
	gt_page_set_text(sampling_gadget, sampling_text);
	gt_page_set_text(picture_note_gadget, picture_note_text);
	gt_page_set_text(picture_note2_gadget, picture_note2_text);
}

/* Show the edited gamma, or disable the slider when the card has no
 * gamma LUT (config key 35 reads 0: old firmware or bitstream). */
static void gamma_sync(void)
{
	gamma_available = board_gamma() != 0;
	gt_page_set_disabled(gamma_gadget, !gamma_available);
	if (!gamma_available) {
		snprintf(gamma_text, sizeof(gamma_text), "%s", "Not available");
		gt_page_set_text(gamma_value_gadget, gamma_text);
		return;
	}
	gamma_level = (WORD)zzgamma_level_from_hundredths(cfg.edit.gamma);
	GT_SetGadgetAttrs(gamma_gadget, gt_render_window(gamma_gadget), NULL,
		GTSL_Level, (ULONG)gamma_level,
		TAG_END);
	zzgamma_format(cfg.edit.gamma, gamma_text);
	gt_page_set_text(gamma_value_gadget, gamma_text);
}

/* Apply a slider level live and stage it for Save, like the scanline
 * cycles: a chosen 1.00 is written as an explicit gamma = 1.00. */
static void gamma_apply(WORD level)
{
	UWORD hundredths;

	if (!gamma_available || level == gamma_level)
		return;
	hundredths = (UWORD)zzgamma_hundredths_from_level(level);
	gamma_level = level;
	board_set_gamma(hundredths);
	if (cfg.supported)
		settings_set(CFG_GAMMA, hundredths);
	zzgamma_format(hundredths, gamma_text);
	gt_page_set_text(gamma_value_gadget, gamma_text);
	if (board_gamma() != hundredths)
		gt_status("The card did not apply gamma %s", gamma_text);
	else
		live_status(CFG_GAMMA);
}

/* Create the compact, fixed display page gadget chain. */
static BOOL create(struct gt_page *page)
{
	struct gt_form f;
	static const char *const labels[] = { "Output", "Refresh", "Scanlines", "Gamma", NULL };
	WORD left, width, half, third;
	WORD scan_w, frame_lbl_w, samp_lbl_w;
	WORD gamma_val_w;
	WORD use_w, rem_w, env_note_w;
	struct NewGadget ng;
	struct TagItem gamma_tags[] = {
		{ GTSL_Min, 0 },
		{ GTSL_Max, ZZGAMMA_SLIDER_MAX_LEVEL },
		{ GTSL_Level, (ZZGAMMA_HUNDREDTHS_IDENTITY - ZZGAMMA_HUNDREDTHS_MIN) /
			ZZGAMMA_SLIDER_STEP },
		{ GA_RelVerify, TRUE },
		{ TAG_DONE, 0 }
	};
	struct TagItem frame_tags[] = {
		{ GTTX_Text, (ULONG)framing_text },
		{ GTTX_CopyText, TRUE },
		{ GTTX_Border, TRUE },
		{ GTTX_Clipped, TRUE },
		{ TAG_DONE, 0 }
	};
	struct TagItem samp_tags[] = {
		{ GTTX_Text, (ULONG)sampling_text },
		{ GTTX_CopyText, TRUE },
		{ GTTX_Border, TRUE },
		{ GTTX_Clipped, TRUE },
		{ TAG_DONE, 0 }
	};

	build_outputs();
	build_refreshes(output_count ? output_map[0] : 0);
	mode_note_text[0] = '\0';
	state_note_text[0] = '\0';
	framing_text[0] = '\0';
	sampling_text[0] = '\0';
	picture_note_text[0] = '\0';
	picture_note2_text[0] = '\0';
	gamma_text[0] = '\0';
	gamma_level = -1;

	gt_page_begin(page);
	gt_form_init(&f, page, labels);
	left = f.left;
	width = f.width;
	half = (WORD)((width - 8) / 2);
	third = (WORD)((width - 8) / 3);

	output_gadget = gt_form_cycle(&f, G_OUTPUT, 0, "Output", output_choices);
	refresh_gadget = gt_form_cycle(&f, G_REFRESH, 1, "Refresh", refresh_choices);
	mode_note_gadget = gt_add_note(page, G_MODE_NOTE, left, 2, width, mode_note_text);

	/* Row 3: activation or override instructions, with actions if needed. */
	use_w = gt_button_width("Copy value");
	rem_w = gt_button_width("Remove...");
	env_note_w = (WORD)(width - use_w - rem_w - 8);
	state_note_gadget = gt_add_note(page, G_STATE_NOTE, left, 3, env_note_w, "");
	env_use_gadget = gt_add_button(page, G_ENV_USE, (WORD)(left + env_note_w + 4), 3, use_w, "Copy value");
	env_remove_gadget = gt_add_button(page, G_ENV_REMOVE,
		(WORD)(left + env_note_w + use_w + 8), 3, rem_w, "Remove...");

	/* Row 4: Share one Scanlines label. Give the two cycles equal space
	 * beyond their widest choices, including room for the cycle arrows. */
	scan_w = (WORD)((f.ctrl_width - 8 + gt_max_text_width(scan_names) -
		gt_max_text_width(parity_names)) / 2);
	f.ctrl_width = scan_w;
	scan_gadget = gt_form_cycle(&f, G_SCANLINES, 4, "Scanlines", scan_names);
	f.ctrl_left += scan_w + 8;
	f.ctrl_width = (WORD)(left + width - f.ctrl_left);
	parity_gadget = gt_form_cycle(&f, G_PARITY, 4, NULL, parity_names);

	/* Row 5: Gamma slider and its readout */
	gamma_val_w = (WORD)(gt_text_width("Not available") +
		2 * MAX_WORD(6, gt_layout.font_x));
	memset(&ng, 0, sizeof(ng));
	ng.ng_LeftEdge = (WORD)(left + f.label_col);
	ng.ng_TopEdge = gt_row(5);
	ng.ng_Width = (WORD)(width - f.label_col - gamma_val_w - 8);
	ng.ng_Height = gt_layout.row_height;
	ng.ng_Flags = PLACETEXT_LEFT;
	ng.ng_GadgetText = (STRPTR)"Gamma";
	ng.ng_GadgetID = GT_GID(1, G_GAMMA);
	gamma_gadget = gt_page_add(page, SLIDER_KIND, &ng, gamma_tags);
	gamma_value_gadget = gt_add_note(page, G_GAMMA_VALUE,
		(WORD)(left + width - gamma_val_w), 5, gamma_val_w, gamma_text);

	/* Row 7: Picture readouts (Framing & Sampling) */
	frame_lbl_w = (WORD)(gt_text_width("Framing") + MAX_WORD(6, gt_layout.font_x));
	samp_lbl_w = (WORD)(gt_text_width("Sampling") + MAX_WORD(6, gt_layout.font_x));
	ng.ng_LeftEdge = (WORD)(left + frame_lbl_w);
	ng.ng_TopEdge = gt_row(7);
	ng.ng_Width = (WORD)(half - frame_lbl_w);
	ng.ng_GadgetText = (STRPTR)"Framing";
	ng.ng_GadgetID = GT_GID(1, G_FRAMING);
	framing_gadget = gt_page_add(page, TEXT_KIND, &ng, frame_tags);

	ng.ng_LeftEdge = (WORD)(left + half + 8 + samp_lbl_w);
	ng.ng_Width = (WORD)(half - samp_lbl_w);
	ng.ng_GadgetText = (STRPTR)"Sampling";
	ng.ng_GadgetID = GT_GID(1, G_SAMPLING);
	sampling_gadget = gt_page_add(page, TEXT_KIND, &ng, samp_tags);

	/* Row 8: Buttons */
	align_gadget = gt_add_button(page, G_ALIGN, left, 8, third, "Align picture...");
	find_gadget = gt_add_button(page, G_FIND, (WORD)(left + third + 4), 8, third, "Find phase...");
	auto_gadget = gt_add_button(page, G_AUTO, (WORD)(left + third * 2 + 8),
		8, (WORD)(width - third * 2 - 8), "Reset picture");

	/* Rows 9 and 10: Picture notes */
	picture_note_gadget = gt_add_note(page, G_PICTURE_NOTE, left, 9, width, picture_note_text);
	picture_note2_gadget = gt_add_note(page, G_PICTURE_NOTE2, left, 10, width, picture_note2_text);

	page->rows = 11;
	return output_gadget && refresh_gadget && mode_note_gadget &&
		state_note_gadget && env_use_gadget &&
		env_remove_gadget && scan_gadget && parity_gadget &&
		gamma_gadget && gamma_value_gadget &&
		framing_gadget && sampling_gadget && align_gadget &&
		find_gadget && auto_gadget && picture_note_gadget &&
		picture_note2_gadget;
}

/* Synchronize settings, ENV override state, and live-picture readouts. */
static void sync(void)
{
	BOOL config_ok = cfg.supported;

	sync_choices();
	gt_page_set_disabled(output_gadget, !config_ok);
	gt_page_set_disabled(refresh_gadget, !config_ok);
	gt_page_set_disabled(scan_gadget, FALSE);
	gt_page_set_disabled(parity_gadget, FALSE);
	GT_SetGadgetAttrs(scan_gadget, gt_render_window(scan_gadget), NULL,
		GTCY_Active, (ULONG)cfg.edit.scanline_mode,
		TAG_END);
	GT_SetGadgetAttrs(parity_gadget, gt_render_window(parity_gadget), NULL,
		GTCY_Active, (ULONG)cfg.edit.scanline_parity,
		TAG_END);
	gamma_sync();
	sync_state();
	refresh_picture();
}

/* Apply a display-page user action and refresh its dependent controls. */
static void gadget(UWORD id, UWORD code)
{
	UWORD output;
	UWORD refresh;
	UWORD profile;

	switch (id) {
	case G_OUTPUT:
		if (code >= output_count)
			return;
		output = output_map[code];
		refresh = shown_refresh;
		if (zzcfg_profile_for_output_refresh(output, refresh, board.fw_caps) ==
			ZZCFG_VCAP_PROFILE_COUNT)
			refresh = first_refresh(output);
		profile = zzcfg_profile_for_output_refresh(output, refresh, board.fw_caps);
		video_set_profile(profile, action_text, sizeof(action_text));
		gt_status("%s", action_text);
		break;
	case G_REFRESH:
		if (code >= refresh_count)
			return;
		profile = zzcfg_profile_for_output_refresh(shown_output, refresh_map[code],
			board.fw_caps);
		video_set_profile(profile, action_text, sizeof(action_text));
		gt_status("%s", action_text);
		break;
	case G_SCANLINES:
		if (code < BOARD_SCANLINE_MODES) {
			board_set_scanline_mode(code);
			if (cfg.supported)
				settings_set(CFG_SCAN_MODE, code);
			live_status(CFG_SCAN_MODE);
		}
		break;
	case G_PARITY:
		if (code < 2) {
			board_set_scanline_parity(code);
			if (cfg.supported)
				settings_set(CFG_SCAN_PARITY, code);
			live_status(CFG_SCAN_PARITY);
		}
		break;
	case G_GAMMA:
		gamma_apply((WORD)code);
		break;
	case G_ALIGN:
		video_align(action_text, sizeof(action_text));
		gt_status("%s", action_text);
		break;
	case G_FIND:
		video_find_phase(action_text, sizeof(action_text));
		gt_status("%s", action_text);
		break;
	case G_AUTO:
		video_reset_automatic(action_text, sizeof(action_text));
		gt_status("%s", action_text);
		break;
	case G_ENV_USE:
		/* Through the profile transition, so crop measured on the old
		 * capture grid is cleared and a live preview restored. */
		if (cfg.env & CFG_ENV_NATIVE) {
			if (!video_set_profile(cfg.env_profile, action_text,
					sizeof(action_text)))
				gt_status("%s", action_text);
			else
				gt_status("%s", (cfg.dirty & CFG_BIT(CFG_PROFILE)) ?
					"Copied. Save to write to card." :
					"Card already has this value.");
		}
		break;
	case G_ENV_REMOVE:
		if (gt_ask("Remove|Cancel",
			"Remove from ENV: and ENVARC: now?\nRevert cannot undo this.") == 1) {
			if (settings_env_remove(CFG_ENV_NATIVE))
				gt_status("Native-video ENV override removed");
			else
				gt_status("Could not remove native-video ENV override");
		}
		break;
	}
	gt_pending_changed();
	sync();
}

/* Poll live picture state at two hertz while the page is visible, and
 * follow a gamma drag at the full tick rate (GadTools reports only the
 * release to the page). */
static void tick(void)
{
	LONG level;

	if (gamma_available) {
		level = (LONG)gt_page_get(gamma_gadget, GTSL_Level);
		if (level != gamma_level) {
			gamma_apply((WORD)level);
			gt_pending_changed();
		}
	}
	if (gt_ticks() % 5 == 0)
		refresh_picture();
}

struct gt_page gt_page_display = {
	"Display",
	"Native video",
	0,
	NULL,
	NULL,
	11,
	create,
	NULL,
	NULL,
	gadget,
	tick,
	sync,
	NULL,
	NULL
};
