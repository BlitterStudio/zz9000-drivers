/*
 * Host test for where and how large ZZTop opens its window
 * (ZZTop/GadTools/layout.h). OpenWindow refuses a window that is not
 * completely on its screen, so every geometry here must lie on the screen
 * it was computed for.
 *
 * ZZTop once computed a window for a 640x256 Workbench that fits the screen
 * but not the room below the screen's title bar, centred it in that room,
 * and so put its bottom edge two lines past the screen: the window never
 * opened there.
 *
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>

#include <exec/types.h>
typedef short BOOL;
#include "layout.h"

static int failures;

static void check(int cond, const char *screen, const char *what)
{
	if (!cond) {
		printf("FAIL: %s: %s\n", screen, what);
		failures++;
	}
}

static void check_word(WORD got, WORD want, const char *screen,
	const char *what)
{
	if (got != want) {
		printf("FAIL: %s: %s is %d, expected %d\n", screen, what,
			(int)got, (int)want);
		failures++;
	}
}

struct expected {
	UWORD tier;
	WORD inner_width;
	WORD inner_height;
	WORD left;
	WORD top;
};

/* The tallest page (Scenes) has eleven body rows. */
#define ROWS 11

/* Compute the window for a screen and compare it with what Intuition's
 * rules give: the title bar is WBorTop + font + 1 lines, the other borders
 * are the screen's WBor values, and the window must lie on the screen. */
static void opens(const char *screen, const struct gt_screen_metrics *m,
	const struct expected *want)
{
	struct gt_layout layout;
	struct gt_window_box box;
	WORD outer_width;
	WORD outer_height;

	memset(&layout, 0, sizeof(layout));
	memset(&box, 0, sizeof(box));
	check(gt_layout_window(&layout, m, &box) != 0, screen,
		"the window is reported as too tall for the screen");
	outer_width = (WORD)(m->wbor_left + layout.width + m->wbor_right);
	outer_height = (WORD)(m->wbor_top + m->font_y + 1 + layout.height +
		m->wbor_bottom);

	check(box.left >= 0 && box.left + outer_width <= m->width, screen,
		"the window is not inside the screen's width");
	check(box.top >= 0, screen, "the window starts above the screen");
	if (box.top + outer_height > m->height) {
		printf("FAIL: %s: top %d + height %d ends %d lines below the "
			"screen\n", screen, (int)box.top, (int)outer_height,
			(int)(box.top + outer_height - m->height));
		failures++;
	}
	check_word((WORD)box.tier, (WORD)want->tier, screen, "layout tier");
	check_word(layout.width, want->inner_width, screen, "inner width");
	check_word(layout.height, want->inner_height, screen, "inner height");
	check_word(box.outer_height, outer_height, screen, "outer height");
	check_word(box.left, want->left, screen, "left edge");
	check_word(box.top, want->top, screen, "top edge");
	/* The gadgets start below the title bar Intuition draws, and the page
	 * starts a margin below that: ZZTop once drew its page list and page
	 * heading on the first line under the title bar. */
	check_word(layout.border_top, (WORD)(m->wbor_top + m->font_y + 1), screen,
		"first line below the title bar");
	check_word((WORD)(layout.page_top - layout.border_top),
		(WORD)(want->tier == GT_TIER_MINIMAL ? 2 : 4), screen,
		"margin above the page");
}

int main(void)
{
	/* Measured on an A4000 with a 1920x1080 RTG Workbench and a 13-pixel
	 * screen font: WBorTop 4, WBorBottom 4, WBorLeft 4, WBorRight 4,
	 * BarHeight 20, a window title bar of 18 lines. The normal layout is
	 * 570x358 inside and 4 + 13 + 1 + 358 + 4 = 380 lines outside,
	 * centred in the 1059 lines below the screen's title bar: top is
	 * 339 + 21 = 360. Any page list up to 120 wide gives that 570. */
	static const struct gt_screen_metrics rtg = {
		1920, 1080, 20, 4, 4, 4, 4, 13, 110, ROWS
	};
	static const struct expected rtg_window = {
		GT_TIER_NORMAL, 570, 358, 675, 360
	};
	/* The native PAL screen the same machine falls back to, with the same
	 * font and borders. The minimal layout is 219 lines inside and
	 * 4 + 13 + 1 + 219 + 4 = 241 outside. Below the 21-line title bar there
	 * are 235 lines, so the window has to cover part of the title bar: it
	 * ends on the last line of the screen, at top 256 - 241 = 15. */
	static const struct gt_screen_metrics pal_13 = {
		640, 256, 20, 4, 4, 4, 4, 13, 110, ROWS
	};
	static const struct expected pal_13_window = {
		GT_TIER_MINIMAL, 570, 219, 35, 15
	};
	/* PAL HighRes with topaz 8 as Kickstart 3.1 opens it: WBorTop 2,
	 * WBorBottom 2, BarHeight 10, an 11-line window title bar. The compact
	 * layout has a 4-line top margin, 14-line rows 16 apart: 2 heading
	 * rows and 11 body rows (208), a 2-line gap, the status row (14) and
	 * 4 lines below it make 232 inside and 2 + 9 + 232 + 2 = 245 outside.
	 * That is all 245 lines below the screen's title bar: top is 11. The
	 * page list is "Diagnostics" (88) plus 24. */
	static const struct gt_screen_metrics pal_topaz = {
		640, 256, 10, 4, 2, 4, 2, 8, 112, ROWS
	};
	static const struct expected pal_topaz_window = {
		GT_TIER_COMPACT, 570, 232, 35, 11
	};
	/* NTSC HighRes with topaz 8. Only the minimal layout fits: a 2-line
	 * top margin, 12-line rows 13 apart, 11 body rows (143), the status
	 * row (12) and 2 lines make 159 inside and 172 outside. 17 of the 189
	 * lines below the screen's title bar are left, 8 above the window: top
	 * is 11 + 8. */
	static const struct gt_screen_metrics ntsc_topaz = {
		640, 200, 10, 4, 2, 4, 2, 8, 112, ROWS
	};
	static const struct expected ntsc_topaz_window = {
		GT_TIER_MINIMAL, 570, 159, 35, 19
	};
	/* NTSC HighRes with the 13-pixel font and the borders measured above:
	 * the 241-line minimal window is 41 lines taller than the screen. */
	static const struct gt_screen_metrics ntsc_13 = {
		640, 200, 20, 4, 4, 4, 4, 13, 110, ROWS
	};
	struct gt_layout layout;
	struct gt_window_box box;

	opens("1920x1080, 13-pixel font", &rtg, &rtg_window);
	opens("640x256, 13-pixel font", &pal_13, &pal_13_window);
	opens("640x256, topaz 8", &pal_topaz, &pal_topaz_window);
	opens("640x200, topaz 8", &ntsc_topaz, &ntsc_topaz_window);

	memset(&layout, 0, sizeof(layout));
	memset(&box, 0, sizeof(box));
	check(gt_layout_window(&layout, &ntsc_13, &box) == 0,
		"640x200, 13-pixel font", "a window taller than the screen is "
		"reported as fitting");
	check_word((WORD)(box.outer_height - ntsc_13.height), 41,
		"640x200, 13-pixel font", "lines the screen is too short by");

	if (failures)
		return 1;
	puts("zztop_layout_test: all checks passed");
	return 0;
}
