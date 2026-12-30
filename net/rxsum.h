/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Read from the RX window into the staging buffer or a reader's own
 * buffer, optionally taking the Internet checksum. No Amiga headers.
 *
 * For a stack that offers SANA-II's direct buffer (S2_DMACopyToBuff32): the
 * frame then crosses the Zorro bus once and is written once, where staging
 * writes it twice (window to db_RxStage, db_RxStage to the stack's buffer).
 *
 * The sum is for a stack that asks for it with S2_PN_RxSum. That tag is a
 * PrismNet extension, not part of SANA-II; a stack that does not pass it
 * gets the plain copy (zznet_read_copy).
 */
#ifndef ZZNET_RXSUM_H
#define ZZNET_RXSUM_H

#include <stdint.h>
#include <string.h>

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
		/* ADDX keeps the carry between 32-byte blocks. MOVEM, LEA,
		 * MOVE to a data register and DBRA leave X alone. */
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
			/* `dst` may sit 2 bytes off a longword here (leading
			 * word taken, or a caller's own choice). */
			memcpy(dst, &v, sizeof v);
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

/* Plain copy for staged frames and direct reads without a checksum.
 * On a 68060 reading the Zorro III window, a per-longword loop spends
 * as much time on instructions as on the bus. MOVEM copies 32 bytes
 * per iteration using eight registers. */
static inline void zznet_read_copy(const volatile uint8_t *src, uint8_t *dst,
                                   uint32_t n)
{
	if (((uintptr_t)src & 2) && n >= 2) {
		*(uint16_t *)dst = *(const volatile uint16_t *)src;
		src += 2; dst += 2; n -= 2;
	}

	if (((uintptr_t)src & 3) == 0) {
		uint32_t longs = n >> 2;

#if defined(__mc68000__) || defined(__m68k__)
		if (longs >= 8) {
			register uint32_t *d __asm__("a0") = (uint32_t *)dst;
			register const volatile uint32_t *s __asm__("a1") =
				(const volatile uint32_t *)src;
			register uint32_t cnt __asm__("d0") = (longs >> 3) - 1;

			__asm__ volatile(
				"1:	movem.l (%1)+,%%d1-%%d7/%%a2\n"
				"	movem.l %%d1-%%d7/%%a2,(%0)\n"
				"	lea 32(%0),%0\n"
				"	dbra %2,1b\n"
				: "+a"(d), "+a"(s), "+d"(cnt)
				:
				: "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a2", "cc", "memory");
			dst = (uint8_t *)d;
			src = (const volatile uint8_t *)s;
			longs &= 7;
		}
#endif
		while (longs--) {
			uint32_t v = *(const volatile uint32_t *)src;
			memcpy(dst, &v, sizeof v);
			src += 4; dst += 4;
		}
		n &= 3;
	}

	while (n >= 2) {
		*(uint16_t *)dst = *(const volatile uint16_t *)src;
		src += 2; dst += 2; n -= 2;
	}
	if (n)
		*dst = *src;
}

/* The two functions a stack may offer for its own buffer. device.c defines
 * ZZNET_OWN_TYPES and supplies them with the registers SANA-II passes
 * arguments in; a host test uses plain C functions. */
#ifndef ZZNET_OWN_TYPES
typedef void *(*zznet_own_ask)(void *cookie);
typedef void (*zznet_own_sum)(void *cookie, uint32_t sum, uint32_t len);
typedef uint32_t zznet_own_len;
#endif

/* Deliver `len` bytes of cooked payload at `src` into the reader's own
 * buffer. Returns 1 when the buffer was filled, 0 when the reader offers
 * none for this request (no function, NULL, or not longword aligned) and
 * the caller has to take another path.
 *
 * `*req_len` is the request's ios2_DataLength. It is set before the reader
 * is asked: SANA-II R3 gives the size of the buffer in terms of that field,
 * and a reused request still holds the length of the packet before.
 *
 * The sum is taken only for a reader that asks for it (`sum`). */
static inline int zznet_read_own(void *cookie, zznet_own_len *req_len,
                                 zznet_own_ask ask, zznet_own_sum sum,
                                 const volatile uint8_t *src, uint32_t len)
{
	uint8_t *own;

	if (!ask)
		return 0;
	*req_len = len;
	own = (uint8_t *)(*ask)(cookie);
	if (!own || ((uintptr_t)own & 3))
		return 0;
	if (sum)
		(*sum)(cookie, zznet_read_sum(src, own, len), len);
	else
		zznet_read_copy(src, own, len);
	return 1;
}

#endif /* ZZNET_RXSUM_H */
