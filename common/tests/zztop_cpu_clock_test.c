/*
 * Host test for how ZZTop words the live ARM CPU clock
 * (ZZTop/Core/cpu_clock_text.h).
 *
 * With a thermal limit the key 48 bits no longer tell the speed: a CPU held
 * at 900 or 667 MHz has ZZ_CFG_CPU_CLOCK_LOW clear, like one at an
 * overclocked working clock.
 *
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>

#include <exec/types.h>
typedef short BOOL;
#include "cpu_clock_text.h"

#define AUTO  ZZ_CPU_CLOCK_AUTO
#define PERF  ZZ_CPU_CLOCK_PERFORMANCE
#define SAVE  ZZ_CPU_CLOCK_POWERSAVE
#define LOW   ZZ_CFG_CPU_CLOCK_LOW
#define DEEP  ZZ_CFG_CPU_CLOCK_DEEP
/* Key 53 with a limit code and the MHz the CPU runs at. */
#define KEY53(code, mhz) ((UWORD)((code) << 14 | (mhz)))

static const struct {
	const char *what;
	UWORD state, overclock, thermal;
	const char *running;
	const char *status;
} cases[] = {
	{ "old firmware at work", PERF, 0, 0,
		"667 MHz", "CPU 667 MHz" },
	{ "old firmware, deep idle", AUTO | LOW | DEEP, 1000, 0,
		"400 MHz, idle (1000 MHz at work)", "CPU 400 MHz" },
	{ "old firmware, power saving", SAVE | LOW, 0, 0,
		"500 MHz (power saving)", "CPU 500 MHz" },
	{ "no limit", PERF, 1000, KEY53(0, 1000),
		"1000 MHz", "CPU 1000 MHz" },
	{ "no limit, idle", AUTO | LOW, 0, KEY53(0, 500),
		"500 MHz, idle (667 MHz at work)", "CPU 500 MHz" },
	{ "power saving reports no limit", SAVE | LOW, 1000, KEY53(0, 500),
		"500 MHz (power saving)", "CPU 500 MHz" },
	{ "limited to 900", PERF, 1000, KEY53(1, 900),
		"900 MHz (thermal limit)", "CPU 900 MHz (thermal)" },
	/* Bits 13..11 are reserved. */
	{ "limited to 667", PERF, 1100, KEY53(2, 667) | 0x3800,
		"667 MHz (thermal limit)", "CPU 667 MHz (thermal)" },
	{ "stock clock limited to 500", AUTO | LOW, 0, KEY53(3, 500),
		"500 MHz (thermal limit)", "CPU 500 MHz (thermal)" },
	{ "idle below the limit", AUTO | LOW | DEEP, 1000, KEY53(1, 400),
		"400 MHz, idle, thermal limit 900", "CPU 400 MHz (thermal)" },
	{ "waking under a higher ceiling", AUTO, 1100, KEY53(1, 667),
		"667 MHz, thermal limit 900", "CPU 667 MHz (thermal)" },
	{ "clock still changing", PERF, 1000, KEY53(1, 1000),
		"1000 MHz, thermal limit 900", "CPU 1000 MHz (thermal)" }
};

int main(void)
{
	char text[48];
	int failures = 0;
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		cpu_clock_running_text(text, sizeof(text), cases[i].state,
			cases[i].overclock, cases[i].thermal);
		if (strcmp(text, cases[i].running) != 0) {
			printf("FAIL: %s: running \"%s\", expected \"%s\"\n",
				cases[i].what, text, cases[i].running);
			failures++;
		}
		cpu_clock_status_text(text, sizeof(text), cases[i].state,
			cases[i].overclock, cases[i].thermal);
		if (strcmp(text, cases[i].status) != 0) {
			printf("FAIL: %s: status \"%s\", expected \"%s\"\n",
				cases[i].what, text, cases[i].status);
			failures++;
		}
	}
	if (failures)
		return 1;
	puts("zztop_cpu_clock_test: all checks passed");
	return 0;
}
