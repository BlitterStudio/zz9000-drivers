/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Drawing after the acknowledge, REG_ZZ_BLITTER_ASYNC.
 *
 * With it on, the firmware queues OP_FILLRECT, OP_COPYRECT,
 * OP_COPYRECT_NOMASK, OP_INVERTRECT and OP_DRAWLINE, each with its own copy of
 * the descriptor, ends the register write and draws afterwards in order. The
 * queue is empty before the firmware handles any other request. The 68k must
 * read the register before it touches bitmap memory itself. That read costs
 * microseconds and Picasso96 asks before every software access, so the driver
 * counts what it sends and reads only when something may still be queued. */
#ifndef ZZ9000_BLITTER_ASYNC_H
#define ZZ9000_BLITTER_ASYNC_H

#include <stdint.h>

#include "tooltypes.h"

/* A 32-bit read of the register returns once everything queued is drawn: this
 * magic in the upper word, the state in bit 0. */
#define ZZ_BLITTER_ASYNC_MAGIC 0x4241U

/* The host test replaces these to run other tasks in the middle. */
#ifndef ZZ_BLITTER_OP_WRITE
#define ZZ_BLITTER_OP_WRITE(reg, op) (*(reg) = (op))
#define ZZ_BLITTER_STATE_READ(reg) ((void)*(reg))
#endif

/* The card may still be drawing while sent differs from drawn.
 *
 * sent goes up once before the register write and once after it, so an odd
 * sent means a submission is in progress and the write may still be to come.
 * drawn only ever holds an even value of sent. For an operation sent through
 * the ring (blitter_batch.h) the tag is the write meant here.
 *
 * A wait takes sent before it reads. An odd value differs from drawn, so it
 * reads every time, and it stores nothing: the write can follow its read. An
 * even value goes into drawn after the read has returned, since every operation
 * counted in it was written before the read began. An operation sent meanwhile
 * keeps the two different, and so does a second wait that arrives before the
 * first read is over: it reads for itself. A flag cleared before the read would
 * let it return early.
 *
 * Only the drawing calls of the board the queue belongs to write sent. Picasso96
 * runs those one at a time, since they share the descriptor in card memory, so
 * odd and even keep their meaning. Another board draws concurrently and must
 * not count here. */
struct ZZBlitterQueue {
	volatile uint32_t sent;
	volatile uint32_t drawn;
};

/* Write one of the five queued operations to REG_ZZ_DMA_OP. counted is nonzero
 * on the board the queue belongs to; any other board only writes. */
static inline void zz_blitter_async_submit(struct ZZBlitterQueue *queue,
	int counted, volatile uint16_t *dma_op, uint16_t op)
{
	if (counted)
		queue->sent++;
	ZZ_BLITTER_OP_WRITE(dma_op, op);
	if (counted)
		queue->sent++;
}

/* Return once everything submitted before the call is drawn. */
static inline void zz_blitter_async_wait(struct ZZBlitterQueue *queue,
	const volatile uint32_t *state)
{
	uint32_t sent = queue->sent;

	if (sent != queue->drawn) {
		ZZ_BLITTER_STATE_READ(state);
		if (!(sent & 1U))
			queue->drawn = sent;
	}
}

/* The card memory a board reaches from MemoryBase is its autoconfig window less
 * the 64 KB of registers. It decides which source pointers can be drawn into by
 * the queue. FindCard runs once for every board and a Zorro II window is much
 * smaller than a Zorro III one, so each board keeps its own. */
static inline void zz_card_window_store(unsigned long *window,
	unsigned long board_size)
{
	*window = board_size - 0x10000UL;
}

static inline int zz_card_window_holds(const unsigned long *window,
	unsigned long memory_base, unsigned long address)
{
	return address - memory_base < *window;
}

/* True when a read shows firmware that has the register, switched on. */
static inline int zz_blitter_async_confirmed(uint32_t state)
{
	return (state >> 16) == ZZ_BLITTER_ASYNC_MAGIC && (state & 1U);
}

/* On unless turned off: the ASYNCBLIT ToolType wins over
 * ENV:ZZ9000-NO-ASYNCBLIT. */
static inline int zz_blitter_async_wanted(char **tool_types, int env_disabled)
{
	const char *value = tooltype_value(tool_types, "ASYNCBLIT");

	return value ? !value_is_false(value) : !env_disabled;
}

#endif
