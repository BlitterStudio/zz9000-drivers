#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct ModeInfo {
	uint16_t Width, Height, HorTotal, VerTotal;
	uint32_t PixelClock;
};

struct RenderInfo {
	void *Memory;
	int16_t BytesPerRow;
};

struct BitMapExtra {
	struct RenderInfo RenderInfo;
};

struct BoardInfo {
	struct ModeInfo *ModeInfo;
	struct BitMapExtra *BitMapExtra;
	void *VisibleBitMap;
	int16_t XOffset, YOffset, YSplit;
	uint8_t *RegisterBase;
};

#define BEAM(us) (0x56420000U | (us))

static unsigned reads;

static uint32_t read_beam(const struct BoardInfo *b)
{
	const uint32_t *words = (const void *)b->RegisterBase;
	unsigned i = reads++;

	/* Repeat the last word indefinitely, but never hang the test runner. */
	if (i == 1000000) {
		fprintf(stderr, "FAIL: beam polling did not terminate\n");
		exit(EXIT_FAILURE);
	}
	return words[i < 3 ? i : 2];
}

#define ZZ_BEAM_READ(b) read_beam(b)
#include "../beam_scroll.h"

static int failures;
static int checks;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

static unsigned scroll(const struct BoardInfo *b, const struct RenderInfo *r,
	int x, int y, int dx, int dy, int w, int h)
{
	reads = 0;
	zz_beam_scroll(b, r, x, y, dx, dy, w, h, 4);
	return reads;
}

static unsigned scroll_down(const struct BoardInfo *b, const struct RenderInfo *r)
{
	return scroll(b, r, 480, 409, 480, 410, 512, 192);
}

static void test_countdown(struct BoardInfo b, const struct RenderInfo *r)
{
	uint32_t words[] = { BEAM(8500), BEAM(8000), BEAM(6800) };
	b.RegisterBase = (uint8_t *)words;

	/* Scanout still crosses the destination at 8000 us, but not at 6800. */
	CHECK(scroll_down(&b, r) == 3);
	CHECK(scroll(&b, r, 480, 411, 480, 410, 512, 192) == 3);
	CHECK(scroll(&b, r, 479, 410, 480, 410, 512, 192) == 3);
	CHECK(scroll(&b, r, 481, 410, 480, 410, 512, 192) == 3);

	words[0] = BEAM(13000);
	CHECK(scroll_down(&b, r) == 1);
	words[0] = BEAM(6000);
	CHECK(scroll_down(&b, r) == 1);
	words[0] = BEAM(0xffff);
	CHECK(scroll_down(&b, r) == 1);
	words[0] = BEAM(0);
	CHECK(scroll_down(&b, r) == 1);
	words[0] = 8500;
	CHECK(scroll_down(&b, r) == 1);

	/* Clearing row 889 from here would take more than 4 ms. */
	words[0] = BEAM(9500);
	CHECK(scroll(&b, r, 480, 409, 480, 410, 512, 480) == 1);

	words[0] = BEAM(8500);
	words[1] = BEAM(9000);
	CHECK(scroll_down(&b, r) == 2);
	words[1] = words[2] = words[0];
	CHECK(scroll_down(&b, r) > 1);
}

static void test_bypass(struct BoardInfo b, struct RenderInfo r)
{
	CHECK(scroll(&b, &r, 480, 409, 480, 410, 64, 40) == 0);
	CHECK(scroll(&b, &r, 480, 410, 992, 410, 512, 192) == 0);
	CHECK(scroll(&b, &r, 480, 218, 480, 410, 512, 192) == 0);
	CHECK(scroll(&b, &r, 480, 410, 480, 410, 512, 192) == 0);
	CHECK(scroll(&b, &r, 1408, 410, 1409, 410, 512, 192) == 0);
	CHECK(scroll(&b, &r, 480, 888, 480, 889, 512, 192) == 0);
	CHECK(scroll(&b, &r, -1, 410, 0, 410, 512, 192) == 0);
	CHECK(scroll(&b, &r, 480, -1, 480, 0, 512, 192) == 0);

	r.BytesPerRow += 4;
	CHECK(scroll_down(&b, &r) == 0);
	r.BytesPerRow -= 4;
	r.Memory = (uint8_t *)r.Memory + 4;
	CHECK(scroll_down(&b, &r) == 0);
	r = b.BitMapExtra->RenderInfo;

	b.YSplit = 540;
	CHECK(scroll_down(&b, &r) == 0);
	b.YSplit = 0;
	b.XOffset = 1;
	CHECK(scroll_down(&b, &r) == 0);
	b.XOffset = 0;
	b.YOffset = 1;
	CHECK(scroll_down(&b, &r) == 0);
	b.YOffset = 0;

	b.ModeInfo->HorTotal = 2300;
	CHECK(scroll_down(&b, &r) == 0);
}

int main(void)
{
	struct ModeInfo mode = { 1920, 1080, 2200, 1125, 148571429U };
	uint32_t pixels[2];
	struct BitMapExtra visible = { { pixels, 7680 } };
	struct RenderInfo render = visible.RenderInfo;
	uint32_t words[] = { BEAM(8500), BEAM(8000), BEAM(6800) };
	struct BoardInfo board = {
		.ModeInfo = &mode,
		.BitMapExtra = &visible,
		.VisibleBitMap = &visible,
		.RegisterBase = (uint8_t *)words
	};

	test_countdown(board, &render);
	test_bypass(board, render);

	if (failures) {
		printf("%d of %d beam scroll checks failed\n", failures, checks);
		return 1;
	}
	printf("all %d beam scroll checks passed\n", checks);
	return 0;
}
