/*
 * MNT ZZ9000 Amiga Graphics Card Driver (ZZ9000.card)
 *
 * Copyright (C) 2016-2026, Lucie L. Hartmann <lucie@mntre.com>
 *													MNT Research GmbH, Berlin
 *													https://mntre.com
 * Copyright (C) 2021,			Bjorn Astrom <beeanyew@gmail.com>
 * Copyright (C) 2026,			Dimitris Panokostas <midwan@gmail.com>
 *
 * More Info: https://mntre.com/zz9000
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * GNU General Public License v3.0 or later
 *
 * https://spdx.org/licenses/GPL-3.0-or-later.html
 */

#include <proto/exec.h>
#include <proto/expansion.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/input.h>
#include <proto/timer.h>
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/libraries.h>
#include <exec/execbase.h>
#include <exec/resident.h>
#include <exec/initializers.h>
#include <clib/debug_protos.h>
#include <devices/inputevent.h>
#include <hardware/intbits.h>
#include <utility/tagitem.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>

#include "mntgfx-gcc.h"
#include "zz9000.h"
#include "zzcfg_query.h"
#include "blitter_cache.h"
#include "blitter_async.h"
#include "blitter_batch.h"
#include "tooltypes.h"
#include "memory_layout.h"
#include "staging.h"
#include "custom_modeline.h"
#include "offscreen_bitmap.h"
#include "overlay_feature.h"
#include "zz9000_hw.h"
#include "videocap_mode.h"
#include "vblank_irq.h"
#include "beam_sleep.h"

/* Open the timer once. Each drawing task supplies its own request. */
static struct timerequest beam_timer = {
	.tr_node.io_Message.mn_Length = sizeof(struct timerequest)
};
#define ZZ_BEAM_SLEEP(b, us) zz_beam_sleep(b, &beam_timer, us)
static uint32_t beam_clock(uint32_t *ticks);
#define ZZ_BEAM_CLOCK(ticks) beam_clock(ticks)
#include "beam_scroll.h"
#include <clib/Picasso96_protos.h>
#include <inline/Picasso96.h>

#define STR(s) #s
#define XSTR(s) STR(s)

struct GFXBase {
	struct Library libNode;
	UBYTE Flags;
	UBYTE pad;
	struct ExecBase *ExecBase;
	struct ExpansionBase *ExpansionBase;
	BPTR segList;
	char *Name;
};

struct DOSBase;

#ifdef DEBUG
/* NDK KPrintF takes CONST_STRPTR (UBYTE *), so every char literal/format
 * would warn with -Wpointer-sign on both toolchains. Route the conversion
 * through this macro instead of casting at each call site; the
 * parenthesised (KPrintF) keeps the macro from expanding into itself. */
#define KPrintF(fmt, ...) (KPrintF)((CONST_STRPTR)(fmt), ##__VA_ARGS__)
/* libdebug's KGetNum divides through libnix's __divsi3, which calls
 * utility.library. The card never calls KGetNum, but without a definition
 * here the link takes UtilityBase from libstubs' auto-open entry, which
 * nothing opens in a startup-less card (tools/check-link-map.sh). */
struct Library *UtilityBase = NULL;
#else
#define KPrintF(...)
#endif
#define __saveds__

#define DEVICE_VERSION 2
#define DEVICE_REVISION 17
#define REQUIRED_FW_VERSION_MAJOR 2
#define REQUIRED_FW_VERSION_MINOR 9
#define DEVICE_PRIORITY 0
#define DEVICE_ID_STRING "$VER: ZZ9000.card+blitter " XSTR(DEVICE_VERSION) "." XSTR(DEVICE_REVISION) " " DEVICE_DATE
#define DEVICE_NAME "ZZ9000.card"
#define DEVICE_DATE "(30.12.2026)"

int __attribute__((no_reorder)) _start()
{
		return -1;
}

#ifdef DEBUG
void exit(int hmm) {
	while(1);
}
#endif

asm("romtag:\n"
		"				dc.w		"XSTR(RTC_MATCHWORD)"		\n"
		"				dc.l		romtag									\n"
		"				dc.l		endcode									\n"
		"				dc.b		"XSTR(RTF_AUTOINIT)"		\n"
		"				dc.b		"XSTR(DEVICE_VERSION)"	\n"
		"				dc.b		"XSTR(NT_LIBRARY)"			\n"
		"				dc.b		"XSTR(DEVICE_PRIORITY)" \n"
		"				dc.l		_device_name						\n"
		"				dc.l		_device_id_string				\n"
		"				dc.l		_auto_init_tables				\n"
		"endcode:																\n");

char device_name[] = DEVICE_NAME;
char device_id_string[] = DEVICE_ID_STRING;

__saveds struct GFXBase* OpenLib(__REGA6(struct GFXBase *gfxbase));
BPTR __saveds CloseLib(__REGA6(struct GFXBase *gfxbase));
BPTR __saveds ExpungeLib(__REGA6(struct GFXBase *exb));
ULONG ExtFuncLib(void);
__saveds struct GFXBase* InitLib(__REGA6(struct ExecBase *sysbase),
																 __REGA0(BPTR seglist),
																 __REGD0(struct GFXBase *exb));

#define MEMORY_CLOCK_HZ 100000000

static struct GFXBase *_gfxbase;
char *gfxname = "ZZ9000";
char dummies[128];

#define CARDFLAG_ZORRO_3 1
#define CARDFLAG_VBLANK_SERVER 2
#define CARDFLAG_BEAMSYNC 4
/* 8 is CARDFLAG_BURST_SCROLL (beam_scroll.h). */
#define CARDFLAG_NO_ASYNC_BLIT 16 /* ENV:ZZ9000-NO-ASYNCBLIT */
#define CARDFLAG_ASYNC_BLIT 32 /* the firmware draws after the acknowledge */
#define CARDFLAG_BATCH_BLIT 64 /* and takes queued operations from card memory */
#define ZZ_CARD_DATA_GFXDATA 0
#define ZZ_CARD_DATA_VCAP_MODE 1
#define ZZ_CARD_DATA_NSVSYNC 2
#define ZZ_CARD_DATA_MONITOR_SWITCH 3
#define ZZ_CARD_DATA_DISPLAY_ENABLED 4
#define ZZ_CARD_DATA_SECONDARY_PALETTE 5
#define ZZ_CARD_DATA_OFFSCREEN_BITMAPS 6
#define ZZ_CARD_DATA_VIDEO_OVERLAY 7
#define ZZ_CARD_DATA_APERTURE_INFO 8
#define ZZ_CARD_DATA_TEMPLATE_OFFSET 9
#define ZZ_CARD_DATA_PIP_OFFSET 10
#define ZZ_CARD_DATA_PIP_SIZE 11
#define ZZ_CARD_DATA_FW_CAPABILITIES 12
/* Refused SetGC requests must not reach scanout through later panning. */
#define ZZ_CARD_DATA_GC_REJECTED 13
#define ZZ_CARD_DATA_VBLANK_LINE 14
#define ZZ_CARD_DATA_VBLANK_STATE 15
/* first firmware whose surface allocator really frees (major<<8|minor) */
#define OFFSCREEN_BITMAPS_MIN_FWREV 0x0204
/* first firmware with OP_VIDEO_OVERLAY + the shadow-scanout compositor */
#define VIDEO_OVERLAY_MIN_FWREV 0x0206
/* first firmware with CARD_FEATURE_DPMS + formatter sync gating */
#define DPMS_MIN_FWREV 0x0207
/* CardData is full. ChipData is for the chip driver, which is this library
 * (InitCard). The slot holds the card memory addressable from MemoryBase
 * (zz_card_window_store). b->MemorySize is SMALLER on Z3: it only caps P96's
 * own VRAM allocator, while the firmware surface heap for off-screen bitmaps
 * sits deliberately ABOVE it (board ~0x3310000+), still inside the autoconfig
 * window. Ownership/on-board checks must bound Planes[0] against the window,
 * never against b->MemorySize. */
#define ZZ_CHIP_DATA_CARD_WINDOW 0
#define MNT_MANUFACTURER 0x6d6e

/* P96CardDevelop 3.7, PrivateInclude/gestalt.h (Individual Computers).
 * rtg.library scans the loaded driver for "$InfoTags:" followed by a NUL
 * and padding to the next even address. Each TTNAME starts a new option.
 * Keep the cookie and relocatable tags together even without a C caller. */
#define TAG_GESTALT_LOCALE            (TAG_USER + 0x300)
#define TAG_GESTALT_LOCALE_VERSION    (TAG_USER + 0x301)
#define TAG_GESTALT_TTNAME_ID         (TAG_USER + 0x420)
#define TAG_GESTALT_TT_SELECTION0_ID  (TAG_USER + 0x430)
#define TAG_GESTALT_AUTOCONF_ID       (TAG_USER + 0x260)
#define TAG_GESTALT_TTNAME            (TAG_USER + 0x220)
#define TAG_GESTALT_TTNAME_DESCRIPTION (TAG_USER + 0x320)
#define TAG_GESTALT_TTTYPE            (TAG_USER + 0x221)
#define TAG_GESTALT_TT_BOOL_DEFAULT   (TAG_USER + 0x250)
#define TAG_GESTALT_TT_SELECTION0     (TAG_USER + 0x230)
#define TAG_GESTALT_TT_SELECTION0_DESCRIPTION (TAG_USER + 0x330)
#define GESTALT_TT_BOOLEAN   0
#define GESTALT_TT_SELECTION 1

#define TT_OPTION(id, key, label, type) \
	{ TAG_GESTALT_TTNAME, (ULONG)(key) }, \
	{ TAG_GESTALT_TTNAME_ID, (id) }, \
	{ TAG_GESTALT_TTNAME_DESCRIPTION, (ULONG)(label) }, \
	{ TAG_GESTALT_TTTYPE, (type) }
#define TT_BOOL(id, key, label, value) \
	TT_OPTION(id, key, label, GESTALT_TT_BOOLEAN), \
	{ TAG_GESTALT_TT_BOOL_DEFAULT, (value) }
#define TT_CHOICE(id, index, value, label) \
	{ TAG_GESTALT_TT_SELECTION0 + (index), (ULONG)(value) }, \
	{ TAG_GESTALT_TT_SELECTION0_ID + (index), (id) }, \
	{ TAG_GESTALT_TT_SELECTION0_DESCRIPTION + (index), (ULONG)(label) }

static const struct {
	char cookie[12];
	struct TagItem tags[];
} zz_info_tags __attribute__((used, no_reorder)) = {
	"$InfoTags:",
	{
		/* Without distinct message IDs, P96Prefs 47.22 shows blank
		 * labels instead of the English descriptions. */
		{ TAG_GESTALT_LOCALE, (ULONG)"ZZ9000.card.catalog" },
		{ TAG_GESTALT_LOCALE_VERSION, 1 },
		{ TAG_GESTALT_AUTOCONF_ID, (MNT_MANUFACTURER << 16) | ZZ9000_PRODUCT_Z3 },
		{ TAG_GESTALT_AUTOCONF_ID, (MNT_MANUFACTURER << 16) | ZZ9000_PRODUCT_Z2 },
		TT_BOOL(1, "ASYNCBLIT", "Async blits (Z3)", TRUE),
		TT_BOOL(2, ZZ_TT_OFFSCREEN, "Off-screen bitmaps (Z3)", TRUE),
		TT_BOOL(3, "VIDEOPIP", "Picture in picture", TRUE),
		TT_BOOL(4, "ZZ9000-BEAMSYNC", "Reduce scroll tearing (Z3)", FALSE),
		TT_BOOL(5, "ZZ9000-VBLANK", "VBlank IRQ: check J4 first", FALSE),

		/* P96Prefs 47.22 treats STRING as monitor placement and shows
		 * the fourth choice verbatim. The legacy switch covers 800x600. */
		TT_OPTION(6, "VCAP", "Native video mode", GESTALT_TT_SELECTION),
		TT_CHOICE(7, 0, "CENTERED_1080P_60", "Centered 60 Hz"),
		TT_CHOICE(8, 1, "CENTERED_1080P_50", "Centered 50 Hz"),
		TT_CHOICE(9, 2, "CENTERED_1080P_MATCH", "Centered source sync"),
		TT_CHOICE(10, 3, "720x576", "720x576"),
		TT_OPTION(11, "NSVSYNC", "Native video sync", GESTALT_TT_SELECTION),
		TT_CHOICE(12, 0, "NO", "Off"),
		TT_CHOICE(13, 1, "PAL", "PAL"),
		TT_CHOICE(14, 2, "NTSC", "NTSC"),
		TT_BOOL(15, ZZ_TT_800, "Legacy 800x600 capture", TRUE),
		TT_BOOL(16, "ZZ9000-NS-VSYNC", "Legacy PAL sync", FALSE),
		TT_BOOL(17, ZZ_TT_NTSC, "Legacy NTSC sync", FALSE),
		{ TAG_DONE, 0 }
	}
};

#undef TT_CHOICE
#undef TT_BOOL
#undef TT_OPTION

#define RGBFMT_BIT(format) (1UL << (format))
#define ZZ_RGBFMT_NONE     0
#define ZZ_RGBFMT_CLUT     1
#define ZZ_RGBFMT_BGRA     9
#define ZZ_RGBFMT_R5G6B5   10
#define ZZ_RGBFMT_R5G5B5   11

/*
 * Only advertise formats the firmware/video formatter interprets natively.
 * RGBA and the PC/BGR 15-bit variants use different byte or component order,
 * but the firmware only has one 32-bit mode and one RGB555 mode.
 */
#define ZZ_SUPPORTED_RGB_FORMATS \
	(RGBFMT_BIT(ZZ_RGBFMT_NONE) | \
	 RGBFMT_BIT(ZZ_RGBFMT_CLUT) | \
	 RGBFMT_BIT(ZZ_RGBFMT_BGRA) | \
	 RGBFMT_BIT(ZZ_RGBFMT_R5G6B5) | \
	 RGBFMT_BIT(ZZ_RGBFMT_R5G5B5))

#ifndef CDF_CONFIGME
#define CDF_CONFIGME (1 << 1)
#endif

struct ExecBase *SysBase;

static uint32_t beam_clock(uint32_t *ticks)
{
	struct Device *TimerBase = beam_timer.tr_node.io_Device;
	struct EClockVal now;
	ULONG hz;

	if (!TimerBase)
		return 0;
	hz = ReadEClock(&now);
	*ticks = now.ev_lo;
	return hz;
}

static struct ConfigDev *reserved_cd = NULL;
static struct BlitterRegisterCache blitter_register_cache;
static struct StagedColours staged_colours;
/* Operations sent to the board that draws after the acknowledge. One board
 * only, so that a wait on another board cannot mark them drawn. */
static struct ZZBlitterQueue zz_blit_queue;
static struct ZZBlitterBatch zz_blit_batch;
static struct BoardInfo *zz_async_board;
enum GFXDataByteCacheSlot {
	GFXDATA_BYTE_U8_0,
	GFXDATA_BYTE_U8_1,
	GFXDATA_BYTE_MASK,
	GFXDATA_BYTE_MINTERM,
	GFXDATA_BYTE_CACHE_COUNT
};

struct GFXDataByteCache {
	volatile struct GFXData *owner;
	uint8 value[GFXDATA_BYTE_CACHE_COUNT];
	uint8 valid;
};

static struct GFXDataByteCache gfxdata_byte_cache;
static BOOL zz_overlay_hooks_enabled = FALSE;
/* rtg.library's own bitmap functions, saved once before the off-screen hooks
 * replace them; they are the same for every board. Only its allocator knows
 * the YUV420P plane layout. NULL before Picasso96 3.7. */
static __typeof__(((struct BoardInfo *)0)->AllocBitMap) zz_p96_alloc_bitmap;
static __typeof__(((struct BoardInfo *)0)->FreeBitMap) zz_p96_free_bitmap;
static __typeof__(((struct BoardInfo *)0)->AllocCardMem) zz_z2_pip_alloc;
static __typeof__(((struct BoardInfo *)0)->FreeCardMem) zz_z2_pip_free;
static struct Task *zz_z2_pip_owner;
static ULONG zz_z2_pip_size;
static UWORD zz_z2_pip_width;
static BOOL zz_z2_pip_claimed;

static inline volatile struct GFXData *zz_gfxdata(struct BoardInfo *b) {
	return (volatile struct GFXData *)b->CardData[ZZ_CARD_DATA_GFXDATA];
}

/* A 68k source pointer into the card can be memory that a queued operation is
 * still drawing into. */
static inline void zz_wait_before_reading(struct BoardInfo *b, const void *source) {
	if (zz_card_window_holds(&b->ChipData[ZZ_CHIP_DATA_CARD_WINDOW],
			(ULONG)b->MemoryBase, (ULONG)source))
		WaitBlitter(b);
}

static inline BOOL zz_z2_layout_active(struct BoardInfo *b) {
	return b && !(b->CardFlags & CARDFLAG_ZORRO_3) &&
		b->CardData[ZZ_CARD_DATA_APERTURE_INFO] != 0 &&
		b->CardData[ZZ_CARD_DATA_TEMPLATE_OFFSET] != 0;
}

static APTR zz_z2_pip_pool(struct BoardInfo *b) {
	return (UBYTE *)b->MemoryBase + b->CardData[ZZ_CARD_DATA_PIP_OFFSET];
}

static APTR zz_z2_pip_alloc_card(__REGA0(struct BoardInfo *b),
		__REGD0(ULONG size), __REGD1(BOOL force), __REGD2(BOOL system),
		__REGD3(ULONG pitch), __REGA1(struct ModeInfo *mi),
		__REGD7(RGBFTYPE format)) {
	if (!zz_z2_pip_claimed && size && size == zz_z2_pip_size &&
	    size <= b->CardData[ZZ_CARD_DATA_PIP_SIZE] && FindTask(NULL) == zz_z2_pip_owner) {
		zz_z2_pip_claimed = TRUE;
		return zz_z2_pip_pool(b);
	}
	return zz_z2_pip_alloc(b, size, force, system, pitch, mi, format);
}

static BOOL zz_z2_pip_free_card(__REGA0(struct BoardInfo *b), __REGA1(APTR pixels));

static inline uint32_t zz_z2_template_offset(struct BoardInfo *b) {
	return zz_z2_layout_active(b) ?
		(uint32_t)b->CardData[ZZ_CARD_DATA_TEMPLATE_OFFSET] :
		(uint32_t)b->MemorySize;
}

static inline BOOL zz_z2_template_fits(uint32_t bytes) {
	return bytes <= ZZ_Z2_TEMPLATE_SIZE;
}

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static const uint16_t rtg_to_mnt[] = {
	MNTVA_COLOR_8BIT,		// 0x00 -- None
	MNTVA_COLOR_8BIT,		// 0x01 -- 8BPP CLUT
	MNTVA_COLOR_NO_USE,		// 0x02 -- 24BPP RGB
	MNTVA_COLOR_NO_USE,		// 0x03 -- 24BPP BGR
	MNTVA_COLOR_NO_USE,		// 0x04 -- 16BPP R5G6B5PC
	MNTVA_COLOR_NO_USE,		// 0x05 -- 15BPP R5G5B5PC
	MNTVA_COLOR_NO_USE,		// 0x06 -- 32BPP ARGB
	MNTVA_COLOR_NO_USE,		// 0x07 -- 32BPP ABGR
	MNTVA_COLOR_NO_USE,		// 0x08 -- 32BPP RGBA
	MNTVA_COLOR_32BIT,		// 0x09 -- 32BPP BGRA
	MNTVA_COLOR_16BIT565,	// 0x0A -- 16BPP R5G6B5
	MNTVA_COLOR_15BIT,		// 0x0B -- 15BPP R5G5B5
	MNTVA_COLOR_NO_USE,		// 0x0C -- 16BPP B5G6R5PC
	MNTVA_COLOR_NO_USE,		// 0x0D -- 15BPP B5G5R5PC
	MNTVA_COLOR_NO_USE,		// 0x0E -- YUV 4:2:2
	MNTVA_COLOR_NO_USE,		// 0x0F -- YUV 4:1:1
	MNTVA_COLOR_NO_USE,		// 0x10 -- YUV 4:1:1PC
	MNTVA_COLOR_NO_USE,		// 0x11 -- YUV 4:2:2 (Duplicate for some reason)
	MNTVA_COLOR_NO_USE,		// 0x12 -- YUV 4:2:2PC
	MNTVA_COLOR_NO_USE,		// 0x13 -- YUV 4:2:2 Planar
	MNTVA_COLOR_NO_USE,		// 0x14 -- YUV 4:2:2PC Planar
};

static inline uint16_t mnt_colormode(UWORD format) {
	if (format < ARRAY_SIZE(rtg_to_mnt))
		return rtg_to_mnt[format];

	return MNTVA_COLOR_NO_USE;
}

