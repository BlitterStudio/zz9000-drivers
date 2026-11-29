/*
 * Host test of the MHI stream buffer lifecycle (stream_rings.c), the code
 * mhizz9000.library runs for Play, Stop and FreeDecoder, against a model of
 * the firmware's shared-buffer allocator and audio-stream sessions.
 *
 * The model follows the firmware's handlers (ZZ9000OS sdk_mailbox.c):
 *   - 32 shared-buffer slots; a HOST_WINDOW buffer comes from the host
 *     window heap, which is 16 KiB on a generation-2 Zorro II stack, and any
 *     other buffer from the large card-side heap;
 *   - FREE_SHARED answers BUSY while a session pins the buffer;
 *   - four audio-stream slots; BEGIN pins the two rings, CLOSE unpins them.
 * The model withholds the close confirmation on request: a TIMEOUT or BUSY
 * answer that leaves the session open, or a TIMEOUT after the firmware did
 * close it (the reply was lost).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "stream_rings.h"

#define FW_BUFFERS 32U
#define FW_STREAMS 16U
#define FW_STREAM_SLOTS 4U /* the firmware's SDK_MAX_AUDIO_STREAMS */
#define Z2_WINDOW_BYTES (16U * 1024U)
#define CARD_HEAP_BYTES (64U * 1024U * 1024U)

struct fw_buffer {
	uint32_t handle;
	uint32_t address;
	uint32_t length;
	uint32_t flags;
	uint32_t pins;
	int live;
};

struct fw_stream {
	uint32_t id;
	uint32_t mp3;
	uint32_t pcm;
	unsigned withhold;
	int withhold_status;
	int lose_reply;
	int live;
};

static struct {
	uint32_t window_bytes;
	int zorro3;                /* the library strips HOST_WINDOW on Zorro III */
	uint32_t stream_slots;
	struct fw_buffer buffers[FW_BUFFERS];
	struct fw_stream streams[FW_STREAMS];
	uint32_t next_handle;
	uint32_t next_session;

	/* Applied to each session at BEGIN. */
	unsigned session_withhold;
	int session_withhold_status;
	int session_lose_reply;
	/* Calls to FREE_SHARED answered TIMEOUT before taking effect. */
	unsigned free_timeouts;
	/* When set, ALLOC_SHARED answers NO_MEMORY after allocs_left calls. */
	int limit_allocs;
	unsigned allocs_left;

	uint32_t window_used;
	uint32_t window_peak;
	uint32_t live_streams_peak;
	unsigned bound_pinned_rings; /* BEGIN on a ring a session still pins */
	unsigned delay_ticks;
} fw;

static unsigned failures;

/* Every mailbox call the module makes, in order: A<length>/<flags>, F<handle>,
 * S<session> (stop), C<session> (close), D (delay tick), B (the driver's
 * BEGIN, which the test issues itself). */
static char calllog[512];

static void calltrace(const char *format, ...)
{
	size_t used = strlen(calllog);
	va_list args;

	va_start(args, format);
	vsnprintf(calllog + used, sizeof(calllog) - used, format, args);
	va_end(args);
}

#define CHECK(cond, ...) \
	do { \
		if (!(cond)) { \
			failures++; \
			printf("FAIL %s:%d: ", __FILE__, __LINE__); \
			printf(__VA_ARGS__); \
			printf("\n"); \
		} \
	} while (0)

static void fw_reset(uint32_t window_bytes, int zorro3, uint32_t stream_slots)
{
	memset(&fw, 0, sizeof(fw));
	fw.window_bytes = window_bytes;
	fw.zorro3 = zorro3;
	fw.stream_slots = stream_slots;
	fw.next_handle = 1;
	fw.next_session = 1;
}

static uint32_t align_up(uint32_t value, uint32_t alignment)
{
	return (value + alignment - 1U) & ~(alignment - 1U);
}

