/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Queued operations taken from card memory, REG_ZZ_BLITTER_BATCH.
 *
 * Firmware that answers the register polls a ring of slots on every pass of
 * its main loop. The five operations of REG_ZZ_BLITTER_ASYNC are then sent by
 * writing a slot and publishing its tag, with no write to REG_ZZ_DMA_OP, which
 * would cost a round trip to the ARM each. Every eighth command also writes 0
 * to the register: the firmware takes all published slots before it ends that
 * cycle, so the slots can be used again. A read of REG_ZZ_BLITTER_ASYNC
 * waits until they have been drawn. */
#ifndef ZZ9000_BLITTER_BATCH_H
#define ZZ9000_BLITTER_BATCH_H

#include <stddef.h>
#include <stdint.h>

#include "blitter_async.h"

/* A 32-bit read of the register returns this with a session active in bit 0,
 * or 0 where the firmware has no ring. */
#define ZZ_BLITTER_BATCH_MAGIC 0x5A420100UL
/* Written to the register: clear the slots and expect sequence number 1. */
#define ZZ_BLITTER_BATCH_ENABLE 0xB101U
#define ZZ_BLITTER_BATCH_SLOTS 8U
/* The ring starts this far into the GFXData scratch area. */
#define ZZ_BLITTER_BATCH_RING 0x1000UL

/* Payload words of a slot, each of two 16-bit values as first << 16 | second.
 * Only the words an operation reads are written:
 *
 *   word  fill  invert  copies    line
 *   0     x:w   x:w     x:w       X:dX
 *   1     y:h   y:h     y:h       Y:dY
 *   2     fg            srcx:srcy fg
 *   3                   source    bg
 *   4                             Length:LinePtrn
 *   5                             user[2]:user[3]
 *   6                             u8_user[0..3]
 *
 * x and y of a copy are its destination. Words 7 and 8 hold the destination
 * offset and destination:source pitch, pitches in longwords. They are sent,
 * with ZZ_BLITTER_TAG_TARGET, only when they differ from what the firmware
 * keeps for that slot. */
#define ZZ_BLITTER_WORD_DST_OFFSET 7U
#define ZZ_BLITTER_WORD_PITCH 8U
#define ZZ_BLITTER_BATCH_WORDS 9U
/* Set in every payload word that was written. */
#define ZZ_BLITTER_WORD_READY 0x80000000UL
#define ZZ_BLITTER_TAG_TARGET 0x00800000UL

/* The tag holds, from bit 31 down: sequence (8 bits), target included (1),
 * bit 31 of words 8..6 (3), op (4), bit 31 of words 5..0 (6), colormode (2)
 * and operand (8). The operand is the minterm of OP_COPYRECT_NOMASK and the
 * mask of the other operations. */
struct ZZBlitterSlot {
	uint32_t word[ZZ_BLITTER_BATCH_WORDS];
	uint32_t unused[15 - ZZ_BLITTER_BATCH_WORDS];
	uint32_t tag;
};

_Static_assert(sizeof(struct ZZBlitterSlot) == 64, "ring slot size");
_Static_assert(offsetof(struct ZZBlitterSlot, tag) == 60, "ring tag offset");

/* The firmware keeps a destination for each slot, which only the words above
 * change. This is what was last sent to each, not to the ring as a whole. */
struct ZZBlitterTarget {
	uint32_t offset;
	uint16_t pitch, src_pitch;
};

/* Used by the drawing calls of the board that queues, one at a time, like
 * ZZBlitterQueue.sent. The sequence runs on for as long as the session does. */
struct ZZBlitterBatch {
	volatile struct ZZBlitterSlot *ring;
	volatile uint16_t *reg;
	uint8_t seq; /* of the next command; the first one is 1 */
	struct ZZBlitterTarget target[ZZ_BLITTER_BATCH_SLOTS];
};

/* The host test replaces these.
 *
 * A Zorro III write to card memory ends on the bus before the FPGA has it in
 * DDR, and several can be on their way there. The ARM polls the tag without
 * any request from the 68k, so the tag may arrive before the payload. The
 * firmware takes a slot only once every word it needs has
 * ZZ_BLITTER_WORD_READY, and clears the words it has taken. The driver writes
 * no word twice between two writes of the register, so no card memory has to
 * be read back. The register write needs no read either: the FPGA holds an
 * access for the ARM back until the writes before it have completed. */
#ifndef ZZ_BLITTER_BATCH_WRITE
#define ZZ_BLITTER_BATCH_WRITE(reg, value) (*(reg) = (value))
#define ZZ_BLITTER_BATCH_READ(reg) (*(volatile uint32_t *)(reg))
#define ZZ_BLITTER_WORD_WRITE(word, value) (*(word) = (value))
#define ZZ_BLITTER_TAG_WRITE(slot, value) ((slot)->tag = (value))
#endif

/* Start a session with firmware that has the ring. Returns nonzero when
 * commands may be sent through it. Call with drawing after the acknowledge on. */