static inline uint16_t panning_colormode(uint16_t colormode) {
	return (colormode == MNTVA_COLOR_15BIT) ? MNTVA_COLOR_16BIT565 : colormode;
}

static inline UBYTE direct_color_mask(uint16_t colormode, UBYTE mask) {
	return (colormode == MNTVA_COLOR_32BIT) ? 0xFF : mask;
}

static inline BOOL supported_rgb_format(RGBFTYPE format) {
	if (format >= 32)
		return FALSE;

	return (ZZ_SUPPORTED_RGB_FORMATS & (1UL << format)) != 0;
}

static BOOL env_flag_exists(struct DOSBase *DOSBase, const char *name) {
	BPTR f = Open((APTR)name, MODE_OLDFILE);
	if (f) {
		Close(f);
		return TRUE;
	}

	return FALSE;
}

static LONG tooltype_vcap_mode(char **tool_types, LONG current) {
	const char *value = tooltype_value_renamed(tool_types,
		ZZ_TT_800, ZZ_TT_800_OLD);
	if (value)
		current = value_is_false(value) ? ZZ_VMODE_720x576 : ZZ_VMODE_800x600;

	value = tooltype_value(tool_types, "VCAP");
	if (!value)
		return current;

	if (string_equal_ci(value, "800x600") ||
		string_equal_ci(value, "60") ||
		string_equal_ci(value, "60HZ") ||
		value_is_true(value)) {
		return ZZ_VMODE_800x600;
	}
	if (string_equal_ci(value, "CENTERED") ||
		string_equal_ci(value, "1080P") ||
		string_equal_ci(value, "CENTERED_1080P_60"))
		return ZZ_VMODE_CENTERED_1080P_60;
	if (string_equal_ci(value, "CENTERED_1080P_50"))
		return ZZ_VMODE_CENTERED_1080P_50;
	if (string_equal_ci(value, "CENTERED_1080P_MATCH"))
		return ZZ_VMODE_CENTERED_1080P_MATCH;

	if (string_equal_ci(value, "720x576") ||
		string_equal_ci(value, "50") ||
		string_equal_ci(value, "50HZ") ||
		value_is_false(value)) {
		return ZZ_VMODE_720x576;
	}

	return current;
}

static LONG tooltype_nonstandard_vsync(char **tool_types, LONG current) {
	const char *value = tooltype_value(tool_types, "ZZ9000-NS-VSYNC");
	if (value)
		current = value_is_false(value) ? 0 : 1;

	value = tooltype_value_renamed(tool_types, ZZ_TT_NTSC, ZZ_TT_NTSC_OLD);
	if (value)
		current = value_is_false(value) ? 0 : 2;

	value = tooltype_value(tool_types, "NSVSYNC");
	if (!value)
		return current;

	if (string_equal_ci(value, "NTSC"))
		return 2;
	if (string_equal_ci(value, "PAL") || value_is_true(value))
		return 1;
	if (value_is_false(value))
		return 0;

	return current;
}

static inline void zzwrite16(volatile uint16_t* reg, uint16_t value);
static inline void selectCardFeature(MNTZZ9KRegs* registers, UWORD feature);

static struct ConfigDev *find_unconfigured_configdev(struct ExpansionBase *ExpansionBase, UWORD manufacturer, UBYTE product) {
	struct ConfigDev *cd = NULL;

	while ((cd = (struct ConfigDev *)FindConfigDev(cd, manufacturer, product))) {
		if ((cd->cd_Flags & CDF_CONFIGME) && cd != reserved_cd)
			return cd;
	}

	return NULL;
}

static void apply_vcap_settings(MNTZZ9KRegs *regs, LONG mode) {
	if (mode == ZZ_VMODE_CENTERED_1080P_MATCH) {
		KPrintF("ZZ9000.card: centered 1280x1024, source-synced to the Amiga.\n");
		regs->videocap_vmode = ZZ_VMODE_CENTERED_1080P_MATCH;
	} else if (mode == ZZ_VMODE_CENTERED_1080P_50) {
		KPrintF("ZZ9000.card: centered 1280x1024 in 1080p50 mode.\n");
		regs->videocap_vmode = ZZ_VMODE_CENTERED_1080P_50;
	} else if (mode == ZZ_VMODE_CENTERED_1080P_60) {
		KPrintF("ZZ9000.card: centered 1280x1024 in 1080p60 mode.\n");
		regs->videocap_vmode = ZZ_VMODE_CENTERED_1080P_60;
	} else if (mode == ZZ_VMODE_800x600) {
		KPrintF("ZZ9000.card: 800x600 60hz scandoubler mode.\n");
		regs->videocap_vmode = ZZ_VMODE_800x600;
	} else {
		KPrintF("ZZ9000.card: 720x576 50hz scandoubler mode.\n");
		regs->videocap_vmode = ZZ_VMODE_720x576;
	}
}

static void apply_nonstandard_vsync_settings(MNTZZ9KRegs *regs, LONG nonstandard_vsync_mode) {
	selectCardFeature(regs, CARD_FEATURE_NONSTANDARD_VSYNC);
	zzwrite16(&regs->set_feature_status, (UWORD)nonstandard_vsync_mode);
}

static void apply_card_settings(struct BoardInfo *b, char **tool_types) {
	if (!b || !b->RegisterBase)
		return;

	MNTZZ9KRegs *regs = (MNTZZ9KRegs *)b->RegisterBase;

	b->CardData[ZZ_CARD_DATA_VCAP_MODE] = zz_vcap_mode_sanitize(
		(UWORD)tooltype_vcap_mode(tool_types,
			(LONG)b->CardData[ZZ_CARD_DATA_VCAP_MODE]),
		(UWORD)b->CardData[ZZ_CARD_DATA_FW_CAPABILITIES]);
	/* Any explicit legacy sync tooltype selects the legacy full/native
	 * identity; the firmware's runtime sync setter intentionally clears
	 * centered mode. */
	if (zz_vcap_mode_is_centered(
			(UWORD)b->CardData[ZZ_CARD_DATA_VCAP_MODE]) &&
		(tooltype_value(tool_types, "ZZ9000-NS-VSYNC") ||
		 tooltype_value_renamed(tool_types, ZZ_TT_NTSC, ZZ_TT_NTSC_OLD) ||
		 tooltype_value(tool_types, "NSVSYNC")))
		b->CardData[ZZ_CARD_DATA_VCAP_MODE] = ZZ_VMODE_800x600;
	b->CardData[ZZ_CARD_DATA_NSVSYNC] = tooltype_nonstandard_vsync(
		tool_types, (LONG)b->CardData[ZZ_CARD_DATA_NSVSYNC]);

	apply_vcap_settings(regs, (LONG)b->CardData[ZZ_CARD_DATA_VCAP_MODE]);
	if (!zz_vcap_mode_is_centered(
			(UWORD)b->CardData[ZZ_CARD_DATA_VCAP_MODE]))
		apply_nonstandard_vsync_settings(regs,
			(LONG)b->CardData[ZZ_CARD_DATA_NSVSYNC]);
}

static inline UWORD abs_word(WORD value) {
	return (value < 0) ? (UWORD)(-((LONG)value)) : (UWORD)value;
}

static inline UWORD line_length(const struct Line *line) {
	if (line->Length)
		return line->Length;

	UWORD dx = abs_word(line->dX);
	UWORD dy = abs_word(line->dY);
	return (dx >= dy) ? dx : dy;
}

static inline uint16_t planar_line_bytes(SHORT x, SHORT w) {
	return ((((UWORD)x) & 0x07) + (UWORD)w + 7) >> 3;
}

/* Upload the planes a planar blit needs, output_plane_size bytes apart.
 * Returns layer_mask without the planes that don't exist. */
static uint16_t stage_planes(struct BoardInfo *b, const struct BitMap *bm, uint8_t *dest, SHORT x, SHORT y,
	UWORD line_bytes, UWORD pitch, SHORT h, uint32_t output_plane_size, uint16_t layer_mask)
{
	uint8_t cur_plane = 0x01;

	for (int16_t i = 0; i < bm->Depth; i++) {
		if ((uint32_t)bm->Planes[i] == 0xFFFFFFFF)
			memset(dest, 0xFF, output_plane_size);
		else if (bm->Planes[i] != NULL) {
			zz_wait_before_reading(b, bm->Planes[i]);
			zz_stage_rows(dest, (uint8_t *)bm->Planes[i] + (y * bm->BytesPerRow) + (x >> 3),
				line_bytes, bm->BytesPerRow, pitch, h);
		} else
			layer_mask &= (cur_plane ^ 0xFF);
		cur_plane <<= 1;
		dest += output_plane_size;
	}
	return layer_mask;
}

static inline void zzwrite16(volatile uint16_t* reg, uint16_t value) {
	*reg = value;
}

static inline void zzwrite32(volatile uint16_t* reg, uint32_t value) {
	uint16_t *v = (uint16_t *)&value;
	reg[0] = v[0];
	reg[1] = v[1];
}

_Static_assert(offsetof(struct GFXData, x) % 4 == 0 &&
	offsetof(struct GFXData, y) % 4 == 0 &&
	offsetof(struct GFXData, user) % 4 == 0 &&
	offsetof(struct GFXData, pitch) % 4 == 0,
	"Z3 descriptor pairs must be longword-aligned");
_Static_assert(OP_DRAWLINE == 1 && OP_FILLRECT == 2 && OP_COPYRECT == 3 &&
	OP_COPYRECT_NOMASK == 4 && OP_INVERTRECT == 9,
	"Z3 batch tag opcode assignments");
_Static_assert(MNTVA_COLOR_8BIT == 0 && MNTVA_COLOR_16BIT565 == 1 &&
	MNTVA_COLOR_32BIT == 2 && MNTVA_COLOR_15BIT == 3,
	"Z3 batch tag colour mode assignments");
_Static_assert(ZZ_BLITTER_BATCH_RING >= sizeof(struct GFXData) &&
	ZZ_BLITTER_BATCH_RING +
		ZZ_BLITTER_BATCH_SLOTS * sizeof(struct ZZBlitterSlot) <=
		Z3_COLOURS_ADDR - Z3_GFXDATA_ADDR,
	"the ring lies between the descriptor and the staging area");

static inline void writeGfxDataRect(volatile struct GFXData *data,
	WORD x, WORD y, WORD w, WORD h) {
	blitter_write_descriptor_pair(data->x, x, w);
	blitter_write_descriptor_pair(data->y, y, h);
}

static inline void gfxdata_byte_cache_reset(void) {
	gfxdata_byte_cache.owner = NULL;
	gfxdata_byte_cache.valid = 0;
}

static inline void writeGfxDataByte(volatile struct GFXData *gfxdata,
	volatile uint8 *field, uint8 slot, uint8 value) {
	uint8 bit = (uint8)(1U << slot);

	if (gfxdata_byte_cache.owner != gfxdata) {
		gfxdata_byte_cache.owner = gfxdata;
		gfxdata_byte_cache.valid = 0;
	}

	if (!(gfxdata_byte_cache.valid & bit) ||
		gfxdata_byte_cache.value[slot] != value) {
		*field = value;
		gfxdata_byte_cache.value[slot] = value;
		gfxdata_byte_cache.valid |= bit;
	}
}

/* u8_user[2] is firmware-owned by codec operations and u8_user[3] doubles
 * as DrawLine padding and the ALLOC clear flag. Keep those writes direct. */
static inline void writeGfxDataU8(volatile struct GFXData *gfxdata,
	uint8 index, uint8 value) {
	writeGfxDataByte(gfxdata, &gfxdata->u8_user[index], index, value);
}

static inline void writeGfxDataMask(volatile struct GFXData *gfxdata,
	uint8 value) {
	writeGfxDataByte(gfxdata, &gfxdata->mask, GFXDATA_BYTE_MASK, value);
}

static inline void writeGfxDataMinterm(volatile struct GFXData *gfxdata,
	uint8 value) {
	writeGfxDataByte(gfxdata, &gfxdata->minterm, GFXDATA_BYTE_MINTERM, value);
}

/* Destination of an operation sent through the mailbox. The ARM may byte-swap
 * it in place and other operations share it, so it is written every time. */
static inline volatile struct GFXData *zz_blit_descriptor(struct BoardInfo *b,
	const struct RenderInfo *dst, const struct RenderInfo *src) {
	volatile struct GFXData *desc = zz_gfxdata(b);
	uint16_t pitch = dst->BytesPerRow >> 2;

	_Static_assert(GFXDATA_DST == 0 && GFXDATA_SRC == 1, "Z3 pitch pair order");
	if (src)
		blitter_write_descriptor_pair(desc->pitch, pitch, src->BytesPerRow >> 2);
	else
		desc->pitch[GFXDATA_DST] = pitch;
	desc->offset[GFXDATA_DST] = (uint32_t)dst->Memory - (uint32_t)b->MemoryBase;
	return desc;
}

/* The same for the next ring slot. Returns the tag bits of what was written. */
static inline uint32_t zz_batch_target(struct BoardInfo *b,
	const struct RenderInfo *dst, const struct RenderInfo *src) {
	return zz_blitter_batch_target(&zz_blit_batch,
		(uint32_t)dst->Memory - (uint32_t)b->MemoryBase,
		dst->BytesPerRow >> 2, src ? src->BytesPerRow >> 2 : 0);
}

/* Submit a mailbox operation the firmware may draw after the acknowledge.
 * operand is the minterm of OP_COPYRECT_NOMASK and the mask of the others. */
static inline void zz_submit_blit(struct BoardInfo *b, uint8 op,
	uint16_t colormode, uint8 operand) {
	volatile struct GFXData *data = zz_gfxdata(b);

	writeGfxDataU8(data, GFXDATA_U8_COLORMODE, (uint8_t)colormode);
	if (op == OP_COPYRECT_NOMASK)
		writeGfxDataMinterm(data, operand);
	else
		writeGfxDataMask(data, operand);
	zz_blitter_async_submit(&zz_blit_queue,
		(b->CardFlags & CARDFLAG_ASYNC_BLIT) != 0,
		&((MNTZZ9KRegs *)b->RegisterBase)->blitter_dma_op, op);
}

/* Zorro II register writes are slow, so these helpers skip a value the card
 * already holds. The card keeps its registers over an Amiga reset, so a
 * register is known only after this driver has written it: InitCard resets the
 * cache, and a write to another board drops every entry. */
static inline void writeBlitterSrcOffset(MNTZZ9KRegs* registers, ULONG offset) {
	if (blitter_cache_write32_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_SRC_OFFSET, &blitter_register_cache.src_offset, offset)) {
		zzwrite32(&registers->blitter_src_hi, offset);
	}
}

static inline void writeBlitterDstOffset(MNTZZ9KRegs* registers, ULONG offset) {
	if (blitter_cache_write32_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_DST_OFFSET, &blitter_register_cache.dst_offset, offset)) {
		zzwrite32(&registers->blitter_dst_hi, offset);
	}
}

static inline void writeBlitterRGB(MNTZZ9KRegs* registers, ULONG color) {
	if (blitter_cache_write32_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_RGB, &blitter_register_cache.rgb, color)) {
		zzwrite32(&registers->blitter_rgb_hi, color);
	}
}

static inline void writeBlitterSrcPitch(MNTZZ9KRegs* registers, UWORD srcpitch) {
	if (blitter_cache_src_pitch_write_needed(&blitter_register_cache,
			registers, srcpitch)) {
		zzwrite16(&registers->blitter_src_pitch, srcpitch);
	}
}

static inline void writeBlitterRGB2(MNTZZ9KRegs* registers, ULONG color) {
	if (blitter_cache_write32_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_RGB2, &blitter_register_cache.rgb2, color)) {
		zzwrite32(&registers->blitter_rgb2_hi, color);
	}
}

static inline void writeBlitterUser1(MNTZZ9KRegs* registers, UWORD value) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_USER1, &blitter_register_cache.user1, value)) {
		zzwrite16(&registers->blitter_user1, value);
	}
}

/* USER1 doubles as the selector for set_feature_status. Feature commands must
 * always reach the card, then leave USER1 invalid in the blitter cache because
 * the selector is not a reusable blitter operand. */
static inline void selectCardFeature(MNTZZ9KRegs* registers, UWORD feature) {
	zzwrite16(&registers->blitter_user1, feature);
	blitter_cache_invalidate(&blitter_register_cache, registers,
		BLITTER_CACHE_USER1);
}

static inline void writeBlitterUser2(MNTZZ9KRegs* registers, UWORD value) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_USER2, &blitter_register_cache.user2, value)) {
		zzwrite16(&registers->blitter_user2, value);
	}
}

/* The line work-variable seed changes almost every line, so caching it would
 * never hit; write it through directly. */
static inline void writeBlitterUser3(MNTZZ9KRegs* registers, UWORD value) {
	zzwrite16(&registers->blitter_user3, value);
}

static inline void writeBlitterDstPitch(MNTZZ9KRegs* registers, UWORD dstpitch) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_DST_PITCH, &blitter_register_cache.dst_pitch, dstpitch)) {
		zzwrite16(&registers->blitter_row_pitch, dstpitch);
	}
}

static inline void writeBlitterColorMode(MNTZZ9KRegs* registers, UWORD colormode) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_COLORMODE, &blitter_register_cache.colormode, colormode)) {
		zzwrite16(&registers->blitter_colormode, colormode);
	}
}

static inline void writeBlitterX1(MNTZZ9KRegs* registers, UWORD x) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_X1, &blitter_register_cache.x1, x)) {
		zzwrite16(&registers->blitter_x1, x);
	}
}

static inline void writeBlitterY1(MNTZZ9KRegs* registers, UWORD y) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_Y1, &blitter_register_cache.y1, y)) {
		zzwrite16(&registers->blitter_y1, y);
	}
}

static inline void writeBlitterX2(MNTZZ9KRegs* registers, UWORD x) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_X2, &blitter_register_cache.x2, x)) {
		zzwrite16(&registers->blitter_x2, x);
	}
}

static inline void writeBlitterY2(MNTZZ9KRegs* registers, UWORD y) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_Y2, &blitter_register_cache.y2, y)) {
		zzwrite16(&registers->blitter_y2, y);
	}
}

static inline void writeBlitterX3(MNTZZ9KRegs* registers, UWORD x) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_X3, &blitter_register_cache.x3, x)) {
		zzwrite16(&registers->blitter_x3, x);
	}
}

static inline void writeBlitterY3(MNTZZ9KRegs* registers, UWORD y) {
	if (blitter_cache_write16_needed(&blitter_register_cache, registers,
			BLITTER_CACHE_Y3, &blitter_register_cache.y3, y)) {
		zzwrite16(&registers->blitter_y3, y);
	}
}

#define ZZWRITE16(a, b) *a = b;

