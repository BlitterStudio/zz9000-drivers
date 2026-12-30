/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZZ9000_SPRITE_VISIBILITY_H
#define ZZ9000_SPRITE_VISIBILITY_H

#include <stdint.h>

#define CARDFLAG_LEGACY_SPRITE 128U

static inline uint32_t zz_sprite_flags(uint16_t fwrev)
{
	return fwrev < 0x0300 ? CARDFLAG_LEGACY_SPRITE : 0;
}

/* Firmware 2.9 processes a pending hide after a show, even when P96
 * asked to show last. Keep the sprite on across image changes there,
 * but always hide it when the pointer leaves the board (RGBFB_NONE).
 * From 3.0 the last request wins and hidden positions are retained. */
static inline uint16_t zz_sprite_command(uint32_t flags, int activate, int no_format)
{
	if (activate || ((flags & CARDFLAG_LEGACY_SPRITE) && !no_format))
		return 1; /* show */
	return 2; /* hide */
}

#endif
