/*
 * ZZTop's wording for the live ARM CPU clock, from config keys 48, 52 and
 * 53. It makes no AmigaOS calls, so common/tests/zztop_cpu_clock_test.c
 * runs it on the host.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZZTOP_CPU_CLOCK_TEXT_H
#define ZZTOP_CPU_CLOCK_TEXT_H

#include <exec/types.h>
#include <stdio.h>
#include "zzcfg_query.h"

struct cpu_clock_reading {
	UWORD now;      /* MHz the CPU runs at */
	UWORD working;  /* MHz of the working clock */
	UWORD limit;    /* MHz of the thermal limit, 0 while it lowers nothing */
};

/* state is key 48, overclock key 52 (0 at 667 MHz) and thermal key 53.
 * A thermal of 0 means the firmware does not report it: the speed then
 * follows from the key 48 bits. */
static inline struct cpu_clock_reading cpu_clock_read(UWORD state,
	UWORD overclock, UWORD thermal)
{
	static const UWORD limits[4] = { 0, 900, 667, 500 };
	struct cpu_clock_reading r;

	r.working = overclock ? overclock : 667;
	r.limit = limits[thermal >> ZZ_CFG_CPU_THERMAL_CODE_SHIFT];
	if (thermal)
		r.now = thermal & ZZ_CFG_CPU_THERMAL_MHZ_MASK;
	else
		r.now = (state & ZZ_CFG_CPU_CLOCK_DEEP) ? 400 :
			(state & ZZ_CFG_CPU_CLOCK_LOW) ? 500 : r.working;
	return r;
}

/* The Clocks page's "Running at" field. Only Auto idles: a lower clock under
 * another policy is forced or still changing over. */
static inline void cpu_clock_running_text(char *buf, size_t size, UWORD state,
	UWORD overclock, UWORD thermal)
{
	struct cpu_clock_reading r = cpu_clock_read(state, overclock, thermal);
	UWORD policy = state & ZZ_CFG_CPU_CLOCK_POLICY_MASK;
	BOOL idle = policy == ZZ_CPU_CLOCK_AUTO &&
		(r.now == 400 || (r.now == 500 && r.limit != 500));

	if (r.limit && idle)
		snprintf(buf, size, "%u MHz, idle, thermal limit %u",
			(unsigned)r.now, (unsigned)r.limit);
	else if (r.limit && r.now == r.limit)
		snprintf(buf, size, "%u MHz (thermal limit)", (unsigned)r.now);
	else if (r.limit)
		snprintf(buf, size, "%u MHz, thermal limit %u",
			(unsigned)r.now, (unsigned)r.limit);
	else if (idle)
		snprintf(buf, size, "%u MHz, idle (%u MHz at work)",
			(unsigned)r.now, (unsigned)r.working);
	else if (r.now != r.working && policy == ZZ_CPU_CLOCK_POWERSAVE)
		snprintf(buf, size, "%u MHz (power saving)", (unsigned)r.now);
	else
		snprintf(buf, size, "%u MHz", (unsigned)r.now);
}

/* The CPU part of the Status page's "Clocks" row. Returns the length, as
 * snprintf does. */
static inline int cpu_clock_status_text(char *buf, size_t size, UWORD state,
	UWORD overclock, UWORD thermal)
{
	struct cpu_clock_reading r = cpu_clock_read(state, overclock, thermal);

	return snprintf(buf, size, "CPU %u MHz%s", (unsigned)r.now,
		r.limit ? " (thermal)" : "");
}

#endif /* ZZTOP_CPU_CLOCK_TEXT_H */