#define ZZWRITE32(b, c) \
	zzwrite16(b##_hi, ((uint16_t *)&c)[0]); \
	zzwrite16(b##_lo, ((uint16_t *)&c)[1]);

// useful for debugging
void waitclick() {
#define CIAAPRA ((volatile uint8_t*)0xbfe001)
	// bfe001 http://amigadev.elowar.com/read/ADCD_2.1/Hardware_Manual_guide/node012E.html
	while (!(*CIAAPRA & (1<<6))) {
		// wait for left mouse button pressed
	}
	while ((*CIAAPRA & (1<<6))) {
		// wait for left mouse button released
	}
}

__saveds struct GFXBase* __attribute__((used)) InitLib(__REGA6(struct ExecBase *sysbase),
														 __REGA0(BPTR seglist),
														 __REGD0(struct GFXBase *exb))
{
	_gfxbase = exb;
	_gfxbase->libNode.lib_Node.ln_Name = device_name;
	_gfxbase->libNode.lib_Version = DEVICE_VERSION;
	_gfxbase->libNode.lib_Revision = DEVICE_REVISION;
	_gfxbase->libNode.lib_IdString = device_id_string;
	_gfxbase->Name = gfxname;
	SysBase = *(struct ExecBase **)4L;
	return _gfxbase;
}

__saveds struct GFXBase* __attribute__((used)) OpenLib(__REGA6(struct GFXBase *gfxbase))
{
	gfxbase->libNode.lib_OpenCnt++;
	gfxbase->libNode.lib_Flags &= ~LIBF_DELEXP;

	return gfxbase;
}

BPTR __saveds __attribute__((used)) CloseLib(__REGA6(struct GFXBase *gfxbase))
{
	gfxbase->libNode.lib_OpenCnt--;

	if (!gfxbase->libNode.lib_OpenCnt) {
		if (gfxbase->libNode.lib_Flags & LIBF_DELEXP) {
			return (ExpungeLib(gfxbase));
		}
	}
	return 0;
}

BPTR __saveds __attribute__((used)) ExpungeLib(__REGA6(struct GFXBase *exb))
{
	BPTR seglist;
	struct ExecBase *SysBase = *(struct ExecBase **)4L;

	if(!exb->libNode.lib_OpenCnt) {
		ULONG negsize, possize, fullsize;
		UBYTE *negptr = (UBYTE *)exb;

		seglist = exb->segList;

		if (beam_timer.tr_node.io_Device)
			CloseDevice((struct IORequest *)&beam_timer);
		Remove((struct Node *)exb);

		negsize	 = exb->libNode.lib_NegSize;
		possize	 = exb->libNode.lib_PosSize;
		fullsize = negsize + possize;
		negptr	-= negsize;

		FreeMem(negptr, fullsize);
		return(seglist);
	}

	exb->libNode.lib_Flags |= LIBF_DELEXP;
	return 0;
}

ULONG ExtFuncLib(void)
{
	return 0;
}

#define LOADLIB(a, b) if ((a = (struct a*)OpenLibrary((STRPTR)b,0L))==NULL) { \
		KPrintF((STRPTR)"ZZ9000.card: Failed to load %s.\n", b); \
		goto cleanup; \
	} \


int __attribute__((used)) FindCard(__REGA0(struct BoardInfo* b)) {
	struct ConfigDev* cd = NULL;
	struct ExpansionBase *ExpansionBase = NULL;
	struct DOSBase *DOSBase = NULL;
	struct IntuitionBase *IntuitionBase = NULL;
	struct ExecBase *SysBase = *(struct ExecBase **)4L;
	LONG zorro_version = 0;
	LONG fwrev_major = 0;
	LONG fwrev_minor = 0;
	LONG fwrev = 0;
	UWORD fw_caps = 0;
	uint32_t aperture_info = 0;
	enum ZZApertureNegotiation aperture_status = ZZ_APERTURE_LEGACY;
	struct ZZApertureLayout aperture_layout;
	int result = 0;
#ifdef DEBUG
	LONG hwrev = 0;
#endif

	LOADLIB(ExpansionBase, "expansion.library");
	LOADLIB(DOSBase, "dos.library");
	LOADLIB(IntuitionBase, "intuition.library");

	zorro_version = 0;
	b->CardFlags = 0;
	b->CardData[ZZ_CARD_DATA_GFXDATA] = 0;
	b->CardData[ZZ_CARD_DATA_VCAP_MODE] = ZZ_VMODE_800x600;
	b->CardData[ZZ_CARD_DATA_NSVSYNC] = 0;
	b->CardData[ZZ_CARD_DATA_MONITOR_SWITCH] = 1;
	b->CardData[ZZ_CARD_DATA_DISPLAY_ENABLED] = 1;
	b->CardData[ZZ_CARD_DATA_SECONDARY_PALETTE] = 0;
	b->CardData[ZZ_CARD_DATA_OFFSCREEN_BITMAPS] = 1;
	b->CardData[ZZ_CARD_DATA_VIDEO_OVERLAY] = 1;
	b->CardData[ZZ_CARD_DATA_APERTURE_INFO] = 0;
	b->CardData[ZZ_CARD_DATA_TEMPLATE_OFFSET] = 0;
	b->CardData[ZZ_CARD_DATA_PIP_OFFSET] = 0;
	b->CardData[ZZ_CARD_DATA_PIP_SIZE] = 0;
	b->CardData[ZZ_CARD_DATA_FW_CAPABILITIES] = 0;
	b->CardData[ZZ_CARD_DATA_GC_REJECTED] = 0;
	zz_overlay_hooks_enabled = FALSE;
	zz_z2_pip_owner = NULL;
	zz_z2_pip_claimed = FALSE;
	if ((cd = find_unconfigured_configdev(ExpansionBase, MNT_MANUFACTURER, ZZ9000_PRODUCT_Z3))) zorro_version = 3;
	else if ((cd = find_unconfigured_configdev(ExpansionBase, MNT_MANUFACTURER, ZZ9000_PRODUCT_Z2))) zorro_version = 2;

	// Find Z3 or Z2 model
	if (zorro_version>=2) {

		b->RegisterBase = (void *)(cd->cd_BoardAddr);
		b->MemoryBase = (uint8_t*)(cd->cd_BoardAddr)+0x10000;
		zz_card_window_store(&b->ChipData[ZZ_CHIP_DATA_CARD_WINDOW],
			(ULONG)cd->cd_BoardSize);
		fwrev = ((volatile uint16_t*)b->RegisterBase)[ZZ_REG_FW_VERSION/2];
		fw_caps = ((volatile uint16_t*)b->RegisterBase)[ZZ_REG_FW_CAPABILITIES/2];
		b->CardData[ZZ_CARD_DATA_FW_CAPABILITIES] = fw_caps;
		if (zorro_version == 2) {
			/* These are BOARD offsets.  RegisterBase is cd_BoardAddr, not
			 * the direct-register bank at +0x1000. Re-read a descriptor
			 * that fails validation before giving up: a marginal Z2 bus
			 * can glitch one halfword of the back-to-back pair (fixed in
			 * FPGA for v2.8.1; this also recovers deployed bitstreams).
			 * Fail closed on an unconfirmed descriptor too: a valid-
			 * looking but wrong generation must not be acknowledged. */
			int aperture_verified = 0;
			aperture_info = zz9000_read_z2_aperture_verified(
				(ULONG)b->RegisterBase, (uint32_t)cd->cd_BoardSize,
				&fw_caps, &aperture_verified, NULL);
			/* Store the capability view the verification actually
			 * used, so downstream feature gates match the negotiated
			 * layout decision. */
			b->CardData[ZZ_CARD_DATA_FW_CAPABILITIES] = fw_caps;
			aperture_status = zz_z2_aperture_negotiate(aperture_info,
				(uint32_t)cd->cd_BoardSize, fw_caps, &aperture_layout);
			if (!aperture_verified ||
				aperture_status == ZZ_APERTURE_INVALID) {
				KPrintF("ZZ9000.card: %s Z2 aperture descriptor %08lx for %08lx-byte window\n",
					aperture_verified ? "invalid" : "unconfirmed",
					(ULONG)aperture_info, (ULONG)cd->cd_BoardSize);
				goto cleanup;
			}
			if (aperture_status == ZZ_APERTURE_VALID) {
				b->MemorySize = aperture_layout.framebuffer.size;
				b->CardData[ZZ_CARD_DATA_APERTURE_INFO] = aperture_info;
				b->CardData[ZZ_CARD_DATA_TEMPLATE_OFFSET] =
					zz_aperture_memory_offset(aperture_layout.template_scratch.base);
				b->CardData[ZZ_CARD_DATA_PIP_OFFSET] = aperture_layout.pip.size ?
					zz_aperture_memory_offset(aperture_layout.pip.base) : 0;
				b->CardData[ZZ_CARD_DATA_PIP_SIZE] = aperture_layout.pip.size;
				b->CardData[ZZ_CARD_DATA_GFXDATA] =
					(ULONG)((uint8_t *)b->MemoryBase +
					b->CardData[ZZ_CARD_DATA_TEMPLATE_OFFSET]);
				memset((void *)b->CardData[ZZ_CARD_DATA_GFXDATA], 0,
					sizeof(struct GFXData));
			} else {
				/* Exact pre-handshake ownership: framebuffer, 64 KiB
				 * template, 64 KiB SDK host window, final 64 KiB audio. */
				b->MemorySize = cd->cd_BoardSize-0x40000;
			}
		} else {
			/*
			 * P96 manages MemorySize itself and never tells the
			 * firmware what it placed there, so P96-owned VRAM ends at
			 * the GFXData scratch where the firmware's host-visible
			 * heap begins (memory_layout.h). The GFXData address is the
			 * same on firmware before 2.9.0.
			 */
			b->MemorySize = ZZ_Z3_P96_MEMORY_SIZE;
			b->CardFlags |= CARDFLAG_ZORRO_3;
			volatile struct GFXData *gd = (struct GFXData*)(((uint32_t)b->MemoryBase) + (uint32_t)Z3_GFXDATA_ADDR);
			b->CardData[ZZ_CARD_DATA_GFXDATA] = (ULONG)gd;
			memset((void *)gd, 0x00, sizeof(struct GFXData));
			/* Announce the conditional-clear protocol: after this
			 * token the firmware honors u8_user[3] as a per-allocation
			 * no-clear flag (see ZZ_AllocBitMap). Older firmware
			 * ignores the write; the write is Z3-only because only
			 * Z3 issues ACC_OP_ALLOC_SURFACE. */
			zzwrite16((uint16_t *)((uint8_t *)b->RegisterBase +
				REG_ZZ_ALLOC_CLEAR_PROTOCOL),
				ZZ_REG_ZZ_ALLOC_CLEAR_TOKEN);
		}
		b->MemorySpaceBase = b->MemoryBase;
		b->MemorySpaceSize = b->MemorySize;
	#ifdef DEBUG
		hwrev = ((uint16_t*)b->RegisterBase)[0];
	#endif
		fwrev_major = fwrev >> 8;
		fwrev_minor = fwrev & 0xFF;

		KPrintF(device_id_string);
		KPrintF("ZZ9000.card: MNT ZZ9000 found. Zorro version %ld.\n", zorro_version);
#ifdef DEBUG
		KPrintF("ZZ9000.card: HW Revision: %ld.\n", hwrev);
#endif
		KPrintF("ZZ9000.card: FW Revision Major: %ld.\n", fwrev_major);
		KPrintF("ZZ9000.card: FW Revision Minor: %ld.\n", fwrev_minor);

		if (fwrev_major < REQUIRED_FW_VERSION_MAJOR ||
			(fwrev_major == REQUIRED_FW_VERSION_MAJOR && fwrev_minor < REQUIRED_FW_VERSION_MINOR)) {
			char *alert = "\x00\x14\x14ZZ9000.card " XSTR(DEVICE_VERSION) "." XSTR(DEVICE_REVISION)
				" needs firmware (BOOT.bin) 2.9.0 or newer.\x00\x00";
			DisplayAlert(RECOVERY_ALERT, (APTR)alert, 52);
			goto cleanup;
		}

		MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;
		UWORD cfg_present = 0;
		UWORD cfg_value;

		/* Match the network, audio and USB drivers on the shared line. */
		BOOL int2 = env_flag_exists(DOSBase, "ENV:ZZ9K_INT2") ||
			(zzcfg_query((ULONG)registers, ZZ_CFG_KEY_INT2, &cfg_present) && cfg_present);
		b->CardData[ZZ_CARD_DATA_VBLANK_LINE] = int2 ? INTB_PORTS : INTB_EXTER;
		b->CardData[ZZ_CARD_DATA_VBLANK_STATE] = ZZ_VBLANK_OFF;

		/* Precedence: ENV variable, then ZZ9000.CFG (firmware 2.3+;
		 * the query reports "absent" on older firmware), then the
		 * built-in default. Without this the unconditional re-apply
		 * below would clobber the config file's cold-boot values.
		 *
		 * The default with neither ENV nor config is now 800x600
		 * 60 Hz - the monitor-compatible choice, and what the
		 * firmware, ZZTop and a freshly generated ZZ9000.CFG all
		 * default to. Older ZZ9000.card versions forced 720x576
		 * 50 Hz here; PAL-capable setups select it explicitly with
		 * `videocap_mode = pal` (ZZTop Settings) or the tooltype. */
		if (env_flag_exists(DOSBase, "ENV:ZZ9000-VCAP-800x600")) {
			b->CardData[ZZ_CARD_DATA_VCAP_MODE] = ZZ_VMODE_800x600;
		} else {
			cfg_value = zzcfg_query((ULONG)b->RegisterBase,
				ZZ_CFG_KEY_VIDEOCAP_MODE, &cfg_present);
			b->CardData[ZZ_CARD_DATA_VCAP_MODE] = zz_vcap_mode_sanitize(
				cfg_present ? cfg_value : ZZ_VMODE_800x600, fw_caps);
		}

		if (env_flag_exists(DOSBase, "ENV:ZZ9000-NS-VSYNC")) {
			b->CardData[ZZ_CARD_DATA_VCAP_MODE] = ZZ_VMODE_800x600;
			b->CardData[ZZ_CARD_DATA_NSVSYNC] = 1;
		} else if (env_flag_exists(DOSBase, "ENV:ZZ9000-NS-VSYNC-NTSC")) {
			b->CardData[ZZ_CARD_DATA_VCAP_MODE] = ZZ_VMODE_800x600;
			b->CardData[ZZ_CARD_DATA_NSVSYNC] = 2;
		} else {
			cfg_value = zzcfg_query((ULONG)b->RegisterBase,
				ZZ_CFG_KEY_NS_VSYNC, &cfg_present);
			if (cfg_present && cfg_value <= 2)
				b->CardData[ZZ_CARD_DATA_NSVSYNC] = cfg_value;
		}

		if (env_flag_exists(DOSBase, "ENV:ZZ9000-NO-OFFSCREEN")) {
			b->CardData[ZZ_CARD_DATA_OFFSCREEN_BITMAPS] = 0;
		} else {
			cfg_value = zzcfg_query((ULONG)b->RegisterBase,
				ZZ_CFG_KEY_OFFSCREEN_BITMAPS, &cfg_present);
			if (cfg_present)
				b->CardData[ZZ_CARD_DATA_OFFSCREEN_BITMAPS] = (cfg_value != 0);
		}

		if (env_flag_exists(DOSBase, "ENV:ZZ9000-NO-ASYNCBLIT"))
			b->CardFlags |= CARDFLAG_NO_ASYNC_BLIT;

		if (env_flag_exists(DOSBase, "ENV:ZZ9000-NO-PIP")) {
			b->CardData[ZZ_CARD_DATA_VIDEO_OVERLAY] = 0;
		} else {
			cfg_value = zzcfg_query((ULONG)b->RegisterBase,
				ZZ_CFG_KEY_VIDEO_OVERLAY, &cfg_present);
			if (cfg_present)
				b->CardData[ZZ_CARD_DATA_VIDEO_OVERLAY] = (cfg_value != 0);
		}

		apply_vcap_settings(registers, (LONG)b->CardData[ZZ_CARD_DATA_VCAP_MODE]);
		if (!zz_vcap_mode_is_centered(
				(UWORD)b->CardData[ZZ_CARD_DATA_VCAP_MODE]))
			apply_nonstandard_vsync_settings(registers,
				(LONG)b->CardData[ZZ_CARD_DATA_NSVSYNC]);

		cd->cd_Flags &= ~CDF_CONFIGME;
		reserved_cd = cd;
		if (zorro_version == 2 && aperture_status == ZZ_APERTURE_VALID) {
			/* Acknowledge only after P96 ownership is reserved and all
			 * aperture-relative pointers have been installed. */
			((volatile UWORD *)b->RegisterBase)
				[ZZ_REG_Z2_APERTURE_INFO_LO / 2] =
					zz_z2_aperture_ack_token(aperture_info);
		}

		result = 1;
		goto cleanup;
	} else {
		KPrintF("ZZ9000.card: MNT ZZ9000 not found!\n");
	}

cleanup:
	if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
	if (DOSBase) CloseLibrary((struct Library *)DOSBase);
	if (ExpansionBase) CloseLibrary((struct Library *)ExpansionBase);

	return result;
}

/* Exec supplies is_Data in A1. Always leave Z set so simultaneous
 * Ethernet, audio, SDK, USB and other expansion interrupts get serviced. */
extern ULONG zz_vblank_isr(void);
__asm__("\t.even\n"
	"_zz_vblank_isr:\n"
	"\tjbsr\t_zz_vblank_server\n"
	"\tmoveq\t#0,d0\n"
	"\trts\n");

static void __attribute__((used)) zz_vblank_server(__REGA1(struct BoardInfo *b))
{
	MNTZZ9KRegs *regs = (MNTZZ9KRegs *)b->RegisterBase;

	if (zz_vblank_take(&b->CardData[ZZ_CARD_DATA_VBLANK_STATE], &regs->config))
		Cause(&b->SoftInterrupt);
}

static BOOL SetInterrupt(__REGA0(struct BoardInfo *b), __REGD0(BOOL enabled))
{
	MNTZZ9KRegs *regs = (MNTZZ9KRegs *)b->RegisterBase;
	ULONG line = b->CardData[ZZ_CARD_DATA_VBLANK_LINE];
	BOOL old;

	Disable();
	if (enabled && !(b->CardFlags & CARDFLAG_VBLANK_SERVER)) {
		AddIntServer(line, &b->HardInterrupt);
		b->CardFlags |= CARDFLAG_VBLANK_SERVER;
	}
	old = zz_vblank_request(&b->CardData[ZZ_CARD_DATA_VBLANK_STATE],
		&regs->config, enabled);
	if (!enabled && (b->CardFlags & CARDFLAG_VBLANK_SERVER)) {
		RemIntServer(line, &b->HardInterrupt);
		b->CardFlags &= ~CARDFLAG_VBLANK_SERVER;
	}
	Enable();
	return old;
}

#define gfxdata zz_gfxdata(b)

/* YUV420P sources: Zorro III and Picasso96 3.7 or newer. */
static BOOL zz_planar_pip_available(struct BoardInfo *b) {
	return (b->CardFlags & CARDFLAG_ZORRO_3) && zz_p96_alloc_bitmap &&
		zz_p96_free_bitmap;
}

/* A format this board takes as a PIP source. */
static BOOL zz_pip_source_format(struct BoardInfo *b, ULONG format) {
	return zz_overlay_hooks_enabled && zz_overlay_variant(format) >= 0 &&
		(format != ZZ_RGBFB_YUV420P || zz_planar_pip_available(b));
}

/* Picasso96 3.7 (rtg.library 44.163) brought the transparent blit hook and
 * the YUV420P format. Call under Forbid(). */
static BOOL zz_p96_is_3_7(void) {
	struct Library *rtg = (struct Library *)FindName(&SysBase->LibList,
		(CONST_STRPTR)"rtg.library");

	return rtg && (rtg->lib_Version > 44 ||
		(rtg->lib_Version == 44 && rtg->lib_Revision >= 163));
}

/* The hook's slot held WriteYUVRect before Picasso96 3.7, so it is only ours
 * when that version is running and the firmware has the blit. */
static BOOL zz_transparent_blit_available(struct BoardInfo *b) {
	volatile uint16_t *key = (volatile uint16_t *)((uint32_t)b->RegisterBase + REG_ZZ_CONFIG_KEY);
	BOOL available;

	if (!(b->CardFlags & CARDFLAG_ZORRO_3))
		return FALSE;
	Forbid();
	available = zz_p96_is_3_7();
	if (available) {
		/* Tools query other keys through the same register. */
		*key = ZZ_CONFIG_KEY_TRANSPARENT_BLIT;
		available = key[0] == ZZ_TRANSPARENT_BLIT_ABI && key[1] == 1;
	}
	Permit();
	return available;
}

int __attribute__((used)) InitCard(__REGA0(struct BoardInfo* b), __REGA1(char **tool_types)) {
	int i;

	b->CardBase = (struct CardBase *)_gfxbase;
	/* The card drives the FPGA itself and opens no .chip library. 68k
	 * Picasso96 answers P96BD_ChipName with the card's name while ChipBase
	 * is NULL, but AmigaOS 4 graphics.library reads ChipBase's library name
	 * without a NULL check (DSI when Ranger shows board information). Name
	 * this library as the chip driver, which keeps the 68k answer, and hold
	 * an open on it, as a card holds the .chip library it opens. */
	if (!b->ChipBase) {
		Forbid();
		_gfxbase->libNode.lib_OpenCnt++;
		Permit();
		b->ChipBase = (struct ChipBase *)_gfxbase;
	}
	b->ExecBase = SysBase;
	b->BoardName = "ZZ9000";
	b->BoardType = BT_MNT_ZZ9000;
	b->PaletteChipType = PCT_MNT_ZZ9000;
	b->GraphicsControllerType = GCT_MNT_ZZ9000;

	b->Flags |= BIF_GRANTDIRECTACCESS | BIF_HARDWARESPRITE | BIF_FLICKERFIXER | BIF_VGASCREENSPLIT | BIF_PALETTESWITCH | BIF_BLITTER | BIF_VIDEOCAPTURE;
	if (b->CardFlags & CARDFLAG_ZORRO_3)
		b->Flags |= BIF_CACHEMODECHANGE;

	b->MoniSwitch = (UWORD)b->CardData[ZZ_CARD_DATA_MONITOR_SWITCH];
	b->RGBFormats = ZZ_SUPPORTED_RGB_FORMATS;
	b->SoftSpriteFlags = 0;
	b->BitsPerCannon = 8;

	for(i = 0; i < MAXMODES; i++) {
		b->MaxHorValue[i] = 8192;
		b->MaxVerValue[i] = 8192;
		b->MaxHorResolution[i] = 8192;
		b->MaxVerResolution[i] = 8192;
		b->PixelClockCount[i] = 1;
	}

	b->MemoryClock = MEMORY_CLOCK_HZ;

	//b->AllocCardMem = (void *)NULL;
	//b->FreeCardMem = (void *)NULL;
	b->SetSwitch = (void *)SetSwitch;
	b->SetColorArray = (void *)SetColorArray;
	b->SetDAC = (void *)SetDAC;
	b->SetGC = (void *)SetGC;
	b->SetPanning = (void *)SetPanning;
	b->CalculateBytesPerRow = (void *)CalculateBytesPerRow;
	b->CalculateMemory = (void *)CalculateMemory;
	b->GetCompatibleFormats = (void *)GetCompatibleFormats;
	b->SetDisplay = (void *)SetDisplay;

	b->ResolvePixelClock = (void *)ResolvePixelClock;
	b->GetPixelClock = (void *)GetPixelClock;
	b->SetClock = (void *)SetClock;

	b->SetMemoryMode = (void *)SetMemoryMode;
	b->SetWriteMask = (void *)SetWriteMask;
	b->SetClearMask = (void *)SetClearMask;
	b->SetReadPlane = (void *)SetReadPlane;

	b->WaitVerticalSync = (void *)WaitVerticalSync;

	b->WaitBlitter = (void *)WaitBlitter;

	//b->ScrollPlanar = (void *)NULL;
	//b->UpdatePlanar = (void *)NULL;

	b->BlitPlanar2Chunky = (void *)BlitPlanar2Chunky;
	b->BlitPlanar2Direct = (void *)BlitPlanar2Direct;

	b->FillRect = (void *)FillRect;
	b->InvertRect = (void *)InvertRect;
	b->BlitRect = (void *)BlitRect;
	b->BlitTemplate = (void *)BlitTemplate;
	b->BlitPattern = (void *)BlitPattern;
	b->DrawLine = (void *)DrawLine;
	b->BlitRectNoMaskComplete = (void *)BlitRectNoMaskComplete;
	//b->EnableSoftSprite = (void *)NULL;

	//b->AllocCardMemAbs = (void *)NULL;
	b->SetSplitPosition = (void *)SetSplitPosition;
	//b->ReInitMemory = (void *)NULL;
	if (zz_transparent_blit_available(b))
		b->BlitRectTransparent = (void *)BlitRectTransparent;
	b->GetVSyncState = (void *)GetVSyncState;
	//b->GetVBeamPos = (void *)NULL;
	/* Older firmware ignores CARD_FEATURE_DPMS, so only advertise the P96
	 * callback when the formatter can actually gate HSync/VSync. */
	if (((volatile uint16_t*)b->RegisterBase)[0xC0/2] >= DPMS_MIN_FWREV)
		b->SetDPMSLevel = (void *)SetDPMSLevel;
	//b->ResetChip = (void *)NULL;
	/* General off-screen bitmaps remain Z3-only. Requires firmware 2.4+:
	 * its surface allocator actually
	 * frees, while older firmware bump-allocates with a no-op free and
	 * would leak VRAM on every bitmap free. Kill switch on capable
	 * firmware: ENV:ZZ9000-NO-OFFSCREEN, the ZZ9000.CFG
	 * offscreen_bitmaps key (both read in FindCard), or the
	 * OFFSCREEN tooltype, which wins over both. */
	{
		UWORD fwrev = ((volatile uint16_t*)b->RegisterBase)[0xC0/2];
		BOOL offscreen = (BOOL)b->CardData[ZZ_CARD_DATA_OFFSCREEN_BITMAPS];
		const char *value = tooltype_value_renamed(tool_types,
			ZZ_TT_OFFSCREEN, ZZ_TT_OFFSCREEN_OLD);
		if (value)
			offscreen = !value_is_false(value);
		Forbid();
		if (!zz_p96_alloc_bitmap && zz_p96_is_3_7()) {
			zz_p96_alloc_bitmap = b->AllocBitMap;
			zz_p96_free_bitmap = b->FreeBitMap;
		}
		Permit();
		if (offscreen && fwrev >= OFFSCREEN_BITMAPS_MIN_FWREV &&
				(b->CardFlags & CARDFLAG_ZORRO_3)) {
			b->AllocBitMap = (void *)ZZ_AllocBitMap;
			b->FreeBitMap = (void *)ZZ_FreeBitMap;
			b->GetBitMapAttr = (void *)ZZ_GetBitMapAttr;
		}
	}

	b->SetSprite = (void *)SetSprite;
	b->SetSpritePosition = (void *)SetSpritePosition;
	b->SetSpriteImage = (void *)SetSpriteImage;
	b->SetSpriteColor = (void *)SetSpriteColor;

	/* P96 video window (PIP): needs the firmware compositor and either
	 * Z3 off-screen allocation or the negotiated Z2 pool. The VIDEOPIP
	 * tooltype overrides the settings read in FindCard. */
	{
		UWORD fwrev = ((volatile uint16_t*)b->RegisterBase)[0xC0/2];
		BOOL pip = (BOOL)b->CardData[ZZ_CARD_DATA_VIDEO_OVERLAY];
		const char *value = tooltype_value(tool_types, "VIDEOPIP");
		if (value)
			pip = !value_is_false(value);
		BOOL z3_ready = (b->CardFlags & CARDFLAG_ZORRO_3) && b->AllocBitMap;
		BOOL z2_ready = zz_z2_layout_active(b) && zz_gfxdata(b) &&
			b->CardData[ZZ_CARD_DATA_PIP_SIZE] != 0 &&
			b->AllocCardMem && b->FreeCardMem && b->AllocBitMap && b->FreeBitMap;
		if (pip && fwrev >= VIDEO_OVERLAY_MIN_FWREV &&
				(z3_ready || z2_ready)) {
			if (z2_ready) {
				zz_z2_pip_free = b->FreeCardMem;
				b->FreeCardMem = zz_z2_pip_free_card;
			}
			b->Flags |= BIF_VIDEOWINDOW;
			b->GetFeatureAttrs = (void *)ZZ_GetFeatureAttrs;
			b->CreateFeature = (void *)ZZ_CreateFeature;
			b->SetFeatureAttrs = (void *)ZZ_SetFeatureAttrs;
			b->DeleteFeature = (void *)ZZ_DeleteFeature;
			zz_overlay_hooks_enabled = TRUE;
		}
	}

	const char *beamsync = tooltype_value(tool_types, "ZZ9000-BEAMSYNC");
	b->CardFlags &= ~(CARDFLAG_BEAMSYNC | CARDFLAG_BURST_SCROLL);
	if (beamsync && value_is_true(beamsync) && (b->CardFlags & CARDFLAG_ZORRO_3)) {
		b->CardFlags |= CARDFLAG_BEAMSYNC;
		Forbid();
		if (zzcfg_burst_scroll((ULONG)b->RegisterBase))
			b->CardFlags |= CARDFLAG_BURST_SCROLL;
		Permit();
		if (!beam_timer.tr_node.io_Device && OpenDevice((CONST_STRPTR)TIMERNAME,
		    UNIT_MICROHZ, (struct IORequest *)&beam_timer, 0))
			beam_timer.tr_node.io_Device = NULL;
	}

	/* The physical interrupt jumper can't be detected in software. */
	const char *vblank = tooltype_value(tool_types, "ZZ9000-VBLANK");
	if (vblank && value_is_true(vblank)) {
		b->HardInterrupt.is_Data = b;
		b->HardInterrupt.is_Code = (void *)zz_vblank_isr;
		b->SetInterrupt = SetInterrupt;
		b->Flags |= BIF_VBLANKINTERRUPT;
	}

	apply_card_settings(b, tool_types);

	/* Only one Zorro III board can own the shared wait counters and ring.
	 * The firmware starts with both features off after an Amiga reset. */
	b->CardFlags &= ~(CARDFLAG_ASYNC_BLIT | CARDFLAG_BATCH_BLIT);
	if ((b->CardFlags & CARDFLAG_ZORRO_3) &&
	    (!zz_async_board || zz_async_board == b) &&
	    zz_blitter_async_wanted(tool_types,
			(b->CardFlags & CARDFLAG_NO_ASYNC_BLIT) != 0)) {
		UBYTE *reg = (UBYTE *)b->RegisterBase + REG_ZZ_BLITTER_ASYNC;

		zzwrite16((volatile uint16_t *)reg, 1);
		if (zz_blitter_async_confirmed(*(volatile uint32_t *)reg)) {
			b->CardFlags |= CARDFLAG_ASYNC_BLIT;
			zz_async_board = b;
			if (zz_blitter_batch_enable(&zz_blit_batch,
					(volatile uint16_t *)((UBYTE *)b->RegisterBase +
						REG_ZZ_BLITTER_BATCH),
					(volatile UBYTE *)zz_gfxdata(b) + ZZ_BLITTER_BATCH_RING))
				b->CardFlags |= CARDFLAG_BATCH_BLIT;
		}
	}

	blitter_cache_reset(&blitter_register_cache);
	gfxdata_byte_cache_reset();
	staged_colours.card = NULL;

	return 1;
}

// None of these five really have to do anything.
void SetDAC (__REGA0(struct BoardInfo *b), __REGD7(RGBFTYPE format)) { }
void WaitBlitter (__REGA0(struct BoardInfo *b)) {
	// NOP makes the 68040 and 68060 finish buffered writes before P96 touches
	// card memory. Without drawing after the acknowledge the card ends the bus
	// cycle of a command write only once the command is done, so there is
	// nothing to poll. With it, the read returns once the queue is drawn.
	__asm__ volatile ("nop" : : : "memory");
	if (b->CardFlags & CARDFLAG_ASYNC_BLIT)
		zz_blitter_async_wait(&zz_blit_queue,
			(volatile uint32_t *)((UBYTE *)b->RegisterBase +
				REG_ZZ_BLITTER_ASYNC));
}
void SetClock (__REGA0(struct BoardInfo *b)) { }
void SetMemoryMode (__REGA0(struct BoardInfo *b), __REGD7(RGBFTYPE format)) { }
void SetWriteMask (__REGA0(struct BoardInfo *b), __REGD0(UBYTE mask)) { }
void SetClearMask (__REGA0(struct BoardInfo *b), __REGD0(UBYTE mask)) { }
void SetReadPlane (__REGA0(struct BoardInfo *b), __REGD0(UBYTE plane)) { }

// Optional dummy read for tricking the 68k cache on processors with occasional garbage output on screen
#ifdef DUMMY_CACHE_READ
	#define dmy_cache memcpy(dummies, (uint32_t *)(uint32_t)0x7F00000, 4);
#else
	#define dmy_cache
#endif

static void zz_p96_mode_of(const struct ModeInfo *mode_info,
	uint32_t pixel_clock, struct zz_p96_mode *p96) {
	p96->width = mode_info->Width;
	p96->height = mode_info->Height;
	p96->hor_total = mode_info->HorTotal;
	p96->hor_sync_start = mode_info->HorSyncStart;
	p96->hor_sync_size = mode_info->HorSyncSize;
	p96->ver_total = mode_info->VerTotal;
	p96->ver_sync_start = mode_info->VerSyncStart;
	p96->ver_sync_size = mode_info->VerSyncSize;
	p96->flags = mode_info->Flags;
	p96->pixel_clock = pixel_clock;
}

static uint16_t zz_firmware_capabilities(struct BoardInfo *b) {
	return (uint16_t)b->CardData[ZZ_CARD_DATA_FW_CAPABILITIES];
}

static void zz_custom_reg_write(void *context, uint16_t offset, uint16_t value) {
	zzwrite16((volatile uint16_t *)((uint32_t)context + offset), value);
}

static uint16_t zz_custom_reg_status(void *context) {
	return zz9000_read_reg16((ULONG)context, ZZ_CUSTOM_REG_COMMIT);
}

static inline void sanitize_mode_flags(struct ModeInfo *mode_info) {
	mode_info->Flags &= (UBYTE)~(GMF_INTERLACE | GMF_DOUBLECLOCK);
}

void SetGC(__REGA0(struct BoardInfo *b), __REGA1(struct ModeInfo *mode_info), __REGD0(BOOL border)) {
	uint16_t colormode;
	struct zz_p96_mode p96;
	struct zz_modeline_plan plan;

	if (!b)
		return;
	b->CardData[ZZ_CARD_DATA_GC_REJECTED] = 1;
	if (!mode_info)
		return;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (mode_info->Width < 320 || mode_info->Height < 200)
		return;

	colormode = mnt_colormode(b->RGBFormat);
	if (colormode == MNTVA_COLOR_NO_USE)
		return;

	zz_p96_mode_of(mode_info, mode_info->PixelClock, &p96);
	if (!zz_p96_plan_modeline(&p96, zz_firmware_capabilities(b), &plan)) {
		/* Refused mode: keep the accepted ModeInfo pointer, Border and
		 * scanout untouched, and arm the SetPanning guard so a
		 * following panning call cannot apply this layout. */
		KPrintF("ZZ9000.card: refused mode %ldx%ld.\n",
			(LONG)mode_info->Width, (LONG)mode_info->Height);
		return;
	}

	if (plan.action == ZZ_MODELINE_CUSTOM) {
		if (!zz_custom_stage_and_commit(&plan.custom, (uint8_t)colormode,
				zz_custom_reg_write, (void *)registers,
				zz_custom_reg_status)) {
			KPrintF("ZZ9000.card: firmware refused custom mode %ldx%ld.\n",
				(LONG)mode_info->Width, (LONG)mode_info->Height);
			return;
		}
	} else {
		/* Fixed preset (exact packaged timing on new firmware, plain
		 * dimension selection on older firmware). */
		sanitize_mode_flags(mode_info);
		zzwrite16(&registers->mode,
			plan.preset->mode_id | ((uint16_t)colormode << 8) |
			((uint16_t)plan.scale << 12));
	}

	b->ModeInfo = mode_info;
	b->Border = border;
	b->CardData[ZZ_CARD_DATA_GC_REJECTED] = 0;
}

UWORD SetSwitch(__REGA0(struct BoardInfo *b), __REGD0(UWORD enabled)) {
	UWORD old = b ? (UWORD)b->CardData[ZZ_CARD_DATA_MONITOR_SWITCH] : 1;

	if (!b || !b->RegisterBase)
		return old;

	b->CardData[ZZ_CARD_DATA_MONITOR_SWITCH] = enabled ? 1 : 0;
	b->MoniSwitch = (UWORD)b->CardData[ZZ_CARD_DATA_MONITOR_SWITCH];
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (enabled == 0) {
		/* Release our source for WHDLoad.Audio. A later P96 request
		 * can arrive before SetSwitch(TRUE) and must arm immediately. */
		if (b->CardFlags & CARDFLAG_VBLANK_SERVER)
			SetInterrupt(b, FALSE);

		// capture 24 bit amiga video to 0xe00000

		{
			ULONG pan = zz_vcap_native_pan_offset(
				(UWORD)b->CardData[ZZ_CARD_DATA_VCAP_MODE],
				(UWORD)b->CardData[ZZ_CARD_DATA_FW_CAPABILITIES]);

			zzwrite16(&registers->pan_ptr_hi, (UWORD)(pan >> 16));
			zzwrite16(&registers->pan_ptr_lo, (UWORD)(pan & 0xffff));
		}

		// firmware will detect that we are capturing and viewing the capture area
		// and switch to the appropriate video mode (VCAP_MODE)
		*(volatile uint16_t*)((uint32_t)registers + 0x1006) = 1; // capture mode
	} else {
		// rtg mode
		*(volatile uint16_t*)((uint32_t)registers + 0x1006) = 0; // capture mode

		if (b->ModeInfo)
			SetGC(b, b->ModeInfo, b->Border);
	}

	return old;
}

void SetPanning(__REGA0(struct BoardInfo *b), __REGA1(UBYTE *addr), __REGD0(UWORD width), __REGD1(WORD x_offset), __REGD2(WORD y_offset), __REGD4(UWORD height), __REGD7(RGBFTYPE format)) {
	if (!b) return;

	/* Width and format cannot identify which framebuffer belongs to a
	 * refused mode. Resume panning only after a successful SetGC. */
	if (b->CardData[ZZ_CARD_DATA_GC_REJECTED])
		return;

	b->XOffset = x_offset;
	b->YOffset = y_offset;
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		gfxdata->offset[0] = ((uint32_t)addr - (uint32_t)b->MemoryBase);

		gfxdata->x[0] = x_offset;
		gfxdata->y[0] = y_offset;
		gfxdata->x[1] = width;
		writeGfxDataU8(gfxdata, GFXDATA_U8_COLORMODE,
			(uint8)panning_colormode(mnt_colormode(format & 0xFF)));
		zzwrite16(&registers->blitter_dma_op, OP_PAN);
	} else {
		uint32_t offset = ((uint32_t)addr - (uint32_t)b->MemoryBase);

		writeBlitterX1(registers, x_offset);
		writeBlitterY1(registers, y_offset);
		writeBlitterX2(registers, width);
		writeBlitterColorMode(registers, panning_colormode(mnt_colormode(format & 0xFF)));
		zzwrite32(&registers->pan_ptr_hi, offset);
	}
}

