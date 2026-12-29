/*
 * ZZTop GadTools System page: boot-time settings and ENV overrides.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <exec/types.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <proto/gadtools.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "settings.h"
#include "gt.h"

#define P GT_PAGE_SYSTEM

enum {
	G_SUPPORTED = 1,
	G_INT,
	G_INT_HELP,
	G_INT_ENV,
	G_INT_USE_ENV,
	G_INT_REMOVE_ENV,
	G_MAC_BUILTIN,
	G_MAC,
	G_MAC_ENV,
	G_MAC_USE_ENV,
	G_MAC_REMOVE_ENV,
	G_HDF_ENABLE,
	G_HDF,
	G_OFFSCREEN,
	G_OVERLAY,
	G_FAST_RAM,
	G_FAST_RAM_STATUS,
	G_FAST_RAM_NOTE,
	G_RASTERIX,
	G_CPU_CLOCK,
	G_Z3_WRITE
};

static const char *const int_labels[] = {
	"INT6 (default)",
	"INT2",
	NULL
};

/* Indexed by ZZ_CPU_CLOCK_*. */
static const char *const cpu_clock_labels[] = {
	"Auto",
	"Performance",
	"Power saving",
	NULL
};

static const char *const rasterix_labels[] = {
	"Auto",
	"Always on",
	NULL
};

static const char *const z3_write_labels[] = {
	"Fast",
	"Safe",
	"Fastest",
	NULL
};
/* The level behind each label. */
static const UWORD z3_write_levels[] = {
	ZZ_Z3_WRITE_FAST,
	ZZ_Z3_WRITE_SAFE,
	ZZ_Z3_WRITE_FASTEST
};

static struct Gadget *g_supported;
static struct Gadget *g_int;
static struct Gadget *g_int_help;
static struct Gadget *g_int_env;
static struct Gadget *g_int_use;
static struct Gadget *g_int_remove;
static struct Gadget *g_mac_builtin;
static struct Gadget *g_mac;
static struct Gadget *g_mac_env;
static struct Gadget *g_mac_use;
static struct Gadget *g_mac_remove;
static struct Gadget *g_hdf_enable;
static struct Gadget *g_hdf;
static struct Gadget *g_offscreen;
static struct Gadget *g_overlay;
static struct Gadget *g_fast_ram;
static struct Gadget *g_fast_ram_status;
static struct Gadget *g_fast_ram_note;
static struct Gadget *g_rasterix;   /* NULL without clock gating */
static struct Gadget *g_cpu_clock;  /* NULL without clock scaling */
static struct Gadget *g_z3_write;   /* NULL without the bus level setting */

static char mac_text[ZZCFG_MAC_CHARS + 3];
static char hdf_text[ZZCFG_HDF_CHARS + 5];
static char supported_text[96];
static char int_help_text[96];
static char int_env_text[96];
static char mac_env_text[96];
static char fast_ram_status_text[64];
static char fast_ram_note_text[96];
static BOOL mac_custom;

/* Commit the current MAC controls into the editable settings model. */
static void commit_mac(void)
{
	const char *text;

	if (!cfg.supported)
		return;
	text = (const char *)gt_page_get(g_mac, GTST_String);
	if (gt_page_get(g_mac_builtin, GTCB_Checked))
		settings_clear(CFG_MAC);
	else if (text && text[0])
		settings_set_text(CFG_MAC, text);
	else
		settings_reset(CFG_MAC);
	gt_pending_changed();
}

/* Commit the current SD boot controls into the editable settings model. */
static void commit_hdf(void)
{
	static char stored[ZZCFG_HDF_CHARS + 5];
	const char *text;

	if (!cfg.supported)
		return;
	text = (const char *)gt_page_get(g_hdf, GTST_String);
	if (!text || !text[0])
		text = ZZCFG_HDF_DEFAULT;
	if (!gt_page_get(g_hdf_enable, GTCB_Checked)) {
		settings_set_text(CFG_HDF, ZZCFG_HDF_OFF);
	} else {
		snprintf(stored, sizeof(stored), "%s", cfg.saved.hdf);
		zzcfg_hdf_from_gadget(stored, sizeof(stored), text);
		if (stored[0])
			settings_set_text(CFG_HDF, stored);
		else
			settings_clear(CFG_HDF);
	}
	gt_pending_changed();
}

