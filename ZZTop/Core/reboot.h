/*
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZZTOP_REBOOT_H
#define ZZTOP_REBOOT_H

#include <exec/types.h>

/* The running firmware supports reset and no ZZ9000 Fast RAM is configured. */
BOOL zztop_reboot_supported(ULONG address);

/* After frontend and file teardown, restart the card and then the Amiga.
 * Returns only if a precondition fails before the reset request. */
void zztop_reboot(ULONG address);

#endif