void SetColorArray(__REGA0(struct BoardInfo *b), __REGD0(UWORD start), __REGD1(UWORD num)) {
	if (!b || !num)
		return;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;
	struct CLUTEntry *clut = (start >= 256) ? b->SecondaryCLUT : b->CLUT;
	UWORD count = (num > 256) ? 256 : num;

	if (start >= 256) {
		if (!b->CardData[ZZ_CARD_DATA_SECONDARY_PALETTE]) {
			selectCardFeature(registers, CARD_FEATURE_SECONDARY_PALETTE);
			zzwrite16(&registers->set_feature_status, 1);
			b->CardData[ZZ_CARD_DATA_SECONDARY_PALETTE] = 1;
		}
	}

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		for (int i = 0; i < count; i++) {
			int ci = (start + i) & 0xFF;
			gfxdata->clut1[i * 3]     = clut[ci].Red;
			gfxdata->clut1[i * 3 + 1] = clut[ci].Green;
			gfxdata->clut1[i * 3 + 2] = clut[ci].Blue;
		}
		gfxdata->user[0] = start;
		gfxdata->user[1] = count;
		writeGfxDataU8(gfxdata, 0, (start >= 256) ? 1 : 0);
		zzwrite16(&registers->blitter_dma_op, OP_SET_PALETTE);
	} else {
		int op = (start >= 256) ? 19 : 3;
		for (int i = 0; i < count; i++) {
			int ci = (start + i) & 0xFF;
			unsigned long xrgb = ((uint32_t)ci << 24) | ((uint32_t)clut[ci].Red << 16) | ((uint32_t)clut[ci].Green << 8) | ((uint32_t)clut[ci].Blue);

			*(volatile uint16_t*)((uint32_t)registers + 0x1000) = xrgb >> 16;
			*(volatile uint16_t*)((uint32_t)registers + 0x1002) = xrgb & 0xFFFF;
			*(volatile uint16_t*)((uint32_t)registers + 0x1004) = op;
			*(volatile uint16_t*)((uint32_t)registers + 0x1004) = 0;
		}
	}
}

uint16_t calc_pitch_bytes(uint16_t w, uint16_t colormode) {
	switch (colormode) {
		case MNTVA_COLOR_8BIT:
			return w;
		case MNTVA_COLOR_16BIT565:
		case MNTVA_COLOR_15BIT:
			return w << 1;
		case MNTVA_COLOR_32BIT:
			return w << 2;
	}

	return 0;
}

uint16_t pitch_to_shift(uint16_t p) {
	if (p == 8192) return 13;
	if (p == 4096) return 12;
	if (p == 2048) return 11;
	if (p == 1024) return 10;
	if (p == 512) return 9;
	if (p == 256)	return 8;
	return 0;
}

UWORD CalculateBytesPerRow(__REGA0(struct BoardInfo *b), __REGA1(struct ModeInfo *mode_info), __REGD0(UWORD width), __REGD1(UWORD height), __REGD7(RGBFTYPE format)) {
	if (!b)
		return 0;
	/* packed YUV 4:2:2 PIP sources are 2 bytes/pixel, and the pitch
	 * MUST be exactly width*2: P96 sizes the managed source bitmap
	 * through this hook (returning 0 made it fall back to 4
	 * bytes/pixel), and RiVA hardcodes its write modulo as width*2
	 * because cgxvideo has no modulo attribute (RendererCGXInit.i,
	 * "modulo.... (cgx sux!)") - any padding breaks every VLayer
	 * writer with that assumption */
	if (zz_pip_source_format(b, format)) {
		if (format == ZZ_RGBFB_YUV420P)
			return (UWORD)zz_overlay_luma_pitch(width);
		/* P96 rounds allocation widths up to 16 pixels. Use the actual
		 * source width while constructing the managed Z2 overlay so the
		 * BitMap, P96's RenderInfo and scanout all share the tight pitch. */
		if (zz_z2_pip_owner && !(b->CardFlags & CARDFLAG_ZORRO_3) &&
		    FindTask(NULL) == zz_z2_pip_owner) {
			UWORD pitch = (UWORD)zz_overlay_line_bytes(zz_z2_pip_width);
			if (!zz_z2_pip_claimed)
				zz_z2_pip_size = (ULONG)pitch * height;
			return pitch;
		}
		return (UWORD)zz_offscreen_bytes_per_row(format, width);
	}
	if (!supported_rgb_format(format))
		return 0;

	return calc_pitch_bytes(width, mnt_colormode(format));
}