/* The cycle entry for a bus level. */
static UWORD z3_write_index(UWORD level)
{
	UWORD i = sizeof(z3_write_levels) / sizeof(z3_write_levels[0]);

	while (--i && z3_write_levels[i] != level)
		;
	return i;
}

/* Synchronise system controls and explanatory notes from current settings. */
static void sync_controls(void)
{
	BOOL enabled = cfg.supported;
	BOOL builtin;
	const char *hdf = zzcfg_hdf_gadget_text(cfg.edit.hdf);
	BOOL hdf_enabled = hdf[0] != '\0';
	BOOL fast_available = cfg.fast_ram_state != ZZCFG_FAST_RAM_UNAVAILABLE;

	/* Another program may have changed the bus level. */
	settings_z3_write_follow_live();

	if (cfg.edit.mac[0])
		mac_custom = FALSE;
	builtin = !mac_custom && cfg.edit.mac[0] == '\0';

	snprintf(mac_text, sizeof(mac_text), "%s", cfg.edit.mac);
	snprintf(hdf_text, sizeof(hdf_text), "%s", hdf);

	GT_SetGadgetAttrs(g_int, gt_render_window(g_int), NULL, GTCY_Active,
		cfg.edit.int2 ? 1 : 0, TAG_END);
	GT_SetGadgetAttrs(g_mac_builtin, gt_render_window(g_mac_builtin), NULL,
		GTCB_Checked, builtin, TAG_END);
	GT_SetGadgetAttrs(g_mac, gt_render_window(g_mac), NULL, GTST_String, (ULONG)mac_text, TAG_END);
	GT_SetGadgetAttrs(g_hdf_enable, gt_render_window(g_hdf_enable), NULL,
		GTCB_Checked, hdf_enabled, TAG_END);
	GT_SetGadgetAttrs(g_hdf, gt_render_window(g_hdf), NULL, GTST_String, (ULONG)hdf_text, TAG_END);
	GT_SetGadgetAttrs(g_offscreen, gt_render_window(g_offscreen), NULL,
		GTCB_Checked, cfg.edit.offscreen_bitmaps, TAG_END);
	GT_SetGadgetAttrs(g_overlay, gt_render_window(g_overlay), NULL,
		GTCB_Checked, cfg.edit.video_overlay, TAG_END);
	GT_SetGadgetAttrs(g_fast_ram, gt_render_window(g_fast_ram), NULL,
		GTCB_Checked, cfg.edit.fast_ram, TAG_END);
	if (g_rasterix)
		GT_SetGadgetAttrs(g_rasterix, gt_render_window(g_rasterix), NULL,
			GTCY_Active, cfg.edit.rasterix_clock ? 1 : 0, TAG_END);
	if (g_cpu_clock)
		GT_SetGadgetAttrs(g_cpu_clock, gt_render_window(g_cpu_clock), NULL,
			GTCY_Active, cfg.edit.cpu_clock, TAG_END);
	if (g_z3_write)
		GT_SetGadgetAttrs(g_z3_write, gt_render_window(g_z3_write), NULL,
			GTCY_Active, z3_write_index(cfg.edit.zorro3_write), TAG_END);

	gt_page_set_disabled(g_int, !enabled);
	/* The override buttons are only on the page while there is one. */
	gt_page_set_shown(g_int_use, (cfg.env & CFG_ENV_INT2) != 0);
	gt_page_set_shown(g_int_remove, (cfg.env & CFG_ENV_INT2) != 0);
	gt_page_set_disabled(g_int_use, !enabled);
	gt_page_set_disabled(g_int_remove, !enabled);
	gt_page_set_disabled(g_mac_builtin, !enabled);
	gt_page_set_disabled(g_mac, !enabled || builtin);
	gt_page_set_shown(g_mac_use, (cfg.env & CFG_ENV_MAC) != 0);
	gt_page_set_shown(g_mac_remove, (cfg.env & CFG_ENV_MAC) != 0);
	gt_page_set_disabled(g_mac_use, !enabled);
	gt_page_set_disabled(g_mac_remove, !enabled);
	gt_page_set_disabled(g_hdf_enable, !enabled);
	gt_page_set_disabled(g_hdf, !enabled || !hdf_enabled);
	gt_page_set_disabled(g_offscreen, !enabled);
	gt_page_set_disabled(g_overlay, !enabled);
	gt_page_set_disabled(g_fast_ram, !enabled || !fast_available);

	snprintf(supported_text, sizeof(supported_text), "%s",
		settings_system_note());
	gt_page_set_text(g_supported, supported_text);

	snprintf(int_help_text, sizeof(int_help_text), "%s",
		"Use INT2 only if INT6 locks; set jumper J4.");
	gt_page_set_text(g_int_help, int_help_text);

	if (cfg.env & CFG_ENV_INT2)
		snprintf(int_env_text, sizeof(int_env_text), "%s", "ENV:ZZ9K_INT2 wins: INT2");
	else
		int_env_text[0] = '\0';
	gt_page_set_text(g_int_env, int_env_text);

	if (cfg.env & CFG_ENV_MAC) {
		snprintf(mac_env_text, sizeof(mac_env_text), "ENV wins: %s", cfg.env_mac);
	} else if (!builtin && mac_text[0] && !settings_mac_valid(mac_text)) {
		snprintf(mac_env_text, sizeof(mac_env_text), "%s", "Use aa:bb:cc:dd:ee:ff format.");
	} else {
		mac_env_text[0] = '\0';
	}
	gt_page_set_text(g_mac_env, mac_env_text);

	settings_fast_ram_status(fast_ram_status_text,
		sizeof(fast_ram_status_text), fast_ram_note_text,
		sizeof(fast_ram_note_text));
	gt_page_set_text(g_fast_ram_status, fast_ram_status_text);
	gt_page_set_text(g_fast_ram_note, fast_ram_note_text);
}

