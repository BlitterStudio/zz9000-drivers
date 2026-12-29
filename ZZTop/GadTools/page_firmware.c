/*
 * ZZTop GadTools Firmware page: online update check and download, guarded
 * BOOT.bin upload and backup restore.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <exec/types.h>
#include <dos/var.h>
#include <libraries/gadtools.h>
#include <proto/dos.h>
#include <proto/gadtools.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "drivers.h"
#include "fw_identity.h"
#include "fw_release.h"
#include "fwonline.h"
#include "fwup_amiga.h"
#include "fwup_client.h"
#include "gt.h"
#include "https.h"
#include "reboot.h"

#define P GT_PAGE_FIRMWARE
/* A ZZTop preference in ENV: and ENVARC:, not a card setting. */
#define INCLUDE_RC_VAR "ZZTopIncludeRC"

enum {
	G_INSTALLED = 1,
	G_SUPPORT,
	G_LATEST,
	G_VARIANT,
	G_CHECK,
	G_INCLUDE_RC,
	G_UPDATE,
	G_CHOOSE,
	G_FILE,
	G_INSTALL,
	G_PROGRESS,
	G_STATUS,
	G_RESTORE
};

enum boot_change {
	BOOT_UNCHANGED,
	BOOT_INSTALLED,
	BOOT_MODULES_SKIPPED,
	BOOT_RESTORED
};

static struct Gadget *g_installed;
static struct Gadget *g_support;
static struct Gadget *g_latest;
static struct Gadget *g_variant;
static struct Gadget *g_check;
static struct Gadget *g_include_rc;
static struct Gadget *g_update;
static struct Gadget *g_choose;
static struct Gadget *g_file;
static struct Gadget *g_install;
static struct Gadget *g_progress;
static struct Gadget *g_status;
static struct Gadget *g_restore;

static char installed[48];	/* version, ", build " and the build id text */
/* Set only while BOOT.bin is a release this session downloaded, verified and
 * installed; replaces the support line, under the running version. */
static char next_start[48];
static char path[256];
static char message[400];
static char support_text[96] = "Checking update support...";
static char latest_text[96] = "Not checked";
static char file_text[96] = "No file chosen";
static char progress_text[40] = "Progress: 0 KB";
static char status_note[96] = "";

static const char *variant_choices[FWREL_VARIANT_COUNT + 1];
static int variant = FWREL_VARIANT_ZORRO3;   /* chosen release image */
static int detected = FWREL_VARIANT_UNKNOWN; /* running bitstream */
static BOOL prefs_loaded;
static int variant_shown = -1;               /* cycle gadget's value */
static BOOL include_rc;                      /* check offers RCs too */

static struct fwonline_release release;
static BOOL release_known;

static BOOL fwup_probed;
static BOOL fwup_supported;
static BOOL fwup_verifies;	/* firmware checks transfer CRCs (asked once) */
static BOOL online_available;	/* AmiSSL 6.1 or later is installed */
static BOOL transfer_active;
static ULONG progress_max = 1;

static struct TagItem set_tags[] = {
	{ TAG_IGNORE, 0 },
	{ TAG_DONE, 0 }
};

/* Set one GadTools attribute through a real two-item TagItem array. */
static void set_attr(struct Gadget *gadget, ULONG tag, ULONG value)
{
	if (!gadget)
		return;
	set_tags[0].ti_Tag = tag;
	set_tags[0].ti_Data = value;
	GT_SetGadgetAttrsA(gadget, gt_render_window(gadget), NULL, set_tags);
}

/* Enable firmware actions only when their prerequisites are met. */
static void update_gate(void)
{
	gt_page_set_disabled(g_variant, transfer_active);
	gt_page_set_disabled(g_check, transfer_active || !online_available);
	gt_page_set_disabled(g_include_rc, transfer_active || !online_available);
	/* A driver install does not need the card's firmware updater. */
	gt_page_set_disabled(g_update, transfer_active || !release_known);
	gt_page_set_disabled(g_choose, transfer_active || !fwup_supported);
	gt_page_set_disabled(g_install, transfer_active || !fwup_supported || !path[0]);
	gt_page_set_disabled(g_restore, transfer_active || !fwup_supported);
}

