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
 * sent goes up both before and after the register write. A wait that runs
 * between the first step and the write must not leave the operation marked as
 * drawn, so the second step is needed; a wait that runs between the write and
 * the second step must already read, so the first is needed.
 *
 * A wait takes sent before it reads and stores that value as drawn only after
 * the read returned. An operation sent meanwhile keeps the two different, and
 * so does a second wait that arrives before the first read is over: it reads
 * for itself. A flag cleared before the read would let it return early.
 *
 * Only drawing calls write sent, and Picasso96 runs those one at a time on a
 * board, since they share the descriptor in card memory. */
struct ZZBlitterQueue {
	volatile uint32_t sent;
	volatile uint32_t drawn;
};

/* Write one of the five queued operations to REG_ZZ_DMA_OP. */
static inline void zz_blitter_async_submit(struct ZZBlitterQueue *queue,
	volatile uint16_t *dma_op, uint16_t op)
{
	queue->sent++;
	ZZ_BLITTER_OP_WRITE(dma_op, op);
	queue->sent++;
}

/* Return once everything submitted before the call is drawn. */
static inline void zz_blitter_async_wait(struct ZZBlitterQueue *queue,
	const volatile uint32_t *state)
{
	uint32_t sent = queue->sent;

	if (sent != queue->drawn) {
		ZZ_BLITTER_STATE_READ(state);
		queue->drawn = sent;
	}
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
