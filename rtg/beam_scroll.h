/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZZ9000_BEAM_SCROLL_H
#define ZZ9000_BEAM_SCROLL_H

#include "mode_timing.h"

#define CARDFLAG_BURST_SCROLL 8U

/* REG_ZZ_AAR_SCANOUT_BLANK is a single aligned Z3 longword. Only the
 * tagged countdown is usable: older firmware returns zero, capture or
 * stale timing returns 0xffff, and blank itself has no phase information. */
#ifndef ZZ_BEAM_READ
#include "boardinfo.h"
#define ZZ_BEAM_READ(b) (*(volatile uint32_t *)((b)->RegisterBase + 0x130))
#endif

/* Leave the last few Zorro reads to the card. Round the local interval
 * down, keeping the product in 32 bits for delays of at most 4000 us. */
static inline void zz_beam_coarse_wait(const struct BoardInfo *b, uint32_t delay_us)
{
	uint32_t start, hz, ticks, elapsed = 0, now;
	const uint32_t tail_us = 48;

	if (delay_us <= tail_us)
		return;
	hz = ZZ_BEAM_CLOCK(&start);
	if (!hz)
		return;
	ticks = (delay_us - tail_us) * (hz / 10000U) / 100U;
	/* Reserve 650 us for timer delivery and task dispatch. Don't
	 * submit a request for less than 450 us. Count from before DoIO
	 * so a late wake never starts another full delay. */
	const uint32_t wake_margin_us = 650;
	if (delay_us >= wake_margin_us + 450)
		ZZ_BEAM_SLEEP(b, delay_us - wake_margin_us);
	while (elapsed < ticks) {
		/* Subtract before comparing so a low-word wrap is harmless.
		 * A stalled or unreliable timer falls back to the card. */
		if (ZZ_BEAM_CLOCK(&now) != hz || now - start <= elapsed)
			return;
		elapsed = now - start;
	}
}

static void zz_beam_scroll(const struct BoardInfo *b, const struct RenderInfo *r,
	int x, int y, int dx, int dy, int w, int h, unsigned bpp)
{
	const struct ModeInfo *mi = b->ModeInfo;
	const struct BitMapExtra *visible = b->BitMapExtra;
	const struct zz_rtg_mode_timing *mode;
	uint32_t bytes, khz, line, top, bottom, copy, target, phase;

	/* Only the unpanned front bitmap has a known correspondence between
	 * bitmap rows and scan lines. P96 may wrap it in another BitMap. */
	if (!mi || !visible || !b->VisibleBitMap || b->YSplit || b->XOffset || b->YOffset ||
	    r->Memory != visible->RenderInfo.Memory ||
	    r->BytesPerRow != visible->RenderInfo.BytesPerRow ||
	    (x == dx && y == dy) || x < 0 || y < 0 || dx < 0 || dy < 0 ||
	    x + w <= dx || dx + w <= x || y + h <= dy || dy + h <= y ||
	    x + w > mi->Width || dx + w > mi->Width ||
	    y + h > mi->Height || dy + h > mi->Height)
		return;

	bytes = (uint32_t)w * h * bpp;
	if (bytes < 65536U)
		return;
	mode = zz_rtg_mode_timing_for_output_size(mi->Width, mi->Height);
	if (!mode || mi->HorTotal != mode->htotal || mi->VerTotal != mode->vtotal ||
	    mi->PixelClock != mode->pixel_clock_hz)
		return;

	/* Count down to blank, not up from the top of the frame. Use 8
	 * fractional bits per line so tall modes need no 64-bit division.
	 * Leave 64 us after the band. A wait is pointless if the next
	 * scan can catch the copy. */
	khz = (mode->pixel_clock_hz + 500U) / 1000U;
	line = (mode->htotal * 256000U + khz / 2) / khz;
	top = ((mode->height - dy) * line) >> 8;
	bottom = ((mode->height - dy - h) * line) >> 8;
	bottom = bottom > 64 ? bottom - 64 : 0;
	/* Full-width 1080p scrolls sustain over 384 bytes/us on the burst
	 * path. On narrow rectangles row overhead can dominate instead. */
	if ((b->CardFlags & CARDFLAG_BURST_SCROLL) && (uint32_t)w * bpp >= 256)
		copy = 128 + (bytes + 383) / 384;
	else
		copy = 128 + (bytes >> 8);
	/* Only an overlapping copy to a lower row runs bottom-up and needs the
	 * whole band scanned first. A top-down copy may follow the beam if it
	 * can't catch up before the last row. No measured copy beats 1536
	 * bytes/us for the first 512 KiB, the size of the card's L2 cache, or
	 * 704 after that. Both copy a row in less than a scan line in every
	 * mode, so the copy is closest to the beam on the last row. */
	target = bottom;
	if (dy <= y) {
		uint32_t limit = top > 64 ? top - 64 : 0;
		uint32_t before = bytes - (uint32_t)w * bpp;

		target += before <= 524288U ? before / 1536 :
			341 + (before - 524288U) / 704;
		if (target > limit)
			target = limit > bottom ? limit : bottom;
	}
	if (copy + (dy > y ? top : bottom + 64) >= ((mode->vtotal * line) >> 8) + target)
		return;

	/* Bottom-up copies finish at the top. Top-down copies can start
	 * ahead of the beam if they also finish ahead of it at the bottom. */
	phase = ZZ_BEAM_READ(b);
	if ((phase >> 16) != 0x5642)
		return;
	phase &= 0xffff;
	if (phase <= target || phase - target > 4000 ||
	    (phase > top + 64 && phase > (dy > y ? top : bottom) + copy))
		return;

	zz_beam_coarse_wait(b, phase - target);

	/* Always recheck the card before dispatch. Stop on a missing,
	 * stalled or wrapped countdown rather than waiting another frame. */
	while (phase > target) {
		uint32_t next = ZZ_BEAM_READ(b);
		if ((next >> 16) != 0x5642 || (next & 0xffff) >= phase)
			break;
		phase = next & 0xffff;
	}
}

#endif