static void set_status(const char *text)
{
	snprintf(status_note, sizeof(status_note), "%s", text);
	gt_page_set_text(g_status, status_note);
}

static void set_progress(const char *text)
{
	snprintf(progress_text, sizeof(progress_text), "%s", text);
	gt_page_set_text(g_progress, progress_text);
}

/* Append an install-confirmation line without ever stepping past message. */
static void message_append(ULONG *used, const char *fmt, ...)
{
	ULONG remaining;
	va_list ap;
	int written;

	if (*used >= sizeof(message))
		return;
	remaining = sizeof(message) - *used;
	va_start(ap, fmt);
	written = vsnprintf(message + *used, remaining, fmt, ap);
	va_end(ap);
	if (written < 0 || (ULONG)written >= remaining)
		*used = sizeof(message) - 1;
	else
		*used += (ULONG)written;
}


static const char *support_line(void)
{
	return next_start[0] ? next_start : support_text;
}

/* Another operation may have replaced the staged BOOT.bin. */
static void forget_next_start(void)
{
	next_start[0] = '\0';
	gt_page_set_text(g_support, support_line());
}

static void show_next_start(const struct fwrel_version *version)
{
	char text[24];

	fwrel_version_text(text, sizeof(text), version, TRUE, "");
	snprintf(next_start, sizeof(next_start), "Next start: %s", text);
	gt_page_set_text(g_support, support_line());
}

/* Describe the last check result for the chosen image. */
static void render_latest(void)
{
	const char *state;

	if (!release_known) {
		gt_page_set_text(g_latest, latest_text);
		return;
	}
	switch (release.compare) {
	case FWREL_NEWER:           state = "update available"; break;
	case FWREL_UP_TO_DATE:      state = "running"; break;
	case FWREL_INSTALLED_NEWER: state = "older than running"; break;
	case FWREL_RC_UNKNOWN:      state = "running RC unknown"; break;
	case FWREL_PRERELEASE:      state = "pre-release build running"; break;
	default:                    state = "may be newer"; break;
	}
	snprintf(latest_text, sizeof(latest_text), "%s - %s", release.tag, state);
	gt_page_set_text(g_latest, latest_text);
}

/* A check result belongs to one board and one RC choice. Drop it when either
 * changes or a new check starts, so it cannot be downloaded any more. */
static void forget_release(void)
{
	if (!release_known)
		return;
	release_known = FALSE;
	snprintf(latest_text, sizeof(latest_text), "%s", "Not checked");
	gt_page_set_text(g_latest, latest_text);
	set_status("Check online again.");
	gt_status("%s", status_note);
	update_gate();
}

/* Probe update support once and describe the available firmware actions. */
static void probe(void)
{
	if (fwup_probed)
		return;
	fwup_probed = TRUE;
	fwup_supported = fwup_probe_board((ULONG)board.regs) != 0;
	/* The update check is the only user of AmiSSL. Without it the
	 * Latest line says why Check online is disabled. */
	online_available = https_available();
	if (!online_available) {
		snprintf(latest_text, sizeof(latest_text), "%s",
			"Needs AmiSSL 6.1 or later");
		gt_page_set_text(g_latest, latest_text);
	}
	fwup_verifies = fwup_supported && fwup_board_checks_crc((ULONG)board.regs);
	snprintf(support_text, sizeof(support_text), "%s", !fwup_supported ?
		"Firmware cannot update from AmigaOS." : fwup_verifies ?
		"Firmware accepts and verifies updates." :
		"Firmware accepts updates; no CRC check.");
	gt_page_set_text(g_support, support_text);
	update_gate();
}

/* Render transfer progress as "<verb>N of M KB" (or "<verb>N KB"). */
static void show_progress(const char *verb, ULONG done, LONG total)
{
	ULONG done_kb = (done + 1023) / 1024;

	if (total > 0) {
		progress_max = ((ULONG)total + 1023) / 1024;
		if (progress_max == 0)
			progress_max = 1;
		snprintf(progress_text, sizeof(progress_text), "%s%lu of %lu KB",
			verb, (unsigned long)done_kb, (unsigned long)progress_max);
	} else {
		snprintf(progress_text, sizeof(progress_text), "%s%lu KB", verb,
			(unsigned long)done_kb);
	}
	gt_page_set_text(g_progress, progress_text);
}