// First fit among the live buffers of one heap, as find_free_host_window_region
// does for the window.
static uint32_t find_region(uint32_t heap_bytes, int window, uint32_t length,
                            uint32_t alignment)
{
	uint32_t candidate = 0;
	uint32_t i;

	while (candidate + length <= heap_bytes) {
		int collision = 0;

		for (i = 0; i < FW_BUFFERS; i++) {
			const struct fw_buffer *b = &fw.buffers[i];
			int in_window = (b->flags & ZZ9K_ALLOC_HOST_WINDOW) != 0;

			if (!b->live || in_window != window)
				continue;
			if (candidate + length <= b->address ||
			    candidate >= b->address + b->length)
				continue;
			candidate = align_up(b->address + b->length, alignment);
			collision = 1;
			break;
		}
		if (!collision)
			return candidate + 1U; /* never 0: 0 means failure */
	}
	return 0;
}

static struct fw_buffer *fw_find(uint32_t handle)
{
	uint32_t i;

	for (i = 0; i < FW_BUFFERS; i++)
		if (fw.buffers[i].live && fw.buffers[i].handle == handle)
			return &fw.buffers[i];
	return NULL;
}

static uint32_t window_in_use(void)
{
	uint32_t used = 0, i;

	for (i = 0; i < FW_BUFFERS; i++)
		if (fw.buffers[i].live &&
		    (fw.buffers[i].flags & ZZ9K_ALLOC_HOST_WINDOW))
			used += fw.buffers[i].length;
	return used;
}

static int op_alloc_shared(uint32_t length, uint32_t flags,
                           ZZ9KSharedBuffer *out)
{
	struct fw_buffer *slot = NULL;
	uint32_t address, i;
	int window;

	if (fw.zorro3)
		flags &= ~(uint32_t)ZZ9K_ALLOC_HOST_WINDOW;
	calltrace("A%u/%u;", (unsigned)length, (unsigned)flags);
	if (fw.limit_allocs) {
		if (fw.allocs_left == 0)
			return ZZ9K_STATUS_NO_MEMORY;
		fw.allocs_left--;
	}
	window = (flags & ZZ9K_ALLOC_HOST_WINDOW) != 0;
	if (window && length > fw.window_bytes)
		return ZZ9K_STATUS_BAD_REQUEST;
	for (i = 0; i < FW_BUFFERS; i++)
		if (!fw.buffers[i].live) {
			slot = &fw.buffers[i];
			break;
		}
	if (!slot)
		return ZZ9K_STATUS_NO_MEMORY;
	address = find_region(window ? fw.window_bytes : CARD_HEAP_BYTES, window,
	                      length, 16U);
	if (address == 0)
		return ZZ9K_STATUS_NO_MEMORY;
	slot->handle = fw.next_handle++;
	slot->address = address - 1U;
	slot->length = length;
	slot->flags = flags;
	slot->pins = 0;
	slot->live = 1;
	out->handle = slot->handle;
	out->data = NULL;
	out->length = length;
	if (window_in_use() > fw.window_peak)
		fw.window_peak = window_in_use();
	return ZZ9K_STATUS_OK;
}

static int op_free_shared(uint32_t handle)
{
	struct fw_buffer *b;

	calltrace("F%u;", (unsigned)handle);
	if (fw.free_timeouts > 0) {
		fw.free_timeouts--;
		return ZZ9K_STATUS_TIMEOUT;
	}
	b = fw_find(handle);
	if (!b)
		return ZZ9K_STATUS_BAD_HANDLE;
	if (b->pins != 0)
		return ZZ9K_STATUS_BUSY;
	memset(b, 0, sizeof(*b));
	return ZZ9K_STATUS_OK;
}

static int op_stream_stop(uint32_t session)
{
	calltrace("S%u;", (unsigned)session);
	return ZZ9K_STATUS_OK;
}

static struct fw_stream *fw_stream_find(uint32_t session)
{
	uint32_t i;

	for (i = 0; i < FW_STREAMS; i++)
		if (fw.streams[i].live && fw.streams[i].id == session)
			return &fw.streams[i];
	return NULL;
}

