/*
 * ZZTop GadTools Clocks page: live policies and the boot-time CPU clock.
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
#include "gt.h"
#include "layout.h"

#define P GT_PAGE_CLOCKS

enum {
	G_CPU_CLOCK = 1,
	G_RASTERIX,
	G_POLICY_NOTE,
	G_NOTE,
	G_CLOCK,
	G_CLOCK_VALUE,
	G_RATING,
	G_RUNNING,
	G_TEMPERATURE,
	G_PENDING,
	G_FALLBACK
};

static const char *const cpu_clock_labels[] = {
	"Auto", "Performance", "Power saving", NULL
};

static const char *const rasterix_labels[] = {
	"Auto", "Always on", NULL
};

static const char *const form_labels[] = {
	"CPU clock", "RasterIX clock", "Running at", "Temperature", "Overclock", NULL
};

static struct Gadget *g_cpu_clock;
static struct Gadget *g_rasterix;
static struct Gadget *g_note;
static struct Gadget *g_clock;
static struct Gadget *g_clock_value;
static struct Gadget *g_running;
static struct Gadget *g_temperature;
static struct Gadget *g_pending;

static char clock_text[16];
static char running_text[48];
static char temperature_text[48];
static char pending_text[96];

/* The slider level the settings model holds: one ARM PLL step of 16.67 MHz
 * per level, level 0 being the 667 MHz boot clock (no key in the file). */
static WORD clock_level;

static BOOL can_overclock(void)
{
	return gt_advanced() && cfg.supported && board.has_cpu_overclock;
}

static UWORD step_of(const struct zzcfg_values *v)
{
	return v->cpu_overclock_present ?
		zzcfg_cpu_overclock_step(v->cpu_overclock) : 0;
}

static void show_clock(WORD level)
{
	snprintf(clock_text, sizeof(clock_text), "%u MHz",
		(unsigned)zzcfg_cpu_overclock_mhz((UWORD)level));
	gt_page_set_text(g_clock_value, clock_text);
}

/* What the card does now, against what the file and the slider ask for. */
static void refresh_live(void)
{
	struct board_health health;
	UWORD working = board_cpu_overclock();
	UWORD running = working ? working : ZZCFG_CPU_OVERCLOCK_MIN;
	UWORD state = board_cpu_clock();
	UWORD policy = state & ZZ_CFG_CPU_CLOCK_POLICY_MASK;
	UWORD now = (state & ZZ_CFG_CPU_CLOCK_DEEP) ? 400U :
		(state & ZZ_CFG_CPU_CLOCK_LOW) ? 500U : running;

	/* Only Auto idles: a lower clock under another policy is forced or
	 * still changing over. */
	if (!board.has_cpu_clock)
		snprintf(running_text, sizeof(running_text), "%s", "Not reported");
	else if (state & BOARD_CPU_CLOCK_LOST)
		snprintf(running_text, sizeof(running_text), "%s",
			"CPU clock control lost");
	else if (now != running && policy == ZZ_CPU_CLOCK_AUTO)
		snprintf(running_text, sizeof(running_text),
			"%u MHz, idle (%u MHz at work)", (unsigned)now,
			(unsigned)running);
	else if (now != running && policy == ZZ_CPU_CLOCK_POWERSAVE)
		snprintf(running_text, sizeof(running_text),
			"%u MHz (power saving)", (unsigned)now);
	else
		snprintf(running_text, sizeof(running_text), "%u MHz",
			(unsigned)now);
	gt_page_set_text(g_running, running_text);

	board_sample_health(&health);
	snprintf(temperature_text, sizeof(temperature_text),
		"%d.%d C (highest %d.%d C)",
		health.temp_tenths / 10, health.temp_tenths % 10,
		health.temp_max_tenths / 10, health.temp_max_tenths % 10);
	gt_page_set_text(g_temperature, temperature_text);

	if (!cfg.supported)
		snprintf(pending_text, sizeof(pending_text), "%s",
			"These settings need firmware 2.3+.");
	else if (!board.has_cpu_overclock)
		snprintf(pending_text, sizeof(pending_text), "%s",
			"This firmware has no CPU overclock.");
	else if (cfg.dirty & CFG_BIT(CFG_CPU_OVERCLOCK))
		snprintf(pending_text, sizeof(pending_text),
			"New working clock: %u MHz. Save, then power-cycle.",
			(unsigned)zzcfg_cpu_overclock_mhz((UWORD)clock_level));
	else if (step_of(&cfg.saved) != zzcfg_cpu_overclock_step(running))
		snprintf(pending_text, sizeof(pending_text),
			"ZZ9000.CFG asks for %u MHz: power-cycle the Amiga.",
			(unsigned)zzcfg_cpu_overclock_mhz(step_of(&cfg.saved)));
	else
		pending_text[0] = '\0';
	gt_page_set_text(g_pending, pending_text);
}

/* Stage a slider level for Save. Level 0 removes the key. */
static void clock_apply(WORD level)
{
	if (!can_overclock() || level == clock_level)
		return;
	if (level < 0)
		level = 0;
	if (level > (WORD)ZZCFG_CPU_OVERCLOCK_STEPS)
		level = (WORD)ZZCFG_CPU_OVERCLOCK_STEPS;
	clock_level = level;
	if (level == 0)
		settings_clear(CFG_CPU_OVERCLOCK);
	else
		settings_set(CFG_CPU_OVERCLOCK,
			zzcfg_cpu_overclock_mhz((UWORD)level));
	show_clock(level);
	refresh_live();
}