/* FWUP transfer progress (fwup_send_file callback). */
static void progress(void *ctx, ULONG done, LONG total)
{
	(void)ctx;
	show_progress("", done, total);
}

/* Release download progress (fwonline hook; ctx is the window wait). */
static void download_progress(void *ctx, ULONG done, LONG total)
{
	(void)ctx;
	show_progress("Downloaded ", done, total);
}

/* Report a completed BOOT.bin change and only then offer to restart. */
static void finish_boot_change(enum boot_change change, const char *tag)
{
	const char *summary;

	if (change == BOOT_UNCHANGED)
		return;
	fwonline_record_install(tag);
	if (change != BOOT_RESTORED)
		set_progress("Installed");

	if (change == BOOT_RESTORED) {
		summary = "Previous firmware restored.";
		set_status("Restored. Switch the Amiga off and on.");
	} else if (change == BOOT_MODULES_SKIPPED) {
		summary = "BOOT.bin installed. Repeat the install after restart for modules.";
		set_status("Switch the Amiga off and on, then install again.");
	} else {
		summary = "Firmware installed.";
		set_status("Installed. Switch the Amiga off and on.");
	}
	gt_status("%s", status_note);
	if (zztop_reboot_supported((ULONG)board.regs) &&
		gt_ask("Restart now|Later", "%s\n\nRestart the ZZ9000 and the Amiga now?\n"
			"Save your work, close other apps and wait\n"
			"for disk activity to stop first.", summary) == 1)
		gt_request_reboot();
}

/* Transfer a previously inspected release bundle. Modules go first; a module
 * failure leaves BOOT.bin untouched. */
static enum boot_change install_bundle(const struct fwup_bundle *bundle)
{
	char failed_name[FWUP_MODULE_FILENAME_MAX + 1];
	int modules_skipped = FALSE;
	UWORD st;

	transfer_active = TRUE;
	update_gate();
	progress_max = 1;
	set_progress("0 KB");
	set_status("Installing...");
	gt_status("Installing firmware. Do not switch off.");
	gt_busy(TRUE);
	st = fwup_bundle_install((ULONG)board.regs, bundle,
		fwup_board_capabilities((ULONG)board.regs), fwup_verifies, progress,
		NULL, failed_name, sizeof(failed_name), &modules_skipped);
	gt_busy(FALSE);
	transfer_active = FALSE;
	update_gate();
	/* A module failure leaves BOOT.bin alone; anything else may not. */
	if (!failed_name[0])
		forget_next_start();
	if (st == FWUP_OK)
		return modules_skipped ? BOOT_MODULES_SKIPPED : BOOT_INSTALLED;
	if (failed_name[0]) {
		snprintf(message, sizeof(message), "Module %s failed: %s (0x%04x). "
			"BOOT.bin was not installed.", failed_name, fwup_strerror(st),
			(unsigned)st);
	} else {
		snprintf(message, sizeof(message), "Firmware install failed: %s (0x%04x)",
			fwup_strerror(st), (unsigned)st);
	}
	set_status("Install failed.");
	gt_ask("OK", "%s", message);
	gt_status("%s", message);
	return BOOT_UNCHANGED;
}

static void describe_bundle_discovery_failure(const char *prefix,
	const struct fwup_bundle *bundle, UWORD status)
{
	char fault[128];

	if (!bundle->directory_error) {
		snprintf(message, sizeof(message), "%s: %s", prefix,
			fwup_strerror(status));
		return;
	}
	Fault(bundle->directory_error, (STRPTR)"", (STRPTR)fault, sizeof(fault));
	snprintf(message, sizeof(message),
		"%.40s: cannot scan module drawer %.200s (DOS error %ld): %.100s", prefix,
		bundle->module_dir, (long)bundle->directory_error, fault);
}