static void fw_stream_end(struct fw_stream *s)
{
	struct fw_buffer *mp3 = fw_find(s->mp3);
	struct fw_buffer *pcm = fw_find(s->pcm);

	if (mp3 && mp3->pins)
		mp3->pins--;
	if (pcm && pcm->pins)
		pcm->pins--;
	s->live = 0;
}

static int op_stream_close(uint32_t session)
{
	struct fw_stream *s = fw_stream_find(session);

	calltrace("C%u;", (unsigned)session);
	if (!s)
		return ZZ9K_STATUS_BAD_HANDLE;
	if (s->withhold > 0) {
		s->withhold--;
		if (s->lose_reply) {
			/* The firmware closed it; only the reply was lost. */
			s->lose_reply = 0;
			fw_stream_end(s);
		}
		return s->withhold_status;
	}
	fw_stream_end(s);
	return ZZ9K_STATUS_OK;
}

static void op_delay(void)
{
	calltrace("D;");
	fw.delay_ticks++;
}

static const struct mhi_stream_ops ops = {
	op_alloc_shared, op_free_shared, op_stream_stop, op_stream_close, op_delay
};

// ZZ9KAudioStreamBegin: pins both rings. A ring that another session still
// pins would be written by two sessions at once.
static int fw_begin(const struct mhi_ring_set *set, uint32_t *session)
{
	struct fw_buffer *mp3 = fw_find(set->mp3_ring.handle);
	struct fw_buffer *pcm = fw_find(set->pcm_ring.handle);
	struct fw_stream *slot = NULL;
	uint32_t i, live = 0;

	calltrace("B;");
	if (!mp3 || !pcm)
		return ZZ9K_STATUS_BAD_HANDLE;
	if (mp3->pins || pcm->pins) {
		fw.bound_pinned_rings++;
		return ZZ9K_STATUS_BAD_REQUEST;
	}
	for (i = 0; i < FW_STREAMS; i++) {
		if (fw.streams[i].live)
			live++;
		else if (!slot && i < fw.stream_slots)
			slot = &fw.streams[i];
	}
	if (!slot)
		return ZZ9K_STATUS_NO_MEMORY;
	memset(slot, 0, sizeof(*slot));
	slot->id = fw.next_session++;
	slot->mp3 = mp3->handle;
	slot->pcm = pcm->handle;
	slot->withhold = fw.session_withhold;
	slot->withhold_status = fw.session_withhold_status;
	slot->lose_reply = fw.session_lose_reply;
	slot->live = 1;
	mp3->pins++;
	pcm->pins++;
	if (live + 1U > fw.live_streams_peak)
		fw.live_streams_peak = live + 1U;
	*session = slot->id;
	return ZZ9K_STATUS_OK;
}

/* One player, driven the way mhizz9000.c drives it. */
struct player {
	struct mhi_held_sets *held;
	struct mhi_ring_set rings;
	uint32_t session;
	struct zz_mhi_transport_geometry geometry;
};

static void player_init(struct player *p, struct mhi_held_sets *held,
                        uint32_t zorro_version)
{
	memset(p, 0, sizeof(*p));
	p->held = held;
	p->geometry = zz_mhi_transport_geometry(zorro_version);
}

// i_MHIPlay from STOPPED: mhi_stream_open.
static int player_play(struct player *p)
{
	if (p->session != 0)
		return 1;
	if (!mhi_rings_acquire(&ops, p->held, &p->geometry, &p->rings))
		return 0;
	return fw_begin(&p->rings, &p->session) == ZZ9K_STATUS_OK;
}

// i_MHIStop: mhi_stream_close.
static int player_stop(struct player *p)
{
	int confirmed;

	if (p->session == 0)
		return 1;
	confirmed = mhi_rings_close_session(&ops, p->held, &p->rings, p->session);
	p->session = 0;
	return confirmed;
}

// i_MHIFreeDecoder.
static uint32_t player_free(struct player *p)
{
	player_stop(p);
	return mhi_rings_release(&ops, p->held, &p->rings);
}

