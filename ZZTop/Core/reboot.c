/*
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>

#ifdef ZZTOP_REBOOT_TEST
#include "zztop_reboot_test_platform.h"
#else
#include <exec/execbase.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/expansion.h>
#endif

#include "reboot.h"
#include "zz9000_hw.h"
#include "zzcfg_query.h"

#define REBOOT_SETTLE_TICKS 150UL  /* DOS ticks: 3 seconds */
#define REBOOT_WAIT_SECONDS 20UL

BOOL zztop_reboot_supported(ULONG address)
{
	struct Library *ExpansionBase;
	BOOL safe;
	UWORD value, present;

	/* The config mailbox's selected key is shared with other tasks. */
	Forbid();
	value = zzcfg_query(address, ZZ_CFG_KEY_HOST_REBOOT, &present);
	Permit();
	if (present != 1 || value != ZZ_CFG_HOST_REBOOT_ABI)
		return FALSE;

	/* Even ZZTop's code or stack could be in the card's Fast RAM.
	 * Veto on the actual AutoConfig memory device, not the saved CFG. */
	ExpansionBase = OpenLibrary((CONST_STRPTR)"expansion.library", 0);
	if (!ExpansionBase)
		return FALSE;
	safe = FindConfigDev(NULL, ZZ9000_MNT_MANUFACTURER,
		ZZ9000_PRODUCT_Z3_FASTRAM) == NULL;
	CloseLibrary(ExpansionBase);
	return safe;
}

static UWORD beam_line(void)
{
#ifdef ZZTOP_REBOOT_TEST
	return reboot_test_beam_line();
#else
	UWORD pos = *(volatile UWORD *)0xDFF004;  /* VPOSR */
	UWORD hpos = *(volatile UWORD *)0xDFF006; /* VHPOSR */

	return (UWORD)(((pos & 7) << 8) | (hpos >> 8));
#endif
}

/* With interrupts off, wait using the native chipset, not timer.device or
 * the card. Bound the poll count in case the beam stops. */
static void __attribute__((noinline)) wait_frames(ULONG frames, ULONG limit)
{
	UWORD previous = beam_line();

	while (frames && limit--) {
		UWORD line = beam_line();

		if (previous > line && previous - line > 100)
			frames--;
		previous = line;
	}
}

void zztop_reboot(ULONG address)
{
	BPTR output = Output();
	UWORD vblank_hz = SysBase->VBlankFrequency;
	ULONG frames = REBOOT_WAIT_SECONDS * (vblank_hz ? vblank_hz : 50);
	volatile ULONG poll_limit = frames * 600000UL;

	if (fflush(stdout) == EOF || (output && !Flush(output)))
		return;
	Delay(REBOOT_SETTLE_TICKS);
	if (!zztop_reboot_supported(address))
		return;

	/* The card stops answering Zorro once it resets. Keep interrupts off
	 * and make no further card accesses, including graphics and disk I/O. */
	Disable();
	ZZCFG_REG_WRITE(address, ZZ_REG_HOST_REBOOT, ZZ_HOST_REBOOT_ARM_WORD);
	__asm__ volatile("nop" ::: "memory");
	ZZCFG_REG_WRITE(address, ZZ_REG_HOST_REBOOT, ZZ_HOST_REBOOT_GO_WORD);
	__asm__ volatile("nop" ::: "memory");
	wait_frames(frames, poll_limit);
	ColdReboot();
	for (;;) {}  /* Never resume OS or driver activity after the request. */
}
