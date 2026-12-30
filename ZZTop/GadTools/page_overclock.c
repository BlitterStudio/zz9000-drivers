/*
 * ZZTop GadTools Overclock page: the cpu_overclock key of ZZ9000.CFG.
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

#define P GT_PAGE_OVERCLOCK

enum {
	G_NOTE = 1,
	G_CLOCK,
	G_CLOCK_VALUE,
	G_RATING,
	G_RUNNING,
	G_TEMPERATURE,
	G_PENDING,
	G_FALLBACK
};

static const char *const form_labels[] = {
	"Clock",
	"Running at",
	"Temperature",
	NULL
};

static struct Gadget *g_note;
static struct Gadget *g_clock;
static struct Gadget *g_clock_value;
static struct Gadget *g_rating;
static struct Gadget *g_running;
static struct Gadget *g_temperature;
static struct Gadget *g_pending;
static struct Gadget *g_fallback;

static char note_text[96];
static char clock_text[16];
static char rating_text[96];
static char running_text[48];
static char temperature_text[48];
static char pending_text[96];
static char fallback_text[96];

/* The slider level the settings model holds: one ARM PLL step of 16.67 MHz
 * per level, level 0 being the 667 MHz boot clock (no key in the file). */
static WORD clock_level;

/* The firmware reads the key and the card file can be written. */
static BOOL available(void)
{
	return cfg.supported && board.has_cpu_overclock;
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

	if (board.has_cpu_clock) {
		UWORD state = board_cpu_clock();

		if (state & BOARD_CPU_CLOCK_LOST)
			snprintf(running_text, sizeof(running_text), "%s",
				"CPU clock control lost");
		else if (state & ZZ_CFG_CPU_CLOCK_DEEP)
			snprintf(running_text, sizeof(running_text),
				"400 MHz, idle (%u MHz at work)", (unsigned)running);
		else if (state & ZZ_CFG_CPU_CLOCK_LOW)
			snprintf(running_text, sizeof(running_text),
				"500 MHz, idle (%u MHz at work)", (unsigned)running);
		else
			snprintf(running_text, sizeof(running_text), "%u MHz",
				(unsigned)running);
	} else {
		snprintf(running_text, sizeof(running_text), "%u MHz",
			(unsigned)running);
	}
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
			"Save, then power-cycle the Amiga to work at %u MHz.",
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
	if (!available() || level == clock_level)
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

/* Show the edited clock, or disable the slider without the firmware key. */
static void sync_controls(void)
{
	if (!g_clock)
		return;
	clock_level = (WORD)step_of(&cfg.edit);
	GT_SetGadgetAttrs(g_clock, gt_render_window(g_clock), NULL,
		GTSL_Level, (ULONG)clock_level, TAG_END);
	gt_page_set_disabled(g_clock, !available());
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

	/* Row 0: when the setting applies */
	snprintf(note_text, sizeof(note_text), "%s",
		"Working clock of the card's ARM CPU. Applies after a power cycle.");
	g_note = gt_add_note(page, G_NOTE, f.left, 0, f.width, note_text);

	/* Row 1: the slider and its readout */
	value_w = (WORD)(gt_text_width("1100 MHz") +
		2 * MAX_WORD(6, gt_layout.font_x));
	memset(&ng, 0, sizeof(ng));
	ng.ng_LeftEdge = f.ctrl_left;
	ng.ng_TopEdge = gt_row(1);
	ng.ng_Width = (WORD)(f.ctrl_width - value_w - 8);
	ng.ng_Height = gt_layout.row_height;
	ng.ng_GadgetText = (STRPTR)"Clock";
	ng.ng_GadgetID = GT_GID(P, G_CLOCK);
	ng.ng_Flags = PLACETEXT_LEFT;
	g_clock = gt_page_add(page, SLIDER_KIND, &ng, clock_tags);
	clock_text[0] = '\0';
	g_clock_value = gt_add_note(page, G_CLOCK_VALUE,
		(WORD)(f.left + f.width - value_w), 1, value_w, clock_text);

	/* Row 2: the rating */
	snprintf(rating_text, sizeof(rating_text), "%s",
		"667 MHz is the default. The chip is rated for 667 or 766 MHz.");
	g_rating = gt_add_note(page, G_RATING, f.left, 2, f.width, rating_text);

	/* Rows 3 and 4: what the card does now */
	running_text[0] = '\0';
	temperature_text[0] = '\0';
	g_running = gt_form_field(&f, G_RUNNING, 3, "Running at", running_text);
	g_temperature = gt_form_field(&f, G_TEMPERATURE, 4, "Temperature",
		temperature_text);

	/* Row 5: what is still to do */
	pending_text[0] = '\0';
	g_pending = gt_add_note(page, G_PENDING, f.left, 5, f.width, pending_text);

	/* Row 6: the way back */
	snprintf(fallback_text, sizeof(fallback_text), "%s",
		"After a hang the card resets and starts once at 667 MHz.");
	g_fallback = gt_add_note(page, G_FALLBACK, f.left, 6, f.width,
		fallback_text);

	page->rows = 7;
	return g_note && g_clock && g_clock_value && g_rating && g_running &&
		g_temperature && g_pending && g_fallback;
}

/* Synchronise the controls whenever the page becomes visible. */
static void show(void)
{
	sync_controls();
}

/* A released slider reports its level here. */
static void gadget(UWORD id, UWORD code)
{
	if (id == G_CLOCK) {
		clock_apply((WORD)code);
		gt_pending_changed();
	}
}

/* Follow a slider drag at the full tick rate (GadTools reports only the
 * release to the page) and refresh the live readouts at two hertz. */
static void tick(void)
{
	if (!g_clock)
		return;
	if (available()) {
		LONG level = (LONG)gt_page_get(g_clock, GTSL_Level);

		if (level != clock_level) {
			clock_apply((WORD)level);
			gt_pending_changed();
		}
	}
	if (gt_ticks() % 5 == 0)
		refresh_live();
}

/* Synchronise the controls after a shared model transition. */
static void sync(void)
{
	sync_controls();
}

/* Clear references after the gadgets are disposed. */
static void cleanup(void)
{
	g_note = NULL;
	g_clock = NULL;
	g_clock_value = NULL;
	g_rating = NULL;
	g_running = NULL;
	g_temperature = NULL;
	g_pending = NULL;
	g_fallback = NULL;
}

struct gt_page gt_page_overclock = {
	"Overclock",
	"CPU overclock",
	GT_PAGE_ADVANCED,
	NULL,
	NULL,
	7,
	create,
	show,
	NULL,
	gadget,
	tick,
	sync,
	NULL,
	cleanup
};