/* Describe and confirm every file a manual bundle install can change. */
static void install(void)
{
	struct fwup_bundle bundle;
	ULONG used;
	UWORD i;
	UWORD st;
	UWORD caps;

	if (!path[0] || !fwup_supported || transfer_active)
		return;
	st = fwup_bundle_discover(path, &bundle);
	if (st != FWUP_OK) {
		describe_bundle_discovery_failure("Cannot prepare firmware bundle",
			&bundle, st);
		set_status("Bundle not installed.");
		gt_ask("OK", "%s", message);
		return;
	}
	message[0] = '\0';
	used = 0;
	message_append(&used, "Install BOOT.bin from %s?\n\n",
		FilePart((CONST_STRPTR)path));
	if (bundle.module_count) {
		message_append(&used, "Modules installed first:\n");
		for (i = 0; i < bundle.module_count; i++)
			message_append(&used, "%s\n", bundle.module_names[i]);
	} else {
		message_append(&used, "No optional modules found.\n");
	}
	caps = fwup_board_capabilities((ULONG)board.regs);
	if (bundle.module_count && (caps & ZZ_FW_CAP_FWUP_MODULE_DIR) == 0)
		message_append(&used, "\nThis firmware will install BOOT.bin only. "
			"Switch the Amiga off and on, then run the install again for "
			"modules.\n");
	if (gt_ask("Install|Cancel", "%s\nCurrent image kept as BOOT.bak.",
		message) != 1)
		return;
	finish_boot_change(install_bundle(&bundle), NULL);
}

static int wait_keep_running(void *ctx)
{
	return fe_wait_keep_running(ctx);
}

/* Ask GitHub for the newest release (RCs only when opted in) and compare it
 * with this card. */
static void check_online(void)
{
	struct fe_wait wait;
	struct fwonline_hooks hooks;
	BOOL cancel = FALSE, cancelled;
	BOOL ok;

	if (transfer_active || !online_available)
		return;
	forget_release();
	transfer_active = TRUE;
	update_gate();
	set_status("Checking GitHub for firmware...");
	gt_status("%s", status_note);
	hooks.keep_running = wait_keep_running;
	hooks.progress = NULL;
	hooks.ctx = &wait;
	/* gt_busy's input-blocking requester also swallows Escape and Close.
	 * Disable the controls instead and let fe_wait defer other input. */
	fe_wait_begin(&wait, &cancel);
	ok = fwonline_check(variant, include_rc, &hooks, &release, &cancelled,
		message, sizeof(message));
	if (ok && !fe_wait_keep_running(&wait)) {
		ok = FALSE;
		cancelled = TRUE;
		snprintf(message, sizeof(message), "Check cancelled");
	}
	fe_wait_end(&wait);
	transfer_active = FALSE;
	release_known = ok;
	render_latest();
	update_gate();
	if (!ok) {
		set_status(cancelled ? "Check cancelled." : "Check failed.");
		gt_status("%s", message);
		return;
	}
	switch (release.compare) {
	case FWREL_NEWER:
		set_status(release.asset_listed ? "A newer firmware is available." :
			"Newer firmware has no image for this board.");
		break;
	case FWREL_RC_UNKNOWN:
		set_status("Cannot match this build to a release.");
		break;
	case FWREL_PATCH_UNKNOWN:
		set_status("Card cannot report its patch level.");
		break;
	case FWREL_UP_TO_DATE:
		set_status("Latest firmware is running.");
		break;
	case FWREL_PRERELEASE:
		snprintf(status_note, sizeof(status_note),
			"Running %u.%u.%u is a pre-release build.",
			release.version.major, release.version.minor,
			release.version.patch);
		gt_page_set_text(g_status, status_note);
		break;
	default:
		set_status("Running firmware is newer than the release.");
		break;
	}
	gt_status("Latest release: %s", release.tag);
}

/* Refuse an image for the other bus; confirm any other build change. When
 * the firmware cannot identify its build (before 2.8), the plain Zorro II
 * or Zorro III build is the reference, so A500 or AGA images still ask. */
static BOOL confirm_variant(void)
{
	BOOL card_z3 = board.zorro == 3;
	int expected = detected;

	if (fwrel_variant_is_zorro3(variant) != card_z3) {
		gt_ask("OK", "The %s image is for Zorro %s, but this card is in "
			"Zorro %s mode.\n\nChoose the matching board.",
			fwrel_variant_name(variant), card_z3 ? "II" : "III",
			card_z3 ? "III" : "II");
		return FALSE;
	}
	if (expected == FWREL_VARIANT_UNKNOWN)
		expected = card_z3 ? FWREL_VARIANT_ZORRO3 : FWREL_VARIANT_ZORRO2;
	if (fwrel_variant_matches(expected, variant))
		return TRUE;
	return gt_ask("Use it|Cancel", "%s %s firmware build.\n"
		"Install the %s build instead?\n\nA build for the wrong machine may "
		"not start; recovery then needs the\nmicroSD card in another "
		"computer.", detected == FWREL_VARIANT_UNKNOWN ?
		"This firmware cannot report its build; the default is the" :
		"This card runs the", fwrel_variant_name(expected),
		fwrel_variant_name(variant)) == 1;
}