/* Create the fixed system settings page and its dynamic readouts. */
static BOOL create(struct gt_page *page)
{
	struct gt_form f;
	static const char *const sys_labels[] = { "Interrupt", NULL };
	static const char *const cpu_labels[] = {
		"Interrupt", "CPU clock", NULL
	};
	static const char *const raster_labels[] = {
		"Interrupt", "RasterIX clock", NULL
	};
	WORD left, width, half;
	WORD use_w, rem_w, env_note_w;
	WORD mac_chk_w, hdf_chk_w, fast_chk_w;
	struct TagItem mac_tags[] = {
		{ GTST_String, (ULONG)mac_text },
		{ GTST_MaxChars, ZZCFG_MAC_CHARS + 1 },
		{ GA_RelVerify, TRUE },
		{ TAG_DONE, 0 }
	};
	struct TagItem hdf_tags[] = {
		{ GTST_String, (ULONG)hdf_text },
		{ GTST_MaxChars, ZZCFG_HDF_CHARS + 1 },
		{ GA_RelVerify, TRUE },
		{ TAG_DONE, 0 }
	};
	struct TagItem stat_tags[] = {
		{ GTTX_Text, (ULONG)fast_ram_status_text },
		{ GTTX_CopyText, TRUE },
		{ GTTX_Border, TRUE },
		{ GTTX_Clipped, TRUE },
		{ TAG_DONE, 0 }
	};
	struct NewGadget ng;

	gt_page_begin(page);
	gt_form_init(&f, page, board.has_cpu_clock ? cpu_labels :
		board.has_rasterix_clock ? raster_labels : sys_labels);
	left = f.left;
	width = f.width;
	half = (WORD)((width - 8) / 2);

	/* Row 0: Note */
	supported_text[0] = '\0';
	g_supported = gt_add_note(page, G_SUPPORTED, left, 0, width, supported_text);

	/* Row 1: Interrupt, which shares it with the Zorro III bus level
	 * where the card has the setting: there is no free row for it. */
	if (board.has_z3_write) {
		struct gt_form cell;
		/* The longest choice plus the cycle glyph. */
		WORD z3_w = (WORD)(gt_max_text_width(z3_write_labels) + 36);
		WORD z3_left = (WORD)(left + width - z3_w);

		/* Its own label column: the page's is as wide as the clock
		 * labels of row 10 and would leave Interrupt too little. */
		gt_form_init(&cell, page, sys_labels);
		/* The Interrupt cycle ends before the other label. */
		cell.ctrl_width = (WORD)(z3_left -
			gt_text_width("Zorro III writes") - 16 - cell.ctrl_left);
		g_int = gt_form_cycle(&cell, G_INT, 1, "Interrupt", int_labels);
		cell.ctrl_left = z3_left;
		cell.ctrl_width = z3_w;
		g_z3_write = gt_form_cycle(&cell, G_Z3_WRITE, 1,
			"Zorro III writes", z3_write_labels);
	} else {
		g_int = gt_form_cycle(&f, G_INT, 1, "Interrupt", int_labels);
	}

	/* Row 2: INT Help note */
	int_help_text[0] = '\0';
	g_int_help = gt_add_note(page, G_INT_HELP, left, 2, width, int_help_text);

	/* Row 3: INT ENV note + Copy value / Remove... buttons */
	use_w = gt_button_width("Copy value");
	rem_w = gt_button_width("Remove...");
	env_note_w = (WORD)(width - use_w - rem_w - 8);
	int_env_text[0] = '\0';
	g_int_env = gt_add_note(page, G_INT_ENV, left, 3, env_note_w, int_env_text);
	g_int_use = gt_add_button(page, G_INT_USE_ENV, (WORD)(left + env_note_w + 4), 3, use_w, "Copy value");
	g_int_remove = gt_add_button(page, G_INT_REMOVE_ENV,
		(WORD)(left + env_note_w + use_w + 8), 3, rem_w, "Remove...");

	/* Row 4: Network (Card built-in MAC checkbox + MAC string field) */
	mac_chk_w = gt_checkbox_total_width("Card built-in MAC");
	g_mac_builtin = gt_add_checkbox(page, G_MAC_BUILTIN, left, 4, "Card built-in MAC", TRUE);
	memset(&ng, 0, sizeof(ng));
	ng.ng_LeftEdge = (WORD)(left + mac_chk_w + 4);
	ng.ng_TopEdge = gt_row(4);
	ng.ng_Width = (WORD)(width - mac_chk_w - 4);
	ng.ng_Height = gt_layout.row_height;
	ng.ng_GadgetID = GT_GID(5, G_MAC);
	g_mac = gt_page_add(page, STRING_KIND, &ng, mac_tags);

	/* Row 5: MAC ENV note + Copy value / Remove... buttons */
	mac_env_text[0] = '\0';
	g_mac_env = gt_add_note(page, G_MAC_ENV, left, 5, env_note_w, mac_env_text);
	g_mac_use = gt_add_button(page, G_MAC_USE_ENV, (WORD)(left + env_note_w + 4), 5, use_w, "Copy value");
	g_mac_remove = gt_add_button(page, G_MAC_REMOVE_ENV,
		(WORD)(left + env_note_w + use_w + 8), 5, rem_w, "Remove...");

	/* Row 6: SD card boot (Boot from SD image checkbox + HDF string field) */
	hdf_chk_w = gt_checkbox_total_width("Boot from SD image");
	g_hdf_enable = gt_add_checkbox(page, G_HDF_ENABLE, left, 6, "Boot from SD image", TRUE);
	ng.ng_LeftEdge = (WORD)(left + hdf_chk_w + 4);
	ng.ng_TopEdge = gt_row(6);
	ng.ng_Width = (WORD)(width - hdf_chk_w - 4);
	ng.ng_Height = gt_layout.row_height;
	ng.ng_GadgetID = GT_GID(5, G_HDF);
	g_hdf = gt_page_add(page, STRING_KIND, &ng, hdf_tags);

	/* Row 7: Graphics options (Off-screen bitmaps & Video overlay) */
	g_offscreen = gt_add_checkbox(page, G_OFFSCREEN, left, 7, "Off-screen card RAM", TRUE);
	g_overlay = gt_add_checkbox(page, G_OVERLAY, (WORD)(left + half + 8), 7,
		"Video overlay (ZZPlay)", TRUE);

	/* Row 8: Memory (Z3 Fast RAM checkbox + status field) */
	fast_chk_w = gt_checkbox_total_width("Z3 Fast RAM");
	g_fast_ram = gt_add_checkbox(page, G_FAST_RAM, left, 8, "Z3 Fast RAM", TRUE);
	fast_ram_status_text[0] = '\0';
	ng.ng_LeftEdge = (WORD)(left + fast_chk_w + 4);
	ng.ng_TopEdge = gt_row(8);
	ng.ng_Width = (WORD)(width - fast_chk_w - 4);
	ng.ng_Height = gt_layout.row_height;
	ng.ng_GadgetID = GT_GID(5, G_FAST_RAM_STATUS);
	g_fast_ram_status = gt_page_add(page, TEXT_KIND, &ng, stat_tags);

	/* Row 9: Fast RAM reason note */
	fast_ram_note_text[0] = '\0';
	g_fast_ram_note = gt_add_note(page, G_FAST_RAM_NOTE, left, 9, width, fast_ram_note_text);

	/* Row 10: clock policies, only where the card supports them. The
	 * window already has this row for the Scenes page, but small screens
	 * have no room for another, so two controls share it. */
	if (board.has_cpu_clock && board.has_rasterix_clock) {
		struct gt_form cell = f;
		/* The longest choice plus the cycle glyph. */
		WORD ras_w = (WORD)(gt_text_width("Always on") + 36);

		cell.ctrl_left = (WORD)(left + width - ras_w);
		cell.ctrl_width = ras_w;
		g_rasterix = gt_form_cycle(&cell, G_RASTERIX, 10, "RasterIX",
			rasterix_labels);
		/* The CPU cycle ends before the RasterIX label. */
		cell.ctrl_width = (WORD)(cell.ctrl_left -
			gt_text_width("RasterIX") - 16 - f.ctrl_left);
		cell.ctrl_left = f.ctrl_left;
		g_cpu_clock = gt_form_cycle(&cell, G_CPU_CLOCK, 10, "CPU clock",
			cpu_clock_labels);
	} else if (board.has_cpu_clock) {
		g_cpu_clock = gt_form_cycle(&f, G_CPU_CLOCK, 10, "CPU clock",
			cpu_clock_labels);
	} else if (board.has_rasterix_clock) {
		g_rasterix = gt_form_cycle(&f, G_RASTERIX, 10, "RasterIX clock",
			rasterix_labels);
	}

	page->rows = 11;
	return g_supported && g_int && g_int_help && g_int_env && g_int_use &&
		g_int_remove && g_mac_builtin && g_mac && g_mac_env && g_mac_use &&
		g_mac_remove && g_hdf_enable && g_hdf && g_offscreen && g_overlay &&
		g_fast_ram && g_fast_ram_status && g_fast_ram_note &&
		(!board.has_rasterix_clock || g_rasterix) &&
		(!board.has_cpu_clock || g_cpu_clock) &&
		(!board.has_z3_write || g_z3_write);
}