APTR CalculateMemory(__REGA0(struct BoardInfo *b), __REGA1(APTR addr), __REGD0(struct RenderInfo *r), __REGD7(RGBFTYPE format)) {
	if (!b)
		return NULL;
	if (!supported_rgb_format(format) && !zz_pip_source_format(b, format))
		return NULL;

	return addr;
}

ULONG GetCompatibleFormats(__REGA0(struct BoardInfo *b), __REGD7(RGBFTYPE format)) {
	ULONG mask = b ? b->RGBFormats : ZZ_SUPPORTED_RGB_FORMATS;

	/* the packed YUV formats are valid PIP overlay SOURCES (never
	 * framebuffer formats; b->RGBFormats stays untouched) */
	if (zz_overlay_hooks_enabled)
		mask |= zz_overlay_source_formats(b && zz_planar_pip_available(b));

	if (format >= 32 || !(mask & (1UL << format)))
		return 0;

	return mask;
}

UWORD SetDisplay(__REGA0(struct BoardInfo *b), __REGD0(UWORD enabled)) {
	UWORD old = b ? (UWORD)b->CardData[ZZ_CARD_DATA_DISPLAY_ENABLED] : 1;

	if (b)
		b->CardData[ZZ_CARD_DATA_DISPLAY_ENABLED] = enabled ? 1 : 0;
	// No firmware display-blanking register is exposed; keep sync and report
	// the previous logical state as required by the P96 callback contract.
	return old;
}

void SetDPMSLevel(__REGA0(struct BoardInfo *b), __REGD0(ULONG level)) {
	if (!b || !b->RegisterBase || level > DPMS_OFF)
		return;

	MNTZZ9KRegs *registers = (MNTZZ9KRegs *)b->RegisterBase;
	selectCardFeature(registers, CARD_FEATURE_DPMS);
	zzwrite16(&registers->set_feature_status, (UWORD)level);
}

LONG ResolvePixelClock(__REGA0(struct BoardInfo *b), __REGA1(struct ModeInfo *mode_info), __REGD0(ULONG pixel_clock), __REGD7(RGBFTYPE format)) {
	struct zz_p96_mode p96;
	struct zz_modeline_plan plan;

	if (!mode_info || !supported_rgb_format(format))
		return -1;

	/* Honor the clock P96 selected from the GetPixelClock list; the
	 * negotiation reports the nearest clock the card can actually
	 * generate so P96 never computes refresh rates from a promise.
	 * Timing completeness is not required here: P96 settings tooling
	 * resolves clocks mid-edit; SetGC performs the full validation. */
	zz_p96_mode_of(mode_info, pixel_clock, &p96);
	if (!zz_p96_negotiate_pixel_clock(&p96, zz_firmware_capabilities(b), &plan))
		return -1;

	if (plan.action == ZZ_MODELINE_PRESET) {
		/* Presets and the legacy fixed table have one clock each; the
		 * historical overwrite behavior is kept. */
		sanitize_mode_flags(mode_info);
		mode_info->PixelClock = plan.preset->pixel_clock_hz;
	} else {
		mode_info->PixelClock = plan.achieved_clock;
	}
	mode_info->pll1.Clock = 0;
	mode_info->pll2.ClockDivide = 1;

	return 0;
}

ULONG GetPixelClock(__REGA0(struct BoardInfo *b), __REGA1(struct ModeInfo *mode_info), __REGD0(ULONG index), __REGD7(RGBFTYPE format)) {
	struct zz_p96_mode p96;
	struct zz_modeline_plan plan;

	if (index != 0 || !mode_info || !supported_rgb_format(format))
		return 0;

	/* The single advertised clock is the one ResolvePixelClock and
	 * SetGC will actually program for this timing (PixelClockCount is
	 * one entry per format). Like ResolvePixelClock this answers for
	 * timings still being edited. */
	zz_p96_mode_of(mode_info, mode_info->PixelClock, &p96);
	if (!zz_p96_negotiate_pixel_clock(&p96, zz_firmware_capabilities(b), &plan))
		return 0;

	if (plan.action == ZZ_MODELINE_PRESET)
		return plan.preset->pixel_clock_hz;

	return plan.achieved_clock;
}

#define VBLANK_WAIT_LIMIT 200000UL

static inline BOOL vblank_state(struct BoardInfo *b) {
	MNTZZ9KRegs *regs = (MNTZZ9KRegs *)b->RegisterBase;
	return regs->vblank_status != 0;
}

void WaitVerticalSync(__REGA0(struct BoardInfo *b), __REGD0(BOOL end)) {
	ULONG guard = VBLANK_WAIT_LIMIT;

	if (!b || !b->RegisterBase)
		return;

	if (end) {
		while (vblank_state(b) && --guard) { }
	} else {
		while (!vblank_state(b) && --guard) { }
	}
}

BOOL GetVSyncState(__REGA0(struct BoardInfo *b), __REGD0(BOOL expected)) {
	if (!b || !b->RegisterBase)
		return expected;

	return vblank_state(b);
}


// Direct horizontal line draw for Z2: bypasses register setup overhead.
static inline void draw_hline_z2(uint8_t *fb, WORD x, WORD y, WORD w,
	ULONG color, UWORD bpr, uint16_t colormode)
{
	uint8_t *row = fb + (UWORD)y * bpr;
	switch (colormode) {
	case MNTVA_COLOR_8BIT:
		memset(row + x, (uint8_t)(color >> 24), w);
		break;
	case MNTVA_COLOR_16BIT565:
	case MNTVA_COLOR_15BIT: {
		uint16_t *p = (uint16_t *)row + x;
		uint16_t c16 = (uint16_t)color;
		WORD n = w;
		while (n--) *p++ = c16;
		break;
	}
	case MNTVA_COLOR_32BIT: {
		uint32_t *p = (uint32_t *)row + x;
		WORD n = w;
		while (n--) *p++ = color;
		break;
	}
	}
}

// Direct vertical line draw for Z2: bypasses register setup overhead.
static inline void draw_vline_z2(uint8_t *fb, WORD x, WORD y, WORD h,
	ULONG color, UWORD bpr, uint16_t colormode)
{
	switch (colormode) {
	case MNTVA_COLOR_8BIT: {
		uint8_t *p = fb + (UWORD)y * bpr + x;
		uint8_t c8 = (uint8_t)(color >> 24);
		while (h >= 4) {
			p[0] = c8; p[bpr] = c8; p[bpr*2] = c8; p[bpr*3] = c8;
			p += bpr * 4; h -= 4;
		}
		while (h--) { *p = c8; p += bpr; }
		break;
	}
	case MNTVA_COLOR_16BIT565:
	case MNTVA_COLOR_15BIT: {
		uint16_t *p = (uint16_t *)(fb + (UWORD)y * bpr) + x;
		uint16_t c16 = (uint16_t)color;
		UWORD step = bpr >> 1;
		while (h >= 4) {
			p[0] = c16; p[step] = c16; p[step*2] = c16; p[step*3] = c16;
			p += step * 4; h -= 4;
		}
		while (h--) { *p = c16; p += step; }
		break;
	}
	case MNTVA_COLOR_32BIT: {
		uint32_t *p = (uint32_t *)(fb + (UWORD)y * bpr) + x;
		UWORD step = bpr >> 2;
		while (h >= 4) {
			p[0] = color; p[step] = color; p[step*2] = color; p[step*3] = color;
			p += step * 4; h -= 4;
		}
		while (h--) { *p = color; p += step; }
		break;
	}
	}
}

static inline void fill_rect_accel(struct BoardInfo *b, struct RenderInfo *r,
	WORD x, WORD y, WORD w, WORD h, ULONG color, UBYTE mask,
	RGBFTYPE format, uint16_t colormode)
{
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		if (b->CardFlags & CARDFLAG_BATCH_BLIT) {
			volatile struct ZZBlitterSlot *slot =
				zz_blitter_batch_slot(&zz_blit_batch);
			uint32_t bits = zz_batch_target(b, r, NULL);

			bits |= zz_blitter_batch_xy(slot, x, w, y, h);
			bits |= zz_blitter_batch_word(slot, 2, color);
			zz_blitter_batch_submit(&zz_blit_queue, &zz_blit_batch, bits,
				OP_FILLRECT, colormode, mask);
		} else {
			volatile struct GFXData *desc = zz_blit_descriptor(b, r, NULL);

			desc->rgb[0] = color;
			writeGfxDataRect(desc, x, y, w, h);

			zz_submit_blit(b, OP_FILLRECT, colormode, mask);
		}
	} else {
		// Don't waste ~11 ZorroII write cycles to draw a very small rectangle.
		// Use min dimension so that thin lines (w=1 or h=1) always use the
		// blitter when their length exceeds the threshold.
		WORD min_dim = (w < h) ? w : h;
		WORD max_dim = (w > h) ? w : h;
		if (min_dim < 6 && max_dim < 32) {
			b->FillRectDefault(b, r, x, y, w, h, color, mask, format);
			return;
		}
		uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);

		writeBlitterDstOffset(registers, offset);
		writeBlitterRGB(registers, color);
		writeBlitterDstPitch(registers, r->BytesPerRow >> 2);
		writeBlitterColorMode(registers, colormode);
		writeBlitterX1(registers, x);
		writeBlitterY1(registers, y);
		writeBlitterX2(registers, w);
		writeBlitterY2(registers, h);
		zzwrite16(&registers->blitter_op_fillrect, mask);
	}
}

void FillRect(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *r), __REGD0(WORD x), __REGD1(WORD y), __REGD2(WORD w), __REGD3(WORD h), __REGD4(ULONG color), __REGD5(UBYTE mask), __REGD7(RGBFTYPE format)) {
	if (!b || !r) return;
	if (w<1 || h<1) return;

	uint16_t colormode = mnt_colormode(format);
	if (colormode == MNTVA_COLOR_NO_USE) {
		if (b->FillRectDefault) {
			WaitBlitter(b);
			b->FillRectDefault(b, r, x, y, w, h, color, mask, format);
		}
		return;
	}
	mask = direct_color_mask(colormode, mask);

	fill_rect_accel(b, r, x, y, w, h, color, mask, format, colormode);
}

void InvertRect(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *r), __REGD0(WORD x), __REGD1(WORD y), __REGD2(WORD w), __REGD3(WORD h), __REGD4(UBYTE mask), __REGD7(RGBFTYPE format)) {
	if (!b || !r)
		return;

	uint16_t colormode = mnt_colormode(format);
	if (colormode == MNTVA_COLOR_NO_USE) {
		if (b->InvertRectDefault) {
			WaitBlitter(b);
			b->InvertRectDefault(b, r, x, y, w, h, mask, format);
		}
		return;
	}
	mask = direct_color_mask(colormode, mask);
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		if (b->CardFlags & CARDFLAG_BATCH_BLIT) {
			volatile struct ZZBlitterSlot *slot =
				zz_blitter_batch_slot(&zz_blit_batch);
			uint32_t bits = zz_batch_target(b, r, NULL);

			bits |= zz_blitter_batch_xy(slot, x, w, y, h);
			zz_blitter_batch_submit(&zz_blit_queue, &zz_blit_batch, bits,
				OP_INVERTRECT, colormode, mask);
		} else {
			volatile struct GFXData *desc = zz_blit_descriptor(b, r, NULL);

			writeGfxDataRect(desc, x, y, w, h);

			zz_submit_blit(b, OP_INVERTRECT, colormode, mask);
		}
	} else {
		// Don't waste ~9 ZorroII write cycles to invert a very small rectangle.
		WORD min_dim = (w < h) ? w : h;
		WORD max_dim = (w > h) ? w : h;
		if (min_dim < 6 && max_dim < 32) {
			b->InvertRectDefault(b, r, x, y, w, h, mask, format);
			return;
		}
		uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);

		writeBlitterDstOffset(registers, offset);
		writeBlitterDstPitch(registers, r->BytesPerRow >> 2);
		writeBlitterColorMode(registers, colormode);

		writeBlitterX1(registers, x);
		writeBlitterY1(registers, y);
		writeBlitterX2(registers, w);
		writeBlitterY2(registers, h);

		zzwrite16(&registers->blitter_op_invertrect, mask);
	}
}

static void wait_visible_scroll(struct BoardInfo *b, struct RenderInfo *r,
	WORD x, WORD y, WORD dx, WORD dy, WORD w, WORD h, RGBFTYPE format)
{
	if (format == b->RGBFormat && b->CardData[ZZ_CARD_DATA_MONITOR_SWITCH] &&
	    b->CardData[ZZ_CARD_DATA_DISPLAY_ENABLED] && !b->CardData[ZZ_CARD_DATA_GC_REJECTED])
		zz_beam_scroll(b, r, x, y, dx, dy, w, h, zz_rgbformat_bytes_per_pixel(format));
}

/* BlitRect copies within dst with a mask. BlitRectNoMaskComplete supplies
 * a source (possibly the same bitmap) with its own pitch and a minterm. */
static inline void zz_copy_rect_z3(struct BoardInfo *b,
	const struct RenderInfo *dst, const struct RenderInfo *src,
	WORD x, WORD y, WORD dx, WORD dy, WORD w, WORD h,
	uint8_t colormode, uint8_t operand) {
	uint8_t op = src ? OP_COPYRECT_NOMASK : OP_COPYRECT;
	uint32_t src_offset = (uint32_t)(src ? src : dst)->Memory - (uint32_t)b->MemoryBase;

	if (b->CardFlags & CARDFLAG_BATCH_BLIT) {
		volatile struct ZZBlitterSlot *slot = zz_blitter_batch_slot(&zz_blit_batch);
		uint32_t bits = zz_batch_target(b, dst, src);

		bits |= zz_blitter_batch_xy(slot, dx, w, dy, h);
		bits |= zz_blitter_batch_word(slot, 2, zz_blitter_pair(x, y));
		bits |= zz_blitter_batch_word(slot, 3, src_offset);
		zz_blitter_batch_submit(&zz_blit_queue, &zz_blit_batch, bits,
			op, colormode, operand);
	} else {
		volatile struct GFXData *desc = zz_blit_descriptor(b, dst, src);

		desc->offset[GFXDATA_SRC] = src_offset;
		desc->x[2] = x;
		desc->y[2] = y;
		writeGfxDataRect(desc, dx, dy, w, h);
		zz_submit_blit(b, op, colormode, operand);
	}
}

void BlitRect(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *r), __REGD0(WORD x), __REGD1(WORD y), __REGD2(WORD dx), __REGD3(WORD dy), __REGD4(WORD w), __REGD5(WORD h), __REGD6(UBYTE mask), __REGD7(RGBFTYPE format)) {
	if (w<1 || h<1) return;
	if (!b || !r) return;

	uint16_t colormode = mnt_colormode(format);
	if (colormode == MNTVA_COLOR_NO_USE) {
		if (b->BlitRectDefault) {
			WaitBlitter(b);
			b->BlitRectDefault(b, r, x, y, dx, dy, w, h, mask, format);
		}
		return;
	}
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		if ((b->CardFlags & CARDFLAG_BEAMSYNC) &&
		    (mask == 0xff || colormode != MNTVA_COLOR_8BIT))
			wait_visible_scroll(b, r, x, y, dx, dy, w, h, format);
		dmy_cache
		zz_copy_rect_z3(b, r, NULL, x, y, dx, dy, w, h, colormode, mask);
	} else {
		writeBlitterY1(registers, dy);
		writeBlitterY2(registers, h);
		writeBlitterY3(registers, y);

		writeBlitterX1(registers, dx);
		writeBlitterX2(registers, w);
		writeBlitterX3(registers, x);

		writeBlitterDstPitch(registers, r->BytesPerRow >> 2);
		writeBlitterColorMode(registers, colormode | (mask << 8));

		uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
		writeBlitterSrcOffset(registers, offset);
		writeBlitterDstOffset(registers, offset);

		zzwrite16(&registers->blitter_op_copyrect, 1);
	}
}

// This function shall copy one rectangle in video RAM to another rectangle in video RAM using a mode given in d6. A mask is not applied.
void BlitRectNoMaskComplete(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *rs), __REGA2(struct RenderInfo *rt), __REGD0(WORD x), __REGD1(WORD y), __REGD2(WORD dx), __REGD3(WORD dy), __REGD4(WORD w), __REGD5(WORD h), __REGD6(UBYTE minterm), __REGD7(RGBFTYPE format)) {
	if (w<1 || h<1) return;
	if (!b || !rs || !rt) return;

	uint16_t colormode = mnt_colormode(format);
	if (colormode == MNTVA_COLOR_NO_USE) {
		if (b->BlitRectNoMaskCompleteDefault) {
			WaitBlitter(b);
			b->BlitRectNoMaskCompleteDefault(b, rs, rt, x, y, dx, dy, w, h, minterm, format);
		}
		return;
	}
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	// b->BlitRectNoMaskCompleteDefault(b, rs, rt, x, y, dx, dy, w, h, minterm, format);
	// return;

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		/* P96 passes the four-bit source minterm, not BltBitMap's 0xc0. */
		if ((b->CardFlags & CARDFLAG_BEAMSYNC) && minterm == 0x0c &&
		    rs->Memory == rt->Memory && rs->BytesPerRow == rt->BytesPerRow)
			wait_visible_scroll(b, rt, x, y, dx, dy, w, h, format);
		dmy_cache
		zz_copy_rect_z3(b, rt, rs, x, y, dx, dy, w, h, colormode, minterm);
	} else {
		writeBlitterY1(registers, dy);
		writeBlitterY2(registers, h);
		writeBlitterY3(registers, y);

		writeBlitterX1(registers, dx);
		writeBlitterX2(registers, w);
		writeBlitterX3(registers, x);

		writeBlitterColorMode(registers, colormode | (minterm << 8));

		writeBlitterSrcPitch(registers, rs->BytesPerRow >> 2);
		uint32_t offset = ((uint32_t)rs->Memory - (uint32_t)b->MemoryBase);
		writeBlitterSrcOffset(registers, offset);

		writeBlitterDstPitch(registers, rt->BytesPerRow >> 2);
		offset = ((uint32_t)rt->Memory - (uint32_t)b->MemoryBase);
		writeBlitterDstOffset(registers, offset);

		zzwrite16(&registers->blitter_op_copyrect, 2);
	}
}

/* Picasso96 3.7: copy a rectangle like BlitRectNoMaskComplete, except for the
 * source pixels of one colour. */
void BlitRectTransparent(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *rs), __REGA2(struct RenderInfo *rt), __REGD0(WORD x), __REGD1(WORD y), __REGD2(WORD dx), __REGD3(WORD dy), __REGD4(UWORD w), __REGD5(UWORD h), __REGD6(ULONG color), __REGD7(RGBFTYPE format)) {
	if (!b || !rs || !rt || !w || !h) return;

	uint16_t colormode = mnt_colormode(format);
	if (colormode == MNTVA_COLOR_NO_USE) {
		if (b->BlitRectTransparentDefault) {
			WaitBlitter(b);
			b->BlitRectTransparentDefault(b, rs, rt, x, y, dx, dy, w, h, color, format);
		}
		return;
	}
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	dmy_cache
	gfxdata->x[2] = x;
	gfxdata->y[2] = y;
	gfxdata->offset[GFXDATA_SRC] = ((uint32_t)rs->Memory - (uint32_t)b->MemoryBase);
	gfxdata->offset[GFXDATA_DST] = ((uint32_t)rt->Memory - (uint32_t)b->MemoryBase);
	blitter_write_descriptor_pair(gfxdata->pitch, rt->BytesPerRow >> 2, rs->BytesPerRow >> 2);
	writeGfxDataRect(gfxdata, dx, dy, w, h);
	gfxdata->rgb[0] = color;
	writeGfxDataU8(gfxdata, GFXDATA_U8_COLORMODE, (uint8_t)colormode);

	zzwrite16(&registers->blitter_dma_op, OP_COPYRECT_TRANSPARENT);
}

