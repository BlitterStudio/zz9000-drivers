#include <stdint.h>
#include <stdio.h>

/* A card with a queue, and other tasks that run at the points named. A read
 * draws everything written to the card so far. */
static volatile uint16_t card_dma_op, other_board_dma_op;
static unsigned written, drawn_on_card, reads;
static void (*before_write)(void), (*after_write)(void);
static void (*before_read)(void), (*after_read)(void);

static void run_once(void (**task)(void))
{
	void (*now)(void) = *task;

	*task = 0;
	if (now)
		now();
}

#define ZZ_BLITTER_OP_WRITE(reg, op) do { \
		run_once(&before_write); \
		*(reg) = (op); \
		written += (reg) == &card_dma_op; \
		run_once(&after_write); \
	} while (0)
#define ZZ_BLITTER_STATE_READ(reg) do { \
		run_once(&before_read); \
		(void)*(reg); \
		drawn_on_card = written; \
		reads++; \
		run_once(&after_read); \
	} while (0)

#include "blitter_async.h"

static int failures;
static struct ZZBlitterQueue queue;
static volatile uint32_t state_reg;

static void expect(const char *name, int actual, int expected)
{
	if (!actual == !expected)
		return;
	printf("FAIL %s: got %d, expected %d\n", name, !!actual, !!expected);
	failures++;
}

static int wanted(char *tooltype, int env_disabled)
{
	char *tool_types[] = { "ZZ9000-BEAMSYNC=YES", tooltype, NULL };

	return zz_blitter_async_wanted(tool_types, env_disabled);
}

/* The points of a submission at which another task or an interrupt can run. */
enum point {
	BEFORE_FIRST_STEP, BEFORE_WRITE, AFTER_WRITE, AFTER_SECOND_STEP, NO_WAIT
};

/* Where the first wait's second wait runs, if it has one inside it. */
enum nesting { NOT_NESTED, INSIDE_BEFORE_READ, INSIDE_AFTER_READ };

/* What the submission itself is running in the middle of. */
enum around {
	NOTHING, A_WAIT_BEFORE_READ, A_WAIT_AFTER_READ, OTHER_BOARDS_SUBMISSION,
	AROUND_COUNT
};

static const char *const around_names[AROUND_COUNT] = {
	"alone", "inside a wait before its read", "inside a wait after its read",
	"inside another board's submission"
};

static const struct interleaving {
	const char *name;
	enum point first, second;
	enum nesting nesting;
} interleavings[] = {
	{ "no wait", NO_WAIT, NO_WAIT, NOT_NESTED },

	{ "wait before the first step", BEFORE_FIRST_STEP, NO_WAIT, NOT_NESTED },
	{ "wait before the write", BEFORE_WRITE, NO_WAIT, NOT_NESTED },
	{ "wait after the write", AFTER_WRITE, NO_WAIT, NOT_NESTED },
	{ "wait after the second step", AFTER_SECOND_STEP, NO_WAIT, NOT_NESTED },

	{ "two waits before the first step",
		BEFORE_FIRST_STEP, BEFORE_FIRST_STEP, NOT_NESTED },
	{ "waits before the first step and before the write",
		BEFORE_FIRST_STEP, BEFORE_WRITE, NOT_NESTED },
	{ "waits before the first step and after the write",
		BEFORE_FIRST_STEP, AFTER_WRITE, NOT_NESTED },
	{ "waits before the first and after the second step",
		BEFORE_FIRST_STEP, AFTER_SECOND_STEP, NOT_NESTED },
	{ "two waits before the write",
		BEFORE_WRITE, BEFORE_WRITE, NOT_NESTED },
	{ "waits before and after the write",
		BEFORE_WRITE, AFTER_WRITE, NOT_NESTED },
	{ "waits before the write and after the second step",
		BEFORE_WRITE, AFTER_SECOND_STEP, NOT_NESTED },
	{ "two waits after the write",
		AFTER_WRITE, AFTER_WRITE, NOT_NESTED },
	{ "waits after the write and after the second step",
		AFTER_WRITE, AFTER_SECOND_STEP, NOT_NESTED },
	{ "two waits after the second step",
		AFTER_SECOND_STEP, AFTER_SECOND_STEP, NOT_NESTED },

	{ "nested before read, before the first step",
		BEFORE_FIRST_STEP, NO_WAIT, INSIDE_BEFORE_READ },
	{ "nested after read, before the first step",
		BEFORE_FIRST_STEP, NO_WAIT, INSIDE_AFTER_READ },
	{ "nested before read, before the write",
		BEFORE_WRITE, NO_WAIT, INSIDE_BEFORE_READ },
	{ "nested after read, before the write",
		BEFORE_WRITE, NO_WAIT, INSIDE_AFTER_READ },
	{ "nested before read, after the write",
		AFTER_WRITE, NO_WAIT, INSIDE_BEFORE_READ },
	{ "nested after read, after the write",
		AFTER_WRITE, NO_WAIT, INSIDE_AFTER_READ },
	{ "nested before read, after the second step",
		AFTER_SECOND_STEP, NO_WAIT, INSIDE_BEFORE_READ },
	{ "nested after read, after the second step",
		AFTER_SECOND_STEP, NO_WAIT, INSIDE_AFTER_READ },
};

