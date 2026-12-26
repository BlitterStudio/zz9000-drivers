/*
 * Pure helpers for the P96 video window (PIP) Features API.
 *
 * No Amiga headers so the logic is host-testable; the driver keeps the
 * feature record and the register/tag plumbing in mntgfx-gcc.c and
 * passes plain integers in here. The contract is modeled on WinUAE's
 * uaegfx overlay implementation (picasso96_win.cpp), the only public
 * reference for how P96 drives these hooks.
 */

#ifndef ZZ9000_OVERLAY_FEATURE_H
#define ZZ9000_OVERLAY_FEATURE_H

#include <stdint.h>

/* Feature-attribute tags (mirror boardinfo.h: TAG_USER + n). */
#define ZZ_FA_ACTIVE        0x80000002u
#define ZZ_FA_LEFT          0x80000003u
#define ZZ_FA_TOP           0x80000004u
#define ZZ_FA_WIDTH         0x80000005u
#define ZZ_FA_HEIGHT        0x80000006u
#define ZZ_FA_FORMAT        0x80000007u
#define ZZ_FA_COLOR         0x80000008u
#define ZZ_FA_OCCLUSION     0x80000009u
#define ZZ_FA_SOURCEWIDTH   0x8000000Au
#define ZZ_FA_SOURCEHEIGHT  0x8000000Bu
#define ZZ_FA_MINWIDTH      0x8000000Cu
#define ZZ_FA_MINHEIGHT     0x8000000Du
#define ZZ_FA_MAXWIDTH      0x8000000Eu
#define ZZ_FA_MAXHEIGHT     0x8000000Fu
#define ZZ_FA_BITMAP        0x80000012u
#define ZZ_FA_BRIGHTNESS    0x80000013u
#define ZZ_FA_PEN           0x8000001Fu
#define ZZ_FA_CLIPLEFT      0x80000021u
#define ZZ_FA_CLIPTOP       0x80000022u
#define ZZ_FA_CLIPWIDTH     0x80000023u
#define ZZ_FA_CLIPHEIGHT    0x80000024u

/* P96PIP_* tags P96 forwards to GetFeatureAttrs (TAG_USER + 0x30000 +
 * 96 + n). Captured logs show the app's p96PIP_GetTags(SourceRPort)
 * reaching the driver - an unanswered query hands the app an
 * undefined pointer and crashes the Amiga, so the driver must supply
 * the source objects. */
#define ZZ_P96PIP_SOURCEBITMAP 0x80030062u
#define ZZ_P96PIP_SOURCERPORT  0x80030063u

/* WinUAE's answers for the size limits P96 queries. */
#define ZZ_OVERLAY_MIN_DIM 16u
#define ZZ_OVERLAY_MAX_DIM 4096u
#define ZZ_OVERLAY_PAIR_BYTES 4u

/* Overlay source formats accepted initially: the unambiguous packed
 * 4:2:2 orderings (RGBFB bit space, as in supported_rgb_format). The
 * PA/PAPC variants are kernel-ready but stay unadvertised until
 * hardware-validated. */
#define ZZ_OVERLAY_SOURCE_FORMATS \
	((1UL << 14) | (1UL << 17) | (1UL << 18))

/* RGBFB_YUV420P (Picasso96 3.7): a Y plane and quarter-size U and V planes,
 * one byte per sample. Firmware layout number OVERLAY_SOURCE_YUV420P. */
#define ZZ_RGBFB_YUV420P 21u
#define ZZ_OVERLAY_VARIANT_YUV420P 8

/* RGBFB YUV format -> firmware yuv422_variant, -1 if unsupported. */
static inline int zz_overlay_variant(uint32_t rgbformat)
{
	switch (rgbformat) {
		case 14: return 0; /* YUV422CGX -> YUV422_VARIANT_CGX */
		case 17: return 1; /* YUV422    -> YUV422_VARIANT_STD */
		case 18: return 2; /* YUV422PC  -> YUV422_VARIANT_PC */
		case ZZ_RGBFB_YUV420P: return ZZ_OVERLAY_VARIANT_YUV420P;
	}

	return -1;
}

/* Source formats offered to P96. YUV420P needs the allocator rtg.library
 * itself brings: only that one lays out and tracks the three planes. */
static inline uint32_t zz_overlay_source_formats(int planar)
{
	return ZZ_OVERLAY_SOURCE_FORMATS |
		(planar ? 1UL << ZZ_RGBFB_YUV420P : 0);
}

/* Luma pitch of a YUV420P bitmap. rtg.library allocates and addresses the
 * chroma planes with half of it. */
static inline uint32_t zz_overlay_luma_pitch(uint32_t width)
{
	return (width + 15u) & ~15u;
}

/* The Y, U and V planes of a YUV420P bitmap, as offsets into the card
 * window. All three must lie inside it. */