static void sync_controls(void)
{
	if (board.has_cpu_clock)
		GT_SetGadgetAttrs(g_cpu_clock, gt_render_window(g_cpu_clock), NULL,
			GTCY_Active, cfg.edit.cpu_clock, TAG_END);
	if (board.has_rasterix_clock)
		GT_SetGadgetAttrs(g_rasterix, gt_render_window(g_rasterix), NULL,
			GTCY_Active, cfg.edit.rasterix_clock ? 1 : 0, TAG_END);
	gt_page_set_text(g_note, !gt_advanced() && board.has_cpu_overclock ?
		"Enable Advanced controls to edit the overclock." :
		"CPU overclock applies after a power cycle.");
	clock_level = (WORD)step_of(&cfg.edit);
	/* A GadTools slider's outer gadget flags don't track GA_Disabled. */
	GT_SetGadgetAttrs(g_clock, gt_render_window(g_clock), NULL,
		GTSL_Level, (ULONG)clock_level, GA_Disabled, !can_overclock(), TAG_END);
	show_clock(clock_level);
	refresh_live();
}

/* Create the slider, its readout and the live readouts. */
static BOOL create(struct gt_page *page)
{
	struct gt_form f;
	struct NewGadget ng;
	WORD value_w;
	struct TagItem clock_tags[] = {
		{ GTSL_Min, 0 },
		{ GTSL_Max, ZZCFG_CPU_OVERCLOCK_STEPS },
		{ GTSL_Level, 0 },
		{ GA_RelVerify, TRUE },
		{ TAG_DONE, 0 }
	};

	gt_page_begin(page);
	gt_form_init(&f, page, form_labels);

	g_cpu_clock = board.has_cpu_clock ?
		gt_form_cycle(&f, G_CPU_CLOCK, 0, "CPU clock", cpu_clock_labels) :
		gt_form_field(&f, G_CPU_CLOCK, 0, "CPU clock", "Unavailable");
	g_rasterix = board.has_rasterix_clock ?
		gt_form_cycle(&f, G_RASTERIX, 1, "RasterIX clock", rasterix_labels) :
		gt_form_field(&f, G_RASTERIX, 1, "RasterIX clock", "Unavailable");
	if (!gt_add_note(page, G_POLICY_NOTE, f.left, 2, f.width,
			"Clock policies apply now. Save to keep them."))
		return FALSE;

	g_running = gt_form_field(&f, G_RUNNING, 3, "Running at", running_text);
	g_temperature = gt_form_field(&f, G_TEMPERATURE, 4, "Temperature",
		temperature_text);

	g_note = gt_add_note(page, G_NOTE, f.left, 5, f.width, "");
	value_w = (WORD)(gt_text_width("1100 MHz") +
		2 * MAX_WORD(6, gt_layout.font_x));
	memset(&ng, 0, sizeof(ng));
	ng.ng_LeftEdge = f.ctrl_left;
	ng.ng_TopEdge = gt_row(6);
	ng.ng_Width = (WORD)(f.ctrl_width - value_w - 8);
	ng.ng_Height = gt_layout.row_height;
	ng.ng_GadgetText = (STRPTR)"Overclock";
	ng.ng_GadgetID = GT_GID(P, G_CLOCK);
	ng.ng_Flags = PLACETEXT_LEFT;
	g_clock = gt_page_add(page, SLIDER_KIND, &ng, clock_tags);
	clock_text[0] = '\0';
	g_clock_value = gt_add_note(page, G_CLOCK_VALUE,
		(WORD)(f.left + f.width - value_w), 6, value_w, clock_text);

	if (!gt_add_note(page, G_RATING, f.left, 7, f.width,
			"Default: 667 MHz. Chip rating: 667 or 766 MHz.") ||
		!gt_add_note(page, G_FALLBACK, f.left, 8, f.width,
			"After a watchdog reset: one boot at 667 MHz."))
		return FALSE;
	g_pending = gt_add_note(page, G_PENDING, f.left, 9, f.width, pending_text);
	return g_cpu_clock && g_rasterix && g_note && g_clock && g_clock_value &&
		g_running && g_temperature && g_pending;
}

static void gadget(UWORD id, UWORD code)
{
	if (id == G_CLOCK)
		clock_apply((WORD)code);
	else if (id == G_CPU_CLOCK && board.has_cpu_clock && code <= ZZ_CPU_CLOCK_POWERSAVE) {
		if (board_set_cpu_clock(code))
			settings_set(CFG_CPU_CLOCK, code);
		else
			gt_status("Could not change the CPU clock policy.");
		sync_controls();
	} else if (id == G_RASTERIX && board.has_rasterix_clock && code < 2) {
		board_set_rasterix_clock(code == 1);
		settings_set(CFG_RASTERIX_CLOCK, code);
	}
	gt_pending_changed();
}

/* GadTools reports only the release, so follow a drag on each tick. */
static void tick(void)
{
	if (can_overclock()) {
		LONG level = (LONG)gt_page_get(g_clock, GTSL_Level);

		if (level != clock_level) {
			clock_apply((WORD)level);
			gt_pending_changed();
		}
	}
	/* As on Status, give Auto five quiet seconds between RTG redraws. */
	if (gt_ticks() % 5 == 0) {
		if (gt_ticks() % 60 != 0 && board.has_cpu_clock &&
			(board_cpu_clock() & (BOARD_CPU_CLOCK_LOST |
				ZZ_CFG_CPU_CLOCK_POLICY_MASK)) == ZZ_CPU_CLOCK_AUTO) {
			struct board_health health;

			board_sample_health(&health);
		} else {
			refresh_live();
		}
	}
}

struct gt_page gt_page_clocks = {
	"Clocks",
	"Clock settings",
	GT_PAGE_CHILD,
	NULL,
	NULL,
	10,
	create,
	sync_controls,
	NULL,
	gadget,
	tick,
	sync_controls,
	NULL,
	NULL
};
