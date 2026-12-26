/*
 * Host tests for the P96 video window (PIP) feature helpers
 * (overlay_feature.h).
 *
 * Build/run: make -C rtg/tests test (or `make rtg-tests` from the root).
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "overlay_feature.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

static void test_variant_map(void)
{
	CHECK(zz_overlay_variant(14) == 0); /* CGX  -> YUV422_VARIANT_CGX */
	CHECK(zz_overlay_variant(17) == 1); /* 422  -> YUV422_VARIANT_STD */
	CHECK(zz_overlay_variant(18) == 2); /* PC   -> YUV422_VARIANT_PC */
	CHECK(zz_overlay_variant(21) == 8); /* 420P -> OVERLAY_SOURCE_YUV420P */

	/* not accepted: RGB/CLUT, ACCUPAK, PA/PAPC (unadvertised), junk */
	CHECK(zz_overlay_variant(0) < 0);
	CHECK(zz_overlay_variant(1) < 0);
	CHECK(zz_overlay_variant(9) < 0);
	CHECK(zz_overlay_variant(15) < 0);
	CHECK(zz_overlay_variant(16) < 0);
	CHECK(zz_overlay_variant(19) < 0);
	CHECK(zz_overlay_variant(20) < 0);
	CHECK(zz_overlay_variant(0xffffffffu) < 0);
}

static void test_format_mask(void)
{
	CHECK(ZZ_OVERLAY_SOURCE_FORMATS & (1UL << 14));
	CHECK(ZZ_OVERLAY_SOURCE_FORMATS & (1UL << 17));
	CHECK(ZZ_OVERLAY_SOURCE_FORMATS & (1UL << 18));
	CHECK(!(ZZ_OVERLAY_SOURCE_FORMATS & (1UL << 19)));
	CHECK(!(ZZ_OVERLAY_SOURCE_FORMATS & (1UL << 15)));
	CHECK(!(ZZ_OVERLAY_SOURCE_FORMATS & (1UL << 9)));
}

static void test_source_validation(void)
{
	CHECK(zz_overlay_source_valid(16, 16, 14));
	CHECK(zz_overlay_source_valid(320, 240, 17));
	CHECK(zz_overlay_source_valid(4096, 4096, 18));

	CHECK(!zz_overlay_source_valid(15, 240, 14));   /* too narrow */
	CHECK(!zz_overlay_source_valid(320, 15, 14));   /* too short */
	CHECK(!zz_overlay_source_valid(4097, 240, 14)); /* too wide */
	CHECK(!zz_overlay_source_valid(320, 4097, 14)); /* too tall */
	CHECK(!zz_overlay_source_valid(320, 240, 9));   /* RGB source */
	CHECK(!zz_overlay_source_valid(319, 240, 14));  /* incomplete YUV pair */
	CHECK(!zz_overlay_source_valid(0, 0, 14));
}

static void test_planar_source(void)
{
	/* rtg.library puts each chroma plane at the next multiple of 16. */
	const uint32_t base = 0x40010000u, window = 0x00100000u;
	uint32_t plane[3] = { base + 0x1000u, base + 0x1000u + 640u * 480u,
		base + 0x1000u + 640u * 480u + 320u * 240u };
	uint32_t offset[3];

	CHECK(zz_overlay_source_formats(0) == ZZ_OVERLAY_SOURCE_FORMATS);
	CHECK(zz_overlay_source_formats(1) ==
		(ZZ_OVERLAY_SOURCE_FORMATS | (1UL << 21)));
	CHECK(zz_overlay_source_valid(640, 480, 21));
	CHECK(!zz_overlay_source_valid(641, 480, 21));
	CHECK(!zz_overlay_source_valid(640, 479, 21)); /* no half chroma row */
	CHECK(zz_overlay_source_valid(640, 479, 14));

	CHECK(zz_overlay_luma_pitch(640) == 640);
	CHECK(zz_overlay_luma_pitch(642) == 656);
	CHECK(zz_overlay_luma_pitch(4096) == 4096);

	CHECK(zz_overlay_planar_offsets(640, 480, 640, plane, base, window, offset));
	CHECK(offset[0] == 0x1000u && offset[1] == 0x1000u + 307200u &&
		offset[2] == 0x1000u + 384000u);
	CHECK(!zz_overlay_planar_offsets(642, 480, 640, plane, base, window, offset));
	/* The V plane ends exactly at the window's end, then one byte later. */
	plane[2] = base + window - 320u * 240u;
	CHECK(zz_overlay_planar_offsets(640, 480, 640, plane, base, window, offset));
	plane[2]++;
	CHECK(!zz_overlay_planar_offsets(640, 480, 640, plane, base, window, offset));
	/* A library that does not know the format leaves the planes at NULL. */
	plane[2] = 0;
	CHECK(!zz_overlay_planar_offsets(640, 480, 640, plane, base, window, offset));
}