enum update_choice {
	UPDATE_CANCEL,
	UPDATE_BOTH,
	UPDATE_FIRMWARE,
	UPDATE_DRIVERS
};

/* Only offer firmware when this board can accept the selected image. */
static enum update_choice choose_update(void)
{
	const char *warning = "";
	LONG choice;

	if (release.compare == FWREL_INSTALLED_NEWER)
		warning = "The card runs newer firmware.\n";
	else if (release.compare == FWREL_UP_TO_DATE)
		warning = "This firmware is already running.\n";
	if (!fwup_supported || !release.asset_listed) {
		choice = gt_ask("Drivers only|Cancel",
			"%s\n%s\nDownload %s drivers and start Installer?\n"
			"Use them with matching firmware.",
			fwup_supported ? "No image for this board." :
			"Firmware cannot update from AmigaOS.", warning, release.tag);
		return choice == 1 ? UPDATE_DRIVERS : UPDATE_CANCEL;
	}
	choice = gt_ask("Both|Firmware only|Drivers only|Cancel",
		"Download and install %s?\n%s\n"
		"Firmware: %s. Current image saved as BOOT.bak.\n"
		"Drivers: unpack and start Installer.\n"
		"Use matching firmware and drivers.", release.tag, warning,
		fwrel_variant_label(variant));
	if (choice == UPDATE_BOTH || choice == UPDATE_FIRMWARE)
		return confirm_variant() ? choice : UPDATE_CANCEL;
	return choice == UPDATE_DRIVERS ? UPDATE_DRIVERS : UPDATE_CANCEL;
}

/* Complete all downloads and extraction before writing anything to the
 * card. In particular, a missing matching driver release is not consent
 * to proceed with a firmware-only install. */
static BOOL prepare_update(enum update_choice choice, char *image, ULONG size,
	struct driver_package *pkg)
{
	struct fe_wait wait;
	struct fwonline_hooks hooks = { wait_keep_running, download_progress, &wait };
	BOOL cancel = FALSE, cancelled = FALSE;
	BOOL ok = TRUE;

	transfer_active = TRUE;
	update_gate();
	gt_status("Preparing %s. Press Esc to cancel.", release.tag);
	fe_wait_begin(&wait, &cancel);
	if (choice != UPDATE_DRIVERS) {
		set_progress("Connecting...");
		set_status("Downloading firmware (Esc cancels)...");
		ok = fwonline_download(release.tag, variant, image, size, &hooks,
			&cancelled, message, sizeof(message));
	}
	if (ok && choice != UPDATE_FIRMWARE && fe_wait_keep_running(&wait)) {
		set_progress("Connecting...");
		set_status("Downloading drivers (Esc cancels)...");
		ok = drivers_download(pkg, release.tag, &hooks, &cancelled,
			message, sizeof(message));
		if (ok) {
			set_progress("Unpacking...");
			set_status(pkg->use_zz9k_archive ?
				"Unpacking drivers with zz9k-archive..." : "Unpacking drivers with LhA...");
			ok = drivers_unpack(pkg, release.tag, message, sizeof(message));
		}
	}
	/* A cancellation queued during the last read or extraction must still
	 * prevent both flashing and starting Installer. */
	if (ok && !fe_wait_keep_running(&wait)) {
		ok = FALSE;
		cancelled = TRUE;
		snprintf(message, sizeof(message), "Update cancelled");
	}
	fe_wait_end(&wait);
	transfer_active = FALSE;
	update_gate();
	if (!ok) {
		set_progress("Stopped");
		set_status(cancelled ? "Update cancelled." : "Update failed.");
		if (!cancelled)
			gt_ask("OK", "%s", message);
		gt_status("%s", message);
	}
	return ok;
}

