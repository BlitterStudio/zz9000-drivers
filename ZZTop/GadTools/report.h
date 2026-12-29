/*
 * ZZTop card features and module remedies for Diagnostics, Modules and
 * the saved report.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZZTOP_GT_REPORT_H
#define ZZTOP_GT_REPORT_H

#include <exec/types.h>

#define GT_FEATURE_COUNT 20

enum gt_feature_state {
	GT_FEATURE_YES,
	GT_FEATURE_NOT_REPORTED,   /* the card does not report it */
	GT_FEATURE_ZORRO_II,       /* needs a Zorro III bus */
	GT_FEATURE_NOT_FITTED,
	GT_FEATURE_NOT_AVAILABLE,  /* Amiga-side software is missing */
	GT_FEATURE_UNKNOWN         /* cannot be asked without zz9k.library */
};

struct gt_feature {
	const char *name;          /* at most 18 characters */
	enum gt_feature_state state;
};

/* Read what the card and the SDK library report. Queries the card: call on
 * a sync or an explicit action, not from a timer tick. */
void gt_features(struct gt_feature features[GT_FEATURE_COUNT]);
const char *gt_feature_state_text(enum gt_feature_state state);

/* What to do about a module in this ZZ9K_MODULE_* state, or NULL when it
 * needs nothing. At most 36 characters. */
const char *gt_module_remedy(ULONG state);

#endif /* ZZTOP_GT_REPORT_H */
