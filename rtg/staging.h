/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Uploads of template, planar and colour data into the card's scratch area. */
#ifndef ZZ9000_STAGING_H
#define ZZ9000_STAGING_H

#include <stdint.h>
#include <string.h>

typedef uint32_t __attribute__((__may_alias__, __aligned__(1))) StagingLong;
typedef uint16_t __attribute__((__may_alias__, __aligned__(1))) StagingWord;

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define ZZ_STAGING_BE16(v) (v)
#define ZZ_STAGING_BE32(v) (v)
#else
#define ZZ_STAGING_BE16(v) __builtin_bswap16(v)
#define ZZ_STAGING_BE32(v) __builtin_bswap32(v)
#endif

/* Row pitch on the card for len source bytes. */
static inline uint32_t zz_staging_pitch(uint32_t len)
{
	return (len + 3) & ~3UL;
}

/* Copy h rows of len bytes to dst, which is longword aligned, as is dst_pitch
 * (at least zz_staging_pitch(len)). Source reads never leave the len bytes.
 *
 * memcpy() is Exec's CopyMem(), which moves several longwords at a time. That
 * is over twice as fast for wide rows from Chip RAM, but its fixed cost per
 * row is too high for glyphs and small icons. Those rows are copied here in
 * whole longword writes: a byte costs as much Zorro time as a longword.
 * volatile keeps GCC from turning the loop back into memcpy(). */
#define ZZ_STAGING_MEMCPY_MIN 12

static inline void zz_stage_rows(void *dst, const uint8_t *src, uint32_t len,
	int32_t src_pitch, uint32_t dst_pitch, uint32_t h)
{
	uint8_t *row = dst;
	uint32_t longs = len >> 2, tail = len & 3;

	if (len >= ZZ_STAGING_MEMCPY_MIN) {
		while (h--) {
			memcpy(row, src, len);
			row += dst_pitch;
			src += src_pitch;
		}
		return;
	}
	while (h--) {
		volatile uint32_t *out = (volatile uint32_t *)row;
		const uint8_t *in = src;
		uint32_t n = longs;

		while (n--) {
			*out++ = *(const StagingLong *)in;
			in += 4;
		}
		if (tail) {
			uint32_t last = 0;

			if (tail & 2) {
				last = (uint32_t)ZZ_STAGING_BE16(*(const StagingWord *)in) << 16;
				in += 2;
			}
			if (tail & 1)
				last |= (uint32_t)*in << (tail == 3 ? 8 : 24);
			*out = ZZ_STAGING_BE32(last);
		}
		row += dst_pitch;
		src += src_pitch;
	}
}

/* What the reserved colour table on the card holds. Entries from valid up are
 * unknown. */
struct StagedColours {
	const volatile void *card;
	uint32_t valid;
	uint32_t colours[256];
};

/* Colours a planar source of this depth can select. */
static inline uint32_t zz_staged_colour_count(uint32_t depth)
{
	return depth >= 8 ? 256 : 1UL << depth;
}

/* Write only the entries that differ from what the card already has. */
static inline void zz_stage_colours(struct StagedColours *staged,
	volatile uint32_t *card, const uint32_t *colours, uint32_t count)
{
	uint32_t i;

	if (staged->card != card) {
		staged->card = card;
		staged->valid = 0;
	}
	for (i = 0; i < count; i++) {
		uint32_t colour = colours[i];

		if (i >= staged->valid || staged->colours[i] != colour) {
			staged->colours[i] = colour;
			card[i] = colour;
		}
	}
	if (count > staged->valid)
		staged->valid = count;
}

#endif