static void run_installer(const struct driver_package *pkg)
{
	BOOL ok;

	set_progress("Unpacked");
	set_status("Waiting for Installer...");
	gt_status("Drivers: %s", pkg->drawer);
	gt_busy(TRUE);
	ok = drivers_run(pkg, message, sizeof(message));
	gt_busy(FALSE);
	if (ok) {
		set_status("Installer closed. Reboot after driver changes.");
	} else {
		set_status("Installer did not complete.");
		gt_ask("OK", "%s", message);
	}
	gt_status("%s", status_note);
}

static void update_online(void)
{
	struct driver_package pkg;
	struct fwup_bundle bundle;
	enum update_choice choice;
	enum boot_change change = BOOT_UNCHANGED;
	char image[256] = "";
	UWORD st;

	if (!release_known || transfer_active)
		return;
	choice = choose_update();
	if (choice == UPDATE_CANCEL)
		return;
	if (choice != UPDATE_FIRMWARE && !gt_pick_path("Unpack drivers in", NULL,
			pkg.drawer, sizeof(pkg.drawer)))
		return;
	if (!prepare_update(choice, image, sizeof(image), &pkg)) {
		if (image[0])
			fwonline_remove_bundle(image);
		return;
	}
	if (choice == UPDATE_DRIVERS) {
		run_installer(&pkg);
		return;
	}
	st = fwup_bundle_discover(image, &bundle);
	if (st != FWUP_OK) {
		describe_bundle_discovery_failure(
			"Downloaded bundle cannot be installed", &bundle, st);
		set_status("Install failed.");
		gt_ask("OK", "%s", message);
		gt_status("%s", message);
	} else {
		change = install_bundle(&bundle);
		if (change != BOOT_UNCHANGED)
			show_next_start(&release.version);
	}
	fwonline_remove_bundle(image);
	if (choice == UPDATE_BOTH && change != BOOT_UNCHANGED)
		run_installer(&pkg);
	finish_boot_change(change, release.tag);
}

/* Restore the card's backup firmware after user confirmation. */
static void restore(void)
{
	UWORD st;

	if (!fwup_supported || transfer_active)
		return;
	if (gt_ask("Restore|Cancel", "Replace BOOT.bin with BOOT.bak?\n"
			"No backup will remain.\n"
			"Drivers and modules will not change.") != 1)
		return;

	transfer_active = TRUE;
	update_gate();
	set_status("Restoring previous firmware...");
	gt_busy(TRUE);
	st = fwup_restore_board((ULONG)board.regs, "BOOT.bin");
	gt_busy(FALSE);
	transfer_active = FALSE;
	update_gate();
	forget_next_start();
	if (st == FWUP_OK) {
		finish_boot_change(BOOT_RESTORED, NULL);
	} else {
		snprintf(message, sizeof(message), "Firmware restore failed: %s (0x%04x)",
			fwup_strerror(st), (unsigned)st);
		set_status("Restore failed.");
		gt_ask("OK", "%s", message);
		gt_status("Firmware restore failed: %s", fwup_strerror(st));
	}
}

/* Create the firmware status, online update, file update and restore
 * controls. */