void BlitTemplate(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *r), __REGA2(struct Template *t), __REGD0(WORD x), __REGD1(WORD y), __REGD2(WORD w), __REGD3(WORD h), __REGD4(UBYTE mask), __REGD7(RGBFTYPE format)) {
	if (!b || !r) return;
	if (w<1 || h<1) return;
	if (!t) return;

	uint16_t colormode = mnt_colormode(format);
	if (colormode == MNTVA_COLOR_NO_USE) {
		if (b->BlitTemplateDefault) {
			WaitBlitter(b);
			b->BlitTemplateDefault(b, r, t, x, y, w, h, mask, format);
		}
		return;
	}
	mask = direct_color_mask(colormode, mask);
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
		uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
		writeBlitterDstOffset(registers, offset);
	}

	/* The template is often a small part of a much wider bitmap, such as one
	 * glyph of a font. Upload only the bytes that hold its pixels. */
	uint32_t line_bytes = ((t->XOffset & 7) + (uint32_t)w + 7) >> 3;
	uint32_t line_pitch = zz_staging_pitch(line_bytes);
	uint32_t zz_template_addr = Z3_TEMPLATE_ADDR;
	uint32_t zz_template_size = Z3_TEMPLATE_SIZE;
	if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
		zz_template_addr = zz_z2_template_offset(b);
		zz_template_size = ZZ_Z2_TEMPLATE_SIZE;
	}
	if (line_pitch * (uint32_t)h > zz_template_size) {
		if (b->BlitTemplateDefault) {
			WaitBlitter(b);
			b->BlitTemplateDefault(b, r, t, x, y, w, h, mask, format);
		}
		return;
	}

	zz_wait_before_reading(b, t->Memory);
	zz_stage_rows((uint8_t*)(((uint32_t)b->MemoryBase)+zz_template_addr),
		(const uint8_t *)t->Memory + (t->XOffset >> 3), line_bytes, t->BytesPerRow, line_pitch, h);

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		gfxdata->x[0] = x;
		gfxdata->x[1] = w;
		gfxdata->x[2] = t->XOffset & 7;
		gfxdata->y[0] = y;
		gfxdata->y[1] = h;

		gfxdata->offset[GFXDATA_DST] = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
		gfxdata->offset[GFXDATA_SRC] = zz_template_addr;
		gfxdata->pitch[GFXDATA_DST] = r->BytesPerRow;
		gfxdata->pitch[GFXDATA_SRC] = line_pitch;

		gfxdata->rgb[0] = t->FgPen;
		gfxdata->rgb[1] = t->BgPen;

		writeGfxDataU8(gfxdata, GFXDATA_U8_COLORMODE, (uint8_t)colormode);
		writeGfxDataU8(gfxdata, GFXDATA_U8_DRAWMODE, t->DrawMode);
		writeGfxDataMask(gfxdata, mask);

		zzwrite16(&registers->blitter_dma_op, OP_RECT_TEMPLATE);
	} else {
		writeBlitterSrcOffset(registers, zz_template_addr);

		writeBlitterRGB(registers, t->FgPen);
		writeBlitterRGB2(registers, t->BgPen);

		writeBlitterSrcPitch(registers, line_pitch);
		writeBlitterDstPitch(registers, r->BytesPerRow);
		writeBlitterColorMode(registers, colormode | (t->DrawMode << 8));
		writeBlitterX1(registers, x);
		writeBlitterY1(registers, y);
		writeBlitterX2(registers, w);
		writeBlitterY2(registers, h);
		writeBlitterX3(registers, t->XOffset & 7);

		zzwrite16(&registers->blitter_op_filltemplate, mask);
	}
}

void BlitPattern(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *r), __REGA2(struct Pattern *pat), __REGD0(WORD x), __REGD1(WORD y), __REGD2(WORD w), __REGD3(WORD h), __REGD4(UBYTE mask), __REGD7(RGBFTYPE format)) {
	if (!b || !r) return;
	if (w<1 || h<1) return;
	if (!pat) return;

	uint16_t colormode = mnt_colormode(format);
	if (colormode == MNTVA_COLOR_NO_USE) {
		if (b->BlitPatternDefault) {
			WaitBlitter(b);
			b->BlitPatternDefault(b, r, pat, x, y, w, h, mask, format);
		}
		return;
	}
	if (!(b->CardFlags & CARDFLAG_ZORRO_3) && !blitter_z2_pattern_fits(pat->Size)) {
		if (b->BlitPatternDefault)
			b->BlitPatternDefault(b, r, pat, x, y, w, h, mask, format);
		return;
	}
	mask = direct_color_mask(colormode, mask);
	MNTZZ9KRegs* registers = (MNTZZ9KRegs *)b->RegisterBase;

	if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
		uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
		writeBlitterDstOffset(registers, offset);
	}

	uint32_t zz_template_addr = Z3_TEMPLATE_ADDR;
	if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
		zz_template_addr = zz_z2_template_offset(b);
	}

	if (pat->Size > 15) return;
	zz_wait_before_reading(b, pat->Memory);
	memcpy((uint8_t*)(((uint32_t)b->MemoryBase) + zz_template_addr), pat->Memory, 2 * (1 << pat->Size));

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		gfxdata->x[0] = x;
		gfxdata->x[1] = w;
		gfxdata->x[2] = pat->XOffset;
		gfxdata->y[0] = y;
		gfxdata->y[1] = h;
		gfxdata->y[2] = pat->YOffset;

		gfxdata->offset[GFXDATA_DST] = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
		gfxdata->offset[GFXDATA_SRC] = zz_template_addr;
		gfxdata->pitch[GFXDATA_DST] = r->BytesPerRow;

		gfxdata->rgb[0] = pat->FgPen;
		gfxdata->rgb[1] = pat->BgPen;

		writeGfxDataU8(gfxdata, GFXDATA_U8_COLORMODE, (uint8_t)colormode);
		writeGfxDataU8(gfxdata, GFXDATA_U8_DRAWMODE, pat->DrawMode);
		gfxdata->user[0] = (1 << pat->Size);
		writeGfxDataMask(gfxdata, mask);

		zzwrite16(&registers->blitter_dma_op, OP_RECT_PATTERN);
	} else {
		writeBlitterSrcOffset(registers, zz_template_addr);

		writeBlitterRGB(registers, pat->FgPen);
		writeBlitterRGB2(registers, pat->BgPen);

		writeBlitterUser1(registers, mask);
		writeBlitterDstPitch(registers, r->BytesPerRow);
		writeBlitterColorMode(registers, colormode | (pat->DrawMode << 8));
		writeBlitterX1(registers, x);
		writeBlitterY1(registers, y);
		writeBlitterX2(registers, w);
		writeBlitterY2(registers, h);
		writeBlitterX3(registers, pat->XOffset);
		writeBlitterY3(registers, pat->YOffset);

		zzwrite16(&registers->blitter_op_filltemplate, (1 << pat->Size) | 0x8000);
	}
}

void DrawLine(__REGA0(struct BoardInfo *b), __REGA1(struct RenderInfo *r), __REGA2(struct Line *l), __REGD0(UBYTE mask), __REGD7(RGBFTYPE format)) {
	if (!b || !l || !r)
		return;

	/* Line does not expose the RastPort's FRST_DOT state, so an accelerated
	 * COMPLEMENT line cannot tell a fresh Draw from a connected Draw. Processing
	 * a shared vertex twice is observable with XOR. Keep every other mode on the
	 * fast path and let Picasso96 preserve exact join ownership for COMPLEMENT. */
	uint16_t colormode = mnt_colormode(format);
	if ((l->DrawMode & COMPLEMENT) || colormode == MNTVA_COLOR_NO_USE) {
		if (b->DrawLineDefault) {
			WaitBlitter(b);
			b->DrawLineDefault(b, r, l, mask, format);
		}
		return;
	}

	/* P96 may hand us a clipped *segment* of a larger line: X,Y is the segment
	 * start, Length its major-axis pixel extent, dX,dY the FULL line delta, and
	 * Xorigin,Yorigin the entire line's start (see the iComp P96 Driver
	 * Development wiki). Length == 0 means the line is fully clipped away. */
	if (l->Length == 0)
		return;

	mask = direct_color_mask(colormode, mask);
	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;

	if (l->DrawMode == 0 && l->LinePtrn == 0xFFFF && mask == 0xFF && l->dY == 0) {
		UWORD len = line_length(l);
		WORD x = l->X;
		WORD y = l->Y;
		WORD w = (WORD)(len + 1);

		if (l->dX < 0)
			x -= len;

		if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
			draw_hline_z2(r->Memory, x, y, w, l->FgPen,
				r->BytesPerRow, colormode);
			return;
		}
		fill_rect_accel(b, r, x, y, w, 1, l->FgPen, mask, format, colormode);
		return;
	}

	if (l->DrawMode == 0 && l->LinePtrn == 0xFFFF && mask == 0xFF && l->dX == 0) {
		UWORD len = line_length(l);
		WORD x = l->X;
		WORD y = l->Y;
		WORD h = (WORD)(len + 1);

		if (l->dY < 0)
			y -= len;

		if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
			draw_vline_z2(r->Memory, x, y, h, l->FgPen,
				r->BytesPerRow, colormode);
			return;
		}
		fill_rect_accel(b, r, x, y, 1, h, l->FgPen, mask, format, colormode);
		return;
	}

	/* Round-half-up Bresenham accumulator at the segment start, computed from
	 * geometry in magnitudes so it is octant-independent. P96/DrawLineDefault
	 * places pixel i at minor offset floor((2*i*S + L) / (2*L)) == round(i*S/L)
	 * with ties up; the firmware reproduces it with e += S; if (e >= L)
	 * { e -= L; minor-step; } seeded at the half-pixel bias L/2. The accumulator
	 * at a segment that starts k major / m minor units from the origin is
	 * e = S*k - L*m + L/2 == (S*k + L/2) mod L (L/2 for an unclipped segment),
	 * so a clipped segment resumes P96's staircase exactly. In [0, L), fits
	 * 16 bits. (Verified on ZZ9000 hardware: truncation, seed 0, was 1px off;
	 * round-half-up matches DrawLineDefault pixel-for-pixel.) */
	int line_dxa = l->dX < 0 ? -l->dX : l->dX;
	int line_dya = l->dY < 0 ? -l->dY : l->dY;
	int line_major = line_dxa >= line_dya;
	int line_l = line_major ? line_dxa : line_dya;
	int line_s = line_major ? line_dya : line_dxa;
	/* Xorigin/Yorigin are UWORD, but P96 encodes a line clipped at the top/left
	 * (its start above/left of the RenderInfo) with a negative origin. Cast
	 * through WORD so it sign-extends to int (e.g. -8 stays -8, not 65528),
	 * keeping line_k/line_m and err_seed correct for such clipped lines. X, Y,
	 * dX and dY are already WORD, so they sign-extend on their own. */
	int line_dmaj = line_major ? ((int)l->X - (int)(WORD)l->Xorigin)
				   : ((int)l->Y - (int)(WORD)l->Yorigin);
	int line_dmin = line_major ? ((int)l->Y - (int)(WORD)l->Yorigin)
				   : ((int)l->X - (int)(WORD)l->Xorigin);
	int line_k = line_dmaj < 0 ? -line_dmaj : line_dmaj;
	int line_m = line_dmin < 0 ? -line_dmin : line_dmin;
	UWORD err_seed = (UWORD)(line_s * line_k - line_l * line_m + line_l / 2);

	/* P96's PatternShift is an LSB-based bit index: DrawLineDefault draws the
	 * segment's first pixel with pattern bit (0x0001 << PatternShift). The
	 * firmware uses an MSB-based index, (0x8000 >> offset), so translate here.
	 * 15 - PatternShift makes (0x8000 >> (15 - shift)) == (0x0001 << shift),
	 * matching DrawLineDefault pixel-for-pixel. (HW-confirmed via the PatDiff
	 * readback: the card pattern was 1px off because P96 sends PatternShift=15
	 * for a fresh line and the firmware mirrored it to bit 0. The wiki's "shifts
	 * the pattern PatternShift bits to the left" is misleading, like its line
	 * rounding text.) */
	UWORD line_pat_off = (UWORD)((15 - (l->PatternShift & 15)) & 15);

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		/* With a full pattern and mask, JAM1 and JAM2 both write only
		 * FgPen. Keep inversion and complement on the mode-aware path;
		 * high DrawMode bits are ignored by the current line renderer. */
		UBYTE submitted_mode = l->DrawMode;
		if (l->LinePtrn == 0xFFFF && mask == 0xFF &&
		    !(submitted_mode & (COMPLEMENT | INVERSVID)))
			submitted_mode = 0;

		if (b->CardFlags & CARDFLAG_BATCH_BLIT) {
			volatile struct ZZBlitterSlot *slot =
				zz_blitter_batch_slot(&zz_blit_batch);
			uint32_t bits = zz_batch_target(b, r, NULL);

			bits |= zz_blitter_batch_xy(slot, l->X, l->dX, l->Y, l->dY);
			bits |= zz_blitter_batch_word(slot, 2, l->FgPen);
			bits |= zz_blitter_batch_word(slot, 3, l->BgPen);
			bits |= zz_blitter_batch_word(slot, 4,
				zz_blitter_pair(l->Length, l->LinePtrn));
			bits |= zz_blitter_batch_word(slot, 5,
				zz_blitter_pair((line_pat_off << 8) | l->pad, err_seed));
			/* u8_user[0..3]: the colormode byte, which the tag
			 * replaces, DrawMode, pattern offset and pad. */
			bits |= zz_blitter_batch_word(slot, 6,
				((uint32_t)submitted_mode << 16) |
				((uint32_t)line_pat_off << 8) | (UBYTE)l->pad);
			zz_blitter_batch_submit(&zz_blit_queue, &zz_blit_batch, bits,
				OP_DRAWLINE, colormode, mask);
		} else {
			volatile struct GFXData *desc = zz_blit_descriptor(b, r, NULL);

			writeGfxDataU8(desc, GFXDATA_U8_DRAWMODE, submitted_mode);
			desc->u8_user[GFXDATA_U8_LINE_PATTERN_OFFSET] = line_pat_off;
			desc->u8_user[GFXDATA_U8_LINE_PADDING] = l->pad;

			desc->rgb[0] = l->FgPen;
			desc->rgb[1] = l->BgPen;

			blitter_write_descriptor_pair(desc->x, l->X, l->dX);
			blitter_write_descriptor_pair(desc->y, l->Y, l->dY);
			blitter_write_descriptor_pair(desc->user, l->Length, l->LinePtrn);
			blitter_write_descriptor_pair(desc->user + 2,
				(line_pat_off << 8) | l->pad, err_seed);

			zz_submit_blit(b, OP_DRAWLINE, colormode, mask);
		}
	} else {
		uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
		/* Solid lines (LinePtrn 0xFFFF, full mask, JAM1) dispatch to the
		 * firmware's draw_line_solid, which ignores BgPen and the pattern
		 * shift. Skip those two slow Z2 register writes for solid lines.
		 * X3 (LinePtrn) is still written: the firmware selects the solid
		 * path on rect_x3 == 0xFFFF, and the cache collapses the repeats. */
		int solid = (l->DrawMode == 0 && l->LinePtrn == 0xFFFF && mask == 0xFF);

		writeBlitterDstOffset(registers, offset);
		writeBlitterDstPitch(registers, r->BytesPerRow >> 2);

		writeBlitterColorMode(registers, colormode | (l->DrawMode << 8));

		writeBlitterRGB(registers, l->FgPen);

		if (!solid)
			writeBlitterRGB2(registers, l->BgPen);

		writeBlitterX1(registers, l->X);
		writeBlitterY1(registers, l->Y);
		writeBlitterX2(registers, l->dX);
		writeBlitterY2(registers, l->dY);
		writeBlitterUser1(registers, l->Length);
		writeBlitterUser3(registers, err_seed);
		writeBlitterX3(registers, l->LinePtrn);
		if (!solid)
			writeBlitterY3(registers, line_pat_off | (l->pad << 8));

		zzwrite16(&registers->blitter_op_draw_line, mask);
	}
}

/* Off-screen bitmaps we place in card VRAM. `bm` must stay the first
 * member so the struct BitMap* P96 hands back is also a ZZBitMap*.
 * All live wrappers sit on zz_bitmap_list; the pointer-identity walk
 * decides ours/foreign, with magic + the Planes[0] range check kept as
 * consistency guards. */
struct ZZBitMap {
	struct BitMap bm;
	struct ZZBitMap *next;
	ULONG magic;
	ULONG card_offset;
	ULONG allocation_size;
	ULONG rgbformat;
	UWORD width, height;
};

static struct ZZBitMap *zz_bitmap_list = NULL;

static struct ZZBitMap *zz_bitmap_ours(struct BoardInfo *b, struct BitMap *bm) {
	struct ZZBitMap *zbm;

	if (!bm)
		return NULL;

	/* membership first: never read wrapper fields (they sit past the
	 * end of a plain struct BitMap) before proving bm is ours */
	for (zbm = zz_bitmap_list; zbm; zbm = zbm->next)
		if (&zbm->bm == bm)
			break;
	if (!zbm)
		return NULL;

	if (!zz_offscreen_range_is_ours(zbm->magic,
			(uint32_t)bm->Planes[0], (uint32_t)zbm->allocation_size,
			(uint32_t)b->MemoryBase,
			(uint32_t)b->ChipData[ZZ_CHIP_DATA_CARD_WINDOW]))
		return NULL;

	return zbm;
}

struct BitMap * ZZ_AllocBitMap(__REGA0(struct BoardInfo *b), __REGD0(ULONG width), __REGD1(ULONG height), __REGA1(struct TagItem *tags)) {
	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
	ULONG rgbformat = RGBFB_CLUT;
	ULONG mode_width = 0;
	ULONG alignment = 0;
	BOOL constant_pitch = FALSE;
	BOOL clear_requested = FALSE;

	struct TagItem *tag = tags;
	while (tag && tag->ti_Tag != TAG_DONE) {
		switch (tag->ti_Tag) {
			case TAG_IGNORE: break;
			case TAG_SKIP: tag += tag->ti_Data; break;
			case TAG_MORE: tag = (struct TagItem *)tag->ti_Data; continue;
			case ABMA_RGBFormat: rgbformat = tag->ti_Data; break;
			case ABMA_NoMemory: return NULL;
			/* a flag, not a pitch: the stride must not depend on the
			 * bitmap width (ABMA_ModeWidth carries the mode's width) */
			case ABMA_ConstantBytesPerRow: constant_pitch = tag->ti_Data != 0; break;
			case ABMA_ModeWidth: mode_width = tag->ti_Data; break;
			case ABMA_Alignment: alignment = tag->ti_Data; break;
			/* requests we cannot honor in card VRAM: CPU-owned
			 * fast-mem bitmaps, explicit system-memory bitmaps,
			 * caller-supplied memory, byte-swapped views -> NULL so
			 * P96 uses system RAM */
			case ABMA_UserPrivate:
			case ABMA_System:
			case ABMA_Memory:
			case ABMA_ConstantByteSwapping:
				if (tag->ti_Data) return NULL;
				break;
			/* ABMA_Clear maps to the firmware's conditional surface
			 * clear, active only after the init-time
			 * REG_ZZ_ALLOC_CLEAR_PROTOCOL handshake: u8_user[3]==1
			 * tells the firmware NOT to zero-fill (this caller did
			 * not ask). Without the handshake the firmware always
			 * clears, so older drivers keep BMF_CLEAR semantics. */
			case ABMA_Clear: clear_requested = tag->ti_Data != 0; break;
			default: break;
		}
		tag++;
	}

	if (!zz_rgbformat_bytes_per_pixel(rgbformat))
		return NULL;

	/* the firmware allocator starts surfaces 256-byte aligned; refuse
	 * alignment requests we cannot promise */
	if (alignment && !zz_offscreen_align_valid(alignment))
		return NULL;
	uint32_t pitch_align = (alignment > ZZ_OFFSCREEN_PITCH_ALIGN) ?
		alignment : ZZ_OFFSCREEN_PITCH_ALIGN;

	/* constant pitch: derive the stride from the display mode's width
	 * so every bitmap of that mode/format shares it; the padding is
	 * deterministic, which keeps it constant */
	ULONG pitch_width = width;
	if (constant_pitch && mode_width > pitch_width)
		pitch_width = mode_width;

	/* pitch computed locally rather than via CalculateBytesPerRow: the
	 * P96-facing callback sizes display modes and stays YUV-blind,
	 * while this path also allocates YUV overlay source bitmaps */
	uint32_t row_bytes = zz_offscreen_pad_pitch_to(
		zz_offscreen_bytes_per_row(rgbformat, pitch_width), pitch_align);
	uint16_t bytesperrow;
	uint32_t size;
	uint32_t card_offset;

