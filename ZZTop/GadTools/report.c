/*
 * ZZTop card feature summary, module remedies and the plain-text report
 * saved from the Project menu. The report stays on the Amiga and holds no
 * MAC address or file path.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <exec/types.h>
#include <dos/dos.h>
#include <proto/dos.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "modules.h"
#include "settings.h"
#include "zztop.h"
#include "zz9k/abi.h"
#include "gt.h"
#include "report.h"

static void set_feature(struct gt_feature *feature, const char *name, BOOL yes,
	enum gt_feature_state otherwise)
{
	feature->name = name;
	feature->state = yes ? GT_FEATURE_YES : otherwise;
}

void gt_features(struct gt_feature features[GT_FEATURE_COUNT])
{
	static const struct {
		const char *name;
		UWORD cap;
	} video[] = {
		{ "Video profiles", ZZ_FW_CAP_VIDEOCAP_PROFILE },
		{ "Live adjustment", ZZ_FW_CAP_VIDEOCAP_LIVE },
		{ "1080p", ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P },
		{ "1080p 50 Hz", ZZ_FW_CAP_VIDEOCAP_CENTERED_1080P_50 },
		{ "Source sync", ZZ_FW_CAP_VIDEOCAP_SOURCE_SYNC },
		{ "Scanout origin", ZZ_FW_CAP_VIDEOCAP_SCANOUT_ORIGIN },
		{ "Capture geometry", ZZ_FW_CAP_VIDEOCAP_GEOMETRY },
		{ "Geometry ack", ZZ_FW_CAP_VIDEOCAP_GEOMETRY_ACK },
		{ "Video statistics", ZZ_FW_CAP_VIDEOCAP_STATS }
	};
	BOOL z2 = board.zorro == 2;
	BOOL library = board.zz9k_library;
	/* Why a Zorro III only feature is missing. */
	enum gt_feature_state z3_only = z2 ?
		GT_FEATURE_ZORRO_II : GT_FEATURE_NOT_REPORTED;
	UWORD n = 0;
	UWORD i;

	set_feature(&features[n++], "Settings file", board_has_cfg(),
		GT_FEATURE_NOT_REPORTED);
	for (i = 0; i < sizeof(video) / sizeof(video[0]); i++)
		set_feature(&features[n++], video[i].name,
			board_has_cap(video[i].cap), GT_FEATURE_NOT_REPORTED);
	set_feature(&features[n++], "Output gamma", board_gamma() != 0,
		GT_FEATURE_NOT_REPORTED);
	set_feature(&features[n++], "CPU clock", board.has_cpu_clock,
		GT_FEATURE_NOT_REPORTED);
	set_feature(&features[n++], "RasterIX clock", board.has_rasterix_clock,
		z3_only);
	set_feature(&features[n++], "Zorro III writes", board.has_z3_write,
		z3_only);
	set_feature(&features[n++], "Zorro III Fast RAM",
		!z2 && cfg.fast_ram_state != ZZCFG_FAST_RAM_UNAVAILABLE, z3_only);
	set_feature(&features[n++], "Module status",
		board_has_cap(ZZ_FW_CAP_FIRMWARE_MODULES), GT_FEATURE_NOT_REPORTED);
	set_feature(&features[n++], "ZZ9000AX", board_ax_present(),
		GT_FEATURE_NOT_FITTED);
	set_feature(&features[n++], "zz9k.library", library,
		GT_FEATURE_NOT_AVAILABLE);
	set_feature(&features[n++], "Audio control",
		library && (board.zz9k_caps & ZZ9K_CAP_AUDIO_CONTROL) != 0,
		library ? GT_FEATURE_NOT_REPORTED : GT_FEATURE_UNKNOWN);
	set_feature(&features[n++], "Audio metering",
		library && (board.zz9k_caps & ZZ9K_CAP_AUDIO_METERING) != 0,
		library ? GT_FEATURE_NOT_REPORTED : GT_FEATURE_UNKNOWN);
}

const char *gt_feature_state_text(enum gt_feature_state state)
{
	switch (state) {
	case GT_FEATURE_YES: return "Yes";
	case GT_FEATURE_NOT_REPORTED: return "Not reported by card";
	case GT_FEATURE_ZORRO_II: return "Zorro II bus";
	case GT_FEATURE_NOT_FITTED: return "Not fitted";
	case GT_FEATURE_NOT_AVAILABLE: return "Not available";
	default: return "Unknown (no zz9k.library)";
	}
}

const char *gt_module_remedy(ULONG state)
{
	switch (state) {
	case ZZ9K_MODULE_LOADED:
	case ZZ9K_MODULE_AVAILABLE:
	case ZZ9K_MODULE_LOADING:
		return NULL;
	case ZZ9K_MODULE_MISSING:
		return "install it from the Firmware page";
	case ZZ9K_MODULE_REJECTED_ABI:
	case ZZ9K_MODULE_REJECTED_SLOT:
		return "install modules for this firmware";
	case ZZ9K_MODULE_REJECTED_HASH:
		return "damaged file, install it again";
	case ZZ9K_MODULE_REJECTED_SERVICE:
		return "install the full module set";
	case ZZ9K_MODULE_FAULTED:
		return "reboot; if it recurs, reinstall";
	case ZZ9K_MODULE_LOAD_FAILED:
		return "reboot; check the microSD card";
	default:
		return "update ZZTop to read this state";
	}
}