static uint32_t fw_live_buffers(void)
{
	uint32_t n = 0, i;

	for (i = 0; i < FW_BUFFERS; i++)
		n += fw.buffers[i].live != 0;
	return n;
}

static uint32_t fw_live_streams(void)
{
	uint32_t n = 0, i;

	for (i = 0; i < FW_STREAMS; i++)
		n += fw.streams[i].live != 0;
	return n;
}

/* Play and stop `plays` times on one decoder; returns the number of plays
 * that failed. */
static unsigned play_loop(struct player *p, unsigned plays)
{
	unsigned i, failed = 0;

	for (i = 0; i < plays; i++) {
		if (!player_play(p))
			failed++;
		player_stop(p);
	}
	return failed;
}

/* The calls the old driver made with every close confirmed, written out from
 * the pre-change mhi_stream_open, mhi_stream_close and FreeDecoder, not
 * derived from the module: the three allocations in the order staging (host
 * window), mp3 ring, pcm ring; Stop then Close per session with the close
 * retried one tick apart while it answers BUSY; no mailbox call at all on a
 * reopen that reuses the rings; and at FreeDecoder pcm, mp3, staging. Flags
 * are ZZ9K_ALLOC_HOST_WINDOW = 1 and ZZ9K_ALLOC_CARD_ONLY = 2. */
static void check_calls(const char *what, const char *expected)
{
	CHECK(strcmp(calllog, expected) == 0, "%s:\n  got      %s\n  expected %s",
	      what, calllog, expected);
}

static void test_call_sequence_matches_the_old_driver(void)
{
	struct mhi_held_sets held = {0};
	struct player p;

	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	calllog[0] = '\0';
	player_init(&p, &held, 2U);
	player_play(&p);
	player_stop(&p);
	player_play(&p);
	player_stop(&p);
	player_free(&p);
	check_calls("open, stop, reopen, stop, free",
	            "A4096/1;A8192/2;A61440/2;B;S1;C1;B;S2;C2;F3;F2;F1;");

	/* Close answered BUSY twice, then OK. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	calllog[0] = '\0';
	fw.session_withhold = 2;
	fw.session_withhold_status = ZZ9K_STATUS_BUSY;
	player_init(&p, &held, 2U);
	player_play(&p);
	player_stop(&p);
	player_free(&p);
	check_calls("busy close",
	            "A4096/1;A8192/2;A61440/2;B;S1;C1;D;C1;D;C1;F3;F2;F1;");

	/* A ring allocation that fails gives back what was allocated, newest
	 * first. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	calllog[0] = '\0';
	fw.limit_allocs = 1;
	fw.allocs_left = 1;
	player_init(&p, &held, 2U);
	CHECK(!player_play(&p), "play with the mp3 allocation refused");
	check_calls("mp3 allocation fails", "A4096/1;A8192/2;F1;");

	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	calllog[0] = '\0';
	fw.limit_allocs = 1;
	fw.allocs_left = 2;
	player_init(&p, &held, 2U);
	CHECK(!player_play(&p), "play with the pcm allocation refused");
	check_calls("pcm allocation fails", "A4096/1;A8192/2;A61440/2;F2;F1;");
	CHECK(held.count == 0U, "nothing held");
}

static void test_geometry_and_budget(void)
{
	struct zz_mhi_transport_geometry z2 = zz_mhi_transport_geometry(2U);

	/* What one Z2 stream costs, and how it divides the 16 KiB window. */
	CHECK(z2.staging_bytes == 4096U, "Z2 staging is %u bytes",
	      (unsigned)z2.staging_bytes);
	CHECK(z2.mp3_ring_bytes + z2.pcm_ring_bytes == 69632U,
	      "Z2 rings are %u bytes",
	      (unsigned)(z2.mp3_ring_bytes + z2.pcm_ring_bytes));
	CHECK(Z2_WINDOW_BYTES / z2.staging_bytes == 4U,
	      "the window holds %u staging buffers",
	      (unsigned)(Z2_WINDOW_BYTES / z2.staging_bytes));
}

