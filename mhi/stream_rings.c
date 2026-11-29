/*
 * MNT ZZ9000AX MHI driver: stream buffers and unconfirmed closes.
 * See stream_rings.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "stream_rings.h"

// A release the card answers with OK, or with BAD_HANDLE (it no longer has
// the object, e.g. after a reset), is done. Anything else leaves the card
// owning the object.
static int confirmed(int rc) {
	return rc == ZZ9K_STATUS_OK || rc == ZZ9K_STATUS_BAD_HANDLE;
}

// Returns 1 once the buffer is released.
static int free_buffer(const struct mhi_stream_ops *ops,
                       ZZ9KSharedBuffer *buffer) {
	if (buffer->handle == ZZ9K_INVALID_HANDLE)
		return 1;
	if (!confirmed(ops->free_shared(buffer->handle)))
		return 0;
	buffer->handle = ZZ9K_INVALID_HANDLE;
	return 1;
}

// Frees until the card refuses one and returns how many buffers it still
// holds. The firmware refuses to free a ring while a session pins it (BUSY).
static uint32_t free_set(const struct mhi_stream_ops *ops,
                         struct mhi_ring_set *set) {
	ZZ9KSharedBuffer *buffers[3];
	uint32_t i, left = 0;

	buffers[0] = &set->pcm_ring;
	buffers[1] = &set->mp3_ring;
	buffers[2] = &set->staging;
	for (i = 0; i < 3; i++)
		if (!free_buffer(ops, buffers[i]))
			break;
	for (i = 0; i < 3; i++)
		if (buffers[i]->handle != ZZ9K_INVALID_HANDLE)
			left++;
	return left;
}

static void invalidate(struct mhi_ring_set *set) {
	set->staging.handle = ZZ9K_INVALID_HANDLE;
	set->mp3_ring.handle = ZZ9K_INVALID_HANDLE;
	set->pcm_ring.handle = ZZ9K_INVALID_HANDLE;
	set->allocated = 0;
}

// Move a set the card has not let go of into the held table and leave `set`
// empty. The table has room: acquire refuses to hand out a set while it is
// full, and only the one live set (or a rolled-back allocation) is ever
// moved in.
static void hold(struct mhi_held_sets *held, struct mhi_ring_set *set,
                 uint32_t session) {
	struct mhi_held_set *entry = &held->sets[held->count++];

	entry->rings = *set;
	entry->session = session;
	invalidate(set);
}

uint32_t mhi_rings_reclaim(const struct mhi_stream_ops *ops,
                           struct mhi_held_sets *held) {
	uint32_t i = 0;

	while (i < held->count) {
		struct mhi_held_set *entry = &held->sets[i];

		if (entry->session != 0 &&
		    confirmed(ops->stream_close(entry->session)))
			entry->session = 0;
		if (entry->session == 0 && free_set(ops, &entry->rings) == 0) {
			// Order does not matter; refill the gap from the end.
			*entry = held->sets[--held->count];
			continue;
		}
		i++;
	}
	return held->count;
}

int mhi_rings_acquire(const struct mhi_stream_ops *ops,
                      struct mhi_held_sets *held,
                      const struct zz_mhi_transport_geometry *geometry,
                      struct mhi_ring_set *set) {
	struct mhi_ring_set fresh;
	ZZ9KSharedBuffer buffer;

	(void)mhi_rings_reclaim(ops, held);
	if (set->allocated)
		return 1;
	if (held->count >= MHI_HELD_SETS_MAX)
		return 0;

	invalidate(&fresh);
	// The staging buffer is the only one the 68k writes, so it is the only
	// one that must be CPU-mappable. HOST_WINDOW places it in the firmware's
	// board-window heap on Zorro 2 (the library strips the flag on Zorro 3,
	// and pre-host-window-heap firmware ignores it, so the allocation then
	// fails to map on Z2 exactly like a plain one did). The mp3 and pcm
	// rings live card-side only (decode input, AX playback output):
	// CARD_ONLY skips the board-window mapping entirely, which is what makes
	// them allocatable on Z2 in the first place.
	if (ops->alloc_shared(geometry->staging_bytes, ZZ9K_ALLOC_HOST_WINDOW,
	                      &buffer) != ZZ9K_STATUS_OK)
		return 0;
	fresh.staging = buffer;
	if (ops->alloc_shared(geometry->mp3_ring_bytes, ZZ9K_ALLOC_CARD_ONLY,
	                      &buffer) != ZZ9K_STATUS_OK)
		goto fail;
	fresh.mp3_ring = buffer;
	if (ops->alloc_shared(geometry->pcm_ring_bytes, ZZ9K_ALLOC_CARD_ONLY,
	                      &buffer) != ZZ9K_STATUS_OK)
		goto fail;
	fresh.pcm_ring = buffer;

	fresh.allocated = 1;
	*set = fresh;
	return 1;

fail:
	// Freeing the part that was allocated is a mailbox call too: whatever
	// the card refuses stays held instead of being forgotten.
	if (free_set(ops, &fresh) != 0)
		hold(held, &fresh, 0);
	return 0;
}

int mhi_rings_close_session(const struct mhi_stream_ops *ops,
                            struct mhi_held_sets *held,
                            struct mhi_ring_set *set, uint32_t session) {
	int rc = ZZ9K_STATUS_BUSY;
	uint32_t tries;

	(void)ops->stream_stop(session);
	// The firmware answers BUSY while an internal PCM refill for this
	// session is still in flight on the card's second core (freeing the
	// session under it would corrupt decoder state); it drains within
	// milliseconds, so retry rather than give the session up.
	for (tries = MHI_CLOSE_BUSY_TRIES; tries > 0; tries--) {
		rc = ops->stream_close(session);
		if (rc != ZZ9K_STATUS_BUSY)
			break;
		ops->delay();
	}
	if (confirmed(rc))
		return 1;

	// The close was NOT confirmed: BUSY never drained, or the transport
	// failed (TIMEOUT, IO_ERROR, ...). The card may still own the session
	// and write its rings. Freeing them would be a card-side use after
	// free and rebinding them to a new session would corrupt the decode in
	// flight, so keep them with the session id and let the next reclaim
	// close and free them. The staging buffer is the exception: the card
	// only reads it during a FEED request, which has returned, so it goes
	// back at once and the scarce Zorro 2 host window is not held up by a
	// wedged session.
	if (set->allocated) {
		(void)free_buffer(ops, &set->staging);
		hold(held, set, session);
	}
	return 0;
}

uint32_t mhi_rings_release(const struct mhi_stream_ops *ops,
                           struct mhi_held_sets *held,
                           struct mhi_ring_set *set) {
	if (set->allocated) {
		if (free_set(ops, set) != 0)
			hold(held, set, 0);
		else
			invalidate(set);
	}
	return mhi_rings_reclaim(ops, held);
}
