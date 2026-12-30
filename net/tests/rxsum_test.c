/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rxsum.h"

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
		return EXIT_FAILURE; \
	} \
} while (0)

#define MAX_LEN 1518
#define GUARD   0xA5

/* The same sum, a byte at a time: words in memory order, so it matches
 * zznet_read_sum on a host of either byte order. */
static uint16_t reference_sum(const uint8_t *p, uint32_t n)
{
	uint32_t sum = 0;
	uint32_t i;

	for (i = 0; i + 1 < n; i += 2) {
		uint16_t w;
		memcpy(&w, p + i, 2);
		sum += w;
	}
	if (n & 1) {
		uint16_t w = 0;
		memcpy(&w, p + n - 1, 1);
		sum += w;
	}
	return (uint16_t)zznet_sum_fold(sum);
}

static int same_sum(uint16_t a, uint16_t b)
{
	/* 0 and 0xffff are the same value in one's complement. */
	return a == b || (a == 0 && b == 0xffff) || (a == 0xffff && b == 0);
}

/* Every length, both phases of the source (a legacy slot's payload is 2 bytes
 * off a longword, an OFFSET2 slot's is on one) and both of the destination. */
static int every_length_copies_and_sums(void)
{
	static uint32_t src_area[(MAX_LEN + 16) / 4];
	static uint32_t dst_area[(MAX_LEN + 16) / 4];
	uint8_t *src_base = (uint8_t *)src_area;
	uint8_t *dst_base = (uint8_t *)dst_area;
	uint32_t n, i, seed = 12345;
	unsigned sp, dp;

	for (i = 0; i < sizeof(src_area); i++) {
		seed = seed * 1103515245u + 12345u;
		src_base[i] = (uint8_t)(seed >> 16);
	}
	for (sp = 0; sp <= 2; sp += 2) {
		for (dp = 0; dp <= 2; dp += 2) {
			for (n = 0; n <= MAX_LEN; n++) {
				const uint8_t *src = src_base + 4 + sp;
				uint8_t *dst = dst_base + 4 + dp;
				uint16_t got;

				memset(dst_base, GUARD, sizeof(dst_area));
				got = zznet_read_sum(src, dst, n);
				CHECK(memcmp(dst, src, n) == 0);
				CHECK(dst[-1] == GUARD && dst[n] == GUARD);
				CHECK(same_sum(got, reference_sum(src, n)));
			}
		}
	}
	return EXIT_SUCCESS;
}

/* All ones: the carries must come round and not be lost between blocks. */
static int carries_are_kept(void)
{
	static uint32_t src_area[(MAX_LEN + 16) / 4];
	static uint32_t dst_area[(MAX_LEN + 16) / 4];
	uint32_t n;

	memset(src_area, 0xff, sizeof(src_area));
	for (n = 2; n <= MAX_LEN; n += 2) {
		uint16_t got = zznet_read_sum((uint8_t *)src_area + 2,
		                              (uint8_t *)dst_area, n);
		CHECK(got == 0xffff);
	}
	return EXIT_SUCCESS;
}

int main(void)
{
	if (every_length_copies_and_sums() ||
	    carries_are_kept())
		return EXIT_FAILURE;

	puts("rxsum_test: OK");
	return EXIT_SUCCESS;
}