static void test_confirmed_closes_reuse_the_rings(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	uint32_t handle;

	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	player_init(&p, &held, 2U);
	CHECK(player_play(&p), "first play");
	handle = p.rings.pcm_ring.handle;
	player_stop(&p);
	CHECK(play_loop(&p, 200U) == 0, "200 plays with confirmed closes");
	CHECK(p.rings.pcm_ring.handle == handle, "the rings are reused");
	CHECK(held.count == 0, "nothing held");
	CHECK(fw.window_peak == 4096U, "window peak %u", (unsigned)fw.window_peak);
	CHECK(fw_live_buffers() == 3U, "3 live buffers, not %u",
	      (unsigned)fw_live_buffers());
	CHECK(player_free(&p) == 0, "free decoder");
	CHECK(fw_live_buffers() == 0U, "all buffers returned");
	CHECK(fw.bound_pinned_rings == 0, "no ring bound twice");
	printf("z2 confirmed closes: 200 plays, window peak %u of %u bytes\n",
	       (unsigned)fw.window_peak, (unsigned)Z2_WINDOW_BYTES);
}

static void test_decoder_per_file(void)
{
	unsigned i, failed = 0;

	/* ZZPlay allocates a decoder per file and frees it again. Each decoder
	 * has its own held table. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	for (i = 0; i < 100U; i++) {
		struct mhi_held_sets held = {0};
		struct player p;

		player_init(&p, &held, 2U);
		if (!player_play(&p))
			failed++;
		player_stop(&p);
		if (player_free(&p) != 0)
			failed++;
	}
	CHECK(failed == 0, "%u decoder lifetimes failed", failed);
	CHECK(fw_live_buffers() == 0U, "all buffers returned");

	/* Every file's close goes unconfirmed once: the retry in FreeDecoder
	 * releases the set, so the card is clean after every file. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	fw.session_withhold = 1;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	failed = 0;
	for (i = 0; i < 100U; i++) {
		struct mhi_held_sets held = {0};
		struct player p;

		player_init(&p, &held, 2U);
		if (!player_play(&p))
			failed++;
		player_stop(&p);
		if (player_free(&p) != 0 || fw_live_buffers() != 0U ||
		    fw_live_streams() != 0U)
			failed++;
	}
	CHECK(failed == 0, "%u decoder lifetimes left something behind", failed);
	CHECK(fw.window_peak == 4096U, "window peak %u", (unsigned)fw.window_peak);
}

static void test_one_unconfirmed_close_per_play(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	unsigned peak_held = 0, i, failed = 0;

	/* Every session's first close gets no confirmation (a mailbox timeout).
	 * Unfixed, each play abandoned one set and the fifth play found the
	 * 16 KiB window full. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	fw.session_withhold = 1;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	player_init(&p, &held, 2U);
	for (i = 0; i < 200U; i++) {
		if (!player_play(&p))
			failed++;
		player_stop(&p);
		if (held.count > peak_held)
			peak_held = held.count;
	}
	CHECK(failed == 0, "%u of 200 plays failed", failed);
	CHECK(peak_held == 1U, "held peak %u", peak_held);
	CHECK(fw.window_peak <= 4096U, "window peak %u", (unsigned)fw.window_peak);
	CHECK(fw.bound_pinned_rings == 0, "no ring bound twice");
	CHECK(player_free(&p) == 0, "free decoder");
	CHECK(held.count == 0 && fw_live_buffers() == 0U &&
	      fw_live_streams() == 0U,
	      "card clean after free: %u buffers, %u streams, %u held",
	      (unsigned)fw_live_buffers(), (unsigned)fw_live_streams(),
	      (unsigned)held.count);
	printf("z2 one unconfirmed close per play: %u of 200 plays failed, "
	       "window peak %u of %u bytes\n",
	       failed, (unsigned)fw.window_peak, (unsigned)Z2_WINDOW_BYTES);
}

static void test_withheld_n_times(void)
{
	unsigned n;

	/* A session's close is withheld n times before it takes. Each play
	 * retries every held set once, so up to three sets wait at once beside
	 * the live one (four audio-stream slots). */
	for (n = 1; n <= 3U; n++) {
		struct mhi_held_sets held = {0};
		struct player p;
		unsigned failed, i;

		fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
		fw.session_withhold = n;
		fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
		player_init(&p, &held, 2U);
		failed = play_loop(&p, 200U);
		CHECK(failed == 0, "n=%u: %u of 200 plays failed", n, failed);
		CHECK(fw.bound_pinned_rings == 0, "n=%u: ring bound twice", n);
		(void)player_free(&p);
		for (i = 0; i <= n; i++)
			(void)mhi_rings_reclaim(&ops, &held);
		CHECK(held.count == 0U && fw_live_buffers() == 0U, "n=%u: clean", n);
		printf("z2 close withheld %u times: %u of 200 plays failed, "
		       "streams peak %u, window peak %u bytes\n",
		       n, failed, (unsigned)fw.live_streams_peak,
		       (unsigned)fw.window_peak);
	}

	/* A close withheld longer than the slots allow refuses some plays, but
	 * each play retries the release, so the card recovers by itself. */
	for (n = 4; n <= 8U; n += 4U) {
		struct mhi_held_sets held = {0};
		struct player p;
		unsigned i, failed = 0, late_failed = 0;

		fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
		fw.session_withhold = n;
		fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
		player_init(&p, &held, 2U);
		for (i = 0; i < 200U; i++) {
			int ok = player_play(&p);

			player_stop(&p);
			if (!ok) {
				failed++;
				if (i >= 190U)
					late_failed++;
			}
		}
		CHECK(late_failed < 10U, "n=%u: the card never recovered", n);
		CHECK(fw.bound_pinned_rings == 0, "n=%u: ring bound twice", n);
		printf("z2 close withheld %u times: %u of 200 plays failed "
		       "(%u of the last 10)\n", n, failed, late_failed);
	}
}

