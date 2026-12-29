#include <stdint.h>
#include <stdio.h>
#include <string.h>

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

static void card_batch_write(volatile uint16_t *reg, uint16_t value);
static uint32_t card_batch_read(volatile uint16_t *reg);
static void card_word_write(volatile uint32_t *word, uint32_t value);
static void card_tag_write(volatile uint32_t *tag, uint32_t value);

#define ZZ_BLITTER_BATCH_WRITE(reg, value) card_batch_write((reg), (value))
#define ZZ_BLITTER_BATCH_READ(reg) card_batch_read(reg)
#define ZZ_BLITTER_WORD_WRITE(word, value) card_word_write((word), (value))
#define ZZ_BLITTER_TAG_WRITE(slot, value) card_tag_write(&(slot)->tag, (value))

#include "blitter_batch.h"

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

/* Firmware with a ring. It looks at the tags only when the register is
 * written, the latest the real one may. Word 0 of each command holds its
 * position in the stream, so a lost or repeated one shows. */
static struct ZZBlitterSlot ring[ZZ_BLITTER_BATCH_SLOTS];
static volatile uint16_t batch_reg;
static uint32_t batch_state, batch_state_after_enable;
static unsigned enables, kicks, taken;
static uint8_t expected_seq;
static void (*at_word)(void), (*at_tag)(void), (*at_kick)(void);

static void card_take_slots(void)
{
	for (;;) {
		struct ZZBlitterSlot *slot =
			&ring[(uint8_t)(expected_seq - 1U) % ZZ_BLITTER_BATCH_SLOTS];

		if (slot->tag >> 24 != expected_seq)
			return;
		expect("commands are taken once each, in order",
			slot->word[0] == (taken | ZZ_BLITTER_WORD_READY), 1);
		memset(slot->word, 0, sizeof(slot->word));
		taken++;
		expected_seq++;
	}
}

static void card_batch_write(volatile uint16_t *reg, uint16_t value)
{
	expect("the write goes to the batch register", reg == &batch_reg, 1);
	if (value == ZZ_BLITTER_BATCH_ENABLE) {
		enables++;
		memset(ring, 0, sizeof(ring));
		expected_seq = 1;
		batch_state = batch_state_after_enable;
		return;
	}
	expect("a kick writes 0", value == 0, 1);
	kicks++;
	run_once(&at_kick);
	card_take_slots();
}

static uint32_t card_batch_read(volatile uint16_t *reg)
{
	expect("the read comes from the batch register", reg == &batch_reg, 1);
	return batch_state;
}

static void card_word_write(volatile uint32_t *word, uint32_t value)
{
	expect("no word is written twice before the card takes it", !*word, 1);
	*word = value;
	run_once(&at_word);
}

static void card_tag_write(volatile uint32_t *tag, uint32_t value)
{
	struct ZZBlitterSlot *slot = &ring[(uint8_t)((value >> 24) - 1U) %
		ZZ_BLITTER_BATCH_SLOTS];

	expect("the tag goes into the slot of its sequence number",
		tag == &slot->tag, 1);
	*tag = value;
	written++;
	run_once(&at_tag);
}

static struct ZZBlitterBatch batch;

static void batch_start(void)
{
	batch_state = ZZ_BLITTER_BATCH_MAGIC;
	batch_state_after_enable = ZZ_BLITTER_BATCH_MAGIC | 1U;
	enables = kicks = taken = 0;
	written = drawn_on_card = reads = 0;
	queue.sent = queue.drawn = 0;
	expect("the session starts",
		zz_blitter_batch_enable(&batch, &batch_reg, ring), 1);
}

static void batch_send(uint8_t op, uint8_t colormode, uint8_t operand)
{
	uint32_t bits = zz_blitter_batch_word(zz_blitter_batch_slot(&batch),
		0, written);

	zz_blitter_batch_submit(&queue, &batch, bits, op, colormode, operand);
}

static void test_batch_high_bits(void)
{
	static const uint32_t tag_bit[ZZ_BLITTER_BATCH_WORDS] = {
		1UL << 10, 1UL << 11, 1UL << 12, 1UL << 13, 1UL << 14,
		1UL << 15, 1UL << 20, 1UL << 21, 1UL << 22
	};
	const uint32_t plain = 0x01090302UL; /* sequence 1, op 9, 3, 2 */

	for (unsigned i = 0; i < ZZ_BLITTER_BATCH_WORDS; i++) {
		for (unsigned high = 0; high < 2; high++) {
			uint32_t value = (high ? 0x80000000UL : 0) | (i + 1);
			uint32_t bits;

			batch_start();
			bits = zz_blitter_batch_word(zz_blitter_batch_slot(&batch),
				i, value);
			zz_blitter_batch_submit(&queue, &batch, bits, 9, 3, 2);
			expect("the word is marked and keeps its low bits",
				ring[0].word[i] == (0x80000000UL | (i + 1)), 1);
			expect("the tag carries the word's high bit",
				ring[0].tag == (plain | (high ? tag_bit[i] : 0)), 1);
		}
	}
}