/* Synchronise controls whenever the system page becomes visible. */
static void show(void)
{
	sync_controls();
}

/* Commit typed system fields before a state-changing page transition. */
static void flush(void)
{
	commit_mac();
	commit_hdf();
}

/* Put the cursor in the MAC or SD image field, once the page is shown. */
void gt_system_focus(BOOL mac)
{
	ActivateGadget(mac ? g_mac : g_hdf, gt_window(), NULL);
}

/* Report what Copy value did; the override stays until it is removed. */
static void copied_status(enum cfg_field field)
{
	gt_status("%s", (cfg.dirty & CFG_BIT(field)) ?
		"Copied. Save to write to card." : "Card already has this value.");
}

/* Apply one system-page gadget action to the settings model. */
static void gadget(UWORD id, UWORD code)
{
	switch (id) {
	case G_INT:
		if (code < 2)
			settings_set(CFG_INT2, code == 1 ? 1 : 0);
		break;
	case G_INT_USE_ENV:
		settings_env_adopt(CFG_ENV_INT2);
		copied_status(CFG_INT2);
		break;
	case G_INT_REMOVE_ENV:
		if (gt_ask("Remove|Cancel",
			"Remove from ENV: and ENVARC: now?\nRevert cannot undo this.") == 1) {
			if (settings_env_remove(CFG_ENV_INT2))
				gt_status("ENV:ZZ9K_INT2 removed");
			else
				gt_status("Could not remove ENV:ZZ9K_INT2");
		}
		break;
	case G_MAC_BUILTIN:
		mac_custom = code == 0;
		if (!mac_custom)
			mac_text[0] = '\0';
		commit_mac();
		break;
	case G_MAC:
		commit_mac();
		break;
	case G_MAC_USE_ENV:
		settings_env_adopt(CFG_ENV_MAC);
		copied_status(CFG_MAC);
		break;
	case G_MAC_REMOVE_ENV:
		if (gt_ask("Remove|Cancel",
			"Remove from ENV: and ENVARC: now?\nRevert cannot undo this.") == 1) {
			if (settings_env_remove(CFG_ENV_MAC))
				gt_status("ENV:ZZ9K_MAC removed");
			else
				gt_status("Could not remove ENV:ZZ9K_MAC");
		}
		break;
	case G_HDF_ENABLE:
	case G_HDF:
		commit_hdf();
		break;
	case G_OFFSCREEN:
		settings_set(CFG_OFFSCREEN, code ? 1 : 0);
		break;
	case G_OVERLAY:
		settings_set(CFG_OVERLAY, code ? 1 : 0);
		break;
	case G_FAST_RAM:
		settings_set(CFG_FAST_RAM, code ? 1 : 0);
		break;
	case G_RASTERIX:
		if (code < 2) {
			board_set_rasterix_clock(code == 1);
			settings_set(CFG_RASTERIX_CLOCK, code);
		}
		break;
	case G_CPU_CLOCK:
		if (code <= ZZ_CPU_CLOCK_POWERSAVE) {
			if (board_set_cpu_clock(code))
				settings_set(CFG_CPU_CLOCK, code);
			else
				gt_status("Could not change the CPU clock policy.");
		}
		break;
	case G_Z3_WRITE:
		/* The register applies the choice without writing card memory,
		 * so Safe takes effect before Save sends the file. */
		if (code < sizeof(z3_write_levels) / sizeof(z3_write_levels[0])) {
			if (!board_set_z3_write(z3_write_levels[code]))
				gt_status("The card did not take that Zorro III write level.");
			/* either way the gadget shows the level in use */
			settings_z3_write_follow_live();
		}
		break;
	}
	gt_pending_changed();
	sync_controls();
}

/* Commit edited text that has not yet generated a gadget event. */
static void tick(void)
{
	/* Commit any string edit when the user switches away without Enter. */
	commit_mac();
	commit_hdf();
}

/* Synchronise system controls after a shared model transition. */
static void sync(void)
{
	sync_controls();
}

struct gt_page gt_page_system = {
	"System",
	"System settings",
	0,
	NULL,
	NULL,
	11,
	create,
	show,
	NULL,
	gadget,
	tick,
	sync,
	flush,
	NULL
};
