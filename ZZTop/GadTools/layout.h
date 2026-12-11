/*
 * ZZTop GadTools window geometry: the layout tier, the window size and the
 * window position for a screen's measurements. It makes no AmigaOS calls,
 * so common/tests/zztop_layout_test.c runs it on the host.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZZTOP_GT_LAYOUT_H
#define ZZTOP_GT_LAYOUT_H

#include <exec/types.h>

#define MAX_WORD(a, b) (((WORD)(a) > (WORD)(b)) ? (WORD)(a) : (WORD)(b))

struct TextAttr;

struct gt_layout {
	const struct TextAttr *font;
	WORD font_x;
	WORD font_y;
	WORD border_left;
	WORD border_top;
	WORD width;
	WORD height;
	WORD page_left;
	WORD page_top;
	WORD page_width;
	WORD page_height;
	WORD row_height;
	WORD row_step;
	WORD section_gap;
	WORD body_top;
	WORD body_bottom;
	BOOL compact;
};

/* What the geometry is computed from. The first seven fields are the
 * struct Screen members Width, Height, BarHeight and WBorLeft to
 * WBorBottom. */
struct gt_screen_metrics {
	WORD width;
	WORD height;
	WORD bar_height;
	WORD wbor_left;
	WORD wbor_top;
	WORD wbor_right;
	WORD wbor_bottom;
	WORD font_y;         /* height of the screen font */
	WORD sidebar_width;  /* page list, measured in the screen font */
	UWORD rows;          /* body rows of the tallest page */
};

enum gt_tier {
	GT_TIER_NORMAL = 0,
	GT_TIER_COMPACT,
	GT_TIER_MINIMAL      /* page title in the window title, no section gaps */
};

/* Where the window opens, how tall it is with its title bar and borders,
 * and the tier it was laid out in. */
struct gt_window_box {
	WORD left;
	WORD top;
	WORD outer_height;
	UWORD tier;
};

/* Lines between the screen's title bar and the bottom of the screen. */
static inline WORD gt_layout_usable_height(const struct gt_screen_metrics *m)
{
	return (WORD)(m->height - m->bar_height - 1);
}

/* The window height Intuition opens for layout->height inner lines: its
 * title bar is WBorTop plus the screen font plus one line. */
static inline WORD gt_layout_outer_height(const struct gt_layout *layout,
	const struct gt_screen_metrics *m)
{
	return (WORD)(m->wbor_top + m->font_y + 1 + layout->height +
		m->wbor_bottom);
}

/* Fill the layout for one tier. font, font_x and font_y stay the caller's. */
static inline void gt_layout_measure(struct gt_layout *layout,
	const struct gt_screen_metrics *m, UWORD tier)
{
	int minimal = tier == GT_TIER_MINIMAL;
	/* Lines between the title bar and the page, and below the status
	 * row: without the top one the page list and the heading touch the
	 * title bar. */
	WORD margin = minimal ? 2 : 4;
	WORD screen_inner = (WORD)(m->width - m->wbor_left - m->wbor_right);
	WORD wanted_width = MAX_WORD(570, m->sidebar_width + 450);
	WORD status_bottom;

	layout->compact = tier != GT_TIER_NORMAL;
	if (minimal) {
		layout->row_height = (WORD)(m->font_y + 4);
		layout->row_step = (WORD)(layout->row_height + 1);
		layout->section_gap = 0;
	} else {
		layout->section_gap = tier == GT_TIER_COMPACT ?
			MAX_WORD(2, m->font_y / 4) : MAX_WORD(5, m->font_y / 2);
		layout->row_height = MAX_WORD(14, m->font_y + 6);
		layout->row_step = (WORD)(layout->row_height + layout->section_gap);
	}
	layout->border_left = m->wbor_left;
	layout->border_top = (WORD)(m->wbor_top + m->font_y + 1);
	layout->page_top = (WORD)(layout->border_top + margin);
	layout->width = wanted_width < screen_inner ? wanted_width : screen_inner;
	layout->page_left = (WORD)(layout->border_left + m->sidebar_width + 8);
	layout->page_width = (WORD)(layout->width - m->sidebar_width - 12);
	layout->body_top = (WORD)(layout->page_top +
		(minimal ? 0 : layout->row_step * 2));
	layout->body_bottom = (WORD)(layout->body_top +
		layout->row_step * (WORD)m->rows);
	status_bottom = (WORD)(layout->body_bottom + layout->section_gap +
		layout->row_height);
	layout->height = (WORD)(status_bottom + margin - layout->border_top);
	layout->page_height = (WORD)(layout->body_bottom - layout->page_top);
}

/* Lay the window out in the first tier that fits below the screen's title
 * bar, else in the minimal tier, and place it: centred across the screen
 * and in the room below the title bar. A minimal window taller than that
 * room covers part of the title bar and ends on the screen's last line:
 * Intuition does not open a window that reaches past its screen. Returns 0
 * when the minimal window is taller than the screen; box->outer_height
 * then says by how much. */
static inline int gt_layout_window(struct gt_layout *layout,
	const struct gt_screen_metrics *m, struct gt_window_box *box)
{
	WORD usable = gt_layout_usable_height(m);
	UWORD tier = GT_TIER_NORMAL;

	gt_layout_measure(layout, m, tier);
	while (gt_layout_outer_height(layout, m) > usable && tier < GT_TIER_MINIMAL)
		gt_layout_measure(layout, m, ++tier);
	box->tier = tier;
	box->outer_height = gt_layout_outer_height(layout, m);
	box->left = (WORD)((m->width - layout->width) / 2);
	if (box->outer_height <= usable)
		box->top = (WORD)((usable - box->outer_height) / 2 +
			m->bar_height + 1);
	else
		box->top = (WORD)(m->height - box->outer_height);
	return box->outer_height <= m->height;
}

#endif /* ZZTOP_GT_LAYOUT_H */