static const struct interleaving *row;
static enum around row_around;
static int row_queued_before;

static void row_failed(const char *what)
{
	printf("FAIL %s, %s, %s: %s\n", row->name, around_names[row_around],
		row_queued_before ? "one operation queued before" : "idle card",
		what);
	failures++;
}

/* Nothing written before a wait may be undrawn when it returns. */
static void wait_checked(void)
{
	unsigned needed = written;

	zz_blitter_async_wait(&queue, &state_reg);
	if (drawn_on_card < needed)
		row_failed("a wait returned with a written operation undrawn");
}

static void at_point(enum point point)
{
	if (row->first == point) {
		if (row->nesting == INSIDE_BEFORE_READ)
			before_read = wait_checked;
		else if (row->nesting == INSIDE_AFTER_READ)
			after_read = wait_checked;
		wait_checked();
		before_read = after_read = 0;
	}
	if (row->second == point)
		wait_checked();
}

static void at_before_write(void)
{
	at_point(BEFORE_WRITE);
}

static void at_after_write(void)
{
	at_point(AFTER_WRITE);
}

static void submission(void)
{
	at_point(BEFORE_FIRST_STEP);
	before_write = at_before_write;
	after_write = at_after_write;
	zz_blitter_async_submit(&queue, 1, &card_dma_op, 3);
	at_point(AFTER_SECOND_STEP);
}

static void run_interleaving(void)
{
	unsigned before;

	queue.sent = queue.drawn = 0;
	written = drawn_on_card = reads = 0;
	if (row_queued_before) {
		zz_blitter_async_submit(&queue, 1, &card_dma_op, 3);
	} else {
		wait_checked();
		if (reads)
			row_failed("read the card with nothing sent");
	}

	switch (row_around) {
	case A_WAIT_BEFORE_READ:
		before_read = submission;
		wait_checked();
		/* A wait with nothing to read for ran nothing inside it. */
		run_once(&before_read);
		break;
	case A_WAIT_AFTER_READ:
		after_read = submission;
		wait_checked();
		run_once(&after_read);
		break;
	case OTHER_BOARDS_SUBMISSION:
		before_write = submission;
		zz_blitter_async_submit(&queue, 0, &other_board_dma_op, 3);
		break;
	default:
		submission();
		break;
	}

	wait_checked();
	before = reads;
	wait_checked();
	if (reads != before)
		row_failed("read again with everything confirmed drawn");
}

