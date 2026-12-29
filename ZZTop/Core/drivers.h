/*
 * ZZTop - prepare and run the matching AmigaOS driver installer.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZZTOP_DRIVERS_H
#define ZZTOP_DRIVERS_H

#include "fwonline.h"

struct driver_package {
	char drawer[256]; /* chosen parent, then the new private download drawer */
	const char *installer;
	BOOL use_zz9k_archive;
};

/* Leave the unpacked package in the chosen location for reuse. */
BOOL drivers_download(struct driver_package *pkg, const char *tag,
	const struct fwonline_hooks *hooks, BOOL *cancelled, char *msg, ULONG size);
BOOL drivers_unpack(struct driver_package *pkg, const char *tag, char *msg, ULONG size);
/* Wait for the interactive Installer before offering a firmware restart. */
BOOL drivers_run(const struct driver_package *pkg, char *msg, ULONG size);

#endif
