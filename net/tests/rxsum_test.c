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

				memset(dst_base, GUARD, sizeof(dst_area));
				zznet_read_copy(src, dst, n);
				CHECK(memcmp(dst, src, n) == 0);
				CHECK(dst[-1] == GUARD && dst[n] == GUARD);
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

/* A stand-in for a stack's read request and its two functions. */
struct fake_req {
	uint32_t data_length;      /* ios2_DataLength */
	uint8_t *buffer;           /* what the stack hands out, or NULL */
	uint32_t capacity;         /* taken from data_length when asked */
	unsigned asked, summed;
	uint32_t sum, sum_len;
};

static void *fake_ask(void *cookie)
{
	struct fake_req *r = cookie;

	r->asked++;
	r->capacity = r->data_length;
	return r->buffer;
}

static void fake_sum(void *cookie, uint32_t sum, uint32_t len)
{
	struct fake_req *r = cookie;

	r->summed++;
	r->sum = sum;
	r->sum_len = len;
}

/* A short packet and then a full one on the same request: the reader must
 * see the new length when it is asked for its buffer, not the one before. */
static int length_is_set_before_the_reader_is_asked(void)
{
	static uint32_t src_area[(MAX_LEN + 16) / 4];
	static uint32_t dst_area[(MAX_LEN + 16) / 4];
	static const uint32_t lens[] = { 46, 1500, 28, 1500 };
	uint8_t *src = (uint8_t *)src_area + 2;
	struct fake_req r;
	uint32_t i, seed = 777;

	for (i = 0; i < sizeof(src_area); i++) {
		seed = seed * 1103515245u + 12345u;
		((uint8_t *)src_area)[i] = (uint8_t)(seed >> 16);
	}
	memset(&r, 0, sizeof(r));
	r.buffer = (uint8_t *)dst_area;
	for (i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
		memset(dst_area, GUARD, sizeof(dst_area));
		CHECK(zznet_read_own(&r, &r.data_length, fake_ask, fake_sum,
		                     src, lens[i]) == 1);
		CHECK(r.asked == i + 1 && r.summed == i + 1);
		CHECK(r.capacity == lens[i]);
		CHECK(r.data_length == lens[i] && r.sum_len == lens[i]);
		CHECK(memcmp(dst_area, src, lens[i]) == 0);
		CHECK(((uint8_t *)dst_area)[lens[i]] == GUARD);
		CHECK(same_sum((uint16_t)r.sum, reference_sum(src, lens[i])));
	}
	return EXIT_SUCCESS;
}

/* No sum function: the packet is copied and nothing is summed. No buffer
 * function, a NULL buffer or one off a longword: nothing is written and the
 * caller is told to take another path. */
static int other_readers_take_the_right_path(void)
{
	static uint32_t src_area[64];
	static uint32_t dst_area[64];
	uint8_t *src = (uint8_t *)src_area;
	struct fake_req r;
	uint32_t i;

	for (i = 0; i < sizeof(src_area); i++)
		src[i] = (uint8_t)(i * 7 + 1);

	memset(&r, 0, sizeof(r));
	r.buffer = (uint8_t *)dst_area;
	memset(dst_area, GUARD, sizeof(dst_area));
	CHECK(zznet_read_own(&r, &r.data_length, fake_ask, NULL, src, 200) == 1);
	CHECK(r.asked == 1 && r.summed == 0 && r.capacity == 200);
	CHECK(memcmp(dst_area, src, 200) == 0);
	CHECK(((uint8_t *)dst_area)[200] == GUARD);

	memset(dst_area, GUARD, sizeof(dst_area));
	CHECK(zznet_read_own(&r, &r.data_length, NULL, fake_sum, src, 100) == 0);
	CHECK(r.asked == 1 && r.summed == 0);

	r.buffer = NULL;
	CHECK(zznet_read_own(&r, &r.data_length, fake_ask, fake_sum, src, 100) == 0);
	r.buffer = (uint8_t *)dst_area + 2;
	CHECK(zznet_read_own(&r, &r.data_length, fake_ask, fake_sum, src, 100) == 0);
	CHECK(r.asked == 3 && r.summed == 0);
	for (i = 0; i < sizeof(dst_area); i++)
		CHECK(((uint8_t *)dst_area)[i] == GUARD);
	return EXIT_SUCCESS;
}

int main(void)
{
	if (every_length_copies_and_sums() ||
	    carries_are_kept() ||
	    length_is_set_before_the_reader_is_asked() ||
	    other_readers_take_the_right_path())
		return EXIT_FAILURE;

	puts("rxsum_test: OK");
	return EXIT_SUCCESS;
}
