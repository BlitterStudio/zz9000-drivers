/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZZ9000_VBLANK_IRQ_H
#define ZZ9000_VBLANK_IRQ_H

#include <stdint.h>

/* CONFIG reads report pending sources. Writes are commands, not a mask
 * to read, modify and write back. Bit 7 selects vblank alone; disabling
 * the source also clears its pending interrupt in the firmware. */
enum {
	ZZ_VBLANK_STATUS = 0x04,
	ZZ_VBLANK_DISABLE = 0x80,
	ZZ_VBLANK_ENABLE = 0x82
};

enum {
	ZZ_VBLANK_OFF,
	ZZ_VBLANK_ARMED
};

/* Caller excludes the hard interrupt. P96 can wait for this retrace
 * before switching back to RTG, so visibility must not gate a request. */
static inline int zz_vblank_request(volatile uint32_t *state,
	volatile uint16_t *config, int enabled)
{
	int armed = *state == ZZ_VBLANK_ARMED;

	if (enabled) {
		*state = ZZ_VBLANK_ARMED;
		*config = ZZ_VBLANK_ENABLE;
	} else if (armed) {
		*config = ZZ_VBLANK_DISABLE;
		*state = ZZ_VBLANK_OFF;
	}
	return armed;
}

/* P96 re-arms a one-shot server when it needs another retrace. Don't
 * even read the card for unrelated interrupts while we're idle. */
static inline int zz_vblank_take(volatile uint32_t *state, volatile uint16_t *config)
{
	if (*state != ZZ_VBLANK_ARMED || !(*config & ZZ_VBLANK_STATUS))
		return 0;

	*config = ZZ_VBLANK_DISABLE;
	*state = ZZ_VBLANK_OFF;
	return 1;
}

#endif