static void test_batch_handshake(void)
{
	static const uint32_t without_ring[] = { 0, 0x42410001UL, 0x5A420200UL };
	unsigned i;

	for (i = 0; i < sizeof(without_ring) / sizeof(without_ring[0]); i++) {
		batch_state = without_ring[i];
		enables = 0;
		expect("no session without the ring",
			zz_blitter_batch_enable(&batch, &batch_reg, ring), 0);
		expect("and nothing written", enables, 0);
	}

	batch_state = ZZ_BLITTER_BATCH_MAGIC;
	batch_state_after_enable = ZZ_BLITTER_BATCH_MAGIC;
	expect("no session unless the firmware confirms it",
		zz_blitter_batch_enable(&batch, &batch_reg, ring), 0);

	/* A session left active is started over. */
	batch_state = batch_state_after_enable = ZZ_BLITTER_BATCH_MAGIC | 1U;
	enables = 0;
	batch.seq = 77;
	expect("an active session starts again",
		zz_blitter_batch_enable(&batch, &batch_reg, ring), 1);
	expect("the firmware is told", enables == 1, 1);
	expect("the sequence starts at 1", batch.seq == 1, 1);
}

static void test_batch_targets(void)
{
	batch_start();
	expect("a miss sends the target and both high bits",
		zz_blitter_batch_target(&batch, 0x80000010UL, 0x8000, 176) ==
		(ZZ_BLITTER_TAG_TARGET | (1UL << 21) | (1UL << 22)), 1);
	expect("destination offset", ring[0].word[7] == 0x80000010UL, 1);
	expect("destination and source pitch", ring[0].word[8] == 0x800000B0UL, 1);
	ring[0].word[7] = ring[0].word[8] = 0;
	expect("a hit adds no tag bits",
		zz_blitter_batch_target(&batch, 0x80000010UL, 0x8000, 176) == 0, 1);
	expect("and writes no word",
		!ring[0].word[7] && !ring[0].word[8], 1);

	batch_start();
	expect("first destination at offset zero", zz_blitter_target_changed(&batch, 0, 160, 176), 1);
	batch_send(4, 1, 0x0C);
	for (unsigned i = 1; i < 8; i++) {
		expect("the next slot needs its own pitches", zz_blitter_target_changed(&batch, 0, 160, 176), 1);
		batch_send(4, 1, 0x0C);
	}
	expect("a fill can reuse the destination", zz_blitter_target_changed(&batch, 0, 160, 0), 0);
	expect("a copy still has the source pitch", zz_blitter_target_changed(&batch, 0, 160, 176), 0);
	expect("changed source pitch", zz_blitter_target_changed(&batch, 0, 160, 192), 1);
	expect("changed destination pitch", zz_blitter_target_changed(&batch, 0, 176, 0), 1);
	expect("source pitch lost to the fill", zz_blitter_target_changed(&batch, 0, 176, 192), 1);
	expect("changed surface", zz_blitter_target_changed(&batch, 4096, 176, 192), 1);
	batch_start();
	expect("new session at the same address", zz_blitter_target_changed(&batch, 4096, 176, 192), 1);
}

static void test_batch_ring(void)
{
	unsigned i;

	batch_start();
	batch_send(2, 2, 0xA5);
	expect("first tag", ring[0].tag == 0x010202A5UL, 1);
	batch_send(4, 1, 0x0C);
	expect("second tag", ring[1].tag == 0x0204010CUL, 1);

	/* Three times round the sequence numbers. */
	for (i = 3; i <= 800; i++) {
		expect("no slot is reused before the card has taken it",
			written - taken < ZZ_BLITTER_BATCH_SLOTS, 1);
		batch_send(9, 0, 0xFF);
		expect("one kick after every eighth command", kicks == i / 8, 1);
		if (i == 255)
			expect("sequence 255", ring[6].tag == 0xFF0900FFUL, 1);
		if (i == 256)
			expect("sequence 0 takes the last slot",
				ring[7].tag == 0x000900FFUL, 1);
		if (i == 257)
			expect("sequence 1 follows 0",
				ring[0].tag == 0x010900FFUL, 1);
	}
	expect("everything up to the last kick is taken", taken == 800, 1);
}

/* Nothing published before a wait may be undrawn when it returns. */
static void batch_wait_checked(void)
{
	unsigned needed = written;

	zz_blitter_async_wait(&queue, &state_reg);
	expect("a wait covers every published command",
		drawn_on_card >= needed, 1);
}

static void batch_send_one(void)
{
	batch_send(2, 2, 0xFF);
}

static void test_batch_waits(void)
{
	void (**const points[])(void) = { &at_word, &at_tag, &at_kick };
	unsigned i, seq, before;

	/* Command 7 has no kick, command 8 has one. */
	for (seq = 7; seq <= 8; seq++) {
		for (i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
			batch_start();
			while (batch.seq < seq)
				batch_send_one();
			*points[i] = batch_wait_checked;
			batch_send_one();
			*points[i] = 0;
			batch_wait_checked();
			before = reads;
			batch_wait_checked();
			expect("nothing left to read for", reads == before, 1);
		}
	}

	/* A command sent while another task is in its wait. */
	for (i = 0; i < 2; i++) {
		batch_start();
		batch_send_one();
		if (i)
			after_read = batch_send_one;
		else
			before_read = batch_send_one;
		batch_wait_checked();
		batch_wait_checked();
		before = reads;
		batch_wait_checked();
		expect("nothing left to read for", reads == before, 1);
	}
}

int main(void)
{
	test_interleavings();
	test_board_without_queue();
	test_card_windows();
	test_batch_handshake();
	test_batch_high_bits();
	test_batch_targets();
	test_batch_ring();
	test_batch_waits();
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