	if (!row_bytes || !height || row_bytes > UINT16_MAX ||
	    height > UINT32_MAX / row_bytes)
		return NULL;
	bytesperrow = (uint16_t)row_bytes;
	size = row_bytes * height;

	dmy_cache
	writeGfxDataU8(gfxdata, 1, 1);
	/* 1 skips the clear when the caller did not request one. This byte
	 * is also DrawLine padding; don't route it through the minterm cache. */
	gfxdata->u8_user[3] = clear_requested ? 0 : 1;
	gfxdata->offset[1] = size;
	zzwrite16(&registers->blitter_acc_op, ACC_OP_ALLOC_SURFACE);
	card_offset = gfxdata->offset[0];
	if (!card_offset)
		return NULL;

	struct ZZBitMap *zbm = (struct ZZBitMap *)AllocMem(sizeof(struct ZZBitMap), MEMF_PUBLIC | MEMF_CLEAR);
	if (!zbm) {
		gfxdata->offset[0] = card_offset;
		writeGfxDataU8(gfxdata, 0, 0);
		zzwrite16(&registers->blitter_acc_op, ACC_OP_FREE_SURFACE);
		return NULL;
	}

	zbm->bm.BytesPerRow = bytesperrow;
	zbm->bm.Rows = height;
	zbm->bm.Depth = (UBYTE)zz_rgbformat_depth(rgbformat);
	zbm->bm.Planes[0] = (PLANEPTR)((uint32_t)b->MemoryBase + card_offset);
	zbm->magic = ZZ_OFFSCREEN_MAGIC;
	zbm->card_offset = card_offset;
	zbm->allocation_size = size;
	zbm->rgbformat = rgbformat;
	zbm->width = width;
	zbm->height = height;
	zbm->next = zz_bitmap_list;
	zz_bitmap_list = zbm;

	return &zbm->bm;
}

BOOL ZZ_FreeBitMap(__REGA0(struct BoardInfo *b), __REGA1(struct BitMap *bm), __REGA2(struct TagItem *tags)) {
	struct ZZBitMap *zbm = zz_bitmap_ours(b, bm);
	if (!zbm) return FALSE;

	struct ZZBitMap **pp = &zz_bitmap_list;
	while (*pp && *pp != zbm)
		pp = &(*pp)->next;
	if (*pp)
		*pp = zbm->next;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
	dmy_cache
	gfxdata->offset[0] = zbm->card_offset;
	writeGfxDataU8(gfxdata, 0, 0);
	zzwrite16(&registers->blitter_acc_op, ACC_OP_FREE_SURFACE);

	FreeMem(zbm, sizeof(struct ZZBitMap));
	return TRUE;
}

ULONG ZZ_GetBitMapAttr(__REGA0(struct BoardInfo *b), __REGA1(struct BitMap *bm), __REGD0(ULONG attr)) {
	struct ZZBitMapAttrs attrs;
	struct ZZBitMap *zbm;

	if (!bm) return 0;

	if ((zbm = zz_bitmap_ours(b, bm))) {
		attrs.memory = (uint32_t)bm->Planes[0];
		attrs.basememory = (uint32_t)b->MemoryBase;
		attrs.bytesperrow = bm->BytesPerRow;
		attrs.bytesperpixel = zz_rgbformat_bytes_per_pixel(zbm->rgbformat);
		attrs.bitsperpixel = zz_rgbformat_storage_bits(zbm->rgbformat);
		attrs.rgbformat = zbm->rgbformat;
		attrs.width = zbm->width;
		attrs.height = zbm->height;
		/* ModeInfo convention: color depth, 15 for RGB555 */
		attrs.depth = zz_rgbformat_depth(zbm->rgbformat);
	} else {
		/* foreign bitmap (system RAM, planar): answer from the plain
		 * struct BitMap fields */
		attrs.memory = (uint32_t)bm->Planes[0];
		attrs.basememory = (uint32_t)b->MemoryBase;
		attrs.bytesperrow = bm->BytesPerRow;
		attrs.bytesperpixel = 1;
		attrs.bitsperpixel = bm->Depth;
		attrs.rgbformat = RGBFB_PLANAR;
		attrs.width = (uint32_t)bm->BytesPerRow * 8;
		attrs.height = bm->Rows;
		attrs.depth = bm->Depth;
	}

	return zz_offscreen_attr(&attrs, attr);
}

/* --- P96 video window (PIP) Features API -----------------------------
 * Contract modeled on WinUAE's uaegfx overlay (the only public
 * reference): P96 creates the PIP as an SFT_MEMORYWINDOW feature, the
 * driver supplies a YUV source bitmap and the firmware composites it
 * into the display (OP_VIDEO_OVERLAY + shadow scanout). One overlay
 * at a time.
 *
 * P96 must own the source bitmap's metadata. A bare driver bitmap locks
 * up cgxvideo when it looks the bitmap up at LockVLayer. On Z2, scope the
 * card memory allocator to the nested P96 call so the managed bitmap
 * uses the reserved PIP pool instead of the normal VRAM heap. */

static struct ZZOverlayState zz_overlay;
static struct BitMap *zz_overlay_bitmap = NULL;
struct Library *P96Base = NULL; /* declared by the inline header */
/* RastPort handed to the app for P96PIP_SourceRPort (the prefill=0
 * capture proved P96 does NOT construct the source objects itself):
 * wraps the managed source bitmap; InitRastPort defaults built by
 * hand so the driver needs no graphics.library base. Proven safe with
 * a managed bitmap - RiVA played video through exactly this pair. */
static struct RastPort zz_overlay_rport;

static BOOL zz_overlay_planar(void) {
	return zz_overlay.rgbformat == ZZ_RGBFB_YUV420P;
}

/* Card offsets of the source's Y, U and V planes. rtg.library keeps the
 * chroma addresses in Planes[3] and Planes[4], where p96LockBitMap() reads
 * them for the application, and updates them when it moves the bitmap. */
static BOOL zz_overlay_planes(struct BoardInfo *b, uint32_t offset[3]) {
	uint32_t plane[3] = {
		(uint32_t)zz_overlay_bitmap->Planes[0],
		(uint32_t)zz_overlay_bitmap->Planes[3],
		(uint32_t)zz_overlay_bitmap->Planes[4],
	};

	return zz_overlay_planar_offsets(zz_overlay.src_w, zz_overlay.src_h,
		zz_overlay_bitmap->BytesPerRow, plane, (uint32_t)b->MemoryBase,
		b->ChipData[ZZ_CHIP_DATA_CARD_WINDOW], offset);
}

static void zz_overlay_free_source(struct BoardInfo *b) {
	if (zz_overlay_planar())
		zz_p96_free_bitmap(b, zz_overlay_bitmap, NULL);
	else if (b->CardFlags & CARDFLAG_ZORRO_3)
		p96FreeBitMap(zz_overlay_bitmap);
	else
		b->FreeBitMap(b, zz_overlay_bitmap, NULL);
	zz_overlay_bitmap = NULL;
}

static struct BitMap *zz_z2_pip_alloc_source(struct BoardInfo *b) {
	uint32_t size;
	if (!zz_overlay_surface_size(zz_overlay.src_w, zz_overlay.src_h, &size) ||
	    size > b->CardData[ZZ_CARD_DATA_PIP_SIZE])
		return NULL;

	/* Use the P96 overlay API's displayable, visible allocation, independent
	 * of Workbench depth. P96 retains the true YUV format and dimensions. */
	struct TagItem tags[] = {
		{ ABMA_RGBFormat, zz_overlay.rgbformat },
		{ ABMA_Clear, TRUE },
		{ ABMA_Displayable, TRUE },
		{ ABMA_Visible, TRUE },
		{ TAG_DONE, 0 }
	};
	zz_z2_pip_size = 0;
	zz_z2_pip_width = zz_overlay.src_w;
	zz_z2_pip_alloc = b->AllocCardMem;
	zz_z2_pip_owner = FindTask(NULL);
	b->AllocCardMem = zz_z2_pip_alloc_card;
	struct BitMap *bitmap = b->AllocBitMap(b, zz_overlay.src_w, zz_overlay.src_h, tags);
	b->AllocCardMem = zz_z2_pip_alloc;
	zz_z2_pip_owner = NULL;
	if (!bitmap)
		zz_z2_pip_claimed = FALSE;
	return bitmap;
}

static struct BitMap *zz_z3_pip_alloc_source(struct BoardInfo *b) {
	if (!P96Base)
		P96Base = OpenLibrary((APTR)"Picasso96API.library", 2);
	if (!P96Base)
		return NULL;

	/* The visible friend gives board affinity, but determines the pitch
	 * from its own pixel size. Adjust the nominal width to reserve a full
	 * packed-YUV row even when the display has a different depth. */
	ULONG width = zz_overlay_friend_width(zz_overlay.src_w,
		zz_rgbformat_bytes_per_pixel(b->RGBFormat));
	if (width == 0)
		return NULL;
	return p96AllocBitMap(width, zz_overlay.src_h, 16, BMF_CLEAR,
		b->VisibleBitMap, (RGBFTYPE)zz_overlay.rgbformat);
}

/* A YUV420P source from rtg.library's own allocator. p96AllocBitMap() with the
 * visible friend would use the friend's format (see zz_z3_pip_alloc_source). */
static struct BitMap *zz_planar_pip_alloc_source(struct BoardInfo *b) {
	struct TagItem tags[] = {
		{ ABMA_RGBFormat, zz_overlay.rgbformat },
		{ ABMA_Clear, TRUE },
		{ ABMA_Displayable, TRUE },
		{ ABMA_Visible, TRUE },
		{ TAG_DONE, 0 }
	};

	if (!zz_planar_pip_available(b))
		return NULL;
	return zz_p96_alloc_bitmap(b, zz_overlay.src_w, zz_overlay.src_h, tags);
}

/* Push the full overlay state (or OFF) to the firmware; returns the
 * firmware status word (0 = OK). */
static ULONG zz_overlay_push(struct BoardInfo *b, int off) {
	if (!b || !zz_gfxdata(b) || (!off && !zz_overlay_bitmap))
		return 1;
	if (!off && !(b->CardFlags & CARDFLAG_ZORRO_3) && !zz_z2_pip_claimed)
		return 1;
	uint32_t plane[3];
	/* P96 moved the planes off the board: stop scanning their old place. */
	BOOL lost = !off && zz_overlay_planar() && !zz_overlay_planes(b, plane);
	if (lost)
		off = 1;
	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;

	dmy_cache
	if (off) {
		gfxdata->u8_user[GFXDATA_U8_OVERLAY_SUBCMD] = OVERLAY_SUBCMD_OFF;
	} else {
		gfxdata->u8_user[GFXDATA_U8_OVERLAY_SUBCMD] = OVERLAY_SUBCMD_SET;
		gfxdata->u8_user[GFXDATA_U8_YUV_VARIANT] =
			(uint8_t)zz_overlay_variant(zz_overlay.rgbformat);
		if (zz_overlay_planar()) {
			gfxdata->offset[1] = plane[0];
			gfxdata->u32_user[2] = plane[1];
			gfxdata->u32_user[3] = plane[2];
		} else {
			gfxdata->offset[1] = (uint32_t)zz_overlay_bitmap->Planes[0] -
				(uint32_t)b->MemoryBase;
		}
		gfxdata->pitch[1] = zz_overlay_bitmap->BytesPerRow;
		gfxdata->x[0] = (UWORD)zz_overlay.dst_x;
		gfxdata->y[0] = (UWORD)zz_overlay.dst_y;
		gfxdata->x[1] = (UWORD)zz_overlay.dst_w;
		gfxdata->y[1] = (UWORD)zz_overlay.dst_h;
		gfxdata->x[2] = zz_overlay.src_w;
		gfxdata->y[2] = zz_overlay.src_h;
		gfxdata->user[0] = (UWORD)((zz_overlay.occlusion ? 1 : 0) |
			(zz_overlay.active ? 2 : 0));
		/* pen convention: written as the raw 68k ULONG, the firmware
		 * reads it unswapped (see overlay_handle_op) */
		gfxdata->u32_user[1] = zz_overlay.color_key;
	}
	zzwrite16(&registers->blitter_dma_op, OP_VIDEO_OVERLAY);

	return lost ? 1 : gfxdata->u32_user[0];
}

static BOOL zz_z2_pip_free_card(__REGA0(struct BoardInfo *b), __REGA1(APTR pixels)) {
	if (pixels == zz_z2_pip_pool(b) && zz_z2_pip_claimed) {
		zz_z2_pip_claimed = FALSE;
		/* P96 can move a visible bitmap when changing modes. Stop scanout
		 * if it releases the pool before deleting the feature. */
		if (zz_overlay.magic == ZZ_OVERLAY_MAGIC)
			zz_overlay_push(b, 1);
		return TRUE;
	}
	return zz_z2_pip_free(b, pixels);
}

APTR ZZ_CreateFeature(__REGA0(struct BoardInfo *b), __REGD0(ULONG type), __REGA1(struct TagItem *tags)) {
	ULONG allocated_pitch;
#ifdef DEBUG
	/* build fingerprint: identifies the exact binary in every capture
	 * (three bench rounds in a row ran a stale card unnoticed) */
	KPrintF("ZZ9000: CreateFeature build " __DATE__ " " __TIME__ "\n");
#endif
	if (!b || type != SFT_MEMORYWINDOW)
		return NULL;
	if (zz_overlay_bitmap)
		return NULL; /* one overlay at a time (WinUAE parity) */
	BOOL z3 = (b->CardFlags & CARDFLAG_ZORRO_3) != 0;
	if (z3 ? !b->AllocBitMap :
	    (!zz_z2_layout_active(b) || !b->CardData[ZZ_CARD_DATA_PIP_SIZE] ||
	     !zz_gfxdata(b) || zz_z2_pip_owner || zz_z2_pip_claimed))
		return NULL;

	memset(&zz_overlay, 0, sizeof(zz_overlay));

	struct TagItem *tag = tags;
	int guard = 64;
	while (tag && tag->ti_Tag != TAG_DONE && guard--) {
		switch (tag->ti_Tag) {
			case TAG_IGNORE: break;
			case TAG_SKIP: tag += tag->ti_Data; break;
			case TAG_MORE: tag = (struct TagItem *)tag->ti_Data; continue;
			default:
#ifdef DEBUG
				KPrintF("ZZ9000: CreateFeature tag=%08lx data=%08lx\n",
					tag->ti_Tag, tag->ti_Data);
#endif
				zz_overlay_apply_tag(&zz_overlay, tag->ti_Tag, tag->ti_Data);
				break;
		}
		tag++;
	}

	if (!zz_overlay_source_valid(zz_overlay.src_w, zz_overlay.src_h,
			zz_overlay.rgbformat)) {
		KPrintF("ZZ9000: CreateFeature REJECT src %ldx%ld fmt %ld\n",
			(LONG)zz_overlay.src_w, (LONG)zz_overlay.src_h,
			(LONG)zz_overlay.rgbformat);
		return NULL;
	}
	if (zz_overlay_planar()) {
		/* The first push below refuses planes that are not on the board. */
		zz_overlay_bitmap = zz_planar_pip_alloc_source(b);
		if (!zz_overlay_bitmap)
			return NULL;
		goto source_ready;
	}
	zz_overlay_bitmap = z3 ? zz_z3_pip_alloc_source(b) : zz_z2_pip_alloc_source(b);
	if (!zz_overlay_bitmap)
		return NULL;
	allocated_pitch = zz_overlay_bitmap->BytesPerRow;
	if (z3 ? !zz_overlay_tighten_pitch(zz_overlay.src_w,
				&zz_overlay_bitmap->BytesPerRow)
	       : !zz_overlay_pitch_valid(zz_overlay.src_w, allocated_pitch)) {
		KPrintF("ZZ9000: CreateFeature unexpected source pitch (%ld, expected %ld)\n",
			(LONG)allocated_pitch,
			(LONG)zz_overlay_line_bytes(zz_overlay.src_w));
		zz_overlay_free_source(b);
		return NULL;
	}
	/* The P96 allocation retains its full reserved capacity. Tighten the
	 * public BitMap stride so cgxvideo's fixed width*2 modulo, RastPort
	 * writers, and the firmware all advance by the same amount. */
	if (allocated_pitch != (ULONG)zz_overlay_bitmap->BytesPerRow) {
		KPrintF("ZZ9000: CreateFeature tighten source pitch %ld -> %ld\n",
			(LONG)allocated_pitch,
			(LONG)zz_overlay_bitmap->BytesPerRow);
	}
#ifdef DEBUG
	if (z3) {
		KPrintF("ZZ9000: CreateFeature bm fmt %ld w %ld bpr %ld bpp %ld p96 %ld onboard %ld\n",
			p96GetBitMapAttr(zz_overlay_bitmap, P96BMA_RGBFORMAT),
			p96GetBitMapAttr(zz_overlay_bitmap, P96BMA_WIDTH),
			p96GetBitMapAttr(zz_overlay_bitmap, P96BMA_BYTESPERROW),
			p96GetBitMapAttr(zz_overlay_bitmap, P96BMA_BYTESPERPIXEL),
			p96GetBitMapAttr(zz_overlay_bitmap, P96BMA_ISP96),
			p96GetBitMapAttr(zz_overlay_bitmap, P96BMA_ISONBOARD));
	}
#endif

	/* the compositor reads the source from card VRAM: a source the
	 * friend affinity failed to place on board fails the open cleanly
	 * into P96's software PIP. The bound is the autoconfig window, NOT
	 * b->MemorySize: the firmware surface heap sits above the P96
	 * window (see ZZ_CHIP_DATA_CARD_WINDOW), which a previous
	 * MemorySize-based check here misread as a system-RAM placement. */
	{
		uint32_t source_bytes;
		int source_size_ok = allocated_pitch != 0 &&
			zz_overlay.src_h <= UINT32_MAX / allocated_pitch;

		source_bytes = source_size_ok ?
			(uint32_t)allocated_pitch * zz_overlay.src_h : 0;
		/* P96 can reserve a leading row before the exposed pixel data.
		 * Check the actual source span against the allocation, not just
		 * the pool's first address. */
		uint32_t base = (uint32_t)(z3 ? b->MemoryBase : zz_z2_pip_pool(b));
		uint32_t size = z3 ? b->ChipData[ZZ_CHIP_DATA_CARD_WINDOW] :
			(zz_z2_pip_claimed ? zz_z2_pip_size : 0);
		if (!source_size_ok || !zz_offscreen_range_within(
			(uint32_t)zz_overlay_bitmap->Planes[0], source_bytes, base, size)) {
			KPrintF("ZZ9000: CreateFeature source NOT on board (%08lx)\n",
				(ULONG)zz_overlay_bitmap->Planes[0]);
			zz_overlay_free_source(b);
			return NULL;
		}
	}

source_ready:
	/* enable the firmware master gate (the vblank ISR checks it) */
	{
		MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
		selectCardFeature(registers, CARD_FEATURE_VIDEO_OVERLAY);
		zzwrite16(&registers->set_feature_status, 1);
	}

	memset(&zz_overlay_rport, 0, sizeof(zz_overlay_rport));
	zz_overlay_rport.BitMap = zz_overlay_bitmap;
	zz_overlay_rport.Mask = 0xFF;
	zz_overlay_rport.FgPen = -1;
	zz_overlay_rport.AOlPen = -1;
	zz_overlay_rport.LinePtrn = 0xFFFF;
	zz_overlay_rport.DrawMode = 1; /* JAM2 */

	zz_overlay.magic = ZZ_OVERLAY_MAGIC;

	{
		ULONG fw_status = zz_overlay_push(b, 0);
		if (fw_status != 0) {
			KPrintF("ZZ9000: CreateFeature fw SET status %ld\n",
				(LONG)fw_status);
			zz_overlay.magic = 0;
			zz_overlay_free_source(b);
			return NULL;
		}
	}

	KPrintF("ZZ9000: CreateFeature OK (%ldx%ld fmt %ld src %08lx)\n",
		(LONG)zz_overlay.src_w, (LONG)zz_overlay.src_h,
		(LONG)zz_overlay.rgbformat, (ULONG)zz_overlay_bitmap->Planes[0]);
	return (APTR)&zz_overlay;
}

static int zz_overlay_cookie_ok(APTR fd) {
	return fd == (APTR)&zz_overlay && zz_overlay.magic == ZZ_OVERLAY_MAGIC &&
		zz_overlay_bitmap != NULL;
}