static BOOL create(struct gt_page *page)
{
	struct gt_form f;
	static const char *const fw_labels[] = {
		"Running", "Latest", "Board", NULL
	};
	WORD left, width;
	WORD check_w, update_w, choose_w, inst_w, rest_w;
	int i;

	for (i = 0; i < FWREL_VARIANT_COUNT; i++)
		variant_choices[i] = fwrel_variant_label(i);
	variant_choices[FWREL_VARIANT_COUNT] = NULL;
	/* Layout changes recreate the page; keep the user's choices. */
	if (!prefs_loaded) {
		char setting[4];

		prefs_loaded = TRUE;
		include_rc = GetVar((STRPTR)INCLUDE_RC_VAR, (STRPTR)setting,
			sizeof(setting), GVF_GLOBAL_ONLY) > 0 && setting[0] == '1';
		detected = board_variant();
		if (detected != FWREL_VARIANT_UNKNOWN)
			variant = detected;
		else
			variant = board.zorro == 3 ? FWREL_VARIANT_ZORRO3 :
				FWREL_VARIANT_ZORRO2;
	}
	variant_shown = -1;

	gt_page_begin(page);
	gt_form_init(&f, page, fw_labels);
	left = f.left;
	width = f.width;

	g_installed = gt_form_field(&f, G_INSTALLED, 0, "Running", installed);
	g_support = gt_add_note(page, G_SUPPORT, left, 1, width,
		(char *)support_line());
	g_latest = gt_form_field(&f, G_LATEST, 2, "Latest", latest_text);
	g_variant = gt_form_cycle(&f, G_VARIANT, 3, "Board", variant_choices);

	/* Its own row: beside the two buttons it does not fit wide fonts. */
	g_include_rc = gt_add_checkbox(page, G_INCLUDE_RC, left, 4,
		"Include Release Candidates", include_rc);
	check_w = gt_button_width("Check online");
	update_w = gt_button_width("Download and install...");
	g_check = gt_add_button(page, G_CHECK, left, 5, check_w, "Check online");
	g_update = gt_add_button(page, G_UPDATE, (WORD)(left + check_w + 8), 5,
		update_w, "Download and install...");

	choose_w = gt_button_width("Choose file...");
	g_choose = gt_add_button(page, G_CHOOSE, left, 6, choose_w, "Choose file...");
	g_file = gt_add_note(page, G_FILE, (WORD)(left + choose_w + 8), 6,
		(WORD)(width - choose_w - 8), file_text);

	inst_w = gt_button_width("Install file...");
	g_install = gt_add_button(page, G_INSTALL, left, 7, inst_w,
		"Install file...");
	g_progress = gt_add_note(page, G_PROGRESS, (WORD)(left + inst_w + 8), 7,
		(WORD)(width - inst_w - 8), progress_text);

	g_status = gt_add_note(page, G_STATUS, left, 8, width, status_note);

	rest_w = gt_button_width("Restore previous firmware");
	g_restore = gt_add_button(page, G_RESTORE, left, 9, rest_w, "Restore previous firmware");

	return g_installed && g_support && g_latest && g_variant && g_check &&
		g_include_rc && g_update && g_choose && g_file && g_install &&
		g_progress && g_status && g_restore;
}

/* Probe firmware update support when this page is shown. */
static void show(void)
{
	probe();
}

/* Dispatch a firmware page action selected by the user. */
static void gadget(UWORD id, UWORD code)
{
	if (id == G_VARIANT) {
		if (code < FWREL_VARIANT_COUNT) {
			variant = variant_shown = code;
			forget_release();
		}
	} else if (id == G_CHECK) {
		check_online();
	} else if (id == G_INCLUDE_RC) {
		include_rc = gt_page_get(g_include_rc, GTCB_Checked) != 0;
		SetVar((STRPTR)INCLUDE_RC_VAR, (STRPTR)(include_rc ? "1" : "0"), 1,
			GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
		forget_release();
	} else if (id == G_UPDATE) {
		update_online();
	} else if (id == G_CHOOSE) {
		/* A cancelled or too-long pick must not disturb the current image. */
		static char picked[sizeof(path)];

		if (fwup_supported && gt_pick_path("Select firmware BOOT.bin",
			"BOOT.bin", picked, sizeof(picked))) {
			memcpy(path, picked, sizeof(path));
			snprintf(file_text, sizeof(file_text), "%s", (const char *)FilePart((CONST_STRPTR)path));
			gt_page_set_text(g_file, file_text);
			gt_status("Firmware image selected: %s", FilePart((CONST_STRPTR)path));
			update_gate();
		}
	} else if (id == G_INSTALL) {
		install();
	} else if (id == G_RESTORE) {
		restore();
	}
}

/* Synchronise the running version and firmware actions. */
static void sync(void)
{
	board_fw_version_text(installed, sizeof(installed));
	gt_page_set_text(g_installed, installed);
	render_latest();
	if (variant_shown != variant) {
		variant_shown = variant;
		set_attr(g_variant, GTCY_Active, (ULONG)variant);
	}
	if (path[0]) {
		snprintf(file_text, sizeof(file_text), "%s", (const char *)FilePart((CONST_STRPTR)path));
		gt_page_set_text(g_file, file_text);
	}
	update_gate();
}

struct gt_page gt_page_firmware = {
	"Firmware",
	"Firmware",
	0,
	NULL,
	NULL,
	10,
	create,
	show,
	NULL,
	gadget,
	NULL,
	sync,
	NULL,
	NULL
};