static void test_friend_allocation_width(void)
{
	/* The nominal width compensates for P96 deriving storage from the
	 * visible friend rather than the requested YUV source format. */
	CHECK(zz_overlay_line_bytes(640) == 1280);
	CHECK(zz_overlay_line_bytes(318) == 636);
	CHECK(zz_overlay_line_bytes(319) == 640); /* complete YUV pair */
	CHECK(zz_overlay_line_bytes(0) == 0);
	CHECK(zz_overlay_line_bytes(4097) == 0);
	CHECK(zz_overlay_friend_width(640, 4) == 320); /* 32-bit screen */
	CHECK(zz_overlay_friend_width(640, 2) == 640); /* 15/16-bit screen */
	CHECK(zz_overlay_friend_width(640, 1) == 1280); /* 8-bit screen */
	CHECK(zz_overlay_friend_width(318, 4) == 159);
	CHECK(zz_overlay_friend_width(319, 4) == 160); /* round up */
	CHECK(zz_overlay_friend_width(318, 2) == 318);
	CHECK(zz_overlay_friend_width(319, 2) == 320); /* complete YUV pair */
	CHECK(zz_overlay_friend_width(0, 4) == 0);
	CHECK(zz_overlay_friend_width(4097, 4) == 0);
	CHECK(zz_overlay_friend_width(640, 0) == 0);
	CHECK(zz_overlay_friend_width(640, 5) == 0);
}

static void test_source_pitch(void)
{
	uint16_t pitch;

	/* The producer and firmware must advance by the same exact stride. */
	CHECK(zz_overlay_pitch_valid(640, 1280));
	CHECK(!zz_overlay_pitch_valid(640, 1276)); /* undersized */
	CHECK(!zz_overlay_pitch_valid(640, 1284)); /* padded */
	CHECK(zz_overlay_pitch_valid(319, 640));   /* complete YUV pair */
	CHECK(!zz_overlay_pitch_valid(319, 644));  /* padded odd width */
	CHECK(!zz_overlay_pitch_valid(0, 0));
	CHECK(!zz_overlay_pitch_valid(4097, 8194));

	/* P96 may pad its managed allocation, but the public bitmap stride can
	 * be tightened so packed-YUV producers and firmware still agree. */
	pitch = 640;
	CHECK(zz_overlay_tighten_pitch(318, &pitch));
	CHECK(pitch == 636);
	pitch = 1472;
	CHECK(zz_overlay_tighten_pitch(720, &pitch));
	CHECK(pitch == 1440);
	pitch = 1280;
	CHECK(zz_overlay_tighten_pitch(640, &pitch));
	CHECK(pitch == 1280);
	pitch = 632;
	CHECK(!zz_overlay_tighten_pitch(318, &pitch));
	CHECK(pitch == 632);
	pitch = 640;
	CHECK(!zz_overlay_tighten_pitch(0, &pitch));
	CHECK(pitch == 640);
	pitch = 8194;
	CHECK(!zz_overlay_tighten_pitch(4097, &pitch));
	CHECK(pitch == 8194);
	CHECK(!zz_overlay_tighten_pitch(318, NULL));
}

static void test_z2_pool_fit(void)
{
	uint32_t size = 0;

	/* VideoCD/PAL-class YUY2 fits the 4 MiB profile's 224 KiB pool. */
	CHECK(zz_overlay_surface_size(352, 288, &size));
	CHECK(size == 0x31800);
	CHECK(zz_overlay_surface_fits(352, 288, 0x38000));

	/* Exact boundary is accepted. */
	CHECK(zz_overlay_surface_size(448, 256, &size));
	CHECK(size == 0x38000);
	CHECK(zz_overlay_surface_fits(448, 256, 0x38000));

	CHECK(!zz_overlay_surface_fits(640, 360, 0x38000));
	CHECK(!zz_overlay_surface_fits(4096, UINT32_MAX, 0x38000));
	CHECK(!zz_overlay_surface_size(0, 288, &size));
	CHECK(!zz_overlay_surface_size(352, 0, &size));
	CHECK(!zz_overlay_surface_size(352, 288, NULL));
}

