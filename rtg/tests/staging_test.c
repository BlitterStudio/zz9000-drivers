#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../staging.h"

static int failures;
static int checks;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

/* Every row length and source alignment, with the last source byte right
 * before an unmapped page so that a read past the row faults. */
static void test_rows(void)
{
	long page = sysconf(_SC_PAGESIZE);
	uint8_t *map = mmap(NULL, 3 * page, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	uint8_t *end = map + 2 * page;
	uint32_t card[256], len, extra, h = 5, y, i;

	if (map == MAP_FAILED || mprotect(end, page, PROT_NONE))
		abort();
	for (i = 0; i < 2 * (uint32_t)page; i++)
		map[i] = (uint8_t)(i * 37 + (i >> 8));
	for (len = 1; len <= 41; len++) {
		for (extra = 0; extra < 5; extra++) {
			uint32_t src_pitch = len + extra, pitch = zz_staging_pitch(len);
			const uint8_t *src = end - (h - 1) * src_pitch - len;
			const uint8_t *out = (const uint8_t *)card;
			int same = 1, clean = 1;

			memset(card, 0xa5, sizeof(card));
			zz_stage_rows(card, src, len, src_pitch, pitch, h);
			for (y = 0; y < h; y++)
				same &= !memcmp(out + y * pitch, src + y * src_pitch, len);
			for (i = h * pitch; i < sizeof(card); i++)
				clean &= out[i] == 0xa5;
			CHECK(pitch >= len && !(pitch & 3));
			CHECK(same);
			CHECK(clean);
		}
	}
	munmap(map, 3 * page);
}

static void test_colours(void)
{
	static struct StagedColours staged;
	uint32_t card[256], other[256], colours[256], i;

	for (i = 0; i < 256; i++)
		colours[i] = i * 0x01020304U;
	memset(card, 0, sizeof(card));
	CHECK(zz_staged_colour_count(1) == 2);
	CHECK(zz_staged_colour_count(4) == 16);
	CHECK(zz_staged_colour_count(8) == 256);
	CHECK(zz_staged_colour_count(24) == 256);

	/* A shallow image must not mark deeper entries as sent. */
	zz_stage_colours(&staged, card, colours, 16);
	CHECK(!memcmp(card, colours, 16 * 4));
	CHECK(card[16] == 0);
	zz_stage_colours(&staged, card, colours, 256);
	CHECK(!memcmp(card, colours, sizeof(card)));

	/* Unchanged entries are not written again; a changed one is. */
	card[3] = 0xdeadbeef;
	colours[200] ^= 0xff;
	zz_stage_colours(&staged, card, colours, 256);
	CHECK(card[3] == 0xdeadbeef);
	CHECK(card[200] == colours[200]);

	/* Another board, or a reset, gets the complete table. */
	memset(other, 0, sizeof(other));
	zz_stage_colours(&staged, other, colours, 256);
	CHECK(!memcmp(other, colours, sizeof(other)));
	staged.card = NULL;
	zz_stage_colours(&staged, other, colours, 2);
	zz_stage_colours(&staged, card, colours, 256);
	CHECK(!memcmp(card, colours, sizeof(card)));
}

int main(void)
{
	test_rows();
	test_colours();
	if (failures) {
		printf("%d/%d staging checks failed\n", failures, checks);
		return 1;
	}
	printf("%d staging checks passed\n", checks);
	return 0;
}
