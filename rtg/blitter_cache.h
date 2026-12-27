/*
 * Small helpers for ZZ9000 blitter register and descriptor writes.
 *
 * The firmware keeps the latest register values, so a repeated write of the
 * same value to the same board can be skipped on slow Zorro II setup paths.
 * The card also keeps them over an Amiga reset, so a value counts as known
 * only once this driver has written it.
 */

#ifndef ZZ9000_BLITTER_CACHE_H
#define ZZ9000_BLITTER_CACHE_H

#include <stdint.h>

/* Two adjacent, four-byte-aligned descriptor halves can share one Zorro III
 * 32-bit transaction. Their byte layout must match two individual 16-bit
 * stores: the ARM firmware byte-swaps each half on its own, in card memory or,
 * for a queued operation (blitter_async.h), in its copy. The driver writes
 * every field an operation reads before each command, so it never depends on
 * what an earlier command left there.
 * may_alias permits writing the existing uint16_t fields through a word. */
typedef uint32_t __attribute__((__may_alias__)) BlitterDescriptorWord;

static inline void blitter_write_descriptor_pair(volatile uint16_t *fields,
	uint16_t first, uint16_t second)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	*(volatile BlitterDescriptorWord *)fields =
		((uint32_t)first << 16) | second;
#elif __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	*(volatile BlitterDescriptorWord *)fields =
		((uint32_t)second << 16) | first;
#else
#error Unknown byte order for descriptor writes
#endif
}

/* Zorro II starts a pattern fill with a 16-bit write of the row count and
 * bit 15. The firmware takes the count from the low byte and draws nothing for
 * 0 rows, so 128 rows (size 7) is the tallest pattern it can draw. */
static inline int blitter_z2_pattern_fits(uint8_t size)
{
	return size <= 7;
}

struct BlitterRegisterCache {
	const volatile void *registers;
	uint32_t valid;
	uint16_t src_pitch;
	uint16_t user1;
	uint16_t user2;
	uint32_t rgb2;
	uint32_t src_offset;
	uint32_t dst_offset;
	uint32_t rgb;
	uint16_t dst_pitch;
	uint16_t colormode;
	uint16_t x1, y1, x2, y2, x3, y3;
};

enum {
	BLITTER_CACHE_SRC_PITCH = 1u << 0,
	BLITTER_CACHE_USER1     = 1u << 1,
	BLITTER_CACHE_USER2     = 1u << 2,
	BLITTER_CACHE_RGB2      = 1u << 3,
	BLITTER_CACHE_SRC_OFFSET= 1u << 4,
	BLITTER_CACHE_DST_OFFSET= 1u << 5,
	BLITTER_CACHE_RGB       = 1u << 6,
	BLITTER_CACHE_DST_PITCH = 1u << 7,
	BLITTER_CACHE_COLORMODE = 1u << 8,
	BLITTER_CACHE_X1        = 1u << 9,
	BLITTER_CACHE_Y1        = 1u << 10,
	BLITTER_CACHE_X2        = 1u << 11,
	BLITTER_CACHE_Y2        = 1u << 12,
	BLITTER_CACHE_X3        = 1u << 13,
	BLITTER_CACHE_Y3        = 1u << 14,
};

static inline void blitter_cache_reset(struct BlitterRegisterCache *cache)
{
	cache->registers = 0;
	cache->valid = 0;
	cache->src_pitch = 0;
	cache->user1 = 0;
	cache->user2 = 0;
	cache->rgb2 = 0;
}

static inline void blitter_cache_select(struct BlitterRegisterCache *cache,
	const volatile void *registers)
{
	if (cache->registers != registers) {
		cache->registers = registers;
		cache->valid = 0;
	}
}

static inline void blitter_cache_invalidate(struct BlitterRegisterCache *cache,
	const volatile void *registers, uint32_t bits)
{
	blitter_cache_select(cache, registers);
	cache->valid &= ~bits;
}

static inline int blitter_cache_write16_needed(struct BlitterRegisterCache *cache,
	const volatile void *registers, uint32_t bit, uint16_t *slot, uint16_t value)
{
	blitter_cache_select(cache, registers);
	if (!(cache->valid & bit) || *slot != value) {
		*slot = value;
		cache->valid |= bit;
		return 1;
	}

	return 0;
}

static inline int blitter_cache_src_pitch_write_needed(struct BlitterRegisterCache *cache,
	const volatile void *registers, uint16_t value)
{
	blitter_cache_select(cache, registers);
	cache->src_pitch = value;
	cache->valid &= ~BLITTER_CACHE_SRC_PITCH;
	return 1;
}

static inline int blitter_cache_write32_needed(struct BlitterRegisterCache *cache,
	const volatile void *registers, uint32_t bit, uint32_t *slot, uint32_t value)
{
	blitter_cache_select(cache, registers);
	if (!(cache->valid & bit) || *slot != value) {
		*slot = value;
		cache->valid |= bit;
		return 1;
	}

	return 0;
}

#endif
