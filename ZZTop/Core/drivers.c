/*
 * ZZTop - prepare and run the matching AmigaOS driver installer.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <exec/types.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>

#include "drivers.h"

#define ARCHIVE "drivers.lha"
#define SCRIPT "Install ZZ9000"
#define ZZ_ARCHIVE "C:zz9k-archive"
#define LHA "C:LhA"

static BOOL present(const char *path)
{
	BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);

	if (!lock)
		return FALSE;
	UnLock(lock);
	return TRUE;
}

/* Use a fresh drawer on the selected volume. Never merge package versions
 * or run a script left behind by a previous extraction. */
static BOOL create_drawer(char *drawer, ULONG size, const char *tag)
{
	char name[48];
	ULONG parent = strlen(drawer);
	unsigned i;

	if (parent >= size)
		return FALSE;
	for (i = 1; i <= 99; ++i) {
		BPTR lock;

		drawer[parent] = '\0';
		snprintf(name, sizeof(name), "ZZTop-%s-%u", tag, i);
		if (strlen(name) > 30 || !AddPart((STRPTR)drawer, (CONST_STRPTR)name, size))
			return FALSE;
		lock = CreateDir((CONST_STRPTR)drawer);
		if (lock) {
			UnLock(lock);
			return TRUE;
		}
		if (IoErr() != ERROR_OBJECT_EXISTS)
			return FALSE;
	}
	return FALSE;
}

BOOL drivers_download(struct driver_package *pkg, const char *tag,
	const struct fwonline_hooks *hooks, BOOL *cancelled, char *msg, ULONG size)
{
	static const char *const installers[] = {
		"SYS:System/Installer", "C:Installer", "SYS:Utilities/Installer", NULL
	};
	char archive[sizeof(pkg->drawer) + sizeof(ARCHIVE)];
	BPTR file;
	BOOL ok = FALSE;
	unsigned i;

	*cancelled = FALSE;
	/* The SDK tool selects card or 68k decoding per member. Only use
	 * classic LhA if the SDK commands were not installed. */
	pkg->use_zz9k_archive = present(ZZ_ARCHIVE);
	if (!pkg->use_zz9k_archive && !present(LHA)) {
		snprintf(msg, size, "Install zz9k-archive from the ZZ9000 SDK tools "
			"or LhA in C: to unpack the drivers.");
		return FALSE;
	}
	for (i = 0; installers[i] && !present(installers[i]); ++i)
		;
	pkg->installer = installers[i];
	if (!pkg->installer) {
		snprintf(msg, size, "Cannot find Installer in SYS:System, C: or SYS:Utilities.");
		return FALSE;
	}
	/* Leave room for the package's own directories and filenames. */
	if (!create_drawer(pkg->drawer, sizeof(pkg->drawer) - 100, tag)) {
		snprintf(msg, size, "Cannot create a download drawer. Choose a shorter, writable path.");
		return FALSE;
	}
	snprintf(archive, sizeof(archive), "%s/" ARCHIVE, pkg->drawer);
	file = Open((CONST_STRPTR)archive, MODE_NEWFILE);
	if (!file) {
		snprintf(msg, size, "Cannot create the drivers archive.");
	} else {
		ok = fwonline_drivers(tag, file, hooks, cancelled, msg, size);
		if (!Close(file) && ok) {
			snprintf(msg, size, "Cannot finish writing drivers.lha. Is the disk full?");
			ok = FALSE;
		}
		if (ok && hooks->keep_running && !hooks->keep_running(hooks->ctx)) {
			*cancelled = TRUE;
			snprintf(msg, size, "Download cancelled");
			ok = FALSE;
		}
		if (!ok)
			DeleteFile((CONST_STRPTR)archive);
	}
	if (!ok)
		DeleteFile((CONST_STRPTR)pkg->drawer);
	return ok;
}

/* Both the extraction destination and Installer's source names are relative. Pass
 * the chosen directory as a lock, never as text to the Shell. */
static LONG run_in(const char *drawer, const char *command)
{
	BPTR lock = Lock((CONST_STRPTR)drawer, ACCESS_READ);
	LONG result = -1;
	BPTR input, output;

	if (!lock)
		return result;
	input = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
	output = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
	if (input && output) {
		struct TagItem tags[] = {
			{ SYS_Input, input }, { SYS_Output, output },
			{ NP_StackSize, 32768 }, { TAG_END, 0 }
		};
		BPTR old = CurrentDir(lock);

		result = SystemTagList((CONST_STRPTR)command, tags);
		CurrentDir(old);
	}
	if (input)
		Close(input);
	if (output)
		Close(output);
	UnLock(lock);
	return result;
}

BOOL drivers_unpack(struct driver_package *pkg, const char *tag, char *msg, ULONG size)
{
	char path[sizeof(pkg->drawer)];
	/* A failed extraction may have written files. Never retry another
	 * extractor over that partial tree. */
	LONG result = run_in(pkg->drawer, pkg->use_zz9k_archive ?
		ZZ_ARCHIVE " x " ARCHIVE : LHA " -q x " ARCHIVE);

	strcpy(path, pkg->drawer);
	if (AddPart((STRPTR)path, (CONST_STRPTR)ARCHIVE, sizeof(path)))
		DeleteFile((CONST_STRPTR)path);
	if (result != RETURN_OK) {
		snprintf(msg, size, "%s failed (%ld). Check free space and remove partial files in %s.",
			pkg->use_zz9k_archive ? ZZ_ARCHIVE : LHA, (long)result, pkg->drawer);
		return FALSE;
	}
	if ((ULONG)snprintf(path, sizeof(path), "%s/zz9000-drivers-%s/ZZ9000Installer/"
			SCRIPT, pkg->drawer, tag) >= sizeof(path) || !present(path)) {
		snprintf(msg, size, "No driver installation script found in %s.", pkg->drawer);
		return FALSE;
	}
	*strrchr(path, '/') = '\0';
	strcpy(pkg->drawer, path);
	return TRUE;
}

BOOL drivers_run(const struct driver_package *pkg, char *msg, ULONG size)
{
	char command[128];
	LONG result;

	snprintf(command, sizeof(command), "%s SCRIPT \"" SCRIPT "\" APPNAME ZZ9000 MINUSER AVERAGE",
		pkg->installer);
	result = run_in(pkg->drawer, command);
	if (result == RETURN_OK)
		return TRUE;
	snprintf(msg, size, "Installer did not complete (%ld). To retry, open %s/" SCRIPT ".",
		(long)result, pkg->drawer);
	return FALSE;
}
