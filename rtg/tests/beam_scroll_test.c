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
	uint32_t CardFlags;
};

#define BEAM(us) (0x56420000U | (us))
/* Threshold for the (480,410) 512x192 destination used below. */
#define BOTTOM 7014U

static unsigned reads, clock_reads;

/* Simulated time: a card read takes 10 us and an E-clock read 5 us. */
static uint64_t sim_ns;
static uint32_t sim_countdown, last_sample;
static uint32_t clock_hz, clock_base;
static int clock_stalled;

static void check_termination(unsigned count)
{
	if (count == 1000000) {
		fprintf(stderr, "FAIL: beam polling did not terminate\n");
		exit(EXIT_FAILURE);
	}
}

static uint32_t read_beam(const struct BoardInfo *b)
{
	const uint32_t *words = (const void *)b->RegisterBase;
	unsigned i = reads++;

	/* Repeat the last word indefinitely, but never hang the test runner. */
	check_termination(i);
	if (sim_countdown) {
		uint64_t us = sim_ns / 1000;
		last_sample = us < sim_countdown ? sim_countdown - (uint32_t)us : 0;
		sim_ns += 10000;
		return BEAM(last_sample);
	}
	return words[i < 3 ? i : 2];
}

static uint32_t read_clock(uint32_t *ticks)
{
	uint64_t now = sim_ns;

	check_termination(clock_reads++);
	sim_ns += 5000;
	if (!clock_hz)
		return 0;
	*ticks = clock_base;
	if (!clock_stalled)
		*ticks += (uint32_t)(now * clock_hz / 1000000000U);
	return clock_hz;
}

static unsigned slept, sleep_calls, wake_lag;
static int skip_sleep;

static void simulate_sleep(unsigned us)
{
	sleep_calls++;
	if (!skip_sleep) {
		slept += us;
		sim_ns += (us + wake_lag) * 1000U;
	}
}

#define ZZ_BEAM_SLEEP(b, us) ((void)(b), simulate_sleep(us))
#define ZZ_BEAM_READ(b) read_beam(b)
#define ZZ_BEAM_CLOCK(ticks) read_clock(ticks)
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

static void sim_start(uint32_t countdown, uint32_t hz, uint32_t base, int stalled)
{
	sim_ns = 0;
	sim_countdown = countdown;
	last_sample = countdown;
	clock_hz = hz;
	clock_base = base;
	clock_stalled = stalled;
	clock_reads = 0;
	slept = sleep_calls = wake_lag = skip_sleep = 0;
}

static void test_local_clock(struct BoardInfo b, const struct RenderInfo *r)
{
	static const uint32_t rates[] = { 1000000, 709379 };
	/* The second base wraps the low word during the wait. */
	static const uint32_t bases[] = { 0, 0xffffff00U };
	unsigned i, j, count;

	for (i = 0; i < 2; i++) {
		for (j = 0; j < 2; j++) {
			sim_start(9500, rates[i], bases[j], 0);
			count = scroll_down(&b, r);
			CHECK(count < 15);
			CHECK(sleep_calls == 1 && slept == 9500 - BOTTOM - 650);
			CHECK(clock_reads > 0);
			CHECK(last_sample <= BOTTOM);
			CHECK(last_sample >= BOTTOM - 48);
		}

		sim_start(9500, rates[i], 0, 0);
		wake_lag = 900;
		scroll_down(&b, r);
		CHECK(sleep_calls == 1 && last_sample > BOTTOM - 400 && last_sample <= BOTTOM);

		sim_start(9500, rates[i], 0, 0);
		skip_sleep = 1;
		scroll_down(&b, r);
		CHECK(sleep_calls == 1 && last_sample <= BOTTOM && last_sample >= BOTTOM - 48);

		sim_start(BOTTOM + 1100, rates[i], 0, 0);
		scroll_down(&b, r);
		CHECK(sleep_calls == 1 && slept == 450 && last_sample <= BOTTOM);

		sim_start(BOTTOM + 1099, rates[i], 0, 0);
		scroll_down(&b, r);
		CHECK(!sleep_calls && clock_reads > 0 && last_sample <= BOTTOM);

		/* A short wait is left to the card. */
		sim_start(BOTTOM + 40, rates[i], 0, 0);
		scroll_down(&b, r);
		CHECK(clock_reads == 0);
		CHECK(last_sample <= BOTTOM);

		/* A stopped E-clock must not spend the rest of the scan. */
		sim_start(9500, rates[i], 0xffffffffU, 1);
		scroll_down(&b, r);
		CHECK(clock_reads > 0);
		CHECK(last_sample <= BOTTOM);
		CHECK(last_sample > 0);
	}

	sim_start(9500, 0, 0, 0);
	scroll_down(&b, r);
	CHECK(clock_reads <= 2);
	CHECK(!sleep_calls);
	CHECK(last_sample <= BOTTOM);
	CHECK(last_sample >= BOTTOM - 48);

	/* No wait, no E-clock access. */
	sim_start(BOTTOM - 500, 1000000, 0, 0);
	CHECK(scroll_down(&b, r) == 1);
	CHECK(clock_reads == 0);
	sim_start(13000, 1000000, 0, 0);
	CHECK(scroll_down(&b, r) == 1);
	CHECK(clock_reads == 0);
}