static void test_busy_that_never_drains(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	uint32_t ticks;
	unsigned i;

	/* BUSY on every attempt: the first close spends its 25 retries, a later
	 * reclaim spends one call per set and never sleeps. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	fw.session_withhold = 40U;
	fw.session_withhold_status = ZZ9K_STATUS_BUSY;
	player_init(&p, &held, 2U);
	CHECK(player_play(&p), "play");
	CHECK(!player_stop(&p), "close is not confirmed");
	ticks = fw.delay_ticks;
	CHECK(ticks == MHI_CLOSE_BUSY_TRIES, "%u delay ticks", (unsigned)ticks);
	CHECK(held.count == 1U, "one set held");
	/* 25 BUSY answers were spent; 15 are left. */
	for (i = 0; i < 15U; i++)
		CHECK(mhi_rings_reclaim(&ops, &held) == 1U, "still held (%u)", i);
	CHECK(fw.delay_ticks == ticks, "reclaim does not sleep");
	CHECK(mhi_rings_reclaim(&ops, &held) == 0U, "released once BUSY clears");
	CHECK(fw_live_buffers() == 0U, "buffers %u", (unsigned)fw_live_buffers());
	CHECK(fw_live_streams() == 0U, "session closed");
	CHECK(player_free(&p) == 0U, "free decoder");
}

