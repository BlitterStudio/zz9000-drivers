/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>

#include "../sprite_visibility.h"

int main(void)
{
	const uint32_t z3 = 1;
	const uint32_t modern = z3 | zz_sprite_flags(0x0300);
	const uint32_t legacy = z3 | zz_sprite_flags(0x0209);

	/* A software pointer can leave the last request at FALSE even
	 * though P96 still passes the Workbench pixel format. */
	assert(zz_sprite_command(modern, 1, 0) == 1);
	assert(zz_sprite_command(modern, 0, 0) == 2);

	/* A 2.9 image change must not queue a hide before the show. */
	assert(zz_sprite_command(legacy, 0, 0) == 1);
	assert(zz_sprite_command(legacy, 1, 0) == 1);

	/* Leaving the board (RGBFB_NONE) hides either pointer. */
	assert(zz_sprite_command(legacy, 0, 1) == 2);
	assert(zz_sprite_command(modern, 0, 1) == 2);
	assert(zz_sprite_command(legacy, -1, 1) == 1);
	assert(zz_sprite_command(modern, -1, 1) == 1);
	puts("sprite visibility checks passed");
	return 0;
}