static inline int zz_overlay_planar_offsets(uint32_t src_w, uint32_t src_h,
	uint32_t pitch, const uint32_t plane[3], uint32_t base,
	uint32_t window, uint32_t offset[3])
{
	unsigned i;

	if (pitch < src_w || (pitch & 1u) || !src_h || (src_h & 1u))
		return 0;
	for (i = 0; i < 3; i++) {
		uint32_t bytes = i ? (pitch / 2) * (src_h / 2) : pitch * src_h;

		if (plane[i] < base)
			return 0;
		offset[i] = plane[i] - base;
		if (offset[i] >= window || bytes > window - offset[i])
			return 0;
	}
	return 1;
}

/* CreateFeature source validation (WinUAE parity: >=16x16, <=4096,
 * supported format). Packed YUV422 requires an even pixel width because
 * cgxvideo advances each row by width*2 and cannot include a partial final
 * macropixel; YUV420P halves both dimensions for its chroma planes, so P96
 * allocates it only at even ones. The <=screen check is left to the
 * firmware, which clips at composite time anyway. */
static inline int zz_overlay_source_valid(uint32_t src_w, uint32_t src_h,
	uint32_t rgbformat)
{
	return src_w >= ZZ_OVERLAY_MIN_DIM && src_h >= ZZ_OVERLAY_MIN_DIM &&
		src_w <= ZZ_OVERLAY_MAX_DIM && src_h <= ZZ_OVERLAY_MAX_DIM &&
		(src_w & 1U) == 0U &&
		(rgbformat != ZZ_RGBFB_YUV420P || (src_h & 1U) == 0U) &&
		zz_overlay_variant(rgbformat) >= 0;
}

static inline uint32_t zz_overlay_line_bytes(uint32_t src_w)
{
	if (src_w == 0 || src_w > ZZ_OVERLAY_MAX_DIM)
		return 0;
	return ((src_w + 1) / 2) * ZZ_OVERLAY_PAIR_BYTES;
}

/* RiVA/cgxvideo writes tightly packed source rows without a configurable
 * modulo, while the firmware advances by the bitmap pitch. The two strides
 * must therefore match exactly; accepting a padded bitmap would skew every
 * row after the first. */
static inline int zz_overlay_pitch_valid(uint32_t src_w, uint32_t pitch)
{
	uint32_t expected = zz_overlay_line_bytes(src_w);

	return expected != 0 && pitch == expected;
}

/* Overflow-safe packed-YUV surface sizing for the fixed Z2 PIP pool. */
static inline int zz_overlay_surface_size(uint32_t src_w, uint32_t src_h,
	uint32_t *size)
{
	uint32_t pitch = zz_overlay_line_bytes(src_w);

	if (!size || pitch == 0 || src_h == 0 || src_h > UINT32_MAX / pitch)
		return 0;
	*size = pitch * src_h;
	return *size != 0;
}

static inline int zz_overlay_surface_fits(uint32_t src_w, uint32_t src_h,
	uint32_t pool_size)
{
	uint32_t size;

	return zz_overlay_surface_size(src_w, src_h, &size) && size <= pool_size;
}

/* A P96-managed bitmap may reserve a padded row even when packed-YUV
 * producers require a tight modulo. The allocation is still large enough
 * when its pitch is at least the visible row span; expose the tight pitch
 * through the public BitMap so every producer and the firmware use it. */
static inline int zz_overlay_tighten_pitch(uint32_t src_w, uint16_t *pitch)
{
	uint32_t expected = zz_overlay_line_bytes(src_w);

	if (!pitch || expected == 0 || *pitch < expected)
		return 0;
	*pitch = (uint16_t)expected;
	return 1;
}

/* P96 allocates a friend bitmap using the FRIEND's storage format even when
 * the requested RGB format is packed YUV. Select the nominal allocation width
 * that therefore yields at least ceil(src_w / 2) * 4 bytes per row. A 32-bit
 * Workbench needs the historical half-width allocation; 15/16-bit needs full
 * width for even sources; 8-bit needs double width. */
static inline uint32_t zz_overlay_friend_width(uint32_t src_w,
	uint32_t friend_bytes_per_pixel)
{
	uint32_t bytes;

	if (friend_bytes_per_pixel == 0 ||
	    friend_bytes_per_pixel > 4)
		return 0;
	bytes = zz_overlay_line_bytes(src_w);
	if (bytes == 0)
		return 0;
	return (bytes + friend_bytes_per_pixel - 1) /
		friend_bytes_per_pixel;
}

/* The driver-side feature record; a pointer to it is the opaque cookie
 * handed to P96. */
struct ZZOverlayState {
	uint32_t magic;         /* cookie validation */
	uint32_t rgbformat;
	uint16_t src_w, src_h;
	int16_t dst_x, dst_y;
	int16_t dst_w, dst_h;
	uint32_t color_key;     /* as P96 gave it (FA_Color) */
	uint32_t pen;           /* FA_Pen: the key's PEN INDEX - captured
	                         * logs show P96 sends FA_Color (the value)
	                         * and then FA_Pen (the index); the index
	                         * must not clobber the truecolor key */
	uint8_t occlusion;
	uint8_t active;
	/* stored but deliberately not applied (WinUAE parity) */
	int16_t clip_l, clip_t, clip_w, clip_h;
	uint32_t brightness;
};

#define ZZ_OVERLAY_MAGIC 0x5A5A4F56u /* 'ZZOV' */