static void test_burst_scroll(struct BoardInfo b, const struct RenderInfo *r)
{
	/* A downward copy at 300 waits only if it can finish before the
	 * next scan reaches its top. Check the last eligible height. */
	sim_start(7000, 1000000, 0, 0);
	CHECK(scroll(&b, r, 0, 299, 0, 300, 1920, 367) > 1);
	CHECK(scroll(&b, r, 0, 299, 0, 300, 1920, 368) == 0);
	b.CardFlags = CARDFLAG_BURST_SCROLL;
	sim_start(5500, 1000000, 0, 0);
	CHECK(scroll(&b, r, 0, 299, 0, 300, 1920, 473) > 1);
	CHECK(scroll(&b, r, 0, 299, 0, 300, 1920, 474) == 0);

	/* The upward copy can now clear the bottom before scanout. */
	sim_start(BOTTOM + 3300, 1000000, 0, 0);
	CHECK(scroll(&b, r, 200, 411, 200, 410, 1280, 192) == 1);
	b.CardFlags = 0;
	CHECK(scroll(&b, r, 200, 411, 200, 410, 1280, 192) > 1);

	/* A tall 252-byte row copy cannot fit at the legacy rate.
	 * At 256 bytes the burst path makes the same height eligible. */
	b.CardFlags = CARDFLAG_BURST_SCROLL;
	sim_start(2000, 1000000, 0, 0);
	CHECK(scroll(&b, r, 480, 9, 480, 10, 63, 1050) == 0);
	CHECK(scroll(&b, r, 480, 9, 480, 10, 64, 1050) > 1);
}

/* Time to copy this many bytes at the fastest or slowest expected speed. */
static double copy_us(double bytes, int fast)
{
	if (!fast)
		return 128 + bytes / 384;
	return bytes <= 524288 ? bytes / 1536 : 524288 / 1536.0 + (bytes - 524288) / 640;
}

/* Compare the copy of every row with the scan of the same row in this
 * frame and the next. */
static int crosses(const struct ModeInfo *m, uint32_t phase, int up, int dy,
	int w, int h, int fast)
{
	const double line = m->HorTotal * 1e6 / m->PixelClock, period = m->VerTotal * line;
	int row;

	for (row = 0; row < h; row++) {
		int done = up ? row : h - 1 - row;
		double start = phase - copy_us(done * w * 4.0, fast);
		double end = phase - copy_us((done + 1) * w * 4.0, fast);
		double scan = (m->Height - dy - row) * line;

		if (start > scan - line || end < scan - period)
			return 1;
	}
	return 0;
}

static void test_follow_beam(struct BoardInfo b, const struct RenderInfo *r)
{
	static const struct ModeInfo modes[] = {
		{ 1920, 1080, 2200, 1125, 148571429U },
		{ 2560, 1440, 3328, 1465, 146428571U },
		{ 1600, 1200, 2160, 1242, 161904762U },
		{ 1280, 1024, 1688, 1066, 108000000U },
		{ 640, 480, 800, 525, 25000000U }
	};
	unsigned i, j, waits, crossed;
	int dir;
	uint32_t start;

	b.CardFlags = CARDFLAG_BURST_SCROLL;
	/* These up and sideways copies start 254 us before the scan leaves
	 * the band. A downward copy still waits for all of it. */
	sim_start(BOTTOM + 254, 1000000, 0, 0);
	CHECK(scroll(&b, r, 480, 411, 480, 410, 512, 192) == 1);
	sim_start(BOTTOM + 254, 1000000, 0, 0);
	CHECK(scroll(&b, r, 479, 410, 480, 410, 512, 192) == 1);
	sim_start(BOTTOM + 255, 1000000, 0, 0);
	CHECK(scroll(&b, r, 480, 411, 480, 410, 512, 192) > 1);
	sim_start(BOTTOM + 254, 1000000, 0, 0);
	CHECK(scroll_down(&b, r) > 1);
	CHECK(last_sample <= BOTTOM);

	/* Too tall for a downward copy, but an upward one can follow. It
	 * can't catch the beam from the middle of the band, so it copies. */
	sim_start(10000, 1000000, 0, 0);
	CHECK(scroll(&b, r, 0, 299, 0, 300, 1920, 720) == 0);
	CHECK(scroll(&b, r, 0, 301, 0, 300, 1920, 720) > 1);
	sim_start(8500, 1000000, 0, 0);
	CHECK(scroll(&b, r, 0, 301, 0, 300, 1920, 720) == 1);

	/* However fast or slow the copy, one that waited never meets the beam. */
	for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		struct ModeInfo m = modes[i];

		b.ModeInfo = &m;
		waits = crossed = 0;
		for (j = 1; j <= 24; j++)
			for (dir = 0; dir < 2; dir++)
				for (start = 200; start < 32000; start += 200) {
					int w = m.Width / (1 + j % 3), h = m.Height * j / 26;
					int dy = dir ? 8 : 9;

					sim_start(start, 1000000, 0, 0);
					if (scroll(&b, r, 0, 17 - dy, 0, dy, w, h) < 2)
						continue;
					waits++;
					crossed += crosses(&m, last_sample, dir, dy, w, h, 0);
					crossed += crosses(&m, last_sample, dir, dy, w, h, 1);
				}
		CHECK(waits > 100);
		CHECK(crossed == 0);
	}
}

static void test_bypass(struct BoardInfo b, struct RenderInfo r)
{
	sim_start(0, 1000000, 0, 0);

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
	CHECK(clock_reads == 0);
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
	test_local_clock(board, &render);
	test_burst_scroll(board, &render);
	test_follow_beam(board, &render);
	test_bypass(board, render);

	if (failures) {
		printf("%d of %d beam scroll checks failed\n", failures, checks);
		return 1;
	}
	printf("all %d beam scroll checks passed\n", checks);
	return 0;
}
