/* ZZ9000 RTG/SDK memory ownership boundaries. */

#ifndef ZZ9000_MEMORY_LAYOUT_H
#define ZZ9000_MEMORY_LAYOUT_H

#include <stdint.h>
#include "../include/zz9000_aperture.h"

/*
 * Z3 main-board window, as offsets from P96's MemoryBase (ARM 0x00200000).
 * P96 runs its own allocator over [MemoryBase, MemoryBase + MemorySize) for
 * screens and every bitmap ZZ_AllocBitMap declines; the firmware cannot see
 * those allocations. MemorySize therefore stops exactly at the GFXData
 * scratch, where the firmware's host-visible heap begins (template scratch,
 * capture backing, off-screen surfaces from ACC_OP_ALLOC_SURFACE, SDK
 * allocations, mailbox and audio rings).
 */
#define Z3_GFXDATA_ADDR  0x031F0000UL
/* The first 1 KB of the scratch area holds the planar colour table, which
 * stays valid between calls. Everything else is staged after it. */
#define Z3_COLOURS_ADDR  0x03200000UL
#define ZZ_COLOURS_SIZE  0x400UL
#define Z3_TEMPLATE_ADDR (Z3_COLOURS_ADDR + ZZ_COLOURS_SIZE)
/* The firmware reserves 1 MB (RTG_TEMPLATE_SCRATCH_SIZE) and hands out the
 * memory after it to off-screen bitmaps and SDK clients. */
#define Z3_TEMPLATE_SIZE (0x100000UL - ZZ_COLOURS_SIZE)
#define ZZ_Z3_P96_MEMORY_ARM_START 0x00200000UL
#define ZZ_Z3_P96_MEMORY_SIZE      Z3_GFXDATA_ADDR
#define ZZ_Z3_P96_MEMORY_ARM_END \
	(ZZ_Z3_P96_MEMORY_ARM_START + ZZ_Z3_P96_MEMORY_SIZE)

/* Rows of a planar blit that fit the Zorro III scratch area at once. */
static inline uint32_t zz_z3_planar_rows(uint32_t line_size, uint32_t depth,
	uint32_t rows)
{
	uint32_t row_bytes = line_size * depth;

	return row_bytes && rows > Z3_TEMPLATE_SIZE / row_bytes ?
		Z3_TEMPLATE_SIZE / row_bytes : rows;
}

static inline int zz_z2_staging_fits(uint32_t prefix, uint32_t unit_size,
	uint32_t count)
{
	return prefix <= ZZ_Z2_TEMPLATE_SIZE &&
		(count == 0 || unit_size <=
			(ZZ_Z2_TEMPLATE_SIZE - prefix) / count);
}

#endif /* ZZ9000_MEMORY_LAYOUT_H */