static void test_wedged_card(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	unsigned i, ok = 0;

	/* The card never confirms a close. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	fw.session_withhold = 1000000U;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	player_init(&p, &held, 2U);
	for (i = 0; i < 12U; i++) {
		if (player_play(&p))
			ok++;
		player_stop(&p);
	}
	/* Four sessions fit the held table and the firmware's audio-stream
	 * slots; after that the play is refused instead of reusing a pinned
	 * ring. */
	CHECK(ok == 4U, "%u plays succeeded", ok);
	CHECK(fw.bound_pinned_rings == 0, "a pinned ring was bound again");
	CHECK(held.count == 4U, "%u sets held", (unsigned)held.count);
	/* Four held pairs of rings (the staging buffers went back at once); the
	 * fifth play is refused before it allocates anything. */
	CHECK(fw_live_buffers() == 8U, "%u live buffers",
	      (unsigned)fw_live_buffers());
	CHECK(fw.window_peak <= 4096U, "window peak %u", (unsigned)fw.window_peak);

	/* The card recovers: the next play releases everything, then works. */
	fw.session_withhold = 0;
	for (i = 0; i < FW_STREAMS; i++)
		fw.streams[i].withhold = 0;
	CHECK(player_play(&p), "play after the card recovered");
	CHECK(held.count == 0U, "%u sets still held", (unsigned)held.count);
	player_stop(&p);
	CHECK(player_free(&p) == 0U, "free decoder");
	CHECK(fw_live_buffers() == 0U && fw_live_streams() == 0U,
	      "card clean: %u buffers, %u streams", (unsigned)fw_live_buffers(),
	      (unsigned)fw_live_streams());
	printf("z2 card never confirms a close: %u plays, then the play is refused; "
	       "window peak %u of %u bytes\n",
	       ok, (unsigned)fw.window_peak, (unsigned)Z2_WINDOW_BYTES);
}

static void test_held_table_is_bounded(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	unsigned i, ok = 0;

	/* A card with more audio-stream slots than the held table has entries
	 * that never confirms a close: the table fills, the next play is
	 * refused before it allocates, and nothing is dropped. */
	fw_reset(Z2_WINDOW_BYTES, 1, FW_STREAMS);
	fw.session_withhold = 1000000U;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	player_init(&p, &held, 3U);
	for (i = 0; i < 3U * MHI_HELD_SETS_MAX; i++) {
		if (player_play(&p))
			ok++;
		player_stop(&p);
	}
	CHECK(ok == MHI_HELD_SETS_MAX, "%u plays succeeded", ok);
	CHECK(held.count == MHI_HELD_SETS_MAX, "%u sets held",
	      (unsigned)held.count);
	CHECK(fw_live_buffers() == 2U * MHI_HELD_SETS_MAX,
	      "%u live buffers, the rings of every held set",
	      (unsigned)fw_live_buffers());
	CHECK(fw.bound_pinned_rings == 0, "a pinned ring was bound again");

	/* Once the card answers again, the table empties and plays work. */
	fw.session_withhold = 0;
	for (i = 0; i < FW_STREAMS; i++)
		fw.streams[i].withhold = 0;
	CHECK(player_play(&p), "play after the card recovered");
	CHECK(held.count == 0U, "%u sets still held", (unsigned)held.count);
	player_stop(&p);
	CHECK(player_free(&p) == 0U, "free decoder");
	CHECK(fw_live_buffers() == 0U, "card clean");
}

static void test_reply_lost(void)
{
	struct mhi_held_sets held = {0};
	struct player p;

	/* The firmware closes the session but the reply times out. The retry is
	 * answered BAD_HANDLE: the session is gone, so the rings are freed. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	fw.session_withhold = 1;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	fw.session_lose_reply = 1;
	player_init(&p, &held, 2U);
	CHECK(player_play(&p), "play");
	CHECK(!player_stop(&p), "close not confirmed");
	CHECK(held.count == 1U, "held");
	CHECK(mhi_rings_reclaim(&ops, &held) == 0U, "released after BAD_HANDLE");
	CHECK(fw_live_buffers() == 0U, "buffers freed");
}

static void test_free_refused_keeps_the_buffer(void)
{
	struct mhi_held_sets held = {0};
	struct player p;

	/* FreeDecoder while the card refuses the frees: the buffers are kept
	 * and a later decoder releases them. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	player_init(&p, &held, 2U);
	CHECK(player_play(&p), "play");
	player_stop(&p);
	fw.free_timeouts = 2U; /* the free and the retry inside FreeDecoder */
	CHECK(player_free(&p) == 1U, "free refused: one set held");
	CHECK(fw_live_buffers() == 3U, "buffers kept: %u",
	      (unsigned)fw_live_buffers());
	/* Reclaim at expunge or by the next play, now that the card answers. */
	CHECK(mhi_rings_reclaim(&ops, &held) == 0U, "released");
	CHECK(fw_live_buffers() == 0U, "card clean");
}