/* Use AmigaDOS paths directly. libnix fopen pulls in path translation
 * which calls utility.library before ZZTop opens it in main. */
static BOOL report_line(BPTR out, const char *fmt, ...)
{
	char line[160];
	va_list ap;
	int len;

	va_start(ap, fmt);
	len = vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	return len >= 0 && len < (int)sizeof(line) && Write(out, line, len) == len;
}

static BOOL write_modules(BPTR out)
{
	const struct module_list *list;
	UWORD i;

	if (!report_line(out, "\nModules\n"))
		return FALSE;
	if (!board_has_cap(ZZ_FW_CAP_FIRMWARE_MODULES))
		return report_line(out, "  Not reported by card\n");
	if (!modules_refresh())
		return report_line(out, "  Unknown: %s\n", modules_status_text());
	list = modules_current();
	if (!list->count)
		return report_line(out, "  None listed by the firmware\n");
	for (i = 0; i < list->count; i++) {
		const struct module_status *entry = &list->entries[i];
		const char *remedy = gt_module_remedy(entry->state);

		if (!report_line(out, "  %-16s v%lu  %s\n", entry->name,
				(unsigned long)entry->version, modules_state_text(entry->state)))
			return FALSE;
		if (remedy && !report_line(out, "    Fix: %s\n", remedy))
			return FALSE;
	}
	return TRUE;
}

static BOOL write_report(BPTR out)
{
	struct gt_feature features[GT_FEATURE_COUNT];
	char version[64];
	UWORD overclock;
	UWORD i;

	board_fw_version_text(version, sizeof(version));
	if (!report_line(out, "ZZTop %s (%s) report\n\nFirmware: %s\n",
			ZZTOP_RELEASE, ZZTOP_DATE, version))
		return FALSE;
	if (!board.fw_build[0] && !report_line(out, "Build: not reported by card\n"))
		return FALSE;
	/* A card working above its boot clock says so: it matters for support. */
	overclock = board_cpu_overclock();
	if (overclock && !report_line(out, "CPU overclock: %u MHz\n",
			(unsigned)overclock))
		return FALSE;
	if (!report_line(out, "Bus: Zorro %s\nAdvanced controls: %s\n\nFeatures\n",
			board.zorro == 3 ? "III" : "II", gt_advanced() ? "on" : "off"))
		return FALSE;
	gt_features(features);
	for (i = 0; i < GT_FEATURE_COUNT; i++)
		if (!report_line(out, "  %-18s %s\n", features[i].name,
				gt_feature_state_text(features[i].state)))
			return FALSE;
	return write_modules(out);
}

/* AmigaDOS Rename cannot replace a file. Keep both versions on the
 * destination volume until the new report has closed and moved into place. */
static BOOL save_report(const char *path, BOOL replace)
{
	char drawer[280], tmp[288], old[288];
	BPTR lock, out;
	BOOL ok = FALSE;

	strcpy(drawer, path);
	sprintf((char *)FilePart((CONST_STRPTR)drawer), "ZZTop-%08lx", (ULONG)path);
	lock = CreateDir((CONST_STRPTR)drawer);
	if (!lock)
		return FALSE;
	UnLock(lock);
	sprintf(tmp, "%s/new", drawer);
	sprintf(old, "%s/old", drawer);
	out = Open((CONST_STRPTR)tmp, MODE_NEWFILE);
	if (out) {
		ok = write_report(out);
		if (!Close(out))
			ok = FALSE;
	}
	if (ok && replace)
		ok = Rename((CONST_STRPTR)path, (CONST_STRPTR)old);
	if (ok) {
		ok = Rename((CONST_STRPTR)tmp, (CONST_STRPTR)path);
		if (replace && ok && !DeleteFile((CONST_STRPTR)old))
			gt_ask("OK", "Report saved. Previous file kept at:\n%s", old);
		if (replace && !ok && !Rename((CONST_STRPTR)old, (CONST_STRPTR)path))
			gt_ask("OK", "Could not restore the previous file.\nIt is at:\n%s", old);
	}
	if (!ok)
		DeleteFile((CONST_STRPTR)tmp);
	DeleteFile((CONST_STRPTR)drawer);
	return ok;
}

void gt_save_report(void)
{
	char path[256];
	BOOL replace, ok;

	if (!gt_pick_save_path("Save report", path, sizeof(path), &replace))
		return;
	gt_busy(TRUE);
	ok = save_report(path, replace);
	gt_busy(FALSE);
	gt_status("%s", ok ? "Report saved." : "Could not write the report.");
}
