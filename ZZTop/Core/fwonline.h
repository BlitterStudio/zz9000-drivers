/*
 * ZZTop online firmware update: find the latest GitHub release, compare
 * it with the running firmware, download its BOOT.bin for this board and
 * the drivers archive of the same release.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Installation itself stays with the FWUP path the Firmware page already
 * uses for a chosen file; this module only produces verified downloads.
 */
#ifndef ZZTOP_FWONLINE_H
#define ZZTOP_FWONLINE_H

#include <exec/types.h>
#include <dos/dos.h>

#include "fw_release.h"

#define FWONLINE_REPO "BlitterStudio/zz9000-firmware"

/* Caller services for long network operations. */
struct fwonline_hooks {
	int (*keep_running)(void *ctx);                 /* 0 cancels */
	void (*progress)(void *ctx, ULONG done, LONG total);
	void *ctx;
};

struct fwonline_release {
	char tag[32];                 /* e.g. "v2.8.1" */
	struct fwrel_version version;
	enum fwrel_compare compare;   /* against the running firmware */
	BOOL asset_listed;            /* release has the chosen variant */
};

/* Query the latest stable release, optionally including release candidates.
 * FALSE with `msg` set on failure or cancellation (*cancelled set). */
BOOL fwonline_check(int variant, BOOL include_rc, const struct fwonline_hooks *hooks,
	struct fwonline_release *out, BOOL *cancelled, char *msg, ULONG size);

/* Download one release ZIP, extract its verified bundle into a fresh bounded
 * T: drawer, and return the full path of its BOOT.bin in `boot_path`.
 * A failed or cancelled download removes the drawer. The caller must call
 * fwonline_remove_bundle after installing or declining the downloaded bundle. */
BOOL fwonline_download(const char *tag, int variant, char *boot_path,
	ULONG boot_path_size, const struct fwonline_hooks *hooks,
	BOOL *cancelled, char *msg, ULONG size);

/* Remove the private T: drawer created by fwonline_download. */
void fwonline_remove_bundle(const char *boot_path);

/* Download the drivers archive (.lha) of exactly the release `tag` into
 * `file`, a MODE_NEWFILE handle the caller opened in a fresh drawer, and
 * check its published size and SHA-256. The caller closes the handle and,
 * on FALSE, discards the partial or unverified file. FALSE sets `msg`
 * (*cancelled set on cancellation). */
BOOL fwonline_drivers(const char *tag, BPTR file,
	const struct fwonline_hooks *hooks, BOOL *cancelled, char *msg,
	ULONG size);

/* Remember the release ZZTop just installed (ENV: and ENVARC:), or forget
 * it after a manual install or restore (tag NULL). */
void fwonline_record_install(const char *tag);

#endif /* ZZTOP_FWONLINE_H */