static void test_partial_allocation_is_rolled_back(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	ZZ9KSharedBuffer foreign;

	/* A foreign client holds 14 KiB of the window: the staging buffer does
	 * not fit and nothing may be left behind. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	CHECK(op_alloc_shared(14U * 1024U, ZZ9K_ALLOC_HOST_WINDOW, &foreign) ==
	      ZZ9K_STATUS_OK, "foreign allocation");
	player_init(&p, &held, 2U);
	CHECK(!player_play(&p), "play fails with the window taken");
	CHECK(fw_live_buffers() == 1U && held.count == 0U,
	      "nothing leaked: %u buffers", (unsigned)fw_live_buffers());
	CHECK(op_free_shared(foreign.handle) == ZZ9K_STATUS_OK, "foreign free");
	CHECK(player_play(&p), "play works once the window is free");
	player_stop(&p);
	player_free(&p);

	/* The card heap is full: the staging buffer was allocated and is
	 * given back. */
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	CHECK(op_alloc_shared(CARD_HEAP_BYTES - 4096U, ZZ9K_ALLOC_CARD_ONLY,
	                      &foreign) == ZZ9K_STATUS_OK, "heap filler");
	player_init(&p, &held, 2U);
	CHECK(!player_play(&p), "play fails with the heap full");
	CHECK(fw_live_buffers() == 1U && held.count == 0U,
	      "staging returned: %u buffers", (unsigned)fw_live_buffers());
}

static void test_zorro3(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	unsigned i, failed = 0;

	/* Zorro III has the room to hide a leak: it is not the budget there
	 * but the same code must still not forget anything. */
	fw_reset(Z2_WINDOW_BYTES, 1, FW_STREAM_SLOTS);
	fw.session_withhold = 1;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	player_init(&p, &held, 3U);
	for (i = 0; i < 50U; i++) {
		if (!player_play(&p))
			failed++;
		player_stop(&p);
	}
	CHECK(failed == 0, "%u of 50 plays failed", failed);
	CHECK(player_free(&p) == 0U && fw_live_buffers() == 0U, "card clean");
}

/* The count the report quotes: plays before the first failure when every
 * close goes unconfirmed once, and with the card wedged. */
static void report_plays_until_failure(void)
{
	struct mhi_held_sets held = {0};
	struct player p;
	unsigned once, wedged;

	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	fw.session_withhold = 1;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	player_init(&p, &held, 2U);
	once = 1000U - play_loop(&p, 1000U);

	memset(&held, 0, sizeof(held));
	fw_reset(Z2_WINDOW_BYTES, 0, FW_STREAM_SLOTS);
	fw.session_withhold = 1000000U;
	fw.session_withhold_status = ZZ9K_STATUS_TIMEOUT;
	player_init(&p, &held, 2U);
	wedged = 1000U - play_loop(&p, 1000U);

	printf("z2 plays that worked out of 1000: each session's close "
	       "withheld once: %u; the card never confirms a close: %u\n",
	       once, wedged);
	CHECK(once == 1000U, "only %u of 1000 plays worked although each close "
	      "takes on retry", once);
}

int main(void)
{
	test_geometry_and_budget();
	test_call_sequence_matches_the_old_driver();
	test_confirmed_closes_reuse_the_rings();
	test_decoder_per_file();
	test_one_unconfirmed_close_per_play();
	test_withheld_n_times();
	test_busy_that_never_drains();
	test_wedged_card();
	test_held_table_is_bounded();
	test_reply_lost();
	test_free_refused_keeps_the_buffer();
	test_partial_allocation_is_rolled_back();
	test_zorro3();
	report_plays_until_failure();
	if (failures) {
		printf("%u check(s) failed\n", failures);
		return 1;
	}
	printf("stream_rings_test: ok\n");
	return 0;
}