/* Apply one SetFeatureAttrs/CreateFeature tag to the record. Returns 1
 * if the tag changed state the firmware must see (geometry/key/active),
 * 0 if it was stored-only or ignored. */
static inline int zz_overlay_apply_tag(struct ZZOverlayState *st,
	uint32_t tag, uint32_t data)
{
	switch (tag) {
		case ZZ_FA_ACTIVE:      st->active = data ? 1 : 0; return 1;
		case ZZ_FA_LEFT:        st->dst_x = (int16_t)(int32_t)data; return 1;
		case ZZ_FA_TOP:         st->dst_y = (int16_t)(int32_t)data; return 1;
		case ZZ_FA_WIDTH:       st->dst_w = (int16_t)(int32_t)data; return 1;
		case ZZ_FA_HEIGHT:      st->dst_h = (int16_t)(int32_t)data; return 1;
		case ZZ_FA_OCCLUSION:   st->occlusion = data ? 1 : 0; return 1;
		case ZZ_FA_COLOR:       st->color_key = data; return 1;
		/* FA_Pen carries the key's pen INDEX (captured P96 logs show
		 * it sent after FA_Color): stored for echo only - using it as
		 * the key would break every truecolor screen */
		case ZZ_FA_PEN:         st->pen = data; return 0;
		case ZZ_FA_FORMAT:      st->rgbformat = data; return 1;
		case ZZ_FA_SOURCEWIDTH: st->src_w = (uint16_t)data; return 1;
		case ZZ_FA_SOURCEHEIGHT: st->src_h = (uint16_t)data; return 1;
		case ZZ_FA_CLIPLEFT:    st->clip_l = (int16_t)(int32_t)data; return 0;
		case ZZ_FA_CLIPTOP:     st->clip_t = (int16_t)(int32_t)data; return 0;
		case ZZ_FA_CLIPWIDTH:   st->clip_w = (int16_t)(int32_t)data; return 0;
		case ZZ_FA_CLIPHEIGHT:  st->clip_h = (int16_t)(int32_t)data; return 0;
		case ZZ_FA_BRIGHTNESS:  st->brightness = data; return 0;
	}

	return 0;
}

/* Tags that describe the source bitmap: only valid at CreateFeature.
 * Applying them to a live feature would let the firmware composite
 * beyond the allocated source surface, so SetFeatureAttrs skips them. */
static inline int zz_overlay_tag_create_only(uint32_t tag)
{
	return tag == ZZ_FA_FORMAT || tag == ZZ_FA_SOURCEWIDTH ||
		tag == ZZ_FA_SOURCEHEIGHT;
}

/* GetFeatureAttrs answer for one queried tag; returns 1 if answered.
 * `bitmap` is the source BitMap pointer, `have` whether a feature
 * exists. */
static inline int zz_overlay_query_tag(const struct ZZOverlayState *st,
	int have, uint32_t bitmap, uint32_t tag, uint32_t *out)
{
	switch (tag) {
		case ZZ_FA_MINWIDTH:
		case ZZ_FA_MINHEIGHT:  *out = ZZ_OVERLAY_MIN_DIM; return 1;
		case ZZ_FA_MAXWIDTH:
		case ZZ_FA_MAXHEIGHT:  *out = ZZ_OVERLAY_MAX_DIM; return 1;
	}

	if (!have)
		return 0;

	switch (tag) {
		case ZZ_FA_ACTIVE:       *out = st->active; return 1;
		case ZZ_FA_OCCLUSION:    *out = st->occlusion; return 1;
		case ZZ_FA_LEFT:         *out = (uint32_t)(int32_t)st->dst_x; return 1;
		case ZZ_FA_TOP:          *out = (uint32_t)(int32_t)st->dst_y; return 1;
		case ZZ_FA_WIDTH:        *out = (uint32_t)(int32_t)st->dst_w; return 1;
		case ZZ_FA_HEIGHT:       *out = (uint32_t)(int32_t)st->dst_h; return 1;
		case ZZ_FA_SOURCEWIDTH:  *out = st->src_w; return 1;
		case ZZ_FA_SOURCEHEIGHT: *out = st->src_h; return 1;
		case ZZ_FA_FORMAT:       *out = st->rgbformat; return 1;
		case ZZ_FA_COLOR:        *out = st->color_key; return 1;
		case ZZ_FA_PEN:          *out = st->pen; return 1;
		case ZZ_FA_BITMAP:       *out = bitmap; return 1;
		case ZZ_FA_BRIGHTNESS:   *out = st->brightness; return 1;
		case ZZ_FA_CLIPLEFT:     *out = (uint32_t)(int32_t)st->clip_l; return 1;
		case ZZ_FA_CLIPTOP:      *out = (uint32_t)(int32_t)st->clip_t; return 1;
		case ZZ_FA_CLIPWIDTH:    *out = (uint32_t)(int32_t)st->clip_w; return 1;
		case ZZ_FA_CLIPHEIGHT:   *out = (uint32_t)(int32_t)st->clip_h; return 1;
	}

	return 0;
}

#endif