static void test_interleavings(void)
{
	unsigned i;

	for (i = 0; i < sizeof(interleavings) / sizeof(interleavings[0]); i++) {
		row = &interleavings[i];
		for (row_around = NOTHING; row_around < AROUND_COUNT; row_around++) {
			row_queued_before = 0;
			run_interleaving();
			row_queued_before = 1;
			run_interleaving();
		}
	}
}

/* A board that does not queue writes its operations and reads nothing. */
static void test_board_without_queue(void)
{
	queue.sent = queue.drawn = 0;
	reads = 0;
	other_board_dma_op = 0;
	zz_blitter_async_submit(&queue, 0, &other_board_dma_op, 3);
	expect("the operation is written", other_board_dma_op == 3, 1);
	zz_blitter_async_wait(&queue, &state_reg);
	expect("nothing to read for afterwards", reads, 0);
}

static void test_card_windows(void)
{
	/* A Zorro III board and a Zorro II board with an 8 MB window.
	 * FindCard can meet them in either order. */
	static const struct {
		unsigned long memory_base, board_size;
	} boards[2] = {
		{ 0x40010000UL, 0x10000000UL },
		{ 0x00210000UL, 0x00800000UL },
	};
	const unsigned long sixteen_mb = 0x01000000UL;
	int first, i;

	for (first = 0; first < 2; first++) {
		unsigned long window[2];

		zz_card_window_store(&window[first], boards[first].board_size);
		zz_card_window_store(&window[!first], boards[!first].board_size);

		expect("16 MB into the Zorro III board is card memory",
			zz_card_window_holds(&window[0], boards[0].memory_base,
				boards[0].memory_base + sixteen_mb), 1);
		expect("16 MB above the Zorro II base is outside it",
			zz_card_window_holds(&window[1], boards[1].memory_base,
				boards[1].memory_base + sixteen_mb), 0);
		for (i = 0; i < 2; i++) {
			unsigned long base = boards[i].memory_base;
			unsigned long end = base + boards[i].board_size - 0x10000UL;

			expect("first byte of card memory",
				zz_card_window_holds(&window[i], base, base), 1);
			expect("last byte of card memory",
				zz_card_window_holds(&window[i], base, end - 1), 1);
			expect("first byte past the window",
				zz_card_window_holds(&window[i], base, end), 0);
			expect("register space below card memory",
				zz_card_window_holds(&window[i], base, base - 1), 0);
		}
	}
}

int main(void)
{
	test_interleavings();
	test_board_without_queue();
	test_card_windows();
	/* The driver waits in WaitBlitter only after this confirmation. */
	expect("firmware has it and it is on",
		zz_blitter_async_confirmed(0x42410001UL), 1);
	expect("firmware has it but left it off",
		zz_blitter_async_confirmed(0x42410000UL), 0);
	expect("firmware without the register reads zero",
		zz_blitter_async_confirmed(0x00000000UL), 0);
	expect("floating bus", zz_blitter_async_confirmed(0xffffffffUL), 0);
	expect("magic in the wrong half",
		zz_blitter_async_confirmed(0x00014241UL), 0);

	expect("on by default", zz_blitter_async_wanted(NULL, 0), 1);
	expect("ENV turns it off", zz_blitter_async_wanted(NULL, 1), 0);
	expect("ToolType NO", wanted("ASYNCBLIT=NO", 0), 0);
	expect("ToolType off, lower case", wanted("asyncblit=off", 0), 0);
	expect("ToolType 0", wanted("ASYNCBLIT=0", 0), 0);
	expect("ToolType YES wins over ENV", wanted("ASYNCBLIT=YES", 1), 1);
	expect("bare ToolType is on", wanted("ASYNCBLIT", 1), 1);
	expect("disabled ToolType is ignored", wanted("(ASYNCBLIT=NO)", 0), 1);
	expect("longer name is another ToolType",
		wanted("ASYNCBLITTER=NO", 0), 1);

	if (failures)
		return 1;
	printf("all blitter async tests passed\n");
	return 0;
}
