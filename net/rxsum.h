/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Read a received packet from the RX window straight into a reader's own
 * buffer and take its Internet checksum in the same pass. No Amiga headers.
 *
 * For a stack that offers SANA-II's direct buffer (S2_DMACopyToBuff32): the
 * frame then crosses the Zorro bus once and is written once, where staging
 * writes it twice (window to db_RxStage, db_RxStage to the stack's buffer).
 */
#ifndef ZZNET_RXSUM_H
#define ZZNET_RXSUM_H

#include <stdint.h>

static inline uint32_t zznet_sum_fold(uint32_t sum)
{
	sum = (sum >> 16) + (sum & 0xffff);
	sum = (sum >> 16) + (sum & 0xffff);
	return sum;
}

/* Copy `n` bytes from `src` to `dst` and return their 16-bit one's
 * complement sum, not inverted: the data taken as 16-bit words in memory
 * order, a last odd byte counting as the first byte of a word. Both
 * addresses are even. `src` is read once, in longwords on longword
 * addresses apart from a leading word (the cooked payload of a legacy slot
 * sits 2 bytes off) and the tail; `dst` is written in the same pieces. */
static inline uint16_t zznet_read_sum(const volatile uint8_t *src, uint8_t *dst,
                                      uint32_t n)
{
	uint32_t sum = 0;

	if (((uintptr_t)src & 2) && n >= 2) {
		uint16_t w = *(const volatile uint16_t *)src;
		*(uint16_t *)dst = w;
		sum = w;
		src += 2; dst += 2; n -= 2;
	}

	if (((uintptr_t)src & 3) == 0) {
		uint32_t longs = n >> 2;

#if defined(__mc68000__) || defined(__m68k__)
		/* 32 bytes per block, as zznet_copy_blocks. ADDX keeps the carry
		 * from block to block: MOVEM, LEA, MOVE to a data register and
		 * DBRA leave X alone. */
		if (longs >= 8) {
			register uint32_t *d __asm__("a0") = (uint32_t *)dst;
			register const volatile uint32_t *s __asm__("a1") =
				(const volatile uint32_t *)src;
			register uint32_t acc __asm__("d0") = sum;
			register uint32_t cnt __asm__("d1") = (longs >> 3) - 1;

			__asm__ volatile(
				"	moveq #0,%%d2\n"
				"	add.l %%d2,%%d2\n"
				"1:	movem.l (%1)+,%%d2-%%d7/%%a2-%%a3\n"
				"	movem.l %%d2-%%d7/%%a2-%%a3,(%0)\n"
				"	lea 32(%0),%0\n"
				"	addx.l %%d2,%2\n"
				"	addx.l %%d3,%2\n"
				"	addx.l %%d4,%2\n"
				"	addx.l %%d5,%2\n"
				"	addx.l %%d6,%2\n"
				"	addx.l %%d7,%2\n"
				"	move.l %%a2,%%d2\n"
				"	addx.l %%d2,%2\n"
				"	move.l %%a3,%%d2\n"
				"	addx.l %%d2,%2\n"
				"	dbra %3,1b\n"
				"	moveq #0,%%d2\n"
				"	addx.l %%d2,%2\n"
				: "+a"(d), "+a"(s), "+d"(acc), "+d"(cnt)
				:
				: "d2", "d3", "d4", "d5", "d6", "d7", "a2", "a3", "cc", "memory");
			sum = acc;
			dst = (uint8_t *)d;
			src = (const volatile uint8_t *)s;
			longs &= 7;
		}
#endif
		while (longs--) {
			uint32_t v = *(const volatile uint32_t *)src;
			*(uint32_t *)dst = v;
			sum += v;
			sum += (sum < v);
			src += 4; dst += 4;
		}
		n &= 3;
	}

	sum = (sum >> 16) + (sum & 0xffff);
	while (n >= 2) {
		uint16_t w = *(const volatile uint16_t *)src;
		*(uint16_t *)dst = w;
		sum += w;
		src += 2; dst += 2; n -= 2;
	}
	if (n) {
		uint16_t w = 0;
		uint8_t b = *src;
		*dst = b;
		*(uint8_t *)&w = b;
		sum += w;
	}
	return (uint16_t)zznet_sum_fold(sum);
}

#endif /* ZZNET_RXSUM_H */