static void test_apply_tags(void)
{
	struct ZZOverlayState st;
	memset(&st, 0, sizeof(st));

	/* geometry/key/active tags are "dirty" (firmware must see them) */
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_ACTIVE, 1) == 1);
	CHECK(st.active == 1);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_LEFT, (uint32_t)-12) == 1);
	CHECK(st.dst_x == -12);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_TOP, 34) == 1);
	CHECK(st.dst_y == 34);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_WIDTH, 320) == 1);
	CHECK(st.dst_w == 320);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_HEIGHT, 240) == 1);
	CHECK(st.dst_h == 240);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_OCCLUSION, 5) == 1);
	CHECK(st.occlusion == 1);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_COLOR, 0xF81F) == 1);
	CHECK(st.color_key == 0xF81F);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_FORMAT, 14) == 1);
	CHECK(st.rgbformat == 14);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_SOURCEWIDTH, 640) == 1);
	CHECK(st.src_w == 640);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_SOURCEHEIGHT, 360) == 1);
	CHECK(st.src_h == 360);

	/* clip + brightness are stored but NOT dirty (WinUAE parity:
	 * accepted and echoed, never applied) */
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_CLIPLEFT, 3) == 0);
	CHECK(st.clip_l == 3);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_CLIPTOP, 4) == 0);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_CLIPWIDTH, 5) == 0);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_CLIPHEIGHT, 6) == 0);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_BRIGHTNESS, 0x1234) == 0);
	CHECK(st.brightness == 0x1234);

	/* FA_Pen is the key's pen index: stored, but never clobbers the
	 * truecolor key (P96 sends FA_Color first, then FA_Pen) */
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_COLOR, 0x11001100) == 1);
	CHECK(zz_overlay_apply_tag(&st, ZZ_FA_PEN, 0x2B) == 0);
	CHECK(st.color_key == 0x11001100);
	CHECK(st.pen == 0x2B);

	/* unknown tags: ignored, not dirty */
	CHECK(zz_overlay_apply_tag(&st, 0x80000030u, 7) == 0);
	CHECK(zz_overlay_apply_tag(&st, 0, 7) == 0);
}

static void test_create_only_tags(void)
{
	/* source geometry/format cannot change under a live feature (the
	 * backing bitmap was allocated at CreateFeature size) */
	CHECK(zz_overlay_tag_create_only(ZZ_FA_FORMAT));
	CHECK(zz_overlay_tag_create_only(ZZ_FA_SOURCEWIDTH));
	CHECK(zz_overlay_tag_create_only(ZZ_FA_SOURCEHEIGHT));
	CHECK(!zz_overlay_tag_create_only(ZZ_FA_ACTIVE));
	CHECK(!zz_overlay_tag_create_only(ZZ_FA_LEFT));
	CHECK(!zz_overlay_tag_create_only(ZZ_FA_WIDTH));
	CHECK(!zz_overlay_tag_create_only(ZZ_FA_COLOR));
	CHECK(!zz_overlay_tag_create_only(ZZ_FA_PEN));
}

static void test_query_tags(void)
{
	struct ZZOverlayState st;
	uint32_t out = 0xDEADBEEF;
	memset(&st, 0, sizeof(st));
	st.active = 1;
	st.dst_x = -5;
	st.dst_y = 10;
	st.dst_w = 300;
	st.dst_h = 200;
	st.src_w = 640;
	st.src_h = 360;
	st.rgbformat = 14;
	st.color_key = 0xAA55AA55;
	st.pen = 0x2B;
	st.occlusion = 1;
	st.brightness = 9;
	st.clip_l = 1;

	/* limits answered even without a live feature */
	CHECK(zz_overlay_query_tag(&st, 0, 0, ZZ_FA_MINWIDTH, &out) && out == 16);
	CHECK(zz_overlay_query_tag(&st, 0, 0, ZZ_FA_MAXHEIGHT, &out) && out == 4096);
	/* state queries need a live feature */
	CHECK(!zz_overlay_query_tag(&st, 0, 0, ZZ_FA_ACTIVE, &out));

	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_ACTIVE, &out) && out == 1);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_LEFT, &out) &&
		(int32_t)out == -5);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_WIDTH, &out) && out == 300);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_SOURCEWIDTH, &out) && out == 640);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_FORMAT, &out) && out == 14);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_COLOR, &out) && out == 0xAA55AA55);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_PEN, &out) && out == 0x2B);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_BITMAP, &out) && out == 0x40001234);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_BRIGHTNESS, &out) && out == 9);
	CHECK(zz_overlay_query_tag(&st, 1, 0x40001234, ZZ_FA_CLIPLEFT, &out) && out == 1);

	/* unknown queries unanswered */
	CHECK(!zz_overlay_query_tag(&st, 1, 0, 0x80000030u, &out));
	CHECK(!zz_overlay_query_tag(&st, 1, 0, 0, &out));
}

int main(void)
{
	test_variant_map();
	test_format_mask();
	test_source_validation();
	test_planar_source();
	test_friend_allocation_width();
	test_source_pitch();
	test_z2_pool_fit();
	test_apply_tags();
	test_create_only_tags();
	test_query_tags();

	if (failures) {
		printf("%d of %d checks failed\n", failures, checks);
		return 1;
	}

	printf("all %d overlay feature checks passed\n", checks);
	return 0;
}