ULONG ZZ_SetFeatureAttrs(__REGA0(struct BoardInfo *b), __REGA1(APTR fd), __REGD0(ULONG type), __REGA2(struct TagItem *tags)) {
	ULONG count = 0;
	int dirty = 0;

	if (!b || !zz_overlay_cookie_ok(fd))
		return 0;

	struct TagItem *tag = tags;
	int guard = 64;
	while (tag && tag->ti_Tag != TAG_DONE && guard--) {
		switch (tag->ti_Tag) {
			case TAG_IGNORE: break;
			case TAG_SKIP: tag += tag->ti_Data; break;
			case TAG_MORE: tag = (struct TagItem *)tag->ti_Data; continue;
			default:
#ifdef DEBUG
				KPrintF("ZZ9000: SetFeatureAttrs tag=%08lx data=%08lx\n",
					tag->ti_Tag, tag->ti_Data);
#endif
				/* source geometry/format is fixed at CreateFeature:
				 * the backing bitmap cannot grow under a live
				 * feature */
				if (!zz_overlay_tag_create_only(tag->ti_Tag))
					dirty |= zz_overlay_apply_tag(&zz_overlay,
						tag->ti_Tag, tag->ti_Data);
				count++;
				break;
		}
		tag++;
	}

	if (dirty)
		zz_overlay_push(b, 0);

	return count;
}

ULONG ZZ_GetFeatureAttrs(__REGA0(struct BoardInfo *b), __REGA1(APTR fd), __REGD0(ULONG type), __REGA2(struct TagItem *tags)) {
	ULONG count = 0;
	int have = zz_overlay_cookie_ok(fd);

	if (!b)
		return 0;

	struct TagItem *tag = tags;
	int guard = 64;
	while (tag && tag->ti_Tag != TAG_DONE && guard--) {
		switch (tag->ti_Tag) {
			case TAG_IGNORE: break;
			case TAG_SKIP: tag += tag->ti_Data; break;
			case TAG_MORE: tag = (struct TagItem *)tag->ti_Data; continue;
			default: {
				uint32_t out;
				/* the app's p96PIP_GetTags source-object queries:
				 * P96 does NOT construct these itself (a capture
				 * showed the stores arrive zeroed), so answer with
				 * the managed bitmap and the RastPort wrapping it -
				 * the pair RiVA demonstrably played video through. */
				if (have && tag->ti_Tag == ZZ_P96PIP_SOURCEBITMAP) {
					if (tag->ti_Data)
						*(ULONG *)tag->ti_Data = (ULONG)zz_overlay_bitmap;
					count++;
#ifdef DEBUG
					KPrintF("ZZ9000: GetFeatureAttrs PIP bitmap -> %08lx\n",
						(ULONG)zz_overlay_bitmap);
#endif
					break;
				}
				if (have && tag->ti_Tag == ZZ_P96PIP_SOURCERPORT) {
					if (tag->ti_Data)
						*(ULONG *)tag->ti_Data = (ULONG)&zz_overlay_rport;
					count++;
#ifdef DEBUG
					KPrintF("ZZ9000: GetFeatureAttrs PIP rport -> %08lx\n",
						(ULONG)&zz_overlay_rport);
#endif
					break;
				}
				if (zz_overlay_query_tag(&zz_overlay, have,
						(uint32_t)zz_overlay_bitmap,
						tag->ti_Tag, &out)) {
					/* ti_Data is a pointer to the result slot
					 * (WinUAE settag semantics) */
					if (tag->ti_Data)
						*(ULONG *)tag->ti_Data = out;
					count++;
				}
#ifdef DEBUG
				KPrintF("ZZ9000: GetFeatureAttrs tag=%08lx data=%08lx\n",
					tag->ti_Tag, tag->ti_Data);
#endif
				break;
			}
		}
		tag++;
	}

	return count;
}

BOOL ZZ_DeleteFeature(__REGA0(struct BoardInfo *b), __REGA1(APTR fd), __REGD0(ULONG type)) {
	if (!b || type != SFT_MEMORYWINDOW || !zz_overlay_cookie_ok(fd))
		return FALSE;

	zz_overlay_push(b, 1);
	zz_overlay.magic = 0;
	zz_overlay_free_source(b);

	return TRUE;
}

// This function shall blit a planar bitmap anywhere in the 68K address space into a chunky bitmap in video RAM.
// The source bitmap that contains the data to be blitted is in the bm argument.
// If one of its plane pointers is 0x0, the source data of that bitplane shall be considered to consist of all-zeros.
// If one of its plane pointers is 0xffffffff, the data in this bitplane shall be considered to be all ones.
//
// The two planar blits forward to P96's default with all of d0-d7 loaded as
// register arguments. Doing that inside the hook itself, next to its own
// short compares, leaves GCC 16 no free data register: LRA loops forever
// (AmigaPorts/m68k-amigaos-gcc#309) and -mno-lra fails to spill. These
// out-of-line helpers take stack arguments, so only the forwarded call
// needs the data registers.
static void __attribute__((noinline)) planar2chunky_default(struct BoardInfo *b, struct BitMap *bm,
	struct RenderInfo *r, SHORT x, SHORT y, SHORT dx, SHORT dy, SHORT w, SHORT h,
	UBYTE minterm, UBYTE mask) {
	b->BlitPlanar2ChunkyDefault(b, bm, r, x, y, dx, dy, w, h, minterm, mask);
}

static void __attribute__((noinline)) planar2direct_default(struct BoardInfo *b, struct BitMap *bm,
	struct RenderInfo *r, struct ColorIndexMapping *clut, SHORT x, SHORT y, SHORT dx, SHORT dy,
	SHORT w, SHORT h, UBYTE minterm, UBYTE mask) {
	b->BlitPlanar2DirectDefault(b, bm, r, clut, x, y, dx, dy, w, h, minterm, mask);
}

/* The first rows of a planar blit that is too large to upload in one go. */
static void __attribute__((noinline)) planar2chunky_rows(struct BoardInfo *b, struct BitMap *bm,
	struct RenderInfo *r, SHORT x, SHORT y, SHORT dx, SHORT dy, SHORT w, SHORT h,
	UBYTE minterm, UBYTE mask) {
	BlitPlanar2Chunky(b, bm, r, x, y, dx, dy, w, h, minterm, mask);
}

static void __attribute__((noinline)) planar2direct_rows(struct BoardInfo *b, struct BitMap *bm,
	struct RenderInfo *r, struct ColorIndexMapping *clut, SHORT x, SHORT y, SHORT dx, SHORT dy,
	SHORT w, SHORT h, UBYTE minterm, UBYTE mask) {
	BlitPlanar2Direct(b, bm, r, clut, x, y, dx, dy, w, h, minterm, mask);
}

void BlitPlanar2Chunky(__REGA0(struct BoardInfo *b), __REGA1(struct BitMap *bm), __REGA2(struct RenderInfo *r), __REGD0(SHORT x), __REGD1(SHORT y), __REGD2(SHORT dx), __REGD3(SHORT dy), __REGD4(SHORT w), __REGD5(SHORT h), __REGD6(UBYTE minterm), __REGD7(UBYTE mask)) {
	if (!b || !r || !bm)
		return;
	if (w<1 || h<1)
		return;

	// b->BlitPlanar2ChunkyDefault(b, bm, r, x, y, dx, dy, w, h, minterm, mask);
	// return;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
	uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
	uint32_t zz_template_addr = Z3_TEMPLATE_ADDR;
	uint16_t zz_mask;

	uint16_t line_bytes = planar_line_bytes(x, w);
	/* Keep a spare byte: the firmware's source byte wrap check otherwise
	 * fires at the end of most scanlines. */
	uint16_t line_size = zz_staging_pitch(line_bytes + 1);

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		SHORT rows = zz_z3_planar_rows(line_size, bm->Depth, h);

		for (; h > rows; y += rows, dy += rows, h -= rows)
			planar2chunky_rows(b, bm, r, x, y, dx, dy, w, rows, minterm, mask);
	}
	uint32_t output_plane_size = line_size * h;

	if (!(b->CardFlags & CARDFLAG_ZORRO_3) &&
		!zz_z2_staging_fits(0, output_plane_size, bm->Depth)) {
		planar2chunky_default(b, bm, r, x, y, dx, dy, w, h, minterm, mask);
		return;
	}

	if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
		zz_template_addr = zz_z2_template_offset(b);
	}

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		gfxdata->offset[GFXDATA_DST] = (uint32_t)r->Memory - (uint32_t)b->MemoryBase;
		gfxdata->offset[GFXDATA_SRC] = zz_template_addr;
		gfxdata->pitch[GFXDATA_DST] = (r->BytesPerRow >> 2);
		gfxdata->pitch[GFXDATA_SRC] = line_size;

		writeGfxDataMask(gfxdata, mask);
		writeGfxDataMinterm(gfxdata, minterm);
	} else {
		writeBlitterDstOffset(registers, offset);
		writeBlitterDstPitch(registers, r->BytesPerRow >> 2);
		writeBlitterColorMode(registers, mnt_colormode(r->RGBFormat) | (minterm << 8));
		writeBlitterSrcOffset(registers, zz_template_addr);
		writeBlitterSrcPitch(registers, line_size);
	}

	zz_mask = stage_planes(b, bm, (uint8_t*)(((uint32_t)b->MemoryBase)+zz_template_addr),
		x, y, line_bytes, line_size, h, output_plane_size, mask);

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		gfxdata->x[0] = (x & 0x07);
		gfxdata->x[1] = dx;
		gfxdata->x[2] = w;
		gfxdata->y[1] = dy;
		gfxdata->y[2] = h;

		gfxdata->user[0] = zz_mask;
		gfxdata->user[1] = bm->Depth;

		zzwrite16(&registers->blitter_dma_op, OP_P2C);
	} else {
		writeBlitterX1(registers, x & 0x07);
		writeBlitterX2(registers, dx);
		writeBlitterY2(registers, dy);
		writeBlitterX3(registers, w);
		writeBlitterY3(registers, h);

		writeBlitterUser2(registers, zz_mask);

		zzwrite16(&registers->blitter_op_p2c, mask | bm->Depth << 8);
	}
}

void BlitPlanar2Direct(__REGA0(struct BoardInfo *b), __REGA1(struct BitMap *bm), __REGA2(struct RenderInfo *r), __REGA3(struct ColorIndexMapping *clut), __REGD0(SHORT x), __REGD1(SHORT y), __REGD2(SHORT dx), __REGD3(SHORT dy), __REGD4(SHORT w), __REGD5(SHORT h), __REGD6(UBYTE minterm), __REGD7(UBYTE mask)) {
	if (!b || !r || !bm || !clut)
		return;
	if (w<1 || h<1)
		return;

	// b->BlitPlanar2DirectDefault(b, bm, r, clut, x, y, dx, dy, w, h, minterm, mask);
	// return;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
	uint32_t offset = ((uint32_t)r->Memory - (uint32_t)b->MemoryBase);
	/* The firmware expects the planes right after the colour table. */
	uint32_t zz_template_addr = Z3_COLOURS_ADDR;
	uint32_t colour_count = zz_staged_colour_count(bm->Depth);
	uint16_t zz_mask;

	uint16_t line_bytes = planar_line_bytes(x, w);
	uint16_t line_size = zz_staging_pitch(line_bytes);

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		SHORT rows = zz_z3_planar_rows(line_size, bm->Depth, h);

		for (; h > rows; y += rows, dy += rows, h -= rows)
			planar2direct_rows(b, bm, r, clut, x, y, dx, dy, w, rows, minterm, mask);
	}
	uint32_t output_plane_size = line_size * h;

	if (!(b->CardFlags & CARDFLAG_ZORRO_3) &&
		!zz_z2_staging_fits(ZZ_COLOURS_SIZE, output_plane_size, bm->Depth)) {
		planar2direct_default(b, bm, r, clut, x, y, dx, dy, w, h, minterm, mask);
		return;
	}

	if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
		zz_template_addr = zz_z2_template_offset(b);
	}

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		gfxdata->offset[GFXDATA_DST] = (uint32_t)r->Memory - (uint32_t)b->MemoryBase;
		gfxdata->offset[GFXDATA_SRC] = zz_template_addr;
		gfxdata->pitch[GFXDATA_DST] = (r->BytesPerRow >> 2);
		gfxdata->pitch[GFXDATA_SRC] = line_size;
		gfxdata->rgb[0] = clut->ColorMask;

		writeGfxDataU8(gfxdata, GFXDATA_U8_COLORMODE,
			(uint8_t)mnt_colormode(r->RGBFormat));
		writeGfxDataMask(gfxdata, mask);
		writeGfxDataMinterm(gfxdata, minterm);
	} else {
		writeBlitterDstOffset(registers, offset);
		writeBlitterDstPitch(registers, r->BytesPerRow >> 2);
		writeBlitterColorMode(registers, mnt_colormode(r->RGBFormat) | (minterm << 8));
		writeBlitterSrcOffset(registers, zz_template_addr);
		writeBlitterSrcPitch(registers, line_size);
		writeBlitterRGB(registers, clut->ColorMask);
	}

	/* Only Zorro III reserves the table; on Zorro II other uploads reuse it. */
	if (!(b->CardFlags & CARDFLAG_ZORRO_3))
		staged_colours.card = NULL;
	zz_stage_colours(&staged_colours,
		(volatile uint32_t *)(((uint32_t)b->MemoryBase)+zz_template_addr),
		(const uint32_t *)clut->Colors, colour_count);
	zz_mask = stage_planes(b, bm, (uint8_t*)(((uint32_t)b->MemoryBase)+zz_template_addr+ZZ_COLOURS_SIZE),
		x, y, line_bytes, line_size, h, output_plane_size, mask);

	if(b->CardFlags & CARDFLAG_ZORRO_3) {
		gfxdata->x[0] = (x & 0x07);
		gfxdata->x[1] = dx;
		gfxdata->x[2] = w;
		gfxdata->y[1] = dy;
		gfxdata->y[2] = h;

		gfxdata->user[0] = zz_mask;
		gfxdata->user[1] = bm->Depth;

//		unsigned long mi=minterm;
//		unsigned long ma=mask;
//		unsigned long zm=zz_mask;
//		unsigned long cm=clut->ColorMask;
//		unsigned long cf=r->RGBFormat;
//		KPrintF("minterm = %ld, mask=%ld, zzmask=0x%08lX, colormask=0x%08lX, colorformat=%ld\n", mi, ma, zm, cm, cf);

		zzwrite16(&registers->blitter_dma_op, OP_P2D);
	} else {
		writeBlitterX1(registers, x & 0x07);
		writeBlitterX2(registers, dx);
		writeBlitterY2(registers, dy);
		writeBlitterX3(registers, w);
		writeBlitterY3(registers, h);

		writeBlitterUser2(registers, zz_mask);

		zzwrite16(&registers->blitter_op_p2d, mask | bm->Depth << 8);
	}
}

BOOL SetSprite(__REGA0(struct BoardInfo *b), __REGD0(BOOL what), __REGD7(RGBFTYPE format)) {
	if (!b || !b->RegisterBase)
		return FALSE;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;

	/*
	 * P96 calls SetSprite(FALSE) with the board's pixel format around every
	 * pointer image change and screen transition, immediately followed by
	 * SetSprite(TRUE). The firmware drops position updates while the sprite
	 * is hidden, so honouring those calls historically left a stuck or
	 * missing pointer; keep the sprite shown for them.
	 *
	 * When the pointer leaves this board (a native screen comes to the
	 * front with DISPLAYCHAIN=NO), P96 instead calls SetSprite(FALSE,
	 * RGBFB_NONE) and makes no other driver call; measured with rtg.library
	 * 43.756 on an A4000. Hide the sprite then, otherwise it stays frozen on
	 * the RTG output (issue #111). The next SetSprite(TRUE) shows it again.
	 */
	if (!what && format == RGBFB_NONE) {
		zzwrite16(&registers->sprite_bitmap, 2);
		return TRUE;
	}
	zzwrite16(&registers->sprite_bitmap, 1);
	return TRUE;
}

void SetSpritePosition(__REGA0(struct BoardInfo *b), __REGD0(WORD x), __REGD1(WORD y), __REGD7(RGBFTYPE format)) {
	if (!b || !b->RegisterBase)
		return;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
	// The firmware stores b->XOffset/YOffset through SetPanning/SetSpriteImage
	// and applies the P96 sprite offset adjustment when positioning the sprite.
	b->MouseX = x;
	b->MouseY = y;

	if(b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		gfxdata->x[0] = x;
		gfxdata->y[0] = y + b->YSplit;

		zzwrite16(&registers->blitter_dma_op, OP_SPRITE_XY);
	} else {
		writeBlitterX1(registers, x);
		writeBlitterY1(registers, y + b->YSplit);
		zzwrite16(&registers->sprite_y, 1);
	}
}

void SetSpriteImage(__REGA0(struct BoardInfo *b), __REGD7(RGBFTYPE format)) {
	if (!b) return;
	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
	uint32_t zz_template_addr = Z3_TEMPLATE_ADDR;
	if (!(b->CardFlags & CARDFLAG_ZORRO_3)) {
		zz_template_addr = zz_z2_template_offset(b);
	}

	uint32_t flags = b->Flags;
	int hiressprite = 1;
	int doubledsprite = 0;
	if (flags & BIF_HIRESSPRITE)
		hiressprite = 2;
	if (flags & BIF_BIGSPRITE)
		doubledsprite = 1;

	uint32_t data_size = ((uint32_t)(b->MouseWidth >> 3) * 2U *
		(uint32_t)hiressprite) * (uint32_t)b->MouseHeight;
	if (!(b->CardFlags & CARDFLAG_ZORRO_3) &&
		!zz_z2_template_fits(data_size))
		return;
	memcpy((uint8_t*)(((uint32_t)b->MemoryBase)+zz_template_addr), b->MouseImage + 2 * hiressprite, data_size);

	if(b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		gfxdata->offset[1] = zz_template_addr;
		gfxdata->x[0] = b->XOffset;
		gfxdata->x[1] = b->MouseWidth | (doubledsprite << 8);
		gfxdata->y[0] = b->YOffset;
		gfxdata->y[1] = b->MouseHeight | ((hiressprite - 1) << 8);

		zzwrite16(&registers->blitter_dma_op, OP_SPRITE_BITMAP);
	} else {
		writeBlitterSrcOffset(registers, zz_template_addr);

		writeBlitterX1(registers, b->XOffset);
		writeBlitterX2(registers, b->MouseWidth | (doubledsprite << 8));
		writeBlitterY1(registers, b->YOffset);
		writeBlitterY2(registers, b->MouseHeight | ((hiressprite - 1) << 8));

		zzwrite16(&registers->sprite_bitmap, 0);
	}
}

void SetSpriteColor(__REGA0(struct BoardInfo *b), __REGD0(UBYTE idx), __REGD1(UBYTE R), __REGD2(UBYTE G), __REGD3(UBYTE B), __REGD7(RGBFTYPE format)) {
	if (!b) return;
	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		((char *)&gfxdata->rgb[0])[0] = B;
		((char *)&gfxdata->rgb[0])[1] = G;
		((char *)&gfxdata->rgb[0])[2] = R;
		((char *)&gfxdata->rgb[0])[3] = 0x00;
		gfxdata->u8offset = idx + 1;

		zzwrite16(&registers->blitter_dma_op, OP_SPRITE_COLOR);
	} else {
		writeBlitterUser1(registers, R);
		writeBlitterUser2(registers, B | (G << 8));
		zzwrite16(&registers->sprite_colors, idx + 1);
	}
}

void SetSplitPosition(__REGA0(struct BoardInfo *b),__REGD0(SHORT pos)) {
	if (!b)
		return;

	b->YSplit = pos;
	if (!b->RegisterBase)
		return;

	MNTZZ9KRegs* registers = (MNTZZ9KRegs*)b->RegisterBase;
	uint32_t offset = 0;

	if (pos != 0) {
		if (!b->VisibleBitMap || !b->VisibleBitMap->Planes[0]) {
			pos = 0;
			b->YSplit = 0;
		} else {
			offset = ((uint32_t)b->VisibleBitMap->Planes[0]) - ((uint32_t)b->MemoryBase);
		}
	}

	if (b->CardFlags & CARDFLAG_ZORRO_3) {
		dmy_cache
		gfxdata->offset[0] = offset;
		gfxdata->y[0] = pos;
		zzwrite16(&registers->blitter_dma_op, OP_SET_SPLIT_POS);
	} else {
		writeBlitterSrcOffset(registers, offset);
		zzwrite16(&registers->blitter_set_split_pos, pos);
	}
}

static uint32_t device_vectors[] = {
	(uint32_t)OpenLib,
	(uint32_t)CloseLib,
	(uint32_t)ExpungeLib,
	0,
	(uint32_t)FindCard,
	(uint32_t)InitCard,
	-1
};

struct InitTable
{
	ULONG LibBaseSize;
	APTR FunctionTable;
	APTR DataTable;
	APTR InitLibTable;
};

const uint32_t auto_init_tables[4] = {
	sizeof(struct GFXBase),
	(uint32_t)device_vectors,
	0,
	(uint32_t)InitLib,
};