static inline int zz_blitter_batch_enable(struct ZZBlitterBatch *batch,
	volatile uint16_t *reg, volatile void *ring)
{
	if ((ZZ_BLITTER_BATCH_READ(reg) & ~1UL) != ZZ_BLITTER_BATCH_MAGIC)
		return 0;
	ZZ_BLITTER_BATCH_WRITE(reg, ZZ_BLITTER_BATCH_ENABLE);
	if (ZZ_BLITTER_BATCH_READ(reg) != (ZZ_BLITTER_BATCH_MAGIC | 1UL))
		return 0;
	batch->ring = (volatile struct ZZBlitterSlot *)ring;
	batch->reg = reg;
	batch->seq = 1;
	for (unsigned i = 0; i < ZZ_BLITTER_BATCH_SLOTS; i++)
		batch->target[i].offset = UINT32_MAX; /* outside card memory */
	return 1;
}

static inline unsigned zz_blitter_batch_index(const struct ZZBlitterBatch *batch)
{
	return (batch->seq - 1U) & (ZZ_BLITTER_BATCH_SLOTS - 1U);
}

/* A single-surface operation passes no source pitch, ignores the one the slot
 * holds and leaves it intact on a hit. */
static inline int zz_blitter_target_changed(struct ZZBlitterBatch *batch,
	uint32_t offset, uint16_t pitch, uint16_t src_pitch)
{
	struct ZZBlitterTarget *target = &batch->target[zz_blitter_batch_index(batch)];

	if (target->offset == offset && target->pitch == pitch &&
	    (!src_pitch || target->src_pitch == src_pitch))
		return 0;
	*target = (struct ZZBlitterTarget){offset, pitch, src_pitch};
	return 1;
}

/* The slot the next command's payload goes into. */
static inline volatile struct ZZBlitterSlot *zz_blitter_batch_slot(
	const struct ZZBlitterBatch *batch)
{
	return &batch->ring[zz_blitter_batch_index(batch)];
}

static inline uint32_t zz_blitter_pair(uint16_t first, uint16_t second)
{
	return ((uint32_t)first << 16) | second;
}

/* Write one payload word, once per command. Returns the tag bit that carries
 * its bit 31; OR those of all words together for zz_blitter_batch_submit. */
static inline uint32_t zz_blitter_batch_word(
	volatile struct ZZBlitterSlot *slot, unsigned index, uint32_t value)
{
	ZZ_BLITTER_WORD_WRITE(&slot->word[index], value | ZZ_BLITTER_WORD_READY);
	return (value >> 31) << (index < 6 ? 10 + index : 14 + index);
}

/* Words 0 and 1, which every operation has. Returns their tag bits. */
static inline uint32_t zz_blitter_batch_xy(volatile struct ZZBlitterSlot *slot,
	uint16_t x0, uint16_t x1, uint16_t y0, uint16_t y1)
{
	uint32_t bits = zz_blitter_batch_word(slot, 0, zz_blitter_pair(x0, x1));

	return bits | zz_blitter_batch_word(slot, 1, zz_blitter_pair(y0, y1));
}

/* Send the destination of the next command unless its slot already holds it.
 * Returns the tag bits, 0 when nothing was written. */
static inline uint32_t zz_blitter_batch_target(struct ZZBlitterBatch *batch,
	uint32_t offset, uint16_t pitch, uint16_t src_pitch)
{
	volatile struct ZZBlitterSlot *slot = zz_blitter_batch_slot(batch);
	uint32_t bits;

	if (!zz_blitter_target_changed(batch, offset, pitch, src_pitch))
		return 0;
	bits = zz_blitter_batch_word(slot, ZZ_BLITTER_WORD_DST_OFFSET, offset);
	bits |= zz_blitter_batch_word(slot, ZZ_BLITTER_WORD_PITCH,
		zz_blitter_pair(pitch, src_pitch));
	return bits | ZZ_BLITTER_TAG_TARGET;
}

/* Publish the slot. bits are those returned for the words written to it,
 * op is below 16 and colormode below 4. */
static inline void zz_blitter_batch_submit(struct ZZBlitterQueue *queue,
	struct ZZBlitterBatch *batch, uint32_t bits, uint8_t op,
	uint8_t colormode, uint8_t operand)
{
	volatile struct ZZBlitterSlot *slot = zz_blitter_batch_slot(batch);
	uint8_t seq = batch->seq;
	uint32_t tag = ((uint32_t)seq << 24) | bits | ((uint32_t)op << 16) |
		((uint32_t)colormode << 8) | operand;

	queue->sent++;
	ZZ_BLITTER_TAG_WRITE(slot, tag);
	if (!(seq & (ZZ_BLITTER_BATCH_SLOTS - 1U)))
		ZZ_BLITTER_BATCH_WRITE(batch->reg, 0);
	queue->sent++;
	batch->seq = (uint8_t)(seq + 1U);
}

#endif
