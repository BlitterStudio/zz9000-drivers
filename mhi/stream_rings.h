/*
 * MNT ZZ9000AX MHI driver: the shared buffers behind an audio-stream
 * session, and what becomes of them when the card does not confirm that it
 * closed the session.
 *
 * A session reads and writes two card-side rings (compressed input, decoded
 * PCM) that the firmware pins until it has closed the session, so the driver
 * may free or reuse them only after the close is confirmed. When it is not
 * (a mailbox timeout, or BUSY that does not clear) the rings are kept in a
 * held table together with the session id and released by a later retry:
 * before the next stream allocates and when the decoder is freed. The table
 * belongs to the decoder. Whatever the card still holds when the decoder is
 * freed is dropped; the firmware releases a client's buffers and sessions
 * when the zz9k.library opener that owns them goes away, and the shared
 * handles and session ids are plain counters that restart only when the
 * firmware's mailbox is reset, so a table that outlived the decoder could
 * close or free another client's objects after such a reset.
 *
 * Nothing here calls AmigaOS or zz9k.library directly; the driver passes the
 * calls in, which lets the host tests run this code against a model of the
 * firmware.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MHI_STREAM_RINGS_H
#define MHI_STREAM_RINGS_H

#include <stdint.h>

#include "zz9k/host.h"
#include "transport_geometry.h"

/* Close is retried this many times, one tick apart, while the firmware
 * answers BUSY (a PCM refill for the session is still running on core 1). */
#define MHI_CLOSE_BUSY_TRIES 25U

/* Unconfirmed sets kept at once: the firmware has four audio-stream slots,
 * so a card that confirms nothing refuses new sessions at this count. */
#define MHI_HELD_SETS_MAX 4U

struct mhi_stream_ops {
	/* ZZ9KAllocShared with 16-byte alignment. */
	int  (*alloc_shared)(uint32_t length, uint32_t flags,
	                     ZZ9KSharedBuffer *out);
	int  (*free_shared)(uint32_t handle);
	int  (*stream_stop)(uint32_t session);
	int  (*stream_close)(uint32_t session);
	/* Sleep one 20 ms tick. */
	void (*delay)(void);
};

/* The three shared buffers of one stream. A buffer whose handle is
 * ZZ9K_INVALID_HANDLE has been released. */
struct mhi_ring_set {
	ZZ9KSharedBuffer staging;  /* 68k -> card chunk transport */
	ZZ9KSharedBuffer mp3_ring; /* card-side compressed ring */
	ZZ9KSharedBuffer pcm_ring; /* card-side PCM ring */
	uint8_t allocated;
};

struct mhi_held_set {
	struct mhi_ring_set rings;
	uint32_t session; /* 0 once the card has confirmed the close */
};

struct mhi_held_sets {
	struct mhi_held_set sets[MHI_HELD_SETS_MAX];
	uint32_t count;
};

/* Release every held set the card now lets go of and return how many are
 * still held. One close attempt per set and no BUSY loop, and a set whose
 * close is confirmed stops at its first refused free: a card that does not
 * answer costs at most MHI_HELD_SETS_MAX mailbox timeouts (5 s each). */
uint32_t mhi_rings_reclaim(const struct mhi_stream_ops *ops,
                           struct mhi_held_sets *held);

/* Make sure `set` holds a live set of buffers of the given geometry,
 * reclaiming held sets first. Returns 0 when the card has no room, or when
 * the held table is full because the card confirms nothing. */
int mhi_rings_acquire(const struct mhi_stream_ops *ops,
                      struct mhi_held_sets *held,
                      const struct zz_mhi_transport_geometry *geometry,
                      struct mhi_ring_set *set);

/* Stop and close `session`, retrying while the firmware answers BUSY. When
 * the card does not confirm the close, the rings move to the held table and
 * `set` is left without buffers, so the next acquire allocates fresh ones.
 * Returns 1 when the close was confirmed. */
int mhi_rings_close_session(const struct mhi_stream_ops *ops,
                            struct mhi_held_sets *held,
                            struct mhi_ring_set *set, uint32_t session);

/* Decoder teardown, with no session open: free the live set, then reclaim.
 * A buffer the card will not free yet is held for the next attempt. Returns
 * the number of sets still held. */
uint32_t mhi_rings_release(const struct mhi_stream_ops *ops,
                           struct mhi_held_sets *held,
                           struct mhi_ring_set *set);

#endif
